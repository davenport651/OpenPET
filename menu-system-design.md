# Menu sub-system — design as built (v3.4)

**Status: BUILT in firmware v3.4.0, 2026-12-10, at Marcus's
direction** ("build that one for real while I'm working"). About page
added v3.4.4 (same day, Marcus's spec). Design proposed by Marcus
2026-12-10; details below are the as-built record, so the next
person can pick this up without re-deriving anything. It has since
been hardware-used daily (through v3.4.30, Dec 23, 2026) — the
"not verified without hardware" list at the bottom is historical.

## Update v3.4.27–v3.4.30 (Dec 22–23, 2026) — read this first

The flat list below grew into two lists; where they conflict, this
section wins (canonical notes: the MENU BUILDER NOTES at the top of
`firmware-s3minipro/src/menu.h`):

- **Main:** Battle! / Gallery / Settings / Exit. **Settings:**
  Brightness (PWM GPIO33, 25–100%, NVS) / Mute (now persisted) /
  Wi-Fi (SSID, IP, full MAC as of v3.4.30, relay) / About / Back /
  Exit. (v3.4.29, `622e08a`; Gallery itself v3.4.27, `3b6868e`.)
- **"Cancel" is gone** (Marcus, Dec 22). **Back** = up one level,
  **Exit** = out to her face, from any depth; all menus vertical
  with the exits last, core-owned so entries can't displace them.
  Gallery card options use the same pair (Details / Replay jingle /
  Delete / Back / Exit as of v3.4.30).
- **Plugin menu homes** (Marcus, Dec 21; landed v3.4.29):
  `Menu::addEntry` = main menu (things you DO),
  `Menu::addSettingsEntry` = Settings (things you CONFIGURE or
  inspect). This is the plugin seam — the plugin system itself is
  **not implemented yet** (next step per Marcus Dec 22: extract
  battles + implement it, then alarm as first new module).
- Entry flavours gained `stayOpen` (action + stay in list, e.g. the
  Mute toggle) and `pageButton` (interactive pages claiming
  Left/Right, e.g. Brightness; OK = Back). Visible rows: 6.
- The authorize prompt (v3.4.24) now uses `Menu::preempt()` for
  real; the dead mood still doesn't exist and will call it when built.

## The idea (Marcus, 2026-12-10)

> "A lot of these uses would benefit from having a menu sub-system
> built into the ROM, with each plugin having the option to add a
> menu option to the list. Probably a long center press blurs the
> background (or grabs a 'mood' photo for 'menubg') and opens a
> small set of either icons or words. You cycle through the options
> with left and right button presses; center press to activate. The
> obvious first choices for the menu are 'Battle!' and 'Cancel'."

Context: the same day's Claude/Grok/Gemini brainstorm panel on
practical OpenPET uses (approval token, status lamp, homelab
annunciator, alarm clock…) — most of them eventually want a local
launcher. This is that launcher, built before the uses arrive.

## Gesture change (the one breaking change)

- **Hold OK ~1 s now opens the menu.** It no longer toggles battle
  search directly. One gesture, one meaning.
- Battle search is the menu's first entry, default-highlighted:
  hold OK, tap OK, searching — one extra press over v3.3.
- While a search runs, the entry reads **"Stop search"** and
  selecting it cancels (user-cancel: no grumpy face, the existing
  rule). The old toggle survives as a menu choice.
- Short presses outside the menu are **unchanged**: green dot,
  PetLink `button` event, wake-from-sleep. The press-down that
  begins the opening hold also still fires its dot/event before
  the menu opens at ~1 s, exactly as it did when the hold toggled
  battle search.

## Behaviour as built

- **Background:** the current face, dimmed to ~45% and desaturated
  ~60% toward grey (not blurred — dimming is one pass, keeps her
  recognizable, and a `menu_bg` pack asset can come later via the
  named-asset manifest). Link/BT badges repaint bright on top;
  they are status, not scenery.
- **Panel:** dark rounded panel centred on the dimmed face, one
  text row per entry (TFT_eSPI font 2, shrinking to font 1 for
  over-wide labels), selection on a green highlight bar (the
  button-dot green). Up to 5 rows visible; the window scrolls to
  keep the selection on screen, with triangle markers for
  more-above/below.
- **Navigation:** left/right cycle with wrap-around, skipping
  disabled entries; centre activates. No auto-repeat on held
  buttons in v1. Navigation presses are consumed by the menu —
  **no PetLink button events, no feedback dots** while it is open.
- **Cancel** is always the last entry and is owned by the menu
  core, so plugin entries can never displace it. *(Superseded
  v3.4.29: Cancel retired; core-owned tails are Settings/Exit on
  main, Back/Exit in Settings — see update above.)*
- **Idle timeout ~10 s** closes the menu back to the face. Menu
  activity counts as activity for the sleep timer.
- **Activation order:** the menu closes and the face repaints
  *before* the entry's action runs, so an action that draws its
  own screen (battle search's Thinking face) paints over cleanly,
  and one that draws nothing leaves a correct face behind. A held
  OK after activation does not reopen the menu; release first.
- **About page (v3.4.4):** the list then read Battle! / About /
  Cancel *(About now lives in Settings; see update above)*. About is a *page entry*: activation keeps the menu open
  and swaps the panel for a card showing the boot splash text
  (OpenPET / device name / version / panel / IMU) over the same
  dimmed face. **Any button returns to the list** with the
  selection still on About; the ~10 s idle timeout closes the
  whole menu from the page. Chosen over return-to-face because
  About is a glance-and-go-back screen — the menu is where you
  came from, and Cancel/idle are right there if you're done.

## Layer priority

While open, the menu is the **topmost local UI**:

- Agent-pushed moods/postcards arriving mid-menu update the mood
  engine's state normally, but painting is suppressed
  (`drawCurrentFace()` stands down while `Menu::isOpen()`), so
  they show when the menu closes. Local IMU reactions and serial
  mood commands behave the same way. Nothing is lost; it waits
  underneath, per the existing layering rules.
- **Preemption point:** `Menu::preempt()` closes the menu without
  running anything, for a higher-priority screen taking over. The
  battle sprite script uses it today (a partner found while the
  menu is open over the Thinking face closes the menu and the
  battle owns the screen). The authorize prompt (v3.4.24) calls the
  same point today; the dead mood (`dead-mood-design.md`, not built)
  will when it lands. The menu also refuses to open mid-battle.
- Status-badge repaints (link icon, BT pulse) stand down while the
  menu is open; close repaints everything.

## Entry registration API (the plugin seam)

`firmware-s3minipro/src/menu.h`, namespace `Menu`. A module
registers during `setup()`:

```cpp
struct Entry {
  const char* label;           // static label (ignored if labelFn set)
  const char* (*labelFn)();    // dynamic label, asked at draw time
  void (*action)();            // run on activation (menu already closed)
  const char* iconAsset;       // FUTURE: named-asset manifest name
  bool (*enabled)();           // nullptr = always; disabled = greyed + skipped
  void (*drawPage)(TFT_eSPI&); // PAGE entry: swap panel for this page
                               // instead of closing (action ignored)
};
bool addEntry(const Entry& e);
bool addEntry(const char* label, void (*action)());  // common case
bool addSettingsEntry(const Entry& e);  // v3.4.29: Settings home
```

- Each list's table holds 8 registered entries; the core tails
  (Settings/Exit, Back/Exit) are extra. Overflow drops
  the entry with a Serial log line rather than corrupting the list.
- This is the seam the plugin system (`plugin-system-design.md`)
  plugs into: a compiled-in module declares its menu entry the
  same way it declares required theme-pack assets, and the
  configurator links the set. Nothing in menu core changes when a
  module adds an entry.
- `iconAsset` is carried but unused in v1 (text list). When packs
  gain the named-asset manifest, an entry may name an icon
  (e.g. `"menu_battle"`) and the renderer draws it beside the
  label, falling back to text-only when the pack lacks it — the
  same fallback rule as moods. Registering code written today
  keeps compiling.
- **Sub-screens (built v3.4.4, first consumer: About):** a page
  entry carries `drawPage` instead of an action. Activation
  repaints the dimmed background and calls `drawPage(tft)`; the
  menu stays open underneath (`Menu::pageOpen()`), so painting
  suppression, badge stand-down, battle `preempt()`, and the idle
  timeout all apply to the page with no new state machine — a
  page is a sub-state of menu-open, not a separate screen owner.
  Any button returns to the list (`Menu::backToList()`, full
  repaint since a page may paint outside the list panel's
  footprint). The OpenPET-Desk homelab detail pages are the
  expected next consumer; if a page ever needs its own button
  semantics (scrolling, multipage), that is the point to grow
  this seam — About deliberately doesn't.

## Implementation notes (for whoever touches this next)

- `src/menu.h` owns state, rendering, navigation, timeout.
  `main.cpp` owns the background and repaint hooks
  (`Menu::init(tft, drawMenuBackground, redraw)`), button routing,
  and entry registration. Battle's entry is registered in
  `setup()` with a dynamic label (`battleMenuLabel()`).
- Background rendering goes through a 128×128 `TFT_eSprite` kept
  for the device's lifetime (32 KB). Both face sources land in
  sprite RAM in the same byte order (high byte first): pack frames
  are read straight into the sprite buffer via the new
  `ThemePack::readFrame()`; the built-in face is drawn with
  primitives, which store into sprite RAM in that order. One dim
  pass over the buffer, one `pushSprite`. If the sprite can't be
  allocated, the background degrades to a plain dark backdrop and
  the menu still works.
- `TFT_eSPI::pushImage` is **not virtual** — passing a sprite as
  `TFT_eSPI&` to pack-frame drawing would write to the physical
  panel, not the sprite. That is why `readFrame()` exists; do not
  "simplify" the background path into `drawExtraFrame(sprite, …)`.
- `currentFrameIndex()` in main.cpp mirrors `drawCurrentFace()`'s
  display order (walk frame / postcard slot / mood portrait /
  drawn face). If display order changes, change both.

## Decisions made in the build (spec didn't settle these)

1. Dim+desaturate instead of blur (agreed in discussion; cheaper,
   face stays recognizable).
2. Menu refuses to open during the battle sprite script, and
   preempts if a battle starts while it is open.
3. Opening press-down still fires its dot/event (continuity with
   v3.3's hold behaviour); navigation presses never do.
4. Disabled-entry support (`enabled` predicate, greyed + skipped)
   included now because the registration struct is the public seam
   — adding the field later would churn every registrant.
5. Scrolling window (5 rows) implemented now, same reason: entry
   count will grow and the renderer shouldn't need a rewrite then.

## Not verified without hardware (historical, Dec 10 — since hardware-used)

- Dimmed-background colours (byte-order reasoning is from the
  TFT_eSPI source in libdeps; if wrong, the background will look
  colour-swapped while the panel/text stay correct).
- Panel/row proportions and text legibility at arm's length.
- Gesture feel: 1 s hold to open, no auto-repeat while cycling.
