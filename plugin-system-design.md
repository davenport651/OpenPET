# OpenPET plugin system — build-time modules + named-asset packs (DIRECTION)

**Status: BUILT Dec 28, 2026 (firmware v3.5.0, Marcus's recore
ruling)** for the build-time-module core of this design: plugin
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
