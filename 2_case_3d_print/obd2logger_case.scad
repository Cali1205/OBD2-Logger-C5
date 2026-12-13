// OBD2 Logger C5 – refined half-shell case (snap-fit, no screws), parametric
// Coordinates = the board's KiCad coordinates (x, y in mm).
// Component side (F.Cu, microSD) faces -Z; ESP32-C5-Zero (B.Cu, USB-C, RGB LED) sits on +Z.
// OBD plug sits at y < 0.
//
// Closing: lay the board + plug into the lower shell, align the upper shell and press down
//          until the 4 main hooks and the 2 front collar snap-beads click shut.
// Opening: insert a coin or flat screwdriver into the rear pry notch and twist gently;
//          the release ramps let the hooks disengage without breaking.
//
// Export:  openscad -D 'part="lower"' -o case_lower.stl obd2logger_case.scad
//          openscad -D 'part="upper"' -o case_upper.stl obd2logger_case.scad
//          openscad -D 'part="plate"' -o obd2logger_case_plate.3mf obd2logger_case.scad

part = "assembly";  // "lower" | "upper" | "plate" | "assembly" | "section_hook" | "section_bead"

/* [OBD plug – ADJUST TO YOUR PLUG (measure before printing!)] */
rb_w     = 40.3;    // width of the rear plug body (inside the case)
rb_h     = 17.2;    // height of the rear plug body
rb_len   = 10.0;    // length of the rear plug body inside the case
mp_w     = 38.6;    // width of the front opening (plug nose passes, shoulder stops)
mp_h     = 16.4;    // height of the front opening
conn_gap = 1.5;     // gap between plug rear face and PCB front edge
fit      = 0.2;     // clearance for plug and PCB

/* [Board] */
pcb_w = 40; pcb_l = 40; pcb_t = 1.6; bar = 19; notch_x = 16.6;

/* [Case geometry] */
wall   = 2.6;       // wall thickness (1.25 lip + 0.15 gap + 1.20 outer skirt)
lap    = 3.2;       // height of the stepped lip (lower shell)
gapz   = 0.15;      // mating clearance in the lip
r_xy   = 4.5;       // outer corner radius seen from above
ch_z1  = 1.1;       // 45° bed-facing chamfer (zero overhang curling in FDM!)
ch_z2  = 1.1;       // second smooth bevel transition into the vertical wall (65° slope)
ch_x2  = 0.5;       // horizontal inset of the second bevel step
reveal = 0.45;      // subtle V-groove along the parting seam

/* [Features & ergonomics] */
grip_grooves = true;     // tactile thumb/finger grip grooves at the rear for easy unplugging
led_hole     = true;     // lightpipe hole + internal funnel over the ESP32-C5-Zero RGB LED
led_x        = 31.5;     // RGB LED X (adjust to your Zero revision if needed)
led_y        = 30.0;     // RGB LED Y
led_d        = 1.9;      // Ø 1.9 mm fits a short piece of clear 1.75 mm filament as a flush lightpipe
labels       = true;     // crisp 0.4 mm debossed top branding & port icons
tie_groove   = false;    // optional 2.5 mm cable-tie groove near the OBD plug (normally not needed)

zin = max(rb_h/2 + fit, 8.8);              // half inner height (8.8 mm)
xi0 = min(-0.3, pcb_w/2 - rb_w/2 - fit);   // -0.35
xi1 = max(pcb_w + 0.3, pcb_w/2 + rb_w/2 + fit); // 40.35
yi0 = -conn_gap - rb_len;                  // -11.5
yi1 = pcb_l + 1.6;                         // 41.6 (1.6 mm behind PCB for rear hook)
zs  = pcb_t/2;                             // 0.8 (parting plane = PCB top)
lip = 1.25;                                // lower lip thickness (3 perimeters at 0.4 mm nozzle)
zout = zin + wall;                         // 11.4

usb_y = 30.0; usb_w = 13.0; usb_z0 = 0.3; usb_z1 = 7.8;   // USB-C cutout (+X)
sd_y  = 8.2;  sd_w  = 13.0; sd_z0  = -3.2;                // microSD cutout (+X, below PCB)
tie_y = -conn_gap - rb_len + 3.0; tie_w = 3.2; tie_d = 0.8;

