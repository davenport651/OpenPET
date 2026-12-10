// =====================================================================
//  menu.h - OpenPET menu sub-system (v3.4)
// ---------------------------------------------------------------------
//  Marcus's design (2026-12-10): a long press of the centre (OK)
//  button opens a small menu over a dimmed copy of her face.
//  Left/right cycle the entries (wrapping), centre activates, and
//  the menu closes itself after ~10 s idle. "Cancel" is always the
//  last entry and is owned by the menu core, so plugin entries can
//  never push it out of place.
//
//  The menu is the ROM's launcher, and it is built to be extended
//  without touching this file: any module registers an entry with
//  Menu::addEntry() during setup() - a label (static, or a function
//  for labels that change with state, e.g. "Battle!" / "Stop
//  search") and an action callback. That registration table is the
//  seam the future plugin system (../plugin-system-design.md) plugs
//  into: a compiled-in module declares its menu entry the same way
//  it declares its required theme-pack assets, and the configurator
//  links the set together. Entries: Battle! and About (registered
//  by main.cpp) + Cancel (core). About is the first PAGE entry
//  (v3.4.4): instead of an action that runs after the menu closes,
//  it carries a drawPage callback and the menu swaps its panel for
//  that page over the same dimmed background - the sub-screen seam
//  the OpenPET-Desk detail pages will use. Any button returns to
//  the list; the idle timeout and preempt() close the whole menu
//  from a page exactly as from the list, because a page is a
//  sub-state of "menu open", not a separate screen owner.
//
//  Layer priority: while the menu is open it is the topmost LOCAL
//  UI. Navigation presses are consumed here - main.cpp does not
//  report them as PetLink button events and does not light the
//  feedback dots. Agent-pushed moods/postcards that arrive while
//  the menu is open still update the mood engine's state, but
//  painting is suppressed (drawCurrentFace() stands down), so they
//  simply show when the menu closes.
//
//  PREEMPTION POINT: two future features outrank the menu -
//  approval mode (../approval-token-design.md) and the dead mood
//  (../dead-mood-design.md). Neither exists in firmware yet. When
//  they land, they call Menu::preempt() before taking the screen;
//  the battle sprite script already does exactly this today (a
//  partner found while the menu is open closes it - see loop() in
//  main.cpp). preempt() never runs an entry's action.
//
//  What the menu does NOT do (deliberately): nested sub-menus,
//  auto-repeat on held buttons, icons. Entry carries an iconAsset
//  field for the named-asset manifest (plugin-system-design.md):
//  when packs can name assets, an entry may name an icon and the
//  renderer will draw it beside the label, falling back to
//  text-only when the pack lacks it - the same fallback rule as
//  moods. Until then the field is carried, unused, so registering
//  code written today keeps compiling.
//
//  Rendering: main.cpp owns the background (it knows what face is
//  up and how to dim it - see drawMenuBackground() there) and the
//  repaint-on-close; this file owns the panel, the rows, and the
//  selection. Text is TFT_eSPI font 2, shrinking to font 1 if a
//  label is too wide for the panel; keep labels short (<= ~12
//  chars reads best at 128 px).
// =====================================================================
#pragma once

#include <Arduino.h>
#include <TFT_eSPI.h>

