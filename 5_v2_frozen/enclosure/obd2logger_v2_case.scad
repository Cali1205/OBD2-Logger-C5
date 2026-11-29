// OBD2 Logger C5 v2 (optional GNSS / LTE) – case (2 half shells), parametric
// coordinates = the board's KiCad coordinates (x,y in mm), component side (F) faces -Z,
// ESP32-C5-Zero sits on +Z. OBD plug at y < 0.
//
// Export:  openscad -D 'part="lower"' -o case_lower.stl obd2logger_v2_case.scad
//          openscad -D 'part="upper"' -o case_upper.stl obd2logger_v2_case.scad

part = "assembly";            // "lower" | "upper" | "assembly"

/* [OBD plug – ADJUST TO YOUR PLUG (measure!)] */
rb_w   = 40.3;   // width of the rear plug body (the part inside the case)
rb_h   = 17.2;   // height of the rear plug body
rb_len = 10.0;   // length of the rear plug body inside the case
mp_w   = 38.6;   // width of the front opening (the plug face must pass, the shoulder must not)
mp_h   = 16.4;   // height of the front opening
conn_gap = 1.5;  // distance plug back -> board edge
fit    = 0.2;    // fit clearance for plug and board

/* [Board] */
pcb_w = 40; pcb_l = 45.5; pcb_t = 1.6; bar = 19; notch_x = 16.6;

/* [Case] */
wall  = 2.0;
lap   = 1.5;     // height of the overlap (stepped lip)
gapz  = 0.15;    // clearance in the lip
zin   = max(rb_h/2 + fit, 8.8);    // half the inner height
xi0 = min(-0.3, pcb_w/2 - rb_w/2 - fit);  xi1 = max(pcb_w + 0.3, pcb_w/2 + rb_w/2 + fit);
yi0 = -conn_gap - rb_len;          yi1 = pcb_l + 0.4;
zs  = pcb_t/2;                     // parting plane = board top (Zero side)

usb_y = 30; usb_w = 13; usb_z0 = 0.3; usb_z1 = 7.2;       // Zero lies flat on the board (castellated)
gnss_slot = true;  // slot in the back wall for an external GNSS antenna cable (Ø 1.13..1.37 mm)
gnss_x = 8; gnss_w = 2.0;
sd_y  = 8.2; sd_w = 13; sd_z0 = -3.2;                     // microSD slot (the card sits under the board)
boss  = [[6, 24.5], [6, 35]];                             // screws M2.5x10 (self-tapping/plastic screw)
tie_y = -conn_gap - rb_len + 3.0; tie_w = 3.2; tie_d = 0.8; // groove for a 2.5 mm cable tie

$fn = 48;
eps = 0.01;

module box(x0, y0, x1, y1, z0, z1) { translate([x0, y0, z0]) cube([x1 - x0, y1 - y0, z1 - z0]); }
module outer2d(off = 0) { translate([xi0 - wall + off, yi0 - wall + off]) square([xi1 - xi0 + 2*wall - 2*off, yi1 - yi0 + 2*wall - 2*off]); }
module inner2d() { translate([xi0, yi0]) square([xi1 - xi0, yi1 - yi0]); }

module openings() {
    // front opening for the plug face
    translate([pcb_w/2 - mp_w/2, yi0 - wall - 1, -mp_h/2]) cube([mp_w, wall + 2, mp_h]);
    // USB-C (side +X): opening large enough for the plug grip
    box(xi1 - eps, usb_y - usb_w/2, xi1 + wall + 1, usb_y + usb_w/2, usb_z0, usb_z1);
    // microSD (side +X)
    box(xi1 - eps, sd_y - sd_w/2, xi1 + wall + 1, sd_y + sd_w/2, sd_z0, zs);
    // GNSS antenna cable slot (back wall, open upwards from the parting plane -> lay the cable in, put the lid on)
    if (gnss_slot) box(gnss_x - gnss_w/2, yi1 - eps, gnss_x + gnss_w/2, yi1 + wall + 1, zs, zs + lap + 2.2);
    // finger recess for the card
    translate([xi1 + wall, sd_y, (sd_z0 + zs)/2]) rotate([0, 90, 0]) scale([1, 2.2, 1]) cylinder(d = 5.5, h = 1.6, center = true);
    // cable tie groove all around
    difference() {
        box(xi0 - wall - 1, tie_y, xi1 + wall + 1, tie_y + tie_w, -zin - wall - 1, zin + wall + 1);
        box(xi0 - wall + tie_d, tie_y - 1, xi1 + wall - tie_d, tie_y + tie_w + 1, -zin - wall + tie_d, zin + wall - tie_d);
    }
}

