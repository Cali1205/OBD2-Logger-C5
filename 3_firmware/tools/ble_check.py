#!/usr/bin/env python3
"""Talk to the logger over Bluetooth from a PC, without the iPhone app (bench test, debugging).

    pip install bleak
    python tools/ble_check.py                       # hello, status, config
    python tools/ble_check.py "set interval_s=10" save
    python tools/ble_check.py --listen 60           # print live lines for a minute
    python tools/ble_check.py --ota build-logger/obd2logger.bin
    python tools/ble_check.py --sniff 5000          # sniffer: how many frames per second get through Bluetooth

Pairing: the logger wants a PIN (ble_pin, default 123456; --pin to change). On Windows the script
pairs with that PIN itself while pairing is open (on USB, or 5 minutes after plugging in); afterwards
the bond is kept. --repair drops an old bond first (needed after the logger lost its bonds)."""
import argparse, asyncio, hashlib, sys, time

from bleak import BleakClient, BleakScanner

SVC = "0bd20001-c5a1-4e2b-9f6d-3a7c1e0b5d01"
RX = "0bd20002-c5a1-4e2b-9f6d-3a7c1e0b5d01"
TX = "0bd20003-c5a1-4e2b-9f6d-3a7c1e0b5d01"
OTA = "0bd20004-c5a1-4e2b-9f6d-3a7c1e0b5d01"


class Link:
    def __init__(self, client):
        self.c = client
        self.buf = b""
        self.lines = asyncio.Queue()

    def on_notify(self, _h, data: bytearray):
        self.buf += bytes(data)
        while b"\n" in self.buf:
            line, self.buf = self.buf.split(b"\n", 1)
            self.lines.put_nowait(line.decode("utf-8", "replace").rstrip("\r"))

    async def send(self, cmd):
        await self.c.write_gatt_char(RX, (cmd + "\n").encode(), response=True)

    async def until(self, pred, timeout=10.0, show=True):
        """Print lines until one satisfies pred; returns it (None on timeout)."""
        try:
            while True:
                line = await asyncio.wait_for(self.lines.get(), timeout)
                if show:
                    print("  " + (line if len(line) < 240 else line[:240] + "…"))
                if pred(line):
                    return line
        except asyncio.TimeoutError:
            return None


async def pair_windows(client, pin, repair):
    """bleak's own pair() on Windows only does Just Works, which the logger refuses: enter the PIN here."""
    from winrt.windows.devices.enumeration import (DeviceInformation, DevicePairingKinds,
                                                   DevicePairingProtectionLevel, DevicePairingResultStatus)
    info = await DeviceInformation.create_from_id_async(client._backend._requester.device_information.id)
    if info.pairing.is_paired:
        if not repair:
            return
        await info.pairing.unpair_async()
        info = await DeviceInformation.create_from_id_async(info.id)
    custom = info.pairing.custom

    def handler(_sender, args):
        if args.pairing_kind == DevicePairingKinds.PROVIDE_PIN:
            args.accept(pin)
        else:
            args.accept()

    token = custom.add_pairing_requested(handler)
    try:
        r = await custom.pair_with_protection_level_async(
            DevicePairingKinds.PROVIDE_PIN | DevicePairingKinds.CONFIRM_ONLY,
            DevicePairingProtectionLevel.ENCRYPTION_AND_AUTHENTICATION)
    finally:
        custom.remove_pairing_requested(token)
    ok = r.status in (DevicePairingResultStatus.PAIRED, DevicePairingResultStatus.ALREADY_PAIRED)
    print(f"  pairing: {r.status.name}")
    if not ok:
        sys.exit("pairing failed - wrong PIN, or pairing is closed (unplug and plug in the logger)")


