# MemoryMate

MemoryMate is the renamed project formerly called PillMate. The older product firmware folders at the repository root are intentionally preserved as historical prototypes.

## Project at a glance

MemoryMate is an evolving multi-board assistive-device project. The current firmware foundation uses:

- **ESP32-S3 N16R8:** main controller; manages the PIR sensor, hosts the device's Wi-Fi access point and serves the local dashboard.
- **ESP32-C3 SuperMini:** controller located in the **MemoryBand** wearable; it is not the stationary PIR node.
- **AI Thinker ESP32-CAM (OV2640):** wireless camera module. It communicates wirelessly within the current AP-mode setup; no wired data link to the S3 is intended.
- **Laptop or phone:** connects to the MemoryMate access point to use the local interface.

The active network approach is **AP mode**, not a shared external router/hotspot network with every board in STA mode. See [the architecture and hardware notes](./MemoryMate/README.md).

## Repository map

- `MemoryMate/Firmware/` — S3, MemoryBand C3 and ESP32-CAM firmware sources; note that the checked-in S3 sketch is an older STA-mode snapshot and the C3_Motion sketch is a legacy PIR-node test, not the current AP-mode/MemoryBand firmware.
- `Test_Sketches/` — standalone hardware diagnostics, kept separate from production firmware.
- `Gemini_pillbox_final_v5.1/` and `Gemini_pillstrap_final_v3/` — retained historical prototypes.
- `Documentation/` — troubleshooting history, contribution guidance and the three-day test plan.

Keep each Arduino sketch in its own folder, preserve known-good versions, and label tests accurately. A sketch is not "working" until it has been run on the physical board.

## Current development status

This is a work in progress, not a finished or safety-certified medical product. Some subsystems have been tested individually; full integration and several features remain incomplete. Check [MemoryMate firmware status](./MemoryMate/README.md) before relying on a feature.

For the latest known issues, attempted investigations and unresolved questions, see [Troubleshooting](./Documentation/TROUBLESHOOTING.md).

## Three-day engineering push

We have a short, three-day window to make progress on the current hardware and integration problems. We especially welcome focused help with ESP32-S3 Wi-Fi/brownout diagnosis, servo power and control, TFT + RC522 integration, C3-to-S3 communication, and ESP32-CAM connectivity.

See the [three-day debugging plan](./Documentation/THREE_DAY_DEBUG_PLAN.md). If you have a better way to achieve the same goal, please suggest it—even if it uses different hardware, a different protocol, or a simpler architecture.

## 🤝 Suggestions, collaboration and contact

**Every useful observation can move this project forward.** You do not need to submit code to help. We welcome questions, alternative designs, component recommendations, wiring reviews, debugging ideas, and lessons from similar projects.

- Open a [GitHub Issue](../../issues/new/choose) for a reproducible bug or a concrete suggestion.
- Use [GitHub Discussions](../../discussions) for open-ended ideas and comparisons (if Discussions are enabled).
- Submit a Pull Request for code or documentation improvements.
- Email: **project.kiran.lights@gmail.com** — include "MemoryMate" in the subject.

If you are visiting us in person, please feel free to share an idea, point out a flaw in our approach, or suggest a different way to reach the same result. Small observations are welcome; we would rather hear a thoughtful alternative than miss a useful idea.

When suggesting an approach, please include:
1. What you would change and what goal it achieves.
2. Why you think it may work better.
3. Any trade-offs, extra components, cost or complexity.
4. A reference, schematic, example or test result if available.

Please do not send passwords, API keys, private information, or sensitive personal/medical details. Do not assume a proposed fix is verified until it has been tested on the actual hardware.

See [CONTRIBUTING.md](./CONTRIBUTING.md) for ways to help and [the troubleshooting log](./Documentation/TROUBLESHOOTING.md) for work already attempted.

## Safety, privacy and project maturity

MemoryMate is an experimental prototype. It must not be relied on as the sole method for medication reminders or dispensing. Any real-world medication workflow needs independent safeguards, careful validation and appropriate adult/professional oversight. During bench testing, use inert test loads rather than actual medication.

Never commit real Wi-Fi credentials, API keys, tokens, or private contact details beyond the explicitly published project contact address. Follow the local `Secrets.example.h` instructions in the firmware README. Check the repository history as well as the current files before making a repository public: deleting a secret from the latest version does not remove it from earlier commits.

## Getting started

1. Read [the firmware architecture and setup notes](./MemoryMate/README.md).
2. Check [Test_Sketches/README.md](./Test_Sketches/README.md) before running a diagnostic sketch.
3. Read [CONTRIBUTING.md](./CONTRIBUTING.md) before opening a contribution.
4. Check the troubleshooting log so investigations are not unnecessarily repeated.
