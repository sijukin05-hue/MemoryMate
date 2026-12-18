# MemoryMate troubleshooting and investigation log

This document records issues raised during development, what has been tried or decided, and what remains to be verified. It deliberately distinguishes a design decision from a proven hardware fix.

**Status meanings**
- **Observed:** the symptom was reported.
- **Investigated:** a diagnostic or isolation step was attempted.
- **Decision:** an approach was selected, but that does not prove the complete system works.
- **Unverified:** needs another controlled test.
- **Verified:** only use after the fix has passed a repeatable physical test.

## ESP32-S3 N16R8

### Current Wi-Fi architecture: AP mode
- **Current correction:** the project is currently using Wi-Fi AP mode, not a shared router/phone-hotspot STA arrangement.
- **Board roles:** the S3 is the main controller and manages the PIR sensor; the C3 is in the wearable MemoryBand.
- **Repository mismatch:** checked-in S3, C3 and camera sketches still include older STA-mode/PIR-node assumptions. They are historical code until updated and tested against the current AP-mode topology.
- **Status:** documentation corrected; firmware alignment and end-to-end AP-mode validation remain outstanding. Do not follow old instructions that tell all boards to join the same external hotspot.

### Brownout during Wi-Fi startup
- **Observed:** serial output included `E BOD: Brownout detector was triggered`, including a test where other peripherals were disconnected.
- **Investigated:** power supply adequacy and isolation from other loads were considered.
- **Status:** root cause not confirmed. A fast-charger label alone does not establish that the board receives a stable voltage at its input under transient load. Measure voltage at the board during startup using appropriate test equipment; check cable, connector, regulator and supply behaviour. Do not disable brownout protection as a substitute for fixing the power issue.

### Serial Monitor output before initialization
- **Observed:** messages were expected before Serial Monitor was ready.
- **Code-level correction:** initialize serial at the beginning of `setup()` before any print calls; avoid global-scope print statements and put startup diagnostics after initialization.
- **Status:** code requirement identified. Verify the current sketch has no serial output before initialization and test with the actual upload/monitor sequence.

### TFT pin conflicts and display integration
- **Observed:** the red 1.8-inch 128x160 V1 SPI TFT was reported working with SCK=36, MOSI/SDA=37, DC=38, RESET=39, CS=40.
- **Investigated:** GPIO36/37 use was reconsidered because of the S3 N16R8 octal PSRAM configuration.
- **Status:** original display test was reported working, but the alternative pin mapping and full firmware integration are not yet confirmed. Identify the exact TFT controller and library before changing driver code. Record SD-card CS separately; do not guess it.

### RC522 RFID + TFT reboot
- **Observed:** an `RTCWDT_RTC_RST` reset was reported after an RFID/display test.
- **Investigated:** pin conflicts and combined peripheral startup were suspected.
- **Status:** root cause unconfirmed. Test the RC522 alone, TFT alone, then both together; record wiring, power, SPI bus settings and complete boot log for each test. Check that all SPI devices have distinct chip-select pins and that the selected S3 pins are valid for the exact board.

### Servo control and calibration
- **Observed:** earlier servo tests used GPIO15/16/17/18; a prior 47/48 assignment did not produce expected movement and showed low stepping voltage.
- **Investigated:** individual pin control, gradual movement and external power considerations.
- **Status:** use the current test sketch to validate one servo at a time, with the mechanism unloaded. Confirm signal pin, supply voltage under load and common ground. Servo power must not come from an ESP32 GPIO or 3.3 V pin.

### Audio and filesystem design
- **Decision:** avoid LittleFS/onboard audio storage for the immediate prototype; fetch/play audio from the phone because playback after the phone disconnects is not currently required.
- **Status:** this is a requirements trade-off, not a completed audio implementation. Validate the chosen streaming path, buffering and reconnect behaviour separately. MAX98357A wiring and playback integration remain to be verified.

## ESP32-C3 SuperMini — MemoryBand

- **Current architecture correction:** the C3 is located in the wearable MemoryBand. It is not the stationary PIR controller.
- **PIR ownership:** the ESP32-S3 manages the PIR sensor. Its exact GPIO and current wiring must be taken from the active S3 hardware setup; do not infer it from the old C3 sketch.
- **Repository mismatch:** `C3_Motion` is an older PIR-node prototype and is not an accurate representation of the current MemoryBand firmware.
- **Status:** document the C3's current band peripherals, pin map and message protocol only after checking the active band sketch and physical wiring.

## AI Thinker ESP32-CAM

### Wireless camera communication
- **Current network mode:** AP mode, not shared external Wi-Fi/STA mode.
- **Decision:** no wired S3-to-CAM data link is intended.
- **Repository mismatch:** the checked-in camera sketch still uses STA-mode association and must be updated to the actual AP-mode topology before it can be treated as current.
- **Status:** validate power stability, camera initialization, AP association, registration and snapshot retrieval as separate steps.

### Possible damage after voltage applied to IO15
- **Observed:** concern was raised that the camera board may have been damaged after 5 V was connected to IO15.
- **Status:** unconfirmed. Do not assume the board is working or damaged without safe inspection and isolated testing. Never repeat an out-of-spec voltage test.

## System-level decisions and open questions

- **Network:** the current setup uses Wi-Fi AP mode. Older notes about all boards joining a phone hotspot are not the current topology.
- **Board roles:** S3 is main controller and manages PIR; C3 is in the MemoryBand; ESP32-CAM is the wireless camera. Keep diagrams and code aligned with the hardware actually being tested.

- **Timekeeping:** DS1302 RTC and NTP-with-backup were discussed. The final timekeeping design remains to be validated.
- **MemoryBand:** ADXL345 was identified for possible future use, but its integration was deferred.
- **Full integration:** TFT UI, RFID, audio, scheduler, persistent event storage and complete dispensing workflow are not all validated together.

## How to add a new entry

Copy this template:

### [Short problem title]
- **Board / firmware commit:**
- **Symptom:**
- **Exact reproduction steps:**
- **Wiring and power:**
- **Serial log:**
- **What was tried:**
- **What changed:**
- **Result:** untested / tested once / reproduced / verified
- **Next experiment:**
- **Suggestions received:**

Please submit corrections if any entry does not match the actual hardware or current sketch. This log is a working record, not a claim that every historical wiring plan is still current.
