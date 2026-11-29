// OBD2 sniffer – case for ESP32-C5-Zero + MCP2515 module (blue, TJA1050), parametric
// Base (open side up) + lid, 2 screws M2.5 x 10. The boards sit in pockets
// (double-sided foam tape), the lid presses on the module's corners with four pins.
//
// Export:  openscad -D 'part="base"' -o sniffer_base.stl sniffer_case.scad
//          openscad -D 'part="lid"'  -o sniffer_lid.stl  sniffer_case.scad
//          openscad -D 'part="plate"' -o sniffer_plate.3mf sniffer_case.scad

part = "assembly";      // "base" | "lid" | "plate" | "assembly"

/* [MCP2515 module – MEASURE] */
m_l = 44.0;      // length (screw terminal at one end, 7-pin header at the other)
m_w = 28.0;      // width
m_t = 1.6;       // board thickness
m_under = 3.0;   // room under the module for solder joints
m_hole = 2.6;    // distance from mounting hole centre to the edge (the lid pins press there)

/* [ESP32-C5-Zero – MEASURE] */
z_l = 28.0;      // length (USB-C at the end)
z_w = 18.0;      // width
z_t = 1.0;       // board thickness
z_under = 1.5;   // support height above the floor
usb_w = 12.5;    // opening for the USB-C cable's plug grip
usb_h = 7.5;
usb_up = 1.6;    // centre of the USB-C socket above the board top
led_dx = 14.0;   // light hole above the RGB LED, measured from the USB end
led_d = 3.0;

/* [Case] */
wall = 2.0;
floor_t = 2.0;
lid_t = 2.0;
h_in = 22.0;     // inner height for soldered wires. Upright Dupont sockets on the header: 32
cable_zone = 11; // space between cable entry and module (strain relief, bend to the terminal)
gap = 13.0;      // space between module header and Zero (wiring, screw bosses)
cable_d = 6.5;   // cable of the OBD plug
fit = 0.4;       // clearance around the boards
lip = 3.0;       // height of the lid lip
lip_t = 1.2;
lip_gap = 0.2;
screw_d = 2.2;   // pilot hole for an M2.5 self-tapping screw
screw_head = 4.8;

$fn = 40;
eps = 0.01;

w_in = max(m_w, z_w) + fit + 2;
x_m0 = cable_zone;                       // module pocket
x_z0 = x_m0 + m_l + fit + gap;           // Zero pocket
l_in = x_z0 + z_l + fit;
L = l_in + 2 * wall; W = w_in + 2 * wall; H = floor_t + h_in;
m_top = floor_t + m_under + m_t;          // module top
z_top = floor_t + z_under + z_t;          // Zero top
boss_x = x_m0 + m_l + fit + gap / 2;
bosses = [[boss_x, 3.2], [boss_x, w_in - 3.2]];

module at_in(p) { translate([wall + p[0], wall + p[1], len(p) > 2 ? p[2] : 0]) children(); }

module base() {
    difference() {
        union() {
            difference() {
                cube([L, W, H]);
                translate([wall, wall, floor_t]) cube([l_in, w_in, H]);
            }
            // module: support frame with pocket rim
            at_in([x_m0 - 1.2, (w_in - m_w - fit) / 2 - 1.2]) difference() {
                cube([m_l + fit + 2.4, m_w + fit + 2.4, m_under + floor_t + 1.0]);
                translate([1.2, 1.2, floor_t + m_under]) cube([m_l + fit, m_w + fit, 5]);
                translate([4, 4, -1]) cube([m_l + fit - 5.6, m_w + fit - 5.6, 20]);   // room for solder joints
            }
            // Zero: support, rim and stop behind the board (takes the USB cable's insertion force)
            at_in([x_z0 - 1.2, (w_in - z_w - fit) / 2 - 1.2]) difference() {
                cube([z_l + fit + 1.2, z_w + fit + 2.4, z_under + floor_t + 1.0]);
                translate([1.2, 1.2, floor_t + z_under]) cube([z_l + fit + 1, z_w + fit, 5]);
                translate([4, 4, -1]) cube([z_l + fit - 6, z_w + fit - 5.6, 20]);
            }
            // screw bosses
            for (b = bosses) at_in(b) cylinder(d = 6, h = H - lip_gap);
            // strain relief: rib with a slot for a cable tie
            at_in([4, w_in / 2 - 6, 0]) difference() {
                cube([3, 12, floor_t + 5]);
                translate([-1, 2, floor_t]) cube([5, 8, 2.4]);
            }
        }
        // cable entry (left end)
        translate([-1, W / 2, floor_t + cable_d / 2 + 1]) rotate([0, 90, 0]) cylinder(d = cable_d, h = wall + 2);
        // USB-C (right end)
        translate([L - wall - 1, W / 2 - usb_w / 2, z_top + usb_up - usb_h / 2]) rounded_box(wall + 2, usb_w, usb_h, 1.5);
        for (b = bosses) at_in(b) translate([0, 0, floor_t]) cylinder(d = screw_d, h = H);
    }
}

