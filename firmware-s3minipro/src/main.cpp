// =====================================================================
//  Sera-vice firmware v3.5 - LOLIN S3 Mini Pro
//
//  v3.5.0 is the recore (Marcus, Dec 28, 2026): battles move OUT
//  of core into the first plugin (src/plugins/battles/), behind
//  the plugin contract in plugin_api.h and the registry in
//  src/plugins/plugins.h. Core is now exactly: display/moods,
//  buttons, buzzer, PetLink, authorize, postcards/text cards,
//  settings, pack push. OPENPET_PLUGIN_BATTLES=0 builds core
//  alone (no BLE at all) - see platformio.ini's nobattles env.
//  Behaviour with battles compiled in is unchanged from v3.4.30,
//  plus the Battles plugin registers its Stats page in Settings
//  (Marcus's Dec 11 requirement, landed with the extraction).
//
//  v3.4.29 adds the Settings submenu (settings.h + menu.h,
//  Marcus 2026-12-22): main menu is Battle! / Gallery / Settings /
//  Exit; Settings holds Brightness (LEDC PWM on the backlight,
//  25/50/75/100%, persisted), Mute (moved in, now persisted),
//  a read-only Wi-Fi status page (SSID / IP / MAC tail / relay),
//  and About (moved in from main). Back = up one level, Exit =
//  exit to the face, device-wide - gallery card options are now
//  Delete / Back / Exit too. Plugin entries get two homes
//  (main = do, settings = configure; Marcus 2026-12-21) via
//  Menu::addEntry / Menu::addSettingsEntry.
//
//  v3.4.27 adds the gallery (gallery.h, Marcus 2026-12-22): cards
//  auto-save to a ring store in the spare flash megabyte - postcards
//  deposit on arrival, plugins can deposit too (battle snapshots
//  next) - browsed from the main menu, Delete from any card behind
//  a YES|NO confirmation. v3.4.26 fixed postcard slot erase
//  alignment (shown=0 forever: slots sit +132 past a 4 KB boundary).
//
//  v3.4.24 adds the authorize primitive (authorize.h, Release 1
//  pillar #1): an HMAC-signed approval.request over PetLink
//  preempts the display, Left denies / Right approves, timeout
//  denies, and the signed answer returns to the agent. Base-app
//  plumbing the naming ceremony, battle queue, and approval-token
//  module stand on.
// ---------------------------------------------------------------------
//  A tiny desk-pet Sera: a face on the 128x128 TFT, a mood-colored
//  RGB LED, and an IMU so she reacts to being picked up, shaken and
//  flipped. Mood design lives in ../mood-chart.md; this file is the
//  engine that runs it.
//
//  v3.4.5 fixes USB CDC serial stalling the loop (Marcus's field
//  report, 2026-12-10): with the host port open but the monitor
//  closed, every Serial print busy-waited the framework's default
//  250 ms TX timeout - device very slow after flash/reboot until
//  the monitor was toggled, battle timing broken. setup() now
//  caps the TX timeout at 10 ms; see the comment there.
//
//  v3.4.4 adds an "About" menu entry (Marcus, 2026-12-10): the
//  splash text again - OpenPET / device name / version / panel /
//  IMU - as a page over the menu's dimmed face. It is the first
//  PAGE entry (menu.h drawPage): any button returns to the menu
//  list, the ~10 s idle timeout closes the menu from the page,
//  and battle/approval/dead preemption behaves exactly as it
//  does for the list, because a page is a sub-state of menu-open.
//
//  v3.4.2 rebrands the boot splash (Marcus, 2026-12-10): "OpenPET"
//  on top, the device name as subtitle (PetLink::displayName() -
//  explicit >device_name=, else derived from device_id, else
//  "OpenPET-mini"), version line under it. The splash used to say
//  SERA / sera-vice; the framework name leads now, the unit's own
//  name follows.
//
//  v3.4 adds the menu sub-system (menu.h, Marcus's design
//  2026-12-10): holding OK opens a small menu over a dimmed copy
//  of her face - left/right cycle, centre activates, ~10 s idle
//  closes it. Battle search moves INTO the menu as its first entry
//  ("Battle!", or "Stop search" while a search runs); the long
//  press no longer toggles the search directly - one gesture, one
//  meaning. Modules register entries with Menu::addEntry(); that
//  table is the seam the future plugin system plugs into.
//
//  v3.3 ties moods to real device events (Marcus's direction,
//  2026-12-07) and retires the test-cycle button tricks:
//   * Buttons no longer cycle moods - the moods are proven. A press
//     just lights a small green dot at the bottom of the screen
//     (left / centre / right, matching the button) as feedback, and
//     is still reported to the agent as a PetLink event.
//   * Holding OK starts a BLE battle search (battle.h): Thinking
//     face + a pulsing Bluetooth glyph while she looks, Excited +
//     solid green glyph while she talks to a partner, then the
//     battle sprite sequence from the pack's extra frames.
//   * Walking uses the pack's walk_1 / walk_2 frames when the pack
//     carries them; the drawn step-mark overlay stays as fallback.
//   * Postcards: the agent can push 1-8 one-off pictures over
//     PetLink; they display in the agent layer (still, two-frame
//     animation, or multipage - v3.5.7) exactly where a pushed
//     mood would sit. Multipage postcards ARE agent text cards
//     (Marcus ruling Dec 29): no separate text-card system; pure
//     text = black/null background + caption frame overlay.
//
//  v2 added theme packs (themepack.h): if a valid SRPK pack sits in
//  the "themepack" flash partition, its portraits replace the drawn
//  faces mood for mood; if not, the v1 primitive faces below are the
//  built-in fallback, unchanged. Packs upload over this same serial
//  port with a plain `cat pack.bin > /dev/ttyACM0` (see themepack.h).
//
//  v3 adds PetLink (petlink.h): Wi-Fi + a WebSocket client for the
//  home relay (../petlink-relay-design.md), so Sera can push a mood
//  from afar and hear about button presses, shakes, flips and
//  pickups. Wi-Fi credentials, the relay URL and the device key are
//  provisioned over this serial port at runtime ('>' lines, stored
//  in NVS) - never compiled in. Unprovisioned, she is exactly v2:
//  the mood engine is fully autonomous offline.
//
//  v3.2 layers the moods (Marcus's Dec 3 ruling): a pushed mood
//  lives in its own layer under the local one - a local interaction
//  outranks it only while the local mood lasts, then the display
//  returns to the push until its hold lapses. v3.2 also retunes the
//  IMU to daily levels (the v1 test cycle cried wolf at desk nudges)
//  and adds Walking: rhythmic steps at a human cadence, shown as
//  step marks under her face. Local-only, never pushable.
//
//  Still no IR battles (the board has an IR *transmitter* but no
//  receiver - that waits for a VS1838B on GPIO14, see board_pins.h)
//  and no sound (the board has no buzzer - jingles are data + a stub
//  player, see jingles.h).
//
//  Controls:
//    Left / OK / Right      press: green dot at the screen's bottom
//                           edge (left / centre / right) - feedback
//                           only, buttons no longer change her mood.
//                           The dot grows while the button is held
//                           (v3.5.5), so a hold visibly registers.
//    Right, HOLD ~0.9 s     while a postcard is showing: dismiss it
//                           early (v3.5.5). A blue arrow in the
//                           bottom-right corner (the Right button's
//                           corner) grows during the hold. The card
//                           stays in the Gallery; only the display
//                           hold ends. OK-hold still opens the menu -
//                           dismiss lives on Right precisely so the
//                           two holds never fight.
//    Multipage postcard     (v3.5.7): tap Right = next page (blue
//                           -> badge), tap Left = back a page, tap
//                           Left on page 1 = exit/dismiss. Hold
//                           Right still dismisses from any page.
//                           Page indicator (n/N) top-center.
//    OK button, HOLD ~1 s   open the menu (plugin entries, then
//                           Gallery / Settings / Exit; Settings holds
//                           Brightness / Mute / Wi-Fi / About /
//                           Back / Exit); left/right cycle,
//                           OK activates, ~10 s idle closes it
//    Shake her              -> Excited
//    Flip her face-down     -> Grumpy
//    Carry her around       -> Walking (pack walk frames, or step
//                           marks under her face)
//    Leave her alone ~10 min -> Sleepy; pick her up -> Happy
//    Serial (115200)        c/h/t/e/s/w/g/z pick a mood, ? = help
//                           '>' lines = PetLink provisioning (below)
// =====================================================================

#include <Arduino.h>
// 16 KB loop stack (default 8 KB): the WebSockets callback chain
// plus pack commit/verify overflowed 8 KB in v3.5.3 (Dec 29 crash).
// Buffers moved static too; this is belt-and-suspenders.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);
#include <Wire.h>
#include <TFT_eSPI.h>
#include <FastIMU.h>

#include "authorize.h"
#include "board_pins.h"
#include "faces.h"
#include "gallery.h"
#include "jingles.h"
#include "manifest.h"
#include "menu.h"
#include "petlink.h"
#include "plugins/plugins.h"
#include "settings.h"
#include "themepack.h"

// ---------------------------------------------------------------------
//  Tunables - the knobs Marcus will actually want to turn
// ---------------------------------------------------------------------
#define SLEEP_AFTER_MS 300000UL  // v3.4.13 (Marcus): actually idle 5 min -> Sleepy; agent-pushed sleep is the other path
#define FLIP_HOLD_MS 600UL       // face-down this long -> Grumpy
#define GRUMP_COOLDOWN_MS 8000UL
#define EXCITED_COOLDOWN_MS 4000UL
#define LED_BRIGHTNESS 0.35f     // global LED dimmer (the WS2812 is BRIGHT)

// ---------------------------------------------------------------------
//  Hardware objects
// ---------------------------------------------------------------------
TFT_eSPI tft = TFT_eSPI();
QMI8658 imu;
calData calib = {0};  // zeroed = uncalibrated; fine for tilt/shake tricks
AccelData accelData;
GyroData gyroData;
bool imuOk = false;

// ---------------------------------------------------------------------
//  Mood engine state
// ---------------------------------------------------------------------
Mood mood = MOOD_CONTENT;
bool moodSticky = true;            // sticky moods don't time out
unsigned long moodExpiresAt = 0;   // for transient moods
int animTick = 0;

// v3.2 mood layering (Marcus's ruling, Dec 3): a pushed (agent) mood
// lives in its OWN layer with its own expiry, underneath the local
// layer. A local interaction outranks the push only while the local
// mood lasts; when it lapses the display returns to the pushed mood
// until its hold expires, a new push replaces it, or a clear lands.
// (v3.1 cancelled the push on any local interaction.)
Mood agentMood = MOOD_CONTENT;
bool agentActive = false;          // a pushed mood is on file
bool agentSticky = false;          // pushed with hold 0 = until cleared
unsigned long agentExpiresAt = 0;
bool localInForce = false;         // the displayed mood is a local one

// v3.3: the agent layer holds either a mood or a POSTCARD (one-off
// pictures the agent pushed into the pack's postcard slots). A new
// push of either kind replaces whatever the layer held.
enum AgentKind : uint8_t { AGENT_MOOD, AGENT_POSTCARD };
AgentKind agentKind = AGENT_MOOD;
bool postcardActive = false;
char postcardCaption[48] = "";     // v3.5.6: overlay caption ("" = none)
int postcardFrames = 0;            // 1 = still, 2 = animation, N = pages
int postcardPhase = 0;             // animation phase (0/1)
unsigned long postcardNextFlipAt = 0;
const unsigned long POSTCARD_FLIP_MS = 600;
// v3.5.7 multipage postcards (Marcus ruling Dec 29: agent text
// cards = multipage postcards). Pages live in a PSRAM buffer owned
// here (max 8 pages = 256 KB), NOT in pack postcard slots - the
// slots hold only 2 frames, so page 1 also lands in slot 0 (menu
// background + gallery deposit keep working) and the rest page
// from RAM. Honest limits: pages are display-session only (a
// reboot or a new push drops them; Gallery keeps page 1 as the
// card), and no pack is required to show pages - the buffer draws
// directly. Per-page captions ride along.
bool postcardPages = false;
int postcardPage = 0;              // current page, 0-based
uint8_t postcardViewedMask = 0;    // pages actually looked at
uint8_t* postcardPageBuf = nullptr;  // frames * FRAME_BYTES, PSRAM
char postcardPageCaptions[PetLink::IMAGE_MAX_FRAMES][49] = {};
void freePostcardPages() {
  if (postcardPageBuf) { free(postcardPageBuf); postcardPageBuf = nullptr; }
  postcardPages = false;
  postcardPage = 0;
  postcardViewedMask = 0;
}
int postcardPagesViewed() {
  int n = 0;
  for (int i = 0; i < postcardFrames; i++)
    if (postcardViewedMask & (1u << i)) n++;
  return n;
}

