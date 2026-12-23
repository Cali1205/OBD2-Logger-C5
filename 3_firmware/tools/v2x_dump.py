"""Reads the Car2X capture of the debug build (CONFIG_LOGGER_V2X_CAPTURE) off a logger on USB.

That build writes every ITS-G5 frame into the firmware slot it is not running from, as a pcap
(radiotap with the RSSI, timestamps = device clock). This finds that slot, reads it and cuts the
file behind the last record. Open it in Wireshark, or check it: test_v2x <file>.

    python tools/v2x_dump.py COM4 capture.pcap
Needs ESP-IDF's python (esptool). Does not change anything on the logger.
"""
import os
import struct
import subprocess
import sys
import tempfile

SLOTS = {"ota_0": 0x20000, "ota_1": 0x1D0000}   # partitions.csv
SIZE = 0x1B0000


def read(port, off, size, path):
    subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32c5", "-p", port, "-b", "921600",
                    "read_flash", hex(off), hex(size), path], check=True, stdout=subprocess.DEVNULL)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    port, out = sys.argv[1], sys.argv[2]
    tmp = tempfile.mkdtemp()
    slot = None
    for name, off in SLOTS.items():
        p = os.path.join(tmp, name)
        read(port, off, 4, p)
        if open(p, "rb").read() == struct.pack("<I", 0xA1B2C3D4):
            slot = name
    if not slot:
        sys.exit("no capture on this logger (neither slot starts with a pcap header)")
    p = os.path.join(tmp, "cap")
    print(f"capture in {slot}, reading {SIZE // 1024} kB ...")
    read(port, SLOTS[slot], SIZE, p)
    b = open(p, "rb").read()
    o, n = 24, 0
    while o + 16 <= len(b):
        incl = struct.unpack_from("<I", b, o + 8)[0]
        if incl == 0xFFFFFFFF or incl > 2000 or o + 16 + incl > len(b):
            break
        o += 16 + incl
        n += 1
    open(out, "wb").write(b[:o])
    print(f"{out}: {n} frames, {o // 1024} kB")


if __name__ == "__main__":
    main()