async def ota(link, path):
    image = open(path, "rb").read()
    if not image or image[0] != 0xE9:
        sys.exit(f"{path}: not an ESP32 app image")
    await link.send(f"ota begin {len(image)} {hashlib.sha256(image).hexdigest()}")
    ready = await link.until(lambda l: l.startswith("ok ota ready") or l.startswith("err ota"))
    if not ready or ready.startswith("err"):
        sys.exit("logger refused the update")
    window = int(ready.split()[-1])
    chunk = max(20, link.c.mtu_size - 3)
    sent = acked = 0
    while acked < len(image):
        while sent < len(image) and sent - acked < window:
            n = min(chunk, len(image) - sent, window - (sent - acked))
            await link.c.write_gatt_char(OTA, image[sent:sent + n], response=False)
            sent += n
        line = await link.until(lambda l: l.startswith("ota at") or l.startswith("err ota") or l.startswith("ok ota done"), 20, show=False)
        if line is None or line.startswith("err"):
            sys.exit(f"update failed: {line}")
        if line.startswith("ok ota done"):
            break
        acked = int(line.split()[-1])
        print(f"\r  {acked * 100 // len(image)} %", end="", flush=True)
    print()
    done = await link.until(lambda l: l.startswith("ok ota done") or l.startswith("err ota"), 30)
    print("update written - send 'reboot' to start it" if done and done.startswith("ok") else f"update failed: {done}")


async def sniff_bench(link, n):
    """The logger makes up n frames (counting down in the last four bytes) and streams them like real ones."""
    await link.send("sniff start")
    if not (await link.until(lambda l: l.startswith(("ok sniff", "err")))).startswith("ok"):
        sys.exit("logger refused to sniff")
    if not await link.until(lambda l: '"state":"sniff"' in l, 60, show=False):   # the main loop picks it up
        sys.exit("the logger did not start sniffing")
    await link.send(f"sniff test {n}")
    got, gaps, prev, t_first = 0, 0, None, None
    while got < n:
        try:
            line = await asyncio.wait_for(link.lines.get(), 10)
        except asyncio.TimeoutError:
            break
        if not line.startswith("c "):
            print("  " + line)
            continue
        count = int(line[-8:], 16)
        if prev is not None and count != prev - 1:
            gaps += 1
        prev, got = count, got + 1
        t_first = t_first or time.monotonic()
        t_last = time.monotonic()
    secs = (t_last - t_first) if got > 1 else 0
    print(f"  {got} of {n} frames, {gaps} gaps, {got / secs:.0f} frames/s" if secs else f"  {got} of {n} frames")
    await link.send("sniff stop")
    await link.until(lambda l: l.startswith("ok sniff stop"), show=False)
    return got == n and not gaps


async def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("commands", nargs="*", help="commands to send after hello, e.g. status config \"set interval_s=10\" save reboot")
    ap.add_argument("--listen", type=int, default=0, help="then print everything for this many seconds")
    ap.add_argument("--ota", help="firmware image to upload")
    ap.add_argument("--sniff", type=int, default=0, help="sniffer bench test: stream this many made-up frames")
    ap.add_argument("--pin", default="123456", help="ble_pin of the logger")
    ap.add_argument("--repair", action="store_true", help="forget an existing bond and pair again")
    a = ap.parse_args()

    print("looking for the logger …")
    dev = await BleakScanner.find_device_by_filter(lambda d, ad: SVC in [u.lower() for u in ad.service_uuids], timeout=15)
    if not dev:
        sys.exit("not found - is it awake (car on, bench mode, or just plugged in)?")
    print(f"found {dev.name} ({dev.address})")
    async with BleakClient(dev) as client:
        link = Link(client)
        if sys.platform == "win32":
            await pair_windows(client, a.pin, a.repair)
        else:
            try:
                await client.pair()
            except Exception as e:                   # already bonded, or the OS asks for the PIN on demand
                print(f"  (pair: {e})")
        await client.start_notify(TX, link.on_notify)
        await link.send("hello")
        await link.until(lambda l: l.startswith("status"))
        for cmd in a.commands or ["config"]:
            await link.send(cmd)
            if cmd == "config":
                await link.until(lambda l: l.startswith("cfg-end"))
            elif cmd != "reboot":
                await link.until(lambda l: l.startswith(("ok", "err", "status")))
        if a.ota:
            await ota(link, a.ota)
        if a.sniff and not await sniff_bench(link, a.sniff):
            sys.exit("sniffer bench test: frames missing")
        if a.listen:
            await link.until(lambda l: False, timeout=a.listen)


if __name__ == "__main__":
    asyncio.run(main())
