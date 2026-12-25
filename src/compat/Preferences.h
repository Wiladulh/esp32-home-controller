#pragma once
// ESP8266 replacement for the ESP32 Preferences (NVS) API, used by the ESP8266 build only
// (-I src/compat). Each namespace is a directory under /nvs and each key is one file.
// Writes go to "<key>.tmp" first and are renamed over the key, so a power cut during a save
// leaves either the old or the new value, never a partial file. LittleFS must be mounted first.

#include <LittleFS.h>
#include <Arduino.h>
#include <string.h>

class Preferences {
 public:
  bool begin(const char* name, bool readOnly = false) {
    end();
    if (!name || !*name || strlen(name) > 15) return false;
    ns_ = String("/nvs/") + name;
    if (!LittleFS.exists("/nvs")) {
      if (readOnly || !LittleFS.mkdir("/nvs")) return false;
    }
    if (!LittleFS.exists(ns_)) {
      if (readOnly) return false;
      if (!LittleFS.mkdir(ns_)) return false;
    }
    readOnly_ = readOnly;
    open_ = true;
    return true;
  }

  void end() {
    open_ = false;
    ns_ = "";
  }

  bool isKey(const char* key) const { return open_ && LittleFS.exists(path(key)); }

  bool remove(const char* key) {
    if (!open_ || readOnly_) return false;
    return LittleFS.remove(path(key));
  }

  bool clear() {
    if (!open_ || readOnly_) return false;
    Dir dir = LittleFS.openDir(ns_);
    bool ok = true;
    while (dir.next()) {
      ok = LittleFS.remove(ns_ + "/" + dir.fileName()) && ok;
    }
    return ok;
  }

  size_t putBytes(const char* key, const void* value, size_t length) {
    if (!open_ || readOnly_ || !key) return 0;
    const String target = path(key);
    const String temp = target + ".tmp";
    File f = LittleFS.open(temp, "w");
    if (!f) return 0;
    const size_t written = f.write(static_cast<const uint8_t*>(value), length);
    f.close();
    if (written != length) {
      LittleFS.remove(temp);
      return 0;
    }
    if (LittleFS.exists(target)) LittleFS.remove(target);
    if (!LittleFS.rename(temp, target)) {
      LittleFS.remove(temp);
      return 0;
    }
    return written;
  }

  size_t getBytesLength(const char* key) const {
    if (!open_) return 0;
    File f = LittleFS.open(path(key), "r");
    if (!f) return 0;
    const size_t size = f.size();
    f.close();
    return size;
  }

  size_t getBytes(const char* key, void* buffer, size_t maxLength) const {
    if (!open_ || !buffer) return 0;
    File f = LittleFS.open(path(key), "r");
    if (!f) return 0;
    const size_t read = f.read(static_cast<uint8_t*>(buffer), maxLength);
    f.close();
    return read;
  }

  size_t putString(const char* key, const char* value) {
    if (!value) return 0;
    return putBytes(key, value, strlen(value));
  }

  // Same contract as ESP32: returns the length stored, not counting the terminating NUL.
  size_t getStringLength(const char* key) const { return getBytesLength(key); }

  size_t getString(const char* key, char* buffer, size_t maxLength) const {
    if (!buffer || maxLength == 0) return 0;
    const size_t length = getBytes(key, buffer, maxLength - 1);
    buffer[length] = '\0';
    return length;
  }

 private:
  String path(const char* key) const { return ns_ + "/" + key; }

  String ns_;
  bool open_ = false;
  bool readOnly_ = false;
};
