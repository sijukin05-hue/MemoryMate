# PillMate hardware and pin notes

This document records the current build. A pin marked **provisional** must be checked against the exact development-board schematic before wiring.

## ESP32-S3 N16R8 — main controller

Known components:
- 1.8-inch 128×160 SPI TFT with microSD slot. Owner reports that the display currently works. Controller/driver is not yet identified.
- MAX98357A I2S amplifier.
- INMP441 I2S microphone.

### Existing reported wiring

| S3 GPIO | Module | Signal |
|---:|---|---|
| 4 | MAX98357A | DIN |
| 5 | MAX98357A | BCLK |
| 6 | MAX98357A | LRC / WS |
| 7 | MAX98357A | SD |
| 36 | TFT | SCK |
| 37 | TFT | SDA / MOSI |
| 38 | TFT | A0 / DC |
| 39 | TFT | RESET |
| 40 | TFT | CS |

This is the owner's currently reported, display-tested wiring. Preserve it as the observed working setup; do not silently replace it. However, GPIO36/37 can be associated with octal PSRAM on ESP32-S3R8 module configurations. Confirm the exact module and board schematic, and confirm the display test was performed with PSRAM enabled, before treating this mapping as final for the N16R8 build.

### Proposed additional signals (not yet wired)

| Signal | Candidate GPIO | Status |
|---|---:|---|
| INMP441 DOUT | 13 | Provisional; verify board pinout |
| S3 UART TX to CAM | 17 | Provisional |
| S3 UART RX from CAM | 18 | Provisional |
| TFT SD-card CS | TBD | Only needed if using the card slot |

The INMP441 can potentially share I2S BCLK and WS with the MAX98357A, with separate data lines, if the driver and clock configuration support it. Confirm microphone module pin labels and supply voltage before connecting.

The MAX98357A SD pin is an enable/shutdown control, not an I2S data signal. Confirm its logic requirements and desired pull state.

### ESP32-S3 memory warning

N16R8 commonly denotes 16 MB flash and 8 MB octal PSRAM. On ESP32-S3 designs using octal PSRAM, GPIO35–GPIO37 are used by the memory interface. Board layouts and module variants matter. Check the actual board schematic before assigning any GPIO in this range. The fact that a display test appeared to work should be retained as an observation, but does not replace checking the exact board and PSRAM configuration.

## ESP32-C3 SuperMini — PIR peripheral

| C3 GPIO | Connection | Status |
|---:|---|---|
| 4 | PIR OUT | Proposed; check the exact SuperMini pinout |
| 3V3 or suitable supply | PIR VCC | Depends on the PIR module's rated supply |
| GND | PIR GND | Common ground |

Check the PIR board's supply range and output voltage. Its output must not exceed the C3's 3.3 V GPIO limit. Allow the PIR sensor its startup/stabilisation time before interpreting motion state.

The C3 sends PIR events to the S3 over Wi-Fi; no direct C3-to-S3 signal wire is currently planned.

## AI Thinker ESP32-CAM — camera peripheral

The standard AI Thinker OV2640 camera pin mapping is handled by the camera board/driver. Do not reuse camera-connected GPIOs.

### UART proposal

Possible UART pins if the microSD slot is not used:
- CAM GPIO13: UART RX candidate
- CAM GPIO14: UART TX candidate

These are shared with the microSD interface. Confirm the exact AI Thinker board and do not use the SD card while these pins are assigned to UART.

Cross-connect:
- S3 TX -> CAM RX
- S3 RX <- CAM TX
- GND -> GND

Use 3.3 V logic. Keep the normal programming UART available if possible. The final pin choice must also account for boot strapping, camera operation and how the CAM is programmed.

## Power and speaker notes

- All connected boards need a shared ground when linked by UART.
- Do not power the ESP32-CAM, S3, TFT backlight and speaker amplifier from an overloaded regulator. Check the supply's current capacity and board input requirements.
- MAX98357A speaker outputs are bridge-driven. Connect the speaker only across the amplifier's speaker output terminals, not from either output to GND.
- A speaker marked 5 V / 5 W does not mean the amplifier will necessarily deliver 5 W. Observe the amplifier module's supply and thermal limits.

## Still to identify or verify

- Exact ESP32-S3 development-board manufacturer/model and schematic.
- Whether its N16R8 PSRAM configuration reserves GPIO35–GPIO37.
- TFT controller (for example ST7735 or ST7789), board pin labels, and SD-card CS pin.
- Exact INMP441 breakout pin labels and supply requirements.
- Exact PIR module model, supply range and output voltage.
- Whether the CAM microSD slot is needed. UART on GPIO13/14 would conflict with SD use.
- Power supply arrangement and common-ground plan.
