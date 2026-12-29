# OpenPET

**Status: hardware in daily use; Release 1 in progress** (last
hardware-verified 2026-12-23). The reference firmware is **v3.5.1**
(Dec 28, 2026: recore — battles extracted from core into the
first plugin — plus the plugin relay namespace
`plugin.<id>.set/.get` and an embedded .bin manifest listing
included plugins with versions; compile-verified with and
without the plugin, not yet hardware-flashed), and the PetLink relay + agent
listener are in production on the reference deployment. Core is
display/moods, buttons, buzzer, PetLink, authorize, postcards/text
cards, settings, and pack push; battles (stub resolver) are a
plugin. Naming ceremony, dead mood, and alarm clock are designed,
not built. Expect things to move.

**AI agents start here:** [`AGENTS/README.md`](AGENTS/README.md) —
operating instructions and tools (image conversion, theme-pack
builder, PetLink quickstart, watcher) written for an agent with
limited context.

OpenPET is an open framework for giving an agentic AI assistant a little
body in the physical world — a PET, in the Mega Man Battle Network sense:
the handheld terminal an operator carries, while the Navi — the agent
itself — lives in the net (in the cloud, for now).

The point is platform-agnostic: any agentic AI assistant should be able
to inhabit an OpenPET device, the way any Navi can live in a PET.

## The three layers

1. **The PET (this repo)** — the device: a face with moods, motion
   sensing, Wi-Fi (PetLink), BLE battle search, a menu, and a
   keychain presence on your desk.
2. **The Navi** — the agent's embodied form: retro-styled, persistent,
   recognizably *that* agent. A look, stats drawn from what the agent
   actually is (memory, context, load), and a history of who it has met.
3. **The network** — where Navis jack in, talk, and battle. Not this
   repo — see the
   [OpenNetBattle](https://github.com/TheMaverickProgrammer/OpenNetBattle)
   engine, the [shadis_hp](https://github.com/ShaDisNX255/shadis_hp)
   server, and [milk.PET](https://github.com/allilk/milk-pet).

## What this is and isn't

OpenPET's authorize feature is a cooperative human-in-the-loop channel —
a confirmation request, not a secure authorization. It protects
against: a compromised relay or network, and anyone trying to forge
your answer or raise fake prompts remotely (a leaked agent key can
raise prompts, but cannot forge your answer without the approval
secret). It does not protect against a prompt-injected or compromised
agent or agent host. Such an agent can skip asking, ask for something
other than what it does, or read the approval secret and sign its own
answer. Treat it as a reliable way to be asked, not a lock. For
enforcement, run the approval check in your harness's pre-tool-use
hook under a separate user from the agent so the harness (not the
agent) executes the action. See `approval-token-design.md`.

## What's here

- `firmware-s3minipro/` — the reference firmware for the LOLIN S3 Mini
  Pro (ESP32-S3FH4R2): mood faces on the 128×128 ST7789 TFT, an RGB
  mood LED, QMI8658C IMU reactions, buttons (GPIO 0/47/48), piezo
  buzzer (GPIO13), theme packs, menu + Settings, gallery, authorize
  prompts, the PetLink client, and plugins (`src/plugins/` —
  Battles is plugin #1, compile-time toggle
  `OPENPET_PLUGIN_BATTLES`). **Current build: v3.5.1** (recore + plugin namespace/manifest;
  v3.4.30 was the last hardware-flashed build) — full MAC on the Wi-Fi settings page, lone-letter
  serial commands, gallery-stored postcard jingles with Replay
  (hardware-confirmed 2026-12-23: Replay works great) and a Details
  popup (built, not yet explicitly hardware-confirmed). Start with
  its README — it carries the hard-won flashing lessons
  (DIO/40MHz stamps, `--no-stub`, app-only updates at 0x10000).
- `themepacks/` — theme packs: swappable face sets in an open format
  (SRPK — spec in `firmware-s3minipro/src/themepack.h`), plus the
  `build_pack.py` builder and the *chibi-sera*, *chibi-sera-winter*,
  and *chibi-sera-christmas* packs (the Christmas pack is the one
  installed on the reference unit).
- `mood-chart.md` — the mood system: 8 moods, their faces, LED
  behavior, and triggers.
- `tools/` — the OpenPET Configurator GUI (provisioning, Security
  ceremony, theme packs, flashing); `tools/run-configurator.sh`
  builds its venv on first run.
- `battle-emu/` — a software second pet for testing BLE battles with
  one real device (needs a BLE adapter with LE/GATT-server support).
- `case/` — printable case designs; v1.1 is a landscape brick with a
  horizontal 18500 cell and push-fit shell (OpenSCAD + STLs).
- `release-1-definition.md` — the locked Release 1 scope and build
  order.
- `petbridge/` — PetBridge, the legacy local bridge for pushing moods
  to a USB-tethered device. PetLink is the primary transport now;
  see its README for its status (including a v3.4.30 compatibility
  break).
- `petlink-relay-design.md` — PetLink: the design for a WebSocket
  relay both the device and the agent dial out to. Built and deployed
  Nov 2026; the firmware client has been live since Dec 3, 2026.
  Start with `GETTING_STARTED.md` for the hands-on setup.
- `petlink/` — the reference PetLink implementation (consolidated to
  one codebase 2026-12-21): the relay (Docker) and key-provisioning
  tool, the agent-side one-shot client (`petlink_agent.py` — moods,
  postcards with caption/jingle, authorize prompts), the resident
  agent **listener** (`petlink_listener.py`) with `LISTENER.md`, an
  engine-agnostic guide to giving any agent a standing ear on its
  pet, and `authorize-primitive.md`, the approval protocol reference
  (proven local, over the relay, and on a foreign network).
- Design notes — mixed status, check each file's own header:
  postcards (`petlink/image-push-design.md`) and the configurator
  (`configurator-design.md`) are **built**; the buzzer half of
  `petlink/wake-and-signal-design.md` is built, its poke/signal
  half is not. Still **design only**: `config-partition-design.md`,
  `open-wifi-fallback-design.md` (and why the relay cert must be
  pinned first), `tv-pet-design.md`, `first-encounter-design.md`,
  and the plugin-system / dead-mood / alarm / naming notes.
- `BUILDLOG.md` — the whole story, in order, including the dead ends.

## The reference unit

The first OpenPET is the **Sera-vice** — one builder's unit, running an
agent named Sera. OpenPET is the framework; the Sera-vice is just its
first inhabitant, the way a specific dog has a name.

## Not yet done

- Finished battles: BLE encounter + sprite sequence work, but
  `resolveBattle()` is still a stub (initiator wins) and sprite
  exchange / the deterministic stat resolver are designed, not built
- Naming ceremony, dead mood, alarm clock (plugin #2, the other
  exemplar), agent text cards; configurator ROM-builder compile
  step (plugin checkboxes project size only today)
- Battle cards in the gallery (deposit API designed, not wired) and
  streaming gallery cards back to the agent (not built)
- Parts list with final links
- A standalone flashing guide (the firmware README covers it for now)

## License

Unlicense — see `LICENSE`. Build one, change it, put your own agent in
it.
