# MemoryMate

<p align="center">
  <strong>An open, multi-board ESP32 assistive-device prototype.</strong><br>
  Exploring connected reminders, a wearable companion, drawer control and a wireless camera.
</p>

<p align="center">
  <a href="https://github.com/sijukin05-hue/MemoryMate/issues"><img alt="Issues" src="https://img.shields.io/github/issues/sijukin05-hue/MemoryMate?style=for-the-badge&color=blue" /></a>
  <a href="https://github.com/sijukin05-hue/MemoryMate/pulls"><img alt="Pull requests" src="https://img.shields.io/github/issues-pr/sijukin05-hue/MemoryMate?style=for-the-badge&color=purple" /></a>
  <a href="https://github.com/sijukin05-hue/MemoryMate"><img alt="License status" src="https://img.shields.io/badge/status-prototype-orange?style=for-the-badge" /></a>
  <a href="https://github.com/sijukin05-hue/MemoryMate/discussions"><img alt="Discussions" src="https://img.shields.io/badge/community-discussions-green?style=for-the-badge" /></a>
</p>

> **Help us build it better.** MemoryMate is an active hardware-and-firmware project. We welcome design reviews, debugging ideas, alternative approaches and code contributions—not just completed solutions.

---

## What is MemoryMate?

MemoryMate is an experimental assistive-device project built around a four-drawer dispenser concept. The aim is to explore how several small controllers and connected components can work together as one approachable system.

The project was previously called **PillMate**. Older sketches and prototype folders may still use that name; they are retained as development history rather than presented as the current design.

## The system at a glance

| Component | Current responsibility |
|---|---|
| **ESP32-S3 N16R8** | Main controller; manages the PIR sensor, hosts the device's Wi-Fi access point and serves the local dashboard |
| **ESP32-C3 SuperMini** | Controller inside the **MemoryBand** wearable |
| **AI Thinker ESP32-CAM (OV2640)** | Wireless camera module |
| **Phone / laptop** | Connects to the MemoryMate access point to use the local interface |

The current network approach is **AP mode**. The S3 is the access point; do not assume the boards are all connected to an external router or phone hotspot.

```mermaid
flowchart TB
    U["Phone / Laptop"] <-->|"Connects to MemoryMate AP"| S3["ESP32-S3 N16R8<br/>Main controller + local dashboard"]
    S3 --- PIR["PIR sensor<br/>managed by S3"]
    S3 <-.->|"Wireless link<br/>(integration to verify)" .-> C3["ESP32-C3<br/>MemoryBand wearable"]
    S3 <-.->|"Wireless camera link<br/>(integration to verify)" .-> CAM["ESP32-CAM<br/>OV2640"]
```

*This is the intended board-role overview, not a claim that the complete system has passed end-to-end testing.*

## What we're working on

- Reliable ESP32-S3 access-point startup and brownout diagnosis.
- Repeatable control and safe power for four drawer servos.
- TFT display and RC522 RFID integration.
- Wireless communication between the main controller, MemoryBand and camera.
- Bringing the current working sketches and wiring notes into a reproducible repository state.

**Current status:** this is a work in progress. Some components have been tested individually; full integration and several features remain incomplete. The checked-in S3 sketch is an older station-mode snapshot, not the current AP-mode firmware. The checked-in `C3_Motion` sketch is a legacy PIR-node experiment, not the current MemoryBand firmware.

## Find your way around

| Folder / document | What's inside |
|---|---|
| [`MemoryMate/Firmware/`](./MemoryMate/Firmware/) | Board firmware snapshots and configuration examples |
| [`Test_Sketches/`](./Test_Sketches/) | Standalone hardware tests and diagnostics |
| [`Documentation/TROUBLESHOOTING.md`](./Documentation/TROUBLESHOOTING.md) | Symptoms, investigations and unresolved problems |
| [`Documentation/THREE_DAY_DEBUG_PLAN.md`](./Documentation/THREE_DAY_DEBUG_PLAN.md) | A focused test plan for the current engineering push |
| [`CONTRIBUTING.md`](./CONTRIBUTING.md) | How to report issues and contribute |

Start with the [detailed hardware and firmware notes](./MemoryMate/README.md) before uploading a sketch. Historical prototypes are kept for reference; check each sketch's status before using it.

## Get involved

You do not need to own the exact hardware or write code to help. A careful review, a datasheet, a better circuit idea or a reproducible test suggestion can be valuable.

- **Found a bug or have a concrete technical suggestion?** [Open an issue](https://github.com/sijukin05-hue/MemoryMate/issues/new/choose).
- **Want to discuss an approach or compare technologies?** [Join GitHub Discussions](https://github.com/sijukin05-hue/MemoryMate/discussions).
- **Have a code or documentation improvement?** Read [CONTRIBUTING.md](./CONTRIBUTING.md) and open a pull request.
- **Want to see what needs attention?** Browse [open issues](https://github.com/sijukin05-hue/MemoryMate/issues) and [good first issues](https://github.com/sijukin05-hue/MemoryMate/labels/good%20first%20issue).

When suggesting a solution, it helps to include the goal, why your approach may work, trade-offs, and a reference or test result. Please distinguish what you have personally tested from what is only a hypothesis.

## Safety, privacy and limitations

MemoryMate is an **experimental prototype**, not a finished or safety-certified medical device. It must not be relied on as the sole medication reminder or dispensing method. Use inert test loads during development, and provide independent safeguards for any real-world medication workflow.

The local dashboard and board-to-board HTTP endpoints are currently intended for a trusted local test network and do not provide authentication. Do not expose them directly to the public internet. Never commit Wi-Fi passwords, API keys, tokens or private personal information. Review the repository history as well as current files before publishing changes.

---

<p align="center">
  <strong>Have an idea? Open an issue, start a discussion, or send a pull request.</strong><br>
  <a href="https://github.com/sijukin05-hue/MemoryMate/issues">Contribute to MemoryMate →</a>
</p>
