// =====================================================================
//  settings.h - the Settings submenu's built-ins (v3.4.29)
// ---------------------------------------------------------------------
//  Marcus's spec (2026-12-22, after the postcard jingle proved
//  out): Settings is where the device is configured and inspected -
//      Brightness / Mute / Wi-Fi / About / Back / Exit
//  (Back/Exit are menu-core tail rows; About moved here from the
//  main menu, Mute moved here and finally persists.) This module
//  owns the four built-in rows and the state behind them; menu.h
//  owns the list mechanics. A future plugin that wants a settings
//  home registers with Menu::addSettingsEntry() the same way
//  registerEntries() below does - its row lands after these
//  built-ins, before Back/Exit (the two-homes ruling, menu.h).
//
//  BRIGHTNESS: the backlight (GPIO33, HIGH = on - board_pins.h)
//  was plain on/off, driven once by TFT_eSPI's init() from the
//  TFT_BL / TFT_BACKLIGHT_ON build flags; nothing else in the
//  firmware ever touched it (Sleepy is a mood face, not a
//  backlight state - there are no sleep/wake backlight call
//  sites to reconcile). init() takes the pin over with LEDC PWM
//  right after tft.init() in setup(): 20 kHz, 8-bit, duty
//  proportional to the chosen percent (HIGH = on, so 100% is a
//  constant high - exactly the old behaviour). Steps are
//  25/50/75/100%, Left/Right on the Brightness page adjust with
//  live preview (the page itself dims - that's the point), OK is
//  Back. The choice persists in NVS; no saved value = 100%.
//  If ledcAttach ever fails, the pin falls back to digital HIGH
//  (full brightness, pre-v3.4.29 behaviour) rather than dark.
//  Channel note: ledcAttach auto-allocates a free LEDC channel,
//  same as tone() does for the buzzer on GPIO13 - distinct pins,
//  no channel fight.
//
//  MUTE: Jingles::muted, the same flag playJingle() has always
//  checked (mood jingles and the v3.4.28 postcard jingle alike).
//  It was RAM-only and reset every reboot; now it persists in
//  NVS and init() restores it before the first mood can sing.
//  The row is a stayOpen toggle: OK flips it in place so the
//  [x] label updates without leaving Settings.
//
//  WI-FI page: a read-only report (Marcus's spec) - connected
//  SSID, assigned IP, the full MAC (v3.4.30, Marcus Dec 22: no
//  "MAC end" label - the format makes it obvious, and dropping
//  the label leaves room for all six octets), and relay state. No
//  on-device provisioning; that stays on serial (petlink.h).
//  Not-connected is a normal state here, not an error: SSID/IP
//  show dashes and the relay line says why. The MAC comes from
//  esp_read_mac(ESP_MAC_WIFI_STA) - the STA address the router
//  sees - which answers even when Wi-Fi never came up, unlike
//  WiFi.macAddress() before the radio starts.
//
//  NVS: its own "settings" Preferences namespace (keys
//  "brightness" = percent, "muted" = bool), deliberately NOT
//  petlink's namespace, so >link_reset forgetting the relay
//  config doesn't also forget how bright she is.
// =====================================================================
#pragma once

#include <Arduino.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <WiFi.h>
#include "esp_mac.h"

#include "board_pins.h"
#include "jingles.h"
#include "menu.h"
#include "petlink.h"  // linkStatus() for the Wi-Fi page's relay line

namespace Settings {

const char* const PREF_NAMESPACE = "settings";
const uint8_t BRIGHTNESS_STEPS[] = {25, 50, 75, 100};
const int BRIGHTNESS_STEP_COUNT = 4;
const uint32_t BACKLIGHT_PWM_HZ = 20000;
const uint8_t BACKLIGHT_PWM_BITS = 8;

uint8_t g_brightnessPct = 100;  // until init() loads NVS
bool g_pwmOk = false;

// Drive the backlight at the current percent. HIGH = on, so duty
// scales straight with percent; 100% = 255 = constant high.
inline void applyBrightness() {
  if (g_pwmOk) {
    ledcWrite(TFT_BL_PIN, (uint32_t)g_brightnessPct * 255 / 100);
  } else {
    pinMode(TFT_BL_PIN, OUTPUT);
    digitalWrite(TFT_BL_PIN, HIGH);  // fallback: pre-v3.4.29 on/off
  }
}

inline void saveBrightness() {
  Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) return;
  prefs.putUChar("brightness", g_brightnessPct);
  prefs.end();
}

inline void saveMuted() {
  Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) return;
  prefs.putBool("muted", Jingles::muted);
  prefs.end();
}

