// =====================================================================
//  petlink.h - PetLink client for Sera-vice firmware v3
// ---------------------------------------------------------------------
//  PetLink is the call-home link designed in ../petlink-relay-design.md
//  and implemented by ../petlink/petlink_relay.py: the board joins
//  Wi-Fi, dials OUT to a small WebSocket relay, and pairs with Sera's
//  agent client by device id. Nobody dials in; there are no port
//  forwards; the relay forwards a strict allow-list of JSON messages
//  and nothing else.
//
//  THIS FILE MATCHES petlink_relay.py EXACTLY (v0 protocol):
//   * The FIRST message on the socket must be the hello, inside the
//     relay's 10 s hello timeout:
//       {"type":"hello","device":<device_id>,"key":<device_key>,
//        "fw":"3.0","pack":<pack name>,"mood":<wire mood>}
//     The relay identifies the sender's role by hashing "key" against
//     its stored pair; extra fields (fw/pack/mood) are ignored by the
//     relay and kept for the agent. Keys travel inside the TLS
//     connection, never in the URL.
//   * Relay's hello reply:
//       {"type":"hello","device":<id>,"server_time":<epoch>,
//        "server_time_iso":<iso>}
//     We keep server_time as our clock (design: the board gains a
//     clock from the relay, no NTP work).
//   * Device -> agent allow-list is ONLY: heartbeat, event, mood.ack,
//     image.ack (v3.3), approval.answer (v3.4.24), and the plugin
//     namespace reply plugin.<id>.reply (v3.5.1, below). In
//     particular there is no "status" message
//     from the device: a forwarded "status.get" is answered with a
//     fresh heartbeat (the relay caches the latest heartbeat for
//     offline answers).
//   * Agent -> device (forwarded by the relay): mood.set, mood.clear,
//     status.get, approval.request (v3.4.24, authorize.h),
//     plugin.<id>.set / plugin.<id>.get (v3.5.1 - the ONE generic
//     plugin namespace pattern the relay allow-lists forever, so
//     plugins never change the relay; core dispatch in
//     plugins.h routes to the matching plugin only, reply is
//     plugin.<id>.reply {id, ok, data|error}, live-only), and
//     (v3.3) image.begin / image.chunk / image.end -
//     the postcard push: 1-8 raw RGB565 frames (32768 B each, the
//     theme-pack frame format) arrive base64-chunked, are verified
//     (byte count + SHA-256). 1 frame = still, 2 = animation (or
//     2 pages with mode:"pages"), 3-8 = multipage postcard - which
//     IS the agent text-card system (Marcus ruling Dec 29: no
//     separate text cards; pure text = black bg + caption frame).
//     Optional captions:[...] carries one caption per page.
//     Mood names on the wire are lowercase:
//     content happy thinking excited smug worried grumpy sleepy.
//   * mood.set holds for hold_s seconds, then the local mood engine
//     resumes (main.cpp's transient-mood expiry does exactly this).
//     Local interaction always wins: any local enterMood() overrides
//     the push, and physical interactions are reported as events.
//   * Messages are capped at 4096 bytes by the relay; ours are tiny.
//   * Reconnect: capped exponential backoff 2 s -> 60 s (design doc).
//
//  PROVISIONING (serial, runtime - never compiled in):
//  Lines starting with '>' are intercepted by main.cpp's serial
//  reader BEFORE the theme-pack watcher, buffered to end-of-line and
//  handed to handleProvisionLine() here. They are never fed to the
//  SRPK matcher or the mood letters, so a password containing 'c' or
//  even "SRPK" can do no harm. Commands (GETTING_STARTED.md step 3):
//      >wifi_add=<ssid>        stage an SSID
//      >wifi_pass=<password>   save staged SSID + password to NVS
//      >relay_url=wss://host/path
//      >device_id=<id>
//      >device_name=<name>     display name for the boot splash
//                              subtitle (v3.4.2; cosmetic, no link
//                              restart). Unset: derived from
//                              device_id, capitalized; no id either:
//                              "OpenPET-mini". Empty value clears it.
//      >device_key=<key>       saved, never echoed back
//      >approval_secret=<s>    authorize HMAC secret (v3.4.24),
//                              saved, never echoed; empty clears
//      >link_reset             forget ALL of the above (NVS wipe)
//      >link_status            show config state (secrets: set/not set)
//      >approval_test=<nonce>  local authorize test prompt (v3.4.25,
//                              configurator ceremony; no relay - the
//                              signed verdict returns over serial)
//      >approval_test_cancel=<nonce>  dismiss that local test prompt
//      >config={...}           one-line JSON with any subset of
//                              ssid/pass/relay_url/device_id/device_key/
//                              device_name
//                              - the PC-configurator path: everything
//                              lands at once, applied together
//      >reboot                 restart the board (config kept)
//  Setters do NOT restart the link on the spot: each one schedules a
//  single restart ~2.5 s after the LAST command of a burst, so a
//  pasted block of lines (or a configurator writing at machine speed)
//  can't tear down an attempt mid-connect - that per-command restart
//  was the December 2026 "cannot set config" race.
//  Up to MAX_WIFI_NETWORKS networks are saved so she can roam.
//  Everything lives in the "petlink" Preferences (NVS) namespace;
//  WiFi.persistent(false) stops the Arduino core keeping a second
//  copy of the credentials in its own NVS store.
//
//  TLS NOTE (deliberate v3 trade-off, flagged in BUILDLOG): the
//  WebSockets client is used without a pinned CA, i.e. the TLS
//  handshake encrypts but does not yet verify the relay's chain -
//  there is no provisioning path for a CA cert yet. The home relay
//  sits behind a Let's Encrypt proxy; pinning that root (or adding
//  a >relay_ca= provisioning step) is the known follow-up.
// =====================================================================
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <WebSocketsClient.h>
#include <WiFi.h>
#include <esp_arduino_version.h>
#if ESP_ARDUINO_VERSION_MAJOR >= 4
// Core 4.0 ships mbedTLS 4 / TF-PSA-Crypto: the old
// mbedtls/sha256.h one-shot is gone, PSA hash API replaces it.
#include <psa/crypto.h>
#else
#include "mbedtls/sha256.h"
#endif

#include "faces.h"  // Mood enum + MOOD_COUNT
#include "themepack.h"  // pack/frame staging + hashes (v3.5.3)

