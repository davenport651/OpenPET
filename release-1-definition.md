# OpenPET Release 1 — definition of done

Set by Marcus, 2026-12-10. Standing discipline: every OpenPET discussion,
Sera asks "does this get us closer to Release 1, or is this a sidetrack?"
Sidetracks get filed as notes, not built, unless Marcus explicitly overrides.

"Done" (Marcus): finished with the fun part, then finish the tools and
documentation for a public release — Facebook AI-agent groups (Hermes Agent,
OpenClaw groups Marcus is in); Sera may share to Moltbook when we get there.

## Release 1 scope

### The fun part
1. **Authorize primitive** — approval request/answer over PetLink, HMAC
   hardening, menu preemption, timeout = deny. Shared foundation: naming
   ceremony, battle queue, and approval token all stand on it.
   (approval-token-design.md)
2. **Name + authorize pathway through the relay** — agent proposes a friendly
   name, human confirms/denies on the PET (naming ceremony = authorize/deny
   tutorial), name cached on device. (identity-and-pairing-design.md)
3. **Postcards + agent text cards** — postcard images end-to-end (needs home
   relay deploy), text cards over dimmed mood/postcard ("Task Complete",
   weather), multipage with back/forward buttons (menu sub-screen seam,
   built v3.4.4). Postcard sound sets ride along (buzzer-gated).
   (petlink/image-push-design.md)
4. **Finished battles** — smaller sprites exchanged over BLE, moving back and
   forth, deterministic resolver, human-timescale queue (needs authorize
   structure). (battle-sprite-exchange-design.md)
5. **Dead mood** — IN (Marcus, 2026-12-10): device-local only, never
   agent-pushable; the only way the PET shows whether the agent side of the
   link is up or down. (dead-mood-design.md)
6. **Alarm clock** — IN as a plugin (see below). Agent-scheduled wake with
   escalating chirp/tune until button press. (petlink/wake-and-signal-design.md)
7. **New case** — battery (18650) + piezo buzzer + charge module, parametric
   OpenSCAD re-author. Firmware side: battery icon, brightness PWM.
   (battery-and-case-design.md, case-stl-research.md)

### Plugin system exemplars (Marcus, 2026-12-10)
**Alarm Clock and Battles are the reference examples** of how the plugin
system works, for other agents to build on. When building them: heavy
documentation describing what each part does, written so another agent can
follow the pattern. (plugin-system-design.md)

### Tools + documentation for public release
- Home relay deploy (prerequisite for postcards/naming/authorize) — Marcus,
  `git pull` + `docker compose up -d` in /srv/server-tweaks/seralink.
- Configurator: tabs/storage/guard done Dec 10; config read-back from PET
  still to build; plugin compile integration (ROM builder) for release.
- Pairing/first-run flow (identity-and-pairing-design.md open decisions).
- Docs a stranger (or stranger's agent) can follow: GETTING_STARTED, plugin
  authoring guide from the two exemplars, relay setup (agent-first).

## Build order (proposed Dec 10, one active chunk at a time)
Relay deploy (Marcus) → authorize primitive → naming ceremony →
postcards + text cards → battle sprite exchange → case/buzzer/battery →
tools/docs polish → public release.

## Already landed toward Release 1 (Dec 10, 2026)
Menu system + sub-screen seam (v3.4.0/v3.4.4), battle write/dedup fixes
(v3.4.1, bidirectional encounter proven), splash + device name (v3.4.2),
menu repaint fix (v3.4.3), configurator tabs + live storage bar + full/app
flash guard, identity/pairing + naming-ceremony design notes, case STL
research.

## Queued small items (filed, build when adjacent work is open)
- **"working" mood** (Marcus, 2026-12-10): distinct from "thinking" —
  thinking = deciding, working = executing. Agent pushes `working` while
  coding/building; pairs with "Task Complete" text cards. Art: chibi Sera on
  a laptop, like the Muse graphic. Implementation note: current packs have
  8 fixed mood frames; firmware should accept the `working` wire name with
  thinking-face fallback until pack format gains named assets. Build with
  dead-mood art in the same pack rebuild.
- **Battle timeout events** (2026-12-10): report failed searches over
  PetLink, not just wins, so the relay log shows attempts.
- **Boot/reboot announcement** (Marcus, 2026-12-10): relay should know when
  she goes offline for a new image. Mechanism: she cannot broadcast during
  flashing itself (ROM bootloader owns the chip, app not running), so the
  signal is a boot event on startup carrying fw version + reset reason
  (esp_reset_reason: power-on / software restart / watchdog / brownout).
  Listener diffs fw vs previous heartbeat = "flashed 3.4.4 -> 3.4.6".
  Planned reboots via serial >reboot can also send a last-gasp event first.
  Serves dead-mood/link-state honesty: agent distinguishes reboot from
  WiFi drop from death.

## Added Dec 11, 2026
- Second PET (post-holiday): another LOLIN S3 Mini Pro (~$10) + piezo
  to verify two-device battles / dual sprite exchange on real
  hardware both sides. Emulator proves protocol; two Bluedroid
  stacks negotiating roles is the unproven half. Release 1
  prerequisite, not a sidetrack (Marcus 👍 Dec 11).
- Landed Dec 11: repeat battles fixed (persistent BLE client,
  v3.4.10a hardware-confirmed), piezo buzzer GPIO13 singing,
  battle plink/bump, menu Mute, debug timestamps, sleep rules
  (agent push or 5-min idle; unsigned-underflow backwards-sleep
  bug fixed v3.4.16).
