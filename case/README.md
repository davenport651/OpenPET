# OpenPET case v1.1 — landscape, human-friendly revision

Marcus feedback on v1 (Dec 22, 2026): "purely logical engineered,
not human friendly lol" — tall brick, screen lost in the lower
half, blank forehead, keychain loop in the face plane. v1 is
**rejected** (kept alongside for reference); v1.1 (`d5b67cb`) is the
approved fix list and Marcus approved its renders. **Prototype
phase: render-proven, not yet printed, several dimensions
estimated** (same UNVERIFIED flags as v1, below) — **caliper
verification pending; not print-ready until the assumed dims
(screen window ~20.5 mm, LED/USB-C/reset positions, charge module
~33×23×10 mm) are measured.** This v1.1 brick is the Release 1
case; the cone in `cone-concept-v5.md` (filed Dec 23) is a v5/v10
someday sidetrack, concept model only.

![front](preview-v1.1-front.jpg)
![exploded back](preview-v1.1-exploded.jpg)
![print layout](preview-v1.1-print.jpg)

## Envelope

**64.1 wide × 47.3 tall × 32 deep mm** (18500 default), landscape —
wider than tall like the Dec 11 concept. 6° lean-back shear adds
~5 mm to the footprint depth (37.0 mm front-bottom to back-top);
base stays flat, screen angles up on a desk. Keychain lug rises
~9 mm above the top-right corner. Brick-shaped, sits on a desk.

## Layout

- **Cell horizontal across the back/bottom** (18500 default,
  `cell_dia`/`cell_len` parametric: 18650 grows wider, 17350
  shrinks). Two saddle bands, open to the back for insertion,
  end stop + wire room at the right end.
