// =====================================================================
//  gallery.h - the card gallery (v3.4.27, Marcus's ruling 2026-12-22)
// ---------------------------------------------------------------------
//  "Everything auto-saves if there's room, Delete from any card with
//  a YES|NO confirmation, and Gallery is main-menu material."
//
//  The gallery is a DEVICE feature, not a plugin feature: plugins
//  DEPOSIT cards (image + caption + source tag) into a shared store,
//  and this module owns browsing/deleting them uniformly. Postcards
//  deposit on arrival (wired in main.cpp's petlinkImage); the battle
//  plugin depositing a snapshot card (opponent sprite + name +
//  outcome) is the designed next caller - it only needs
//  Gallery::deposit(frameBytes, "battle", "vs emu-01: win", epoch),
//  staging the sprite via ThemePack::readFrame() first.
//
//  STORE LAYOUT (raw flash, no partition entry):
//    partitions.csv leaves 0x300000-0x400000 (top 1 MB) unallocated
//    "spare". The gallery claims the first part of it directly via
//    esp_flash_* raw APIs at fixed, sector-aligned offsets - it
//    never touches app (ends 0x200000), themepack (0x200000-0x300000)
//    or NVS. init() verifies the chip really has >= 4 MB before
//    enabling anything; on a smaller part the gallery disables
//    itself and deposit() returns false.
//      base 0x300000, 16 slots x 36864 B (9 sectors) = 589824 B.
//      slot = [header sector 4096][frame 32768: 128x128 RGB565,
//             high byte first, same bytes as a pack frame/postcard]
//    Header (first 128 B of the header sector, rest erased 0xFF):
//      magic "GLRY", version, seq (monotonic), epoch (0 = clock
//      unknown), frames (1; 2-frame postcards store frame 0 only),
//      source[12], caption[48], frame CRC32, header CRC32 (over the
//      header with its own CRC field zeroed).
//    Deposit erases the whole slot, writes the frame, writes the
//    header LAST - the header is the commit point, so a power cut
//    mid-deposit leaves an invalid (magic/CRC-less) slot, never a
//    corrupt card. Delete erases just the header sector; the frame
//    bytes are orphaned until the ring reuses the slot.
//    Ring: deposits go to the slot after the highest seq, wrapping;
//    the oldest card falls off. Auto-save always - "room available"
//    is the ring itself. Boot/open scans headers to build the index
//    (newest first).
//
//  FUTURE (designed for, not built): the agent requesting cards back
//  over PetLink. The store already supports it - seq gives stable
//  card identity, headers carry caption/source/epoch, frames are
//  fixed-size and CRC'd, so a gallery.list / gallery.get exchange
//  can stream header + chunked frame exactly like image.begin/
//  chunk/end in reverse. No protocol exists yet; don't invent one
//  here.
//
//  UI: main-menu entry opens the viewer (this module owns the
//  screen while active(); drawCurrentFace() stands down, authorize
//  and battle preempt via preempt()). Left/Right browse (wrapping),
//  OK opens the card options [Delete, Back, Exit] - the device-
//  wide v3.4.29 pair: Back returns to the card viewer, Exit exits
//  everything to the mood face. Delete asks YES|NO the authorize
//  way (Left = NO/red, Right = YES/green). Hold OK ~1 s (main.cpp,
//  retained as the viewer's exit gesture) or 30 s idle also closes
//  back to the face.
// =====================================================================
#pragma once

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <time.h>
#include "esp_flash.h"