module rounded_box(dx, dy, dz, r) {
    hull() for (y = [r, dy - r], z = [r, dz - r]) translate([0, y, z]) rotate([0, 90, 0]) cylinder(r = r, h = dx);
}

// lid in its mounted position (top at z = H + lid_t)
module lid() {
    difference() {
        union() {
            translate([0, 0, H]) cube([L, W, lid_t]);
            // lip, sits inside the base
            translate([wall + lip_gap, wall + lip_gap, H - lip]) difference() {
                cube([l_in - 2 * lip_gap, w_in - 2 * lip_gap, lip + eps]);
                translate([lip_t, lip_t, -1]) cube([l_in - 2 * lip_gap - 2 * lip_t, w_in - 2 * lip_gap - 2 * lip_t, lip + 2]);
            }
            // hold-downs on the module's four corners
            y0 = (w_in - m_w - fit) / 2 + fit / 2;
            for (x = [x_m0 + fit / 2 + m_hole, x_m0 + fit / 2 + m_l - m_hole], y = [y0 + m_hole, y0 + m_w - m_hole])
                at_in([x, y]) translate([0, 0, m_top + 0.2]) cylinder(d = 3.6, h = H - m_top);
        }
        for (b = bosses) at_in(b) {
            translate([0, 0, H - lip - 1]) cylinder(d = 6.8, h = lip + 1);     // lip clears the bosses
            translate([0, 0, H - 1]) cylinder(d = 2.9, h = lid_t + 2);
            translate([0, 0, H + lid_t - 1.6]) cylinder(d1 = 2.9, d2 = screw_head, h = 1.6 + eps);
        }
        // light hole above the LED
        at_in([x_z0 + z_l + fit - led_dx, w_in / 2]) translate([0, 0, H - 1]) cylinder(d = led_d, h = lid_t + 2);
        // lettering
        translate([wall + x_m0 + (m_l + fit) / 2, W / 2, H + lid_t - 0.5])
            linear_extrude(1) text("OBD2 SNIFFER", size = 5, halign = "center", valign = "center", font = "Liberation Sans:style=Bold");
    }
}

module boards() {   // for viewing only
    at_in([x_m0 + fit / 2, (w_in - m_w) / 2, floor_t + m_under]) {
        color("royalblue") cube([m_l, m_w, m_t]);
        color("green") translate([0.5, 4, m_t]) cube([7.5, 10, 10]);                       // screw terminal
        color("black") translate([m_l - 3, (m_w - 17.8) / 2, m_t]) cube([2.5, 17.8, 8.5]);  // header, wires soldered on
    }
    at_in([x_z0 + fit / 2, (w_in - z_w) / 2, floor_t + z_under]) {
        color("navy") cube([z_l, z_w, z_t]);
        color("silver") translate([z_l - 7.3, (z_w - 9) / 2, z_t]) cube([7.5, 9, 3.2]);
    }
}

if (part == "base") base();
else if (part == "lid") translate([0, 0, H + lid_t]) rotate([180, 0, 0]) translate([0, -W, 0]) lid();
else if (part == "plate") {
    base();
    translate([0, W + 8, H + lid_t]) rotate([180, 0, 0]) translate([0, -W, 0]) lid();
}
else if (part == "open") { base(); boards(); }
else { base(); boards(); %lid(); }
