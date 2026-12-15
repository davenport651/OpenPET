// =====================================================================
//  battle.h - OpenPET encounters: BLE battle search (v3.3)
// ---------------------------------------------------------------------
//  Marcus's design (2026-12-07): moods should be tied to something
//  real. A BATTLE SEARCH (v3.3: hold OK; v3.4: the menu's Battle!
//  entry - see menu.h) works like this:
//
//    * her mood becomes Thinking and a Bluetooth glyph pulses in
//      the top-left corner while she looks;
//    * when a partner is found the glyph goes solid green and her
//      mood becomes Excited while the two devices talk;
//    * if the search times out with nobody found, she goes Grumpy
//      for a few seconds before settling back (Marcus, 2026-12-09:
//      "she tried and nobody came" should read on her face);
//    * the devices exchange their info blocks (id + battle stats)
//      and run the battle sprite sequence - ready, attack, damage,
//      win/lose - from the theme pack's extra frames;
//    * the result is reported to the agent as a PetLink event.
//
//  Encounters are PHYSICAL (Marcus's 2026-12-05 ruling): devices
//  find each other over BLE in the room, never through the relay.
//  The relay only hears the outcome, like any other event.
//
//  Transport shape: a searching device advertises the OpenPET
//  battle service, runs a GATT server holding its info block, AND
//  scans for the same service on other devices. When two searchers
//  meet, the one with the lower BLE MAC initiates the connection
//  (both sides can compute that rule, so they never both dial or
//  both wait). The initiator reads the responder's info, writes its
//  own, and disconnects; the responder learns the initiator's info
//  from that write. Both then run the same sprite script locally.
//
//  The battle RESOLUTION is deliberately a stub - see
//  resolveBattle() below.
//
//  Field failures that shaped this code (Dec 9-10, 2026 - Marcus's
//  desk, battle emulator as the peer; reboot bought exactly one
//  battle, then searches advertised but never connected):
//
//  1. The initiator wrote its info WITHOUT response to a
//     characteristic declaring only WRITE (no WRITE_NR), and the
//     ~60-byte JSON exceeds the default ATT payload anyway, with
//     no long-write procedure for write-no-response. The write
//     silently never landed; firmware ignored the result and
//     battled anyway, so the peer never learned who it fought.
//     Fix: write WITH response, check the result, declare
//     WRITE_NR on our own characteristic, ask for a bigger MTU.
//  2. Scans were started with is_continue=true. The Arduino BLE
//     library (wantDuplicates=false) records every seen address
//     in its results map and never reports it again; is_continue
//     keeps that map across scans. So a partner seen once was
//     invisible to every later search until reboot. Fix: every
//     scan start clears results (is_continue=false).
//  3. Even with that fix, repeat battles were intermittent
//     (Dec 10 afternoon: two wins, then searches that advertised
//     but never dialled, monitor open, every firmware version -
//     battle.h was byte-identical across them, so no version
//     regression; a latent scanner wedge). The library has
//     several ways to silently stop reporting: its dedup map,
//     its m_stopped flag (set by the async scan-complete event,
//     after which results are discarded), and controller state
//     after a connect/disconnect cycle - while our g_scanRunning
//     flag believed all was well, so the self-heal never fired.
//     Fix (v3.4.6): wantDuplicates=true so the dedup map never
//     gates the callback at all (our callback already guards),
//     a self-heal that checks the library's own isScanning(),
//     and a watchdog that stop/starts the scanner every 10 s of
//     fruitless search, re-kicking the controller well inside
//     the 45 s search window.
//
//  4. v3.4.6 did NOT fix it (Marcus, same evening: serial stall
//     squashed, first battle perfect, every later search still
//     advertised but never dialled). The scanner theory was
//     wrong, or at least not the wedge that mattered: the real
//     one was in our own state. g_peerConnected is a bare bool
//     set/cleared by the GATT server callbacks, and loop()'s
//     SEARCHING branch treated it as absolute truth: while set,
//     it stopped the scan and returned BEFORE the connect logic
//     and BEFORE the v3.4.6 watchdog - so the watchdog could
//     never fire, which is why 3.4.6 changed nothing. Nothing
//     ever cleared the flag except the matching onDisconnect,
//     and nothing cleared it at search start. One lost or
//     mismatched disconnect event therefore wedged every future
//     search until reboot, while advertising kept running (the
//     emu saw her searching; she never dialled). How the flag
//     gets set without a matching clear is not hardware-proven
//     yet - leading candidates: the NimBLE host delivers
//     ESP_GATTS_CONNECT_EVT to our server when WE dial out as
//     client (the link exposes our GATT server too), and the
//     disconnect event is then lost in the disconnect()+delete
//     client sequence; or a foreign device (the laptop) connects
//     to our server and holds it without ever writing info.
//     Either way the flaw is ours: a single async event was
//     load-bearing forever. Fix (v3.4.7): the flag carries a
//     timestamp and goes stale - a connection that produces no
//     info write within 5 s is not a battle partner, scanning
//     resumes; the flag is cleared at search start and after our
//     own dial-out disconnects; the responder path keys on the
//     info write itself, not on the peer having disconnected;
//     server connect/disconnect and per-search guard counters
//     are logged so a failed search self-reports why partners
//     were rejected. The v3.4.6 scanner hardening stays - it is
//     sound, it just was not this bug.
//  5. Role disagreement (Dec 14, via Claude's code read): the
//     lower-MAC rule only works if both sides compute it on the
//     same two addresses. A Windows peer advertises a randomized
//     address while its emulator decides from the public adapter
//     address, so both sides can conclude "I dial" (collision)
//     or "you dial" (deadlock). Fix (v3.4.17, Marcus): after a
//     respond-wait expires with nobody dialling, flip a coin -
//     heads, dial on the next sighting regardless of MAC order;
//     tails, wait again and re-flip next expiry. Two PETs in
//     disagreement re-roll every ~10 s, so they eventually split
//     dial/wait instead of deadlocking forever. NOTE (Marcus,
//     same day): in his actual emu runs the emu ALWAYS waits
//     ("her address is lower"), so roles already agree there and
//     this flip never triggers - it is a pet-to-pet safety net,
//     not the fix for his second-battle failure. That one needs
//     the pet's own serial diag line from a failed search.
// =====================================================================
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include "jingles.h"
#include <Preferences.h>
#include <esp_arduino_version.h>

