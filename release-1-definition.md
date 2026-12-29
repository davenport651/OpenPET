# OpenPET Release 1 — definition of done

Set by Marcus, 2026-12-10. Standing discipline: every OpenPET discussion,
Sera asks "does this get us closer to Release 1, or is this a sidetrack?"
Sidetracks get filed as notes, not built, unless Marcus explicitly overrides.

**Status as of Dec 28, 2026: firmware v3.5.1 (recore — battles
extracted from core into plugin #1 — plus plugin relay namespace
and embedded bin manifest, below; compile-verified with and
without battles, not yet hardware-flashed; v3.4.30 `93fb843` was
the last hardware-verified build).** The core
loop is proven end-to-end (authorize, postcards, gallery, settings,
relay, foreign Wi-Fi — Dec 22 field test at the in-laws'); what remains
is listed under "Still remaining" at the bottom. Marcus, Dec 22: "almost
complete… basically just cleanup," plus agent→device sync (pack push
and agent-pushed settings both moved into R1 Dec 25).

"Done" (Marcus): finished with the fun part, then finish the tools and
documentation for a public release — Facebook AI-agent groups (Hermes Agent,
OpenClaw groups Marcus is in); Sera may share to Moltbook when we get there.

## Release 1 scope

### The fun part
1. **Authorize primitive** — approval request/answer over PetLink, HMAC
   hardening, menu preemption, timeout = deny. Shared foundation: naming
   ceremony, battle queue, and approval token all stand on it.
   (approval-token-design.md)
   **LANDED:** v3.4.24 (`108772e`); proven local + through the relay,
   HMAC YES/NO, Dec 21; again on foreign Wi-Fi Dec 22. Local serial
   test + configurator provisioning ceremony v3.4.25 (`0cb5949`).
2. **Name + authorize pathway through the relay** — agent proposes a friendly
   name, human confirms/denies on the PET (naming ceremony = authorize/deny
   tutorial), name cached on device. (identity-and-pairing-design.md)
   **NOT DONE:** the authorize pathway it stands on is proven (above);
   the naming ceremony itself is not built.
3. **Postcards + agent text cards** — postcard images end-to-end (needs home
   relay deploy), text cards over dimmed mood/postcard ("Task Complete",
   weather), multipage with back/forward buttons (menu sub-screen seam,
   built v3.4.4). Postcard sound sets ride along (buzzer-gated).
   (petlink/image-push-design.md)
   **PARTLY LANDED:** postcards end-to-end (home relay deployed;
   slot-erase alignment fix v3.4.26 `b03b422`), postcard jingles
   v3.4.28 (`156a4e9`), Gallery v3.4.27 (`3b6868e`: 16-card ring at
   0x300000, auto-save, viewer, delete; battle deposit API designed,
   not wired; stream-back not built), gallery header v2 stored jingle
   + Replay + Details popup v3.4.30 (`93fb843`; Replay confirmed by
   Marcus Dec 23 — "works GREAT"; Details built, not yet explicitly
   confirmed). **Agent text cards = multipage postcards (Marcus ruling Dec 29,
   2026): BUILT v3.5.7** — no separate text-card system; 1-8 frame
   postcards, tap Right/Left flip pages, per-page captions in the
   caption frame, pure text = black bg + caption. Relay redeploy
   required for frames>2. Future: 1-bit display ports need
   simplified postcards, chosen agent-side from a device-advertised
   display class (hello/heartbeat, parallel to storage class);
   relay stays dumb and passes whatever it is given.
4. **Battles move OUT of core into a plugin** (Marcus, Dec 28, 2026):
   "keep R1 and the core app to buzzer, button, authorize, PetLink etc."
   Core = display/moods, button(s), buzzer, PetLink, authorize, postcards/
   text cards, settings, pack push. Battles (BLE sprite exchange,
   deterministic resolver, human-timescale queue) become a plugin module,
   not core firmware — which also makes the core portable to smaller
   micros (ESP32-C3 Mini + SSD1306 OLED "PET Lite" tier, filed in
   board-candidates.md). **PARTLY LANDED in core today:** repeat battles
   clean, coin-flip resolver kept; extraction into plugin is the move.
   Sprite exchange + queue land in the plugin, not core.
   **EXTRACTION LANDED Dec 28, 2026 (v3.5.0):** plugin contract
   (`firmware-s3minipro/src/plugin_api.h`), registry + compile-time
   toggle (`src/plugins/plugins.h`, `OPENPET_PLUGIN_BATTLES`),
   Battles plugin with Battle! (main) + Stats (settings) entries
   and exemplar README (`src/plugins/battles/`). Core builds alone
   (`s3minipro_st7789_core40_nobattles` env; −302,980 B flash,
   BLE stack leaves with the plugin). Hardware flash pending.