namespace PetLink {

constexpr const char* FW_VERSION = "3.5.7";  // multipage postcards = agent text cards (Marcus ruling Dec 29, 2026)
const int MAX_WIFI_NETWORKS = 4;
const char* const PREF_NAMESPACE = "petlink";
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 15000UL;
const unsigned long HEARTBEAT_INTERVAL_MS = 30000UL;
const unsigned long BACKOFF_START_MS = 2000UL;
const unsigned long BACKOFF_MAX_MS = 60000UL;
const unsigned long DEFAULT_HOLD_S = 300UL;  // mood.set without hold_s

// ---- wire mood names (lowercase, per the relay design) --------------
inline const char* moodWireName(Mood m) {
  static const char* const NAMES[MOOD_COUNT] = {
      "content", "happy", "thinking", "excited",
      "smug",    "worried", "grumpy",  "sleepy"};
  if (m < 0 || m >= MOOD_COUNT) return "content";
  return NAMES[m];
}

inline bool moodFromWireName(const char* s, Mood& out) {
  if (!s) return false;
  for (int i = 0; i < MOOD_COUNT; i++) {
    if (strcasecmp(s, moodWireName((Mood)i)) == 0) {
      out = (Mood)i;
      return true;
    }
  }
  return false;
}

// ---- callbacks into main.cpp (the mood engine lives there) ----------
typedef Mood (*MoodProvider)();  // current mood, for hello/heartbeat
typedef Mood (*MoodSetHandler)(Mood mood, unsigned long holdMs, const char* id);
typedef Mood (*MoodClearHandler)(const char* id);
// A verified postcard (1-8 RGB565 frames, frames*32768 bytes) is
// ready: main.cpp stores/displays it. pages=true means multipage
// (frames are pages the user flips through), false = still (1) or
// two-frame animation (2). captions points at IMAGE_MAX_FRAMES
// 49-byte rows, one caption per page ("" = none); caption is the
// card-level/gallery caption.
// caption: optional image.begin field (v3.4.27, gallery card
// caption); "" when the agent sent none. Old agents unaffected.
// jingle: optional image.begin field (v3.4.28, Marcus: "can you
// give the postcard a jingle to play?") - an RTTTL string played
// when the postcard lands; "" when none. Agent-supplied sound, so
// it is length-capped here (96 chars, truncated), the RTTTL player
// is hardened against garbage (jingles.h), and the menu Mute
// toggle governs it like every other jingle.
typedef bool (*ImageHandler)(const char* id, int frames, bool pages,
                             const uint8_t* data, size_t len,
                             unsigned long holdMs, const char* caption,
                             const char (*captions)[49],
                             const char* jingle, bool* displayedOut);
// Authorize primitive (v3.4.24, authorize.h): an approval.request
// arrived. main.cpp glue verifies the HMAC + preemption policy and
// raises the prompt; petlink.h only carries the bytes.
typedef void (*ApprovalHandler)(const char* id, const char* prompt,
                                const char* cls, unsigned long timeoutS,
                                const char* macHex);
// Local serial authorize test (v3.4.25): provisioning lines ask
// main.cpp glue to raise/dismiss the test prompt; petlink.h only
// parses the line, authorize.h owns the prompt + signing.
typedef void (*ApprovalTestHandler)(const char* nonce);
typedef void (*ApprovalTestCancelHandler)(const char* nonce);
// Plugin relay namespace (v3.5.1, plugin_api.h contract v2):
// petlink.h parses/validates plugin.<id>.set/.get and owns the
// reply envelope; main.cpp glue hands the request to core
// dispatch (Plugins::dispatchRelay). The handler fills
// dataJson (JSON object string, <=511 chars) + ok, or error.
// petlink.h deliberately does not include plugin_api.h - the
// seam is plain buffers, like every other callback here.
// Agent presence (v3.5.2, dead mood): relay-originated
// agent.presence {online} - the relay reports who is in the
// room; neither peer can forge it (not in either allow-list).
// main.cpp's watchdog consumes it. "working" is a pushable wire
// mood (thinking-face fallback, working pack frame when present);
// "dead" is NOT in the wire enum and never will be - device-local.
typedef void (*PresenceHandler)(bool online);
// Settings.set (v3.5.3): main.cpp glue applies to settings.h
// (petlink.h must not include it - settings.h includes petlink.h
// for linkStatus). Fills applied state for the ack.
typedef bool (*SettingsHandler)(bool hasMute, bool mute,
                                bool hasBrightness, int brightness,
                                bool& muteOut, int& brightnessOut);
// Wi-Fi push state for heartbeat (v3.5.3): SSID last pushed by
// the agent + outcome once known: "" none, "pending" stored and
// switching, "joined" up on the new network, "fallback" up on a
// previous network after the new one failed to join.
String g_wifiPushSsid;
const char* g_wifiPushResult = "";
// ImageHandler's displayedOut (v3.5.3 postcard ack): shown =
// filed in agent layer, displayed = actually on screen now (not
// covered by local mood/menu/gallery/dead face).
typedef void (*PluginRelayHandler)(const char* pluginId, bool isSet,
                                   const char* dataJson, bool& ok,
                                   char* dataOut, size_t dataCap,
                                   char* errorOut, size_t errorCap);

MoodProvider g_moodProvider = nullptr;
MoodSetHandler g_moodSetHandler = nullptr;
MoodClearHandler g_moodClearHandler = nullptr;
ImageHandler g_imageHandler = nullptr;
ApprovalHandler g_approvalHandler = nullptr;
ApprovalTestHandler g_approvalTestHandler = nullptr;
ApprovalTestCancelHandler g_approvalTestCancelHandler = nullptr;
PluginRelayHandler g_pluginRelayHandler = nullptr;
PresenceHandler g_presenceHandler = nullptr;
SettingsHandler g_settingsHandler = nullptr;
// Dead-mood state for the heartbeat, maintained by main.cpp:
// "alive" | "worried" | "dead" | "unknown" + seconds since the
// agent was last present (-1 = never/unknown).
const char* g_agentState = "unknown";
bool g_lastPushWorking = false;  // set before mood-set callback
long g_agentAbsentS = -1;
char g_packName[27] = "";

inline void setMoodProvider(MoodProvider fn) { g_moodProvider = fn; }
inline void onMoodSet(MoodSetHandler fn) { g_moodSetHandler = fn; }
inline void onMoodClear(MoodClearHandler fn) { g_moodClearHandler = fn; }
inline void onImage(ImageHandler fn) { g_imageHandler = fn; }
inline void onApproval(ApprovalHandler fn) { g_approvalHandler = fn; }
inline void onApprovalTest(ApprovalTestHandler fn) {
  g_approvalTestHandler = fn;
}
inline void onApprovalTestCancel(ApprovalTestCancelHandler fn) {
  g_approvalTestCancelHandler = fn;
}
inline void onPluginRelay(PluginRelayHandler fn) {
  g_pluginRelayHandler = fn;
}
inline void onPresence(PresenceHandler fn) { g_presenceHandler = fn; }
inline void onSettings(SettingsHandler fn) { g_settingsHandler = fn; }
inline void setPackName(const char* name) {
  strncpy(g_packName, name ? name : "", sizeof(g_packName) - 1);
  g_packName[sizeof(g_packName) - 1] = '\0';
}

inline Mood currentMood() {
  return g_moodProvider ? g_moodProvider() : MOOD_CONTENT;
}

// ---- configuration (NVS) ---------------------------------------------
struct Config {
  String ssids[MAX_WIFI_NETWORKS];
  String passes[MAX_WIFI_NETWORKS];
  int wifiCount = 0;
  String relayUrl;
  String deviceId;
  String deviceKey;
  String deviceName;  // splash subtitle (v3.4.2); "" = derive
  String approvalSecret;  // authorize HMAC secret (v3.4.24); serial-only
};
Config g_cfg;
String g_pendingSsid;  // staged by >wifi_add=, committed by >wifi_pass=

inline void loadConfig() {
  Preferences prefs;
  g_cfg = Config();
  if (!prefs.begin(PREF_NAMESPACE, true)) return;
  g_cfg.wifiCount = (int)prefs.getUInt("wifi_count", 0);
  if (g_cfg.wifiCount > MAX_WIFI_NETWORKS) g_cfg.wifiCount = MAX_WIFI_NETWORKS;
  if (g_cfg.wifiCount < 0) g_cfg.wifiCount = 0;
  for (int i = 0; i < g_cfg.wifiCount; i++) {
    char k[12];
    snprintf(k, sizeof(k), "ssid%d", i);
    g_cfg.ssids[i] = prefs.getString(k, "");
    snprintf(k, sizeof(k), "pass%d", i);
    g_cfg.passes[i] = prefs.getString(k, "");
  }
  g_cfg.relayUrl = prefs.getString("relay_url", "");
  g_cfg.deviceId = prefs.getString("device_id", "");
  g_cfg.deviceKey = prefs.getString("device_key", "");
  g_cfg.deviceName = prefs.getString("device_name", "");
  g_cfg.approvalSecret = prefs.getString("approval_secret", "");
  prefs.end();
}

inline void saveWifiList() {
  Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) return;
  prefs.putUInt("wifi_count", (uint32_t)g_cfg.wifiCount);
  for (int i = 0; i < g_cfg.wifiCount; i++) {
    char k[12];
    snprintf(k, sizeof(k), "ssid%d", i);
    prefs.putString(k, g_cfg.ssids[i]);
    snprintf(k, sizeof(k), "pass%d", i);
    prefs.putString(k, g_cfg.passes[i]);
  }
  prefs.end();
}

inline void saveString(const char* key, const String& value) {
  Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) return;
  prefs.putString(key, value);
  prefs.end();
}

// The name the boot splash shows under "OpenPET" (v3.4.2).
// Resolution order: explicit device_name, else device_id with its
// first letter capitalized (an already-provisioned unit named e.g.
// "seravice" in PetLink comes up "Seravice" with zero
// re-provisioning), else the generic class name.
inline String displayName() {
  if (g_cfg.deviceName.length()) return g_cfg.deviceName;
  if (g_cfg.deviceId.length()) {
    String n = g_cfg.deviceId;
    if (n[0] >= 'a' && n[0] <= 'z') n[0] = n[0] - 'a' + 'A';
    return n;
  }
  return String("OpenPET-mini");
}

inline bool linkConfigured() {
  return g_cfg.wifiCount > 0 && g_cfg.relayUrl.length() > 0 &&
         g_cfg.deviceId.length() > 0 && g_cfg.deviceKey.length() > 0;
}

// ---- connection state ---------------------------------------------------
WebSocketsClient g_ws;
bool g_wsStarted = false;
bool g_wsBlocked = false;  // bad URL / missing creds until config changes
bool g_authed = false;
unsigned long g_backoffMs = BACKOFF_START_MS;
unsigned long g_lastHeartbeatAt = 0;

enum WifiState : uint8_t { WIFI_IDLE, WIFI_CONNECTING, WIFI_UP };
WifiState g_wifiState = WIFI_IDLE;
int g_netIdx = 0;
unsigned long g_attemptStartedAt = 0;
unsigned long g_nextWifiAttemptAt = 0;

// Debounced link restart (see the header note): setters schedule ONE
// restart a few seconds after the last provisioning command of a
// burst instead of restarting per command.
bool g_restartPending = false;
unsigned long g_restartAt = 0;

// Server clock learned from the hello reply (epoch seconds).
uint32_t g_serverEpochSync = 0;
unsigned long g_millisSync = 0;
bool g_timeSynced = false;

inline uint32_t epochNow() {
  if (!g_timeSynced) return 0;
  return g_serverEpochSync + (uint32_t)((millis() - g_millisSync) / 1000UL);
}

inline bool linkUp() { return g_authed; }

// Coarse link state for the on-screen status icon (drawn by main.cpp).
enum LinkStatus : uint8_t {
  LINK_OFF,        // no Wi-Fi saved - local-only pet
  LINK_WIFI_DOWN,  // Wi-Fi configured but not joined
  LINK_WIFI_ONLY,  // Wi-Fi joined, relay socket not authenticated
  LINK_ONLINE      // relay hello accepted - fully linked
};
inline LinkStatus linkStatus() {
  if (g_cfg.wifiCount == 0) return LINK_OFF;
  if (g_wifiState != WIFI_UP) return LINK_WIFI_DOWN;
  return g_authed ? LINK_ONLINE : LINK_WIFI_ONLY;
}

// ---- outgoing messages --------------------------------------------------
inline bool sendJson(JsonDocument& doc) {
  if (!g_ws.isConnected()) return false;
  String out;
  serializeJson(doc, out);
  return g_ws.sendTXT(out);
}

inline void sendHeartbeat() {
  if (!g_authed) return;
  JsonDocument doc;
  doc["type"] = "heartbeat";
  doc["uptime_s"] = millis() / 1000UL;
  doc["rssi"] = (long)WiFi.RSSI();
  doc["mood"] = moodWireName(currentMood());
  doc["fw"] = FW_VERSION;
  doc["pack"] = g_packName;
  doc["agent_state"] = g_agentState;      // v3.5.2 dead-mood flag
  doc["agent_absent_s"] = g_agentAbsentS; // seconds, -1 unknown
  doc["storage"] = "full";  // v3.5.3: full pack / single-frame / none
  doc["pack_frames"] = ThemePack::active() ? ThemePack::artFrameCount() : 0;
  doc["wifi_ssid"] = WiFi.status() == WL_CONNECTED ? WiFi.SSID() : "";
  if (g_wifiPushResult[0]) {
    doc["wifi_push_ssid"] = g_wifiPushSsid;
    doc["wifi_push"] = g_wifiPushResult;
  }
  if (sendJson(doc)) g_lastHeartbeatAt = millis();
}

// Physical interactions, reported to the agent (button/shake/flip/
// pickup). No-op while offline - local life goes on regardless.
inline void sendEvent(const char* event, const char* detail) {
  if (!g_authed) return;
  JsonDocument doc;
  doc["type"] = "event";
  doc["event"] = event;
  doc["detail"] = detail;
  sendJson(doc);
}

inline void sendAck(const char* id, Mood applied, uint32_t heldUntil,
                    bool have = true, bool appliedFlag = true,
                    const char* reason = nullptr) {
  if (!g_authed) return;
  JsonDocument doc;
  doc["type"] = "mood.ack";
  doc["id"] = id;
  doc["mood"] = moodWireName(applied);
  doc["held_until"] = heldUntil;
  doc["have"] = have;          // v3.5.3 frame negotiation
  doc["applied"] = appliedFlag;
  if (reason) doc["reason"] = reason;
  sendJson(doc);
}

