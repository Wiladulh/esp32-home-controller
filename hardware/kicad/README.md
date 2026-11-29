# KiCad project files — Rev A scaffold

This directory contains two native KiCad PCB board documents and their project settings:

- `controller.kicad_pcb` / `controller.kicad_pro`
- `relay_power.kicad_pcb` / `relay_power.kicad_pro`

## Current state

These are **mechanical board-outline scaffolds only**, not electrically complete PCB layouts:
- 100 x 80 mm provisional rectangular outline on each board.
- Four corner reference circles are on `Dwgs.User` only. They are NOT drilled mounting holes.
- No component footprints, pads, nets, copper tracks, vias, solder jumpers, or electrical routing.
- No schematic, ERC/DRC results, drill files, or Gerbers are included.

The 100 x 80 mm dimensions are placeholders to start the two-board arrangement; they are not validated against the Wemos ESP32 module, relay body, HLK-10M05, terminal blocks, enclosure, or standoff hardware.

## Required next design work

1. Replace provisional dimensions with verified component and enclosure measurements.
2. Add actual mounting-hole footprints and confirm the four-hole stack alignment on both boards.
3. Add verified Wemos ESP32 socket/header footprint; do not substitute the ESP8266 D1 mini footprint.
4. Add relay, HLK-10M05, terminal, driver, protection, sensor, touch, LED and inter-board connector footprints from exact manufacturer drawings.
5. Build the schematic and assign real nets/footprints.
6. Complete low-voltage and mains layout with a documented insulation barrier, creepage/clearance review, PE strategy, fuse coordination, copper/current and thermal calculations.
7. Run KiCad ERC and DRC, inspect the board files in KiCad, and only then generate Gerber and drill outputs.

**Do not order fabrication from these scaffold files.** They intentionally contain no functional electrical design and cannot operate any hardware.
