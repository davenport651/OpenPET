// =====================================================================
//  plugins.h - compiled-in plugin registry (v3.5.1, Dec 28, 2026)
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
//  toggle + include + registry line below, AND its conditional
//  entry in ../manifest.h (the embedded bin manifest lists
//  included plugins + versions; forgetting under-reports).
//  Nothing else in core changes - that is the point of the
//  seam (plugin_api.h).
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

// ---- relay namespace dispatch (contract v2, v3.5.1) --------------
// Core-owned routing for plugin.<id>.set/.get (plugin_api.h).
// The id is validated here AND in petlink.h AND at the relay -
// containment in depth, because this is the one place agent
// input reaches plugin code. A plugin only ever sees its own
// namespace; core verbs never reach this function.
inline bool validPluginId(const char* id) {
  if (!id || id[0] < 'a' || id[0] > 'z') return false;
  size_t n = 0;
  for (const char* c = id; *c; c++, n++) {
    bool ok = (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') ||
              *c == '_' || *c == '-';
    if (!ok || n >= 24) return false;
  }
  return n >= 1;
}

inline void dispatchRelay(const char* pluginId, bool isSet,
                          const char* dataJson,
                          PluginApi::RelayReply& reply) {
  reply.ok = false;
  reply.data[0] = '\0';
  strncpy(reply.error, "not present", sizeof(reply.error) - 1);
  reply.error[sizeof(reply.error) - 1] = '\0';
  if (!validPluginId(pluginId)) {
    strncpy(reply.error, "bad plugin id", sizeof(reply.error) - 1);
    return;
  }
  int count;
  const PluginApi::Plugin* const* table = registry(count);
  for (int i = 0; i < count; i++) {
    if (strcmp(table[i]->id, pluginId) != 0) continue;
    if (!table[i]->relay) {
      strncpy(reply.error, "not supported", sizeof(reply.error) - 1);
      return;
    }
    table[i]->relay(isSet, dataJson ? dataJson : "{}", reply);
    reply.data[sizeof(reply.data) - 1] = '\0';  // handler-proof
    // A handler that claims ok must hand back a JSON object;
    // anything else is a plugin bug, reported, never forwarded
    // as-is into the reply envelope.
    if (reply.ok && reply.data[0] != '{') {
      reply.ok = false;
      strncpy(reply.error, "bad plugin reply", sizeof(reply.error) - 1);
    }
    if (!reply.ok && reply.error[0] == '\0')
      strncpy(reply.error, "plugin error", sizeof(reply.error) - 1);
    reply.error[sizeof(reply.error) - 1] = '\0';
    return;
  }
  // No compiled-in plugin with that id: "not present" stands.
}

}  // namespace Plugins
