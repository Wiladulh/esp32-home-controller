# Hardware Rev A — ESP32 Home Controller

Status: design baseline. Not released for fabrication.

## Architecture

Two stacked PCBs:
- Controller PCB (top): docking headers for Wemos D1 mini ESP32, four TTP223 inputs, DHT11/DHT22 header, eight status LEDs, board-to-board connector, four standoffs.
- Relay/power PCB (bottom): four Songle SRD-05VDC relays, four low-side coil drivers with flyback suppression, HLK-10M05 AC/DC module, mains input/output terminals, fuse/protection, board-to-board connector, four standoffs.

Mains and SELV areas must be physically segregated. Keep copper, tracks, vias, mounting hardware and accessible solder points outside the required creepage/clearance barrier. Protective earth is a separate terminal and must never be switched by the relays.

## Confirmed component choices

- Relay: Songle SRD-05VDC, four channels. Exact suffix/coil variant must match the purchased relay before final footprint and coil-driver sizing.
- AC/DC: Hi-Link HLK-10M05, nominal 5 V output.
- Touch: four TTP223 modules.
- Temperature/humidity: DHT11 or DHT22, 3-pin connector (3V3, DATA, GND).
- Indicators: four red + four green LEDs, one pair per relay. These indicate commanded output state, not proof that a load is energized.
- Controller: existing Wemos D1 mini ESP32 module; USB flashing is done after removing the module from its socket.

## Initial GPIO allocation

| Function | GPIO |
|---|---:|
| Relay 1–4 | 16, 17, 18, 19 |
| TTP223 1–4 | 21, 22, 23, 25 |
| DHT DATA | 4 |
| 74HC595 DATA / CLOCK / LATCH | 26 / 27 / 32 |
| Spare | 33 |

The 74HC595 provides eight LED control outputs so the eight indicators do not consume eight ESP32 pins. Firmware support for the shift register is required; the current firmware does not yet implement this LED driver. GPIO mapping in WebUI must match the PCB routing. Do not assign a GPIO to two active functions.

Fan mode uses three of the four physical relay channels as speed outputs. In that mode, the corresponding three relay entries must be disabled in the independent-relay configuration because the current firmware GPIO validator treats fan speed pins and relay pins as conflicting owners. Firmware's existing 500 ms break-before-make fan transition must be preserved.

## Mains terminal arrangement

Preserve the seven requested terminal positions with correct AC naming:
1. L-IN
2. N-IN
3. L-OUT1
4. L-OUT2
5. L-OUT3
6. L-OUT4
7. N-OUT (common neutral)

Add a separate PE terminal where the installation/enclosure requires protective earth. AC terminals must not be marked + or −.

Default switched output uses COM and NO; NC is unused. The relay contact feed and any selectable solder bridges are confined to the mains area. No jumper may connect mains to 5 V/3.3 V circuitry.

## Electrical constraints

- Never drive SRD relay coils directly from ESP32 GPIO. Use one transistor/MOSFET driver and flyback diode per coil.
- HLK-10M05 output powers the Wemos 5 V input rail and low-voltage circuitry. It must not feed the Wemos 3V3 pin.
- Provide mains input fuse/protection and follow the exact HLK module datasheet and applicable insulation/spacing requirements.
- The nominal 10 A relay contact marking is not a blanket 10 A rating for LED inrush, incandescent cold-filament inrush, motors or fan loads. Final channel current limits require load-specific derating, terminal ratings, copper/thermal analysis and protection coordination.
- Four channels at 10 A each would imply a 40 A common-feed design; do not assume the board's common input, terminal or copper can carry this. Actual expected lamp loads are approximately 25 W each, but inrush still matters.
- HLK 5 V/2 A capacity must be checked against ESP32 Wi-Fi peaks, all relay coils, LEDs and logic under worst-case operation.

## Mechanical / fabrication gates

The Wemos socket footprint must be checked against the exact physical ESP32 board revision. The available official Wemos D1 mini schematic found during audit is for the ESP8266 D1 mini and must not be reused as an ESP32 pinout. The first layout will use a replaceable socket/header interface and must be dimension-checked before fabrication.

Before Gerber release: verify exact relay and HLK footprints against purchased parts; complete schematic/ERC and PCB/DRC; calculate mains creepage/clearance and copper current capacity; verify fuse, terminal, enclosure and PE arrangement; inspect both boards and board-to-board alignment. No Gerber should be treated as safe or production-ready until those checks pass.