// Core 4.0 (Dec 15, 2026, Marcus's ruling: prototype on the
// newest libraries, security updates included) refactored the
// BLE library: single <BLE.h>, BLEClass singleton `BLE`, value
// handles, lambda callbacks, BTStatus returns. The old envs
// (core 3.3.12) keep building through the #if branches below;
// the encounter logic is shared, only the plumbing differs.
// The MTU-exchange race that wedged second battles (Windows
// initiates MTU before the library registers the connect; the
// library's own request gets BLE_HS_EALREADY and connect()
// fails with the link left up - hardware-confirmed Dec 15 by
// GAP MTU-before-connect event order) is fixed upstream in
// 3.3.13+ / core 4.0. Workarounds for it (per-search stack
// restart, wedged-client replacement, GAP force-down) stay in
// for the first core-4.0 hardware test and come out one at a
// time after it passes (Marcus/Claude plan, Dec 14).
#if ESP_ARDUINO_VERSION_MAJOR >= 4
#define OPENPET_BLE_CORE4 1
#include <BLE.h>
#include <host/ble_gap.h>  // raw NimBLE GAP (tap + terminate)
#else
#define OPENPET_BLE_CORE4 0
#include <BLEAdvertisedDevice.h>
#include <BLEClient.h>
#include <BLEDevice.h>
#include <BLEScan.h>
#include <BLEServer.h>
#include <BLEUtils.h>
// NimBLE GAP headers come in via BLEDevice.h
#endif

#include "faces.h"  // Mood enum
#include "themepack.h"  // EXTRA_BATTLE_* frame indices

namespace Battle {

// OpenPET battle service v1 (the "openpet" hex pun is intentional).
const char* const SERVICE_UUID = "6f70656e-7065-4000-8000-000000000001";
const char* const INFO_UUID = "6f70656e-7065-4000-8000-000000000002";

const unsigned long SEARCH_TIMEOUT_MS = 45000UL;
const unsigned long RESPOND_WAIT_MS = 10000UL;
const unsigned long FAIL_GRUMPY_MS = 3500UL;  // failed search: grumpy beat

enum State : uint8_t { IDLE, SEARCHING, LINKED, BATTLING };
State g_state = IDLE;

// ---- hooks into main.cpp (the mood engine + display live there) ----
typedef void (*MoodHook)(Mood m);        // enter a sticky local mood
typedef void (*RestHook)();              // release the local layer
typedef void (*DrawHook)(uint8_t frameIndex);  // draw a pack frame
typedef bool (*FramesHook)();            // battle frames available?
typedef void (*EventHook)(const char* event, const char* detail);

MoodHook g_moodHook = nullptr;
RestHook g_restHook = nullptr;
DrawHook g_drawHook = nullptr;
FramesHook g_framesHook = nullptr;
EventHook g_eventHook = nullptr;

char g_ourId[32] = "openpet";
bool g_bleReady = false;

// Battle stats. PLACEHOLDER VALUES from the stat draft (HP/ATK/SPD/
// DEF/Level) - stored in NVS so they can be tuned without a rebuild
// once the real stat model is ruled on. Nothing reads them yet
// except the info exchange: resolveBattle() is a stub.
struct Stats { int hp, atk, spd, def, lvl; };
Stats g_us = {20, 7, 5, 3, 1};
Stats g_them = {0, 0, 0, 0, 0};
char g_peerId[32] = "";

inline void loadStats() {
  Preferences prefs;
  if (!prefs.begin("battle", true)) return;
  g_us.hp = prefs.getInt("hp", g_us.hp);
  g_us.atk = prefs.getInt("atk", g_us.atk);
  g_us.spd = prefs.getInt("spd", g_us.spd);
  g_us.def = prefs.getInt("def", g_us.def);
  g_us.lvl = prefs.getInt("lvl", g_us.lvl);
  prefs.end();
}

inline String infoJson() {
  JsonDocument doc;
  doc["id"] = g_ourId;
  doc["hp"] = g_us.hp;
  doc["atk"] = g_us.atk;
  doc["spd"] = g_us.spd;
  doc["def"] = g_us.def;
  doc["lvl"] = g_us.lvl;
  String out;
  serializeJson(doc, out);
  return out;
}

inline bool parseInfo(const String& s) {
  JsonDocument doc;
  if (deserializeJson(doc, s)) return false;
  const char* id = doc["id"];
  strncpy(g_peerId, id ? id : "?", sizeof(g_peerId) - 1);
  g_peerId[sizeof(g_peerId) - 1] = '\0';
  g_them.hp = doc["hp"].as<int>();
  g_them.atk = doc["atk"].as<int>();
  g_them.spd = doc["spd"].as<int>();
  g_them.def = doc["def"].as<int>();
  g_them.lvl = doc["lvl"].as<int>();
  return true;
}

// =====================================================================
//  resolveBattle() - TO BE IMPLEMENTED.
//
//  The real resolution is a design decision that has NOT been made
//  yet: the stat model (how HP/ATK/SPD/DEF/Level interact), how both
//  devices agree on the outcome without a referee (deterministic
//  from the two info blocks is the leading shape), and whether mood
//  modifies stats. The stat draft lives in the project notes; the
//  ruling is Marcus's to make.
//
//  Placeholder behaviour so an encounter can be walked end-to-end
//  today: the INITIATING device wins. Both sides know the role bit,
//  so the pair always agrees on the outcome, and the sprite script
//  below stays honest when the real rules land - only this function
//  changes.
// =====================================================================
inline bool resolveBattle(bool weInitiated, const Stats& us,
                          const Stats& them) {
  (void)us;
  (void)them;
  return weInitiated;  // placeholder - see the note above
}

// ---- BLE plumbing -----------------------------------------------------
// Core 4.0 handles are values (shared ownership, default = null);
// core 3.x are raw pointers. Same names, per-core types.
#if OPENPET_BLE_CORE4
BLEServer g_server;
BLECharacteristic g_infoChar;
BLEScan g_scan;
#else
BLEServer* g_server = nullptr;
BLECharacteristic* g_infoChar = nullptr;
BLEScan* g_scan = nullptr;
#endif
BLEAdvertisedDevice* g_found = nullptr;  // heap copy from the scan callback
bool g_connectPending = false;
bool g_peerConnected = false;   // a client is on our server right now
unsigned long g_peerConnectedAt = 0;  // when that flag was set (staleness)
bool g_peerInfoIn = false;      // ...and it wrote its info block
unsigned long g_peerInfoAt = 0;       // when the info write landed
unsigned long g_foundAt = 0;          // when g_found was captured
// A server connection that produces no info write within this
// window is not a battle partner (foreign device, or our own
// dial-out echoing through the server callbacks - header note,
// failure 4). It must not pause scanning forever.
const unsigned long PEER_CONNECT_STALE_MS = 5000UL;
// Per-search diagnostics: why were partners rejected? Printed at
// search timeout so a failed search self-reports (v3.4.7).
unsigned long g_diagServiceAds = 0;
unsigned long g_diagRejState = 0;
unsigned long g_diagRejFound = 0;
unsigned long g_diagRejCooldown = 0;
unsigned long g_searchStartedAt = 0;
unsigned long g_respondWaitAt = 0;  // we stopped scanning to be found
bool g_missedTurn = false;  // coin flip said: dial next sighting
unsigned long g_failGrumpyUntil = 0;  // failed search: release Grumpy then
bool g_scanRunning = false;     // our view of the scanner, for self-heal
unsigned long g_scanStartedAt = 0;  // last successful scanStart()
unsigned long g_scanRestartAt = 0;  // watchdog: restart scanner then
const unsigned long SCAN_WATCHDOG_MS = 10000UL;   // fruitless-scan re-kick
const unsigned long SCAN_RESTART_GAP_MS = 250UL;  // stop->start settle gap
bool g_advConfigured = false;   // advertising payload built exactly once
char g_lastFailAddr[20] = "";   // peer whose exchange just failed...
unsigned long g_lastFailAt = 0;  // ...ignored briefly so we don't hammer it
const unsigned long FAIL_COOLDOWN_MS = 5000UL;
// v3.4.8 (Marcus, Dec 11): v3.4.7 unmasked a retry storm - 14
// connect attempts in one 45 s search, relay starved, chip hot.
// Cap dial attempts per search and back off; a failed battle must
// cost a grumpy face, not the WiFi link.
const int MAX_DIAL_ATTEMPTS = 3;
int g_dialAttempts = 0;

// Logged (v3.4.7): if onConnect fires while WE are dialling out
// in runConnect(), that is the failure-4 mechanism caught in
// the act - the NimBLE host reporting our own client link to our
// server callbacks.
inline void onServerConnect() {
  g_peerConnected = true;
  g_peerConnectedAt = millis();
  Serial.println("[battle] server onConnect");
}
inline void onServerDisconnect() {
  g_peerConnected = false;
  Serial.println("[battle] server onDisconnect");
}
#if !OPENPET_BLE_CORE4
class ServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer*) override { onServerConnect(); }
  void onDisconnect(BLEServer*) override { onServerDisconnect(); }
};
#endif

