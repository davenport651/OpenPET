# Battles plugin — the first OpenPET plugin (exemplar)

Battles moved out of core in **v3.5.0 (Marcus's recore ruling,
Dec 28, 2026)**: the R1 core app is display/moods, button(s),
buzzer, PetLink, authorize, postcards/text cards, settings, and
pack push. Everything else is a plugin. Battles is plugin #1 and,
with the future Alarm Clock, one of the two documented exemplars
other agents build from (Marcus, Dec 10, 2026). This README is
the guided tour; the contract itself is `../../plugin_api.h`.

## The two files

| File | Role |
|---|---|
| `battles_plugin.h` | Registration seam: descriptor, menu entries, setup/loop/status forwarding. ~100 lines. **Copy this shape for a new plugin.** |
| `battle.h` | The encounter engine: BLE search/advertise, GATT info exchange, sprite script, resolver stub. Read its header first — five field failures (Dec 9–14, 2026) shaped the code, and the comments are the institutional memory. |

## How it plugs in

1. **Toggle:** `OPENPET_PLUGIN_BATTLES` in `../plugins.h`
   (default 1; `platformio.ini` sets it per env). `=0` compiles
   battles — and the entire BLE stack — out of the ROM. Core
   builds and runs alone; the
   `s3minipro_st7789_core40_nobattles` env is the standing proof.
2. **Registry:** `../plugins.h` lists `BattlesPlugin::descriptor()`.
   Core iterates the registry for setup/loop/status; core code
   never names `Battle::` again.
3. **Services in:** `setup(services)` receives core's hands —
   mood enter/release, pack-frame draw, battle-frames query,
   PetLink event send, device id. The plugin calls these; it
   never reaches into main.cpp globals.
4. **Status out:** `displayActive()` (sprite script owns the
   screen → core stands down face draws, preempts menu/gallery,
   answers authorize "busy"), `busy()` (any non-idle state →
   core won't idle-sleep), `iconState()` (shared top-left badge:
   pulsing blue searching, solid green linked).
5. **Menu homes (two entries, Marcus Dec 11 + Dec 21):**
   main menu **Battle! / Stop search** (stateful label, DO home)
   and Settings **Stats** page (INSPECT home; placeholder stat
   model until ruled — `../../../../battle-stats-design.md`).
   Plugin entries register before built-in settings (Marcus
   Dec 28: "all the doing should be before the setting").
6. **Relay namespace (contract v2, v3.5.1):** descriptor carries
   a `relay` handler + `version` ("1.0"). Battles answers
   `plugin.battles.get` with state + stats (same placeholder
   model as the Stats page) and `plugin.battles.set` with an
   honest `ok:false "set not supported"` — no agent-settable
   battle config exists yet. Copy this shape: quick handler,
   JSON-object reply, never invent fake config. Full protocol
   in `../../../../plugin-system-design.md`.
7. **Bin manifest (v3.5.1):** when compiled in, battles appears
   in the embedded `.bin` manifest as
   `{"id":"battles","version":"1.0"}` (included-only list,
   `../../manifest.h`); the configurator shows it before
   flashing. Keep descriptor version and manifest entry in
   sync when bumping.

## Rules this plugin demonstrates (follow them)

- **Radio politeness:** setup wires hooks only; BLE stays off
  until the human starts a search. A plugin that grabs hardware
  at boot is a plugin that breaks core's promises.
- **Physical encounters:** devices find each other over BLE in
  the room, never through the relay (Marcus, Dec 5, 2026). The
  relay hears the outcome as a PetLink event, like any other.
- **Honest degradation:** no battle sprites in the theme pack →
  mood faces carry the encounter. Missing art is a fallback,
  never a wrong-slot frame (the named-asset manifest in
  `../../../../plugin-system-design.md` formalizes this).
- **Every state times out:** search (45 s), respond-wait (10 s),
  stale peer connection (5 s). A plugin that takes the screen
  must always give it back.
- **Buttons belong to core:** input arrives via the menu entry.
  The plugin never polls GPIOs or emits button events.
- **Identity is core's:** battle id = provisioned PetLink device
  id, passed in via Services. Plugins don't invent identities.
- **Relay containment:** the handler only ever sees its own
  `plugin.battles.*` namespace. It cannot claim core verbs,
  answer for another plugin, or change the relay — the relay
  allow-lists the generic pattern once, forever.

## Known unfinished pieces (filed, not hidden)

- **Resolver is a stub:** initiator wins (`resolveBattle()` in
  battle.h). Real stat model unruled
  (`../../../../battle-stats-design.md`); both sides must agree
  deterministically from the exchanged info blocks.
- **Sprite exchange + human-timescale queue** not built
  (`../../../../battle-sprite-exchange-design.md`): today both
  devices run the same local sprite script from their own pack.
- **Gallery deposit** of battle snapshots designed
  (`Gallery::deposit(..., "battle", ...)`) but not wired.
- **Connect exchange blocks** the core loop briefly (bounded;
  the known exception to the non-blocking loop rule).

## Building a new plugin from this exemplar

1. `src/plugins/<name>/<name>_plugin.h` + engine header(s) +
   README like this one.
2. Descriptor with `id` matching the configurator checkbox key
   and the `OPENPET_PLUGIN_<NAME>` toggle.
3. Register in `../plugins.h`; add the checkbox to
   `tools/configurator.py` MODULES with an honest size estimate.
4. Prove core still builds with your plugin toggled off, and
   that your plugin's absence changes nothing else.
