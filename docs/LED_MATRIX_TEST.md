# Standalone WS2812B 3×8×8 chain test

This test image is isolated from the home-controller application. It does not start Wi-Fi, WebUI, MQTT, sensors, relays, OLED, or read/write NVS configuration.

## Hardware

- ESP32 classic board
- WS2812B chain: 3 modules × 64 pixels = 192 pixels
- Data input: GPIO27
- LED supply: the dock's existing regulated 5 V supply
- ESP32 GND and LED-supply GND must be common

The test uses 8-bit brightness value 20 (about 7.8% of the library's 0–255 scale).

## Flash

Download artifact `led-matrix-test-gpio27-app-only` from the successful GitHub Actions run. Flash its `firmware.bin` as an application image at offset `0x40000`:

```sh
python -m esptool --chip esp32 --port PORT write-flash 0x40000 firmware.bin
```

Replace `PORT` with the ESP32 serial port. This is an app-only update: it does not replace the bootloader, partition table, or erase the NVS configuration partition. Disconnect the dock's external 5 V supply before connecting USB for flashing. After flashing, disconnect USB, reconnect the dock supply, and observe the LEDs. No Serial Monitor or WebUI is needed.

The `0x40000` offset is the application offset used by this repository's current partition layout. Do not use this image with a different partition table.

## Automatic test sequence

The sequence repeats continuously:

1. **Module grouping for 8 seconds:** chain indices 0–63 red, 64–127 green, 128–191 blue. Each 64-pixel color group should appear on one physical 8×8 module if the modules are chained consecutively.
2. **Six endpoint markers:** index 0 green, 63 red, 64 green, 127 red, 128 green, 191 red. Each marker is shown for 2.5 seconds.
3. **Raw chain chase:** one white LED at a time, index 0 through 191, 350 ms per LED. This exposes the actual data order and the serpentine direction without applying any assumed matrix transform.

Record the endpoint positions and, if possible, a video of the chase. The firmware deliberately does not attempt to render digits or infer the panel orientation.
