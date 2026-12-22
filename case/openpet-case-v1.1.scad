// =====================================================================
//  OpenPET case v1.1 - parametric OpenSCAD (prototype, Dec 22, 2026)
// ---------------------------------------------------------------------
//  Marcus feedback on v1: "purely logical engineered, not human
//  friendly" - tall brick, screen lost in the lower half, blank
//  forehead, keychain loop in the face plane. v1.1 fixes, all
//  approved by Marcus Dec 22:
//    1. LANDSCAPE brick, wider than tall (Dec 11 concept proportions).
//       Cell horizontal across the back/bottom, board up high on the
//       left, screen dominant in the upper face, buttons below it.
//       Charge module upper-back on the right, piezo/speaker grille
//       right of the screen. No blank forehead, no engraved labels.
//    2. Generous corner radii (8 mm face profile) + 6 deg lean-back
//       shear: flat stable base, screen angles up at you on a desk.
//    3. Keychain lug through the TOP EDGE (centred in depth at the
//       top-right corner), not the face plane.
//    4. Bigger pill buttons, proud of the face (centres still the
//       board's 7.5 mm pitch; caps are taller/wider, flange-retained).
//  Unchanged rulings: push-fit single print + back plate + 3 pill
//  inserts, NO grips, NO two-tone, 0.4 mm nozzle, clearance knob.
//
//  Reset access: the cell lying across the back would block a reset
//  pinhole, so the cell is offset right and a clear channel is kept
//  at the left end, aligned with the reset button (back-plate
//  pinhole -> straight pin shot to the board). That channel is also
//  why the board/screen sit left-of-centre - deliberate asymmetry,
//  PET-style: screen+buttons left, speaker right, loop top-right.
//
//  Print orientation (0.4 mm nozzle):
//    - shell:   face DOWN (print layout rotates out the lean), walls
//               up. Keychain lug prints as a vertical wall; only the
//               lug hole needs a short bridge - no supports, or one
//               small support nub under the hole if your slicer asks.
//    - back:    flat, lip up. No supports.
//    - buttons: cap down, stem up. Print 3 (one file, three pills).
//
//  UNVERIFIED dimensions flagged inline - estimates from ruler
//  measurements of the taped unit, caliper-check before trusting a
//  print (see README.md).
// =====================================================================

/* [Part selection] */
// "shell" | "back" | "buttons" | "all" (print layout) | "assembly" (preview only)
part = "all";
show_components = true;   // assembly ghost board / cell / module / piezo
explode = 0;              // mm to pull back plate + buttons out in assembly
keychain_loop = true;

/* [Fit / form] */
clearance = 0.3;          // push-fit clearance per side: 0.2 tight, 0.3 start, 0.45 loose
wall = 2.0;
corner_r = 8;             // face-profile corner radius (generous, v1.1)
edge_r = 3;               // front/back edge radius
lean_deg = 6;             // lean-back shear: flat base, screen angles up

/* [Board - LOLIN S3 Mini Pro] */
board_w = 25.4;           // WEMOS docs
board_h = 34.3;           // WEMOS docs
board_stack = 5;          // Marcus ruler, approx
board_raise = 4;          // board lifted on a base chin; USB-C tunnel below it
window_size = 20.5;       // UNVERIFIED visible TFT area
window_cx_off = 0;        // UNVERIFIED window centre offset from board centre
button_pitch = 7.5;       // Marcus: centre-to-centre
button_below_window = 7;  // Marcus: window lower edge -> button centres
button_z_from_board_bottom = 5.5; // UNVERIFIED
led_off_x = 11.8;         // UNVERIFIED exact spot, top-right of board
led_off_z = -3;           // from board top edge
usb_cx_off = 0;           // UNVERIFIED board USB-C x offset from board centre
reset_z_from_board_bottom = 4;    // Marcus: 3-5 mm above bottom back side
reset_cx_off = -9.5;      // UNVERIFIED - assumed left-of-centre, aligns reset channel

/* [Piezo] */
piezo_dia = 13;           // Marcus ruler
piezo_depth = 10;         // Marcus: adds ~10 mm depth at its spot
piezo_cx_off = 18;        // UNVERIFIED centre offset from board centre (right of screen)
piezo_z_from_board_top = 9; // UNVERIFIED exact spot

