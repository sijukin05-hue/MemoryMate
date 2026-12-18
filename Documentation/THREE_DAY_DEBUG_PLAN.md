# Three-day MemoryMate debugging plan

**Goal:** maximize verified progress in three days. Do not try to finish every feature at once. Isolate the failures, record evidence, and only then integrate.

## Ground rules

1. Change one variable at a time.
2. Keep a known-good sketch and record its Git commit before experiments.
3. Use one board and one subsystem at a time wherever possible.
4. Capture the full serial log, wiring, board variant, power source and firmware commit.
5. Label results honestly: not tested, failed, passed once, or repeatably verified.
6. Do not bypass brownout protection or power servos from GPIO/3.3 V.
7. Use inert test loads, not actual medication. The prototype is not a certified medication device.

## Day 1 — Establish a stable baseline

**Priority A: ESP32-S3 power and boot**
- Disconnect peripherals and inspect the board, cable and supply.
- Run a minimal serial-only sketch; confirm stable boot and readable logs.
- Run a minimal Wi-Fi-only test in the exact intended mode (AP or station).
- Record voltage at the board during startup with appropriate equipment if available.
- Do not proceed to combined tests until boot and Wi-Fi results are repeatable.

**Priority B: servo baseline**
- Test one servo at a time with an appropriate external supply and common ground.
- Confirm each signal pin and safe movement range with the mechanism unloaded.
- Record current pin map and whether the supply remains stable.

**Deliverable:** a baseline table with board, sketch commit, supply, test, serial result and pass/fail.

## Day 2 — Peripheral and board isolation

**S3 display and RFID**
- Test TFT alone.
- Test RC522 alone.
- Test both together only after each passes independently.
- Confirm exact controller/library, SPI pins and separate CS pins.
- Capture the complete reset log if the watchdog reboot returns.

**C3**
- Test PIR input/event generation alone.
- Test Wi-Fi event delivery to S3 separately.
- Test beeper driver separately, then verify start/stop behaviour.

**ESP32-CAM**
- Test camera initialization and power alone.
- Test Wi-Fi association, S3 registration and JPEG endpoint in sequence.
- Check whether the hotspot permits local client-to-client communication.

**Deliverable:** a subsystem matrix showing what passed independently and what fails only when combined.

## Day 3 — Integrate only proven subsystems

- Integrate the S3 and C3 event path.
- Add the camera path only if isolated camera and network tests pass.
- Add servo control only after power and pin assignments are stable.
- Add TFT/RFID only after the combined SPI test passes.
- Test recovery after Wi-Fi loss and board restart.
- Write down remaining failures instead of hiding them behind workarounds.

**Deliverable:** a repeatable demonstration of the features that actually work, plus a short list of unresolved items and evidence.

## What to send when asking for help

Include:
- Exact board/module name and photo if possible.
- Sketch filename and Git commit.
- GPIO map and wiring.
- Power supply and cable details.
- Exact steps and complete serial output.
- What has already been isolated/tested.
- What outcome would count as success.

## Three-day priority order

1. S3 stable power, boot and Wi-Fi.
2. Individual servo movement and safe power.
3. RC522 and TFT independent/combined tests.
4. C3 motion-to-S3 event communication.
5. ESP32-CAM wireless registration and snapshots.
6. Only then, broader feature integration.

This is a triage plan, not a guarantee that every subsystem can be fixed within three days. A stable, well-documented partial demo is better than an unreliable all-features build.
