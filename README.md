# CAN Bus Project

Master/Slave CAN-bus control system for an ESP32-S3 touchscreen master unit
and one or more ESP32 slave nodes driving switched device outputs (lights,
fans, etc.), with a desktop app to generate per-slave firmware configs.

## Overview

- **Master** (`CanBusScreen_next_gen_master/`) — ESP32-S3 board with an
  ILI9488 TFT + XPT2046 touch, running an LVGL UI. Discovers slaves over CAN,
  shows one page per slave, and lets the user toggle devices and clear
  faults.
- **Slave** (`CanBusSlave_next_gen/`) — ESP32 board driving up to 5 switched
  outputs with current sensing / overcurrent protection. Responds to
  discovery, reports device state/faults, and answers name-transfer
  requests. This project is the firmware **source of truth**: it is never
  hand-edited per physical unit.
- **SlaveConfigGenerator** (`SlaveConfigGenerator/`) — Electron desktop app
  that copies `CanBusSlave_next_gen` and rewrites only `slave_config.h`
  (slave ID, name, device count/names/current limits) to produce a
  ready-to-flash project per physical slave, without touching firmware
  logic.

## Hardware

**Master**
- Board: ESP32-S3
- Display: ILI9488 480x320 TFT (SPI)
- Touch: XPT2046 resistive touch controller
- CAN: TWAI on GPIO1 (TX) / GPIO2 (RX), 25 kbit/s, `TWAI_MODE_NORMAL`

**Slave**
- Board: ESP32 (classic, e.g. ESP32-D0WD-V3)
- CAN: TWAI on GPIO22 (TX) / GPIO21 (RX), 25 kbit/s, `TWAI_MODE_NORMAL`
- Up to 5 switched device outputs with per-device current sensing
- CAN IDs: master → slave `0x500 + SLAVE_ID`, slave → master `0x580 + SLAVE_ID`

Both ends must use the same TWAI mode (`NORMAL`, not `NO_ACK`) since CAN's
hardware ACK/retry only works when both nodes are real bus participants.

## Repository structure

```
CanBusScreen_next_gen_master/   Master firmware (ESP32-S3, LVGL UI)
CanBusSlave_next_gen/           Slave firmware (ESP32, source of truth)
SlaveConfigGenerator/           Electron app: generates per-slave projects
Documentation/                  Protocol notes, diagrams, hardware references
```

Everything else in this sketchbook folder (other experimental sketches, the
shared Arduino `libraries/` folder, legacy generator, previously-generated
per-slave projects) is intentionally outside this repository — see
`.gitignore`.

## Build instructions

Requires [arduino-cli](https://arduino.github.io/arduino-cli/) with the
`esp32:esp32` core installed, and the Arduino libraries this sketchbook
already has under `libraries/` (LVGL, GFX_Library_for_Arduino,
XPT2046_Touchscreen, ESP32-TWAI-CAN, etc.).

```bash
# Slave (classic ESP32)
arduino-cli compile --fqbn esp32:esp32:esp32 CanBusSlave_next_gen

# Master (ESP32-S3)
arduino-cli compile --fqbn esp32:esp32:esp32s3 CanBusScreen_next_gen_master
```

For the config generator:

```bash
cd SlaveConfigGenerator
npm install
npm start
```

See `SlaveConfigGenerator/README.md` for full usage.

## Flash instructions

Identify each board's serial port first — do not assume; confirm by chip ID:

```bash
arduino-cli board list
esptool --port <port> chip_id   # classic ESP32 vs ESP32-S3 have different chip families
```

Then flash:

```bash
# Slave
arduino-cli upload --fqbn esp32:esp32:esp32 -p <slave_port> CanBusSlave_next_gen

# Master
arduino-cli upload --fqbn esp32:esp32:esp32s3 -p <master_port> CanBusScreen_next_gen_master
```

Open each board's Serial Monitor at **115200 baud** to view debug logs
(`SLAVE_LOG`, `MODEL_LOG`, `CAN_LOG`, `UI_LOG`).

To generate a new physical slave's firmware, use
`SlaveConfigGenerator` rather than copying `CanBusSlave_next_gen` by hand.