// v3.4.9 (Marcus, Dec 11): second-battle connect() failed after
// 0 ms - the local stack rejecting the dial synchronously, before
// any radio work. Prime suspect: runConnect() called disconnect()
// (async in the NimBLE host) and immediately deleted the client, so the
// GATTC interface/connection teardown from battle one had not
// completed when battle two tried to open a new connection.
// Track the client disconnect callback and wait for it (bounded)
// before deleting the client.
volatile bool g_clientDisconnected = false;
// Flag only, no Serial from the NimBLE host task (v3.4.10: the
// v3.4.9 build panicked - stack canary in IDLE0 - after a
// failed second-battle dial; keep callback work minimal).
inline void onClientDisconnect() { g_clientDisconnected = true; }
#if !OPENPET_BLE_CORE4
class ClientCallbacks : public BLEClientCallbacks {
  void onDisconnect(BLEClient*) override { onClientDisconnect(); }
};
ClientCallbacks g_clientCallbacks;
#endif
// v3.4.10: ONE persistent client for the life of the device.
// CONFIRMED Dec 11, 2026 (Marcus, hardware): repeat battles work
// back-to-back on v3.4.10a; piezo buzzer on GPIO13 plays jingles.
// The repeat-battle saga (v3.4.6-v3.4.9) root cause was the
// create/delete client churn, not the emulator or teardown timing.
// Create/delete per battle churned GATTC app registration
// (appId increments every createClient, unregister is async in
// the destructor) - battle one's teardown was still in flight
// when battle two dialled, connect() rejected in 0-1 ms, and
// v3.4.9's wait-then-delete still panicked. Never delete it.
#if OPENPET_BLE_CORE4
BLEClient g_client;
bool g_clientCreated = false;
#else
BLEClient* g_client = nullptr;
#endif

inline void onInfoWrite(const String& v) {
  if (v.length() && parseInfo(v)) {
    g_peerInfoIn = true;
    g_peerInfoAt = millis();
    Serial.printf("[battle] peer info in: %s\n", v.c_str());
  }
}
#if !OPENPET_BLE_CORE4
class InfoCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    onInfoWrite(c->getValue());
  }
};
#endif

inline void onScanResult(BLEAdvertisedDevice dev) {
    if (!dev.haveServiceUUID() ||
        !dev.isAdvertisingService(BLEUUID(SERVICE_UUID)))
      return;
    g_diagServiceAds++;
    if (g_state != SEARCHING) { g_diagRejState++; return; }
    if (g_found) { g_diagRejFound++; return; }
    if (g_lastFailAddr[0] &&
        dev.getAddress().toString() == g_lastFailAddr &&
        millis() - g_lastFailAt < FAIL_COOLDOWN_MS) {
      g_diagRejCooldown++;
      return;  // just failed with this peer; give it a breath
    }
    g_found = new BLEAdvertisedDevice(dev);
    g_foundAt = millis();
    Serial.printf("[battle] found a partner: %s\n",
                  dev.getAddress().toString().c_str());
}
#if !OPENPET_BLE_CORE4
class ScanCallbacks : public BLEAdvertisedDeviceCallbacks {
  void onResult(BLEAdvertisedDevice dev) override {
    onScanResult(dev);
  }
};
#endif