// Button feedback dot (v3.3): which bottom spot is lit, and until
// when. -1 = no dot. The face redraw when it expires wipes it.
// Dead mood watchdog (v3.5.2, dead-mood-design.md): device-local
// truth, never agent-pushable. Relay presence events say whether
// the agent is in the room; absence escalates worried -> dead.
// Timings are build-pass constants, minutes not seconds: VM
// replacements and relay restarts must not kill her nightly.
// Escalation only runs while the relay link is up - no Wi-Fi /
// relay down is the link glyph's story, NOT a dead face (the
// agent may be fine; conflating them cries wolf every reboot).
const unsigned long AGENT_WORRIED_AFTER_MS = 5UL * 60UL * 1000UL;
const unsigned long AGENT_DEAD_AFTER_MS = 15UL * 60UL * 1000UL;
const unsigned long REVIVAL_MS = 4000UL;
enum AgentVital : uint8_t { VITAL_UNKNOWN, VITAL_ALIVE, VITAL_WORRIED,
                            VITAL_DEAD, VITAL_REVIVING };
AgentVital agentVital = VITAL_UNKNOWN;
bool agentPresent = false;
bool presenceKnown = false;
unsigned long agentAbsentSince = 0;  // millis, valid when absent
unsigned long revivalUntil = 0;
bool agentWorking = false;  // agent layer holds a "working" push

int dotPos = -1;
unsigned long dotUntil = 0;
unsigned long dotHoldStart = 0;  // v3.5.5: when the dot's press began
int dotRadiusDrawn = 0;          // last radius painted (grow-only redraws)

// v3.5.5 postcard hold-to-dismiss (Marcus Dec 29): while a postcard
// is on screen, holding Right ~0.9 s clears it early instead of
// waiting out the agent's hold timeout. Right, not OK: OK-hold is
// the menu gesture and stays the menu gesture even over a postcard
// (menu closes back onto the card). The blue arrow sits in the
// bottom-right corner - the Right button's corner - and grows
// during the hold, same language as the growing green dot.
const unsigned long POSTCARD_DISMISS_HOLD_MS = 900;
unsigned long dismissHoldStart = 0;  // 0 = Right not currently held
int dismissArrowDrawn = -1;          // last arrow size painted

// Walking state (v3.2, local-only): step cadence tracking lives in
// pollImu(); the overlay step phase is shared with drawWalkingOverlay.
bool walking = false;
int stepStreak = 0;
unsigned long lastStepAt = 0;
bool stepPhase = false;

unsigned long lastMotionAt = 0;    // last IMU/button/serial activity
bool g_debug = true;
const char* g_moodReason = "?";  // v3.4.15: who asked for this mood  // v3.4.14 (Marcus): serial 'd' toggles; configurator later
unsigned long lastGrumpAt = 0;
unsigned long lastExcitedAt = 0;

// LED behaviour per mood, from the chart: {r, g, b, mode, period ms}
// mode: 0 = steady, 1 = breathing (slow sine), 2 = pulse (snappier)
struct LedSpec { uint8_t r, g, b, mode; uint16_t periodMs; };
const LedSpec LED_FOR[MOOD_COUNT] = {
    {20, 180, 50, 1, 4000},    // Content:  slow breathing green
    {40, 255, 80, 2, 900},     // Happy:    warm green pulse
    {30, 80, 255, 1, 3000},    // Thinking: breathing blue
    {140, 255, 150, 2, 380},   // Excited:  quick bright pulse
    {0, 190, 170, 0, 0},       // Smug:     steady teal
    {255, 130, 15, 2, 1300},   // Worried:  soft orange pulse
    {255, 160, 0, 0, 0},       // Grumpy:   amber
    {15, 30, 140, 1, 5200},    // Sleepy:   dim blue slow pulse
};

// The jingle the chart assigns to entering each mood (nullptr = silent)
const char* jingleFor(Mood m) {
  switch (m) {
    case MOOD_HAPPY:   return Jingles::GREETING;
    case MOOD_EXCITED: return Jingles::EXCITED;
    case MOOD_SMUG:    return Jingles::SMUG;
    case MOOD_WORRIED: return Jingles::ALERT;
    case MOOD_GRUMPY:  return Jingles::DISAPPOINTED;
    case MOOD_SLEEPY:  return Jingles::LULLABY;
    default:           return nullptr;  // Content & Thinking are silent
  }
}

// ---------------------------------------------------------------------
//  Link status icon - a small Wi-Fi glyph on a dark badge in the
//  top-right corner, drawn over every face (see drawCurrentFace) and
//  repainted by loop() whenever the link state changes. Marcus's
//  color spec:
//    grey       link off (no Wi-Fi saved - local-only pet)
//    red        Wi-Fi on but not joined
//    orange     Wi-Fi joined, relay socket not authenticated
//    pale green fully linked - deliberately quiet; she lives like this
// ---------------------------------------------------------------------
void drawLinkIcon() {
  uint16_t col;
  switch (PetLink::linkStatus()) {
    case PetLink::LINK_ONLINE:    col = tft.color565(120, 230, 140); break;
    case PetLink::LINK_WIFI_ONLY: col = tft.color565(255, 150, 0);   break;
    case PetLink::LINK_WIFI_DOWN: col = tft.color565(255, 60, 50);   break;
    default:                      col = tft.color565(110, 110, 110); break;
  }
  const int bx = 128 - 20, by = 2;      // badge top-left corner
  tft.fillRoundRect(bx, by, 18, 15, 3, tft.color565(25, 25, 25));
  const int cx = bx + 9, cy = by + 11;  // the glyph's dot sits here
  Faces::arc(tft, cx, cy, 7, 228, 312, col, 1);
  Faces::arc(tft, cx, cy, 4, 228, 312, col, 1);
  tft.fillCircle(cx, cy, 1, col);
}

// Plugin status glyph (v3.3 as the Bluetooth badge; v3.5.0
// generalized) - a small badge in the top-left corner, opposite
// the link icon. Plugins::iconState() drives it:
//   working    blue, pulsing (badge redrawn by loop() on the beat)
//   linked     solid green while a plugin is actively engaged
//   idle       not drawn at all
void drawPluginIcon() {
  int st = Plugins::iconState();
  if (st == 0) return;
  const int bx = 2, by = 2;
  tft.fillRoundRect(bx, by, 18, 15, 3, tft.color565(25, 25, 25));
  bool glyphOff = (st == 1) && ((millis() / 500) % 2 == 1);
  if (glyphOff) return;  // pulse: badge alone on the off-beat
  uint16_t col = (st == 1) ? tft.color565(90, 160, 255)
                           : tft.color565(60, 230, 90);
  const int cx = bx + 8, top = by + 2, mid = by + 7, bot = by + 12;
  tft.drawLine(cx, top, cx, bot, col);
  tft.drawLine(cx, top, cx + 5, mid - 2, col);
  tft.drawLine(cx + 5, mid - 2, cx, mid, col);
  tft.drawLine(cx, mid, cx + 5, mid + 3, col);
  tft.drawLine(cx + 5, mid + 3, cx, bot, col);
}

// Is a postcard what the screen is actually showing right now?
// (Agent layer holds one, no local mood over it, vital faces and
// the screen-owning UIs not preempting.) Dismiss + arrow key off
// this, so a hold can never clear a card the user isn't looking at.
bool postcardShowing() {
  return agentKind == AGENT_POSTCARD && postcardActive && agentActive &&
         !localInForce && agentVital != VITAL_DEAD &&
         agentVital != VITAL_WORRIED && agentVital != VITAL_REVIVING &&
         !Menu::isOpen() && !Gallery::active() && !Authorize::active() &&
         !Plugins::displayActive();
}

// The button feedback dot, if one is currently lit (v3.3). v3.5.5:
// the dot grows while its button is held - radius 4 at press,
// +1 per 150 ms of hold, capped at 8 (reached ~0.6 s, before the
// ~1 s menu threshold, so OK-hold visibly approaches its trigger).
// loop() repaints only when the radius steps up; growth covers the
// previous circle, and the face redraw on expiry wipes the rest.
int buttonDotRadius() {
  unsigned long held = millis() - dotHoldStart;
  int r = 4 + (int)(held / 150);
  return r > 8 ? 8 : r;
}
void drawButtonDot() {
  if (dotPos < 0 || millis() >= dotUntil) return;
  // Over a postcard the Right corner belongs to the dismiss arrow;
  // a green dot growing underneath it would just be noise.
  if (dotPos == 2 && postcardShowing()) return;
  int x = (dotPos == 0) ? 12 : (dotPos == 1) ? 64 : 116;
  dotRadiusDrawn = buttonDotRadius();
  tft.fillCircle(x, 118, dotRadiusDrawn, tft.color565(40, 230, 90));
}

// v3.5.5: the postcard dismiss hint - a blue <- on a dark badge in
// the bottom-right corner. Idle size is a quiet hint; while Right
// is held it grows (size steps with hold time, full at the 0.9 s
// dismiss threshold) so the hold-to-dismiss progress is visible.
// The badge repaint erases the previous size.
void drawArrowBadge(int bx, bool pointRight, int size) {
  const int by = 128 - 18;  // badge top-left y
  tft.fillRoundRect(bx, by, 24, 16, 3, tft.color565(20, 25, 45));
  uint16_t col = tft.color565(80, 150, 255);
  const int cy = by + 8;
  const int tipX = pointRight ? bx + 19 + size / 2 : bx + 5 - size / 2;
  const int tailX = pointRight ? bx + 7 - size / 2 : bx + 17 + size / 2;
  const int head = 4 + size / 2;             // arrowhead half-height
  const int back = pointRight ? -head : head;
  const int thick = size >= 4 ? 2 : 1;       // shaft thickness
  for (int i = 0; i < thick; i++)
    tft.drawLine(tipX, cy + i - thick / 2, tailX, cy + i - thick / 2, col);
  tft.drawLine(tipX, cy, tipX + back, cy - head, col);
  tft.drawLine(tipX, cy, tipX + back, cy + head, col);
  if (size >= 3) {  // bold head once the hold is well underway
    int t2 = tipX + (pointRight ? -1 : 1);
    tft.drawLine(t2, cy, t2 + back, cy - head, col);
    tft.drawLine(t2, cy, t2 + back, cy + head, col);
  }
}
void drawDismissArrow() {
  if (!postcardShowing()) return;
  int size = 0;  // 0 = idle hint, 1..6 = growing during the hold
  if (dismissHoldStart) {
    size = 1 + (int)((millis() - dismissHoldStart) * 6 /
                     POSTCARD_DISMISS_HOLD_MS);
    if (size > 6) size = 6;
  }
  dismissArrowDrawn = size;
  // v3.5.7: multipage with pages ahead - Right is -> (tap = next
  // page; hold still dismisses, arrow grows either way). Last page
  // and single-page cards keep the v3.5.5 <- dismiss hint.
  bool morePages = postcardPages && postcardPage < postcardFrames - 1;
  drawArrowBadge(128 - 26, morePages, size);
  if (postcardPages) {
    // Left badge: <- back / exit (tap). Quiet, never grows - Left
    // has no hold action on a postcard.
    drawArrowBadge(2, false, 0);
    // Page indicator top-center, clear of both corner badges.
    char ind[8];
    snprintf(ind, sizeof(ind), "%d/%d", postcardPage + 1, postcardFrames);
    tft.fillRoundRect(128 / 2 - 16, 2, 32, 15, 3, tft.color565(20, 25, 45));
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(tft.color565(200, 220, 255));
    tft.drawString(ind, 128 / 2, 10, 1);
  }
}