// Authorize answer (v3.4.24): verdict + HMAC over the nonce, signed
// in authorize.h. The relay forwards; verification is agent-side.
inline void sendApprovalAnswer(const char* id, const char* verdict,
                               const char* macHex) {
  if (!g_authed) return;
  JsonDocument doc;
  doc["type"] = "approval.answer";
  doc["id"] = id;
  doc["verdict"] = verdict;
  doc["mac"] = macHex;
  sendJson(doc);
}

inline void sendImageAck(const char* id, bool shown, const char* reason,
                         bool displayed = false) {
  if (!g_authed) return;
  JsonDocument doc;
  doc["type"] = "image.ack";
  doc["id"] = id;
  doc["shown"] = shown;
  doc["displayed"] = displayed;  // v3.5.3: on screen NOW, not just filed
  if (reason) doc["reason"] = reason;
  sendJson(doc);
}

// ---- v3.5.3 session-bundle acks -------------------------------------
// Every transaction the agent waits on ends in one of these (or a
// relay-synthesized ok:false when offline, or agent-side timeout =
// known failure). The relay forwards; it never originates these.
inline void sendPackManifestAck(const char* id, bool ok,
                                const bool* have, const int* slots,
                                int count, const char* reason) {
  if (!g_authed) return;
  JsonDocument doc;
  doc["type"] = "pack.manifest.ack";
  doc["id"] = id;
  doc["ok"] = ok;
  doc["storage"] = "full";
  doc["pack"] = ThemePack::active() ? ThemePack::name() : "";
  JsonArray haveArr = doc["have"].to<JsonArray>();
  JsonArray missing = doc["missing"].to<JsonArray>();
  for (int i = 0; i < count; i++) {
    haveArr.add(have[i]);
    if (!have[i]) missing.add(slots[i]);
  }
  if (reason) doc["reason"] = reason;
  sendJson(doc);
}
inline void sendPackAck(const char* id, bool ok, const char* reason) {
  if (!g_authed) return;
  JsonDocument doc;
  doc["type"] = "pack.ack";
  doc["id"] = id;
  doc["ok"] = ok;
  doc["committed"] = ok;
  doc["name"] = ThemePack::active() ? ThemePack::name() : "";
  doc["frames"] = ThemePack::active() ? ThemePack::artFrameCount() : 0;
  if (reason) doc["reason"] = reason;
  sendJson(doc);
}
inline void sendFrameAck(const char* id, bool ok, int slot,
                         const char* reason) {
  if (!g_authed) return;
  JsonDocument doc;
  doc["type"] = "frame.ack";
  doc["id"] = id;
  doc["ok"] = ok;
  doc["slot"] = slot;
  if (reason) doc["reason"] = reason;
  sendJson(doc);
}
inline void sendSettingsAck(const char* id, bool ok, bool mute,
                            int brightness, const char* reason,
                            const char* wifiPendingSsid = nullptr) {
  if (!g_authed) return;
  JsonDocument doc;
  doc["type"] = "settings.ack";
  doc["id"] = id;
  doc["ok"] = ok;
  doc["mute"] = mute;
  doc["brightness"] = brightness;
  if (wifiPendingSsid) {
    // Acked BEFORE switching (v3.5.3): stored, switch follows,
    // result lands in heartbeat wifi_push after reconnect.
    doc["wifi_ssid"] = wifiPendingSsid;
    doc["wifi"] = "pending";
  }
  if (reason) doc["reason"] = reason;
  sendJson(doc);
}

// SHA-256 first-16-hex of a buffer (postcard hash convention,
// reused for frame hashes in negotiation).
inline void sha256Hex16(const uint8_t* data, size_t len, char* out17) {
  uint8_t digest[32];
#if ESP_ARDUINO_VERSION_MAJOR >= 4
  psa_crypto_init();
  size_t digestLen = 0;
  psa_hash_compute(PSA_ALG_SHA_256, data, len, digest,
                   sizeof(digest), &digestLen);
#else
  mbedtls_sha256(data, len, digest, 0);
#endif
  for (int i = 0; i < 8; i++) snprintf(out17 + 2 * i, 3, "%02x", digest[i]);
  out17[16] = '\0';
}

// Hash of the pack's art frame `slot`, or false when the slot
// doesn't exist (no pack / beyond art count - postcard slots are
// never art, so slot 15 on an old pack is honestly "don't have").
inline bool packFrameHash(int slot, char* out17) {
  if (!ThemePack::active() || slot < 0 ||
      slot >= ThemePack::artFrameCount())
    return false;
  static uint8_t* buf = nullptr;
  if (!buf) {
    buf = (uint8_t*)ps_malloc(ThemePack::FRAME_BYTES);
    if (!buf) buf = (uint8_t*)malloc(ThemePack::FRAME_BYTES);
    if (!buf) return false;
  }
  if (!ThemePack::readFrame((uint8_t)slot, (uint16_t*)buf)) return false;
  sha256Hex16(buf, ThemePack::FRAME_BYTES, out17);
  return true;
}

// Plugin namespace reply (v3.5.1): plugin.<id>.reply, the only
// device->agent plugin type. dataJson must be a JSON object
// string (dispatch guarantees it); it is embedded as a real
// object, not a quoted string.
inline void sendPluginReply(const char* pluginId, const char* reqId,
                            bool ok, const char* dataJson,
                            const char* error) {
  if (!g_authed) return;
  JsonDocument doc;
  char type[40];
  snprintf(type, sizeof(type), "plugin.%s.reply", pluginId);
  doc["type"] = type;
  doc["id"] = reqId ? reqId : "";
  doc["ok"] = ok;
  if (ok) {
    JsonDocument data;
    if (dataJson && !deserializeJson(data, dataJson) &&
        data.is<JsonObject>())
      doc["data"] = data;
    else
      doc["data"] = JsonObject();
  } else {
    doc["error"] = error ? error : "plugin error";
  }
  sendJson(doc);
}

// ---- postcard receiver (v3.3; multipage v3.5.7) ----------------------
// image.begin announces 1-8 frames (32768 B each, RGB565 - the pack
// frame format) and a chunk count; image.chunk messages carry
// base64 (<= 3072 chars each) in seq order; image.end carries the
// first 16 hex chars of the payload's SHA-256. Only a complete,
// hash-verified image reaches the handler - anything else is a
// silent drop plus a reject ack, never a partial draw.
// Multipage (Marcus Dec 29): frames>2, or mode:"pages" at any
// count, means pages to flip through - agent text cards are just
// multipage postcards (black/null bg + caption frame for pure
// text). Max 8 pages = 256 KB staging in PSRAM, 120 chunks.
const size_t IMAGE_FRAME_BYTES = 32768;
const int IMAGE_MAX_FRAMES = 8;
const size_t IMAGE_MAX_BYTES = IMAGE_MAX_FRAMES * IMAGE_FRAME_BYTES;
const int IMAGE_MAX_CHUNKS = 120;  // 8 frames * 15 chunks
const unsigned long IMAGE_RX_TIMEOUT_MS = 30000UL;

bool g_imgActive = false;
char g_imgId[48] = "";
int g_imgFrames = 0;
size_t g_imgExpected = 0;
size_t g_imgReceived = 0;
int g_imgChunks = 0;
int g_imgNextSeq = 0;
unsigned long g_imgHoldMs = 0;
char g_imgCaption[49] = "";  // optional, for the gallery card
char g_imgCaptions[IMAGE_MAX_FRAMES][49] = {};  // per-page captions
bool g_imgPages = false;     // multipage vs still/animation
char g_imgJingle[97] = "";   // optional RTTTL, played on landing
unsigned long g_imgLastAt = 0;
uint8_t* g_imgBuf = nullptr;

inline void imageReset() {
  g_imgActive = false;
  g_imgReceived = 0;
  g_imgNextSeq = 0;
  g_imgCaption[0] = '\0';
  for (int i = 0; i < IMAGE_MAX_FRAMES; i++) g_imgCaptions[i][0] = '\0';
  g_imgPages = false;
  g_imgJingle[0] = '\0';
  if (g_imgBuf) {
    free(g_imgBuf);
    g_imgBuf = nullptr;
  }
}