/* [Cell - 18500 default, horizontal across back/bottom] */
// 18500: 18.4 x 50 | 18650: 18.4 x 65.2 | 17350: 17 x 35. Change these two only.
cell_dia = 18.4;
cell_len = 50;
reset_channel = 7;        // clear channel at left end of cell for reset pin
cell_wire_room = 2.5;     // tabs/leads at right end

/* [Charge module - J5019 TP4056+boost class] */
module_w = 33;            // UNVERIFIED vs Marcus's boards
module_h = 23;
module_t = 10;            // thickness incl. components / trim pot

/* [Derived envelope - do not edit] */
inner_w = max(cell_len + reset_channel + cell_wire_room,
              module_w + 24, board_w + 30) + 2*clearance;
W = inner_w + 2*wall;
inner_h = max(board_h + board_raise, cell_dia + module_h + 1.3) + 2*clearance;
H = inner_h + 2*wall;
D = wall + 9 + cell_dia + 2*clearance + wall;  // base depth (lean adds on top)
lean_k = tan(lean_deg);
D_envelope = D + lean_k * H;                   // front-bottom to back-top

board_cx = -inner_w/2 + reset_channel/2 - reset_cx_off;    // screen left-of-centre (see header)
board_z0 = wall + board_raise;                 // board bottom edge (USB tunnel below)
board_y0 = wall + 3;                           // board front face (room for pill flanges)
button_z = board_z0 + button_z_from_board_bottom;
window_cz = button_z + button_below_window + window_size/2;
cell_x0 = -inner_w/2 + reset_channel;          // cell left end (reset channel left of it)
cell_cy = D - wall - clearance - cell_dia/2;
cell_cz = wall + clearance + cell_dia/2;
module_cx = inner_w/2 - module_w/2 - 0.5;      // upper-back right
module_y0 = D - wall - module_t;
module_z0 = wall + cell_dia + 1.6;             // just above the cell
piezo_cx = board_cx + piezo_cx_off;
piezo_cz = board_z0 + board_h - piezo_z_from_board_top;
piezo_cy = board_y0 + board_stack + piezo_depth/2;
reset_x = board_cx + reset_cx_off;
reset_z = board_z0 + reset_z_from_board_bottom;

$fn = 40;

// ---- helpers ---------------------------------------------------------
// Rounded box: w=x, h=z, d=y; centred x, base z=0, front y=0.
// Face-profile radius corner_r, front/back edge radius edge_r.
module rounded_body(w, h, d) {
  intersection() {
    hull() for (sx=[-1,1], sz=[0,1])
      translate([sx*(w/2-corner_r), 0, corner_r + sz*(h-2*corner_r)])
        rotate([-90,0,0]) cylinder(r=corner_r, h=d);
    hull() for (sx=[-1,1], sy=[0,1], sz=[0,1])
      translate([sx*(w/2-edge_r), edge_r + sy*(d-2*edge_r),
                 edge_r + sz*(h-2*edge_r)])
        sphere(r=edge_r);
  }
}
module rbox(w, h, d, r) { // centred x/z, y from 0..d
  hull() for (sx=[-1,1], sz=[-1,1])
    translate([sx*(w/2-r), 0, sz*(h/2-r)]) rotate([-90,0,0]) cylinder(r=r, h=d);
}
// Lean-back shear: top shifts +y (back), base stays flat.
module lean() {
  multmatrix([[1,0,0,0],[0,1,lean_k,0],[0,0,1,0],[0,0,0,1]]) children();
}