/* [Main snap hooks – tapered cantilever arms on the lid, through-windows in the lower lip] */
arm_t_root = 1.45;  // arm thickness at the ceiling (tapered for even stress distribution)
arm_t_tip  = 0.95;  // arm thickness at the hook tip
arm_fillet = 0.8;   // 45° root gusset at the ceiling (eliminates 90° stress concentration)
arm_w      = 5.4;   // arm width
arm_gap    = 0.3;   // clearance between arm and inner wall
hook_d     = 0.65;  // hook engagement into the lower lip window (0.55 = looser, 0.75 = tighter)
hook_in    = 0.8;   // lead-in ramp height (bottom)
hook_flat  = 0.25;  // flat tip height
hook_out   = 0.55;  // release ramp height (top, ~40° so it clicks firmly yet opens without breaking)
hook_z     = zs + 0.3;  // bottom of arm (0.3 mm above PCB top)
// [side, pos]: side 0 = -X, 1 = +X, 2 = +Y (rear). Avoids Zero, USB-C, and microSD.
hooks = [[0, 6.0], [0, 32.0], [1, 17.8], [2, 32.5]];

/* [Front collar snap-beads – lock the shell halves right beside the OBD plug against pull/wiggle] */
bead_y0 = -9.5;     // bead span alongside the OBD plug body
bead_y1 = -3.5;
bead_d  = 0.35;     // radial engagement (45° double-ramp bead, prints cleanly with zero supports)
bead_z  = zs + lap/2; // centered vertically on the lower lip

pry_w = 9.0; pry_x = 12.0; // rear pry notch (empty antenna-side area, opposite rear hook)

$fn = 48;
eps = 0.01;

module box(x0, y0, x1, y1, z0, z1) {
    translate([x0, y0, z0]) cube([x1 - x0, y1 - y0, z1 - z0]);
}

module rrect(x0, y0, x1, y1, r) {
    translate([x0 + r, y0 + r]) offset(r = r) square([x1 - x0 - 2*r, y1 - y0 - 2*r]);
}

module outer2d(off = 0) {
    rrect(xi0 - wall + off, yi0 - wall + off, xi1 + wall - off, yi1 + wall - off, max(0.5, r_xy - off));
}

module inner2d() {
    translate([xi0, yi0]) square([xi1 - xi0, yi1 - yi0]);
}

// Outer body: 45° bed-facing chamfer + smooth 65° secondary bevel + rounded vertical corners.
// Built from a hull of 2D slices -> 100% manifold, crisp FDM bottom layers with zero overhang curling.
module body() {
    off_bed = ch_z1 + ch_x2;
    z_step1 = zout - ch_z1;
    z_step2 = zout - ch_z1 - ch_z2;
    hull() {
        translate([0, 0, -zout])         linear_extrude(eps) outer2d(off_bed);
        translate([0, 0, -z_step1])      linear_extrude(eps) outer2d(ch_x2);
        translate([0, 0, -z_step2])      linear_extrude(eps) outer2d(0);
        translate([0, 0,  z_step2 - eps]) linear_extrude(eps) outer2d(0);
        translate([0, 0,  z_step1 - eps]) linear_extrude(eps) outer2d(ch_x2);
        translate([0, 0,  zout - eps])   linear_extrude(eps) outer2d(off_bed);
    }
}

// Rounded slot through the +X side wall
module xslot(y0, y1, z0, z1, r) {
    hull() for (y = [y0 + r, y1 - r], z = [z0 + r, z1 - r])
        translate([xi1 - eps, y, z]) rotate([0, 90, 0]) cylinder(r = r, h = wall + 2);
}

// Pill-shaped tactile grip grooves on top & bottom rear faces (0.4 mm deep, crisp face-down print)
module grip_cutouts() {
    gx0 = 11.5; gx1 = 28.5;
    gr  = 0.65; // 1.3 mm groove width -> bridges cleanly in 1 layer
    gd  = 0.45; // 0.45 mm depth
    for (gy = [35.5, 38.0, 40.5]) {
        // top face
        hull() for (gx = [gx0, gx1])
            translate([gx, gy, zout - gd]) cylinder(r1 = gr - 0.15, r2 = gr + 0.15, h = gd + eps);
        // bottom face
        hull() for (gx = [gx0, gx1])
            translate([gx, gy, -zout - eps]) cylinder(r1 = gr + 0.15, r2 = gr - 0.15, h = gd + eps);
    }
}

