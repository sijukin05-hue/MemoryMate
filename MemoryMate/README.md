# MemoryMate

MemoryMate is the renamed project formerly called PillMate. The older product firmware folders at the repository root are intentionally preserved.

## Current three-board architecture

- **ESP32-S3 N16R8:** main controller, local HTTP dashboard, four servo outputs, receives C3 motion events, registers and monitors the camera.
- **ESP32-C3 SuperMini:** PIR motion detector; reports motion events to the S3 over Wi-Fi.
- **AI Thinker ESP32-CAM (OV2640):** wireless camera; joins the same 2.4 GHz hotspot, registers its IP with the S3, and serves JPEG snapshots over HTTP.
- **Laptop:** opens the S3 dashboard from a browser on the same local network.

The ESP32-CAM has no wired data connection to the S3. It only needs suitable power and ground. Camera images travel over Wi-Fi.

## Hardware status and pin map

### ESP32-S3

| Peripheral | Signal | GPIO | Status |
|---|---|---:|---|
| Servo 1–4 | Signal | 15, 16, 17, 18 | Current servo test assignment |
| 1.8-inch TFT, 128x160 V1 | SCK | 36 | Display tested working |
| TFT | SDA/MOSI | 37 | Display tested working |
| TFT | A0/DC | 38 | Display tested working |
| TFT | RESET | 39 | Display tested working |
| TFT | CS | 40 | Display tested working |
| MAX98357A | DIN | 4 | From wiring discussion; integration pending |
| MAX98357A | BCLK | 5 | From wiring discussion; integration pending |
| MAX98357A | LRC | 6 | From wiring discussion; integration pending |
| MAX98357A | SD/EN | 7 | From wiring discussion; integration pending |
| INMP441 | DOUT | 13 | From wiring discussion; integration pending |
| INMP441 | BCLK | 5 | Shared I2S clock proposed; verify actual wiring |
| INMP441 | WS | 6 | Shared I2S clock proposed; verify actual wiring |

**Display note:** The user has tested the red 1.8-inch 128x160 V1 TFT and confirmed that it works on GPIO 36–40. Its exact controller/library and SD-slot chip-select pin have not yet been recorded. The firmware foundation documents the working display wiring without guessing a driver or SD-CS pin.

### ESP32-C3

| Peripheral | Signal | GPIO |
|---|---|---:|
| PIR | OUT | 4 |

### ESP32-CAM

AI Thinker ESP32-CAM / OV2640 standard camera pin map is defined in its sketch. Do not repurpose camera pins.

## Wi-Fi credentials

Each board's Config.h includes Secrets.h. For each board:

1. Copy Secrets.example.h to Secrets.h in that board's folder.
2. Put the same 2.4 GHz hotspot SSID and password in Secrets.h.
3. Never commit Secrets.h. It is excluded by .gitignore.
4. Upload the S3 first and read its IP address in Serial Monitor.
5. Put that S3 IP in the C3 and CAM Config.h files.

Do not paste real Wi-Fi credentials into GitHub, chat, screenshots, or a public repository.

## Upload order

1. Firmware/S3_Main/S3_Main.ino
2. Read the S3 IP from Serial Monitor.
3. Set S3_IP in Firmware/C3_Motion/Config.h and Firmware/ESP32_CAM/Config.h.
4. Upload Firmware/C3_Motion/C3_Motion.ino.
5. Upload Firmware/ESP32_CAM/ESP32_CAM.ino.
6. Open the S3 IP address in a browser connected to the same hotspot.

All devices must be on the same 2.4 GHz network. Some phone hotspots isolate connected clients; if the boards cannot reach each other, use a network that allows local client-to-client traffic.

## Arduino IDE requirements

- Espressif ESP32 board package
- ESP32Servo library for the S3 sketch
- esp_camera.h supplied by Espressif's ESP32 Arduino core for the AI Thinker camera

## Implemented in this firmware foundation

- S3 Wi-Fi connection and local HTTP dashboard
- Four individual servo position controls
- C3 PIR rising-edge event reporting over Wi-Fi
- Wireless camera IP registration / heartbeat
- Camera JPEG capture endpoint
- Dashboard camera snapshot request

## Not yet implemented / not yet validated

- TFT display driver and UI integration (the display itself has been tested working)
- SD-card mounting and logging (SD-CS pin not yet confirmed)
- INMP441 microphone capture
- MAX98357A audio playback
- Voice recognition
- Medication scheduler and final dispensing workflow
- Persistent event storage
- Full compile and on-hardware integration test

This repository update is a firmware foundation, not a claim that every product feature is complete. Test servo outputs with the mechanism unloaded and verify power wiring before connecting mechanical loads.

## Electrical safety

- Never power servos from an ESP32 GPIO or 3.3 V pin.
- Use a suitably rated regulated external servo supply and connect its ground to S3 ground.
- The MAX98357A speaker output is bridge-tied; neither speaker terminal is ground.
- Verify the exact board pinout and avoid changing the already-tested TFT wiring without a reason.
