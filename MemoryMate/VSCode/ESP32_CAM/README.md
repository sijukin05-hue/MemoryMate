# MemoryMate — ESP32-CAM PlatformIO AP Stream

This is a standalone PlatformIO project for the AI Thinker ESP32-CAM (OV2640). It is deliberately separate from the ESP32-S3 medication-dispenser firmware.

## Stage 1 scope

- ESP32-CAM creates its own Wi-Fi access point.
- Browser page: \`http://192.168.4.1\`
- MJPEG stream endpoint: \`http://192.168.4.1/stream\`
- No S3 connection, OCR, refill logging, or drawer control is included yet.

## Open in VS Code

Open this folder itself in VS Code:

\`MemoryMate/VSCode/ESP32_CAM/\`

PlatformIO should detect \`platformio.ini\` and install the Espressif32 platform.

## Configure and upload

1. Copy \`include/Secrets.example.h\` to \`include/Secrets.h\`.
2. Change the access-point password in \`Secrets.h\` to a private value of at least 8 characters.
3. Connect the AI Thinker ESP32-CAM using a suitable USB-to-serial programmer.
4. Select the \`memorymate_esp32cam\` PlatformIO environment and upload.
5. Open the PlatformIO Serial Monitor at 115200 baud.
6. Connect a phone or laptop to the SSID printed in the monitor.
7. Browse to \`http://192.168.4.1\`.

## Hardware notes

- This project uses the AI Thinker ESP32-CAM / OV2640 pin map.
- Supply the camera board from a stable 5 V source suitable for its current peaks.
- UART logic must be 3.3 V. Never apply 5 V to an ESP32 GPIO.
- The sketch has not yet been verified on the physical camera board.