- **Board up high on the left** — screen dominant in the upper
  face inside a recessed face panel, three big pill buttons below
  it (proud of the face, flange-retained, centres still the
  board's 7.5 mm pitch). Board sits on a base chin; its USB-C
  (programming) reaches the **bottom** wall through a tunnel.
- **Reset channel**: a cell across the back would block a reset
  pinhole, so the cell is offset right and a clear channel is kept
  at its left end, aligned with the reset button — back-plate
  pinhole, straight pin shot. This is why screen/buttons sit
  left-of-centre: deliberate PET-style asymmetry.
- **Piezo right of the screen**, recessed speaker panel + hex
  grille through the face. LED window top-right of the screen.
- **Charge module upper-back right** (J5019 TP4056+boost class,
  33×23×10 assumed), its USB-C exits the **right wall**. No
  engraved labels anywhere (v1's `USB`/`CHG>` are gone; the two
  ports are on different faces — bottom vs right wall).
- **Keychain lug through the top edge**, top-right corner,
  centred in depth, hole axis across the case. Toggle:
  `keychain_loop`.
- Generous 8 mm face-profile corner radii, 3 mm edge radii,
  recessed right face panel breaking up the grip area. Still
  push-fit, no grips, no two-tone, no screws.

## Parts / printing (0.4 mm nozzle)

`part` parameter: `"shell" | "back" | "buttons" | "all" |
"assembly"` (assembly is preview-only, ghost components;
`explode` pulls the back plate and buttons out).

- **Shell**: print **face down** — the print layout rotates out
  the lean so the face lies flat, walls up. The keychain lug
  prints as a vertical wall off the top edge; only its hole needs
  a short bridge, no supports (one small support nub under the
  hole if your slicer insists).
- **Back plate**: flat, friction lip up, push-fit. No screws.
- **Buttons**: 3 pills, cap down, stem up. Insert from inside:
  cap through the face slot, flange retains, stem to the board
  button. Contrasting filament optional.

Suggested: 0.2 mm layers, 3+ walls, 15% infill. `clearance`
(default **0.3 mm/side**) is the push-fit tuning knob for Matt's
printer. STLs alongside (`openpet-case-v1.1-{shell,back,buttons}.stl`,
model orientation with lean; `part="all"` is print-oriented).
All three verified manifold (every edge shared by exactly two
triangles).

## Measured vs estimated

Same basis as v1 (below): board 34.3×25.4 documented; button
pitch/offset, piezo Ø/depth, reset/LED zones from Marcus's ruler.
**Estimated — UNVERIFIED, flagged in the .scad:** screen window
size/position, LED exact spot, board USB-C x offset, reset x
offset (assumed left-of-centre to align the reset channel —
if the real reset is right-of-centre, mirror `reset_cx_off` and
the channel/board shift with it), piezo exact centre, charge
module dimensions + which edge its USB-C is on. Caliper checklist
at the bottom of this file still applies.

---

# OpenPET case v1 — parametric OpenSCAD prototype

Built Dec 22, 2026 from Marcus's rulings + ruler measurements.
**Prototype phase: render-proven, not yet printed, several dimensions
estimated.** See "Caliper-verify" below before trusting a print.

![front](preview-front.jpg)
![exploded back](preview-exploded.jpg)
![print layout](preview-print.jpg)

## Envelope

**37.6 wide × 63.9 tall × 35 deep mm** (18500 default), plus keychain
loop ~8 mm above the top-left corner. Brick-shaped, flat bottom,
sits on a desk.

## Layout

- **Board low in the front** — screen + 3 pill buttons through the
  face, board USB-C (data/programming, labelled `USB`) exits the
  **bottom** wall.
- **Charge module bay above the board** (J5019 TP4056+boost class,
  33×23×10 assumed) — its USB-C exits the **right wall**, labelled
  `CHG>` on the face. Two USB-C ports, labelled, per the design note.
- **Cell vertical behind everything, offset left** in a two-band
  saddle cradle with end stop. Default **18500 (18.4×50)**.
  18650: set `cell_len=65.2` (case grows taller). 17350:
  `cell_dia=17, cell_len=35` (case shrinks to board+module height).
- **Piezo pocket in the right column** beside the cell, sound holes
  out the right wall.
- **Reset pinhole** in the back plate, right column (clear of cell).
- **LED window** top-right of the face.
- **Keychain loop** top-left corner, in the face plane so it lies
  flat on the bed when printed face-down. Toggle: `keychain_loop`.

## Parts / printing (0.4 mm nozzle)

`part` parameter: `"shell" | "back" | "buttons" | "all" | "assembly"`
(assembly is preview-only, with ghost components; `explode` pulls
the back plate and buttons out).

- **Shell**: print **face down**, walls up. No supports. The
  cradle bands/ribs, board rails, module shelf all print as vertical
  walls or short bridges.
- **Back plate**: flat, friction lip up. Push-fit into the shell
  opening; lip ribs give the friction. No screws (v1 ruling).
- **Buttons**: 3 pills, cap down, stem up. Insert from inside:
  cap through the face slot, flange retains, stem reaches the board
  button. Print in a contrasting filament if you like — still a
  single-color case, buttons are separate parts.

Suggested: 0.2 mm layers, 3+ walls, 15% infill. `clearance`
(default **0.3 mm/side**) is the push-fit tuning knob: if the back
plate is sloppy or won't seat on Matt's printer, change that one
number and re-export. Print a fit-test first if filament matters:
the back plate alone against a shell slice tells you the clearance
in ~15 minutes.

STLs exported alongside (`openpet-case-v1-{shell,back,buttons}.stl`,
model orientation — rotate shell face-down / back lip-up in the
slicer, or use `part="all"` which is already print-oriented).
All three verified manifold (0 non-manifold edges).

## Measured vs estimated

**Measured / documented:**
- Board 34.3×25.4 mm (WEMOS docs), stack ~5 mm (Marcus ruler)
- Buttons 7.5 mm pitch, centres 7 mm below TFT lower edge (Marcus)
- Piezo Ø13, +10 mm depth, sticks out 5 mm right of board (Marcus)
- Reset 3–5 mm above bottom back side; LEDs top-right (Marcus)
- 18500 = 18.4×50 standard

**Estimated — UNVERIFIED, flagged in the .scad:**
- Screen window size 20.5 mm square and its position
  (`window_size`, `window_cx_off`, `button_z_from_board_bottom`)
- LED window exact spot (`led_off_x/z`)
- Board USB-C x offset (`usb_cx_off`, assumed centred)
- Reset button x position (`reset_cx_off`)
- Piezo exact height on the board (`piezo_z_from_board_top`)
- Charge module real dimensions + which edge its USB-C is on
  (`module_w/h/t`; assumed 33×23×10, USB-C on a short edge so it
  exits the right wall — if it's on the long edge, the bay rotates
  and the port exits the top)

## Caliper-verify before a real print

1. Visible TFT area size + offset from board left/top edges.
2. Button centres from board bottom edge; button cap height above
   board (sets pill stem length / travel).
3. USB-C centre offset from board left edge; connector depth.
4. Piezo centre position relative to board edges; confirm Ø/depth.
5. Charge module L×W×H, USB-C edge + offset, trim-pot height.
6. Board stack height properly (board+TFT+buttons), out of the
   taped case.
7. Reset button x position from board left edge.

Each maps to one named parameter at the top of
`openpet-case-v1.1.scad` (same names in v1) — measure, edit,
re-render. Still pending as of Dec 23, 2026.