inline int b64Value(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

// Decode one base64 chunk into buf at offset; returns bytes written,
// or -1 on invalid input / overflow.
inline long b64DecodeInto(const char* in, uint8_t* buf, size_t cap,
                          size_t offset) {
  size_t written = 0;
  uint32_t acc = 0;
  int nbits = 0;
  for (const char* p = in; *p; p++) {
    if (*p == '=') break;
    int v = b64Value(*p);
    if (v < 0) return -1;
    acc = (acc << 6) | (uint32_t)v;
    nbits += 6;
    if (nbits >= 8) {
      nbits -= 8;
      if (offset + written >= cap) return -1;
      buf[offset + written++] = (uint8_t)(acc >> nbits);
    }
  }
  return (long)written;
}

inline void handleImageBegin(JsonDocument& doc) {
  const char* id = doc["id"];
  if (!id) id = "";
  int frames = doc["frames"].as<int>();
  size_t bytes = doc["bytes"].as<size_t>();
  int chunks = doc["chunks"].as<int>();
  unsigned long holdS = doc["hold_s"].as<unsigned long>();
  if (doc["hold_s"].isNull()) holdS = DEFAULT_HOLD_S;
  if (g_imgActive)  // v3.5.3: old session ends honestly, not silently
    sendImageAck(g_imgId, false, "superseded");
  imageReset();
  const char* mode = doc["mode"];
  bool pages = frames > 2 || (mode && strcmp(mode, "pages") == 0);
  if (frames < 1 || frames > IMAGE_MAX_FRAMES ||
      bytes != (size_t)frames * IMAGE_FRAME_BYTES || chunks < 1 ||
      chunks > IMAGE_MAX_CHUNKS) {
    Serial.printf("[link] image.begin rejected (frames=%d bytes=%u chunks=%d)\n",
                  frames, (unsigned)bytes, chunks);
    sendImageAck(id, false, "bad begin");
    return;
  }
  g_imgBuf = (uint8_t*)ps_malloc(bytes);
  if (!g_imgBuf) g_imgBuf = (uint8_t*)malloc(bytes);
  if (!g_imgBuf) {
    sendImageAck(id, false, "out of memory");
    return;
  }
  const char* caption = doc["caption"];
  strncpy(g_imgCaption, caption ? caption : "", sizeof(g_imgCaption) - 1);
  g_imgCaption[sizeof(g_imgCaption) - 1] = '\0';
  // Per-page captions (v3.5.7): captions[i] overlays page i. A page
  // with no entry falls back to the card caption on page 0 only -
  // repeating one caption on every page would be noise.
  JsonArray caps = doc["captions"].as<JsonArray>();
  for (int i = 0; i < frames && i < (int)caps.size(); i++) {
    const char* c = caps[i];
    if (c) {
      strncpy(g_imgCaptions[i], c, sizeof(g_imgCaptions[i]) - 1);
      g_imgCaptions[i][sizeof(g_imgCaptions[i]) - 1] = '\0';
    }
  }
  if (!g_imgCaptions[0][0] && g_imgCaption[0])
    strncpy(g_imgCaptions[0], g_imgCaption, sizeof(g_imgCaptions[0]) - 1);
  g_imgPages = pages;
  const char* jingle = doc["jingle"];
  strncpy(g_imgJingle, jingle ? jingle : "", sizeof(g_imgJingle) - 1);
  g_imgJingle[sizeof(g_imgJingle) - 1] = '\0';
  strncpy(g_imgId, id, sizeof(g_imgId) - 1);
  g_imgId[sizeof(g_imgId) - 1] = '\0';
  g_imgFrames = frames;
  g_imgExpected = bytes;
  g_imgChunks = chunks;
  g_imgHoldMs = holdS * 1000UL;
  g_imgActive = true;
  g_imgLastAt = millis();
  Serial.printf("[link] image.begin id=%s frames=%d%s bytes=%u chunks=%d hold=%lus\n",
                g_imgId, frames, pages ? " pages" : "", (unsigned)bytes,
                chunks, holdS);
}

inline void handleImageChunk(JsonDocument& doc) {
  if (!g_imgActive) return;
  const char* id = doc["id"];
  if (!id || strcmp(id, g_imgId) != 0) return;
  int seq = doc["seq"].as<int>();
  const char* data = doc["data"];
  if (!data || seq != g_imgNextSeq) {
    Serial.printf("[link] image.chunk dropped (seq=%d want %d)\n", seq,
                  g_imgNextSeq);
    imageReset();
    sendImageAck(g_imgId, false, "chunk sequence");
    return;
  }
  long n = b64DecodeInto(data, g_imgBuf, g_imgExpected, g_imgReceived);
  if (n < 0) {
    imageReset();
    sendImageAck(g_imgId, false, "bad chunk data");
    return;
  }
  g_imgReceived += (size_t)n;
  g_imgNextSeq++;
  g_imgLastAt = millis();
}

inline void handleImageEnd(JsonDocument& doc) {
  if (!g_imgActive) return;
  const char* id = doc["id"];
  if (!id || strcmp(id, g_imgId) != 0) return;
  const char* sha = doc["sha256"];
  char idCopy[48];
  strncpy(idCopy, g_imgId, sizeof(idCopy) - 1);
  idCopy[sizeof(idCopy) - 1] = '\0';
  if (g_imgReceived != g_imgExpected || g_imgNextSeq != g_imgChunks ||
      !sha) {
    Serial.printf("[link] image.end incomplete (%u/%u bytes, %d/%d chunks)\n",
                  (unsigned)g_imgReceived, (unsigned)g_imgExpected,
                  g_imgNextSeq, g_imgChunks);
    imageReset();
    sendImageAck(idCopy, false, "incomplete");
    return;
  }
  uint8_t digest[32];
#if ESP_ARDUINO_VERSION_MAJOR >= 4
  psa_crypto_init();
  size_t digestLen = 0;
  psa_hash_compute(PSA_ALG_SHA_256, g_imgBuf, g_imgExpected, digest,
                   sizeof(digest), &digestLen);
#else
  mbedtls_sha256(g_imgBuf, g_imgExpected, digest, 0);  // one-shot
#endif
  char hex[17];
  for (int i = 0; i < 8; i++) snprintf(hex + 2 * i, 3, "%02x", digest[i]);
  if (strncasecmp(sha, hex, 16) != 0) {
    Serial.println("[link] image.end hash mismatch - dropped");
    imageReset();
    sendImageAck(idCopy, false, "hash mismatch");
    return;
  }
  bool shown = false;
  bool displayed = false;
  if (g_imageHandler) {
    shown = g_imageHandler(idCopy, g_imgFrames, g_imgPages, g_imgBuf,
                           g_imgExpected, g_imgHoldMs, g_imgCaption,
                           g_imgCaptions, g_imgJingle, &displayed);
  }
  Serial.printf("[link] image.end id=%s verified, shown=%d displayed=%d\n",
                idCopy, shown ? 1 : 0, displayed ? 1 : 0);
  imageReset();
  sendImageAck(idCopy, shown, shown ? nullptr : "not shown", displayed);
}

// ---- pack push + frame negotiation receivers (v3.5.3) ---------------
// Session model (Marcus Dec 29): the agent holds the session and
// waits for the ack; timeout = known failure. Pack bytes stage in
// ThemePack's PSRAM buffer and CRC-verify before commit (same
// path as serial). Single frames verify SHA-256, then replace
// one art slot + refresh pack CRC. Dead frame (slot 15) is
// pinned by protocol: manifest always lists it, agent always
// ensures it, device stores it like any art frame and never
// evicts it (full-storage device; Lite ports keep it resident).
const unsigned long PACK_RX_TIMEOUT_MS = 60000UL;
bool g_packActive = false;
char g_packId[48] = "";
size_t g_packExpected = 0;
size_t g_packReceived = 0;
int g_packChunks = 0;
int g_packNextSeq = 0;
unsigned long g_packLastAt = 0;

inline void packReset() {
  g_packActive = false;
  g_packReceived = 0;
  g_packNextSeq = 0;
  ThemePack::netStageAbort();
}

inline void handlePackManifest(JsonDocument& doc) {
  const char* id = doc["id"];
  if (!id) id = "";
  JsonArray frames = doc["frames"].as<JsonArray>();
  bool have[32] = {false};
  int slots[32] = {0};
  int count = 0;
  for (JsonObject f : frames) {
    if (count >= 32) break;
    int slot = f["slot"].as<int>();
    const char* hash = f["hash"];
    slots[count] = slot;
    char mine[17];
    have[count] = hash && packFrameHash(slot, mine) &&
                  strncasecmp(hash, mine, 16) == 0;
    count++;
  }
  Serial.printf("[link] pack.manifest id=%s frames=%d missing=%d\n", id,
                count, [&] { int m = 0; for (int i = 0; i < count; i++) if (!have[i]) m++; return m; }());
  sendPackManifestAck(id, true, have, slots, count, nullptr);
}

inline void handlePackBegin(JsonDocument& doc) {
  const char* id = doc["id"];
  if (!id) id = "";
  size_t bytes = doc["bytes"].as<size_t>();
  int chunks = doc["chunks"].as<int>();
  if (g_packActive) sendPackAck(g_packId, false, "superseded");
  packReset();
  const char* reason = "";
  if (chunks < 1 || chunks > 512 ||
      !ThemePack::netStageBegin(bytes, &reason)) {
    sendPackAck(id, false, reason[0] ? reason : "bad begin");
    return;
  }
  strncpy(g_packId, id, sizeof(g_packId) - 1);
  g_packId[sizeof(g_packId) - 1] = '\0';
  g_packExpected = bytes;
  g_packChunks = chunks;
  g_packActive = true;
  g_packLastAt = millis();
  Serial.printf("[link] pack.begin id=%s bytes=%u chunks=%d\n", id,
                (unsigned)bytes, chunks);
}

inline void handlePackChunk(JsonDocument& doc) {
  if (!g_packActive) return;
  const char* id = doc["id"];
  if (!id || strcmp(id, g_packId) != 0) return;
  int seq = doc["seq"].as<int>();
  const char* data = doc["data"];
  static uint8_t chunkBuf[2304];
  long n = data ? b64DecodeInto(data, chunkBuf, sizeof(chunkBuf), 0) : -1;
  if (!data || seq != g_packNextSeq || n < 0 ||
      !ThemePack::netStageAppend(chunkBuf, (size_t)n)) {
    char idCopy[48];
    strncpy(idCopy, g_packId, sizeof(idCopy) - 1);
    idCopy[sizeof(idCopy) - 1] = '\0';
    packReset();
    sendPackAck(idCopy, false, "chunk sequence");
    return;
  }
  g_packReceived += (size_t)n;
  g_packNextSeq++;
  g_packLastAt = millis();
}

inline void handlePackEnd(JsonDocument& doc) {
  if (!g_packActive) return;
  const char* id = doc["id"];
  if (!id || strcmp(id, g_packId) != 0) return;
  char idCopy[48];
  strncpy(idCopy, g_packId, sizeof(idCopy) - 1);
  idCopy[sizeof(idCopy) - 1] = '\0';
  bool complete = g_packReceived == g_packExpected &&
                  g_packNextSeq == g_packChunks;
  g_packActive = false;
  g_packReceived = 0;
  g_packNextSeq = 0;
  if (!complete) {
    ThemePack::netStageAbort();
    sendPackAck(idCopy, false, "incomplete");
    return;
  }
  const char* reason = "";
  bool ok = ThemePack::netStageCommit(&reason);
  if (ok) setPackName(ThemePack::name());
  Serial.printf("[link] pack.end id=%s committed=%d %s\n", idCopy,
                ok ? 1 : 0, ok ? ThemePack::name() : reason);
  sendPackAck(idCopy, ok, ok ? nullptr : reason);
}

// Single art-frame transfer (frame.begin/chunk/end -> frame.ack).
bool g_frameActive = false;
char g_frameId[48] = "";
int g_frameSlot = -1;
size_t g_frameReceived = 0;
int g_frameChunks = 0;
int g_frameNextSeq = 0;
unsigned long g_frameLastAt = 0;
uint8_t* g_frameBuf = nullptr;

inline void frameReset() {
  g_frameActive = false;
  g_frameReceived = 0;
  g_frameNextSeq = 0;
  if (g_frameBuf) { free(g_frameBuf); g_frameBuf = nullptr; }
}

inline void handleFrameBegin(JsonDocument& doc) {
  const char* id = doc["id"];
  if (!id) id = "";
  int slot = doc["slot"].as<int>();
  size_t bytes = doc["bytes"].as<size_t>();
  int chunks = doc["chunks"].as<int>();
  if (g_frameActive) sendFrameAck(g_frameId, false, g_frameSlot, "superseded");
  frameReset();
  if (bytes != ThemePack::FRAME_BYTES || chunks < 1 || chunks > 16 ||
      slot < 0 || slot >= 32) {
    sendFrameAck(id, false, slot, "bad begin");
    return;
  }
  if (!ThemePack::active()) {
    sendFrameAck(id, false, slot, "no pack");
    return;
  }
  if (slot >= ThemePack::artFrameCount()) {
    sendFrameAck(id, false, slot, "no such slot");
    return;
  }
  g_frameBuf = (uint8_t*)ps_malloc(bytes);
  if (!g_frameBuf) g_frameBuf = (uint8_t*)malloc(bytes);
  if (!g_frameBuf) {
    sendFrameAck(id, false, slot, "out of memory");
    return;
  }
  strncpy(g_frameId, id, sizeof(g_frameId) - 1);
  g_frameId[sizeof(g_frameId) - 1] = '\0';
  g_frameSlot = slot;
  g_frameChunks = chunks;
  g_frameActive = true;
  g_frameLastAt = millis();
  Serial.printf("[link] frame.begin id=%s slot=%d chunks=%d\n", id, slot,
                chunks);
}

inline void handleFrameChunk(JsonDocument& doc) {
  if (!g_frameActive) return;
  const char* id = doc["id"];
  if (!id || strcmp(id, g_frameId) != 0) return;
  int seq = doc["seq"].as<int>();
  const char* data = doc["data"];
  long n = data ? b64DecodeInto(data, g_frameBuf,
                                ThemePack::FRAME_BYTES, g_frameReceived)
                : -1;
  if (!data || seq != g_frameNextSeq || n < 0) {
    char idCopy[48];
    strncpy(idCopy, g_frameId, sizeof(idCopy) - 1);
    idCopy[sizeof(idCopy) - 1] = '\0';
    int slot = g_frameSlot;
    frameReset();
    sendFrameAck(idCopy, false, slot, "chunk sequence");
    return;
  }
  g_frameReceived += (size_t)n;
  g_frameNextSeq++;
  g_frameLastAt = millis();
}

inline void handleFrameEnd(JsonDocument& doc) {
  if (!g_frameActive) return;
  const char* id = doc["id"];
  if (!id || strcmp(id, g_frameId) != 0) return;
  const char* sha = doc["sha256"];
  char idCopy[48];
  strncpy(idCopy, g_frameId, sizeof(idCopy) - 1);
  idCopy[sizeof(idCopy) - 1] = '\0';
  int slot = g_frameSlot;
  if (g_frameReceived != ThemePack::FRAME_BYTES ||
      g_frameNextSeq != g_frameChunks || !sha) {
    frameReset();
    sendFrameAck(idCopy, false, slot, "incomplete");
    return;
  }
  char hex[17];
  sha256Hex16(g_frameBuf, ThemePack::FRAME_BYTES, hex);
  if (strncasecmp(sha, hex, 16) != 0) {
    frameReset();
    sendFrameAck(idCopy, false, slot, "hash mismatch");
    return;
  }
  const char* reason = "";
  bool ok = ThemePack::writeArtFrame((uint8_t)slot, g_frameBuf, &reason);
  Serial.printf("[link] frame.end id=%s slot=%d ok=%d %s\n", idCopy, slot,
                ok ? 1 : 0, ok ? "" : reason);
  frameReset();
  sendFrameAck(idCopy, ok, slot, ok ? nullptr : reason);
}


// ---- settings encryption (v3.5.3, Marcus security design) ----------
// Wi-Fi credentials arrive E2E-encrypted agent->device; the relay
// forwards ciphertext only. Key = HKDF-SHA256(salt=zeros,
// info="openpet-settings-enc-v1") over the approval secret - a
// derived subkey, never the HMAC signing key raw. Cipher
// ChaCha20-Poly1305 via PSA, random nonce, AAD binds device id +
// "settings.set" + timestamp; +-300 s window + nonce single-use
// (RAM) for replay protection.
inline bool hmacSha256Bin(const uint8_t* key, size_t keyLen,
                          const uint8_t* msg, size_t msgLen,
                          uint8_t out[32]) {
#if ESP_ARDUINO_VERSION_MAJOR >= 4
  psa_crypto_init();
  psa_key_attributes_t attrs = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attrs, PSA_KEY_TYPE_HMAC);
  psa_set_key_usage_flags(&attrs, PSA_KEY_USAGE_SIGN_MESSAGE);
  psa_set_key_algorithm(&attrs, PSA_ALG_HMAC(PSA_ALG_SHA_256));
  mbedtls_svc_key_id_t keyId = 0;
  if (psa_import_key(&attrs, key, keyLen, &keyId) != PSA_SUCCESS)
    return false;
  size_t macLen = 0;
  psa_status_t st = psa_mac_compute(
      keyId, PSA_ALG_HMAC(PSA_ALG_SHA_256), msg, msgLen, out, 32,
      &macLen);
  psa_destroy_key(keyId);
  return st == PSA_SUCCESS && macLen == 32;
#else
  const mbedtls_md_info_t* md =
      mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  return md && mbedtls_md_hmac(md, key, keyLen, msg, msgLen, out) == 0;
#endif
}