// Crisp 0.4 mm debossed labels on the upper lid (printed face-down on the bed)
module lid_labels() {
    d = 0.4;
    // Main minimal branding on the open top area (reads right-side-up with plug pointing away)
    translate([18.0, 17.5, zout - d]) rotate([0, 0, 180])
        linear_extrude(d + eps)
            text("OBD2 · C5", size = 4.0, font = "Liberation Sans:style=Bold",
                 halign = "center", valign = "center", $fn = 16);
    // Port indicators along the +X edge (read right-side-up when viewing the port side)
    translate([38.5, usb_y, zout - d]) rotate([0, 0, 90])
        linear_extrude(d + eps)
            text("USB", size = 3.0, font = "Liberation Sans:style=Bold",
                 halign = "center", valign = "center", $fn = 16);
    translate([38.5, sd_y, zout - d]) rotate([0, 0, 90])
        linear_extrude(d + eps)
            text("SD", size = 3.0, font = "Liberation Sans:style=Bold",
                 halign = "center", valign = "center", $fn = 16);
}

// LED lightpipe hole + self-supporting 45° internal light-catcher funnel
module led_cutout() {
    translate([led_x, led_y, 0]) {
        // through-hole (fits 1.75 mm transparent filament as flush lightpipe)
        translate([0, 0, zin - eps]) cylinder(d = led_d, h = wall + 2*eps);
        // subtle outer chamfer
        translate([0, 0, zout - 0.3]) cylinder(d1 = led_d, d2 = led_d + 0.6, h = 0.3 + eps);
        // internal 45° light-catcher funnel (expands downward in assembly = upward during upside-down print)
        funnel_h = 1.4;
        translate([0, 0, zin - eps]) cylinder(d1 = led_d + 2*funnel_h, d2 = led_d, h = funnel_h + eps);
    }
}

module openings() {
    // Front opening for the OBD plug nose (with subtle 0.8 mm corner rounding)
    hull() for (x = [pcb_w/2 - mp_w/2 + 0.8, pcb_w/2 + mp_w/2 - 0.8],
                z = [-mp_h/2 + 0.8, mp_h/2 - 0.8])
        translate([x, yi0 - wall - 1, z]) rotate([-90, 0, 0]) cylinder(r = 0.8, h = wall + 2);

    // USB-C (+X): generous rounded opening for cable overmolds
    xslot(usb_y - usb_w/2, usb_y + usb_w/2, usb_z0, usb_z1, 2.0);

    // microSD (+X), top edge flush with parting plane zs
    intersection() {
        xslot(sd_y - sd_w/2, sd_y + sd_w/2, sd_z0, zs + 3, 1.4);
        box(xi1 - 1, sd_y - sd_w, xi1 + wall + 2, sd_y + sd_w, sd_z0 - 1, zs);
    }
    // Finger recess for easy push-push microSD access
    translate([xi1 + wall, sd_y, (sd_z0 + zs)/2])
        rotate([0, 90, 0]) scale([1, 2.2, 1]) cylinder(d = 5.4, h = 1.6, center = true);

    // Rear pry notch (half in each shell, rounded for coin or flat screwdriver)
    hull() for (x = [pry_x - pry_w/2 + 1.0, pry_x + pry_w/2 - 1.0])
        translate([x, yi1 + wall - 1.0, zs + gapz/2])
            scale([1, 1, 0.85]) rotate([-90, 0, 0]) cylinder(r = 1.1, h = 2.2);

    // Seam reveal: clean V-groove all around the parting line
    translate([0, 0, zs + gapz/2]) difference() {
        linear_extrude(2*reveal, center = true) outer2d(-1);
        for (m = [0, 1]) mirror([0, 0, m]) hull() {
            linear_extrude(eps) outer2d(reveal);
            translate([0, 0, reveal]) linear_extrude(eps) outer2d(0);
        }
    }

    if (grip_grooves) grip_cutouts();
    if (labels)       lid_labels();
    if (led_hole)     led_cutout();

    if (tie_groove) difference() {
        box(xi0 - wall - 1, tie_y, xi1 + wall + 1, tie_y + tie_w, -zout - 1, zout + 1);
        box(xi0 - wall + tie_d, tie_y - 1, xi1 + wall - tie_d, tie_y + tie_w + 1, -zout + tie_d, zout - tie_d);
    }
}

