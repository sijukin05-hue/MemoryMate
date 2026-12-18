# MemoryMate Test Sketch Library

This folder stores standalone hardware tests separately from the main firmware. Keep every sketch in its own Arduino IDE sketch folder, and make the folder name match the `.ino` filename.

## Layout

- `ESP32-S3/` — tests for the main S3 board (Wi-Fi, PSRAM, GPIO, servos, RFID, RTC, display, audio).
- `ESP32-C3/` — tests for the C3 board (Wi-Fi, beepers, sensors).
- `ESP32-CAM/` — camera, Wi-Fi, QR and camera-server tests.
- `MemoryBand/` — wearable-board and sensor tests.

## Versioning rules

1. Do not overwrite a known-good test when making changes. Copy it into a new versioned folder or create a Git commit first.
2. Use names such as `WiFi_AP_Diagnostic_v1` or `Servo_Sweep_v2`.
3. Put the board model, Arduino-ESP32 core version, required libraries, wiring, expected serial output, and test result at the top of each sketch or in a nearby README.
4. Mark a test as **PASS** only after it has been run on the physical board. Otherwise mark it **NOT YET TESTED**.
5. Never put real Wi-Fi passwords, API keys, or other credentials in test sketches. Use placeholders or an ignored local `Secrets.h`.
6. Keep production firmware under `MemoryMate/Firmware`; do not upload test-only code over the production sketch folder.

## Test log template

For each test, record:
- Date
- Board / module
- Arduino-ESP32 core version
- Wiring and connected peripherals
- Result: PASS / FAIL / NOT YET TESTED
- Serial Monitor output or a short summary
- Known limitations