inline bool hkdfSettingsKey(uint8_t keyOut[32]) {
  if (!g_cfg.approvalSecret.length()) return false;
  uint8_t salt[32] = {0};
  uint8_t prk[32];
  if (!hmacSha256Bin(salt, 32,
                     (const uint8_t*)g_cfg.approvalSecret.c_str(),
                     g_cfg.approvalSecret.length(), prk))
    return false;
  static const char INFO[] = "openpet-settings-enc-v1";
  uint8_t buf[sizeof(INFO) - 1 + 1];
  memcpy(buf, INFO, sizeof(INFO) - 1);
  buf[sizeof(INFO) - 1] = 1;
  // Expand block 1 (no previous block): HMAC(prk, info || 0x01).
  return hmacSha256Bin(prk, 32, buf, sizeof(buf), keyOut);
}

inline bool decryptSettingsEnc(JsonDocument& doc, String& ssidOut,
                               String& passOut) {
  JsonVariant enc = doc["enc"];
  if (enc.isNull()) return false;
  long ts = enc["ts"] | 0L;
  uint32_t now = epochNow();
  if (now && labs((long)now - ts) > 300) return false;  // replay window
  const char* nonceB64 = enc["nonce"];
  const char* ctB64 = enc["ct"];
  if (!nonceB64 || !ctB64) return false;
  uint8_t nonce[12];
  if (b64DecodeInto(nonceB64, nonce, sizeof(nonce), 0) != 12)
    return false;
  static uint8_t lastNonce[12];
  static bool lastNonceValid = false;
  if (lastNonceValid && memcmp(lastNonce, nonce, 12) == 0)
    return false;  // nonce single-use
  uint8_t ct[512];
  long ctDecoded = b64DecodeInto(ctB64, ct, sizeof(ct), 0);
  if (ctDecoded < 17) return false;
  size_t ctLen = (size_t)ctDecoded;
  uint8_t key[32];
  if (!hkdfSettingsKey(key)) return false;
  if (psa_crypto_init() != PSA_SUCCESS) return false;
  psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attr, PSA_KEY_TYPE_CHACHA20);
  psa_set_key_bits(&attr, 256);
  psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_DECRYPT);
  psa_set_key_algorithm(&attr, PSA_ALG_CHACHA20_POLY1305);
  mbedtls_svc_key_id_t keyId = 0;
  if (psa_import_key(&attr, key, 32, &keyId) != PSA_SUCCESS)
    return false;
  char aad[96];
  snprintf(aad, sizeof(aad), "%s\nsettings.set\n%ld",
           g_cfg.deviceId.c_str(), ts);
  uint8_t plain[512];
  size_t plainLen = 0;
  psa_status_t st = psa_aead_decrypt(
      keyId, PSA_ALG_CHACHA20_POLY1305, nonce, 12,
      (const uint8_t*)aad, strlen(aad), ct, ctLen, plain,
      sizeof(plain) - 1, &plainLen);
  psa_destroy_key(keyId);
  if (st != PSA_SUCCESS) return false;
  memcpy(lastNonce, nonce, 12);
  lastNonceValid = true;
  plain[plainLen] = 0;
  JsonDocument inner;
  if (deserializeJson(inner, (const char*)plain) !=
      DeserializationError::Ok)
    return false;
  const char* ssid = inner["wifi_ssid"];
  const char* pass = inner["wifi_pass"];
  if (!ssid || !pass) return false;
  ssidOut = ssid;
  passOut = pass;
  return true;
}

bool applyWifiPush(const String& ssid, const String& pass);
inline void handleSettingsSet(JsonDocument& doc) {
  const char* id = doc["id"];
  if (!id) id = "";
  bool hasMute = !doc["mute"].isNull();
  bool hasBright = !doc["brightness"].isNull();
  bool mute = doc["mute"].as<bool>();
  int bright = doc["brightness"].as<int>();
  bool muteOut = false;
  int brightOut = 100;
  bool ok = true;
  if (hasMute || hasBright)
    ok = g_settingsHandler &&
         g_settingsHandler(hasMute, mute, hasBright, bright,
                           muteOut, brightOut);
  // Wi-Fi credential push (v3.5.3): store pending, ack BEFORE
  // switching (the ack below leaves on the old network), then
  // the debounced restart tries the new network first and falls
  // back to retained credentials if the join fails. The
  // password is never logged.
  // Credentials only ever arrive inside the E2E-encrypted enc
  // payload; plaintext wifi_* fields are ignored (relay rejects
  // them too).
  String wifiSsidStr, wifiPassStr;
  bool hasEnc = !doc["enc"].isNull();
  bool wifiOk = false;
  const char* wifiSsid = nullptr;
  if (hasEnc) {
    if (decryptSettingsEnc(doc, wifiSsidStr, wifiPassStr)) {
      wifiOk = applyWifiPush(wifiSsidStr, wifiPassStr);
      if (wifiOk) wifiSsid = wifiSsidStr.c_str();
    } else {
      Serial.println("[link] settings enc decrypt failed");
    }
    ok = ok && wifiOk;
  }
  Serial.printf("[link] settings.set id=%s ok=%d mute=%d brightness=%d "
                "wifi=%s\n",
                id, ok ? 1 : 0, muteOut ? 1 : 0, brightOut,
                wifiSsid ? wifiSsid : "-");
  sendSettingsAck(id, ok, muteOut, brightOut,
                  ok ? nullptr
                     : (hasEnc && !wifiOk ? "decrypt failed"
                                          : "not applied"),
                  wifiOk ? wifiSsid : nullptr);
}

