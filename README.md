# PillMate

PillMate is a multi-board medication-assistance project. This repository contains the existing pillbox and pillstrap firmware, plus the developing integrated-device architecture.

## Hardware in the current integration plan

- **ESP32-S3 N16R8** — central controller, local HTTP API, display and audio.
- **ESP32-C3 SuperMini** — PIR sensor peripheral.
- **AI Thinker ESP32-CAM (OV2640)** — camera peripheral.
- **1.8-inch 128×160 SPI TFT** — tested working by the project owner; controller not yet identified.
- **MAX98357A** — I2S audio amplifier.
- **INMP441** — I2S digital microphone.
- **5 V / 5 W speaker** — audio output.

## Repository layout

```text
PillMate-code/
├── Gemini_pillbox_final_v5.1/    # Existing pillbox firmware
├── Gemini_pillstrap_final_v3/    # Existing pillstrap firmware
├── docs/
│   ├── ARCHITECTURE.md
│   └── HARDWARE.md
└── README.md
```

New integrated firmware should be added in separate board-specific folders after pin assignments and interfaces are verified. Existing working firmware is retained.

## Current integration direction

- Phone hotspot provides the local 2.4 GHz Wi-Fi network for demonstrations.
- ESP32-S3 is the central server and coordinator.
- ESP32-C3 reports PIR events to the S3 over Wi-Fi.
- ESP32-CAM is planned to communicate with the S3 over a wired UART link, subject to confirming the exact pins and leaving its microSD interface unused.
- Laptop opens the S3-hosted dashboard/API over the same local network.
- Internet access is not required for local board-to-board communication.

## Status

This is an integration plan, not a claim that all functions are implemented. See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) and [docs/HARDWARE.md](docs/HARDWARE.md) for decisions and items still to verify.

## Security

Do not commit real Wi-Fi passwords, API keys, private user data, or personal medical information. Keep credentials in a local, untracked configuration file or enter them through a setup interface.
