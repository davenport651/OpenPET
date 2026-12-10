# Menu sub-system — design as built (v3.4)

**Status: BUILT in firmware v3.4.0, 2026-12-10, at Marcus's
direction** ("build that one for real while I'm working"). Host-built
and compile-verified only — hardware verification is Marcus's flash
session, as with every release. Design proposed by Marcus
2026-12-10; details below are the as-built record, so the next
person can pick this up without re-deriving anything.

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
  core, so plugin entries can never displace it.
- **Idle timeout ~10 s** closes the menu back to the face. Menu
  activity counts as activity for the sleep timer.
- **Activation order:** the menu closes and the face repaints
  *before* the entry's action runs, so an action that draws its
  own screen (battle search's Thinking face) paints over cleanly,
  and one that draws nothing leaves a correct face behind. A held
  OK after activation does not reopen the menu; release first.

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
  battle owns the screen). Approval mode
  (`approval-token-design.md`) and the dead mood
  (`dead-mood-design.md`) will call the same point when they land;
  neither is built yet. The menu also refuses to open mid-battle.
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
};
bool addEntry(const Entry& e);
bool addEntry(const char* label, void (*action)());  // common case
```

- Table holds 8 plugin entries; Cancel is extra. Overflow drops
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
- **Sub-screens:** v1 entries are actions, not apps. The first
  consumer that needs a sub-screen (the OpenPET-Desk homelab
  detail pages are the expected one) should design the entry
  action to take over the screen and hand it back on cancel or
  timeout; the menu core needs a "screen owner" state at that
  point. Deliberately not built speculatively.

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

## Not verified without hardware

- Dimmed-background colours (byte-order reasoning is from the
  TFT_eSPI source in libdeps; if wrong, the background will look
  colour-swapped while the panel/text stay correct).
- Panel/row proportions and text legibility at arm's length.
- Gesture feel: 1 s hold to open, no auto-repeat while cycling.