inline void sendHello() {
  JsonDocument doc;
  doc["type"] = "hello";
  doc["device"] = g_cfg.deviceId;
  doc["key"] = g_cfg.deviceKey;  // inside TLS, never in the URL
  doc["fw"] = FW_VERSION;
  doc["pack"] = g_packName;
  doc["mood"] = moodWireName(currentMood());
  doc["storage"] = "full";  // v3.5.3 storage class
  sendJson(doc);
  Serial.println("[link] hello sent, waiting for the relay's reply");
}

// ---- incoming messages ----------------------------------------------------
inline void handleText(uint8_t* payload, size_t length) {
  JsonDocument doc;
  if (deserializeJson(doc, payload, length)) return;
  const char* type = doc["type"];
  if (!type) return;

  if (strcmp(type, "hello") == 0) {
    // The relay's hello reply: we are authenticated from here on.
    uint32_t serverTime = doc["server_time"].as<uint32_t>();
    if (serverTime > 0) {
      g_serverEpochSync = serverTime;
      g_millisSync = millis();
      g_timeSynced = true;
    }
    g_authed = true;
    g_backoffMs = BACKOFF_START_MS;
    g_ws.setReconnectInterval(g_backoffMs);
    Serial.printf("[link] relay hello OK (server_time=%u) - link is UP\n",
                  (unsigned)serverTime);
    sendHeartbeat();
    return;
  }

  if (!g_authed) return;  // nothing else counts before the hello reply

  if (strcmp(type, "agent.presence") == 0) {
    bool online = doc["online"].as<bool>();
    Serial.printf("[link] agent presence: %s\n", online ? "online" : "offline");
    if (g_presenceHandler) g_presenceHandler(online);
    return;
  }

  if (strcmp(type, "mood.set") == 0) {
    Mood m;
    const char* moodStr = doc["mood"];
    bool working = moodStr && strcasecmp(moodStr, "working") == 0;
    if (working) m = MOOD_THINKING;  // fallback face; main swaps art
    if (!working && !moodFromWireName(moodStr, m)) {
      Serial.printf("[link] mood.set with unknown mood '%s' - dropped\n",
                    moodStr ? moodStr : "(null)");
      return;
    }
    const char* id = doc["id"];
    if (!id) id = "";
    unsigned long holdS = doc["hold_s"].as<unsigned long>();
    if (doc["hold_s"].isNull()) holdS = DEFAULT_HOLD_S;
    Serial.printf("[link] mood.set %s hold=%lus id=%s\n", moodStr,
                  holdS, id);
    // Frame negotiation (v3.5.3): mood.set may carry frame_hash -
    // the hash of the art the agent expects on her face. If we
    // don't hold that frame, answer have=false/applied=false and
    // change NOTHING; the agent streams the frame in the same
    // session and re-sends. Timeout on the agent side = face
    // unchanged, failure known. Working negotiates slot 16 when
    // the pack has it, else the thinking slot it falls back to.
    const char* frameHash = doc["frame_hash"];
    if (frameHash && frameHash[0]) {
      int slot = working && ThemePack::hasWorkingFrame()
                     ? ThemePack::EXTRA_WORKING
                     : (int)m;
      char mine[17];
      bool have = packFrameHash(slot, mine) &&
                  strncasecmp(frameHash, mine, 16) == 0;
      if (!have) {
        Serial.printf("[link] mood.set %s frame_hash mismatch "
                      "(slot %d) - have=false, face unchanged\n",
                      moodStr, slot);
        sendAck(id, currentMood(), 0, false, false, "frame missing");
        return;
      }
    }
    g_lastPushWorking = working;
    if (g_moodSetHandler) {
      Mood applied = g_moodSetHandler(m, holdS * 1000UL, id);
      // held_until is a server-epoch second; 0 = held (sticky).
      sendAck(id, applied, holdS > 0 ? epochNow() + holdS : 0);
    }
    return;
  }

  if (strcmp(type, "mood.clear") == 0) {
    const char* id = doc["id"];
    if (!id) id = "";
    Serial.printf("[link] mood.clear id=%s\n", id);
    if (g_moodClearHandler) {
      Mood applied = g_moodClearHandler(id);
      sendAck(id, applied, epochNow());
    }
    return;
  }

  if (strcmp(type, "status.get") == 0) {
    // No device "status" type exists in the relay allow-list; a
    // fresh heartbeat IS the status answer (and refreshes the
    // relay's cache for when we are offline).
    sendHeartbeat();
    return;
  }

  if (strcmp(type, "approval.request") == 0) {
    const char* id = doc["id"];
    const char* prompt = doc["prompt"];
    const char* cls = doc["class"];
    const char* mac = doc["mac"];
    unsigned long timeoutS = doc["timeout_s"].as<unsigned long>();
    if (g_approvalHandler)
      g_approvalHandler(id ? id : "", prompt ? prompt : "",
                        cls ? cls : "", timeoutS, mac ? mac : "");
    return;
  }

  // Plugin namespace (v3.5.1): plugin.<id>.set / plugin.<id>.get.
  // Checked AFTER every core verb, so a plugin id can never
  // shadow one (core types have no "plugin." prefix anyway -
  // belt and suspenders). Validation here mirrors the relay's:
  // id [a-z][a-z0-9_-]{0,23}, request id <= 64 chars, data an
  // object whose serialization fits 2048 B. Anything malformed
  // gets a clean error reply when we can still name the plugin,
  // else a silent drop - never a crash, never dispatch.
  if (strncmp(type, "plugin.", 7) == 0) {
    const char* rest = type + 7;
    const char* dot = strrchr(rest, '.');
    bool isSet = dot && strcmp(dot, ".set") == 0;
    bool isGet = dot && strcmp(dot, ".get") == 0;
    char pluginId[25] = "";
    bool idOk = false;
    if (dot && (isSet || isGet)) {
      size_t idLen = (size_t)(dot - rest);
      if (idLen >= 1 && idLen <= 24) {
        memcpy(pluginId, rest, idLen);
        pluginId[idLen] = '\0';
        idOk = pluginId[0] >= 'a' && pluginId[0] <= 'z';
        for (size_t i = 1; idOk && i < idLen; i++) {
          char c = pluginId[i];
          idOk = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                 c == '_' || c == '-';
        }
      }
    }
    if (!idOk) {
      Serial.printf("[link] malformed plugin type '%s' - dropped\n",
                    type);
      return;
    }
    const char* reqId = doc["id"];
    if (!reqId) reqId = "";
    if (strlen(reqId) > 64) {
      sendPluginReply(pluginId, "", false, nullptr, "bad request id");
      return;
    }
    // data: optional, object-only, bounded.
    char dataJson[2049] = "{}";
    if (!doc["data"].isNull()) {
      if (!doc["data"].is<JsonObject>()) {
        sendPluginReply(pluginId, reqId, false, nullptr,
                        "data must be object");
        return;
      }
      if (measureJson(doc["data"]) >= sizeof(dataJson)) {
        sendPluginReply(pluginId, reqId, false, nullptr,
                        "data too large");
        return;
      }
      serializeJson(doc["data"], dataJson, sizeof(dataJson));
    }
    bool ok = false;
    char dataOut[512] = "";
    char errorOut[64] = "not present";
    if (g_pluginRelayHandler)
      g_pluginRelayHandler(pluginId, isSet, dataJson, ok, dataOut,
                           sizeof(dataOut), errorOut,
                           sizeof(errorOut));
    Serial.printf("[link] plugin.%s.%s id=%s -> %s\n", pluginId,
                  isSet ? "set" : "get", reqId,
                  ok ? "ok" : errorOut);
    sendPluginReply(pluginId, reqId, ok, dataOut, errorOut);
    return;
  }

  if (strcmp(type, "image.begin") == 0) { handleImageBegin(doc); return; }
  if (strcmp(type, "image.chunk") == 0) { handleImageChunk(doc); return; }
  if (strcmp(type, "image.end") == 0) { handleImageEnd(doc); return; }
  if (strcmp(type, "pack.manifest") == 0) { handlePackManifest(doc); return; }
  if (strcmp(type, "pack.begin") == 0) { handlePackBegin(doc); return; }
  if (strcmp(type, "pack.chunk") == 0) { handlePackChunk(doc); return; }
  if (strcmp(type, "pack.end") == 0) { handlePackEnd(doc); return; }
  if (strcmp(type, "frame.begin") == 0) { handleFrameBegin(doc); return; }
  if (strcmp(type, "frame.chunk") == 0) { handleFrameChunk(doc); return; }
  if (strcmp(type, "frame.end") == 0) { handleFrameEnd(doc); return; }
  if (strcmp(type, "settings.set") == 0) { handleSettingsSet(doc); return; }

  Serial.printf("[link] ignoring message type '%s'\n", type);
}

inline void onWsEvent(WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_DISCONNECTED:
      g_authed = false;
      g_backoffMs = g_backoffMs * 2;
      if (g_backoffMs > BACKOFF_MAX_MS) g_backoffMs = BACKOFF_MAX_MS;
      if (g_wsStarted) g_ws.setReconnectInterval(g_backoffMs);
      Serial.printf("[link] relay socket dropped; next try in %lu ms\n",
                    g_backoffMs);
      break;
    case WStype_CONNECTED:
      Serial.println("[link] relay socket open");
      sendHello();
      break;
    case WStype_TEXT:
      handleText(payload, length);
      break;
    case WStype_ERROR:
      Serial.println("[link] relay socket error");
      break;
    default:
      break;  // BIN / fragments / ping-pong: the library handles them
  }
}

// ---- link (re)start -------------------------------------------------------
inline void restartLink() {
  // Config changed: tear everything down and let loop() rebuild it.
  g_restartPending = false;
  if (g_wsStarted) g_ws.disconnect();
  g_wsStarted = false;
  g_wsBlocked = false;
  g_authed = false;
  g_backoffMs = BACKOFF_START_MS;
  WiFi.disconnect();
  g_wifiState = WIFI_IDLE;
  g_netIdx = 0;
  g_nextWifiAttemptAt = millis();
}

