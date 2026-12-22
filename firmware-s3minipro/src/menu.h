// =====================================================================
//  menu.h - OpenPET menu sub-system (v3.4; settings submenu v3.4.29)
// ---------------------------------------------------------------------
//  Marcus's design (2026-12-10): a long press of the centre (OK)
//  button opens a small menu over a dimmed copy of her face.
//  Left/right cycle the entries (wrapping), centre activates, and
//  the menu closes itself after ~10 s idle.
//
//  v3.4.29 (Marcus, 2026-12-22) grows the one flat list into two:
//      main:     Battle! / Gallery / Settings / Exit
//      settings: Brightness / Mute / Wi-Fi / About / Back / Exit
//  "Cancel" is gone. "Exit" means the same everywhere in
//  the device UI: exit everything, back to the mood face. "Back"
//  means up one level (settings -> main menu; the gallery's card
//  options use the same pair - see gallery.h). The tails are
//  core-owned - Settings+Exit on main, Back+Exit in settings -
//  so registered entries can never push them out of place, and
//  Back always lands on the main list with Settings re-selected.
//
//  The menu is the ROM's launcher, and it is built to be extended
//  without touching this file: any module registers an entry with
//  Menu::addEntry() during setup() - a label (static, or a function
//  for labels that change with state, e.g. "Battle!" / "Stop
//  search") and an action callback. That registration table is the
//  seam the future plugin system (../plugin-system-design.md) plugs
//  into: a compiled-in module declares its menu entry the same way
//  it declares its required theme-pack assets, and the configurator
//  links the set together.
//
//  PLUGIN MENU HOMES (Marcus's ruling, 2026-12-21): a plugin entry
//  gets ONE of two homes - the main menu (addEntry) for things you
//  DO (Battle!, Gallery), or the settings submenu
//  (addSettingsEntry) for things you CONFIGURE or inspect
//  (Brightness, Mute, Wi-Fi, About - registered by settings.h).
//  A future plugin picks its home at registration time; its entry
//  lands after the built-ins of that list and before the core
//  tail, so Back/Exit are always reachable past it. That is the
//  whole plugin-menu contract for now - no plugin system is built
//  on top of it yet.
//
//  Entry flavours: ACTION (close, then run), ACTION+stayOpen (run,
//  stay in the list, repaint - the Mute toggle), and PAGE
//  (drawPage set: the menu swaps its panel for that page over the
//  same dimmed background; About and Wi-Fi are read-only pages
//  where any button returns to the list they came from, while an
//  interactive page - Brightness - also sets pageButton to claim
//  Left/Right for itself and return false on OK to go Back). A
//  page is a sub-state of "menu open", not a separate screen
//  owner: the idle timeout and preempt() close the whole menu
//  from a page exactly as from a list.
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
//  the battle sprite script and the authorize prompt already do
//  exactly this today. preempt() never runs an entry's action.
//
//  What the menu does NOT do (deliberately): deeper nesting than
//  main -> settings, auto-repeat on held buttons, icons. Entry
//  carries an iconAsset field for the named-asset manifest
//  (plugin-system-design.md): when packs can name assets, an entry
//  may name an icon and the renderer will draw it beside the
//  label, falling back to text-only when the pack lacks it - the
//  same fallback rule as moods. Until then the field is carried,
//  unused, so registering code written today keeps compiling.
//
//  Rendering: main.cpp owns the background (it knows what face is
//  up and how to dim it - see drawMenuBackground() there) and the
//  repaint-on-close; this file owns the panel, the rows, and the
//  selection. Text is TFT_eSPI font 2, shrinking to font 1 if a
//  label is too wide for the panel; keep labels short (<= ~12
//  chars reads best at 128 px).
// =====================================================================
//  MENU BUILDER NOTES - for the next agent (or human) adding a row.
//  Marcus asked for these explicitly (2026-12-22): "in case another
//  agent ever wants to be helpful." Follow them and your entry will
//  behave like every other row on the device.
//
//  THE TWO EXIT WORDS (never invent a third):
//    Back = up ONE level in the menu tree. Always. Settings ->
//           main menu; a page -> the list that opened it; gallery
//           card options -> the card viewer.
//    Exit = leave menus entirely, back to the mood face. Always,
//           from any depth. ("Cancel" and "Close" are retired
//           words - they were ambiguous about what closes.)
//  Every list is VERTICAL, one row per entry, with the exits LAST
//  in the same order: submenus end "... / Back / Exit", the main
//  menu ends "... / Settings / Exit" (no Back - there is no up
//  from main). The tails are core-owned: you cannot register,
//  move, or shadow them, so Back/Exit are always reachable past
//  your entry and muscle memory works in every list.
//
//  PICK YOUR HOME (the two-homes ruling, 2026-12-21):
//    Menu::addEntry(...)         main menu - things you DO
//                                (Battle!, Gallery)
//    Menu::addSettingsEntry(...) Settings - things you CONFIGURE
//                                or inspect (Brightness, Mute,
//                                Wi-Fi, About)
//  Register during setup(), after Menu::init(). Your row lands
//  after that list's built-ins, before the core tail. Each list
//  holds MAX_ENTRIES registered rows; overflow is dropped loudly
//  on Serial, never silently corrupting the list.
//
//  PICK YOUR FLAVOUR (Entry fields; unset = nullptr/false):
//    ACTION        label/labelFn + action. Activation closes the
//                  menu and repaints the face BEFORE your action
//                  runs, so draw your own screen freely - or draw
//                  nothing and the face is already correct.
//    ACTION+stay   action + stayOpen=true. Runs in place and
//                  repaints the panel. For toggles whose label
//                  shows state (Mute [x]); pair with labelFn.
//    PAGE          drawPage set (action ignored). The panel swaps
//                  for your page over the dimmed face. Read-only
//                  pages: any button = Back to your list. Set
//                  pageButton to claim presses instead (return
//                  true = handled/stay, core repaints your page;
//                  false = Back) - Brightness claims Left/Right
//                  and declines OK, so OK is Back there too.
//  labelFn is asked at draw time for stateful labels ("Battle!" /
//  "Stop search"). enabled() greys a row out and cycling skips it.
//  Keep labels <= ~12 chars: font 2 at 128 px, shrinking to font 1
//  when a label is too wide - readable, but the odd row out.
//
//  BUTTON ROUTING: main.cpp owns the buttons and feeds this module
//  (move/activate/onPageButton). While the menu is open, presses
//  are navigation ONLY - no PetLink button events, no feedback
//  dots, no mood changes. Don't read buttons yourself from a page
//  or action; claim them through pageButton. Holding OK ~1 s on
//  the face opens the main menu; that gesture is main.cpp's.
//
//  PREEMPTION / LAYERING: authorize prompts and battle displays
//  outrank the menu and call preempt() (closes without running
//  anything); the gallery viewer is opened FROM the menu and owns
//  the screen until it exits or is preempted the same way.
//  drawCurrentFace() stands down while menu or gallery is open, so
//  agent pushes file quietly and show on exit. Idle timeout (10 s
//  menu, 30 s gallery) exits to the face from any depth - a page
//  can never wedge the screen. If your feature takes the screen,
//  it must honour the same contract: preemptible, timed out, and
//  Back/Exit meaning what they mean everywhere else.
// =====================================================================
#pragma once

