// =====================================================================
//  battles_plugin.h - Battles, the first OpenPET plugin (v3.5.1)
// ---------------------------------------------------------------------
//  Registration seam only: the encounter engine is battle.h beside
//  this file (BLE search, info exchange, sprite script, resolver
//  stub - read its header for the field-failure history that
//  shaped it). This file is the pattern every future plugin
//  copies; README.md in this directory is the guided tour.
//
//  Menu homes (Marcus, Dec 11 + Dec 21, 2026): TWO entries.
//    main:     "Battle!" / "Stop search" (stateful label) - DO
//    settings: "Stats" page - INSPECT (placeholder stat values
//              until the stat model is ruled; battle-stats-design.md)
// =====================================================================
#pragma once

#include <Arduino.h>
#include <TFT_eSPI.h>

#include "../../menu.h"
#include "../../plugin_api.h"
#include "battle.h"

namespace BattlesPlugin {

// The menu label follows the search state, so the old long-press
// toggle survives as a menu choice: "Battle!" starts a search,
// "Stop search" cancels the running one (user-cancel: no grumpy
// face - that beat is only for a search that timed out alone).
inline const char* menuLabel() {
  return (Battle::state() == Battle::SEARCHING ||
          Battle::state() == Battle::LINKED)
             ? "Stop search"
             : "Battle!";
}

// Stats page (settings home): the PET's current battle stats over
// the menu's dimmed face, About-page panel language. Values are
// the placeholder model (NVS-tunable, see battle.h loadStats);
// the page displays whatever the real model computes once ruled.
inline void drawStatsPage(TFT_eSPI& t) {
  const int panelW = 118, panelH = 110;
  const int panelX = (128 - panelW) / 2, panelY = (128 - panelH) / 2;
  const uint16_t panelBg = t.color565(18, 18, 22);
  t.fillRoundRect(panelX, panelY, panelW, panelH, 6, panelBg);
  t.drawRoundRect(panelX, panelY, panelW, panelH, 6,
                  t.color565(80, 80, 92));
  t.setTextDatum(MC_DATUM);
  t.setTextColor(TFT_WHITE, panelBg);
  t.drawString("Battle Stats", 64, panelY + 16, 2);
  t.setTextColor(t.color565(140, 200, 255), panelBg);
  char line[32];
  snprintf(line, sizeof(line), "Level %d", Battle::g_us.lvl);
  t.drawString(line, 64, panelY + 36, 2);
  t.setTextColor(TFT_WHITE, panelBg);
  snprintf(line, sizeof(line), "HP %d   ATK %d",
           Battle::g_us.hp, Battle::g_us.atk);
  t.drawString(line, 64, panelY + 56, 2);
  snprintf(line, sizeof(line), "DEF %d   SPD %d",
           Battle::g_us.def, Battle::g_us.spd);
  t.drawString(line, 64, panelY + 74, 2);
  t.setTextColor(t.color565(160, 160, 170), panelBg);
  t.drawString("placeholder model", 64, panelY + 94, 1);
}

inline void setup(const PluginApi::Services& services) {
  // Hooks only - the BLE radio stays off until a search starts.
  // Battle identity is the PetLink device id when provisioned.
  Battle::init(services.deviceId, services.enterMood,
               services.releaseMood, services.drawExtraFrame,
               services.hasBattleFrames, services.sendEvent);

  Menu::Entry battleEntry = {nullptr, menuLabel,
                             []() { Battle::toggleSearch(); },
                             "menu_battle", nullptr, nullptr,
                             false, nullptr};
  Menu::addEntry(battleEntry);

  Menu::Entry statsEntry = {"Stats", nullptr, nullptr,
                            nullptr, nullptr, drawStatsPage,
                            false, nullptr};
  Menu::addSettingsEntry(statsEntry);
}

inline void loop() { Battle::loop(); }

// Screen ownership: the sprite script owns the display while a
// battle runs (searching does not - the Thinking face is core's).
inline bool displayActive() { return Battle::displayActive(); }

// Sleep gate: any non-idle state (searching included) keeps her
// awake, as core's idle-sleep check did before the extraction.
inline bool busy() { return Battle::state() != Battle::IDLE; }

inline int iconState() { return Battle::iconState(); }

// Relay namespace handler (contract v2, v3.5.1): the exemplar
// for plugin.<id>.get/.set. Battles is GET-ONLY today - there
// is no agent-settable battle config yet (queue preferences
// arrive with the sprite-exchange/queue chunk), so set answers
// honestly instead of inventing fake config:
//   -> {"type":"plugin.battles.get","id":"r1"}
//   <- {"type":"plugin.battles.reply","id":"r1","ok":true,
//       "data":{"state":"idle","level":1,"hp":20,"atk":7,
//               "def":3,"spd":5,"stats_model":"placeholder"}}
// Stats are the same placeholder model the Stats page shows
// (battle-stats-design.md); when the real model is ruled, this
// reply grows fields - the envelope does not change.
inline void relay(bool isSet, const char* /*dataJson*/,
                  PluginApi::RelayReply& reply) {
  if (isSet) {
    reply.ok = false;
    strncpy(reply.error, "set not supported",
            sizeof(reply.error) - 1);
    return;
  }
  const char* state = "idle";
  switch (Battle::state()) {
    case Battle::SEARCHING: state = "searching"; break;
    case Battle::LINKED:    state = "linked";    break;
    case Battle::BATTLING:  state = "battling";  break;
    default: break;
  }
  snprintf(reply.data, sizeof(reply.data),
           "{\"state\":\"%s\",\"level\":%d,\"hp\":%d,"
           "\"atk\":%d,\"def\":%d,\"spd\":%d,"
           "\"stats_model\":\"placeholder\"}",
           state, Battle::g_us.lvl, Battle::g_us.hp,
           Battle::g_us.atk, Battle::g_us.def, Battle::g_us.spd);
  reply.ok = true;
}

inline const PluginApi::Plugin& descriptor() {
  static const PluginApi::Plugin plugin = {
      "battles", "Battles", "1.0", setup, loop,
      displayActive, busy, iconState, relay};
  return plugin;
}

}  // namespace BattlesPlugin
