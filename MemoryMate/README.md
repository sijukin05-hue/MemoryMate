# MemoryMate — hardware, firmware and architecture

MemoryMate is an experimental multi-board assistive-device prototype, originally developed under the name PillMate. The current repository firmware is a foundation for a four-drawer dispenser with a local browser dashboard, motion-event reporting and a wireless camera. It is not a finished or safety-certified medical device.

This document describes what the current sketches actually implement, what hardware has been discussed or individually tested, and what remains uncertain. A wiring idea or a feature in the project plan is not the same as a verified integrated feature.

## 1. System overview

The current firmware is split across three independent Arduino sketches:

| Board | Role in the current firmware | Main link |
|---|---|---|
| ESP32-S3 N16R8 | Main controller; manages the PIR sensor, hosts the local dashboard and currently operates in Wi-Fi AP mode | Hosts MemoryMate access point |
| ESP32-C3 SuperMini | Controller in the **MemoryBand** wearable; not the stationary PIR controller | Wireless link to be documented from the current band firmware |
| AI Thinker ESP32-CAM with OV2640 | Wireless camera; no wired data connection to the S3 is intended | Wireless connection within the current AP-mode design; exact current client/registration behavior must be verified against the active sketch |

A laptop or phone connects to the MemoryMate access point to use the local interface. The active network approach is **AP mode**, not the previous shared-router/phone-hotspot STA arrangement. Do not assume all boards join an external Wi-Fi network.

```text
             Laptop / phone
                   |
          connects to MemoryMate AP
                   |
             ESP32-S3 N16R8
          Main controller + AP
             /           \
        PIR sensor     Dashboard /
        managed by S3   system control

     ESP32-C3 SuperMini        AI Thinker ESP32-CAM
       MemoryBand wearable       Wireless camera
       (not the PIR node)        (wireless link)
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

### MemoryBand controller — ESP32-C3 SuperMini

The ESP32-C3 SuperMini is located in the **MemoryBand wearable**. It is not the stationary PIR controller; the PIR is managed by the ESP32-S3. The exact current MemoryBand peripheral pin map and active C3 firmware behavior must be taken from the latest band sketch and verified wiring, not inferred from the older motion-node prototype.

The repository's `MemoryMate/Firmware/C3_Motion/C3_Motion.ino` is an **older experimental PIR-node sketch**, not an accurate description of the current MemoryBand role. Keep it clearly labelled as legacy/test code until it is replaced by the current MemoryBand firmware.

### Camera — AI Thinker ESP32-CAM (OV2640)

The camera sketch uses the standard AI Thinker ESP32-CAM camera pin map in its source. It initializes the OV2640, joins the same Wi-Fi network, exposes a JPEG capture endpoint and sends its local IP to the S3. It periodically re-registers so the S3 can track whether the camera has been heard from recently.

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
3. Connects to Wi-Fi in **station (STA) mode**, not access-point mode.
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

### ESP32-C3 / MemoryBand firmware

The ESP32-C3 belongs to the MemoryBand wearable. The older `C3_Motion` sketch is a legacy PIR-node experiment and must not be treated as the current band firmware or as the source of the stationary PIR behavior. The S3 manages the PIR. The current MemoryBand C3 sketch needs to be added/identified before the firmware folder can be considered a faithful snapshot of the active hardware.

### ESP32-CAM sketch

Path: `MemoryMate/Firmware/ESP32_CAM/ESP32_CAM.ino`

- Initializes the AI Thinker OV2640 camera using `esp_camera.h`.
- Its networking must be described according to the active AP-mode camera sketch; do not assume it joins an external router/hotspot in STA mode.
- Serves camera output wirelessly; verify the exact active endpoint and registration mechanism against the current sketch before relying on the old `/capture` and registration details.

The camera's S3 IP is also a configuration value and must match the S3's current network address.

### Configuration and credentials

Each board has a `Config.h` and a `Secrets.example.h`. The real local `Secrets.h` file contains the Wi-Fi credentials and must remain untracked/ignored. The C3 and camera also need the S3's current IP address in their configuration. Never put real credentials, private IP screenshots or access tokens into a public issue.

## 4. Build and upload sequence

1. Install Arduino IDE 2.x and the Espressif ESP32 board package.
2. Install the `ESP32Servo` library for the S3 sketch. The camera sketch uses `esp_camera.h` from the ESP32 Arduino core.
3. Configure the S3's AP-mode settings in its local configuration; keep credentials out of Git. Do not assume shared external-network credentials are required.
4. **Do not use the currently checked-in `S3_Main.ino` as the AP-mode upload image**; its Wi-Fi code is still STA mode and is known to be out of sync with the user's current setup.
5. The live setup uses AP mode. The current AP-mode S3 sketch and current MemoryBand/CAM client sketches must be committed before these build steps can be made reproducible.

The active setup is AP mode. The repository's older STA-mode instructions and sketches are historical until replaced with the exact working AP-mode versions.

## 5. Current maturity: implemented versus unverified

**Present in the current sketches (code-level implementation):**
- S3 local HTTP dashboard and JSON status endpoint.
- Four S3 servo outputs with direct angle commands.
- S3-managed PIR is the current hardware responsibility (the checked-in S3 sketch needs to be brought into sync with the live AP-mode firmware).
- ESP32-C3 is the MemoryBand controller (the current band sketch/behavior/pin map still needs to be committed).
- Wireless camera behavior in the current AP-mode arrangement still needs to be verified against its active sketch.
- Basic Wi-Fi reconnect attempts.

**Not yet established as a reliable, integrated physical system:**
- Stable S3 Wi-Fi startup and brownout resolution.
- Repeatable operation of all four servos under their real mechanical load.
- Final TFT pin map/driver and TFT + RC522 operation together.
- Audio playback/phone audio transfer.
- RFID-based workflows.
- RTC/NTP timekeeping and medication scheduling.
- Persistent storage, event history and complete dispensing logic.
- Full end-to-end testing of all three boards on the intended hotspot/network.
- Production safety, reliability, accessibility or medical-device validation.

See [the troubleshooting log](../Documentation/TROUBLESHOOTING.md) for the symptoms and investigations already recorded, and [the three-day debugging plan](../Documentation/THREE_DAY_DEBUG_PLAN.md) for a test sequence.

## 6. Current questions where outside expertise would help

We welcome technically specific alternatives, not just fixes to the existing approach:

1. What measurements and isolation sequence would best identify the S3 brownout during Wi-Fi startup?
2. What is a robust power architecture for four servos plus the S3, with appropriate grounding and transient handling?
3. How would you plan the S3 SPI bus and pin assignments for the TFT and RC522 on an N16R8 board, given the GPIO36/37 concern?
4. What is a robust way to link the MemoryBand's ESP32-C3 to the S3 in the current AP-mode architecture?
5. What are the likely weak points in the ESP32-CAM wireless link when the S3 is hosting the access point?

If you suggest a change, please explain the reason, trade-offs, extra parts/software, and a practical way to test it. A schematic, datasheet, example project or measured result is especially helpful.

## 7. Safety and privacy

MemoryMate is an experimental prototype and must not be relied on as the sole medication reminder or dispensing method. Use inert test loads during development, not actual medication. Test mechanisms unloaded before connecting linkages or drawer loads. Disconnect power before changing wiring, verify module voltage limits and pinouts, and use an appropriately rated external supply for servos.

The current dashboard and board-to-board HTTP endpoints are plain HTTP and have no authentication. They are intended only for a trusted local test network. Do not expose them directly to the public internet or forward their ports. Do not commit Wi-Fi passwords, API keys, tokens or private user information.
