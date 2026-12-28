// =====================================================================
//  plugin_api.h - the OpenPET plugin contract (v3.5.1, Dec 28, 2026)
// ---------------------------------------------------------------------
//  Marcus's recore ruling (Dec 28, 2026): battles move OUT of core
//  into the first plugin; the R1 core app is display/moods,
//  button(s), buzzer, PetLink, authorize, postcards/text cards,
//  settings, and pack push. Everything else is a plugin.
//
//  A plugin is a build-time module (plugin-system-design.md: the
//  configurator-checkbox ROM builder shape, ESPHome-style - no
//  runtime interpreter, no dynamic loading). Each plugin is a
//  directory under src/plugins/<name>/ with:
//
//    <name>_plugin.h   the registration seam: a PluginApi::Plugin
//                      descriptor + setup() that registers menu
//                      entries and wires the module's own engine
//    <engine>.h        the module itself (battles: battle.h)
//    README.md         exemplar documentation (Marcus's standing
//                      rule: Alarm + Battles are the reference
//                      examples other agents build from)
//
//  Compile-time selection lives in src/plugins/plugins.h: one
//  OPENPET_PLUGIN_<NAME> define per plugin (1 = compiled in).
//  Core must build and run with every plugin compiled out - that
//  is the test that the split is real (see the
//  s3minipro_st7789_core40_nobattles env in platformio.ini).
//
//  THE CONTRACT - what core offers a plugin (Services, below):
//    * mood hooks: enter a sticky local mood / release to auto
//    * display: draw a theme-pack extra frame by index; ask
//      whether the pack carries battle frames (positional today;
//      the named-asset manifest in plugin-system-design.md is
//      the filed replacement)
//    * events: report to the agent over PetLink (sendEvent)
//    * identity: the provisioned device id (or "openpet")
//    * menu homes: Menu::addEntry (main, things you DO) and
//      Menu::addSettingsEntry (settings, things you CONFIGURE or
//      inspect) - Marcus's two-homes ruling, Dec 21, 2026.
//      Register in setup(), which core calls after Menu::init().
//
//  THE CONTRACT - what a plugin owes core (Plugin, below):
//    * setup(services): wire hooks, register menu entries. Called
//      once from core setup(). No radio/screen grabs here beyond
//      registration - battles keep the BLE radio off until a
//      search starts, and that politeness is the pattern.
//    * loop(): called every core loop() iteration. Must never
//      block; core's inputs, PetLink, and authorize share the
//      loop. (Battles' connect exchange is the known exception
//      shape - bounded, and documented in its README.)
//    * displayActive(): true while the plugin owns the screen.
//      Core stands down face draws, preempts menu/gallery, and
//      answers authorize prompts "busy" while this is true -
//      a plugin mid-encounter outranks a prompt, exactly as
//      battles did in core. If you take the screen, you must
//      also give it back: timeouts on every state.
//    * busy(): true while the plugin is doing something the pet
//      should not sleep through (searching counts, not just
//      displaying). Core's idle-sleep checks this.
//    * iconState(): 0 = no badge, 1 = searching/working (core
//      pulses the top-left badge), 2 = linked/active (solid).
//      One badge shared by all plugins; highest state wins.
//
//  RELAY NAMESPACE (contract v2, v3.5.1, Marcus Dec 28, 2026):
//  "We can't have plugins changing the relay." So the relay
//  allow-lists ONE generic pattern, forever:
//      agent -> device   plugin.<id>.set / plugin.<id>.get
//      device -> agent   plugin.<id>.reply
//  Core (petlink.h + plugins.h dispatch) routes by <id> to the
//  ONE compiled-in plugin whose descriptor id matches, and only
//  ever to that plugin's own namespace: a plugin cannot claim a
//  core verb (authorize, mood.set, settings, postcards - those
//  types never reach dispatch), cannot answer for another
//  plugin, and a PET without the plugin compiled in replies
//  ok:false error:"not present" honestly. Live-only: an offline
//  PET gets a relay-synthesized "device offline" reply, never a
//  stale queued command. Wire shape:
//      {"type":"plugin.battles.get","id":"<req id>","data":{...}}
//      {"type":"plugin.battles.reply","id":"<req id>","ok":true,
//       "data":{...}}            (or "ok":false,"error":"...")
//  "data" is optional on requests, always a JSON object when
//  present, bounded (relay: whole message <= 4096 B; firmware:
//  serialized data <= 2048 B). The handler receives data as a
//  JSON-object string ("{}" when absent) and fills RelayReply:
//  ok + a JSON-object string in data[], or !ok + error[].
//  Reply data is capped at 511 chars - stats-sized, not a file
//  channel. Handler is OPTIONAL (nullptr = replies
//  "not supported"); a get-only plugin answers set with
//  ok:false error:"set not supported" rather than inventing
//  fake config. Handlers run in the PetLink receive path: be
//  quick, never block, never grab the screen from here.
//
//  Buttons: plugins do NOT read buttons directly. Menu entries
//  and menu pages (menu.h pageButton) are the input surface;
//  core owns button routing and PetLink button events. A plugin
//  that needs a press asks through its menu entry, or - like
//  authorize, which is core - it isn't a plugin.
//
//  Assets: a plugin declares the theme-pack frames it needs by
//  using them through the Services hooks and degrading honestly
//  when the pack lacks them (battles fall back to mood faces).
//  Never draw a wrong-slot frame; missing art = fallback, the
//  same rule the named-asset manifest will formalize.
// =====================================================================
#pragma once

#include "faces.h"  // Mood enum

namespace PluginApi {

// Core services handed to every plugin at setup(). Function
// pointers, not virtuals: this is a header-only firmware and the
// seam should cost nothing when a plugin is compiled out.
struct Services {
  const char* deviceId;              // provisioned id or "openpet"
  void (*enterMood)(Mood m);         // sticky local mood
  void (*releaseMood)();             // back to auto/agent layer
  void (*drawExtraFrame)(uint8_t frameIndex);  // pack frame + badges
  bool (*hasBattleFrames)();         // pack carries battle sprites?
  void (*sendEvent)(const char* event, const char* detail);
};

// What a relay handler fills in (contract v2, above). Core
// pre-zeroes it; handler sets ok and data (JSON object string)
// or leaves ok false and sets error (short machine-ish string).
struct RelayReply {
  bool ok;
  char data[512];
  char error[64];
};

// Optional relay handler: isSet distinguishes plugin.<id>.set
// (agent pushes config) from plugin.<id>.get (agent pulls
// stats/data). dataJson is the request's "data" object,
// serialized ("{}" when the agent sent none).
typedef void (*RelayHandler)(bool isSet, const char* dataJson,
                             RelayReply& reply);

// One compiled-in plugin. id is the stable machine name (matches
// the OPENPET_PLUGIN_<ID> define, the configurator checkbox key,
// and the relay namespace plugin.<id>.* - so ids are
// [a-z][a-z0-9_-]{0,23}); name is for humans (serial log,
// About page someday). relay may be nullptr.
struct Plugin {
  const char* id;
  const char* name;
  const char* version;  // plugin's own version, e.g. "1.0" -
                        // reported in the bin manifest
                        // (manifest.h, included-only list)
  void (*setup)(const Services& services);
  void (*loop)();
  bool (*displayActive)();
  bool (*busy)();
  int (*iconState)();
  RelayHandler relay;
};

}  // namespace PluginApi