module stops(z0, z1) {
    // stop behind the plug body (takes the insertion force), outside the solder tails
    box(xi0, -conn_gap, 2.6, -0.3, z0, z1);
    box(pcb_w - 2.6, -conn_gap, xi1, -0.3, z0, z1);
}

module lower() {
    difference() {
        union() {
            difference() {
                union() {
                    translate([0, 0, -zin - wall]) linear_extrude(zin + wall + zs) outer2d();
                    translate([0, 0, zs - eps]) linear_extrude(lap + eps) difference() { outer2d(); outer2d(wall/2); }
                }
                translate([0, 0, -zin]) linear_extrude(zin + zs + lap + 1) inner2d();
            }
            // supports for the board (underside at z = -pcb_t/2), at spots without parts
            box(xi0, 17.0, 0.8, 18.8, -zin, -zs);
            box(pcb_w - 0.7, 16.5, xi1, 18.5, -zin, -zs);
            box(pcb_w - 0.7, 34.0, xi1, 36.0, -zin, -zs);
            box(26, pcb_l - 0.4, 29, yi1, -zin, -zs);
            stops(-zin, zs);
            for (b = boss) translate([b[0], b[1], -zin]) cylinder(r = 3.2, h = zin + zs);
            // rib in the antenna cut-out: guides the board edge
            box(xi0, bar + 0.3, notch_x - 0.3 - 6, bar + 1.5, -zin, zs);
        }
        openings();
        for (b = boss) translate([b[0], b[1], -zin + 1.5]) cylinder(d = 2.1, h = zin + zs + 1);
    }
}

module upper() {
    difference() {
        union() {
            difference() {
                union() {
                    translate([0, 0, zs + lap + gapz]) linear_extrude(zin + wall - zs - lap - gapz) outer2d();
                    translate([0, 0, zs + gapz]) linear_extrude(lap + eps) difference() { outer2d(wall/2 + gapz); inner2d(); }
                }
                translate([0, 0, zs - 1]) linear_extrude(zin - zs + 1) inner2d();
            }
            // hold-downs on the board top
            box(xi0, 17.0, 0.8, 18.8, zs + gapz, zin);
            box(pcb_w - 0.7, 16.5, xi1, 18.5, zs + gapz, zin);
            box(26, pcb_l - 0.4, 29, yi1, zs + gapz, zin);
            stops(zs + gapz, zin);
            for (b = boss) translate([b[0], b[1], zs + gapz]) cylinder(r = 3.2, h = zin - zs - gapz);
        }
        openings();
        for (b = boss) {
            translate([b[0], b[1], zs - 1]) cylinder(d = 2.9, h = zin + wall + 2);
            translate([b[0], b[1], zin + wall - 1.6]) cylinder(d1 = 2.9, d2 = 5.6, h = 1.6 + eps);
        }
    }
}

module pcb_dummy() {
    color("green") translate([0, 0, -zs]) linear_extrude(pcb_t)
        polygon([[0, 0], [pcb_w, 0], [pcb_w, pcb_l], [notch_x, pcb_l], [notch_x, bar], [0, bar]]);
    color("navy") box(12, 21, 40, 39, zs, zs + 1.0);                       // ESP32-C5-Zero (soldered flat)
    color("gray") box(22.5, 17, 38.5, 43, -zs - 2.2, -zs);                 // LTE modem SARA-R5 (option)
    color("gray") box(1.15, 7.65, 10.85, 17.75, zs, zs + 2.5);             // GNSS L76K (Option)
    color("black") { box(27.1, 11.8, 32.1, 16.8, zs, zs + 4.0); box(34.1, 1.0, 39.1, 6.0, zs, zs + 4.0); }  // inductors
    color("silver") box(38.7, 30 - 4.5, 41.3, 30 + 4.5, zs + 1.0, zs + 4.25); // USB-C
    color("silver") box(23.4, 1.2, 39.4, 15.2, -zs - 1.7, -zs);            // microSD socket
    color("dimgray") box(pcb_w/2 - rb_w/2, yi0, pcb_w/2 + rb_w/2, -conn_gap, -rb_h/2, rb_h/2);  // plug body
    color("dimgray") box(pcb_w/2 - mp_w/2 + 0.3, yi0 - 16, pcb_w/2 + mp_w/2 - 0.3, yi0, -mp_h/2 + 0.3, mp_h/2 - 0.3);
}

if (part == "lower") translate([0, 0, zin + wall]) lower();
else if (part == "upper") translate([0, 0, zin + wall]) rotate([0, 180, 0]) upper();   // print open side up
else { lower(); %upper(); pcb_dummy(); }