// ---- front shell (pre-lean coordinates) ------------------------------
module shell_raw() {
  difference() {
    union() {
      // outer body minus open-back cavity
      difference() {
        rounded_body(W, H, D);
        translate([0, wall, wall])
          rounded_body(inner_w, inner_h, D);
      }
      // board pocket: side rails + split bottom ledge (USB tunnel gap)
      for (sx=[-1,1])
        translate([board_cx + sx*(board_w/2+clearance) - (sx<0?1.6:0),
                   wall, board_z0])
          cube([1.6, board_y0+board_stack-wall+1, board_h]);
      for (seg=[[-board_w/2, usb_cx_off-5.5],[usb_cx_off+5.5, board_w/2]])
        translate([board_cx+seg[0], wall, board_z0-1.6])
          cube([seg[1]-seg[0], board_y0+board_stack-wall+1, 1.6]);
      // board top retaining tab
      translate([board_cx-board_w/2, wall, board_z0+board_h])
        cube([board_w, board_y0-wall+1, 1.6]);
      // cell cradle: two saddle bands (open to back for insertion)
      for (fx=[0.22, 0.78])
        translate([cell_x0 + fx*cell_len, cell_cy, cell_cz])
          rotate([0,90,0])
            difference() {
              cylinder(r=cell_dia/2+1.6, h=5, center=true);
              cylinder(r=cell_dia/2+clearance, h=5.2, center=true);
              translate([0, cell_dia/2+2, 0])
                cube([cell_dia+6, cell_dia, 5.2], center=true);
            }
      // cradle feet to bottom wall
      for (fx=[0.22, 0.78])
        translate([cell_x0 + fx*cell_len - 2.5, cell_cy-0.8, wall])
          cube([5, 1.6, cell_cz-wall]);
      // cell right end stop (wire room beyond it)
      translate([cell_x0+cell_len+clearance, cell_cy-cell_dia/2, wall])
        cube([1.6, cell_dia, cell_dia/2+2]);
      // charge module bay: bottom ledges + right rail (upper-back)
      for (fx=[0.08, 0.92])
        translate([module_cx-module_w/2 + fx*module_w - 3, module_y0,
                   module_z0-1.6])
          cube([6, module_t, 1.6]);
      translate([module_cx+module_w/2+clearance, module_y0, module_z0])
        cube([1.6, module_t, module_h]);
      translate([module_cx-module_w/2-clearance-1.6, module_y0, module_z0])
        cube([1.6, module_t, module_h]);
      // piezo pocket ring (right of screen) + support post
      translate([piezo_cx, piezo_cy, piezo_cz]) rotate([90,0,0])
        difference() {
          cylinder(r=piezo_dia/2+1.6, h=piezo_depth, center=true);
          cylinder(r=piezo_dia/2+clearance, h=piezo_depth+0.2, center=true);
        }
      translate([piezo_cx-0.8, piezo_cy-0.8, module_z0])
        cube([1.6, 1.6, piezo_cz-piezo_dia/2-module_z0]);
      // keychain lug through the TOP EDGE, top-right corner,
      // centred in depth. Plate in the YZ plane, hole axis x.
      if (keychain_loop) {
        lug_x = W/2 - 8;
        difference() {
          hull() {
            translate([lug_x, D/2, H-3]) rotate([0,90,0])
              cylinder(r=7, h=4.2, center=true);
            translate([lug_x, D/2, H+4.5]) rotate([0,90,0])
              cylinder(r=5.2, h=4.2, center=true);
          }
          translate([lug_x, D/2, H+4.5]) rotate([0,90,0])
            cylinder(r=2.75, h=4.6, center=true);
        }
      }
    }
    // recessed face panel (screen + buttons zone, shallow groove)
    translate([board_cx, -0.1, (window_cz+button_z)/2 + 3])
      rbox(30, 34, 0.8, 6);
    // recessed right face panel (breaks up the blank grip area)
    translate([17, -0.1, 24]) rbox(24, 32, 0.7, 6);
    // screen window
    translate([board_cx+window_cx_off, -1, window_cz])
      rbox(window_size, window_size, board_y0+1, 2);
    // button slots (big pill caps pass from front, flange retains)
    for (i=[-1,0,1])
      translate([board_cx + i*button_pitch, -1, button_z])
        rbox(6.8, 5.2, wall+2, 2.5);
    // LED window, top-right of screen
    translate([board_cx+led_off_x, -1, board_z0+board_h+led_off_z])
      rbox(3, 2.5, board_y0+1, 1.2);
    // recessed speaker panel + grille hex cluster at the piezo
    translate([piezo_cx, -0.1, piezo_cz]) rotate([-90,0,0])
      cylinder(r=8.5, h=0.8);
    for (p=[[0,0],[3.4,0],[-3.4,0],[1.7,3],[-1.7,3],[1.7,-3],[-1.7,-3]])
      translate([piezo_cx+p[0], -1, piezo_cz+p[1]])
        rotate([-90,0,0]) cylinder(r=1.1, h=wall+2);
    // board USB-C tunnel through the base chin to the bottom wall
    translate([board_cx+usb_cx_off-5.25, wall+0.5, -1])
      cube([10.5, board_y0+board_stack-wall, board_z0+1]);
    // charge USB-C through the right wall at the module bay
    translate([W/2-wall-1, module_y0+module_t/2-5,
               module_z0+module_h/2-2.25])
      cube([wall+2, 10, 4.5]);
  }
}
module shell() { lean() shell_raw(); }