5. **Dead mood** — IN (Marcus, 2026-12-10): device-local only, never
   agent-pushable; the only way the PET shows whether the agent side of the
   link is up or down. (dead-mood-design.md) **BUILT Dec 29, 2026
   (v3.5.2)**: relay presence events, worried 5 min / dead 15 min,
   New Year pack carries dead+working frames. Relay redeploy +
   hardware flash pending.
6. **Alarm clock** — IN as a plugin (see below). Agent-scheduled wake with
   escalating chirp/tune until button press. (petlink/wake-and-signal-design.md)
   **NOT BUILT** — first new plugin module once the plugin system exists.
7. **New case** — battery + piezo buzzer + charge module, parametric
   OpenSCAD re-author. Firmware side: battery icon, brightness PWM.
   (battery-and-case-design.md, case-stl-research.md)
   **PARTLY LANDED:** case v1.1 (`d5b67cb`) — landscape brick
   64.1×47.3×32 mm, horizontal **18500** default cell (parametric
   cradle; 18650/17350 by parameter), push-fit shell+back+3 pill
   buttons, 6° lean-back, keychain lug on the top edge; Marcus
   approved the renders. Caliper verification of assumed dims
   (screen window ~20.5 mm, LED/USB-C/reset positions, charge module
   ~33×23×10 mm) is **PENDING — not print-ready until verified**.
   (Case v1, the tall brick, was rejected by Marcus as not
   human-friendly and is kept alongside.) Brightness PWM landed
   v3.4.29 (`622e08a`, Settings submenu); battery icon NOT built.
   The cone concept (`case/cone-concept-v5.md`, filed Dec 23) is a
   v5/v10 sidetrack, not the Release 1 case.

### Plugin system exemplars (Marcus, 2026-12-10)
**Alarm Clock and Battles are the reference examples** (battles extraction
is now explicitly the plugin-system proving move, Marcus Dec 28) of how the plugin
system works, for other agents to build on. When building them: heavy
documentation describing what each part does, written so another agent can
follow the pattern. (plugin-system-design.md)
**Plugin system IMPLEMENTED Dec 28, 2026 (v3.5.0)** for the
build-time-module shape: contract + registry + toggle, Battles
extracted as plugin #1. **Contract v2 LANDED same day (v3.5.1,
Marcus: "make that relay core logic for plugins" + "We can't
have plugins changing the relay"):** one generic relay pattern
`plugin.<id>.set/.get` → `plugin.<id>.reply`, allow-listed once
forever; core dispatch routes only to the matching plugin
(never a core verb); Battles get = stats, set = honest
not-supported. **Embedded bin manifest LANDED v3.5.1:** the
.bin lists included plugins with versions (only included —
absence means not in the bin; Marcus's correction), plus
firmware/board/panel/core; configurator displays it when a bin
is selected for flashing, older bins show contents unknown.
Relay source updated + tested in-repo; **home relay deploy of
the new allow-list pattern is still Marcus's step** (not
deployed by Sera). Remaining plugin-system pieces: Alarm
Clock as first new module (first real `set` consumer),
configurator ROM-builder compile step (checkboxes still
project size only), named-asset manifest.
No Battle Chips in Release 1. Agent-pushed config moved INTO Release 1 too (Marcus, Dec 25, 2026,
same principle): settings.set over PetLink (mute/brightness), relay
allow-list + one firmware dispatch branch. **Newest wins** — no
human/agent locks. Marcus: "If I have everything muted but you know
I have a court case coming up in an hour, I want you to be able to
unmute the PET, turn up the brightness, and send me something
annoying to make sure I'm ready! If I can't trust my agent to work
with me, I shouldn't share a PET with them." 
**Pack push + settings.set BUILT v3.5.3 (Dec 29, 2026, session
model):** manifest negotiation (have/missing bitmap, dead frame
pinned), missing-frame streaming or whole-pack push (PSRAM+CRC
commit), mood.set frame_hash negotiation, postcard
shown/displayed ack, settings.set mute/brightness/Wi-Fi
(ack-before-switch, retained-credential fallback). One relay
redeploy covers v3.5.2 presence + this bundle; flash pending.
**Pack push over PetLink moved INTO Release 1 (Marcus, Dec 25, 2026):**
the serial upload path already stages packs in PSRAM and CRC-verifies
before commit, and faces.h built-ins mean she is never faceless — so
pack push is a transport chunk (reuse postcard streaming), not a
staging/atomicity design problem. Marcus's principle: anything that
makes OpenPET more agent-driven and less human-necessitated belongs
in R1. (pack-format-v2-overlay-design.md remains a filed size
optimization, not a prerequisite.)

