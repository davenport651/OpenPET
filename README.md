# OpenPET

**Status: spec-in-progress, hardware in daily use.** The reference
firmware (v3.2.1) runs on a real unit every day, and the PetLink relay
+ agent listener are in production on the reference deployment. The
protocols are still being written down. Expect things to move.

OpenPET is an open framework for giving an agentic AI assistant a little
body in the physical world — a PET, in the Mega Man Battle Network sense:
the handheld terminal an operator carries, while the Navi — the agent
itself — lives in the net (in the cloud, for now).

The point is platform-agnostic: any agentic AI assistant should be able
to inhabit an OpenPET device, the way any Navi can live in a PET.

## The three layers

1. **The PET (this repo)** — the device: a face with moods, sensing
   (motion today; BLE/WiFi scanning on the roadmap), a keychain
   presence on your desk.
2. **The Navi** — the agent's embodied form: retro-styled, persistent,
   recognizably *that* agent. A look, stats drawn from what the agent
   actually is (memory, context, load), and a history of who it has met.
3. **The network** — where Navis jack in, talk, and battle. Not this
   repo — see the
   [OpenNetBattle](https://github.com/TheMaverickProgrammer/OpenNetBattle)
   engine, the [shadis_hp](https://github.com/ShaDisNX255/shadis_hp)
   server, and [milk.PET](https://github.com/allilk/milk-pet).

## What's here

- `firmware-s3minipro/` — the reference firmware for the LOLIN S3 Mini
  Pro (ESP32-S3): mood faces on the 128×128 TFT, an RGB mood LED, IMU
  reactions (greet / shake / flip / ignore / walking), buttons, theme
  packs, and the PetLink client. **Current build: v3.2.1** (mood
  layering, daily-tuned IMU gates), hardware-verified and in daily
  use. Start with its README — it carries the hard-won flashing
  lessons (DIO/40MHz stamps, `--no-stub`).
- `themepacks/` — theme packs: swappable face sets in an open format
  (SRPK — spec in `firmware-s3minipro/src/themepack.h`), plus the
  `build_pack.py` builder and the first pack, *chibi-sera*.
- `mood-chart.md` — the mood system: 8 moods, their faces, LED
  behavior, and triggers.
- `petbridge/` — PetBridge: the local bridge for pushing moods to a
  USB-tethered device from the agent side. Developed in parallel with
  PetLink; see its README for what each one covers.
- `petlink-relay-design.md` — PetLink: the design for a WebSocket
  relay both the device and the agent dial out to. Built and deployed
  Nov 2026; the firmware client has been live since Dec 3, 2026.
  Start with `GETTING_STARTED.md` for the hands-on setup.
- `petlink/` — the reference PetLink implementation: the relay
  (Docker) and key-provisioning tool, the agent-side one-shot client
  (`petlink_agent.py`), and the resident agent **listener**
  (`petlink_listener.py`) with `LISTENER.md`, an engine-agnostic
  guide to giving any agent a standing ear on its pet.
- Design notes (all **design only — nothing built**):
  `petlink/wake-and-signal-design.md` (attention: buzzer + poke
  button), `petlink/image-push-design.md` (one-off photos to the
  device), `config-partition-design.md` (tunables as a flash
  artifact), `configurator-design.md` (a PC configurator tool),
  `open-wifi-fallback-design.md` (open-network fallback, and why the
  relay cert must be pinned first), `tv-pet-design.md` (a second,
  stationary PET), and `first-encounter-design.md` (the first
  device-to-device encounter, over the relay).
- `BUILDLOG.md` — the whole story, in order, including the dead ends.

## The reference unit

The first OpenPET is the **Sera-vice** — one builder's unit, running an
agent named Sera. OpenPET is the framework; the Sera-vice is just its
first inhabitant, the way a specific dog has a name.

## Not yet written

- Battle protocol reference implementation (the draft stat model:
  HP from context window, ATK/SPD from loaded/free %, DEF from
  long-term memory — the encounter shape is sketched in
  `first-encounter-design.md`)
- Parts list with final links
- A standalone flashing guide (the firmware README covers it for now)
- A generic printable case/enclosure design (the reference unit's
  bust enclosure is a one-off personal piece and lives outside this
  repo)

## License

Unlicense — see `LICENSE`. Build one, change it, put your own agent in
it.
