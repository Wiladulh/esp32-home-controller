#pragma once
// ESP8266 only (HC_BOARD_ESP8266). MQTT over WebSocket over TLS, for PubSubClient.
//
// The default broker path is wss:// through a Cloudflare tunnel, which carries MQTT inside
// WebSocket binary frames. PubSubClient speaks plain MQTT over any Client, so this class is that
// Client: connect() opens TLS (BearSSL, pinned trust anchors), runs the WebSocket upgrade with the
// "mqtt" subprotocol, and each write() is sent as one masked binary frame. read() unwraps frames.
//
// Limits: the server's Sec-WebSocket-Accept value is not checked (TLS already authenticates the
// peer); ping is answered with pong; fragmented frames are not reassembled.

#include <Arduino.h>
#include <Client.h>
#include <ESP8266WiFi.h>
#include <WiFiClientSecure.h>
#include <memory>
#include <new>
#include <string.h>

class WsTlsClient : public Client {
 public:
  // Options for the next connect(). PubSubClient calls connect(host, port) itself.
  void configure(const char* path, const char* caPem) {
    path_ = path ? path : "/";
    caPem_ = caPem;
  }

  int connect(IPAddress, uint16_t) override { return 0; }  // hostnames only

  int connect(const char* host, uint16_t port) override {
    stop();
    if (!caPem_ || !host) return 0;
    // The PEM is in flash. Copy it to the heap only for this call; X509List keeps its own decoded copy.
    const size_t caLength = strlen_P(caPem_);
    std::unique_ptr<char[]> pem(new (std::nothrow) char[caLength + 1]);
    if (!pem) return 0;
    memcpy_P(pem.get(), caPem_, caLength + 1);
    anchors_.reset(new BearSSL::X509List(pem.get()));
    pem.reset();
    tls_.setTrustAnchors(anchors_.get());
    tls_.setBufferSizes(1024, 512);  // BearSSL record buffers; smaller than the default to save RAM
    tls_.setTimeout(10000);
    if (!tls_.connect(host, port)) return 0;

    uint8_t nonce[16];
    for (auto& b : nonce) b = static_cast<uint8_t>(random(256));
    char key[32];
    base64Encode(nonce, sizeof(nonce), key, sizeof(key));

    String request = String("GET ") + path_ + " HTTP/1.1\r\n" +
                     "Host: " + host + "\r\n" +
                     "Upgrade: websocket\r\nConnection: Upgrade\r\n" +
                     "Sec-WebSocket-Key: " + key + "\r\n" +
                     "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: mqtt\r\n\r\n";
    tls_.print(request);
    if (!readUpgradeResponse()) {
      tls_.stop();
      return 0;
    }
    open_ = true;
    return 1;
  }

  size_t write(uint8_t b) override { return write(&b, 1); }

  size_t write(const uint8_t* data, size_t length) override {
    if (!open_ || !data || length == 0) return 0;
    uint8_t header[14];
    size_t headerLength = 0;
    header[headerLength++] = 0x82;  // FIN + binary
    if (length < 126) {
      header[headerLength++] = 0x80 | static_cast<uint8_t>(length);
    } else if (length <= 0xFFFF) {
      header[headerLength++] = 0x80 | 126;
      header[headerLength++] = static_cast<uint8_t>(length >> 8);
      header[headerLength++] = static_cast<uint8_t>(length);
    } else {
      return 0;  // MQTT packets here are far below 64 KB
    }
    uint8_t mask[4];
    for (auto& m : mask) m = static_cast<uint8_t>(random(256));
    memcpy(header + headerLength, mask, 4);
    headerLength += 4;
    if (tls_.write(header, headerLength) != headerLength) {
      open_ = false;
      return 0;
    }
    // Mask and send in small chunks so no temporary buffer is needed.
    uint8_t chunk[64];
    size_t sent = 0;
    while (sent < length) {
      const size_t n = min(sizeof(chunk), length - sent);
      for (size_t i = 0; i < n; ++i) chunk[i] = data[sent + i] ^ mask[(sent + i) & 3];
      if (tls_.write(chunk, n) != n) {
        open_ = false;
        return sent;
      }
      sent += n;
    }
    return length;
  }

  int available() override {
    if (!open_) return 0;
    if (payloadLeft_ == 0 && !nextDataFrame()) return 0;
    const int inTls = tls_.available();
    return inTls < static_cast<int>(payloadLeft_) ? inTls : static_cast<int>(payloadLeft_);
  }

  int read() override {
    uint8_t b;
    return read(&b, 1) == 1 ? b : -1;
  }