// What the setters call instead of restartLink(): one restart, a few
// seconds after the burst of commands ends. Each new command pushes
// the deadline out, so a configurator can stream the whole setup and
// she restarts exactly once, at the end.
inline void scheduleRestart() {
  g_restartPending = true;
  g_restartAt = millis() + 2500UL;
}

inline bool parseRelayUrl(const String& url, bool& sslOut, String& hostOut,
                          uint16_t& portOut, String& pathOut) {
  String rest;
  if (url.startsWith("wss://")) {
    sslOut = true;
    portOut = 443;
    rest = url.substring(6);
  } else if (url.startsWith("ws://")) {
    sslOut = false;
    portOut = 80;
    rest = url.substring(5);
  } else {
    return false;
  }
  int slash = rest.indexOf('/');
  String hostPort = (slash >= 0) ? rest.substring(0, slash) : rest;
  pathOut = (slash >= 0) ? rest.substring(slash) : "/";
  int colon = hostPort.indexOf(':');
  if (colon >= 0) {
    hostOut = hostPort.substring(0, colon);
    portOut = (uint16_t)hostPort.substring(colon + 1).toInt();
  } else {
    hostOut = hostPort;
  }
  return hostOut.length() > 0 && portOut > 0;
}

inline void startWs() {
  bool ssl;
  String host, path;
  uint16_t port;
  if (!parseRelayUrl(g_cfg.relayUrl, ssl, host, port, path)) {
    Serial.printf("[link] relay_url '%s' is not a ws:// or wss:// URL - "
                  "fix it with >relay_url=\n",
                  g_cfg.relayUrl.c_str());
    g_wsBlocked = true;
    return;
  }
  if (g_cfg.deviceId.length() == 0 || g_cfg.deviceKey.length() == 0) {
    Serial.println("[link] relay set but device_id / device_key missing - "
                   "provision them over serial (see > commands)");
    g_wsBlocked = true;
    return;
  }
  if (ssl) {
    g_ws.beginSSL(host.c_str(), port, path.c_str());
  } else {
    g_ws.begin(host.c_str(), port, path.c_str());
  }
  g_ws.onEvent(onWsEvent);
  g_ws.setReconnectInterval(g_backoffMs);
  g_wsStarted = true;
  Serial.printf("[link] dialling relay %s://%s:%u%s\n", ssl ? "wss" : "ws",
                host.c_str(), (unsigned)port, path.c_str());
}

// ---- provisioning console -------------------------------------------------
inline void printStatus() {
  Serial.println("[link] ---- PetLink status ----");
  Serial.printf("[link] firmware v%s, pack \"%s\"\n", FW_VERSION, g_packName);
  Serial.printf("[link] wifi networks saved: %d", g_cfg.wifiCount);
  for (int i = 0; i < g_cfg.wifiCount; i++) {
    Serial.printf("%s%s", i ? ", " : " (", g_cfg.ssids[i].c_str());
  }
  if (g_cfg.wifiCount) Serial.print(")");
  Serial.println();
  Serial.printf("[link] relay_url: %s\n",
                g_cfg.relayUrl.length() ? g_cfg.relayUrl.c_str() : "(not set)");
  Serial.printf("[link] device_id: %s\n",
                g_cfg.deviceId.length() ? g_cfg.deviceId.c_str() : "(not set)");
  Serial.printf("[link] device_name: %s%s\n", displayName().c_str(),
                g_cfg.deviceName.length() ? "" : " (derived)");
  Serial.printf("[link] device_key: %s\n",
                g_cfg.deviceKey.length() ? "set (never shown)" : "(not set)");
  Serial.printf("[link] approval_secret: %s\n",
                g_cfg.approvalSecret.length()
                    ? "set (never shown)"
                    : "(not set - authorize requests are dropped)");
  if (g_wifiState == WIFI_UP) {
    Serial.printf("[link] wifi UP: %s, IP %s, RSSI %ld dBm\n",
                  WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(),
                  (long)WiFi.RSSI());
  } else {
    Serial.println("[link] wifi: down");
  }
  Serial.printf("[link] relay: %s\n",
                g_authed ? "AUTHENTICATED - link is UP"
                         : (g_wsStarted ? "connecting..." : "not connected"));
}

inline void commitNetwork(const String& ssid, const String& pass) {
  for (int i = 0; i < g_cfg.wifiCount; i++) {
    if (g_cfg.ssids[i] == ssid) {
      g_cfg.passes[i] = pass;
      saveWifiList();
      Serial.printf("[link] wifi password updated for \"%s\" (%d saved)\n",
                    ssid.c_str(), g_cfg.wifiCount);
      return;
    }
  }
  if (g_cfg.wifiCount >= MAX_WIFI_NETWORKS) {
    // Full: replace the first saved network (no age tracking in v3).
    g_cfg.ssids[0] = ssid;
    g_cfg.passes[0] = pass;
    saveWifiList();
    Serial.printf("[link] wifi list full - replaced first network with "
                  "\"%s\" (%d saved)\n",
                  ssid.c_str(), g_cfg.wifiCount);
    return;
  }
  g_cfg.ssids[g_cfg.wifiCount] = ssid;
  g_cfg.passes[g_cfg.wifiCount] = pass;
  g_cfg.wifiCount++;
  saveWifiList();
  Serial.printf("[link] wifi saved for \"%s\" (%d saved)\n", ssid.c_str(),
                g_cfg.wifiCount);
}


// Agent-pushed Wi-Fi credentials (v3.5.3). Safety shape: the new
// network is inserted at the FRONT of the saved list (tried
// first after the debounced restart), every previous network is
// retained behind it, and the existing state machine already
// round-robins with a bounded 15 s attempt per network - so a
// bad push falls back to the old credentials on its own and can
// never strand the device, as long as the old network still
// exists. When the list is full, the entry dropped is the last
// one that is neither the new SSID nor the currently-connected
// SSID (the fallback that matters most). Password: stored in
// NVS like serial-provisioned ones, never logged, never echoed.
// NOTE: it transited the relay in plaintext inside TLS (the
// relay process sees it) - trusted-relay only; see petlink
// README. Returns false only for an empty SSID.
inline bool applyWifiPush(const String& ssid, const String& pass) {
  if (ssid.length() == 0 || ssid.length() > 32 || pass.length() > 63)
    return false;
  String currentSsid = WiFi.status() == WL_CONNECTED ? WiFi.SSID() : "";
  // Build the new list: pushed network first, then existing
  // networks in order (dedup), capped - dropping from the tail
  // but never the currently-connected fallback.
  String ssids[MAX_WIFI_NETWORKS];
  String passes[MAX_WIFI_NETWORKS];
  int n = 0;
  ssids[n] = ssid; passes[n] = pass; n++;
  for (int i = 0; i < g_cfg.wifiCount && n < MAX_WIFI_NETWORKS; i++) {
    if (g_cfg.ssids[i] == ssid) continue;
    ssids[n] = g_cfg.ssids[i]; passes[n] = g_cfg.passes[i]; n++;
  }
  if (n == MAX_WIFI_NETWORKS && currentSsid.length() &&
      currentSsid != ssid) {
    bool kept = false;
    for (int i = 0; i < n; i++) if (ssids[i] == currentSsid) kept = true;
    if (!kept) {  // swap tail for the current fallback
      ssids[n - 1] = currentSsid;
      for (int i = 0; i < g_cfg.wifiCount; i++)
        if (g_cfg.ssids[i] == currentSsid) passes[n - 1] = g_cfg.passes[i];
    }
  }
  for (int i = 0; i < n; i++) {
    g_cfg.ssids[i] = ssids[i];
    g_cfg.passes[i] = passes[i];
  }
  g_cfg.wifiCount = n;
  saveWifiList();
  g_wifiPushSsid = ssid;
  g_wifiPushResult = "pending";
  Serial.printf("[link] wifi push stored: \"%s\" first of %d saved "
                "(password not shown); switch after ack\n",
                ssid.c_str(), n);
  scheduleRestart();  // ack leaves first; restart ~2.5 s later
  return true;
}

