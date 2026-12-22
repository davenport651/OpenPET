// =====================================================================
//  OpenPET case v1 - parametric OpenSCAD (prototype, Dec 22, 2026)
// ---------------------------------------------------------------------
//  Marcus's v1 ruling: push-fit, NO grips, NO two-tone. Single print
//  (front shell) + push-fit back plate + 3 insert pill buttons.
//  Keychain loop at the top corner. Brick-shaped, sits on a desk.
//  Small/basic version of the Dec 11 preferred concept; screws,
//  two-tone and translucent grips are later versions.
//
//  Layout (front view, screen facing you):
//    - LOLIN S3 Mini Pro low in the front, USB-C exits the BOTTOM
//      (programming/data port), buttons + screen through the face.
//    - Charge+boost module bay in the front ABOVE the board; its
//      USB-C exits the RIGHT wall (charge port - label it! two
//      USB-C ports on one device WILL get confused at midnight).
//    - Cell vertical behind everything, offset LEFT; piezo pocket
//      in the right column beside the cell, sound holes out the
//      right wall. Reset pinhole in the back plate (right column,
//      clear of the cell).
//
//  Print orientation (0.4 mm nozzle):
//    - shell:   face DOWN on the bed, walls up. No supports.
//    - back:    flat on the bed, lip up. No supports.
//    - buttons: cap down, stem up. Print 3 (one file, three pills).
//
//  UNVERIFIED dimensions are flagged inline - they are estimates
//  from ruler measurements of the taped-together unit and MUST be
//  caliper-checked before trusting a print (see README.md).
// =====================================================================

/* [Part selection] */
// "shell" | "back" | "buttons" | "all" (print layout) | "assembly" (preview only, not printable)
part = "all";
// Assembly preview extras (ignored for printable parts)
show_components = true;   // ghost board / cell / module / piezo
explode = 0;              // mm to pull back plate + buttons out in assembly view
keychain_loop = true;

/* [Fit] */
// Push-fit clearance per side. Tune for your printer: 0.2 tight, 0.3 starting point, 0.45 loose.
clearance = 0.3;
wall = 2.0;               // shell wall / face thickness (5 perimeters @0.4 nozzle-ish)
corner_r = 4;             // outer corner radius

/* [Board - LOLIN S3 Mini Pro] */
board_w = 25.4;           // WEMOS docs
board_h = 34.3;           // WEMOS docs
board_stack = 5;          // Marcus ruler, approx (board+TFT+buttons)
// Screen window: ~20-21.5mm square. UNVERIFIED size + position.
window_size = 20.5;       // UNVERIFIED - caliper the visible TFT area
window_cx_off = 0;        // UNVERIFIED - window centre offset from board centre, x
// Buttons: 7.5mm centre-to-centre (Marcus), centres 7mm below TFT lower edge (Marcus).
button_pitch = 7.5;
button_below_window = 7;  // window lower edge -> button centres
button_z_from_board_bottom = 5.5; // UNVERIFIED - sets window height on the board
// LED window, top-right of board (Marcus). UNVERIFIED exact spot.
led_off_x = 11.8;          // from board centre
led_off_z = -3;           // from board top edge
// Board USB-C: exits bottom wall. UNVERIFIED x offset from board centre.
usb_cx_off = 0;
// Reset button: 3-5mm above bottom back side (Marcus). Pinhole in back plate.
reset_z_from_board_bottom = 4;
reset_cx_off = 8;         // UNVERIFIED - keep in right column, clear of cell

/* [Piezo] */
piezo_dia = 13;           // Marcus ruler
piezo_depth = 10;         // Marcus: adds ~10mm depth at its spot
piezo_stickout = 5;       // Marcus: ~5mm off right side of board
piezo_z_from_board_top = 9; // UNVERIFIED exact spot

/* [Cell - 18500 default] */
// 18500: 18.4 x 50 | 18650: 18.4 x 65.2 | 17350: 17 x 35. Change these two only.
cell_dia = 18.4;
cell_len = 50;
cell_wire_room = 4;       // space above cell for tabs/leads

/* [Charge module - J5019 TP4056+boost class] */
module_w = 33;            // vendor listings, UNVERIFIED vs Marcus's boards
module_h = 23;
module_t = 10;            // thickness incl. components / trim pot

/* [Derived envelope - do not edit] */
front_zone = max(board_stack, module_t) + 1;        // depth of front compartment
inner_w = max(module_w, board_w + piezo_stickout) + 2*clearance;
W = inner_w + 2*wall;
stack_h = board_h + 2 + module_h;                   // board + gap + module
inner_h = max(stack_h, cell_len + cell_wire_room) + 2*clearance;
H = inner_h + 2*wall;
D = wall + front_zone + 1 + cell_dia + 2*clearance + wall; // front wall..back plate face

