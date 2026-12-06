# PillMate integrated architecture

## Agreed topology

The phone's 2.4 GHz hotspot is the local network during school demonstrations. The ESP32-S3 is the central server. The laptop is a dashboard client and is not required for the embedded system to operate.

### Links

| From | To | Transport | Purpose |
|---|---|---|---|
| ESP32-C3 | ESP32-S3 | Wi-Fi + HTTP | PIR state/events and device status |
| ESP32-CAM | ESP32-S3 | Planned UART | Camera commands, status and image data |
| Laptop | ESP32-S3 | Wi-Fi + HTTP | Dashboard and diagnostics |
| ESP32-S3 | TFT | SPI | User interface |
| ESP32-S3 | MAX98357A | I2S | Audio output |
| INMP441 | ESP32-S3 | I2S | Microphone input |

The S3 and INMP441 may share BCLK and WS/LRCLK only if the selected I2S driver configuration supports the required full-duplex/shared-clock arrangement. Keep microphone DOUT and amplifier DIN on separate data pins.

## Why use UART for the nearby camera?

A wired UART link avoids requiring the camera board to join the phone hotspot and avoids dependence on hotspot client-to-client routing for camera traffic. It is suitable for commands, status and JPEG byte streams at a modest distance.

UART wiring is crossed:
- S3 TX -> CAM RX
- S3 RX <- CAM TX
- S3 GND <-> CAM GND

Both boards use 3.3 V UART logic. Do not connect 5 V UART signals to ESP32 GPIO. Do not connect the two boards' 5 V rails together as a substitute for a common ground.

The AI Thinker ESP32-CAM uses GPIO1/GPIO3 for its normal UART0 programming/logging interface. GPIO13/GPIO14 are possible UART alternatives only if the microSD slot is not used and the exact board pinout is confirmed. Do not wire anything until this is checked. GPIO12 and other strapping pins require extra care.

A future implementation should use a framed protocol with message type, payload length, sequence number and checksum. JPEG transfers should be chunked and acknowledged; do not try to place an entire image into a single small JSON message.

## HTTP API plan on the S3

| Route | Method | Purpose |
|---|---|---|
| /api/health | GET | Server health |
| /api/status | GET | Registered device status |
| /api/event | POST | Receive C3 events |
| /api/config | GET | Peripheral configuration |
| /api/camera/request | POST | Ask CAM to capture |
| /api/display | POST | Update display state |
| /api/audio | POST | Request audio action |

The final camera transport will be UART, so camera-specific HTTP routes are not required for the CAM itself. The laptop may still request a capture through the S3, which forwards the command over UART.

## Reliability rules

- Each peripheral identifies itself at startup.
- Include a sequence number and event timestamp/tick count in messages.
- Acknowledge received messages.
- Retry transient failures with a bounded retry policy.
- Buffer important events when the S3 is temporarily unavailable.
- Use heartbeat/status messages to identify disconnected peripherals.
- Keep sensor sampling, network handling, display updates and audio playback non-blocking.
- Do not treat a PIR motion event as proof that medication was taken.

## Hotspot considerations

All Wi-Fi devices must join the same 2.4 GHz network. Some phone hotspots isolate clients or prevent local device-to-device traffic. Test laptop-to-S3 and C3-to-S3 connectivity on the actual phone before relying on it for a presentation.

Use the S3's printed IP address initially. mDNS names such as pillmate.local are optional and may not resolve through every phone hotspot.

## Planned firmware layout

```text
Firmware/
├── ESP32_S3/
├── ESP32_C3/
└── ESP32_CAM/
Common/
Website/
```

Only add code to these folders after it has been checked against the final pin map and compiled for the selected Arduino-ESP32 core version.