// Local hook frame: local +X points OUTWARD into the wall (x = 0 is inner wall face),
// local Y runs along the wall, local Z = world Z.
module at_hook(h) {
    s = h[0]; p = h[1];
    if (s == 0)      translate([xi0, p, 0]) rotate([0, 0, 180]) children();
    else if (s == 1) translate([xi1, p, 0]) children();
    else             translate([p, yi1, 0]) rotate([0, 0, 90]) children();
}

// Tapered cantilever arm + 45° root gusset + ramped snap hook (part of upper shell)
module arm() {
    // Tapered beam profile in (local x, z): thicker at ceiling root, thinner at hook tip
    rotate([90, 0, 0]) linear_extrude(arm_w, center = true)
        polygon([
            [-arm_gap - arm_t_tip,                 hook_z],
            [-arm_gap,                             hook_z],
            [-arm_gap,                             zin + eps],
            [-arm_gap - arm_t_root - arm_fillet,   zin + eps],
            [-arm_gap - arm_t_root,                zin - arm_fillet]
        ]);
    // Snap hook head protruding outward (+X) into the lower lip window
    zb = hook_z + 0.1;
    rotate([90, 0, 0]) linear_extrude(arm_w, center = true)
        polygon([
            [-arm_gap - eps, zb],
            [hook_d,         zb + hook_in],
            [hook_d,         zb + hook_in + hook_flat],
            [0,              zb + hook_in + hook_flat + hook_out],
            [-arm_gap - eps, zb + hook_in + hook_flat + hook_out]
        ]);
}

// Clean THROUGH-WINDOW cut completely through the lower lip (no fragile 0.4 mm back wall!)
module lip_window() {
    zb = hook_z + 0.1;
    rotate([90, 0, 0]) linear_extrude(arm_w + 0.7, center = true)
        polygon([
            [-arm_gap - 0.1, zb - 0.15],
            [lip + 0.1,      zb - 0.15],
            [lip + 0.1,      zb + hook_in + hook_flat + hook_out + 0.08],
            [-arm_gap - 0.1, zb + hook_in + hook_flat + hook_out + 0.08]
        ]);
}

// Front collar 45° snap-bead on the outer face of the lower lip (left & right beside OBD plug)
module collar_bead(grow = 0, len_extra = 0) {
    d = bead_d + grow;
    h_flat = 0.25 + 2*grow;
    for (side = [0, 1]) {
        x_base = (side == 0) ? (xi0 - lip) : (xi1 + lip);
        dir    = (side == 0) ? -1 : 1;
        translate([x_base, (bead_y0 + bead_y1)/2, bead_z])
            rotate([90, 0, 0])
                linear_extrude((bead_y1 - bead_y0) + len_extra, center = true)
                    polygon([
                        [-dir * 0.2,  -(d + h_flat/2)],
                        [ dir * d,    -h_flat/2],
                        [ dir * d,     h_flat/2],
                        [-dir * 0.2,   (d + h_flat/2)]
                    ]);
    }
}

// Stops behind the OBD plug body (absorb plug insertion force), outside the solder tails
module stops(z0, z1, inset = 0) {
    box(xi0 + inset, -conn_gap, 2.6, -0.3, z0, z1);
    box(pcb_w - 2.6, -conn_gap, xi1 - inset, -0.3, z0, z1);
}

module lower() {
    difference() {
        union() {
            difference() {
                intersection() { body(); box(-99, -99, 99, 99, -99, zs); }
                translate([0, 0, -zin]) linear_extrude(zin + zs + 1) inner2d();
            }
            // Stepped inner lip
            translate([0, 0, zs - eps])
                linear_extrude(lap + eps) difference() { outer2d(wall - lip); inner2d(); }
            // Front collar snap-beads (lock shell halves right next to the OBD plug)
            collar_bead(grow = 0, len_extra = 0);

            // Board supports (underside at z = -pcb_t/2 = -zs), placed in SMD-free areas
            box(xi0, 17.0, 1.0, 18.8, -zin, -zs);
            box(pcb_w - 0.7, 16.5, xi1, 18.5, -zin, -zs);
            box(pcb_w - 0.7, 34.0, xi1, 36.0, -zin, -zs);
            box(25.5, pcb_l - 0.4, 28.5, yi1, -zin, -zs);
            stops(-zin, zs);
            // Guide rib in the antenna cutout
            box(xi0, bar + 0.3, notch_x - 0.3 - 6, bar + 1.5, -zin, zs);
        }
        openings();
        for (h = hooks) at_hook(h) lip_window();
    }
}