// Load persisted settings and take over the backlight pin. Call
// in setup() right after tft.init() (which just drove the pin
// digital HIGH) and before splash(), so the splash itself shows
// at the saved brightness and no jingle can beat the mute flag.
inline void init() {
  Preferences prefs;
  if (prefs.begin(PREF_NAMESPACE, true)) {
    g_brightnessPct = prefs.getUChar("brightness", 100);
    Jingles::muted = prefs.getBool("muted", false);
    prefs.end();
  }
  // Snap a stored value to the nearest step (hand-edited NVS, a
  // future step set): the page only ever offers the four steps.
  uint8_t snapped = BRIGHTNESS_STEPS[BRIGHTNESS_STEP_COUNT - 1];
  for (int i = 0; i < BRIGHTNESS_STEP_COUNT; i++) {
    if (g_brightnessPct <= BRIGHTNESS_STEPS[i]) {
      snapped = BRIGHTNESS_STEPS[i];
      break;
    }
  }
  g_brightnessPct = snapped;

  g_pwmOk = ledcAttach(TFT_BL_PIN, BACKLIGHT_PWM_HZ, BACKLIGHT_PWM_BITS);
  applyBrightness();
  Serial.printf("[settings] brightness %u%% (PWM %s), muted %s\n",
                g_brightnessPct, g_pwmOk ? "ok" : "FAILED - digital on",
                Jingles::muted ? "yes" : "no");
}

// Step brightness by dir (-1/+1), clamped at the ends (no wrap:
// Left at 25% jumping to 100% would be a nasty surprise in a dark
// room). Applies immediately for live preview and persists each
// change, so preemption or the idle timeout mid-adjust can't
// lose it - there is no separate "save on exit" to miss.
inline void stepBrightness(int dir) {
  int idx = BRIGHTNESS_STEP_COUNT - 1;
  for (int i = 0; i < BRIGHTNESS_STEP_COUNT; i++)
    if (g_brightnessPct == BRIGHTNESS_STEPS[i]) idx = i;
  idx += dir;
  if (idx < 0) idx = 0;
  if (idx >= BRIGHTNESS_STEP_COUNT) idx = BRIGHTNESS_STEP_COUNT - 1;
  if (BRIGHTNESS_STEPS[idx] == g_brightnessPct) return;
  g_brightnessPct = BRIGHTNESS_STEPS[idx];
  applyBrightness();
  saveBrightness();
  Serial.printf("[settings] brightness %u%%\n", g_brightnessPct);
}

inline void toggleMute() {
  Jingles::muted = !Jingles::muted;
  saveMuted();
  Serial.printf("[mute] %s\n", Jingles::muted ? "on" : "off");
}

// Agent-pushed settings (v3.5.3, Marcus Dec 25: settings.set over
// PetLink, newest wins, no human/agent locks - "If I can't trust
// my agent to work with me, I shouldn't share a PET with them").
// Same state + persistence as the menu rows; brightness snaps to
// the nearest step at-or-above, like init() does for stored NVS.
inline void setMuted(bool muted) {
  Jingles::muted = muted;
  saveMuted();
  Serial.printf("[mute] %s (agent)\n", muted ? "on" : "off");
}
inline uint8_t brightnessPct() { return g_brightnessPct; }
inline bool muted() { return Jingles::muted; }
inline void setBrightnessPct(int pct) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  uint8_t snapped = BRIGHTNESS_STEPS[BRIGHTNESS_STEP_COUNT - 1];
  for (int i = 0; i < BRIGHTNESS_STEP_COUNT; i++) {
    if (pct <= BRIGHTNESS_STEPS[i]) { snapped = BRIGHTNESS_STEPS[i]; break; }
  }
  g_brightnessPct = snapped;
  applyBrightness();
  saveBrightness();
  Serial.printf("[settings] brightness %u%% (agent)\n", g_brightnessPct);
}

// ---- pages ------------------------------------------------------------
// Same dark-panel language as the About page (main.cpp) and the
// menu list. Menu core repaints the dimmed background before the
// first draw; interactive repaints (brightness steps) redraw the
// opaque panel only.
inline void drawPanel(TFT_eSPI& t, int panelW, int panelH) {
  const int panelX = (128 - panelW) / 2, panelY = (128 - panelH) / 2;
  t.fillRoundRect(panelX, panelY, panelW, panelH, 6,
                  t.color565(18, 18, 22));
  t.drawRoundRect(panelX, panelY, panelW, panelH, 6,
                  t.color565(80, 80, 92));
}