board_cx = -piezo_stickout/2;                       // board+piezo centred as a unit
board_z0 = wall + clearance;                        // board bottom edge
board_y0 = wall + 0.5;                              // board front face
button_z = board_z0 + button_z_from_board_bottom;
window_cz = button_z + button_below_window + window_size/2;
module_z0 = board_z0 + board_h + 2;                 // module bay bottom
cell_cx = -inner_w/2 + cell_dia/2 + 0.5;            // cell offset left
cell_cy = wall + front_zone + 1 + cell_dia/2 + clearance;
cell_z0 = wall + clearance;
piezo_cx = inner_w/2 - piezo_dia/2 - 0.5;           // piezo right column
piezo_cz = board_z0 + board_h - piezo_z_from_board_top;
piezo_cy = board_y0 + board_stack + piezo_depth/2;

$fn = 48;

// ---- helpers ---------------------------------------------------------
module rounded_prism(w, h, d, r) {
  // w=x, h=z (vertical), d=y (depth), centred x, base z=0, front y=0
  hull() for (sx = [-1,1], sz = [0,1])
    translate([sx*(w/2-r), 0, r + sz*(h-2*r)])
      rotate([-90,0,0]) cylinder(r=r, h=d);
}
module rbox(w, h, d, r) { // centred x/z, y from 0..d
  hull() for (sx=[-1,1], sz=[-1,1])
    translate([sx*(w/2-r), 0, sz*(h/2-r)]) rotate([-90,0,0]) cylinder(r=r, h=d);
}

// ---- front shell -----------------------------------------------------
module shell() {
  difference() {
    union() {
      // outer body minus open-back cavity
      difference() {
        rounded_prism(W, H, D, corner_r);
        translate([0, wall, wall])
          rounded_prism(inner_w, inner_h, D, max(1, corner_r-wall));
      }
      // board side rails + bottom ledge + top retaining tabs
      for (sx=[-1,1])
        translate([board_cx + sx*(board_w/2+clearance) - (sx<0?1.6:0),
                   wall, board_z0])
          cube([1.6, board_stack+1.5, board_h]);
      translate([board_cx-board_w/2, wall, board_z0-1.6])
        cube([board_w, board_stack+1.5, 1.6]);
      // module bay shelf + side rails
      translate([-module_w/2, wall, module_z0-1.6])
        cube([module_w, module_t+1, 1.6]);
      for (sx=[-1,1])
        translate([sx*(module_w/2+clearance) - (sx<0?1.6:0), wall, module_z0])
          cube([1.6, module_t+1, module_h]);
      // cell cradle: two saddle bands + bottom end stop
      for (fz=[0.18, 0.78])
        translate([cell_cx, cell_cy, cell_z0 + fz*cell_len])
          difference() {
            cylinder(r=cell_dia/2+1.6, h=5, center=true);
            cylinder(r=cell_dia/2+clearance, h=5.2, center=true);
            translate([0, cell_dia/2+2, 0]) cube([cell_dia+6, cell_dia, 5.2], center=true);
          }
      // cradle band support ribs to right wall
      for (fz=[0.18, 0.78])
        translate([cell_cx+cell_dia/2, cell_cy-0.8, cell_z0 + fz*cell_len - 2.5])
          cube([inner_w/2-(cell_cx+cell_dia/2), 1.6, 5]);
      translate([cell_cx-cell_dia/2-1.6, cell_cy-cell_dia/2-1.6, cell_z0-1.6])
        cube([cell_dia+3.2, cell_dia/2+1.6, 1.6]);
      // piezo pocket ring (right column)
      translate([piezo_cx, piezo_cy, piezo_cz]) rotate([90,0,0])
        difference() {
          cylinder(r=piezo_dia/2+1.6, h=piezo_depth, center=true);
          cylinder(r=piezo_dia/2+clearance, h=piezo_depth+0.2, center=true);
        }
      // keychain loop, top-left corner, in the face plane
      if (keychain_loop)
        translate([-W/2+corner_r, 1.8, H+2.8]) // front plane: lies flat on bed when face-down
          rotate([90,0,0])
            difference() {
              cylinder(r=5, h=3.2, center=true);
              cylinder(r=2.6, h=3.4, center=true);
            }
    }
    // screen window
    translate([board_cx+window_cx_off, -1, window_cz])
      rbox(window_size, window_size, wall+2, 2);
    // button slots (pill caps pass from front, flange retains)
    for (i=[-1,0,1])
      translate([board_cx + i*button_pitch, -1, button_z])
        rbox(6.6, 4.6, wall+2, 2.2);
    // LED window top-right
    translate([board_cx+led_off_x, -1, board_z0+board_h+led_off_z])
      rbox(3, 2.5, wall+2, 1.2);
    // board USB-C through bottom wall
    translate([board_cx+usb_cx_off-5.25, wall-0.5, -1])
      cube([10.5, board_stack+3.5, wall+2]);
    // charge USB-C through right wall at module bay
    translate([W/2-wall-1, wall+module_t/2-5, module_z0+module_h/2-2.25])
      cube([wall+2, 10, 4.5]);
    // piezo sound holes out the right wall
    for (dz=[-3.2,0,3.2], dy=[-3.2,0,3.2])
      translate([W/2-wall-1, piezo_cy+dy, piezo_cz+dz])
        rotate([0,90,0]) cylinder(r=1, h=wall+2);
    // embossed labels (recessed text, front face)
    translate([-W/2+2.5, 0.7, 2.0]) rotate([90,0,0])
      linear_extrude(0.8) text("USB", size=3.2, halign="left", valign="bottom");
    translate([W/2-wall-13, 0.7, module_z0+module_h/2-1.6]) rotate([90,0,0])
      linear_extrude(0.8) text("CHG>", size=3.2, halign="left", valign="bottom");
  }
}

