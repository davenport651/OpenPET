# OpenPET plugin system — build-time modules + named-asset packs (DIRECTION)

**Status: BUILT Dec 28, 2026 (firmware v3.5.0 recore; v3.5.1
adds the plugin relay namespace + embedded bin manifest below,
Marcus's rulings same day)** for the build-time-module core of this design: plugin
contract (`firmware-s3minipro/src/plugin_api.h`), registry +
compile-time toggles (`src/plugins/plugins.h`,
`OPENPET_PLUGIN_BATTLES`), Battles extracted as plugin #1 with
exemplar README (`src/plugins/battles/`), core-only build proven
(`s3minipro_st7789_core40_nobattles`, −302,980 B flash). Not yet
hardware-flashed. Still unbuilt from this design: Alarm Clock
(first new module, next), configurator ROM-builder compile step
(checkboxes project size only), named-asset manifest, gallery
battle deposit wiring. Direction set by Marcus, Dec 9, 2026;
menu homes landed v3.4.29 (Dec 21 ruling: DO vs CONFIGURE). Alarm + Battles are the documented Release 1
plugin exemplars (heavy documentation, for other agents to follow).
The named-asset manifest below is likewise unbuilt; the pack-format
v2 overlay idea (pack-format-v2-overlay-design.md, filed Dec 22) is
undecided pending pack size with dead mood + battle sprites, and
would ride the same manifest work. This un-parks and supersedes the Nov 5, 2026 Proposal B
ruling (build-time checkbox ROM builder, ESPHome-style, chosen
over a runtime interpreter for less on-device overhead, then
parked by Marcus as "overthinking"). December's feature pile —
buzzer/alarm, approval token, sprite-exchange battles — is what
brought it back: optional features different builders mix
differently are exactly the checkbox builder's home turf.

## Architecture

**Base ROM / core (always compiled in; recore list, Marcus
Dec 28, 2026):**
- Display + mood engine + mood map (the device's only expressive
  channel — battles fall back to it, approvals display in it,
  alarms wear it)
- Button(s)
- Piezo buzzer / audio playback
- PetLink (the agent link — postcards arrive on it, approvals
  answer through it; it is the spine)
- Authorize (landed v3.4.24 as core, NOT a module — the old
  "Approval token" checkbox is retired)
- Postcards + agent text cards
- Settings
- Pack push

**Modules (configurator checkboxes, compiled in from C):**
- Battles — **plugin #1, extracted v3.5.0.** Note the Dec 28
  correction to the Dec 9 split: BLE is NOT base. The BLE stack
  leaves with Battles (−302,980 B flash measured), which is what
  makes a core-only / PET Lite-class build small.
- Alarm clock (next; plugin #2, second exemplar)
- (future: net-probe, IR gifts, …)

**Checkbox test:** a feature earns a checkbox when it is
self-contained, nothing else depends on it, and omitting it saves
real flash/complexity. Moods and PetLink fail the dependency
test and stay core — deliberately NOT checkboxes. (BLE was
originally listed base here; the v3.5.0 extraction proved it
belongs to Battles — nothing in core uses it.) Every current
module's dependencies are satisfied by core (alarm→buzzer),
which is the sign the split is drawn in the right place. A radio-silent serial-only
PET would be a *base flavor* (PetBridge-style), not a module
toggle.

**The configurator is the build system:** check modules → it
assembles the C sources → builds → produces the app bin. The
firmware source is already most of the way shaped for this:
battle, themepack, and PetLink are separate header modules with
hook seams between them.

## Plugin relay namespace (contract v2, BUILT v3.5.1)

Marcus, Dec 28, 2026: "We can't have plugins changing the
relay." So the relay allow-lists ONE generic pattern, once,
forever — a new plugin needs no relay change, ever:

    agent -> device   plugin.<id>.set / plugin.<id>.get
    device -> agent   plugin.<id>.reply
    {"type":"plugin.battles.get","id":"r1"}
    {"type":"plugin.battles.reply","id":"r1","ok":true,
     "data":{"state":"idle","level":1,...}}

- `<id>` is `[a-z][a-z0-9_-]{0,23}`, matching the descriptor id
  / configurator checkbox key. Request `id` (correlation) is a
  1–64 char string; `data` is optional, object-only, bounded
  (relay message cap 4096 B; firmware serialized-data cap
  2048 B; reply data cap 511 chars — stats-sized, not a file
  channel).
- Core dispatch (`Plugins::dispatchRelay`) routes to the ONE
  compiled-in plugin with that id. A plugin only ever sees its
  own namespace and can never claim a core verb (authorize,
  mood.set, settings, postcards — core types have no
  `plugin.` prefix and are matched first on-device). Note
  `plugin.mood.set` would be a plugin *named* "mood", routed
  to it alone — it cannot reach the core mood handler.
- Honest failures, always a clean reply (never a crash, never
  silence when the plugin can be named): plugin not compiled
  in → `ok:false, error:"not present"`; plugin has no relay
  handler → `"not supported"`; get-only plugin answering set
  → `"set not supported"` (Battles today — no agent-settable
  config exists yet, and fake config is worse than none).
- Live-only, like `approval.request`: plugin set/get never
  rides the relay's pending-command slot (a stale alarm set
  landing hours later is a bug, not a feature). Offline PET →
  relay-synthesized `ok:false, error:"device offline"`; the
  relay never fabricates plugin data.
- Plugin side: optional `relay` handler in the descriptor
  (`plugin_api.h` contract v2) — `isSet` + request data as a
  JSON-object string in, `RelayReply` (ok + data object, or
  error) out. Runs in the PetLink receive path: quick, no
  blocking, no screen grabs. Plugins still report up
  unsolicited via `sendEvent`.
- Agent side: `petlink_agent.py plugin battles get` /
  `plugin alarm set '{"wake":"07:00"}'`.
- Validation is layered (relay regex+bounds, firmware
  parse+bounds, dispatch id check) because this is the one
  place agent input reaches plugin code. Authorize is
  untouched and unreachable from here.

Alarm Clock (plugin #2) is the first consumer that *needs*
set (agent-pushed schedule); Battles get (stats) proves the
path in v3.5.1.

## Embedded bin manifest (BUILT v3.5.1)

Marcus, Dec 28, 2026: the compiled .bin carries plugin-list
metadata so the configurator shows exactly what a bin
includes before flashing — with his correction: **only
included plugins are listed, each with its version.** Excluded
plugins are never listed (a future plugin would make old
manifests look wrong); absence means not included.

Format: one magic-delimited JSON string in `.rodata`
(`firmware-s3minipro/src/manifest.h`), inside the app image —
never an appended trailer, so esptool/bootloader image
validation sees only linker-placed bytes; app-only flashing
at 0x10000 and merged full images both carry it unchanged.

    OPENPET-MANIFEST-BEGIN {"openpet_manifest":1,
      "firmware":"3.5.1","board":"lolin-s3-mini-pro",
      "panel":"st7789","core":["display-moods","buttons",
      "buzzer","petlink","authorize","postcards","settings",
      "pack-push"],"plugins":[{"id":"battles","version":"1.0"}]}
    OPENPET-MANIFEST-END

Generated from the `OPENPET_PLUGIN_*` defines + descriptor
versions; adding a plugin includes adding its conditional
manifest entry (checklist in `plugins.h`). The configurator
scans the selected bin (`extract_manifest`) and displays
firmware/board/panel + included plugins with versions under
the ROM picker; pre-v3.5.1 bins show "no manifest — included
plugins unknown". The device also prints the same string at
boot (`[manifest] ...` serial line).

## Named-asset manifest — the centerpiece

Positional slots are the fragility this design exists to kill.
Today's firmware hardcodes frame indices (moods 0–7, battle 8–12,
walk 13–14, postcards = "the last two frames") — a numbering
agreement between pack builder and firmware that breaks the
moment two builders compile different module sets.

- A pack carries a **manifest**: name → (offset, size, kind) for
  every asset, images and audio alike: `mood_happy`,
  `battle_attack`, `battle_defend`, `alarm_tune`,
  `approval_chime`.
- Firmware looks assets up **by name**. Missing name → fallback
  (mood face, or silence), never a wrong-slot asset.
- Each module **declares the asset names it requires**. The
  configurator cross-checks the selected modules against the
  pack at build time: battles checked but the pack has no
  `battle_*` art = a warning in the tool, not a confused pet at
  runtime. Assets for uncompiled modules are ignored.
- Moods stop being a fixed set of eight: packs may carry named
  faces beyond the canonical set; modules may request their own.
- Audio is a named asset like any other — one manifest for
  pictures and tunes (the postcard sound-set design rides this).
- Cost: a pack-format v2 bump + builder/configurator rework,
  one-time. Runtime cost is a small string-keyed table — trivial
  on this hardware.

## Product family (Marcus, Dec 9, 2026)

The platform gets size classes; the module/manifest architecture
is what makes them one ecosystem rather than three projects:

- **OpenPET-mini** — the current build: LOLIN S3 Mini Pro,
  128×128. (Marcus's own unit remains "the Sera-vice" — an
  instance name, like a pet's name vs. its species.)
- **OpenPET-Desk** — a 3–7" screen class. Candidate hardware
  already on the wishlist: the ESP32-S31 touchscreen boards
  (5" 800×480, 7").
- **OpenPET-TV** — the largest class; DavWeb1's TV PET presence
  project is its embryo.
- Mid-tier candidate filed Dec 23, 2026 in the parts notes (not in
  this repo, not chosen): Waveshare ESP32-S3-Touch-AMOLED-2.16
  (~$38) — touch authorize grammar sketched as hold-to-fill YES /
  double-triple-tap NO. A sidetrack candidate between mini and Desk,
  not a Release 1 commitment.

Named assets are what let one module ecosystem span the family:
modules declare names, and the configurator resolves each name
to the right size variant for the target class — the same
`battle_attack`, drawn at 64 px on a mini and full-screen on a
TV. Packs may ship per-class variants under one name.

## Battle module menu requirement (Marcus, Dec 11, 2026)

When battles are pulled out into a module, the module must register
**two** menu entries, not one: **"Battle!"** (start/stop search, as
today) **and "Stats"** — a page (menu.h drawPage seam, like About)
showing the PET's current battle stats. Menu order ruling (Marcus, Dec 28, 2026): plugin entries come BEFORE built-in settings — "all the doing should be before the setting." Stats leading Settings is correct, not a bug. Stats today are placeholder
values in battle.h (`g_us = {hp 20, atk 7, spd 5, def 3, lvl 1}`,
stat model unruled); the Stats page displays whatever the real stat
model computes once ruled.
