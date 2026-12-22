# Standalone WS2812B 3×8×8 chain test

This image is isolated from the home-controller application. It does not start Wi-Fi, WebUI, MQTT, sensors, relays, OLED, or read/write NVS configuration.

## Hardware

- ESP32 classic board
- WS2812B chain: 3 modules × 64 pixels = 192 pixels
- Data input: GPIO27
- LED supply: the dock's existing regulated 5 V supply
- ESP32 GND and LED-supply GND must be common

Brightness is set to 20/255 (about 7.8%).

## Flash

Download artifact `led-matrix-test-gpio27-app-only` from the successful GitHub Actions run. Flash `firmware.bin` as an application image at offset `0x40000`:

```sh
python -m esptool --chip esp32 --port PORT write-flash 0x40000 firmware.bin
```

Replace `PORT` with the ESP32 serial port. This app-only update leaves the bootloader, partition table, and NVS configuration partition intact. Disconnect the dock's external 5 V supply before connecting USB for flashing. After flashing, disconnect USB, reconnect the dock supply, and observe the LEDs. No Serial Monitor or WebUI is needed.

The offset `0x40000` matches this repository's current partition table. Do not use this image with a different partition table.

## Automatic sequence

The sequence repeats continuously:

1. **Module grouping for 8 seconds:** chain indices 0–63 red, 64–127 green, 128–191 blue. Each group should appear on one physical 8×8 module if the modules are connected consecutively.
2. **Six endpoint markers:** index 0 green, 63 red, 64 green, 127 red, 128 green, 191 red. Each stays on for 2.5 seconds.
3. **Raw chain chase:** one white LED at a time, index 0 through 191, 350 ms per LED.

The chase exposes the actual serial data order without applying any assumed matrix transform. Record the endpoint positions and, if possible, a video of the chase.