// v3.5.6 postcard caption overlay (Marcus Dec 29): the caption
// lives ON the card, menu-style text inside a border frame with a
// transparent background - the art shows through around and behind
// the words. No fill; readability over arbitrary art comes from a
// dark text outline (offset copies) and a double border (dark
// outer, light inner), so it survives bright and dark images.
// Bottom-left box, width capped at 96 so the bottom-right corner
// stays clear for the dismiss arrow. v3.5.7 (Marcus hardware
// feedback on v3.5.6: text not totally clear over art): the box
// gets a semi-transparent light-grey fill - source pixels blended
// CAPTION_FILL_BLEND_PCT toward light grey - so words sit on a
// calm ground while the image still shows through. Font 2 wraps
// word-aware to <=3 lines; longer captions shrink to font 1
// (<=4 lines), same shrink language as menu labels. The Gallery
// viewer stays clean - Details still carries the caption there.
const int CAPTION_FILL_BLEND_PCT = 50;  // % toward light grey
void drawPostcardCaption(const uint8_t* srcFrame = nullptr) {
  // v3.5.7: multipage cards caption per page; still/animation use
  // the card caption. Caption box width leaves both bottom
  // corners clear on multipage (Left badge joins Right's).
  const char* cap = postcardPages ? postcardPageCaptions[postcardPage]
                                  : postcardCaption;
  if (!cap[0]) return;
  const int boxX = postcardPages ? 28 : 4;
  const int boxW = postcardPages ? 72 : 96, textW = boxW - 12;
  String lines[4];
  int nLines = 0, font = 2;
  for (int attempt = 0; attempt < 2; attempt++) {
    font = attempt == 0 ? 2 : 1;
    const int maxLines = attempt == 0 ? 3 : 4;
    nLines = 0;
    String rest = cap;
    bool fits = true;
    while (rest.length() > 0) {
      if (nLines >= maxLines) { fits = false; break; }
      if (tft.textWidth(rest, font) <= textW) {
        lines[nLines++] = rest;
        break;
      }
      int cut = rest.length();
      while (cut > 1 && tft.textWidth(rest.substring(0, cut), font) > textW)
        cut--;
      int sp = rest.lastIndexOf(' ', cut - 1);
      if (sp > 0) cut = sp;
      lines[nLines++] = rest.substring(0, cut);
      rest = rest.substring(cut);
      rest.trim();
    }
    if (fits) break;
    if (attempt == 1 && nLines == 4) {
      // Still overflowing at font 1: ellipsize the last line.
      String last = lines[3];
      while (last.length() > 1 &&
             tft.textWidth(last + "...", 1) > textW)
        last.remove(last.length() - 1);
      lines[3] = last + "...";
    }
  }
  const int lineH = font == 2 ? 15 : 11;
  const int boxH = nLines * lineH + 8;
  const int boxY = 128 - 4 - boxH;
  // Semi-transparent fill (v3.5.7): blend each source pixel inside
  // the box toward light grey. srcFrame is pack byte order (high
  // byte first). No source (shouldn't happen) = border only, the
  // v3.5.6 look.
  if (srcFrame) {
    const int grey = 205;
    for (int y = boxY + 2; y < boxY + boxH - 2; y++) {
      const uint8_t* row = srcFrame + (size_t)y * 128 * 2;
      for (int x = boxX + 2; x < boxX + boxW - 2; x++) {
        uint16_t px = (uint16_t)((row[2 * x] << 8) | row[2 * x + 1]);
        int r = ((px >> 11) & 0x1F) << 3;
        int g = ((px >> 5) & 0x3F) << 2;
        int b = (px & 0x1F) << 3;
        r += (grey - r) * CAPTION_FILL_BLEND_PCT / 100;
        g += (grey - g) * CAPTION_FILL_BLEND_PCT / 100;
        b += (grey - b) * CAPTION_FILL_BLEND_PCT / 100;
        tft.drawPixel(x, y, tft.color565(r, g, b));
      }
    }
  }
  // Border over the blended fill.
  tft.drawRoundRect(boxX, boxY, boxW, boxH, 4, tft.color565(10, 10, 12));
  tft.drawRoundRect(boxX + 1, boxY + 1, boxW - 2, boxH - 2, 3,
                    tft.color565(200, 205, 215));
  tft.setTextDatum(MC_DATUM);
  const uint16_t fg = tft.color565(240, 240, 240);  // menu fg
  const uint16_t outline = tft.color565(10, 10, 12);
  for (int i = 0; i < nLines; i++) {
    int cy = boxY + 4 + lineH / 2 + i * lineH;
    int cx = boxX + boxW / 2;
    tft.setTextColor(outline);  // single-arg = transparent bg
    tft.drawString(lines[i], cx - 1, cy, font);
    tft.drawString(lines[i], cx + 1, cy, font);
    tft.drawString(lines[i], cx, cy - 1, font);
    tft.drawString(lines[i], cx, cy + 1, font);
    tft.setTextColor(fg);
    tft.drawString(lines[i], cx, cy, font);
  }
}

// A valid theme pack wins over the drawn faces for normal display.
// Blinks and animation ticks are fallback-face business: a portrait
// is a finished picture, so while a pack is active we only redraw on
// mood changes (the loop's blink/tick blocks are pack-aware too).
// v3.3 display order: the battle script owns the screen while a
// battle runs; a walking pet with pack walk frames shows those;
// a postcard in the agent layer shows when no local mood is up.
void drawCurrentFace(bool blink = false) {
  if (Authorize::active()) return;  // approval prompt owns the screen
  if (Gallery::active()) return;  // gallery viewer owns the screen
  if (Menu::isOpen()) return;  // menu owns the screen (menu.h)
  // Dead mood outranks pushed moods, postcards, battles, local
  // reactions - it is a vital sign, not a mood. Pack without a
  // dead frame falls back to worried, never a wrong-slot face.
  if (agentVital == VITAL_DEAD) {
    bool drew = ThemePack::hasDeadFrame() &&
                ThemePack::drawExtraFrame(tft, ThemePack::EXTRA_DEAD);
    if (!drew && ThemePack::active())
      drew = ThemePack::drawFrame(tft, (uint8_t)MOOD_WORRIED);
    if (!drew) drawFace(tft, MOOD_WORRIED, false, animTick);
    drawLinkIcon(); drawPluginIcon(); drawButtonDot();
    return;
  }
  if (agentVital == VITAL_REVIVING) {
    if (!ThemePack::drawFrame(tft, (uint8_t)MOOD_EXCITED))
      drawFace(tft, MOOD_EXCITED, false, animTick);
    drawLinkIcon(); drawPluginIcon(); drawButtonDot();
    return;
  }
  if (agentVital == VITAL_WORRIED) {
    if (!ThemePack::drawFrame(tft, (uint8_t)MOOD_WORRIED))
      drawFace(tft, MOOD_WORRIED, blink, animTick);
    drawLinkIcon(); drawPluginIcon(); drawButtonDot();
    return;
  }
  if (Plugins::displayActive()) return;  // battle draws its own frames
  if (ThemePack::active() && walking && ThemePack::hasWalkFrames()) {
    uint8_t idx = stepPhase ? ThemePack::EXTRA_WALK_1 : ThemePack::EXTRA_WALK_0;
    if (ThemePack::drawExtraFrame(tft, idx)) {
      drawLinkIcon(); drawPluginIcon(); drawButtonDot();
      return;
    }
  }
  if (!localInForce && agentKind == AGENT_POSTCARD && postcardActive) {
    bool drew = false;
    if (postcardPages && postcardPageBuf) {
      // v3.5.7: pages draw straight from the PSRAM buffer (pack
      // byte order, same as drawExtraFrame's pushImage).
      tft.pushImage(0, 0, ThemePack::FRAME_W, ThemePack::FRAME_H,
                    (uint16_t*)(postcardPageBuf +
                                (size_t)postcardPage *
                                    ThemePack::FRAME_BYTES));
      drew = true;
    } else if (ThemePack::active()) {
      int slot = (postcardFrames == 2 && postcardPhase == 1) ? 1 : 0;
      drew = ThemePack::drawExtraFrame(
          tft, ThemePack::postcardFrameIndex(slot));
    }
    if (drew) {
      drawLinkIcon(); drawPluginIcon(); drawButtonDot();
      // Caption blend source: page buffer, or the slot frame just
      // drawn (still staged in ThemePack's PSRAM buffer).
      const uint8_t* capSrc = postcardPages && postcardPageBuf
          ? postcardPageBuf + (size_t)postcardPage * ThemePack::FRAME_BYTES
          : (const uint8_t*)ThemePack::lastFrameBuf();
      drawPostcardCaption(capSrc);  // v3.5.6/7 caption overlay
      drawDismissArrow();  // v3.5.5 hint / v3.5.7 page arrows (on top)
      return;
    }
    // slot unreadable: fall through to the mood portrait
  }
  if (ThemePack::active()) {
    if (blink) return;  // portraits are finished pictures; they don't blink
    // Working push: working art when the pack has it, else the
    // thinking portrait (mood already holds MOOD_THINKING).
    if (agentWorking && !localInForce && agentKind == AGENT_MOOD &&
        ThemePack::hasWorkingFrame() &&
        ThemePack::drawExtraFrame(tft, ThemePack::EXTRA_WORKING)) {
      drawLinkIcon(); drawPluginIcon(); drawButtonDot();
      return;
    }
    if (ThemePack::drawFrame(tft, (uint8_t)mood)) {
      drawLinkIcon(); drawPluginIcon(); drawButtonDot();
      return;
    }
    // active but unreadable: fall through to the built-in face
  }
  drawFace(tft, mood, blink, animTick);
  drawLinkIcon(); drawPluginIcon(); drawButtonDot();
}

// Which pack frame drawCurrentFace() would show right now, or -1
// when the built-in drawn face is up (no pack, or the pack frame
// unreadable). Mirrors drawCurrentFace's display order; the menu
// background below is its only caller.
int currentFrameIndex() {
  if (!ThemePack::active()) return -1;
  if (walking && ThemePack::hasWalkFrames())
    return stepPhase ? ThemePack::EXTRA_WALK_1 : ThemePack::EXTRA_WALK_0;
  if (!localInForce && agentKind == AGENT_POSTCARD && postcardActive) {
    // Multipage: menu background uses page 1's slot copy.
    int slot = (!postcardPages && postcardFrames == 2 &&
                postcardPhase == 1) ? 1 : 0;
    return ThemePack::postcardFrameIndex(slot);
  }
  return (uint8_t)mood;
}

