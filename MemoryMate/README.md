# MemoryMate — hardware, firmware and architecture

MemoryMate is an experimental multi-board assistive-device prototype, originally developed under the name PillMate. The current repository firmware is a foundation for a four-drawer dispenser with a local browser dashboard, motion-event reporting and a wireless camera. It is not a finished or safety-certified medical device.

This document describes what the current sketches actually implement, what hardware has been discussed or individually tested, and what remains uncertain. A wiring idea or a feature in the project plan is not the same as a verified integrated feature.

## 1. System overview

The current firmware is split across three independent Arduino sketches:

| Board | Role in the current firmware | Main link |
|---|---|---|
| ESP32-S3 N16R8 | Main controller; manages the PIR sensor; hosts the local dashboard/AP; controls four servo outputs and coordinates the camera | Wi-Fi access-point (AP) mode |
| ESP32-C3 SuperMini | Controller for the wearable MemoryBand; it is not the stationary PIR node | Wireless link to the S3; exact current band data/protocol must be documented from the active sketch |
| AI Thinker ESP32-CAM with OV2640 | Captures JPEG images, serves them over HTTP and periodically registers its IP with the S3 | Wi-Fi + HTTP |

The current network setup is **AP mode**, not the shared-router/phone-hotspot STA arrangement described in older notes. The S3 manages the PIR sensor directly. The C3 is part of the wearable MemoryBand. The ESP32-CAM remains wireless; it has no wired data connection to the S3. The exact AP host/client association and current C3-to-S3 band protocol should be kept aligned with the active sketches.

```text
             Laptop / phone browser
                      |
              HTTP dashboard request
                      |
                2.4 GHz Wi-Fi
          _________|___________
         |         |           |
      ESP32-S3  ESP32-C3   ESP32-CAM
      N16R8     SuperMini   AI Thinker
      Main      PIR node    OV2640
         |         |           |
      4 servo   Motion HTTP   JPEG HTTP
      signals   event POST   /capture
         |         |           |
      Drawers   PIR sensor   Camera
```

The diagram shows the current firmware roles, not a claim that the complete system has passed an end-to-end test. A hotspot may isolate its connected clients; if so, the boards may receive internet/Wi-Fi connectivity but still fail to reach one another locally.

## 2. Hardware inventory and known connections

### Main controller — ESP32-S3 N16R8

The S3 is intended to host the dashboard and coordinate the other boards.

| Peripheral | Signal | GPIO / connection | Evidence and status |
|---|---|---:|---|
| Servo 1 | Signal | GPIO 15 | Current firmware assignment; verify with unloaded test |
| Servo 2 | Signal | GPIO 16 | Current firmware assignment; verify with unloaded test |
| Servo 3 | Signal | GPIO 17 | Current firmware assignment; verify with unloaded test |
| Servo 4 | Signal | GPIO 18 | Current firmware assignment; verify with unloaded test |
| 1.8-inch red TFT, 128×160 V1 | SCK | GPIO 36 | Reported working in a standalone display test |
| TFT | MOSI / SDA | GPIO 37 | Reported working in a standalone display test |
| TFT | DC / A0 | GPIO 38 | Reported working in a standalone display test |
| TFT | RESET | GPIO 39 | Reported working in a standalone display test |
| TFT | CS | GPIO 40 | Reported working in a standalone display test |
| MAX98357A I2S amplifier | DIN | GPIO 4 | Wiring discussed; firmware integration not verified |
| MAX98357A | BCLK | GPIO 5 | Wiring discussed; firmware integration not verified |
| MAX98357A | LRC / WS | GPIO 6 | Wiring discussed; firmware integration not verified |
| MAX98357A | SD / enable | GPIO 7 | Wiring discussed; firmware integration not verified |

**TFT caveats:** the display was reported working with the GPIO 36–40 mapping above, but the exact controller/driver library has not been recorded in this firmware. GPIO 36/37 were later reconsidered because of the N16R8 octal-PSRAM configuration. Do not assume that the earlier mapping is the final integrated pin plan. The TFT's SD-card slot chip-select pin is not confirmed; SD mounting/logging is not implemented.

**Audio caveats:** a MAX98357A module and a 5 V, 5 W speaker have been discussed. The I2S wiring above is a proposed connection, not a verified playback system. An earlier INMP441 microphone idea was abandoned in favour of RFID; microphone capture is not part of the current plan. The immediate audio requirement was to fetch/play audio from the phone rather than store it in LittleFS, because playback after the phone disconnects is not required. That streaming path is not yet implemented in this firmware foundation.