// GAP event tap (Dec 14): connect() failing after ~250 ms with a
// GAP connection left behind means the link comes up and drops,
// or is refused - the reason code says which. Log connect and
// disconnect events with their status/reason; return 0 so the
// library's own handling proceeds untouched.
#if OPENPET_BLE_CORE4
inline int gapTap(void* rawEvent, void*) {
  struct ble_gap_event* event =
      static_cast<struct ble_gap_event*>(rawEvent);
#else
inline int gapTap(struct ble_gap_event* event, void*) {
#endif
  if (event->type == BLE_GAP_EVENT_CONNECT)
    Serial.printf("[battle] GAP connect event: status=%d handle=%u\n",
                  event->connect.status, event->connect.conn_handle);
  else if (event->type == BLE_GAP_EVENT_MTU)
    Serial.printf("[battle] GAP MTU event: handle=%u mtu=%u\n",
                  event->mtu.conn_handle, event->mtu.value);
  else if (event->type == BLE_GAP_EVENT_DISCONNECT)
    Serial.printf("[battle] GAP disconnect event: reason=%d "
                  "handle=%u\n", event->disconnect.reason,
                  event->disconnect.conn.conn_handle);
  return 0;
}

inline void bleSetup() {
  if (g_bleReady) return;
  char name[40];
  snprintf(name, sizeof(name), "OpenPET-%s", g_ourId);
#if OPENPET_BLE_CORE4
  BTStatus status = BLE.begin(name);
  if (!status) {
    Serial.printf("[battle] BLE.begin FAILED: %s\n",
                  status.toString());
    return;
  }
  BLE.setCustomGapHandler(gapTap);
  BLE.setMTU(128);  // info JSON is ~60 bytes; default ATT
                    // payload is 20 (see header note, failure 1)
  g_server = BLE.createServer();
  g_server.onConnect([](BLEServer&, const BLEConnInfo&) {
    onServerConnect();
  });
  g_server.onDisconnect(
      [](BLEServer&, const BLEConnInfo&, uint8_t) {
        onServerDisconnect();
      });
  // BLE.end() drops the GATT database; rebuild it every setup.
  BLEService svc = g_server.createService(BLEUUID(SERVICE_UUID));
  g_infoChar = svc.createCharacteristic(
      BLEUUID(INFO_UUID),
      BLEProperty::Read | BLEProperty::Write | BLEProperty::WriteNR,
      BLEPermission::ReadWriteOpen);
  g_infoChar.onWrite([](BLECharacteristic& c, const BLEConnInfo&) {
    onInfoWrite(c.getStringValue());
  });
  g_infoChar.setValue(infoJson());
  g_server.start();  // core 4.0: commits the GATT database
  g_scan = BLE.getScan();
  // Duplicate filtering OFF (v3.4.6, header note failure 3):
  // our callback already guards on state/g_found/cooldown, so
  // duplicates cost nothing and no dedup cache gates discovery.
  g_scan.setFilterDuplicates(false);
  g_scan.onResult([](const BLEAdvertisedDevice& dev) {
    onScanResult(dev);
  });
  g_scan.setActiveScan(true);
  // Core 4.0 takes milliseconds (3.x took 0.625 ms units:
  // 120/60 there = 75/37.5 ms). Same 50% duty as before.
  g_scan.setInterval(75);
  g_scan.setWindow(38);
#else
  BLEDevice::init(name);
  BLEDevice::setCustomGapHandler(gapTap);
  BLEDevice::setMTU(128);  // info JSON is ~60 bytes; default ATT
                           // payload is 20 (see header note, failure 1)
  g_server = BLEDevice::createServer();
  g_server->setCallbacks(new ServerCallbacks());
  BLEService* svc = g_server->createService(SERVICE_UUID);
  g_infoChar = svc->createCharacteristic(
      INFO_UUID, BLECharacteristic::PROPERTY_READ |
                     BLECharacteristic::PROPERTY_WRITE |
                     BLECharacteristic::PROPERTY_WRITE_NR);
  g_infoChar->setCallbacks(new InfoCallbacks());
  g_infoChar->setValue(infoJson().c_str());
  svc->start();
  g_scan = BLEDevice::getScan();
  // wantDuplicates=TRUE (v3.4.6, header note failure 3): with
  // false, the library records every seen address and never
  // reports it again until results are cleared - one more piece
  // of state that can silently eat a partner. Our callback
  // already guards on state/g_found/cooldown, so duplicates cost
  // nothing and the dedup map never gates discovery.
  g_scan->setAdvertisedDeviceCallbacks(new ScanCallbacks(), true);
  g_scan->setActiveScan(true);
  g_scan->setInterval(120);
  g_scan->setWindow(60);  // 50% duty: leaves airtime for advertising
#endif
  g_bleReady = true;
}

// Kill BLE and start it again (Marcus, Dec 14: "Why do we have
// to try to detect if something is still running? We don't care.
// Kill anything BLE related and start again!"). He is right that
// bluetooth.initialize-per-search is the honest shape: every
// second-battle wedge so far has been stale stack state from the
// previous encounter, and detecting each flavour individually is
// whack-a-mole. BLEDevice::deinit() + bleSetup() rebuilds host,
// server, service, scanner and advertising from scratch. WiFi /
// PetLink are a separate stack and are not touched. Cost is a
// brief re-init at search start; the targeted recoveries in
// runConnect() stay as belt-and-braces for failures *within* a
// search (a failed dial can still wedge its own retries).
inline void bleRestart() {
  if (g_bleReady) {
    unsigned long t0 = millis();
#if OPENPET_BLE_CORE4
    BLE.end(false);
    g_bleReady = false;
    g_server = BLEServer();
    g_infoChar = BLECharacteristic();
    g_scan = BLEScan();
    g_client = BLEClient();  // owned by the stack we just killed
    g_clientCreated = false;
#else
    BLEDevice::deinit(false);
    g_bleReady = false;
    g_server = nullptr;
    g_infoChar = nullptr;
    g_scan = nullptr;
    g_client = nullptr;  // owned by the stack we just killed
#endif
    g_advConfigured = false;
    g_scanRunning = false;
    g_peerConnected = false;
    g_connectPending = false;
    if (g_found) { delete g_found; g_found = nullptr; }
    Serial.printf("[battle] BLE stack restarted in %lu ms\n",
                  millis() - t0);
  }
  bleSetup();
}

inline void advertisingStart() {
#if OPENPET_BLE_CORE4
  BLEAdvertising adv = BLE.getAdvertising();
  if (!g_advConfigured) {
    // addServiceUUID appends to the payload every call (and does
    // not dedupe); building it per search would grow the
    // advertisement past the 31-byte limit. Build once per stack
    // life, start/stop freely. reset() first: the advertising
    // singleton may outlive BLE.end() with the old payload.
    adv.reset();
    adv.addServiceUUID(BLEUUID(SERVICE_UUID));
    adv.setScanResponse(true);
    g_advConfigured = true;
  }
  adv.start();
#else
  BLEAdvertising* adv = g_server->getAdvertising();
  if (!g_advConfigured) {
    // addServiceUUID appends to the payload every call; building it
    // per search would grow the advertisement past the 31-byte
    // limit within a few searches. Build once, start/stop freely.
    adv->addServiceUUID(SERVICE_UUID);
    adv->setScanResponse(true);
    g_advConfigured = true;
  }
  adv->start();
#endif
}

inline void advertisingStop() {
#if OPENPET_BLE_CORE4
  BLE.getAdvertising().stop();
#else
  g_server->getAdvertising()->stop();
#endif
}

inline bool scanIsScanning() {
#if OPENPET_BLE_CORE4
  return g_scan && g_scan.isScanning();
#else
  return g_scan && g_scan->isScanning();
#endif
}

inline void infoSetValue() {
#if OPENPET_BLE_CORE4
  g_infoChar.setValue(infoJson());
#else
  g_infoChar->setValue(infoJson().c_str());
#endif
}

// Scan start/stop go through here so g_scanRunning stays truthful
// and loop() can self-heal a scanner that should be running.
// is_continue MUST stay false: true keeps the library's seen-address
// map, and a partner seen once is never reported again (header
// note, failure 2 - the "one battle per reboot" bug).
inline void scanStart() {
  if (g_scanRunning) return;
#if OPENPET_BLE_CORE4
  // duration 0 = indefinite; append=false clears prior results
  // (the is_continue=false rule below). Also drop the duplicate
  // history so a partner seen last search reports again.
  g_scan.clearDuplicateCache();
  g_scanRunning = (bool)g_scan.start(0, false);
#else
  g_scanRunning = g_scan->start(0, nullptr, false);
#endif
  if (g_scanRunning) {
    g_scanStartedAt = millis();
  } else {
    Serial.println("[battle] scan start FAILED");
  }
}

inline void scanStop() {
  if (!g_scanRunning) return;
#if OPENPET_BLE_CORE4
  g_scan.stop();
#else
  g_scan->stop();
#endif
  g_scanRunning = false;
}

inline void allStop() {
  if (!g_bleReady) return;
  g_scanRestartAt = 0;  // no watchdog restart after we stop on purpose
  scanStop();
  advertisingStop();
}

// ---- the battle sprite script -----------------------------------------
// Both devices run this locally from the role bit + outcome, so the
// pair stays in sync without further messages. Phases (ms from the
// start of the battle): READY 0-1200, EXCHANGE1 1200-2000 (winner
// attacks, loser takes it), EXCHANGE2 2000-2800 (the other way),
// RESULT 2800-6400 (win / lose faces), then it ends.
bool g_weInitiated = false;
bool g_weWon = false;
unsigned long g_battleStartedAt = 0;
int g_phase = -1;

inline void drawPhase(int phase) {
  if (g_framesHook && g_framesHook() && g_drawHook) {
    uint8_t frame;
    switch (phase) {
      case 0: frame = ThemePack::EXTRA_BATTLE_READY; break;
      case 1: frame = g_weWon ? ThemePack::EXTRA_BATTLE_ATTACK
                              : ThemePack::EXTRA_BATTLE_DAMAGE; break;
      case 2: frame = g_weWon ? ThemePack::EXTRA_BATTLE_DAMAGE
                              : ThemePack::EXTRA_BATTLE_ATTACK; break;
      default: frame = g_weWon ? ThemePack::EXTRA_BATTLE_WIN
                               : ThemePack::EXTRA_BATTLE_LOSE; break;
    }
    g_drawHook(frame);
    // v3.4.11 (Marcus): attack = high plink, defend = low bump.
    // Phase 1 winner attacks; phase 2 loser attacks back.
    if (phase == 1 || phase == 2) {
      bool weAttack = (phase == 1) == g_weWon;
      if (weAttack) playTone(1800, 60);
      else playTone(180, 90);
    }
  } else if (phase == 3 && g_moodHook) {
    // No battle art in the pack: the result still lands as a mood.
    g_moodHook(g_weWon ? MOOD_HAPPY : MOOD_GRUMPY);
  }
}

inline void beginBattle(bool weInitiated) {
  g_weInitiated = weInitiated;
  g_weWon = resolveBattle(weInitiated, g_us, g_them);
  g_state = BATTLING;
  g_battleStartedAt = millis();
  g_phase = -1;
  Serial.printf("[battle] battle vs %s - we %s\n", g_peerId,
                g_weWon ? "win (placeholder rule)" : "lose (placeholder rule)");
}

inline void endBattle() {
  g_state = IDLE;
  if (g_eventHook) {
    char detail[48];
    snprintf(detail, sizeof(detail), "vs %s: %s", g_peerId,
             g_weWon ? "win" : "lose");
    g_eventHook("battle", detail);
  }
  if (g_restHook) g_restHook();
}

// ---- public surface -----------------------------------------------------
inline void init(const char* ourId, MoodHook moodHook, RestHook restHook,
                 DrawHook drawHook, FramesHook framesHook,
                 EventHook eventHook) {
  if (ourId && ourId[0]) {
    strncpy(g_ourId, ourId, sizeof(g_ourId) - 1);
    g_ourId[sizeof(g_ourId) - 1] = '\0';
  }
  g_moodHook = moodHook;
  g_restHook = restHook;
  g_drawHook = drawHook;
  g_framesHook = framesHook;
  g_eventHook = eventHook;
  loadStats();
}

inline State state() { return g_state; }

// For the top-left status glyph: 0 = hidden, 1 = searching (pulse
// me), 2 = linked (solid green).
inline int iconState() {
  if (g_state == SEARCHING) return 1;
  if (g_state == LINKED || g_state == BATTLING) return 2;
  return 0;
}

// While BATTLING the sprite script owns the screen; main.cpp's own
// face draws stand down (overlays still repaint).
inline bool displayActive() { return g_state == BATTLING; }

inline void cancelSearch() {
  if (g_state != SEARCHING && g_state != LINKED) return;
  g_failGrumpyUntil = 0;
  allStop();
  if (g_found) { delete g_found; g_found = nullptr; }
  g_connectPending = false;
  g_state = IDLE;
  Serial.println("[battle] search cancelled");
  if (g_restHook) g_restHook();
}

// Start a search, or cancel the running one. (v3.3: the OK
// long-press; v3.4: the menu's Battle! / Stop search entry.)
inline void toggleSearch() {
  if (g_state == SEARCHING || g_state == LINKED) {
    cancelSearch();
    return;
  }
  if (g_state != IDLE) return;
  bleRestart();  // fresh stack every search - no stale state
  g_scanRestartAt = 0;    // fresh search; no stale watchdog restart
  g_failGrumpyUntil = 0;  // a fresh search supersedes the grumpy beat
  g_peerInfoIn = false;
  if (g_peerConnected) {
    // Header note, failure 4: this flag wedged every search after
    // the first battle when its onDisconnect never arrived. A
    // fresh search does not trust it - if a partner genuinely
    // connects and writes info, the write itself drives the
    // responder path.
    Serial.println("[battle] clearing stale peer-connected flag "
                   "at search start");
    g_peerConnected = false;
  }
  g_diagServiceAds = g_diagRejState = g_diagRejFound =
      g_diagRejCooldown = 0;
  g_dialAttempts = 0;
  g_peerId[0] = '\0';
  g_lastFailAddr[0] = '\0';  // fresh search, fresh chances
  infoSetValue();
  advertisingStart();
  scanStart();  // continuous, callback-driven, results cleared
  g_searchStartedAt = millis();
  g_respondWaitAt = 0;
  g_missedTurn = false;
  g_state = SEARCHING;
  Serial.println("[battle] searching for a partner...");
  if (g_moodHook) g_moodHook(MOOD_THINKING);
}

// Terminate any GAP-level connection to this peer, if one exists.
// Returns true if there was one. Dec 14 second log: battle one's
// disconnect settled cleanly (59 ms, callback seen), battle two's
// first dial failed after 260 ms (a real attempt), and attempts
// two and three failed after 0 ms with no recovery line - so the
// wedge that time was not m_isConnected. NimBLE connect() also
// instant-rejects when a GAP connection to the peer already
// exists, or the client is busy (conn_id / task data) - state a
// failed 260 ms attempt can leave behind. This clears the GAP
// half; the caller logs the client half.
inline bool terminateGapConn(BLEAdvertisedDevice* dev) {
#if OPENPET_BLE_CORE4
  uint16_t handle = BLE.getConnHandle(dev->getAddress());
  if (handle == 0xFFFF) return false;
  Serial.printf("[battle] GAP connection to peer exists "
                "(handle %u) - terminating\n", handle);
  ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
  return true;
#else
  ble_addr_t peer{};
  memcpy(peer.val, dev->getAddress().getNative(), 6);
  peer.type = dev->getAddressType();
  ble_gap_conn_desc desc{};
  if (ble_gap_conn_find_by_addr(&peer, &desc) != 0) return false;
  Serial.printf("[battle] GAP connection to peer exists "
                "(handle %u) - terminating\n", desc.conn_handle);
  ble_gap_terminate(desc.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
  return true;
#endif
}

// Client wrappers: the one place the 3.x pointer API and the
// 4.0 value-handle API diverge for the dial path.
inline void ensureClient() {
#if OPENPET_BLE_CORE4
  if (!g_clientCreated) {
    g_client = BLE.createClient();
    g_client.onDisconnect(
        [](BLEClient&, const BLEConnInfo&, uint8_t) {
          onClientDisconnect();
        });
    g_clientCreated = true;
  }
#else
  if (!g_client) {
    g_client = BLEDevice::createClient();
    g_client->setClientCallbacks(&g_clientCallbacks);
  }
#endif
}

inline void replaceClient() {
#if OPENPET_BLE_CORE4
  g_client = BLEClient();  // drop the wedged handle
  g_clientCreated = false;
#else
  delete g_client;
  g_client = nullptr;
#endif
  ensureClient();
}

inline bool clientIsConnected() {
#if OPENPET_BLE_CORE4
  return g_clientCreated && g_client.isConnected();
#else
  return g_client && g_client->isConnected();
#endif
}

inline void clientDisconnect() {
#if OPENPET_BLE_CORE4
  if (g_clientCreated) g_client.disconnect();
#else
  if (g_client) g_client->disconnect();
#endif
}

inline unsigned clientConnId() {
#if OPENPET_BLE_CORE4
  return g_clientCreated ? g_client.getHandle() : 0xFFFF;
#else
  return g_client ? g_client->getConnId() : 0xFFFF;
#endif
}

inline bool clientConnectFound() {
#if OPENPET_BLE_CORE4
  BTStatus status = g_client.connect(*g_found);
  if (!status)
    Serial.printf("[battle] connect status: %s\n",
                  status.toString());
  return (bool)status;
#else
  return g_client->connect(g_found);
#endif
}

inline void cancelPendingConnect() {
#if OPENPET_BLE_CORE4
  if (g_clientCreated) g_client.cancelConnect();
#else
  ble_gap_conn_cancel();
#endif
}

// Read the peer's info, write ours. True only if both landed.
inline bool clientExchangeInfo() {
#if OPENPET_BLE_CORE4
  // Core 4.0: getService() reads the discovery cache; discover
  // explicitly first (3.x getService() discovered implicitly).
  g_client.discoverServices();
  BLERemoteService svc = g_client.getService(BLEUUID(SERVICE_UUID));
  BLERemoteCharacteristic ch =
      svc ? svc.getCharacteristic(BLEUUID(INFO_UUID))
          : BLERemoteCharacteristic();
  if (!ch) {
    Serial.println("[battle] peer has no info characteristic");
    return false;
  }
  if (!parseInfo(ch.readValue())) {
    Serial.println("[battle] peer info unreadable");
    return false;
  }
  // WITH response, and the result counts: write-no-response to
  // a WRITE-only characteristic silently never lands (header
  // note, failure 1). No landed write, no battle - the peer
  // would never learn who it fought.
  if (!ch.writeValue(infoJson(), true)) {
    Serial.println("[battle] info write FAILED");
    return false;
  }
  return true;
#else
  BLERemoteService* svc = g_client->getService(SERVICE_UUID);
  BLERemoteCharacteristic* ch =
      svc ? svc->getCharacteristic(INFO_UUID) : nullptr;
  if (!ch) {
    Serial.println("[battle] peer has no info characteristic");
    return false;
  }
  if (!parseInfo(ch->readValue())) {
    Serial.println("[battle] peer info unreadable");
    return false;
  }
  if (!ch->writeValue(infoJson(), true)) {
    Serial.println("[battle] info write FAILED");
    return false;
  }
  return true;
#endif
}

// The initiator's half of the exchange, run from loop() (never from
// the scan callback's task).
inline void runConnect() {
  g_connectPending = false;
  // A fresh client per encounter: a reused BLEClient that has been
  // through one connect/disconnect cycle is a known ESP32 Arduino
  // BLE wedge (later connect() calls fail silently). Cheap to make,
  // delete it when done.
  ensureClient();
  // Wedged-client escape hatch (Dec 14 log: second battle dialled
  // and connect() failed after 0 ms, three times). A 0 ms failure
  // is a synchronous local rejection, and the library's first
  // check is m_isConnected - if battle one's disconnect event was
  // lost or arrived with a mismatched conn_id (the library breaks
  // out without clearing the flag), every later connect() returns
  // false instantly, forever, until reboot. The persistent client
  // (v3.4.10) made that flag load-bearing for the device's life.
  // So: if the client still believes it is connected before a
  // dial, try a clean disconnect first; if it still believes it
  // after that, the client object itself is the wedge - replace
  // it. This is the ONLY path that deletes the client, and only
  // when it is provably stuck.
  if (clientIsConnected()) {
    Serial.println("[battle] client still thinks it is connected "
                   "before dial - attempting recovery");
    g_clientDisconnected = false;
    clientDisconnect();
    unsigned long waitStart = millis();
    while (clientIsConnected() &&
           millis() - waitStart < 2000UL) {
      delay(10);
    }
    if (clientIsConnected()) {
      Serial.println("[battle] client wedged connected - "
                     "replacing it");
      replaceClient();
    } else {
      Serial.printf("[battle] client recovered in %lu ms\n",
                    millis() - waitStart);
    }
  }
  g_clientDisconnected = false;
  bool ok = false;
  bool wasConnected = false;
  String peerAddr = g_found->getAddress().toString();
  g_dialAttempts++;
  unsigned long dialStartedAt = millis();
  Serial.printf("[battle] pre-dial client state: connected=%d "
                "connId=%u\n", (int)clientIsConnected(),
                clientConnId());
  if (terminateGapConn(g_found)) delay(300);
  Serial.printf("[battle] dialling %s (attempt %d/%d, addrType %d)\n",
                peerAddr.c_str(), g_dialAttempts, MAX_DIAL_ATTEMPTS,
                (int)g_found->getAddressType());
  if (!clientConnectFound()) {
    Serial.printf("[battle] connect failed after %lu ms\n",
                  millis() - dialStartedAt);
    // A failed attempt can leave a pending GAP connect or a
    // half-open connection that instant-rejects the next dial
    // (Dec 14: 260 ms failure, then 0 ms, 0 ms). Cancel and
    // terminate so the retry starts from a clean stack.
    cancelPendingConnect();
    if (terminateGapConn(g_found)) delay(300);
  } else {
    wasConnected = true;
    ok = clientExchangeInfo();
    if (ok)
      Serial.printf("[battle] exchanged info with %s\n", g_peerId);
  }
  clientDisconnect();
  if (wasConnected) {
    // disconnect() is async: wait (bounded) for the host to
    // finish tearing the connection down before deleting the
    // client, or the next battle's connect() can be rejected
    // synchronously by a stack that still holds battle one's
    // connection (v3.4.9, see ClientCallbacks note).
    unsigned long waitStart = millis();
    while (!g_clientDisconnected && millis() - waitStart < 2000UL) {
      delay(10);
    }
    Serial.printf("[battle] disconnect settled in %lu ms (callback %s)\n",
                  millis() - waitStart,
                  g_clientDisconnected ? "seen" : "TIMED OUT");
    if (!g_clientDisconnected) {
      // client->disconnect() may not drop the whole radio link;
      // the library clears its connected flag only on the GAP
      // disconnect event (Dec 14 log). If the
      // link is still up, force it down at GAP level now, while
      // we still know the peer address - otherwise the persistent
      // client's stale flag rejects every later dial in 0 ms.
      Serial.println("[battle] forcing link down (GAP terminate)");
      // This build is NimBLE, not Bluedroid: find the GAP
      // connection by peer address and terminate it directly.
      terminateGapConn(g_found);
      unsigned long t0 = millis();
      while (!g_clientDisconnected && millis() - t0 < 2000UL)
        delay(10);
      Serial.printf("[battle] force-down %s after %lu ms\n",
                    g_clientDisconnected ? "settled" : "TIMED OUT",
                    millis() - t0);
    }
  }
  delay(300);  // settle gap; client itself is never deleted
  // Our own link is down. If the host echoed it through the
  // server callbacks (failure 4), do not let that flag outlive
  // the connection it described. A late onConnect arriving after
  // this is handled by the staleness expiry in loop() and the
  // clear at search start.
  g_peerConnected = false;
  delete g_found;
  g_found = nullptr;
  if (ok) {
    allStop();
    g_state = LINKED;
    if (g_moodHook) g_moodHook(MOOD_EXCITED);
    beginBattle(true);
  } else {
    strncpy(g_lastFailAddr, peerAddr.c_str(), sizeof(g_lastFailAddr) - 1);
    g_lastFailAddr[sizeof(g_lastFailAddr) - 1] = '\0';
    g_lastFailAt = millis();
    if (g_dialAttempts >= MAX_DIAL_ATTEMPTS) {
      // Give up this search early rather than hammering the radio
      // (v3.4.8). Grumpy beat, relay gets its radio back.
      Serial.println("[battle] dial attempt cap reached - giving up search");
      allStop();
      g_state = IDLE;
      g_failGrumpyUntil = millis() + FAIL_GRUMPY_MS;
      if (g_moodHook) g_moodHook(MOOD_GRUMPY);
    } else {
      Serial.println("[battle] exchange failed - back to searching");
      scanStart();
    }
  }
}

inline void loop() {
  unsigned long now = millis();

  // Failed-search grumpy beat: once it lapses, release the local
  // layer so she settles back to whatever she was doing before.
  if (g_failGrumpyUntil && (long)(now - g_failGrumpyUntil) >= 0) {
    g_failGrumpyUntil = 0;
    if (g_state == IDLE && g_restHook) g_restHook();
  }

  if (g_state == SEARCHING) {
    if (now - g_searchStartedAt > SEARCH_TIMEOUT_MS) {
      Serial.println("[battle] nobody found - grumpy, then rest");
      // Self-report (v3.4.7): service-ads=0 means the scanner
      // truly never reported a partner; service-ads>0 with
      // rejections means our own guards ate them, and the
      // counters say which guard. peerConnected=1 here is the
      // failure-4 wedge caught red-handed.
      Serial.printf("[battle] search diag: service-ads=%lu "
                    "rejected(state/found/cooldown)=%lu/%lu/%lu "
                    "peerConnected=%d scanRunning=%d "
                    "libScanning=%d found=%d connectPending=%d\n",
                    g_diagServiceAds, g_diagRejState, g_diagRejFound,
                    g_diagRejCooldown, (int)g_peerConnected,
                    (int)g_scanRunning,
                    (int)scanIsScanning(),
                    (int)(g_found != nullptr),
                    (int)g_connectPending);
      allStop();
      if (g_found) { delete g_found; g_found = nullptr; }
      g_connectPending = false;
      g_state = IDLE;
      g_failGrumpyUntil = now + FAIL_GRUMPY_MS;
      if (g_moodHook) g_moodHook(MOOD_GRUMPY);
      return;
    }
    // Responder path: a partner dialled us and left its info.
    // Key on the write itself, not on the peer having
    // disconnected (failure 4): if the disconnect event is the
    // one that gets lost, waiting for it wedges the encounter.
    // A short grace lets a well-behaved peer hang up first.
    if (g_peerInfoIn &&
        (!g_peerConnected || now - g_peerInfoAt > 2000UL)) {
      allStop();
      g_state = LINKED;
      if (g_moodHook) g_moodHook(MOOD_EXCITED);
      beginBattle(false);
      return;
    }
    if (g_peerConnected && !g_peerInfoIn) {
      if (now - g_peerConnectedAt > PEER_CONNECT_STALE_MS) {
        // Connected for 5 s with no info write: not a battle
        // partner. Before v3.4.7 this branch returned early
        // forever - scan stopped, watchdog unreachable, every
        // later search dead until reboot (failure 4).
        Serial.println("[battle] peer connection stale (no info "
                       "write in 5s) - resuming scan");
        g_peerConnected = false;
        scanStart();
      } else {
        // Someone may be mid-exchange with us; pause scanning
        // briefly while we find out.
        scanStop();
        return;
      }
    }
    if (g_found && !g_connectPending &&
        now - g_foundAt > SCAN_WATCHDOG_MS) {
      // A captured partner that loop() never acted on for 10 s
      // is stale state, not a partner. Drop it and look again
      // rather than rejecting every fresh advertisement.
      Serial.println("[battle] captured partner never dialled - "
                     "dropping it, resuming scan");
      delete g_found;
      g_found = nullptr;
      scanStart();
    }
    if (g_found && !g_connectPending) {
      // The lower MAC initiates. Both sides see both addresses, so
      // both compute the same roles.
#if OPENPET_BLE_CORE4
      String ours = BLE.getAddress().toString();
#else
      String ours = BLEDevice::getAddress().toString();
#endif
      String theirs = g_found->getAddress().toString();
      if (ours < theirs || g_missedTurn) {
        if (g_missedTurn && !(ours < theirs))
          Serial.println("[battle] coin flip: dialling despite "
                         "MAC order");
        g_missedTurn = false;  // spent, win or lose - re-flip later
        scanStop();
        g_connectPending = true;  // runConnect() in a moment
      } else {
        // We are the responder: stop scanning and wait to be
        // dialled, but not forever - the partner may have missed us.
        scanStop();
        delete g_found;
        g_found = nullptr;
        g_respondWaitAt = now;
      }
    }
    if (g_respondWaitAt && now - g_respondWaitAt > RESPOND_WAIT_MS &&
        !g_peerConnected) {
      g_respondWaitAt = 0;
      // Nobody dialled: the role rule may have disagreed (header
      // note, failure 5). Coin flip for the next sighting.
      g_missedTurn = (esp_random() & 1) != 0;
      Serial.printf("[battle] nobody dialled - coin flip: %s\n",
                    g_missedTurn ? "dial next sighting"
                                 : "wait again");
      scanStart();
    }
    // Scanner self-heal + watchdog (header note, failure 3):
    // searching, nobody found, nobody connected (that case
    // returned above), not waiting to be dialled - the scanner
    // should be running AND reporting. Three ways it can fail:
    //  - stopped outright (a peer that connected to our server
    //    and left without writing used to leave it stopped until
    //    the search timed out): restart it, rate-limited so a
    //    persistently failing start can't flood serial (v3.4.3).
    //  - stopped under us: our flag says running, the library's
    //    isScanning() says no (its async scan-complete event set
    //    m_stopped, after which results are discarded). Restart
    //    after a settle gap so the stop's completion event can't
    //    land after the start and re-wedge it.
    //  - running but wedged (controller state after a previous
    //    encounter): every SCAN_WATCHDOG_MS of fruitless search,
    //    stop/start to re-kick it, well inside the 45 s window.
    bool wantScan = !g_found && !g_connectPending && !g_respondWaitAt;
    if (wantScan && g_scanRestartAt &&
        (long)(now - g_scanRestartAt) >= 0) {
      g_scanRestartAt = 0;
      scanStart();
    } else if (wantScan && !g_scanRestartAt) {
      bool libScanning = scanIsScanning();
      if (!g_scanRunning && !libScanning) {
        static unsigned long lastHealAt = 0;
        if (now - lastHealAt >= 500) {
          lastHealAt = now;
          Serial.println("[battle] scan was stopped - restarting it");
          scanStart();
        }
      } else if (g_scanRunning && !libScanning) {
        Serial.println("[battle] scanner stopped under us - restarting it");
        g_scanRunning = false;
        g_scanRestartAt = now + SCAN_RESTART_GAP_MS;
      } else if (g_scanRunning &&
                 now - g_scanStartedAt >= SCAN_WATCHDOG_MS) {
        Serial.println("[battle] scan watchdog: no partner in 10s - "
                       "restarting scanner");
        scanStop();
        g_scanRestartAt = now + SCAN_RESTART_GAP_MS;
      }
    }
    if (g_connectPending) runConnect();
    return;
  }

  if (g_state == BATTLING) {
    unsigned long t = now - g_battleStartedAt;
    int phase = (t < 1200) ? 0 : (t < 2000) ? 1 : (t < 2800) ? 2 : 3;
    if (phase != g_phase) {
      g_phase = phase;
      drawPhase(phase);
    }
    if (t >= 6400) endBattle();
    return;
  }
}

}  // namespace Battle