// One pixel of the menu background: dimmed to ~45% and desaturated
// ~60% toward grey, so the face stays recognizable underneath the
// menu panel without competing with it. Input/output are TRUE
// RGB565 values; callers handle the byte order of wherever the
// pixels live (pack frames and sprite RAM both store high byte
// first - see themepack.h).
uint16_t dimPixel(uint16_t px) {
  int r = ((px >> 11) & 0x1F) << 3;
  int g = ((px >> 5) & 0x3F) << 2;
  int b = (px & 0x1F) << 3;
  int grey = (r * 77 + g * 150 + b * 29) >> 8;
  // ~60% toward grey, then ~45% brightness - multiply/shift only:
  // this runs per pixel (16k), and the divide form cost ~100k
  // hardware divisions per menu open (v3.4.3).
  r = (r + ((grey - r) * 154 >> 8)) * 115 >> 8;
  g = (g + ((grey - g) * 154 >> 8)) * 115 >> 8;
  b = (b + ((grey - b) * 154 >> 8)) * 115 >> 8;
  return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

// The menu's background (v3.4): the current face, dimmed, painted
// fullscreen under the menu panel. Rendered through a sprite so
// both face sources take the same path: a pack frame is read
// straight into sprite RAM (pack pixels are already in sprite
// byte order), the built-in face is drawn with primitives (which
// store into sprite RAM in that same order). The link/BT badges
// repaint bright on top - they are status, not scenery.
void drawMenuBackground() {
  static TFT_eSprite spr(&tft);
  static bool sprTried = false;
  if (!sprTried) {
    sprTried = true;
    spr.setColorDepth(16);
    spr.createSprite(128, 128);  // kept for the device's lifetime
  }
  if (!spr.created()) {  // out of RAM: plain dark backdrop
    tft.fillScreen(tft.color565(12, 12, 14));
    drawLinkIcon(); drawPluginIcon();
    return;
  }
  int frame = currentFrameIndex();
  if (frame < 0 ||
      !ThemePack::readFrame((uint8_t)frame, (uint16_t*)spr.getPointer())) {
    drawFace(spr, mood, false, animTick);
  }
  uint16_t* px = (uint16_t*)spr.getPointer();
  for (int i = 0; i < 128 * 128; i++) {
    uint16_t swapped = px[i];
    uint16_t truePx = (uint16_t)((swapped >> 8) | (swapped << 8));
    uint16_t dimmed = dimPixel(truePx);
    px[i] = (uint16_t)((dimmed >> 8) | (dimmed << 8));
  }
  spr.pushSprite(0, 0);
  drawLinkIcon(); drawPluginIcon();
}

Mood restMood();  // defined just below; enterMood's auto path needs it

// Step marks for Walking, drawn OVER whatever face is up (portrait
// packs included, like the link badge): two footprints at the bottom
// of the screen, alternating which one is raised, one swap per step.
// The full face redraw when walking stops wipes them.
void drawWalkingOverlay() {
  tft.fillRect(0, 110, 128, 18, TFT_BLACK);
  int leftY = stepPhase ? 114 : 120;
  int rightY = stepPhase ? 120 : 114;
  tft.fillEllipse(44, leftY, 7, 4, TFT_WHITE);
  tft.fillEllipse(84, rightY, 7, 4, TFT_WHITE);
}

// Put a mood on the display itself (jingle + redraw + log line).
void showMood(Mood m, bool sticky, unsigned long expiresAt) {
  bool changed = (m != mood);
  mood = m;
  moodSticky = sticky;
  moodExpiresAt = expiresAt;
  animTick = 0;
  const char* j = jingleFor(m);
  if (j && changed) playJingle(j);  // v3.4.11: no repeat jingle for same mood
  drawCurrentFace();
  if (walking && !ThemePack::hasWalkFrames() && !Menu::isOpen() &&
      !Gallery::active())
    drawWalkingOverlay();
  if (g_debug)
    Serial.printf("[t=%lums] [mood] %s%s idle=%lums via=%s\n", millis(),
                  moodName(m), moodSticky ? "" : " (transient)",
                  millis() - lastMotionAt, g_moodReason);
  else
    Serial.printf("[mood] %s%s\n", moodName(m), moodSticky ? "" : " (transient)");
}

// Enter a mood. holdMs = 0 means "sticky" (stays until something else
// happens). Local entries (buttons, IMU, serial - the default) take
// the display now and hold it until they lapse. Agent entries
// (SRC_AGENT, from petlinkMoodSet) file into the agent layer and
// reach the display only when no local mood is in force.
enum MoodSource { SRC_LOCAL, SRC_AGENT };
void enterMood(Mood m, unsigned long holdMs, MoodSource src = SRC_LOCAL) {
  unsigned long now = millis();
  if (src == SRC_AGENT) {
    g_moodReason = "agent-push";
    if (m != MOOD_SLEEPY) {
      lastMotionAt = now;  // a push is activity (v3.4.13, Marcus)
      // ...and it bumps her out of local sleep: a pushed face
      // should never sit filed under a local Sleepy.
      if (mood == MOOD_SLEEPY && localInForce) localInForce = false;
    }
    agentMood = m;
    agentKind = AGENT_MOOD;      // a mood push replaces any postcard
    postcardActive = false;
    agentActive = true;
    agentSticky = (holdMs == 0);
    agentExpiresAt = now + holdMs;
    if (!localInForce) {
      showMood(m, agentSticky, agentExpiresAt);
    } else {
      Serial.printf("[mood] push %s filed under local %s\n",
                    moodName(m), moodName(mood));
    }
    return;
  }
  if (m == MOOD_CONTENT && holdMs == 0) {
    // "Back to auto" (ring wrap / serial 'c'): release the local
    // layer - a still-held agent mood resurfaces, else she rests.
    localInForce = false;
    if (agentActive) { showMood(agentMood, agentSticky, agentExpiresAt); return; }
    showMood(restMood(), true, 0);
    return;
  }
  localInForce = true;
  showMood(m, holdMs == 0, now + holdMs);
}

// The displayed local mood has lapsed: hand the display back to the
// agent layer if a push is still held, else settle at rest.
void releaseLocal() {
  g_moodReason = "release-local";
  localInForce = false;
  unsigned long now = millis();
  if (agentActive && (agentSticky || now < agentExpiresAt)) {
    showMood(agentMood, agentSticky, agentExpiresAt);
  } else {
    agentActive = false;
    showMood(restMood(), true, 0);
  }
}

// Where she settles when a transient mood lapses: asleep if she's been
// ignored long enough, Content otherwise.
Mood restMood() {
  // v3.4.13: sleep only on real idleness, and never over a held
  // agent mood - if Sera pushed a face, that face is the rest state.
  if (agentActive) return agentMood;
  long idle = (long)(millis() - lastMotionAt);
  return (idle > (long)SLEEP_AFTER_MS) ? MOOD_SLEEPY : MOOD_CONTENT;
}

// ---------------------------------------------------------------------
//  PetLink glue (v3) - the relay's hands on the mood engine.
//  v3.2: a pushed mood files into the agent layer (enterMood with
//  SRC_AGENT) instead of seizing the display - it shows now if no
//  local mood is in force, and resurfaces when the local mood
//  lapses. mood.clear empties the agent layer; the display only
//  changes if the push was what was showing. The ack and the
//  heartbeat report the mood actually on her face. Physical
//  interactions are also reported to the agent as events
//  (petlink.h sendEvent).
// ---------------------------------------------------------------------
Mood petlinkCurrentMood() { return mood; }

// Presence events from the relay (v3.5.2). Online after dead =
// revival gasp; offline starts the absence clock (escalation in
// pollAgentVital, loop()). Presence is relay-originated only.
void petlinkPresence(bool online) {
  presenceKnown = true;
  if (online) {
    bool wasDead = (agentVital == VITAL_DEAD);
    agentPresent = true;
    agentAbsentSince = 0;
    if (wasDead) {
      agentVital = VITAL_REVIVING;
      revivalUntil = millis() + REVIVAL_MS;
      playJingle(Jingles::REVIVE);  // mute-aware
      Serial.println("[vital] agent returned - REVIVING");
    } else {
      agentVital = VITAL_ALIVE;
      Serial.println("[vital] agent present");
    }
    drawCurrentFace();
  } else {
    if (agentPresent || agentVital == VITAL_UNKNOWN)
      agentAbsentSince = millis();
    agentPresent = false;
    if (agentVital != VITAL_DEAD) agentVital = VITAL_ALIVE;  // grace
    Serial.println("[vital] agent absent - grace clock running");
  }
}

// Watchdog escalation, called every loop(). Only escalates while
// the relay link is authenticated: if Wi-Fi/relay drops, the
// absence clock pauses in effect (state holds, no new death) and
// the link glyph tells that story instead.
void pollAgentVital() {
  unsigned long now = millis();
  if (agentVital == VITAL_REVIVING && now >= revivalUntil) {
    agentVital = VITAL_ALIVE;
    drawCurrentFace();
  }
  // Heartbeat fields (petlink.h): state + seconds absent.
  PetLink::g_agentState =
      agentVital == VITAL_DEAD ? "dead" :
      agentVital == VITAL_WORRIED ? "worried" :
      presenceKnown ? "alive" : "unknown";
  PetLink::g_agentAbsentS =
      (presenceKnown && !agentPresent && agentAbsentSince)
          ? (long)((now - agentAbsentSince) / 1000UL) : -1;
  if (agentPresent || !presenceKnown) return;
  if (PetLink::linkStatus() != PetLink::LINK_ONLINE) return;
  unsigned long absent = now - agentAbsentSince;
  if (agentVital != VITAL_DEAD && absent >= AGENT_DEAD_AFTER_MS) {
    agentVital = VITAL_DEAD;
    if (Menu::isOpen()) Menu::preempt();
    Gallery::preempt();
    playJingle(Jingles::DEAD);  // "bumm bumm", once, mute-aware
    Serial.printf("[vital] agent absent %lus - DEAD\n", absent / 1000UL);
    drawCurrentFace();
  } else if (agentVital == VITAL_ALIVE &&
             absent >= AGENT_WORRIED_AFTER_MS) {
    agentVital = VITAL_WORRIED;
    Serial.printf("[vital] agent absent %lus - worried\n", absent / 1000UL);
    drawCurrentFace();
  }
}

Mood petlinkMoodSet(Mood m, unsigned long holdMs, const char* id) {
  (void)id;
  freePostcardPages();  // a mood push replaces any postcard
  agentWorking = PetLink::g_lastPushWorking;
  enterMood(m, holdMs, SRC_AGENT);
  if (agentWorking && !localInForce) drawCurrentFace();
  return mood;
}

Mood petlinkMoodClear(const char* id) {
  (void)id;
  freePostcardPages();
  agentActive = false;
  agentKind = AGENT_MOOD;
  agentWorking = false;
  postcardActive = false;
  if (!localInForce) showMood(restMood(), true, 0);
  return mood;
}

// Agent-pushed settings (v3.5.3, Marcus Dec 25: newest wins, no
// locks). Applies through settings.h so persistence + menu state
// stay one truth; ack reports the applied state.
bool petlinkSettings(bool hasMute, bool mute, bool hasBrightness,
                     int brightness, bool& muteOut,
                     int& brightnessOut) {
  if (hasMute) Settings::setMuted(mute);
  if (hasBrightness) Settings::setBrightnessPct(brightness);
  muteOut = Settings::muted();
  brightnessOut = Settings::brightnessPct();
  return hasMute || hasBrightness;
}

// A verified postcard from the agent (petlink.h did the chunking,
// byte-count and hash checks): file it in the agent layer, where
// it displays exactly like a pushed mood - now if nothing local
// is up, or when the local mood lapses - until its hold expires.
// Still/animation frames land in the pack's postcard slots as
// before. Multipage (v3.5.7) pages copy into a PSRAM buffer here
// (petlink.h frees its receive buffer after the handler returns);
// page 1 also writes slot 0 when slots exist, for the menu
// background and Gallery card. Gallery deposits page 1 only -
// pages beyond it are a display session, not an archive.
bool petlinkImage(const char* id, int frames, bool pages,
                  const uint8_t* data, size_t len, unsigned long holdMs,
                  const char* caption, const char (*captions)[49],
                  const char* jingle, bool* displayedOut) {
  if (displayedOut) *displayedOut = false;
  (void)id;
  if (ThemePack::receiving()) return false;  // mid pack-upload: not now
  freePostcardPages();  // new push replaces the old card, pages incl.
  if (pages) {
    postcardPageBuf = (uint8_t*)ps_malloc(len);
    if (!postcardPageBuf) postcardPageBuf = (uint8_t*)malloc(len);
    if (!postcardPageBuf) {
      Serial.println("[postcard] page buffer OOM - rejected");
      return false;
    }
    memcpy(postcardPageBuf, data, len);
    for (int i = 0; i < PetLink::IMAGE_MAX_FRAMES; i++) {
      strncpy(postcardPageCaptions[i], captions ? captions[i] : "",
              sizeof(postcardPageCaptions[i]) - 1);
      postcardPageCaptions[i][sizeof(postcardPageCaptions[i]) - 1] = '\0';
    }
    postcardPages = true;
    postcardPage = 0;
    postcardViewedMask = 1;  // page 1 is what lands on screen
    // Best-effort slot copy; pages display from RAM regardless.
    if (ThemePack::postcardSlots() >= 1)
      ThemePack::writePostcardFrame(0, data);
  } else {
    if (ThemePack::postcardSlots() < 2) {
      Serial.println("[postcard] pack has no postcard slots - rejected");
      return false;
    }
    if (!ThemePack::writePostcardFrame(0, data)) return false;
    if (frames == 2 &&
        !ThemePack::writePostcardFrame(1, data + ThemePack::FRAME_BYTES))
      return false;
  }
  agentKind = AGENT_POSTCARD;
  agentWorking = false;
  postcardActive = true;
  // Overlay caption: only a real agent caption, never the gallery
  // "Postcard" fallback label.
  strncpy(postcardCaption, caption ? caption : "",
          sizeof(postcardCaption) - 1);
  postcardCaption[sizeof(postcardCaption) - 1] = '\0';
  postcardFrames = frames;
  postcardPhase = 0;
  postcardNextFlipAt = millis() + POSTCARD_FLIP_MS;
  agentActive = true;
  agentSticky = (holdMs == 0);
  agentExpiresAt = millis() + holdMs;
  if (!localInForce) {
    moodSticky = true;  // the postcard has its own expiry (see loop)
    drawCurrentFace();
    // v3.5.3 ack honesty: displayed = on screen now, not merely
    // filed under a local mood / menu / gallery / dead face.
    if (displayedOut)
      *displayedOut = !Menu::isOpen() && !Gallery::active() &&
                      !Authorize::active() &&
                      agentVital != VITAL_DEAD &&
                      agentVital != VITAL_WORRIED;
  }
  Serial.printf("[postcard] %d %s filed in the agent layer, "
                "hold %lu ms\n", frames, pages ? "page(s)" : "frame(s)",
                holdMs);
  // Gallery auto-save (v3.4.27): frame 0 becomes a card. Failure is
  // logged inside deposit() and never un-shows the postcard.
  Gallery::deposit(data, "postcard",
                   (caption && caption[0]) ? caption : "Postcard",
                   PetLink::epochNow(),
                   (uint8_t)(pages ? 1 : frames),  // gallery = page 1
                   (jingle && jingle[0]) ? jingle : nullptr);
  // Postcard jingle (v3.4.28, Marcus): the agent may attach an
  // RTTTL tune that plays as the card lands. Only on success -
  // a rejected postcard stays silent. playJingle() itself honors
  // the menu Mute toggle, same as the mood jingles.
  if (jingle && jingle[0]) playJingle(jingle);
  return true;
}

// ---------------------------------------------------------------------
//  Authorize glue (v3.4.24) - Release 1 pillar #1. petlink.h carries
//  the bytes, authorize.h owns state/crypto/UI; this glue is the
//  preemption policy: verify first (invalid MAC = silent drop, no
//  prompt - a leaked agent key alone cannot phish a press), a
//  battle in progress outranks a prompt (signed "busy"), the menu
//  is preempted, and mood/postcard draws stand down via the
//  Authorize::active() guard in drawCurrentFace(). Restore simply
//  repaints the current face - mood layering was never touched, so
//  whatever was underneath resumes exactly as it was.
// ---------------------------------------------------------------------
void noteActivity();  // defined with the button code below
void authorizeRestoreHook() { drawCurrentFace(); }
void authorizeChirpHook() { playJingle(Jingles::ALERT); }
const char* authorizeSecretHook() {
  return PetLink::g_cfg.approvalSecret.c_str();
}
void authorizeAnswerHook(const char* id, const char* verdict,
                         const char* macHex) {
  PetLink::sendApprovalAnswer(id, verdict, macHex);
}

void petlinkApproval(const char* id, const char* prompt, const char* cls,
                     unsigned long timeoutS, const char* macHex) {
  if (!Authorize::secretProvisioned()) {
    Serial.println("[authorize] request dropped: no approval_secret "
                   "provisioned (fail closed)");
    return;
  }
  if (!Authorize::verifyRequest(id, prompt, cls, timeoutS, macHex)) {
    Serial.println("[authorize] request dropped: bad HMAC");
    return;  // silent: an attacker learns nothing
  }
  if (Authorize::active() || Plugins::displayActive()) {
    Serial.println("[authorize] busy - answering busy, agent queues");
    Authorize::sendSignedAnswer(id, "busy");
    return;
  }
  if (Menu::isOpen()) Menu::preempt();
  Gallery::preempt();
  noteActivity();  // a prompt is activity; don't sleep under it
  Authorize::begin(id, prompt, cls, timeoutS);
}

// Local serial authorize test (v3.4.25): the configurator's
// provisioning ceremony - generate, upload, then automatically
// prove the uploaded secret with a local prompt, no relay. The
// nonce is the configurator's challenge; the signed verdict over
// serial is the proof of key possession. Physical serial is the
// gate (that access could reprovision the secret anyway); the
// prompt still needs a human press, and a battle outranks it
// exactly as it outranks a relay request.
bool validTestNonce(const char* nonce) {
  size_t n = nonce ? strlen(nonce) : 0;
  if (n < 16 || n > Authorize::MAX_ID_LEN) return false;
  for (size_t i = 0; i < n; i++) {
    char c = nonce[i];
    bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
               (c >= 'A' && c <= 'F');
    if (!hex) return false;
  }
  return true;
}

void serialApprovalTest(const char* nonce) {
  if (!validTestNonce(nonce)) {
    Serial.println("[authorize-test] error reason=bad-nonce");
    return;
  }
  if (!Authorize::secretProvisioned()) {
    Serial.printf("[authorize-test] error id=%s reason=no-secret\n",
                  nonce);
    return;
  }
  if (Authorize::active() || Plugins::displayActive()) {
    Authorize::sendLocalTestError(nonce, "busy");
    return;
  }
  if (Menu::isOpen()) Menu::preempt();
  Gallery::preempt();
  noteActivity();
  Authorize::beginLocalTest(nonce, 60);
}

void serialApprovalTestCancel(const char* nonce) {
  if (!Authorize::cancelLocalTest(nonce ? nonce : ""))
    Serial.printf("[authorize-test] error id=%s reason=no-test\n",
                  nonce ? nonce : "");
}

// ---------------------------------------------------------------------
//  Plugin services (v3.5.0) - core's hands, offered to plugins
//  through the PluginApi::Services table (plugin_api.h). These
//  were the battle hooks before the recore; they are generic now
//  and battles consume them like any future plugin will.
// ---------------------------------------------------------------------
void pluginMoodHook(Mood m) { enterMood(m, 0); }        // sticky local
void pluginRestHook() { enterMood(MOOD_CONTENT, 0); }   // back to auto
void pluginDrawHook(uint8_t frameIndex) {
  ThemePack::drawExtraFrame(tft, frameIndex);
  drawLinkIcon();
  drawPluginIcon();
}
bool pluginBattleFramesHook() { return ThemePack::hasBattleFrames(); }
void pluginEventHook(const char* event, const char* detail) {
  PetLink::sendEvent(event, detail);
}
// Plugin relay namespace (v3.5.1): petlink.h validated the
// envelope; core dispatch routes to the one matching plugin.
void pluginRelayHook(const char* pluginId, bool isSet,
                     const char* dataJson, bool& ok, char* dataOut,
                     size_t dataCap, char* errorOut, size_t errorCap) {
  PluginApi::RelayReply reply;
  Plugins::dispatchRelay(pluginId, isSet, dataJson, reply);
  ok = reply.ok;
  strncpy(dataOut, reply.data, dataCap - 1);
  dataOut[dataCap - 1] = '\0';
  strncpy(errorOut, reply.error, errorCap - 1);
  errorOut[errorCap - 1] = '\0';
}

// ---------------------------------------------------------------------
//  Buttons - simple polled debounce (LOLIN's example uses interrupts;
//  polling is easier to follow and plenty fast for a desk pet)
// ---------------------------------------------------------------------
struct Button {
  uint8_t pin;
  bool lastRead = HIGH;
  bool stable = HIGH;
  unsigned long changedAt = 0;
  unsigned long pressedAt = 0;  // when the current press went stable
  bool poll() {  // returns true once per press
    bool now = digitalRead(pin);
    if (now != lastRead) { lastRead = now; changedAt = millis(); }
    if (now != stable && millis() - changedAt > 25) {
      stable = now;
      if (stable == LOW) pressedAt = millis();
      return stable == LOW;  // buttons are active LOW
    }
    return false;
  }
  bool heldFor(unsigned long ms) const {  // still down after ms?
    return stable == LOW && millis() - pressedAt >= ms;
  }
};
Button btnLeft{BTN_LEFT_PIN}, btnOk{BTN_OK_PIN}, btnRight{BTN_RIGHT_PIN};

void noteActivity() { lastMotionAt = millis(); }

// v3.3: buttons are feedback + telemetry, not mood controls (the
// mood-cycling ring and the left-button greet are retired - the
// moods are proven, and real causes drive them now). A press lights
// the green dot under the matching screen edge, reports the press
// to the agent, and counts as activity. A press while she's asleep
// still wakes her - to Content, neutrally, via the auto path.
void onButtonPress(const char* which, int dot) {
  PetLink::sendEvent("button", which);
  noteActivity();
  if (mood == MOOD_SLEEPY) enterMood(MOOD_CONTENT, 0);
  dotPos = dot;
  dotHoldStart = millis();
  dotUntil = millis() + 900;
  drawButtonDot();
}

// ---------------------------------------------------------------------
//  Serial commands - handy for testing faces from a desk chair
// ---------------------------------------------------------------------
void printHelp() {
  Serial.printf("OpenPET v%s commands (one letter ALONE on its own "
                "line, then Enter): c=Content h=Happy t=Thinking "
                "e=Excited s=Smug w=Worried g=Grumpy z=Sleepy i=IMU dump ?=help\n",
                PetLink::FW_VERSION);
  Serial.println("Buttons: press = green dot feedback (grows while held); "
                 "HOLD OK ~1 s = menu (plugin entries + Gallery/Settings/"
                 "Exit; left/right cycle, OK activates, idle ~10 s closes); "
                 "postcard showing: HOLD Right ~0.9 s = dismiss it early "
                 "(card stays in Gallery); multipage: tap Right/Left = "
                 "next/back page, tap Left on page 1 = exit.");
  Serial.println("Theme pack: send an SRPK .pack.bin file over this port "
                 "(e.g. cat pack.bin > /dev/ttyACM0) to install it.");
  Serial.println("PetLink provisioning (one per line, values stored in NVS, "
                 "passwords/keys never echoed back):");
  Serial.println("  >wifi_add=<ssid>  then  >wifi_pass=<password>   (repeat to save more networks)");
  Serial.println("  >relay_url=wss://<host>/petlink   >device_id=<id>   >device_key=<key>");
  Serial.println("  >device_name=<name>   (splash subtitle; empty clears back to derived)");
  Serial.println("  >approval_secret=<s>  authorize HMAC secret (never echoed; empty clears)");
  Serial.println("  >config={\"ssid\":..,\"pass\":..,\"relay_url\":..,\"device_id\":..,\"device_key\":..,\"device_name\":..}");
  Serial.println("      one-line setup for a PC configurator (any subset of fields)");
  Serial.println("  >approval_test=<nonce>   local authorize test prompt (signed verdict on serial)");
  Serial.println("  >reboot   restart her (config kept)      >link_status   show link config/state");
  Serial.println("  >link_reset   forget Wi-Fi + relay config");
}

void onSerialCommand(char c) {
  g_moodReason = "serial";
  noteActivity();
  switch (c) {
    case 'c':
      // v3.4.12 (Marcus): configurator Content showed Smug -
      // enterMood(CONTENT,0) is the "back to auto" path, which
      // resurfaces a held agent mood (the smug greet). Serial
      // Content means Content: force it locally, sticky.
      localInForce = true;
      showMood(MOOD_CONTENT, true, 0);
      break;
    case 'h': enterMood(MOOD_HAPPY, 3500); break;
    case 't': enterMood(MOOD_THINKING, 5000); break;
    case 'e': enterMood(MOOD_EXCITED, 3000); break;
    case 's': enterMood(MOOD_SMUG, 4000); break;
    case 'w': enterMood(MOOD_WORRIED, 6000); break;
    case 'g': enterMood(MOOD_GRUMPY, 4000); break;
    case 'z': enterMood(MOOD_SLEEPY, 0); break;
    case 'i':
      Serial.printf("[imu] a=(%.2f, %.2f, %.2f) g=(%.1f, %.1f, %.1f) ok=%d\n",
                    accelData.accelX, accelData.accelY, accelData.accelZ,
                    gyroData.gyroX, gyroData.gyroY, gyroData.gyroZ, imuOk);
      break;
    case 'd':
      g_debug = !g_debug;
      Serial.printf("[debug] %s (t=%lums)\n", g_debug ? "on" : "off", millis());
      break;
    case '?': printHelp(); break;
    default: break;
  }
}

// Byte-level entry point the theme-pack stream watcher hands every
// non-pack byte to (see themepack.h).
//
// v3.4.30 (Marcus, Dec 22, in-laws field test): a command letter
// only counts when it arrives ALONE on its line. The old per-byte
// dispatch meant any stray text on the port was read as feelings -
// ModemManager probing the new ttyACM with AT commands (AT+CGMI,
// AT+CSQ, ...) fired Worried/Smug/Excited/Thinking jingles and
// toggled debug before giving up. Now bytes accumulate into a
// line; at end-of-line, a line of exactly one character dispatches
// it (case-folded), anything longer is ignored whole. The
// configurator's mood buttons send letter + newline (updated with
// this change; letter+newline also worked on old firmware, where
// the newline was a no-op), and typing a letter + Enter in a
// terminal works the same. A bare letter with no newline waits -
// it is not a line yet. SRPK magic bytes never reach here (the
// watcher holds/consumes them); a broken magic match replays its
// prefix through here, where it simply lengthens the line, so
// "SRx" can't fire either - while "S" + Enter replays 'S' then the
// newline and fires Smug, as typed.
void serialCommandByte(uint8_t b) {
  static int lineLen = 0;    // non-newline bytes on the current line
  static char pending = 0;   // the line's sole byte, while lineLen == 1
  if (b == '\n' || b == '\r') {
    if (lineLen == 1) {
      char c = pending;
      if (c >= 'A' && c <= 'Z') c += 32;  // accept capitals too
      onSerialCommand(c);
    }
    lineLen = 0;
    pending = 0;
    return;
  }
  lineLen++;
  if (lineLen == 1) pending = (char)b;
  // lineLen > 1: a sentence, not a command - swallowed whole.
}

// ---------------------------------------------------------------------
//  Serial reader (v3): three consumers share one byte stream.
//   1. '>' provisioning lines (petlink.h) - intercepted HERE, at the
//      start of a line, and buffered to end-of-line. Their bytes are
//      never fed to the other two consumers, so a Wi-Fi password
//      containing mood letters (or even "SRPK") can neither change
//      her mood nor trigger a pack upload.
//   2. SRPK theme-pack uploads (themepack.h) - while a pack is
//      streaming (ThemePack::receiving()) every byte goes straight
//      to the watcher, '>' and newlines included: pack payloads are
//      binary and are never mistaken for provisioning.
//   3. Everything else goes through the theme-pack watcher,
//      landing in serialCommandByte() above, which since v3.4.30
//      only dispatches a letter that was alone on its line (see
//      there - ModemManager AT probes must not emote).
//  A pack upload begins with the SRPK magic at a line start; its
//  first byte is 'S', never '>', so the two never collide.
// ---------------------------------------------------------------------
void pollSerial() {
  static bool provMode = false;
  static char provBuf[513];  // room for a full >config={...} JSON line
  static size_t provLen = 0;
  static bool atLineStart = true;

  while (Serial.available()) {
    int rb = Serial.read();
    if (rb < 0) break;
    uint8_t b = (uint8_t)rb;

    if (ThemePack::receiving()) {  // mid-pack: raw bytes, no exceptions
      ThemePack::feedSerial(b, serialCommandByte);
      atLineStart = false;
      continue;
    }

    if (provMode) {
      if (b == '\n' || b == '\r') {
        provBuf[provLen] = '\0';
        if (provLen > 0) PetLink::handleProvisionLine(provBuf);
        provMode = false;
        provLen = 0;
        atLineStart = true;
      } else if (b == 0x08 || b == 0x7F) {  // backspace / DEL
        if (provLen > 0) provLen--;
      } else if (provLen < sizeof(provBuf) - 1) {
        provBuf[provLen++] = (char)b;
      }  // else: over-long line, extra bytes dropped
      continue;
    }

    if (atLineStart && b == '>') {
      provMode = true;
      provLen = 0;
      atLineStart = false;
      continue;
    }

    ThemePack::feedSerial(b, serialCommandByte);
    atLineStart = (b == '\n' || b == '\r');
  }
}

// ---------------------------------------------------------------------
//  IMU triggers: shake -> Excited, face-down -> Grumpy,
//  stillness -> Sleepy, motion after sleep -> Happy.
//  Axis note (from LOLIN's factory IMU demo on this board): face-up on
//  a desk reads accel Z ~= -1 g, so face-DOWN reads Z ~= +1 g.
// ---------------------------------------------------------------------
float prevAx = 0, prevAy = 0, prevAz = -1;
int shakeHits = 0;
unsigned long lastShakeAt = 0;
unsigned long firstShakeHitAt = 0;
unsigned long motionSince = 0;  // v3.2.1: start of the current sustained-motion run
unsigned long flipStartAt = 0;

void pollImu() {
  if (!imuOk) return;
  imu.update();
  imu.getAccel(&accelData);
  imu.getGyro(&gyroData);
  float ax = accelData.accelX, ay = accelData.accelY, az = accelData.accelZ;
  unsigned long now = millis();

  float mag = sqrtf(ax * ax + ay * ay + az * az);
  float gyroMag = sqrtf(gyroData.gyroX * gyroData.gyroX +
                        gyroData.gyroY * gyroData.gyroY +
                        gyroData.gyroZ * gyroData.gyroZ);
  float jerk = sqrtf((ax - prevAx) * (ax - prevAx) + (ay - prevAy) * (ay - prevAy) +
                     (az - prevAz) * (az - prevAz));
  prevAx = ax; prevAy = ay; prevAz = az;

  // --- walking: steps are rhythmic jerk pulses at a human cadence,
  // counted on their own track so a carried pet doesn't read as a
  // shake, and desk bumps (no cadence) never accumulate. Enter after
  // ~5 in-cadence steps, leave after 2.5 s without one. ---
  if (jerk > 0.35f && now - lastStepAt > 260) {
    unsigned long interval = (lastStepAt == 0) ? 0 : now - lastStepAt;
    if (interval >= 280 && interval <= 950) stepStreak++;
    else stepStreak = 1;
    lastStepAt = now;
    stepPhase = !stepPhase;
    noteActivity();
    if (walking) {
      // Pack walk art replaces the portrait per step; packs without
      // walk frames keep the drawn step-mark overlay.
      if (ThemePack::hasWalkFrames()) drawCurrentFace();
      else if (!Menu::isOpen() && !Gallery::active()) drawWalkingOverlay();
    }
    if (mood == MOOD_SLEEPY && stepStreak >= 2) {  // carried off mid-nap
      PetLink::sendEvent("pickup", "motion");
      enterMood(MOOD_HAPPY, 3000);
      return;
    }
  }
  if (!walking && stepStreak >= 5) {
    walking = true;
    Serial.println("[imu] walking");
    if (ThemePack::hasWalkFrames()) drawCurrentFace();
    else if (!Menu::isOpen() && !Gallery::active()) drawWalkingOverlay();
  }
  if (walking && now - lastStepAt > 2500) {
    walking = false;
    stepStreak = 0;
    Serial.println("[imu] walking stopped");
    drawCurrentFace();  // wipe the step marks
  }

  // --- motion = activity (and her alarm clock while Sleepy) ---
  // v3.2 daily levels were 0.25 g / 50 dps; v3.2.1 raises the gate
  // to 0.35 g / 70 dps and, more importantly, WAKING her takes the
  // motion sustained ~0.5 s: one lively sample is a desk bump, half
  // a second of it is a hand picking her up. Any motion still counts
  // as activity for the sleep timer either way.
  // v3.4.11 (Marcus): 0.35 g / 70 dps was too deaf - she fell
  // asleep while being gently moved. Gentler gate for activity/wake.
  bool motionNow = (fabsf(mag - 1.0f) > 0.15f || gyroMag > 30.0f || jerk > 0.12f);
  if (motionNow) {
    noteActivity();
    if (motionSince == 0) motionSince = now;
    if (mood == MOOD_SLEEPY && now - motionSince >= 500) {
      PetLink::sendEvent("pickup", "motion");
      motionSince = 0;
      enterMood(MOOD_HAPPY, 3000);
      return;
    }
  } else {
    motionSince = 0;
  }

  // --- shake: sharp jerks that must also SPAN a minimum window, so
  // one jolt's ringing can't fake it. v3.2.1: 1.0 g, 6 hits spanning
  // >= 350 ms inside a 2 s window (v3.2 was 0.8 g; handling her in
  // one hand still tripped it). ---
  if (!walking && jerk > 1.0f) {
    if (shakeHits == 0) firstShakeHitAt = now;
    shakeHits++;
    lastShakeAt = now;
  }
  if (now - lastShakeAt > 2000) shakeHits = 0;
  if (shakeHits >= 6 && now - firstShakeHitAt >= 350 &&
      now - lastExcitedAt > EXCITED_COOLDOWN_MS) {
    shakeHits = 0;
    lastExcitedAt = now;
    PetLink::sendEvent("shake", "imu");
    enterMood(MOOD_EXCITED, 3000);
    return;
  }

  // --- flipped face-down, and left there a moment ---
  if (az > 0.55f) {
    if (flipStartAt == 0) flipStartAt = now;
    if (now - flipStartAt > FLIP_HOLD_MS && now - lastGrumpAt > GRUMP_COOLDOWN_MS &&
        mood != MOOD_GRUMPY) {
      lastGrumpAt = now;
      PetLink::sendEvent("flip", "face-down");
      enterMood(MOOD_GRUMPY, 4000);
    }
  } else if (az < 0.3f) {
    flipStartAt = 0;
  }
}

// ---------------------------------------------------------------------
//  RGB LED - per-mood color with breathing / pulse envelopes
// ---------------------------------------------------------------------
void updateLed() {
  if (agentVital == VITAL_DEAD) {  // dim red, barely breathing
    float env = 0.25f + 0.25f * (0.5f - 0.5f * cosf(6.2832f * (millis() % 6000) / 6000));
    neopixelWrite(RGB_LED_PIN, (uint8_t)(120 * LED_BRIGHTNESS * env), 0, 0);
    return;
  }
  const LedSpec& s = LED_FOR[mood];
  float env = 1.0f;
  if (s.mode == 1) {  // breathing
    env = 0.3f + 0.7f * (0.5f - 0.5f * cosf(6.2832f * (millis() % s.periodMs) / s.periodMs));
  } else if (s.mode == 2) {  // pulse
    float ph = 0.5f - 0.5f * cosf(6.2832f * (millis() % s.periodMs) / s.periodMs);
    env = ph * ph;
  }
  float k = LED_BRIGHTNESS * env;
  neopixelWrite(RGB_LED_PIN, (uint8_t)(s.r * k), (uint8_t)(s.g * k), (uint8_t)(s.b * k));
}

// ---------------------------------------------------------------------
//  Boot splash
// ---------------------------------------------------------------------
void splash() {
  // v3.4.2: framework name on top, this unit's name as subtitle,
  // version under it. Config is loaded before splash() in setup()
  // so displayName() can derive from the provisioned device_id.
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString("OpenPET", 64, 34, 4);
  tft.setTextColor(tft.color565(140, 200, 255), TFT_BLACK);
  tft.drawString(PetLink::displayName(), 64, 58, 2);
  char ver[16];
  snprintf(ver, sizeof(ver), "v%s", PetLink::FW_VERSION);
  tft.drawString(ver, 64, 74, 2);
#ifdef SERA_PANEL_GC9A01
  tft.drawString("panel: GC9A01", 64, 88, 2);
#elif defined(SERA_PANEL_ST7789)
  tft.drawString("panel: ST7789", 64, 88, 2);
#endif
  tft.drawString(imuOk ? "IMU ok" : "IMU missing!", 64, 104, 2);
  // LED sweep, same trick as LOLIN's factory demo
  const uint8_t sweep[3][3] = {{60, 0, 0}, {0, 60, 0}, {0, 0, 60}};
  for (auto& c : sweep) { neopixelWrite(RGB_LED_PIN, c[0], c[1], c[2]); delay(160); }
  neopixelWrite(RGB_LED_PIN, 0, 0, 0);
  delay(900);
}

// The About page (v3.4.4, Marcus's spec; Settings > About since
// v3.4.29): the splash text again, over the menu's dimmed
// character. Menu core repaints the dimmed background, then calls
// this to draw the card - same dark panel language as the menu
// list, same content and colours as the boot splash above (keep
// the two in sync). Any button returns to the settings list; that
// routing lives in loop(), the page mechanics in menu.h, and the
// registration in settings.h.
void drawAboutPage(TFT_eSPI& t) {
  const int panelW = 118, panelH = 110;
  const int panelX = (128 - panelW) / 2, panelY = (128 - panelH) / 2;
  const uint16_t panelBg = t.color565(18, 18, 22);
  t.fillRoundRect(panelX, panelY, panelW, panelH, 6, panelBg);
  t.drawRoundRect(panelX, panelY, panelW, panelH, 6,
                  t.color565(80, 80, 92));
  t.setTextDatum(MC_DATUM);
  // Title at splash size when it fits the card, else shrink -
  // same rule the menu list applies to over-wide labels.
  int titleFont = (t.textWidth("OpenPET", 4) <= panelW - 12) ? 4 : 2;
  t.setTextColor(TFT_WHITE, panelBg);
  t.drawString("OpenPET", 64, panelY + 20, titleFont);
  t.setTextColor(t.color565(140, 200, 255), panelBg);
  String name = PetLink::displayName();
  int nameFont = (t.textWidth(name, 2) <= panelW - 12) ? 2 : 1;
  t.drawString(name, 64, panelY + 42, nameFont);
  char ver[16];
  snprintf(ver, sizeof(ver), "v%s", PetLink::FW_VERSION);
  t.drawString(ver, 64, panelY + 58, 2);
#ifdef SERA_PANEL_GC9A01
  t.drawString("panel: GC9A01", 64, panelY + 74, 2);
#elif defined(SERA_PANEL_ST7789)
  t.drawString("panel: ST7789", 64, panelY + 74, 2);
#endif
  t.drawString(imuOk ? "IMU ok" : "IMU missing!", 64, panelY + 90, 2);
}

// ---------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  // USB CDC must never stall the loop (v3.4.5). Arduino-ESP32's
  // USBCDC::write() busy-waits up to tx_timeout_ms (default 250 ms)
  // PER PRINT when the host has the port open (DTR asserted) but
  // isn't draining it - exactly the state after a flash or reboot
  // with the serial monitor closed. Every event print (boot banner,
  // mood, menu, battle steps) then cost a quarter-second of loop
  // starvation: device felt very slow until the monitor was
  // toggled, and battle timing broke. 10 ms bounds any single
  // print's stall to noise while still letting a live monitor /
  // the configurator drain bursts (link_status, help) intact.
  Serial.setTxTimeoutMs(10);

  // RGB LED power gate first, or the LED ignores us completely
  pinMode(RGB_PWR_PIN, OUTPUT);
  digitalWrite(RGB_PWR_PIN, HIGH);
  pinMode(RGB_LED_PIN, OUTPUT);

  pinMode(BTN_LEFT_PIN, INPUT_PULLUP);
  pinMode(BTN_OK_PIN, INPUT_PULLUP);
  pinMode(BTN_RIGHT_PIN, INPUT_PULLUP);

  // I2C exactly as LOLIN's example brings it up: SDA 12, SCL 11, 400 kHz
  Wire.setPins(I2C_SDA_PIN, I2C_SCL_PIN);
  Wire.begin();
  Wire.setClock(400000);

  tft.init();
  tft.setRotation(0);

  // Settings (v3.4.29): restore brightness + mute from NVS and
  // take the backlight pin over from TFT_eSPI's on/off drive with
  // LEDC PWM - before splash(), so the splash shows at the saved
  // brightness (see settings.h).
  Settings::init();

  // Theme pack check: a valid SRPK pack in its partition takes over
  // the faces; anything else and the built-in faces run (see
  // themepack.h). Needs nothing but the flash, so it goes first.
  ThemePack::init();
  Gallery::init(tft, []() { drawCurrentFace(); });

  int err = imu.init(calib, IMU_I2C_ADDR);
  imuOk = (err == 0);
  if (imuOk) {
    imu.update();
    imu.getAccel(&accelData);
    prevAx = accelData.accelX; prevAy = accelData.accelY; prevAz = accelData.accelZ;
  }

  PetLink::loadConfig();  // splash subtitle derives from device_id
  splash();
  lastMotionAt = millis();
  enterMood(MOOD_CONTENT, 0);

  // PetLink (v3): register the mood-engine glue, then load the saved
  // config and arm the link state machine. loop() drives it from
  // here; with nothing provisioned it never touches Wi-Fi and she
  // behaves exactly as v2.
  PetLink::setMoodProvider(petlinkCurrentMood);
  PetLink::onMoodSet(petlinkMoodSet);
  PetLink::onMoodClear(petlinkMoodClear);
  PetLink::onImage(petlinkImage);
  PetLink::onApproval(petlinkApproval);
  PetLink::onApprovalTest(serialApprovalTest);
  PetLink::onApprovalTestCancel(serialApprovalTestCancel);
  PetLink::onPluginRelay(pluginRelayHook);  // v3.5.1 namespace
  PetLink::onPresence(petlinkPresence);    // v3.5.2 dead mood
  PetLink::onSettings(petlinkSettings);    // v3.5.3 settings.set
  Authorize::init(tft, authorizeRestoreHook, authorizeChirpHook,
                  authorizeSecretHook, authorizeAnswerHook);
  PetLink::setPackName(ThemePack::active() ? ThemePack::name() : "");
  PetLink::init();

  // Plugins (v3.5.0): core offers its services; each compiled-in
  // plugin registers its menu entries (Battles: Battle! on main,
  // Stats in settings). Menu::init first - registration needs it.
  // Plugin order is registry order, so Battle! stays first.
  // Menu tails stay core-owned (Settings/Exit, Back/Exit).
  Menu::init(tft, drawMenuBackground, []() { drawCurrentFace(); });
  PluginApi::Services pluginServices = {
      PetLink::g_cfg.deviceId.length()
          ? PetLink::g_cfg.deviceId.c_str()
          : "openpet",
      pluginMoodHook, pluginRestHook, pluginDrawHook,
      pluginBattleFramesHook, pluginEventHook};
  Plugins::setupAll(pluginServices);
  // Gallery (v3.4.27): main-menu material (Marcus) - opens the card
  // viewer; the menu closes first (activate() mechanics), then the
  // viewer takes the screen.
  Menu::addEntry("Gallery", []() { Gallery::open(); });
  // Settings built-ins (v3.4.29): Brightness / Mute / Wi-Fi /
  // About, registered by settings.h (About's painter is above).
  // Main list now reads Battle! / Gallery / Settings / Exit.
  Settings::registerEntries(drawAboutPage);

  Serial.printf("OpenPET v%s booted (%s).\n", PetLink::FW_VERSION,
                PetLink::displayName().c_str());
  // Embedded build manifest (v3.5.1): same string the
  // configurator reads out of the .bin before flashing.
  Serial.printf("[manifest] %s\n", Manifest::text());
#ifdef SERA_PANEL_GC9A01
  Serial.println("Panel build: GC9A01");
#elif defined(SERA_PANEL_ST7789)
  Serial.println("Panel build: ST7789");
#endif
  Serial.println(imuOk ? "IMU: QMI8658C ok" : "IMU: NOT FOUND - motion triggers disabled");
  printHelp();
}