### Wearable controller — ESP32-C3 SuperMini

| Peripheral | Signal | GPIO | Evidence and status |
|---|---|---:|---|
| PIR sensor | OUT | GPIO 4 | Current C3 firmware configuration; verify against the physical wiring |

The C3 belongs to the wearable MemoryBand. It does **not** host the stationary PIR sensor; the S3 manages that sensor. The precise current MemoryBand peripherals, GPIO assignments and wireless message format must be confirmed against the active band firmware before documenting them. The older `C3_Motion` sketch in this repository is a stale prototype and must not be treated as the current band firmware.

### Camera — AI Thinker ESP32-CAM (OV2640)

The camera sketch uses the standard AI Thinker ESP32-CAM camera pin map in its source. It initializes the OV2640 and communicates wirelessly with the S3 using the current AP-mode network. The existing registration/JPEG HTTP code is a previous STA-mode implementation and must be updated and tested for the current AP arrangement before being considered current.

The camera pin map is defined in `MemoryMate/Firmware/ESP32_CAM/ESP32_CAM.ino`; do not reuse those camera GPIOs for unrelated peripherals. The board's power stability and current physical condition still need to be established by isolated testing.

### Other planned or discussed hardware

- **RC522 RFID reader:** added to the physical prototype, but the exact current S3 pin map and stable combined TFT/RFID configuration are not established in the current firmware. A watchdog reset (`RTCWDT_RTC_RST`) was reported during an RFID/display test. No unverified pin map is published here.
- **DS1302 RTC:** considered for timekeeping, with NTP as a possible network time source/backup. Final design and integration are not confirmed.
- **MemoryBand:** an ADXL345 accelerometer was identified for possible future wearable integration, but this work was deferred and is not in the current three-board firmware.
- **Power:** a brownout was observed on the S3 during Wi-Fi startup, including a test with other peripherals disconnected. Root cause has not been identified. Servo motors require an appropriately rated external supply; never power them from an ESP32 GPIO or 3.3 V output.

## 3. Firmware and software architecture

All current board firmware is written as Arduino sketches for the Espressif ESP32 Arduino core.

### ESP32-S3 main sketch

Path: `MemoryMate/Firmware/S3_Main/S3_Main.ino`

The S3 sketch currently:

1. Starts Serial at 115200 baud before its startup messages.
2. Attaches four servo objects using the pin and pulse-range constants in `Config.h`, then commands an initial 90° position.
3. Uses the current **Wi-Fi AP-mode** architecture (the checked-in sketch still needs its networking implementation brought into line with this documented current setup).
4. Starts an HTTP server on port 80 and attempts to start mDNS using the configured hostname.
5. Serves a browser dashboard with system status, four servo sliders, a camera snapshot action and the latest motion-event information.
6. Accepts motion-event POSTs from the C3.
7. Accepts camera registration POSTs and marks the camera offline when its registration heartbeat becomes stale.
8. Retries Wi-Fi connection attempts from the main loop if disconnected.

Current HTTP routes:

| Method | Route | Purpose |
|---|---|---|
| GET | `/` | Serve the local dashboard |
| GET | `/api/status` | Return S3 IP, camera status and motion-event status |
| POST | `/api/servo?index=N&angle=A` | Set one servo (index 0–3, angle 0–180) |
| POST | `/api/motion` | Receive a motion event from the C3 |
| POST | `/api/camera/register` | Receive the camera's IP address |
| GET | `/api/camera` | Return whether the camera registration is still fresh and its IP |

The dashboard requests status periodically and asks the camera directly for a JPEG at `http://<camera-ip>/capture`. The current servo endpoint writes the requested angle directly; it does not implement a medication schedule, drawer sequencing, calibrated per-drawer limits or safety interlocks.

### ESP32-C3 motion sketch

Path: `MemoryMate/Firmware/C3_Motion/C3_Motion.ino`

- Connects to Wi-Fi in station mode.
- Reads the PIR input configured in `Config.h`.
- Detects a LOW-to-HIGH transition.
- Sends a JSON HTTP POST to the S3's `/api/motion` route.
- Uses a 5-second event cooldown and retries Wi-Fi after disconnection.