// ---- push-fit back plate (pre-lean, then sheared to match) -----------
module back_raw() {
  lip_d = 6;
  difference() {
    union() {
      translate([0, D-wall, 0]) rounded_body(W, H, wall);
      translate([0, D-wall-lip_d, wall+clearance])
        difference() {
          rounded_body(inner_w-2*clearance, inner_h-2*clearance, lip_d);
          translate([0, -1, 1.6])
            rounded_body(inner_w-2*clearance-3.2,
                         inner_h-2*clearance-3.2, lip_d+2);
        }
      for (sx=[-1,1], fz=[0.25,0.5,0.75])
        translate([sx*(inner_w/2-clearance-0.4), D-wall-lip_d/2,
                   wall + fz*inner_h])
          cube([0.8, lip_d-1, 6], center=true);
    }
    // reset pinhole - aligned with the clear channel left of the cell
    translate([reset_x, D-wall-8, reset_z])
      rotate([-90,0,0]) cylinder(r=1.6, h=10);
  }
}
module back_plate() { lean() back_raw(); }

// ---- pill buttons (print 3) - bigger, proud of the face --------------
module pill_button() {
  // modelled cap-front at y=-2.6 (proud), flange behind face, stem back
  union() {
    translate([0, -2.6, 0]) rbox(6.6, 5.0, 3.4, 2.4);   // cap
    translate([0, 0.8, 0])  rbox(7.2, 6.0, 1.2, 2.8);   // retaining flange
    translate([0, 2.0, 0])  rotate([-90,0,0])
      cylinder(r=1.6, h=2.6);                            // stem to board button
  }
}
module buttons_print() {
  for (i=[0,1,2])
    translate([i*11-11, 0, 2.6]) rotate([90,0,0]) pill_button();
}

// ---- ghost components (assembly preview only, pre-lean) --------------
module components_raw() {
  color([0.15,0.5,0.25,0.85]) // board
    translate([board_cx-board_w/2, board_y0, board_z0])
      cube([board_w, board_stack, board_h]);
  color([0.1,0.1,0.12,0.95]) // screen
    translate([board_cx-window_size/2, board_y0-0.6, window_cz-window_size/2])
      cube([window_size, 0.6, window_size]);
  color([0.85,0.55,0.1,0.95]) // cell, horizontal across back/bottom
    translate([cell_x0, cell_cy, cell_cz]) rotate([0,90,0])
      cylinder(r=cell_dia/2, h=cell_len);
  color([0.2,0.35,0.8,0.85]) // charge module, upper-back right
    translate([module_cx-module_w/2, module_y0, module_z0])
      cube([module_w, module_t, module_h]);
  color([0.6,0.6,0.65,0.95]) // piezo, right of screen
    translate([piezo_cx, piezo_cy, piezo_cz]) rotate([90,0,0])
      cylinder(r=piezo_dia/2, h=piezo_depth, center=true);
}

// ---- part dispatch -----------------------------------------------------
if (part == "shell") shell();
else if (part == "back") back_plate();
else if (part == "buttons") buttons_print();
else if (part == "assembly") {
  color([0.45,0.62,0.85]) shell();
  translate([0, explode, 0]) color([0.55,0.7,0.9]) back_plate();
  lean() for (i=[-1,0,1])
    translate([board_cx+i*button_pitch, wall-0.8-explode*0.6, button_z])
      color([0.95,0.8,0.55]) pill_button();
  if (show_components) lean() components_raw();
} else { // "all" - print layout: shell face-down (lean rotated out),
         // back flat lip-up, buttons cap-down
  translate([-W/2-6, H/2, 0]) rotate([90+lean_deg,0,0]) shell();
  translate([W/2+10, 0, D]) rotate([lean_deg-90,0,0]) back_plate();
  translate([-W/2-6, -H/2-12, 0]) buttons_print();
}

echo(str("ENVELOPE W x H x D(base) = ", W, " x ", H, " x ", D,
         " mm; depth incl. lean = ", D_envelope, " mm"));
