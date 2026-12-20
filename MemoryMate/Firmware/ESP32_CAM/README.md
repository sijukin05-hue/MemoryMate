# MemoryMate ESP32-CAM — AP Live Stream

This is an isolated camera-only firmware test for the AI Thinker ESP32-CAM with OV2640.

## Current scope

- ESP32-CAM starts its own Wi-Fi access point.
- A simple web page is served at \`http://192.168.4.1\`.
- Live MJPEG video is served at \`/stream\`.
- No connection to the ESP32-S3.
- No OCR, refill logging, drawer control, or cloud/hotspot connection in this stage.

## Files

- \`ESP32_CAM.ino\`: camera initialization, AP setup, and HTTP MJPEG stream.
- \`Config.h\`: camera image settings.
- \`Secrets.example.h\`: example AP credentials.

## Arduino IDE setup

1. Use an ESP32 board package that includes the ESP32 camera driver.
2. Select **AI Thinker ESP32-CAM** as the board.
3. Copy \`Secrets.example.h\` to \`Secrets.h\` in this folder.
4. Change the AP password in \`Secrets.h\` to a private password of at least 8 characters.
5. Connect the ESP32-CAM using a suitable USB-to-serial programmer. Use 3.3 V logic for UART signals and a stable 5 V supply for the camera board.
6. Upload the sketch, then open Serial Monitor at 115200 baud.
7. Connect a phone or laptop to the Wi-Fi network printed in Serial Monitor.
8. Open \`http://192.168.4.1\` in a browser.

## Important

- This firmware uses the AI Thinker ESP32-CAM camera pin map. Do not use it for another camera-board layout without changing the pin definitions.
- Never apply 5 V to an ESP32 GPIO pin.
- The camera access point is separate from the S3's Wi-Fi network. A phone/laptop can connect directly to it for this isolated test.
- This firmware has not yet been hardware-tested on the camera board. Verify camera initialization and stable power before proceeding to OCR or S3 integration.