// Handle one provisioning line (the text after '>', no terminator).
// Returns true if the line was a provisioning command at all.
inline bool handleProvisionLine(const char* line) {
  String s(line);
  s.trim();
  if (s.startsWith("wifi_add=")) {
    g_pendingSsid = s.substring(9);
    if (g_pendingSsid.length() == 0) {
      Serial.println("[link] wifi_add: empty SSID - ignored");
    } else {
      Serial.printf("[link] SSID staged: \"%s\" - now send >wifi_pass=\n",
                    g_pendingSsid.c_str());
    }
    return true;
  }
  if (s.startsWith("wifi_pass=")) {
    if (g_pendingSsid.length() == 0) {
      Serial.println("[link] wifi_pass with no SSID staged - send "
                     ">wifi_add=<ssid> first");
      return true;
    }
    // The password itself is never printed back.
    commitNetwork(g_pendingSsid, s.substring(10));
    g_pendingSsid = "";
    scheduleRestart();
    return true;
  }
  if (s.startsWith("config=")) {
    // One-shot JSON provisioning - the PC-configurator path. Any
    // subset of {"ssid","pass","relay_url","device_id","device_key",
    // "device_name"} in a single line, applied together, ONE
    // scheduled restart (device_name alone doesn't restart the
    // link - it is cosmetic).
    JsonDocument doc;
    if (deserializeJson(doc, s.c_str() + 7)) {
      Serial.println("[link] config: bad JSON - nothing saved");
      return true;
    }
    int applied = 0;
    bool restartNeeded = false;
    const char* ssid = doc["ssid"];
    if (ssid && ssid[0]) {
      const char* pass = doc["pass"];
      commitNetwork(String(ssid), String(pass ? pass : ""));
      applied++;
      restartNeeded = true;
    }
    const char* url = doc["relay_url"];
    if (url && url[0]) {
      bool ssl;
      String host, path;
      uint16_t port;
      if (parseRelayUrl(String(url), ssl, host, port, path)) {
        g_cfg.relayUrl = url;
        saveString("relay_url", g_cfg.relayUrl);
        Serial.printf("[link] config: relay_url saved: %s\n", url);
        applied++;
        restartNeeded = true;
      } else {
        Serial.println("[link] config: relay_url is not a ws:// or "
                       "wss:// URL - skipped");
      }
    }
    const char* did = doc["device_id"];
    if (did && did[0]) {
      g_cfg.deviceId = did;
      saveString("device_id", g_cfg.deviceId);
      Serial.printf("[link] config: device_id saved: %s\n", did);
      applied++;
      restartNeeded = true;
    }
    const char* dkey = doc["device_key"];
    if (dkey && dkey[0]) {
      g_cfg.deviceKey = dkey;
      saveString("device_key", g_cfg.deviceKey);
      Serial.println("[link] config: device_key saved (not echoed)");
      applied++;
      restartNeeded = true;
    }
    const char* asec = doc["approval_secret"];
    if (asec && asec[0]) {
      g_cfg.approvalSecret = asec;
      saveString("approval_secret", g_cfg.approvalSecret);
      Serial.println("[link] config: approval_secret saved (not echoed)");
      applied++;
    }
    if (doc["device_name"].is<const char*>()) {
      // Present-but-empty clears the explicit name (back to derived).
      g_cfg.deviceName = doc["device_name"].as<const char*>();
      if (g_cfg.deviceName.length() > 24)
        g_cfg.deviceName = g_cfg.deviceName.substring(0, 24);
      saveString("device_name", g_cfg.deviceName);
      Serial.printf("[link] config: device_name saved: %s\n",
                    displayName().c_str());
      applied++;
    }
    Serial.printf("[link] config: %d field(s) applied%s\n", applied,
                  restartNeeded ? " - a single link restart follows" : "");
    if (restartNeeded) scheduleRestart();
    return true;
  }
  if (s.startsWith("relay_url=")) {
    String url = s.substring(10);
    bool ssl;
    String host, path;
    uint16_t port;
    if (!parseRelayUrl(url, ssl, host, port, path)) {
      Serial.println("[link] relay_url must look like "
                     "wss://host/path - not saved");
      return true;
    }
    g_cfg.relayUrl = url;
    saveString("relay_url", url);
    Serial.printf("[link] relay_url saved: %s\n", url.c_str());
    scheduleRestart();
    return true;
  }
  if (s.startsWith("device_id=")) {
    g_cfg.deviceId = s.substring(10);
    saveString("device_id", g_cfg.deviceId);
    Serial.printf("[link] device_id saved: %s\n", g_cfg.deviceId.c_str());
    scheduleRestart();
    return true;
  }
  if (s.startsWith("device_name=")) {
    // Cosmetic only - no link restart. Empty value clears the
    // explicit name and the splash falls back to the derived one.
    g_cfg.deviceName = s.substring(12);
    g_cfg.deviceName.trim();
    if (g_cfg.deviceName.length() > 24)
      g_cfg.deviceName = g_cfg.deviceName.substring(0, 24);
    saveString("device_name", g_cfg.deviceName);
    Serial.printf("[link] device_name saved: %s%s\n",
                  displayName().c_str(),
                  g_cfg.deviceName.length() ? "" : " (derived)");
    return true;
  }
  if (s.startsWith("device_key=")) {
    g_cfg.deviceKey = s.substring(11);
    saveString("device_key", g_cfg.deviceKey);
    // The key itself is never printed back.
    Serial.println("[link] device_key saved (not echoed)");
    scheduleRestart();
    return true;
  }
  if (s.startsWith("approval_secret=")) {
    // Authorize HMAC secret (v3.4.24): serial-provisioned only,
    // never sent over the relay, never echoed. Empty value clears
    // it (authorize then fails closed). No link restart needed.
    g_cfg.approvalSecret = s.substring(16);
    g_cfg.approvalSecret.trim();
    saveString("approval_secret", g_cfg.approvalSecret);
    Serial.printf("[link] approval_secret %s\n",
                  g_cfg.approvalSecret.length()
                      ? "saved (not echoed)"
                      : "cleared - authorize requests will be dropped");
    return true;
  }
  if (s.startsWith("approval_test_cancel=")) {
    String nonce = s.substring(21);
    nonce.trim();
    if (g_approvalTestCancelHandler)
      g_approvalTestCancelHandler(nonce.c_str());
    return true;
  }
  if (s.startsWith("approval_test=")) {
    String nonce = s.substring(14);
    nonce.trim();
    if (g_approvalTestHandler)
      g_approvalTestHandler(nonce.c_str());
    else
      Serial.println("[authorize-test] error reason=unsupported");
    return true;
  }
  if (s == "reboot") {
    // Deliberate restart after configuring - provisioning is in NVS
    // and survives; she comes back up and joins on her own.
    Serial.println("[link] rebooting now - provisioning is saved and kept");
    Serial.flush();
    delay(100);
    ESP.restart();
    return true;
  }
  if (s == "link_reset") {
    Preferences prefs;
    if (prefs.begin(PREF_NAMESPACE, false)) {
      prefs.clear();
      prefs.end();
    }
    g_cfg = Config();
    g_pendingSsid = "";
    restartLink();
    Serial.println("[link] link_reset: Wi-Fi + relay config forgotten. "
                   "Theme pack and firmware are untouched.");
    return true;
  }
  if (s == "link_status") {
    printStatus();
    return true;
  }
  Serial.println("[link] unknown provisioning command. Valid: "
                 ">wifi_add= >wifi_pass= >relay_url= >device_id= "
                 ">device_name= >device_key= >approval_secret= "
                 ">config={json} >reboot "
                 ">link_reset >link_status "
                 ">approval_test=<nonce> "
                 ">approval_test_cancel=<nonce>");
  return false;
}

// ---- lifecycle --------------------------------------------------------------
inline void init() {
  loadConfig();
  WiFi.persistent(false);  // our Preferences are the only credential store
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  g_wifiState = WIFI_IDLE;
  g_nextWifiAttemptAt = millis();
  Serial.printf("[link] PetLink v%s: %d wifi net(s), relay %s, device %s\n",
                FW_VERSION, g_cfg.wifiCount,
                g_cfg.relayUrl.length() ? "set" : "NOT set",
                g_cfg.deviceId.length() ? g_cfg.deviceId.c_str()
                                        : "NOT set");
  if (g_cfg.wifiCount == 0) {
    Serial.println("[link] no Wi-Fi saved - she is local-only until "
                   "provisioned (see > commands in help)");
  }
}

inline void loop() {
  unsigned long now = millis();

  // Debounced provisioning restart: fires once, a few seconds after
  // the last setter of a burst (see scheduleRestart()).
  if (g_restartPending && (long)(now - g_restartAt) >= 0) {
    g_restartPending = false;
    restartLink();
  }

  // Pack/frame transfers whose sender went silent: ack + abandon
  // (session model - the agent learns it failed, face unchanged).
  if (g_packActive && now - g_packLastAt > PACK_RX_TIMEOUT_MS) {
    Serial.println("[link] pack transfer timed out - dropped");
    sendPackAck(g_packId, false, "timeout");
    packReset();
  }
  if (g_frameActive && now - g_frameLastAt > IMAGE_RX_TIMEOUT_MS) {
    Serial.println("[link] frame transfer timed out - dropped");
    sendFrameAck(g_frameId, false, g_frameSlot, "timeout");
    frameReset();
  }

  // A postcard transfer whose sender went silent is abandoned.
  if (g_imgActive && now - g_imgLastAt > IMAGE_RX_TIMEOUT_MS) {
    Serial.println("[link] image transfer timed out - dropped");
    sendImageAck(g_imgId, false, "timeout");
    imageReset();
  }

  // --- Wi-Fi state machine (multi-network, round-robin on failure) ---
  if (g_cfg.wifiCount == 0) {
    if (g_wifiState != WIFI_IDLE) {
      WiFi.disconnect();
      g_wifiState = WIFI_IDLE;
    }
  } else if (g_wifiState == WIFI_IDLE) {
    if ((long)(now - g_nextWifiAttemptAt) >= 0) {
      if (g_netIdx >= g_cfg.wifiCount) g_netIdx = 0;
      Serial.printf("[link] wifi: trying \"%s\"...\n",
                    g_cfg.ssids[g_netIdx].c_str());
      WiFi.begin(g_cfg.ssids[g_netIdx].c_str(),
                 g_cfg.passes[g_netIdx].c_str());
      g_attemptStartedAt = now;
      g_wifiState = WIFI_CONNECTING;
    }
  } else if (g_wifiState == WIFI_CONNECTING) {
    if (WiFi.status() == WL_CONNECTED) {
      g_wifiState = WIFI_UP;
      if (g_wifiPushResult[0] &&
          strcmp(g_wifiPushResult, "pending") == 0) {
        g_wifiPushResult = (WiFi.SSID() == g_wifiPushSsid)
                               ? "joined" : "fallback";
        Serial.printf("[link] wifi push outcome: %s (on \"%s\")\n",
                      g_wifiPushResult, WiFi.SSID().c_str());
      }
      Serial.printf("[link] wifi UP: %s, IP %s, RSSI %ld dBm\n",
                    WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(),
                    (long)WiFi.RSSI());
    } else if (now - g_attemptStartedAt > WIFI_CONNECT_TIMEOUT_MS) {
      Serial.printf("[link] wifi: \"%s\" did not connect - next network\n",
                    g_cfg.ssids[g_netIdx].c_str());
      WiFi.disconnect();
      g_netIdx = (g_netIdx + 1) % g_cfg.wifiCount;
      g_wifiState = WIFI_IDLE;
      g_nextWifiAttemptAt = now + 2000UL;
    }
  } else if (g_wifiState == WIFI_UP) {
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("[link] wifi lost - reconnecting");
      if (g_wsStarted) g_ws.disconnect();
      g_wsStarted = false;
      g_authed = false;
      g_netIdx = (g_netIdx + 1) % g_cfg.wifiCount;
      g_wifiState = WIFI_IDLE;
      g_nextWifiAttemptAt = now + 2000UL;
    }
  }

  // --- WebSocket: only while Wi-Fi is up ---
  if (g_wifiState == WIFI_UP) {
    if (!g_wsStarted && !g_wsBlocked) startWs();
    if (g_wsStarted) {
      g_ws.loop();
      if (g_authed && now - g_lastHeartbeatAt >= HEARTBEAT_INTERVAL_MS) {
        sendHeartbeat();
      }
    }
  }
}

}  // namespace PetLink