module upper() {
    difference() {
        union() {
            difference() {
                intersection() { body(); box(-99, -99, 99, 99, zs + gapz, 99); }
                // Main interior cavity
                translate([0, 0, zs]) linear_extrude(zin - zs) inner2d();
                // Step for the lower lip
                translate([0, 0, zs]) linear_extrude(lap + gapz) outer2d(wall - lip - gapz);
            }
            // PCB hold-downs (inset 0.1 mm from lip face below lap, tied into wall above lap)
            // Left
            box(xi0 + 0.1, 17.0, 1.1, 18.8, zs + gapz, zin + eps);
            box(xi0 - eps, 17.0, 1.1, 18.8, zs + lap + 0.2, zin + eps);
            // Right (stabilizes PCB against microSD & USB-C insertion forces)
            box(pcb_w - 1.0, 12.0, xi1 - 0.1, 14.0, zs + gapz, zin + eps);
            box(pcb_w - 1.0, 12.0, xi1 + eps, 14.0, zs + lap + 0.2, zin + eps);
            // Rear
            box(25.5, pcb_l - 0.4, 28.5, yi1 - 0.1, zs + gapz, zin + eps);
            box(25.5, pcb_l - 0.4, 28.5, yi1 + eps, zs + lap + 0.2, zin + eps);
            // Front plug stops
            stops(zs + gapz, zin + eps, inset = 0.1);
            stops(zs + lap + 0.2, zin + eps, inset = -eps);

            // 4 tapered snap-hook cantilever arms
            for (h = hooks) at_hook(h) arm();
        }
        openings();
        // Matching grooves for the front collar snap-beads
        collar_bead(grow = 0.08, len_extra = 0.8);
    }
}

module pcb_dummy() {
    color("ForestGreen") translate([0, 0, -zs]) linear_extrude(pcb_t)
        polygon([[0, 0], [pcb_w, 0], [pcb_w, pcb_l], [notch_x, pcb_l], [notch_x, bar], [0, bar]]);
    color("MidnightBlue") box(12, 21, 40, 39, zs, zs + 1.6);                 // ESP32-C5-Zero
    color("Silver") box(38.7, 30 - 4.5, 41.3, 30 + 4.5, zs + 1.6, zs + 4.85); // USB-C socket
    color("Gold")   translate([led_x, led_y, zs + 1.6]) cylinder(d = 2.0, h = 0.9); // RGB LED
    color("Silver") box(23.4, 1.2, 39.4, 15.2, -zs - 1.7, -zs);               // microSD socket
    color("DimGray") box(pcb_w/2 - rb_w/2, yi0, pcb_w/2 + rb_w/2, -conn_gap, -rb_h/2, rb_h/2); // plug rear
    color("DimGray") box(pcb_w/2 - mp_w/2 + 0.3, yi0 - 16, pcb_w/2 + mp_w/2 - 0.3, yi0, -mp_h/2 + 0.3, mp_h/2 - 0.3);
}

if (part == "plate") {                                   // both shells side by side, open side up
    translate([0, 0, zout]) lower();
    translate([xi1 - xi0 + 2*wall + 48, 0, zout]) rotate([0, 180, 0]) upper();
}
else if (part == "lower") translate([0, 0, zout]) lower();
else if (part == "upper") translate([0, 0, zout]) rotate([0, 180, 0]) upper();
else if (part == "section_hook") {                       // cross-section through +X hook (y = 17.8)
    color("SteelBlue") difference() { lower(); box(-20, -30, 60, 17.8, -20, 20); }
    color("Gainsboro") difference() { upper(); box(-20, -30, 60, 17.8, -20, 20); }
}
else if (part == "section_bead") {                       // cross-section through front collar snap-bead (y = -6.5)
    color("SteelBlue") difference() { lower(); box(-20, -30, 60, -6.5, -20, 20); }
    color("Gainsboro") difference() { upper(); box(-20, -30, 60, -6.5, -20, 20); }
}
else { color("SteelBlue") lower(); color("Gainsboro") upper(); pcb_dummy(); }
