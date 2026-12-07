# MemoryMate

This repository contains the MemoryMate project firmware and earlier product prototypes.

## Current firmware

The current three-board firmware foundation is in [MemoryMate](./MemoryMate/README.md):

- ESP32-S3 N16R8 main controller and local dashboard
- ESP32-C3 SuperMini PIR motion node
- Wireless AI Thinker ESP32-CAM / OV2640

The ESP32-CAM communicates with the S3 over the same local Wi-Fi network; it has no wired data connection to the S3.

## Hardware notes

The 1.8-inch 128x160 V1 TFT has been tested working on the S3 using GPIO 36 (SCK), 37 (MOSI/SDA), 38 (DC/A0), 39 (RESET), and 40 (CS). The TFT driver/UI and SD-card support are documented as pending firmware integration because the exact controller and SD chip-select have not yet been recorded.

## Existing prototypes

The original Gemini pillbox and pillstrap firmware folders are retained at the repository root as historical project code. New MemoryMate development belongs in the MemoryMate folder.

## Credentials

Do not commit Wi-Fi credentials. Follow the local Secrets.example.h instructions in the MemoryMate firmware README.
