// =====================================================================
//  plugins.h - compiled-in plugin registry (v3.5.0, Dec 28, 2026)
// ---------------------------------------------------------------------
//  The one place that decides which plugins this ROM carries.
//  Each plugin has a compile-time toggle:
//
//    OPENPET_PLUGIN_BATTLES   1 = Battles compiled in (default)
//                             0 = core only: no BLE, no Battle!
//                                 menu entry, smaller ROM
//
//  platformio.ini sets the default; the
//  s3minipro_st7789_core40_nobattles env flips it to prove core
//  stands alone. The configurator's plugin checkboxes project
//  sizes today and will drive these defines when its ROM-builder
//  compile step lands (configurator-design.md) - the checkbox
//  keys match the plugin ids in each descriptor.
//
//  Adding a plugin: create src/plugins/<name>/<name>_plugin.h
//  with a descriptor() (see battles/ for the exemplar), add its
//  toggle + include + registry line below. Nothing in core
//  changes - that is the point of the seam (plugin_api.h).
// =====================================================================
#pragma once

#include "../plugin_api.h"

#ifndef OPENPET_PLUGIN_BATTLES
#define OPENPET_PLUGIN_BATTLES 1
#endif

#if OPENPET_PLUGIN_BATTLES
#include "battles/battles_plugin.h"
#endif

namespace Plugins {

// The registry. Order = setup order = main-menu registration
// order (Battles first keeps "Battle!" at the top, as in core).
inline const PluginApi::Plugin* const* registry(int& count) {
  static const PluginApi::Plugin* const table[] = {
#if OPENPET_PLUGIN_BATTLES
      &BattlesPlugin::descriptor(),
#endif
      nullptr,  // sentinel; also keeps the table non-empty
  };
  count = (int)(sizeof(table) / sizeof(table[0])) - 1;
  return table;
}

inline void setupAll(const PluginApi::Services& services) {
  int count;
  const PluginApi::Plugin* const* table = registry(count);
  for (int i = 0; i < count; i++) {
    Serial.printf("[plugin] %s (%s) setup\n",
                  table[i]->name, table[i]->id);
    table[i]->setup(services);
  }
  if (count == 0) Serial.println("[plugin] none compiled in - core only");
}

inline void loop() {
  int count;
  const PluginApi::Plugin* const* table = registry(count);
  for (int i = 0; i < count; i++) table[i]->loop();
}

// Any plugin owns the screen right now? Core stands down face
// draws, preempts menu/gallery, and answers authorize "busy".
inline bool displayActive() {
  int count;
  const PluginApi::Plugin* const* table = registry(count);
  for (int i = 0; i < count; i++)
    if (table[i]->displayActive()) return true;
  return false;
}

// Any plugin mid-something she shouldn't sleep through?
inline bool busy() {
  int count;
  const PluginApi::Plugin* const* table = registry(count);
  for (int i = 0; i < count; i++)
    if (table[i]->busy()) return true;
  return false;
}

// Shared top-left badge: 0 none, 1 working (pulsing), 2 linked.
// Highest state among plugins wins.
inline int iconState() {
  int count, best = 0;
  const PluginApi::Plugin* const* table = registry(count);
  for (int i = 0; i < count; i++) {
    int st = table[i]->iconState();
    if (st > best) best = st;
  }
  return best;
}

}  // namespace Plugins