// ---------------------------------------------------------------------
void loop() {
  unsigned long now = millis();
  jingleUpdate();  // v3.4.18: non-blocking beeper scheduler

  // --- inputs. Outside the menu (v3.3 behaviour, unchanged):
  // presses are feedback + PetLink events. HOLD OK ~1 s opens the
  // menu (v3.4) - the press-down itself already fired its dot and
  // event, exactly as it did when the hold toggled battle search.
  // Inside the menu, presses are navigation only: no events, no
  // dots. The battle script outranks the menu - if a partner is
  // found while it is open, it preempts (see menu.h).
  bool pressL = btnLeft.poll();
  bool pressOk = btnOk.poll();
  bool pressR = btnRight.poll();
  static bool okLongFired = false;
  if (Authorize::active()) {
    // Prompt up: Left denies, Right approves, OK is a no-op.
    // No PetLink button events - the signed answer is the record,
    // a bare button event must never read as an approval.
    if (pressL || pressR) {
      noteActivity();
      Authorize::onButton(pressL, pressR);
    }
  } else if (Gallery::active()) {
    // Viewer up: Left/Right browse, OK options/confirm. Navigation
    // only, like the menu - no PetLink events, no dots. Hold OK
    // ~1 s closes (below); 30 s idle closes (Gallery::loop).
    if (pressL || pressOk || pressR) {
      noteActivity();
      Gallery::onButton(pressL, pressOk, pressR);
      if (pressOk) okLongFired = false;  // hold-to-close stays armed
    }
  } else if (Menu::pageOpen()) {
    // A menu page is up (About / Wi-Fi / Brightness): read-only
    // pages take any button as Back; Brightness claims Left/Right
    // to step and declines OK (menu.h onPageButton). Still
    // navigation, not input - no PetLink events, no dots.
    if (pressL || pressOk || pressR) {
      noteActivity();
      Menu::onPageButton(pressL, pressOk, pressR);
      okLongFired = true;  // a held OK here must not reopen on close
    }
  } else if (Menu::isOpen()) {
    if (pressL) { noteActivity(); Menu::move(-1); }
    if (pressR) { noteActivity(); Menu::move(+1); }
    if (pressOk) {
      noteActivity();
      Menu::activate();
      okLongFired = true;  // held OK must not reopen it on close
    }
  } else {
    if (pressL) onButtonPress("left", 0);
    if (pressOk) onButtonPress("ok", 1);
    if (pressR) onButtonPress("right", 2);
  }
  if (btnOk.stable == HIGH) okLongFired = false;
  if (!okLongFired && Gallery::active() && btnOk.heldFor(1000)) {
    okLongFired = true;
    noteActivity();
    Gallery::close();
  }
  if (!okLongFired && !Menu::isOpen() && !Gallery::active() &&
      btnOk.heldFor(1000) &&
      !Plugins::displayActive() && !Authorize::active()) {
    okLongFired = true;
    noteActivity();
    Menu::open();
  }
  // v3.5.5 growing dot: while the dot's button stays held, keep the
  // dot alive (it lingers 500 ms after release, then the expiry
  // redraw below wipes it) and repaint when the radius steps up.
  // Screen-owning UIs (menu/gallery/authorize) never get dots.
  if (dotPos >= 0 && !Menu::isOpen() && !Gallery::active() &&
      !Authorize::active()) {
    Button& held = (dotPos == 0) ? btnLeft : (dotPos == 1) ? btnOk : btnRight;
    if (held.stable == LOW) {
      dotUntil = now + 500;
      if (buttonDotRadius() != dotRadiusDrawn) drawButtonDot();
    }
  }

  // v3.5.5 postcard hold-to-dismiss: Right held ~0.9 s while a
  // postcard is showing clears the display hold early. Conflict
  // resolution, explicit: OK-hold = menu ALWAYS (even over a
  // postcard; closing the menu returns to the card), Right-hold =
  // dismiss ONLY while a postcard shows (otherwise Right is plain
  // feedback), and in menu/gallery/authorize Right keeps its
  // navigation/approve meaning - postcardShowing() is false there.
  // Buttons still never revive the dead face: postcardShowing()
  // is false while VITAL_DEAD/WORRIED, so no dismiss can fire.
  // The Gallery card deposited on arrival is untouched; the ack
  // already sent (shown/displayed) stays honest - dismissal is a
  // local display event, reported as a plain PetLink event.
  // v3.5.7 multipage taps: a tap is a press released well before
  // the 0.9 s hold threshold. Tap Right = next page, tap Left =
  // back a page (page 1: exit/dismiss). Hold Right = dismiss from
  // any page, unchanged from v3.5.5 - so one button, two verbs,
  // separated by time, and the arrow grows to show which is armed.
  // Single-page cards: taps do nothing (dismiss is hold-only, as
  // before). Center stays menu throughout.
  static bool prevLeftDown = false, prevRightDown = false;
  static unsigned long leftDownAt = 0, rightDownAt = 0;
  bool leftDown = btnLeft.stable == LOW, rightDown = btnRight.stable == LOW;
  if (postcardShowing() && postcardPages) {
    if (rightDown && !prevRightDown) rightDownAt = now;
    if (leftDown && !prevLeftDown) leftDownAt = now;
    if (!rightDown && prevRightDown && rightDownAt &&
        now - rightDownAt < 400 &&
        postcardPage < postcardFrames - 1) {
      postcardPage++;
      postcardViewedMask |= (uint8_t)(1u << postcardPage);
      noteActivity();
      Serial.printf("[postcard] page %d/%d\n", postcardPage + 1,
                    postcardFrames);
      drawCurrentFace();
    }
    if (!leftDown && prevLeftDown && leftDownAt &&
        now - leftDownAt < 400) {
      noteActivity();
      if (postcardPage > 0) {
        postcardPage--;
        Serial.printf("[postcard] page %d/%d\n", postcardPage + 1,
                      postcardFrames);
        drawCurrentFace();
      } else {
        // Left on page 1 = exit (Marcus: back/exit on Left).
        char detail[32];
        snprintf(detail, sizeof(detail), "dismissed pages=%d/%d",
                 postcardPagesViewed(), postcardFrames);
        agentActive = false;
        postcardActive = false;
        agentKind = AGENT_MOOD;
        PetLink::sendEvent("postcard", detail);
        Serial.println("[postcard] exited by Left tap (card kept in Gallery)");
        freePostcardPages();
        g_moodReason = "postcard-dismiss";
        showMood(restMood(), true, 0);
      }
    }
    if (!rightDown) rightDownAt = 0;
    if (!leftDown) leftDownAt = 0;
  }
  prevLeftDown = leftDown;
  prevRightDown = rightDown;
  if (postcardShowing() && btnRight.stable == LOW) {
    if (!dismissHoldStart) dismissHoldStart = now;
    if (now - dismissHoldStart >= POSTCARD_DISMISS_HOLD_MS) {
      dismissHoldStart = 0;
      dismissArrowDrawn = -1;
      char detail[32];
      if (postcardPages)
        snprintf(detail, sizeof(detail), "dismissed pages=%d/%d",
                 postcardPagesViewed(), postcardFrames);
      else
        snprintf(detail, sizeof(detail), "dismissed");
      agentActive = false;
      postcardActive = false;
      agentKind = AGENT_MOOD;
      noteActivity();
      PetLink::sendEvent("postcard", detail);
      Serial.println("[postcard] dismissed by Right-hold (card kept in Gallery)");
      freePostcardPages();
      g_moodReason = "postcard-dismiss";
      showMood(restMood(), true, 0);
    } else {
      // Repaint the arrow only when its size step changes.
      int size = 1 + (int)((now - dismissHoldStart) * 6 /
                           POSTCARD_DISMISS_HOLD_MS);
      if (size > 6) size = 6;
      if (size != dismissArrowDrawn) drawDismissArrow();
    }
  } else if (dismissHoldStart) {
    // Released early (or card left the screen): arrow back to hint.
    dismissHoldStart = 0;
    if (postcardShowing()) drawDismissArrow();
    else dismissArrowDrawn = -1;
  }

  Authorize::loop();  // countdown + timeout=deny
  Plugins::loop();
  if (Menu::isOpen() && Plugins::displayActive()) Menu::preempt();
  if (Gallery::active() && Plugins::displayActive()) Gallery::preempt();
  Menu::loop();  // idle timeout
  Gallery::loop();  // idle timeout

  // Button dot expiry: the face redraw wipes it.
  if (dotPos >= 0 && now >= dotUntil) {
    dotPos = -1;
    drawCurrentFace();
  }

  // Plugin glyph: repaint on its pulse beat while working, and
  // whenever the plugin state changes (face draws repaint it too).
  static int lastPluginIcon = 0;
  static unsigned long lastPluginBeat = 0;
  int pluginIcon = Plugins::iconState();
  if (pluginIcon != lastPluginIcon || (pluginIcon == 1 && now - lastPluginBeat >= 250)) {
    lastPluginIcon = pluginIcon;
    lastPluginBeat = now;
    if (Menu::isOpen() || Gallery::active()) {
      // The menu background repainted the badge bright on open;
      // don't pulse over the panel. Close repaints everything.
    } else if (pluginIcon == 0) drawCurrentFace();  // badge gone: wipe it
    else drawPluginIcon();
  }
  // Serial: '>' provisioning lines, SRPK pack uploads and single-
  // letter commands share the port - see pollSerial() for the rules.
  pollSerial();
  ThemePack::pollTimeouts();
  if (ThemePack::takeInstalledEvent()) {
    PetLink::setPackName(ThemePack::name());  // keep hello/heartbeat honest
    drawCurrentFace();  // new pack: show her face
  }
  if (ThemePack::takeFrameUpdatedEvent()) {
    drawCurrentFace();  // v3.5.3: single frame replaced (incl. dead)
  }

  // PetLink link state machine (Wi-Fi + relay socket + heartbeats).
  // Incoming mood.set / mood.clear land in the petlink* handlers
  // above via callbacks fired from inside the WebSocket loop.
  PetLink::loop();
  pollAgentVital();  // dead-mood watchdog escalation

  // Link icon: repaint just the badge when the link state changes
  // (face draws repaint it too - see drawCurrentFace).
  static PetLink::LinkStatus lastLinkStatus = PetLink::LINK_OFF;
  PetLink::LinkStatus ls = PetLink::linkStatus();
  if (ls != lastLinkStatus) {
    lastLinkStatus = ls;
    if (!Menu::isOpen() && !Gallery::active()) drawLinkIcon();
  }

  // --- IMU at ~16 Hz (paused while a pack streams in: draining the
  // serial buffer promptly matters more than motion for a few seconds)
  static unsigned long lastImuAt = 0;
  if (now - lastImuAt > 60 && !ThemePack::receiving()) { lastImuAt = now; pollImu(); }

  // --- postcard display (v3.3): two-frame postcards animate while
  // they hold the display, and the postcard's own expiry settles
  // her at rest (the mood-expiry block below is stood down while a
  // postcard is up - petlinkImage() pinned moodSticky for this). ---
  bool postcardUp = agentKind == AGENT_POSTCARD && postcardActive &&
                    agentActive && !localInForce;
  if (postcardUp && !postcardPages && postcardFrames == 2 &&
      now >= postcardNextFlipAt) {
    postcardPhase ^= 1;
    postcardNextFlipAt = now + POSTCARD_FLIP_MS;
    drawCurrentFace();
  }
  if (postcardUp && !agentSticky && now >= agentExpiresAt) {
    agentActive = false;
    postcardActive = false;
    freePostcardPages();
    showMood(restMood(), true, 0);
  }

  // --- mood expiry, layered (v3.2): a lapsed local mood hands the
  // display back to a still-held push; a lapsed push on the display
  // settles at rest; a push expiring UNDER a local mood just drops
  // off the file. ---
  if (!postcardUp && !moodSticky && now >= moodExpiresAt) {
    if (mood == MOOD_THINKING) playJingle(Jingles::DONE);  // chart: Done chirp on completion
    if (localInForce) {
      releaseLocal();
    } else {
      agentActive = false;
      showMood(restMood(), true, 0);
    }
  }
  if (agentActive && !agentSticky && localInForce && now >= agentExpiresAt) {
    agentActive = false;
    postcardActive = false;
    Serial.println("[mood] push lapsed under local mood");
  }

  // --- long stillness -> Sleepy (checked last; motion resets it).
  // Applies whenever she isn't mid-local-transient: a held push and
  // a sticky local mood both give way to sleep. ---
  // v3.4.13 (Marcus): local sleep ONLY on 5 min real idleness -
  // never over a held agent mood, never mid-battle/menu. Agent
  // sleep arrives as a push and needs no help from here.
  // BUG FOUND Dec 11 (v3.4.16): `now` is captured at loop start,
  // but pollImu() later in the same iteration stamps lastMotionAt
  // with a FRESH millis() - a few ms in loop-now's future. Unsigned
  // now-lastMotionAt underflows to ~49 days > threshold, so MOTION
  // ITSELF triggered sleep (Marcus: "sensitivity set backwards").
  // Fix: signed difference, clamped at zero.
  long idleMs = (long)(millis() - lastMotionAt);
  if (idleMs < 0) idleMs = 0;
  if (mood != MOOD_SLEEPY && !agentActive &&
      agentVital != VITAL_DEAD && agentVital != VITAL_WORRIED &&
      !(localInForce && !moodSticky) &&
      !Plugins::busy() && !Menu::isOpen() &&
      !Gallery::active() && !Authorize::active() &&
      idleMs > (long)SLEEP_AFTER_MS) {
    g_moodReason = "idle-sleep";
    if (g_debug)
      Serial.printf("[debug] idle-sleep fired: now=%lu lastMotion=%lu diff=%lu thresh=%lu\n",
                    now, lastMotionAt, (unsigned long)idleMs,
                    (unsigned long)SLEEP_AFTER_MS);
    enterMood(MOOD_SLEEPY, 0);
  }

  // --- animation: blinks for open-eyed moods, ticks for Sleepy/Excited.
  // Both belong to the drawn faces; with a theme pack active the
  // portrait is static and neither applies (mood changes redraw).
  static unsigned long nextBlinkAt = 2500;
  static bool blinking = false;
  static unsigned long blinkEndAt = 0;
  static unsigned long lastAnimAt = 0;
  bool packOn = ThemePack::active();
  bool openEyed = !packOn && (mood == MOOD_CONTENT || mood == MOOD_THINKING ||
                   mood == MOOD_WORRIED || mood == MOOD_GRUMPY);
  if (openEyed && !blinking && now >= nextBlinkAt) {
    blinking = true;
    blinkEndAt = now + 130;
    drawCurrentFace(true);
  }
  if (blinking && now >= blinkEndAt) {
    blinking = false;
    nextBlinkAt = now + 2600 + (now % 1700);  // 2.6-4.3 s, vaguely organic
    drawCurrentFace(false);
  }
  if (!packOn && ((mood == MOOD_SLEEPY && now - lastAnimAt > 900) ||
      (mood == MOOD_EXCITED && now - lastAnimAt > 450))) {
    lastAnimAt = now;
    animTick++;
    if (!blinking) drawCurrentFace(false);
  }

  // --- LED at ~30 Hz ---
  static unsigned long lastLedAt = 0;
  if (now - lastLedAt > 30) { lastLedAt = now; updateLed(); }
}