inline void drawBrightnessPage(TFT_eSPI& t) {
  const int panelW = 118, panelH = 104;
  const int panelX = (128 - panelW) / 2, panelY = (128 - panelH) / 2;
  const uint16_t panelBg = t.color565(18, 18, 22);
  drawPanel(t, panelW, panelH);
  t.setTextDatum(MC_DATUM);
  t.setTextColor(TFT_WHITE, panelBg);
  t.drawString("Brightness", 64, panelY + 18, 2);
  char pct[8];
  snprintf(pct, sizeof(pct), "%u%%", g_brightnessPct);
  t.setTextColor(t.color565(140, 200, 255), panelBg);
  t.drawString(pct, 64, panelY + 44, 4);
  // Bar: outline + fill proportional to percent, step ticks at
  // the four stops so the ends read as ends.
  const int barX = panelX + 14, barW = panelW - 28;
  const int barY = panelY + 66, barH = 10;
  t.drawRoundRect(barX, barY, barW, barH, 3, t.color565(80, 80, 92));
  int fillW = (barW - 4) * g_brightnessPct / 100;
  if (fillW > 0)
    t.fillRoundRect(barX + 2, barY + 2, fillW, barH - 4, 2,
                    t.color565(40, 230, 90));
  t.setTextColor(t.color565(160, 160, 170), panelBg);
  t.drawString("< > step   OK back", 64, panelY + 92, 1);
}

// Brightness page buttons: Left/Right step (claimed), OK declines
// so menu core treats it as Back to the settings list.
inline bool brightnessPageButton(bool left, bool ok, bool right) {
  (void)ok;
  if (left) { stepBrightness(-1); return true; }
  if (right) { stepBrightness(+1); return true; }
  return false;
}

inline const char* relayStateText() {
  switch (PetLink::linkStatus()) {
    case PetLink::LINK_ONLINE:    return "linked";
    case PetLink::LINK_WIFI_ONLY: return "not linked";
    case PetLink::LINK_WIFI_DOWN: return "not joined";
    default:                      return "off";
  }
}

inline void drawWifiPage(TFT_eSPI& t) {
  const int panelW = 118, panelH = 116;
  const int panelY = (128 - panelH) / 2;
  const uint16_t panelBg = t.color565(18, 18, 22);
  drawPanel(t, panelW, panelH);
  t.setTextDatum(MC_DATUM);
  t.setTextColor(TFT_WHITE, panelBg);
  t.drawString("Wi-Fi", 64, panelY + 16, 4);

  bool joined = (WiFi.status() == WL_CONNECTED);
  String ssid = joined ? WiFi.SSID() : String("-");
  String ip = joined ? WiFi.localIP().toString() : String("-");
  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char macFull[18];
  snprintf(macFull, sizeof(macFull), "%02X:%02X:%02X:%02X:%02X:%02X",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

  // One line per fact, font 2 shrinking to font 1 when a long
  // SSID needs it (the menu list's rule). SSIDs past even that
  // truncate with ".." rather than painting over the panel edge.
  const char* labels[4] = {"SSID", "IP", "", "Relay"};
  String values[4] = {ssid, ip, String(macFull), String(relayStateText())};
  for (int i = 0; i < 4; i++) {
    String line = labels[i][0] ? String(labels[i]) + "  " + values[i]
                               : values[i];  // MAC: no label (above)
    int font = (t.textWidth(line, 2) <= panelW - 12) ? 2 : 1;
    // Never truncate the MAC (i == 2): a chopped address is worse
    // than a tight one, and font 1 fits all 17 chars in the panel.
    while (i != 2 && line.length() > 4 &&
           t.textWidth(line, font) > panelW - 12)
      line.remove(line.length() - 1);
    t.setTextColor(t.color565(140, 200, 255), panelBg);
    t.drawString(line, 64, panelY + 40 + i * 18, font);
  }
  t.setTextColor(t.color565(160, 160, 170), panelBg);
  t.drawString("any button: back", 64, panelY + 106, 1);
}

// Register the four built-in settings rows, in Marcus's order.
// About's page painter lives in main.cpp (it shares the splash
// text), so it arrives as a callback; the rest is this module's.
// Plugin settings entries registered later land after About.
inline void registerEntries(void (*drawAboutPage)(TFT_eSPI&)) {
  Menu::Entry brightness = {"Brightness", nullptr, nullptr, nullptr,
                            nullptr, drawBrightnessPage, false,
                            brightnessPageButton};
  Menu::addSettingsEntry(brightness);
  Menu::Entry mute = {nullptr,
                      []() { return Jingles::muted ? "Mute [x]"
                                                    : "Mute [ ]"; },
                      toggleMute, nullptr, nullptr, nullptr,
                      true, nullptr};  // stayOpen toggle
  Menu::addSettingsEntry(mute);
  Menu::Entry wifi = {"Wi-Fi", nullptr, nullptr, nullptr, nullptr,
                      drawWifiPage, false, nullptr};
  Menu::addSettingsEntry(wifi);
  Menu::Entry about = {"About", nullptr, nullptr, nullptr, nullptr,
                       drawAboutPage, false, nullptr};
  Menu::addSettingsEntry(about);
}

}  // namespace Settings