#include <Arduino.h>
#include <TFT_eSPI.h>

namespace Menu {

// Registered entries each list can hold. The core tails (main:
// Settings+Exit, settings: Back+Exit) are extra, so a display
// list is at most MAX_ENTRIES + 2 rows.
const int MAX_ENTRIES = 8;
const unsigned long IDLE_TIMEOUT_MS = 10000UL;  // idle -> close
const int VISIBLE_ROWS = 6;  // rows on screen at once (window scrolls)

// Which list is showing. Pages remember their list implicitly:
// g_sel/g_list don't change while a page is up, so returning from
// a page lands back on the entry that opened it.
enum ListId : uint8_t { LIST_MAIN, LIST_SETTINGS };

// One menu entry, as registered by a module. Only label/labelFn and
// action are required; the rest may be nullptr/false.
struct Entry {
  const char* label;           // static label (ignored if labelFn set)
  const char* (*labelFn)();    // dynamic label, asked at draw time
  void (*action)();            // run on activation (menu already closed,
                               // unless stayOpen)
  const char* iconAsset;       // FUTURE: named-asset manifest name
                               // (e.g. "menu_battle"); nullptr = text only
  bool (*enabled)();           // nullptr = always enabled; disabled
                               // entries draw greyed and are skipped
                               // by cycling
  void (*drawPage)(TFT_eSPI&); // PAGE entry (v3.4.4): when set,
                               // activation swaps the panel for this
                               // page over the dimmed background
                               // instead of closing + running action
                               // (action is then ignored). nullptr =
                               // the usual close-then-action entry.
  bool stayOpen;               // ACTION entries only (v3.4.29): run the
                               // action and stay in the list (panel
                               // repainted, so a state label like
                               // "Mute [x]" updates in place) instead
                               // of closing first. For toggles.
  bool (*pageButton)(bool left, bool ok, bool right);
                               // Interactive PAGE entries only
                               // (v3.4.29, Brightness): claim presses
                               // while the page shows. Return true =
                               // handled, stay on the page (core
                               // repaints it); false = Back to the
                               // list. nullptr = any button is Back.
};

// Hooks into main.cpp (the display + mood engine live there).
typedef void (*DrawHook)();
DrawHook g_drawBackground = nullptr;  // paint the dimmed face, fullscreen
DrawHook g_redrawFace = nullptr;      // repaint the normal display
TFT_eSPI* g_tft = nullptr;

Entry g_entries[MAX_ENTRIES];           // main-menu home
int g_count = 0;
Entry g_settingsEntries[MAX_ENTRIES];   // settings-submenu home
int g_settingsCount = 0;
bool g_open = false;
bool g_page = false;          // a page entry is showing (menu still open)
ListId g_list = LIST_MAIN;    // which list is showing
int g_sel = 0;                // selection within g_list (tail rows last)
int g_mainSel = 0;            // main selection, restored by Back
unsigned long g_lastActivityAt = 0;

inline void init(TFT_eSPI& tft, DrawHook drawBackground, DrawHook redrawFace) {
  g_tft = &tft;
  g_drawBackground = drawBackground;
  g_redrawFace = redrawFace;
}

// Register an entry in one of the two plugin menu homes (see the
// header note). Call during setup(), before the menu can open.
// Returns false when that list's table is full (the entry is
// dropped, loudly, rather than corrupting the list).
inline bool addEntryTo(ListId home, const Entry& e) {
  Entry* table = (home == LIST_SETTINGS) ? g_settingsEntries : g_entries;
  int& count = (home == LIST_SETTINGS) ? g_settingsCount : g_count;
  if (count >= MAX_ENTRIES) {
    Serial.println("[menu] entry table full - entry dropped");
    return false;
  }
  table[count++] = e;
  return true;
}

// Main-menu home: things you DO.
inline bool addEntry(const Entry& e) { return addEntryTo(LIST_MAIN, e); }

// Settings-submenu home: things you CONFIGURE or inspect. Entries
// land after the built-in settings rows, before Back/Exit.
inline bool addSettingsEntry(const Entry& e) {
  return addEntryTo(LIST_SETTINGS, e);
}

// Convenience for the common case: static label + action.
inline bool addEntry(const char* label, void (*action)()) {
  Entry e = {label, nullptr, action, nullptr, nullptr, nullptr,
             false, nullptr};
  return addEntry(e);
}

inline bool isOpen() { return g_open; }

// True while a page entry (About / Wi-Fi / Brightness) is showing.
// Button routing in main.cpp checks this first and hands presses
// to onPageButton().
inline bool pageOpen() { return g_open && g_page; }

inline int entryCount() {
  return (g_list == LIST_SETTINGS) ? g_settingsCount : g_count;
}
inline const Entry& entryAt(int row) {
  return (g_list == LIST_SETTINGS) ? g_settingsEntries[row]
                                   : g_entries[row];
}
inline int totalRows() { return entryCount() + 2; }  // + core tail

inline bool rowEnabled(int row) {
  if (row >= entryCount()) return true;  // tail rows always available
  return !entryAt(row).enabled || entryAt(row).enabled();
}

inline const char* rowLabel(int row) {
  if (row >= entryCount()) {
    // Core tails: main = Settings / Exit, settings = Back / Exit.
    if (row == entryCount())
      return (g_list == LIST_SETTINGS) ? "Back" : "Settings";
    return "Exit";
  }
  const Entry& e = entryAt(row);
  if (e.labelFn) return e.labelFn();
  return e.label ? e.label : "?";
}

// ---- rendering --------------------------------------------------------
// A dark panel centred on the dimmed face, one row per entry, the
// selection on a green highlight bar (the button-dot green). The
// window scrolls to keep the selection visible when there are more
// entries than rows; small triangles mark more above/below. Rows
// are 20 px, tightening to 18 px when six must fit (the settings
// list) so Back and Exit are visible without scrolling.
// withBackground=false repaints only the panel (navigation): the
// dimmed face underneath doesn't change while the menu is open -
// painting is suppressed elsewhere by design - so re-rendering it
// per press (32 KB pack read + 16k-pixel dim + fullscreen push)
// was pure lag between button and highlight. open(), list
// switches and page returns paint both (panel size changes).
inline void draw(bool withBackground = true) {
  if (!g_tft) return;
  TFT_eSPI& tft = *g_tft;
  if (withBackground && g_drawBackground) g_drawBackground();

  const int total = totalRows();
  const int visible = total < VISIBLE_ROWS ? total : VISIBLE_ROWS;
  const int rowH = (visible > 5) ? 18 : 20;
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
  g_list = LIST_MAIN;
  g_sel = 0;
  while (g_sel < g_count && !rowEnabled(g_sel)) g_sel++;
  g_mainSel = g_sel;
  g_lastActivityAt = millis();
  Serial.println("[menu] open");
  draw();
}

// Exit without running anything, and repaint the normal display
// (which shows whatever state arrived while the menu was up).
// This is the "Exit" row, the idle timeout, and preemption -
// all exit everything to the mood face, from any level.
inline void close() {
  if (!g_open) return;
  g_open = false;
  g_page = false;
  g_list = LIST_MAIN;
  Serial.println("[menu] closed");
  if (g_redrawFace) g_redrawFace();
}

// A higher-priority screen is taking over (battle sprites and the
// authorize prompt today; the dead mood when it lands). Same
// mechanics as close(); the separate name documents intent at
// the call site.
inline void preempt() {
  if (!g_open) return;
  Serial.println("[menu] preempted");
  close();
}

// Cycle the selection by dir (+1 / -1), wrapping around and
// skipping disabled entries. Tail rows are always landable, so
// this always terminates.
inline void move(int dir) {
  if (!g_open || g_page) return;  // pages take onPageButton instead
  const int total = totalRows();
  int next = g_sel;
  do {
    next = (next + dir + total) % total;
  } while (!rowEnabled(next));
  g_sel = next;
  g_lastActivityAt = millis();
  draw(false);  // panel only; background already up (see draw())
}

// Centre press: run the selected entry. Tail rows switch lists
// (Settings / Back) or exit (Exit). A PAGE entry swaps the panel
// for its page. A stayOpen ACTION runs in place. Any other ACTION
// closes the menu (and repaints the face) BEFORE running, so an
// action that draws its own screen - battle search's Thinking
// face, say - simply paints over, and an action that draws
// nothing leaves a correct face behind.
inline void activate() {
  if (!g_open || g_page) return;
  int row = g_sel;
  Serial.printf("[menu] %s activate: %s\n",
                (g_list == LIST_SETTINGS) ? "settings" : "main",
                rowLabel(row));
  g_lastActivityAt = millis();
  if (row >= entryCount()) {
    if (row > entryCount()) {  // Exit, either list
      close();
      return;
    }
    if (g_list == LIST_MAIN) {  // Settings: down one level
      g_mainSel = g_sel;
      g_list = LIST_SETTINGS;
      g_sel = 0;
      while (g_sel < g_settingsCount && !rowEnabled(g_sel)) g_sel++;
    } else {  // Back: up one level, Settings re-selected
      g_list = LIST_MAIN;
      g_sel = g_mainSel;
    }
    draw();  // panel size changes: repaint the background too
    return;
  }
  const Entry& e = entryAt(row);
  if (e.drawPage) {
    g_page = true;
    if (g_drawBackground) g_drawBackground();
    if (g_tft) e.drawPage(*g_tft);
    return;
  }
  void (*action)() = e.action;
  if (e.stayOpen) {
    if (action) action();
    draw(false);  // same footprint; state label may have changed
    return;
  }
  close();
  if (action) action();
}

// Back from a page to the list that opened it, selection where it
// was (on the page's entry). Full draw() - the page may have
// painted outside the list panel's footprint, so the dimmed
// background repaints too; one repaint per return is fine.
inline void backToList() {
  if (!pageOpen()) return;
  g_page = false;
  g_lastActivityAt = millis();
  Serial.println("[menu] page -> list");
  draw();
}

// A button press while a page shows. Read-only pages: any press
// is Back. Interactive pages (pageButton set) claim what they
// want - Brightness takes Left/Right and declines OK, so OK is
// Back there too. Handled presses repaint the page only; the
// page panel is opaque and the dimmed background hasn't changed.
inline void onPageButton(bool left, bool ok, bool right) {
  if (!pageOpen()) return;
  const Entry& e = entryAt(g_sel);
  if (e.pageButton && e.pageButton(left, ok, right)) {
    g_lastActivityAt = millis();
    if (g_tft && e.drawPage) e.drawPage(*g_tft);
    return;
  }
  backToList();
}

// Call every loop(): the idle timeout - closes the whole menu
// from either list or from a page alike, so a page can never
// wedge the screen. (Navigation and activation are fed in from
// main.cpp's button handling.)
inline void loop() {
  if (g_open && millis() - g_lastActivityAt >= IDLE_TIMEOUT_MS) {
    Serial.println("[menu] idle timeout");
    close();
  }
}

}  // namespace Menu