namespace Menu {

// Plugin entries the table can hold. Cancel is extra (core-owned),
// so the display list is at most MAX_ENTRIES + 1 rows.
const int MAX_ENTRIES = 8;
const unsigned long IDLE_TIMEOUT_MS = 10000UL;  // idle -> close
const int VISIBLE_ROWS = 5;  // rows on screen at once (window scrolls)

// One menu entry, as registered by a module. Only label/labelFn and
// action are required; the rest may be nullptr.
struct Entry {
  const char* label;           // static label (ignored if labelFn set)
  const char* (*labelFn)();    // dynamic label, asked at draw time
  void (*action)();            // run on activation (menu already closed)
  const char* iconAsset;       // FUTURE: named-asset manifest name
                               // (e.g. "menu_battle"); nullptr = text only
  bool (*enabled)();           // nullptr = always enabled; disabled
                               // entries draw greyed and are skipped
                               // by cycling
  void (*drawPage)(TFT_eSPI&); // PAGE entry (v3.4.4): when set,
                               // activation swaps the panel for this
                               // page over the dimmed background
                               // instead of closing + running action
                               // (action is then ignored). Any button
                               // returns to the list. nullptr = the
                               // usual close-then-action entry.
};

// Hooks into main.cpp (the display + mood engine live there).
typedef void (*DrawHook)();
DrawHook g_drawBackground = nullptr;  // paint the dimmed face, fullscreen
DrawHook g_redrawFace = nullptr;      // repaint the normal display
TFT_eSPI* g_tft = nullptr;

Entry g_entries[MAX_ENTRIES];
int g_count = 0;              // registered plugin entries
bool g_open = false;
bool g_page = false;          // a page entry is showing (menu still open)
int g_sel = 0;                // selection, 0..g_count (g_count = Cancel)
unsigned long g_lastActivityAt = 0;

inline void init(TFT_eSPI& tft, DrawHook drawBackground, DrawHook redrawFace) {
  g_tft = &tft;
  g_drawBackground = drawBackground;
  g_redrawFace = redrawFace;
}

// Register a plugin entry. Call during setup(), before the menu can
// open. Returns false when the table is full (the entry is dropped,
// loudly, rather than corrupting the list).
inline bool addEntry(const Entry& e) {
  if (g_count >= MAX_ENTRIES) {
    Serial.println("[menu] entry table full - entry dropped");
    return false;
  }
  g_entries[g_count++] = e;
  return true;
}

// Convenience for the common case: static label + action.
inline bool addEntry(const char* label, void (*action)()) {
  Entry e = {label, nullptr, action, nullptr, nullptr, nullptr};
  return addEntry(e);
}

inline bool isOpen() { return g_open; }

// True while a page entry (About) is showing. Button routing in
// main.cpp checks this first: any press returns to the list.
inline bool pageOpen() { return g_open && g_page; }

inline int totalRows() { return g_count + 1; }  // + Cancel

inline bool rowEnabled(int row) {
  if (row >= g_count) return true;  // Cancel is always available
  return !g_entries[row].enabled || g_entries[row].enabled();
}

inline const char* rowLabel(int row) {
  if (row >= g_count) return "Cancel";
  const Entry& e = g_entries[row];
  if (e.labelFn) return e.labelFn();
  return e.label ? e.label : "?";
}

// ---- rendering --------------------------------------------------------
// A dark panel centred on the dimmed face, one row per entry, the
// selection on a green highlight bar (the button-dot green). The
// window scrolls to keep the selection visible when there are more
// entries than rows; small triangles mark more above/below.
// withBackground=false repaints only the panel (navigation): the
// dimmed face underneath doesn't change while the menu is open -
// painting is suppressed elsewhere by design - so re-rendering it
// per press (32 KB pack read + 16k-pixel dim + fullscreen push)
// was pure lag between button and highlight. open() paints both.
inline void draw(bool withBackground = true) {
  if (!g_tft) return;
  TFT_eSPI& tft = *g_tft;
  if (withBackground && g_drawBackground) g_drawBackground();

  const int total = totalRows();
  const int visible = total < VISIBLE_ROWS ? total : VISIBLE_ROWS;
  const int rowH = 20;
  const int panelW = 108;
  const int panelX = (128 - panelW) / 2;
  const int panelH = visible * rowH + 12;
  const int panelY = (128 - panelH) / 2;

  int start = 0;
  if (total > visible) {
    start = g_sel - visible / 2;
    if (start < 0) start = 0;
    if (start > total - visible) start = total - visible;
  }

  tft.fillRoundRect(panelX, panelY, panelW, panelH, 6,
                    tft.color565(18, 18, 22));
  tft.drawRoundRect(panelX, panelY, panelW, panelH, 6,
                    tft.color565(80, 80, 92));

  const uint16_t hiBg = tft.color565(40, 230, 90);   // button-dot green
  const uint16_t hiFg = tft.color565(10, 26, 14);
  const uint16_t fg = tft.color565(240, 240, 240);
  const uint16_t fgOff = tft.color565(120, 120, 120);

  tft.setTextDatum(ML_DATUM);
  for (int i = 0; i < visible; i++) {
    int row = start + i;
    int y = panelY + 6 + i * rowH;
    const char* label = rowLabel(row);
    int font = (tft.textWidth(label, 2) <= panelW - 20) ? 2 : 1;
    if (row == g_sel) {
      tft.fillRoundRect(panelX + 4, y + 1, panelW - 8, rowH - 2, 4, hiBg);
      tft.setTextColor(hiFg, hiBg);
    } else {
      tft.setTextColor(rowEnabled(row) ? fg : fgOff,
                       tft.color565(18, 18, 22));
    }
    tft.drawString(label, panelX + 12, y + rowH / 2, font);
  }

  // More-rows markers.
  uint16_t mark = tft.color565(160, 160, 170);
  if (start > 0)
    tft.fillTriangle(panelX + panelW - 12, panelY + 4,
                     panelX + panelW - 6, panelY + 4,
                     panelX + panelW - 9, panelY + 1, mark);
  if (start + visible < total)
    tft.fillTriangle(panelX + panelW - 12, panelY + panelH - 4,
                     panelX + panelW - 6, panelY + panelH - 4,
                     panelX + panelW - 9, panelY + panelH - 1, mark);
}

// ---- state ------------------------------------------------------------
inline void open() {
  if (g_open) return;
  g_open = true;
  g_page = false;
  g_sel = 0;
  while (g_sel < g_count && !rowEnabled(g_sel)) g_sel++;
  g_lastActivityAt = millis();
  Serial.println("[menu] open");
  draw();
}

// Close without running anything, and repaint the normal display
// (which shows whatever state arrived while the menu was up).
inline void close() {
  if (!g_open) return;
  g_open = false;
  g_page = false;
  Serial.println("[menu] closed");
  if (g_redrawFace) g_redrawFace();
}

// A higher-priority screen is taking over (battle sprites today;
// approval mode and the dead mood when they land). Same mechanics
// as close(); the separate name documents intent at the call site.
inline void preempt() {
  if (!g_open) return;
  Serial.println("[menu] preempted");
  close();
}

// Cycle the selection by dir (+1 / -1), wrapping around and
// skipping disabled entries. Cancel is always landable, so this
// always terminates.
inline void move(int dir) {
  if (!g_open || g_page) return;  // pages take any-button-returns instead
  const int total = totalRows();
  int next = g_sel;
  do {
    next = (next + dir + total) % total;
  } while (!rowEnabled(next));
  g_sel = next;
  g_lastActivityAt = millis();
  draw(false);  // panel only; background already up (see draw())
}

// Centre press: run the selected entry. The menu closes (and the
// face repaints) BEFORE the action runs, so an action that draws
// its own screen - battle search's Thinking face, say - simply
// paints over, and an action that draws nothing leaves a correct
// face behind. A PAGE entry (drawPage set) is the exception: the
// menu stays open and swaps its panel for the page, repainting
// the dimmed background first so the page starts from the same
// backdrop the list had (one fullscreen repaint on entry, not
// per press - navigation lag was the v3.4.3 lesson).
inline void activate() {
  if (!g_open || g_page) return;
  int row = g_sel;
  Serial.printf("[menu] activate: %s\n", rowLabel(row));
  if (row < g_count && g_entries[row].drawPage) {
    g_page = true;
    g_lastActivityAt = millis();
    if (g_drawBackground) g_drawBackground();
    if (g_tft) g_entries[row].drawPage(*g_tft);
    return;
  }
  void (*action)() = (row < g_count) ? g_entries[row].action : nullptr;
  close();
  if (action) action();
}

// Any button while a page shows: back to the list, selection
// where it was (on the page's entry). Full draw() - the page may
// have painted outside the list panel's footprint, so the dimmed
// background repaints too; one repaint per return is fine.
inline void backToList() {
  if (!pageOpen()) return;
  g_page = false;
  g_lastActivityAt = millis();
  Serial.println("[menu] page -> list");
  draw();
}

// Call every loop(): the idle timeout - closes the whole menu
// from the list or from a page alike, so a page can never wedge
// the screen. (Navigation and activation are fed in from
// main.cpp's button handling.)
inline void loop() {
  if (g_open && millis() - g_lastActivityAt >= IDLE_TIMEOUT_MS) {
    Serial.println("[menu] idle timeout");
    close();
  }
}

}  // namespace Menu