  int read(uint8_t* buffer, size_t size) override {
    const int ready = available();
    if (ready <= 0 || !buffer) return -1;
    const size_t n = min(size, static_cast<size_t>(ready));
    const int got = tls_.read(buffer, n);
    if (got > 0) payloadLeft_ -= static_cast<size_t>(got);
    return got;
  }

  int peek() override { return -1; }  // not needed by PubSubClient

  void flush() override { tls_.flush(); }

  void stop() override {
    if (open_) {
      const uint8_t close[6] = {0x88, 0x80, 0, 0, 0, 0};  // empty close frame, masked (key 0)
      tls_.write(close, sizeof(close));
    }
    open_ = false;
    payloadLeft_ = 0;
    tls_.stop();
  }

  uint8_t connected() override { return open_ && tls_.connected(); }

  operator bool() { return connected(); }

 private:
  bool readUpgradeResponse() {
    String status = readLine();
    if (!status.startsWith("HTTP/1.1 101")) return false;
    while (true) {
      String line = readLine();
      if (line.length() == 0) break;  // blank line ends the headers
    }
    return true;
  }

  String readLine() {
    String line;
    const uint32_t start = millis();
    while (millis() - start < 10000) {
      if (!tls_.available()) {
        if (!tls_.connected()) break;
        delay(1);
        continue;
      }
      const char c = static_cast<char>(tls_.read());
      if (c == '\n') break;
      if (c != '\r') line += c;
    }
    return line;
  }

  // Parses the next data frame header. Control frames are handled here. Returns true when a
  // data frame with payloadLeft_ > 0 is ready.
  bool nextDataFrame() {
    while (true) {
      if (tls_.available() < 2) return false;
      uint8_t h[2];
      tls_.read(h, 2);
      const uint8_t opcode = h[0] & 0x0F;
      size_t length = h[1] & 0x7F;
      if (length == 126) {
        uint8_t ext[2];
        if (!waitFor(2)) return false;
        tls_.read(ext, 2);
        length = (static_cast<size_t>(ext[0]) << 8) | ext[1];
      } else if (length == 127) {
        return false;  // frames this large are not expected from the broker
      }
      if (opcode == 0x9) {  // ping: answer with pong, same payload
        if (!waitFor(length)) return false;
        uint8_t payload[125];
        const size_t n = min(length, sizeof(payload));
        tls_.read(payload, n);
        uint8_t mask[4];
        for (auto& m : mask) m = static_cast<uint8_t>(random(256));
        uint8_t pong[6 + 125];
        pong[0] = 0x8A;
        pong[1] = 0x80 | static_cast<uint8_t>(n);
        memcpy(pong + 2, mask, 4);
        for (size_t i = 0; i < n; ++i) pong[6 + i] = payload[i] ^ mask[i & 3];
        tls_.write(pong, 6 + n);
        continue;
      }
      if (opcode == 0x8) {  // close from the broker
        open_ = false;
        return false;
      }
      if (opcode == 0x2 || opcode == 0x0) {  // binary or continuation carrying MQTT bytes
        payloadLeft_ = length;
        return payloadLeft_ > 0 ? true : false;
      }
      // Text and other opcodes are not used by MQTT: skip their payload.
      if (!waitFor(length)) return false;
      for (size_t i = 0; i < length; ++i) tls_.read();
    }
  }

  bool waitFor(size_t bytes) {
    const uint32_t start = millis();
    while (tls_.available() < static_cast<int>(bytes)) {
      if (millis() - start > 10000 || !tls_.connected()) return false;
      delay(1);
    }
    return true;
  }

  static void base64Encode(const uint8_t* in, size_t length, char* out, size_t outSize) {
    static const char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < length; i += 3) {
      const uint32_t b0 = in[i];
      const uint32_t b1 = i + 1 < length ? in[i + 1] : 0;
      const uint32_t b2 = i + 2 < length ? in[i + 2] : 0;
      const uint32_t v = (b0 << 16) | (b1 << 8) | b2;
      if (o + 4 >= outSize) break;
      out[o++] = table[(v >> 18) & 63];
      out[o++] = table[(v >> 12) & 63];
      out[o++] = i + 1 < length ? table[(v >> 6) & 63] : '=';
      out[o++] = i + 2 < length ? table[v & 63] : '=';
    }
    out[o] = '\0';
  }

  BearSSL::WiFiClientSecure tls_;
  std::unique_ptr<BearSSL::X509List> anchors_;
  String path_ = "/";
  const char* caPem_ = nullptr;
  bool open_ = false;
  size_t payloadLeft_ = 0;
};
