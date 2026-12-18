# Contributing to MemoryMate

Thank you for taking an interest in MemoryMate. This is an evolving student-led hardware/software project, and constructive feedback is welcome—even if you cannot contribute code.

## The most useful contributions right now

We have a three-day push to diagnose and improve the prototype. High-value help includes:

- ESP32-S3 N16R8 Wi-Fi startup failures and brownout investigation.
- Safe, stable power distribution for the S3 and servo loads.
- TFT + RC522 pin planning and reset/crash diagnosis.
- Servo calibration, power and mechanical dispensing alternatives.
- Reliable local communication between the S3 and C3.
- Wireless ESP32-CAM registration and image delivery.
- Better ways to achieve the same goals with simpler hardware or software.

See [the current issue log](./Documentation/TROUBLESHOOTING.md) and [three-day plan](./Documentation/THREE_DAY_DEBUG_PLAN.md).

## Ways to contribute

1. **Share an idea:** open a GitHub Discussion (if enabled) or an Issue.
2. **Report a bug:** open an Issue with the board, wiring, firmware version, exact steps and complete relevant serial log.
3. **Suggest an alternative:** explain the goal, your proposed approach, advantages, disadvantages, cost and what would need testing.
4. **Contribute code/docs:** create a focused branch and submit a Pull Request.
5. **Share experience:** links to relevant projects, datasheets, schematics and technical references are useful.

You do not need to write code. A careful wiring review or a practical suggestion can save hours.

## Please include enough detail to reproduce the issue

- Board/module and exact variant.
- Arduino IDE and ESP32 board-package version, if known.
- Firmware path and commit/branch.
- Wiring and connected peripherals.
- Power source and how grounds are connected.
- Exact steps to reproduce.
- Full serial output, including boot/reset messages.
- What was expected versus what happened.
- What has already been tested.

Label every proposed fix as **untested**, **tested once**, or **reproduced/verified**. Do not describe a theory as a confirmed root cause.

## Hardware and safety expectations

- Do not connect or disconnect wiring while a board is powered.
- Do not power servos from an ESP32 GPIO or 3.3 V pin. Use a suitably rated supply and a common ground where required.
- Check module pinouts and voltage limits before suggesting wiring changes.
- Test mechanisms unloaded and use inert test loads, not real medication.
- Do not bypass electrical protections to make a test pass.
- Treat this as an experimental prototype, not a certified medical device.

## Code and repository rules

- Keep production firmware under `MemoryMate/Firmware/`.
- Keep standalone diagnostics under `Test_Sketches/`.
- Keep each Arduino sketch in a folder matching its `.ino` filename.
- Do not overwrite a known-good sketch; make a new version or commit first.
- Record board, wiring, libraries, expected output and physical test result.
- Never commit `Secrets.h`, Wi-Fi passwords, API keys, tokens or private credentials.
- Keep Pull Requests focused and explain how the change was tested.
- Do not modify unrelated website/authentication files as part of a firmware change.

## Contact

GitHub Issues and Discussions are preferred so technical details remain visible and useful to everyone. Project email: **project.kiran.lights@gmail.com**. Please put "MemoryMate" in the subject and do not include passwords, private data or sensitive medical information.

Thank you for helping us explore better solutions. Every thoughtful step helps.