// ---- push-fit back plate ---------------------------------------------
module back_plate() {
  lip_d = 6;  // friction lip depth into shell cavity
  union() {
    // plate, flush with shell back (y = D-wall .. D)
    translate([0, D-wall, 0]) rounded_prism(W, H, wall, corner_r);
    // inset friction lip
    translate([0, D-wall-lip_d, wall+clearance])
      difference() {
        rounded_prism(inner_w-2*clearance, inner_h-2*clearance, lip_d,
                      max(1, corner_r-wall));
        translate([0, -1, 1.6])
          rounded_prism(inner_w-2*clearance-3.2, inner_h-2*clearance-3.2,
                        lip_d+2, max(1, corner_r-wall-1.6));
      }
    // friction ribs on lip sides
    for (sx=[-1,1], fz=[0.25,0.5,0.75])
      translate([sx*(inner_w/2-clearance-0.4), D-wall-lip_d/2,
                 wall + fz*inner_h])
        cube([0.8, lip_d-1, 6], center=true);
  }
  // reset pinhole (right column, clear of cell) - cut after union
}
module back_plate_cut() {
  difference() {
    back_plate();
    translate([board_cx+reset_cx_off, D-wall-8,
               board_z0+reset_z_from_board_bottom])
      rotate([-90,0,0]) cylinder(r=1.6, h=10);
  }
}

// ---- pill buttons (print 3) ------------------------------------------
module pill_button() {
  // cap down on bed when printed; here modelled cap at y=0 facing front
  union() {
    rbox(6.2, 4.2, 2.2, 2);                       // cap (through face slot)
    translate([0, 2.2, 0]) rbox(7.4, 5.4, 1.2, 2.4); // retaining flange
    translate([0, 3.4, 0]) rotate([-90,0,0])
      cylinder(r=1.5, h=board_y0+board_stack-3.4+1); // stem to board button
  }
}
module buttons_print() {
  // laid out for printing: cap down (rotate so face is on bed)
  for (i=[0,1,2])
    translate([i*11-11, 0, 0]) rotate([90,0,0]) pill_button();
}

// ---- ghost components (assembly preview only) ------------------------
module components() {
  color([0.15,0.5,0.25,0.85]) // board
    translate([board_cx-board_w/2, board_y0, board_z0])
      cube([board_w, board_stack, board_h]);
  color([0.1,0.1,0.12,0.9]) // screen
    translate([board_cx-window_size/2, board_y0-0.6,
               window_cz-window_size/2])
      cube([window_size, 0.6, window_size]);
  color([0.85,0.55,0.1,0.9]) // cell
    translate([cell_cx, cell_cy, cell_z0]) cylinder(r=cell_dia/2, h=cell_len);
  color([0.2,0.35,0.8,0.85]) // charge module
    translate([-module_w/2, wall+0.5, module_z0])
      cube([module_w, module_t, module_h]);
  color([0.6,0.6,0.65,0.9]) // piezo
    translate([piezo_cx, piezo_cy, piezo_cz]) rotate([90,0,0])
      cylinder(r=piezo_dia/2, h=piezo_depth, center=true);
}

// ---- part dispatch -----------------------------------------------------
if (part == "shell") shell();
else if (part == "back") back_plate_cut();
else if (part == "buttons") buttons_print();
else if (part == "assembly") {
  color([0.45,0.62,0.85]) shell();
  translate([0, explode, 0]) color([0.55,0.7,0.9]) back_plate_cut();
  for (i=[-1,0,1])
    translate([board_cx+i*button_pitch, -explode*0.6, button_z])
      color([0.95,0.85,0.6]) pill_button();
  if (show_components) components();
} else { // "all" - print layout, parts side by side, face/back down
  rotate([90,0,0]) translate([0,0,-D]) shell();       // face down
  translate([W+8, 0, 0]) rotate([-90,0,0])
    translate([0,0,-(D-wall)]) back_plate_cut();      // flat, lip up... see README
  translate([0, -H/2-14, 0]) buttons_print();
}

echo(str("ENVELOPE W x H x D = ", W, " x ", H, " x ", D, " mm"));