namespace Gallery {

// ---- store geometry (see header note; all sector-aligned) ----------
const uint32_t STORE_BASE = 0x300000;   // spare flash, past themepack
const uint32_t STORE_SIZE = 0x100000;   // the whole spare megabyte
const int MAX_CARDS = 16;
const uint32_t SECTOR = 4096;
const uint32_t FRAME_BYTES = 32768;     // 128x128 RGB565
const uint32_t SLOT_BYTES = SECTOR + FRAME_BYTES;  // 36864 = 9 sectors
static_assert(MAX_CARDS * SLOT_BYTES <= STORE_SIZE, "gallery fits spare");
const unsigned long IDLE_TIMEOUT_MS = 30000UL;
const size_t CAPTION_MAX = 47;
const size_t SOURCE_MAX = 11;

struct CardHeader {
  char magic[4];        // "GLRY"
  uint8_t version;      // 1
  uint8_t frames;       // frames the source had (stored: frame 0)
  uint16_t reserved;
  uint32_t seq;         // monotonic deposit order (identity)
  uint32_t epoch;       // server epoch at deposit, 0 = unknown
  uint32_t frameCrc;    // CRC32 of the stored frame
  char source[12];      // "postcard", "battle", ...
  char caption[48];
  uint32_t headerCrc;   // CRC32 of this struct with headerCrc = 0
  uint8_t pad[128 - 84];
};
static_assert(sizeof(CardHeader) == 128, "header size");

struct CardInfo {
  int slot;
  uint32_t seq;
  uint32_t epoch;
  uint8_t frames;
  char source[13];
  char caption[49];
};

typedef void (*RestoreHook)();  // repaint the normal display
RestoreHook g_restore = nullptr;
TFT_eSPI* g_tft = nullptr;
bool g_storeOk = false;
CardInfo g_cards[MAX_CARDS];    // newest first
int g_count = 0;
uint32_t g_nextSeq = 1;
int g_nextSlot = 0;

enum UiState : uint8_t { UI_CLOSED, UI_VIEW, UI_OPTIONS, UI_CONFIRM };
UiState g_ui = UI_CLOSED;
int g_viewIdx = 0;              // index into g_cards (newest = 0)
int g_optSel = 0;               // 0 = Delete, 1 = Back, 2 = Exit
unsigned long g_lastActivityAt = 0;
uint16_t* g_frameBuf = nullptr;  // one frame staged for display

// CRC32, zlib semantics (same as themepack.h; duplicated so this
// module has no include-order dependency on the pack code).
inline uint32_t crc32(const uint8_t* data, size_t len, uint32_t crc = 0) {
  uint32_t c = crc ^ 0xFFFFFFFFu;
  for (size_t i = 0; i < len; i++) {
    c ^= data[i];
    for (int k = 0; k < 8; k++) c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
  }
  return c ^ 0xFFFFFFFFu;
}

inline uint32_t slotOffset(int slot) {
  return STORE_BASE + (uint32_t)slot * SLOT_BYTES;
}

// Read + validate one slot header. False = empty/deleted/corrupt.
inline bool readHeader(int slot, CardInfo& out) {
  CardHeader h;
  if (esp_flash_read(nullptr, &h, slotOffset(slot), sizeof(h)) != ESP_OK)
    return false;
  if (memcmp(h.magic, "GLRY", 4) != 0 || h.version != 1) return false;
  uint32_t expect = h.headerCrc;
  h.headerCrc = 0;
  if (crc32((const uint8_t*)&h, sizeof(h)) != expect) return false;
  out.slot = slot;
  out.seq = h.seq;
  out.epoch = h.epoch;
  out.frames = h.frames;
  memcpy(out.source, h.source, 12); out.source[12] = '\0';
  memcpy(out.caption, h.caption, 48); out.caption[48] = '\0';
  return true;
}

// Rebuild the in-RAM index from flash (newest first) and the ring
// position. Cheap: 16 header reads.
inline void scan() {
  g_count = 0;
  uint32_t maxSeq = 0;
  int maxSlot = -1;
  for (int s = 0; s < MAX_CARDS; s++) {
    CardInfo c;
    if (!readHeader(s, c)) continue;
    // Insert sorted by seq descending.
    int i = g_count;
    while (i > 0 && g_cards[i - 1].seq < c.seq) {
      g_cards[i] = g_cards[i - 1];
      i--;
    }
    g_cards[i] = c;
    g_count++;
    if (c.seq > maxSeq) { maxSeq = c.seq; maxSlot = s; }
  }
  g_nextSeq = maxSeq + 1;
  g_nextSlot = (maxSlot < 0) ? 0 : (maxSlot + 1) % MAX_CARDS;
}

inline bool init(TFT_eSPI& tft, RestoreHook restore) {
  g_tft = &tft;
  g_restore = restore;
  uint32_t flashSize = 0;
  if (esp_flash_get_size(nullptr, &flashSize) != ESP_OK ||
      flashSize < STORE_BASE + MAX_CARDS * SLOT_BYTES) {
    Serial.printf("[gallery] flash %u B too small for store - disabled\n",
                  (unsigned)flashSize);
    g_storeOk = false;
    return false;
  }
  g_storeOk = true;
  scan();
  Serial.printf("[gallery] store ok: %d card(s), next seq %u slot %d\n",
                g_count, (unsigned)g_nextSeq, g_nextSlot);
  return true;
}

inline bool active() { return g_ui != UI_CLOSED; }
inline int count() { return g_count; }

// ---- deposit (the plugin API) ----------------------------------------
// Save one 128x128 RGB565 frame (32768 B, high byte first - the
// pack/postcard byte order) as a card. Auto-save ring: the oldest
// card falls off when full. Returns false on any flash failure;
// callers must treat that as non-fatal (a postcard still displays).
inline bool deposit(const uint8_t* frame, const char* source,
                    const char* caption, uint32_t epoch,
                    uint8_t frames = 1) {
  if (!g_storeOk || !frame) return false;
  int slot = g_nextSlot;
  uint32_t off = slotOffset(slot);
  if (esp_flash_erase_region(nullptr, off, SLOT_BYTES) != ESP_OK) {
    Serial.println("[gallery] deposit: slot erase failed");
    return false;
  }
  if (esp_flash_write(nullptr, frame, off + SECTOR, FRAME_BYTES) != ESP_OK) {
    Serial.println("[gallery] deposit: frame write failed");
    return false;
  }
  CardHeader h;
  memset(&h, 0, sizeof(h));
  memcpy(h.magic, "GLRY", 4);
  h.version = 1;
  h.frames = frames;
  h.seq = g_nextSeq;
  h.epoch = epoch;
  h.frameCrc = crc32(frame, FRAME_BYTES);
  strncpy(h.source, source ? source : "card", SOURCE_MAX);
  strncpy(h.caption, caption ? caption : "", CAPTION_MAX);
  h.headerCrc = 0;
  h.headerCrc = crc32((const uint8_t*)&h, sizeof(h));
  // Header last: it is the commit point (see header note).
  if (esp_flash_write(nullptr, &h, off, sizeof(h)) != ESP_OK) {
    Serial.println("[gallery] deposit: header write failed");
    return false;
  }
  Serial.printf("[gallery] deposited seq %u slot %d (%s: %s)\n",
                (unsigned)h.seq, slot, h.source, h.caption);
  // Remember which card the viewer is on, refresh the index, and
  // re-find it (a deposit while browsing must not yank the view).
  uint32_t viewSeq = (active() && g_count > 0) ? g_cards[g_viewIdx].seq : 0;
  scan();
  if (viewSeq) {
    for (int i = 0; i < g_count; i++)
      if (g_cards[i].seq == viewSeq) { g_viewIdx = i; break; }
    if (g_viewIdx >= g_count) g_viewIdx = g_count ? g_count - 1 : 0;
  }
  return true;
}

// Delete the card in a slot: erase its header sector only.
inline bool deleteSlot(int slot) {
  if (!g_storeOk || slot < 0 || slot >= MAX_CARDS) return false;
  if (esp_flash_erase_region(nullptr, slotOffset(slot), SECTOR) != ESP_OK)
    return false;
  Serial.printf("[gallery] deleted slot %d\n", slot);
  scan();
  return true;
}

// ---- viewer UI ---------------------------------------------------------
inline void drawBar(const CardInfo& c) {
  TFT_eSPI& t = *g_tft;
  const int barY = 102, barH = 26;
  t.fillRect(0, barY, 128, barH, t.color565(18, 18, 22));
  // Caption, font 2, truncated to fit.
  String cap = c.caption[0] ? c.caption : c.source;
  while (cap.length() > 1 && t.textWidth(cap, 2) > 120)
    cap.remove(cap.length() - 1);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(TFT_WHITE, t.color565(18, 18, 22));
  t.drawString(cap, 4, barY + 1, 2);
  // Source + date left, position right, font 1.
  String meta = c.source;
  if (c.epoch > 0) {
    time_t tt = (time_t)c.epoch;
    struct tm tmv;
    if (gmtime_r(&tt, &tmv)) {
      char d[16];
      snprintf(d, sizeof(d), " %04d-%02d-%02d", tmv.tm_year + 1900,
               tmv.tm_mon + 1, tmv.tm_mday);
      meta += d;
    }
  }
  t.setTextColor(t.color565(160, 160, 170), t.color565(18, 18, 22));
  t.drawString(meta, 4, barY + 17, 1);
  char pos[12];
  snprintf(pos, sizeof(pos), "%d/%d", g_viewIdx + 1, g_count);
  t.setTextDatum(TR_DATUM);
  t.drawString(pos, 124, barY + 17, 1);
}

inline void drawCard() {
  if (!g_tft) return;
  TFT_eSPI& t = *g_tft;
  if (g_count == 0) {
    t.fillScreen(t.color565(18, 18, 22));
    t.setTextDatum(MC_DATUM);
    t.setTextColor(TFT_WHITE, t.color565(18, 18, 22));
    t.drawString("Gallery", 64, 48, 4);
    t.setTextColor(t.color565(160, 160, 170), t.color565(18, 18, 22));
    t.drawString("No cards yet", 64, 74, 2);
    t.drawString("OK to close", 64, 92, 1);
    return;
  }
  if (g_viewIdx < 0) g_viewIdx = 0;
  if (g_viewIdx >= g_count) g_viewIdx = g_count - 1;
  const CardInfo& c = g_cards[g_viewIdx];
  if (!g_frameBuf) {
    g_frameBuf = (uint16_t*)ps_malloc(FRAME_BYTES);
    if (!g_frameBuf) g_frameBuf = (uint16_t*)malloc(FRAME_BYTES);
  }
  bool ok = g_frameBuf &&
            esp_flash_read(nullptr, g_frameBuf,
                           slotOffset(c.slot) + SECTOR,
                           FRAME_BYTES) == ESP_OK;
  if (ok) {
    t.pushImage(0, 0, 128, 128, g_frameBuf);
  } else {
    t.fillScreen(t.color565(18, 18, 22));
    t.setTextDatum(MC_DATUM);
    t.setTextColor(TFT_WHITE, t.color565(18, 18, 22));
    t.drawString("(unreadable)", 64, 56, 2);
  }
  drawBar(c);
}

// Small centred panel in the menu's visual language.
inline void drawPanel(const char* title, const char* leftLabel,
                      const char* rightLabel, int sel) {
  TFT_eSPI& t = *g_tft;
  const int panelW = 112, panelH = 56;
  const int panelX = (128 - panelW) / 2, panelY = (128 - panelH) / 2;
  const uint16_t bg = t.color565(18, 18, 22);
  t.fillRoundRect(panelX, panelY, panelW, panelH, 6, bg);
  t.drawRoundRect(panelX, panelY, panelW, panelH, 6,
                  t.color565(80, 80, 92));
  t.setTextDatum(MC_DATUM);
  t.setTextColor(TFT_WHITE, bg);
  t.drawString(title, 64, panelY + 16, 2);
  const char* labels[2] = {leftLabel, rightLabel};
  for (int i = 0; i < 2; i++) {
    int cx = panelX + panelW / 4 + i * (panelW / 2);
    if (i == sel) {
      uint16_t hi = (i == 0 && g_ui == UI_CONFIRM)
                        ? t.color565(230, 70, 60)     // NO = red
                        : t.color565(40, 230, 90);    // menu green
      t.fillRoundRect(cx - 24, panelY + 30, 48, 18, 4, hi);
      t.setTextColor(t.color565(10, 26, 14), hi);
    } else {
      t.setTextColor(t.color565(240, 240, 240), bg);
    }
    t.drawString(labels[i], cx, panelY + 39, 2);
  }
}

// Card options (v3.4.29): Delete / Back / Exit as a vertical
// list in the menu's visual language - three labels side by side
// don't fit 128 px at font 2, and a list matches the menus this
// pair of words came from. Left/Right cycle (wrapping), OK picks.
inline void drawOptions() {
  TFT_eSPI& t = *g_tft;
  const char* labels[3] = {"Delete", "Back", "Exit"};
  const int panelW = 108, rowH = 20;
  const int panelH = 24 + 3 * rowH + 6;
  const int panelX = (128 - panelW) / 2, panelY = (128 - panelH) / 2;
  const uint16_t bg = t.color565(18, 18, 22);
  t.fillRoundRect(panelX, panelY, panelW, panelH, 6, bg);
  t.drawRoundRect(panelX, panelY, panelW, panelH, 6,
                  t.color565(80, 80, 92));
  t.setTextDatum(MC_DATUM);
  t.setTextColor(TFT_WHITE, bg);
  t.drawString("Card options", 64, panelY + 13, 2);
  const uint16_t hiBg = t.color565(40, 230, 90);  // menu green
  t.setTextDatum(ML_DATUM);
  for (int i = 0; i < 3; i++) {
    int y = panelY + 24 + i * rowH;
    if (i == g_optSel) {
      t.fillRoundRect(panelX + 4, y + 1, panelW - 8, rowH - 2, 4, hiBg);
      t.setTextColor(t.color565(10, 26, 14), hiBg);
    } else {
      t.setTextColor(t.color565(240, 240, 240), bg);
    }
    t.drawString(labels[i], panelX + 12, y + rowH / 2, 2);
  }
}

inline void drawConfirm() {
  // Authorize gesture: Left = NO (red), Right = YES (green).
  // sel highlights NO by default - the safe side.
  drawPanel("Delete card?", "< NO", "YES >", 0);
}

inline void open() {
  if (active()) return;
  if (g_storeOk) scan();
  g_ui = UI_VIEW;
  g_viewIdx = 0;
  g_lastActivityAt = millis();
  Serial.printf("[gallery] open (%d card(s))\n", g_count);
  drawCard();
}

inline void close() {
  if (!active()) return;
  g_ui = UI_CLOSED;
  Serial.println("[gallery] closed");
  if (g_restore) g_restore();
}

// A higher-priority screen takes over (authorize / battle). No
// restore paint - the preemptor draws its own screen, and its
// restore path repaints the face afterwards.
inline void preempt() {
  if (!active()) return;
  g_ui = UI_CLOSED;
  Serial.println("[gallery] preempted");
}

// Button routing from main.cpp while the viewer is up. Navigation
// only - main.cpp does not report these as PetLink button events.
inline void onButton(bool left, bool ok, bool right) {
  if (!active()) return;
  g_lastActivityAt = millis();
  switch (g_ui) {
    case UI_VIEW:
      if (g_count == 0) {
        if (ok) close();
        return;
      }
      if (left) {
        g_viewIdx = (g_viewIdx - 1 + g_count) % g_count;
        drawCard();
      } else if (right) {
        g_viewIdx = (g_viewIdx + 1) % g_count;
        drawCard();
      } else if (ok) {
        g_ui = UI_OPTIONS;
        g_optSel = 0;  // Delete first (Marcus: the option from any card)
        drawOptions();
      }
      break;
    case UI_OPTIONS:
      if (left || right) {
        g_optSel = (g_optSel + (right ? 1 : 2)) % 3;  // wrap both ways
        drawOptions();
      } else if (ok) {
        if (g_optSel == 0) {          // Delete: confirm first
          g_ui = UI_CONFIRM;
          drawCard();  // confirm panel is smaller than options:
                       // repaint the card so no options rows peek out
          drawConfirm();
        } else if (g_optSel == 1) {   // Back: up one level, viewer
          g_ui = UI_VIEW;
          drawCard();
        } else {                      // Exit: exit to the face
          close();
        }
      }
      break;
    case UI_CONFIRM:
      if (left) {  // NO
        g_ui = UI_VIEW;
        drawCard();
      } else if (right) {  // YES
        int slot = g_cards[g_viewIdx].slot;
        deleteSlot(slot);
        if (g_viewIdx >= g_count) g_viewIdx = g_count ? g_count - 1 : 0;
        g_ui = UI_VIEW;
        drawCard();
      }
      // OK is a deliberate no-op here, as in authorize.
      break;
    default:
      break;
  }
}

// Call every loop(): idle timeout closes the viewer.
inline void loop() {
  if (active() && millis() - g_lastActivityAt >= IDLE_TIMEOUT_MS) {
    Serial.println("[gallery] idle timeout");
    close();
  }
}

}  // namespace Gallery