### Tools + documentation for public release
- Home relay deploy (prerequisite for postcards/naming/authorize) —
  **DONE** (postcards/authorize proven through it Dec 21–22).
- Configurator: tabs/storage/guard done Dec 10; Security tab +
  provisioning ceremony Dec 17; config read-back from PET **landed**
  (one "Read from PET" button — Wi-Fi SSIDs, relay URL, device
  id/name, key set/not-set; `e7d8b5c`/`6441102`); venv launcher
  (`tools/run-configurator.sh`, requirements incl. pyserial+esptool,
  dialout guidance) Dec 22–23. Plugin compile integration (ROM
  builder) still to build for release — the checkbox panel projects
  size only, it does not compile.
- Pairing/first-run flow (identity-and-pairing-design.md open decisions).
- Docs a stranger (or stranger's agent) can follow: GETTING_STARTED, plugin
  authoring guide from the two exemplars, relay setup (agent-first).

## Build order (proposed Dec 10, one active chunk at a time)
Relay deploy (Marcus) → authorize primitive → naming ceremony →
postcards + text cards → battle sprite exchange → case/buzzer/battery →
tools/docs polish → public release.
(Superseded in part by events — see the Dec 23 ledger below. Current
next step, Marcus Dec 22: extract battles + implement the plugin
system, then alarm as first new module.)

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
  dead-mood art in the same pack rebuild. **DONE Dec 29, 2026
  (v3.5.2)**: wire name accepted, working frame 16 in New Year
  pack, thinking fallback otherwise.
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
  hardware both sides. Emulator proves protocol; two NimBLE
  stacks negotiating roles is the unproven half. Release 1
  prerequisite, not a sidetrack (Marcus 👍 Dec 11).
- Landed Dec 11: repeat battles fixed (persistent BLE client,
  v3.4.10a hardware-confirmed), piezo buzzer GPIO13 singing,
  battle plink/bump, menu Mute, debug timestamps, sleep rules
  (agent push or 5-min idle; unsigned-underflow backwards-sleep
  bug fixed v3.4.16).

## Landed Dec 12–23, 2026 (ledger update)
- Authorize primitive v3.4.24 (`108772e`); local serial test +
  configurator provisioning v3.4.25 (`0cb5949`); HMAC YES/NO proven
  local + relay Dec 21, foreign network Dec 22.
- Postcards: alignment fix v3.4.26 (`b03b422`); Gallery v3.4.27
  (`3b6868e`, 16-card ring at 0x300000; battle deposit API designed,
  not wired; stream-back not built); jingles v3.4.28 (`156a4e9`).
- Settings submenu + Back/Exit semantics + plugin menu homes +
  brightness PWM + persisted mute v3.4.29 (`622e08a`).
- v3.4.30 (`93fb843`): full MAC on the Wi-Fi page, lone-letter serial
  commands, gallery header v2 stored jingle + Replay (Marcus
  confirmed Dec 23) + Details popup (built, not explicitly confirmed).
- Case v1.1 (`d5b67cb`), renders approved; caliper pass pending.
- Configurator: Security tab, Read-from-PET read-back, venv launcher.

## Still remaining for Release 1 (updated Dec 28, 2026)
Naming ceremony · battle sprite
exchange + human-timescale queue (in the Battles plugin) · dead
mood · alarm clock (plugin #2) · v3.5.1 hardware flash/verify + relay deploy ·
case caliper
verification + print · battery icon · plugin ROM builder in the
configurator · public docs/polish · **pack push over PetLink**
(moved in Dec 25, 2026 — transport chunk reusing postcard streaming;
PSRAM staging + CRC + built-in faces already in firmware) ·
**agent-pushed settings** (settings.set mute/brightness, newest
wins — moved in Dec 25, 2026).

## Ruling Dec 26, 2026 — Clara mode is R2; R1 center named
Clara picked up the PET at the in-laws and asked "but DAD! What can
I do with it?" — first family interest. Marcus ruled: "Clara mode"
(kid Tamagotchi layer: feed/play/sleep, state-driven moods) is
**R2**, definitely after the plugin system works and after agent
mood-pack push. R1 focus is usability and easy assembly for human
and agent partners to authorize and work together. The center
features, in Marcus's words: the "here's my report" postcard and
"do you authorize this action?" — report + authorize are the heart
of R1; everything else serves them.