The S3 IP address is a configuration value in the C3's `Config.h`. The placeholder must be replaced with the actual current S3 IP on the test network.

### ESP32-CAM sketch

Path: `MemoryMate/Firmware/ESP32_CAM/ESP32_CAM.ino`

- Initializes the AI Thinker OV2640 camera using `esp_camera.h`.
- Connects to Wi-Fi in station mode.
- Serves a plain-text root page and a JPEG endpoint at `/capture`.
- Sends its IP address to the S3's `/api/camera/register` route.
- Re-registers periodically while connected.

The camera's S3 IP is also a configuration value and must match the S3's current network address.

### Configuration and credentials

Each board has a `Config.h` and a `Secrets.example.h`. The real local `Secrets.h` file contains the Wi-Fi credentials and must remain untracked/ignored. The C3 and camera also need the S3's current IP address in their configuration. Never put real credentials, private IP screenshots or access tokens into a public issue.

## 4. Build and upload sequence

1. Install Arduino IDE 2.x and the Espressif ESP32 board package.
2. Install the `ESP32Servo` library for the S3 sketch. The camera sketch uses `esp_camera.h` from the ESP32 Arduino core.
3. In each board folder, copy `Secrets.example.h` to a local `Secrets.h` and enter the same 2.4 GHz network credentials. Do not commit the real file.
4. Select the correct board/port and upload `S3_Main/S3_Main.ino`.
5. Open Serial Monitor at 115200 baud and note the S3's current IP.
6. Put that IP into `S3_IP` in the C3 and camera `Config.h` files.
7. Upload the C3 sketch and the ESP32-CAM sketch to their respective boards.
8. Connect the browser device to the same local network and open the S3 IP address.

The current design uses AP mode. The checked-in firmware and example configuration files still contain older STA-mode settings and must be updated before a public release or a fresh firmware upload. Do not follow the old shared-hotspot setup instructions.

## 5. Current maturity: implemented versus unverified

**Present in the current sketches (code-level implementation):**
- S3 local HTTP dashboard and JSON status endpoint.
- Four S3 servo outputs with direct angle commands.
- C3 PIR edge detection and HTTP event reporting.
- Wireless camera IP registration and JPEG capture endpoint.
- Basic Wi-Fi reconnect attempts.

**Not yet established as a reliable, integrated physical system:**
- Stable S3 Wi-Fi startup and brownout resolution.
- Repeatable operation of all four servos under their real mechanical load.
- Final TFT pin map/driver and TFT + RC522 operation together.
- Audio playback/phone audio transfer.
- RFID-based workflows.
- RTC/NTP timekeeping and medication scheduling.
- Persistent storage, event history and complete dispensing logic.
- Full end-to-end testing of all three boards in the current AP-mode topology.
- Production safety, reliability, accessibility or medical-device validation.

See [the troubleshooting log](../Documentation/TROUBLESHOOTING.md) for the symptoms and investigations already recorded, and [the three-day debugging plan](../Documentation/THREE_DAY_DEBUG_PLAN.md) for a test sequence.

## 6. Current questions where outside expertise would help

We welcome technically specific alternatives, not just fixes to the existing approach:

1. What measurements and isolation sequence would best identify the S3 brownout during Wi-Fi startup?
2. What is a robust power architecture for four servos plus the S3, with appropriate grounding and transient handling?
3. How would you plan the S3 SPI bus and pin assignments for the TFT and RC522 on an N16R8 board, given the GPIO36/37 concern?
4. What is the best wireless link between the MemoryBand's C3 and the S3-hosted AP for the wearable's current data needs?
5. What are the likely weak points in the ESP32-CAM registration/snapshot approach, especially on a phone hotspot?

If you suggest a change, please explain the reason, trade-offs, extra parts/software, and a practical way to test it. A schematic, datasheet, example project or measured result is especially helpful.

## 7. Safety and privacy

MemoryMate is an experimental prototype and must not be relied on as the sole medication reminder or dispensing method. Use inert test loads during development, not actual medication. Test mechanisms unloaded before connecting linkages or drawer loads. Disconnect power before changing wiring, verify module voltage limits and pinouts, and use an appropriately rated external supply for servos.

The current dashboard and board-to-board HTTP endpoints are plain HTTP and have no authentication. They are intended only for a trusted local test network. Do not expose them directly to the public internet or forward their ports. Do not commit Wi-Fi passwords, API keys, tokens or private user information.
