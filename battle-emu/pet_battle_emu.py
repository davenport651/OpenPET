#!/usr/bin/env python3
"""OpenPET "PET Battle" emulator - a software second pet for testing.

Plays the device side of the OpenPET battle encounter
(../firmware-s3minipro/src/battle.h) from a PC with a BLE adapter,
so a single real pet has someone to find:

  * advertises the OpenPET battle service with a GATT info
    characteristic (id + battle stats as JSON),
  * scans for the same service on other devices,
  * when two searchers meet, the LOWER Bluetooth address initiates
    the connection - the same rule the firmware uses, so the pair
    never both dial or both wait,
  * exchanges info blocks, then prints the battle sprite timeline
    (ready / attack / damage / win / lose) with timestamps, saying
    what the real pet should be showing at each step - watch her
    screen against the terminal.

The battle resolution is the firmware's documented stub: the
INITIATOR wins. Only the exchange and the sequence are real.

Linux/BlueZ is the tested target (the bench PC). Needs:
    pip install bleak bless
and a powered BLE adapter; advertising may need root or bluetooth
group rights - if start() fails with a D-Bus permission error, run
with sudo.

Usage:
    python3 pet_battle_emu.py [--id emu-01] [--hp 20 --atk 7 ...]
                              [--timeout 60] [--address AA:BB:...]
    python3 pet_battle_emu.py --selftest
"""
import argparse
import asyncio
import json
import sys
import time

# Mirrors firmware-s3minipro/src/battle.h - keep these in sync.
SERVICE_UUID = "6f70656e-7065-4000-8000-000000000001"
INFO_UUID = "6f70656e-7065-4000-8000-000000000002"

# Battle sprite timeline (ms from battle start), from battle.h.
PHASES = [
    (0,    1200, "ready"),
    (1200, 2000, "exchange1"),
    (2000, 2800, "exchange2"),
    (2800, 6400, "result"),
]


def frame_for(phase_name, we_won):
    """The frame THIS side shows in a phase (battle.h drawPhase)."""
    if phase_name == "ready":
        return "battle_ready"
    if phase_name == "exchange1":
        return "battle_attack" if we_won else "battle_damage"
    if phase_name == "exchange2":
        return "battle_damage" if we_won else "battle_attack"
    return "battle_win" if we_won else "battle_lose"


def other_frame(phase_name, we_won):
    """The frame the OTHER side shows in the same phase."""
    return frame_for(phase_name, not we_won)


def resolve_battle(we_initiated, us, them):
    """The firmware stub: the initiator wins. Placeholder until the
    real stat model is ruled on - see battle.h resolveBattle()."""
    return we_initiated


def initiator_for(addr_a, addr_b):
    """Return the address that initiates, given the two addresses in
    any case. Both sides run this on the same pair, so they agree."""
    a, b = addr_a.lower(), addr_b.lower()
    return a if a < b else b


def local_adapter_address():
    """Best-effort read of this machine's Bluetooth adapter address."""
    import glob
    for path in sorted(glob.glob("/sys/class/bluetooth/hci*/address")):
        try:
            with open(path) as fh:
                return fh.read().strip().lower()
        except OSError:
            continue
    return None


class Emu:
    def __init__(self, args):
        self.id = args.id
        self.stats = {"hp": args.hp, "atk": args.atk, "spd": args.spd,
                      "def": args.defense, "lvl": args.lvl}
        self.timeout = args.timeout
        self.address_override = args.address
        self.own_address = None
        self.peer = None            # dict: id + stats
        self.peer_address = None
        self.we_initiated = None
        self.battle_started = None  # monotonic ts
        self.done = asyncio.Event()

    def info_json(self):
        return json.dumps({"id": self.id, **self.stats})

    # -- battle timeline -------------------------------------------------
    async def run_battle(self, we_initiated, peer, peer_address):
        self.we_initiated = we_initiated
        self.peer = peer
        self.peer_address = peer_address
        we_won = resolve_battle(we_initiated, self.stats, peer)
        t0 = time.monotonic()
        self.battle_started = t0
        print(f"\n=== BATTLE: emu ({self.id}) vs {peer.get('id', '?')} "
              f"@ {peer_address} ===")
        print(f"    emu {'INITIATED' if we_initiated else 'was found'}; "
              f"stub rule says emu {'WINS' if we_won else 'LOSES'}")
        print(f"    peer stats: {peer}")
        for start_ms, end_ms, name in PHASES:
            wait = t0 + start_ms / 1000 - time.monotonic()
            if wait > 0:
                await asyncio.sleep(wait)
            print(f"  [{start_ms / 1000:4.1f}s] {name:<10} "
                  f"emu shows {frame_for(name, we_won):<14} "
                  f"her screen should show {other_frame(name, we_won)}")
        await asyncio.sleep(max(0.0, t0 + 6.4 - time.monotonic()))
        print("=== battle over (6.4s) - she should be back at rest, "
              "and a 'battle' event should reach the agent ===\n")
        self.done.set()

    # -- responder side (we are dialled) ---------------------------------
    async def watch_for_writes(self, server):
        """Poll our info characteristic: a write carrying a peer info
        block while we're searching IS the exchange (the initiator
        disconnects right after writing, then starts its battle)."""
        char = server.get_characteristic(INFO_UUID)
        seen = bytes(char.value or b"")
        while not self.done.is_set():
            await asyncio.sleep(0.1)
            value = bytes(char.value or b"")
            if value == seen:
                continue
            seen = value
            try:
                peer = json.loads(value.decode("utf-8"))
            except (ValueError, UnicodeDecodeError):
                continue
            if not isinstance(peer, dict) or "id" not in peer:
                continue
            print(f"[emu] peer wrote its info: {peer}")
            await self.run_battle(False, peer, "(responder - address "
                                  "not tracked by the server backend)")

    # -- initiator side (we dial) -----------------------------------------
    async def try_connect(self, device):
        from bleak import BleakClient
        print(f"[emu] connecting to {device.address} ...")
        try:
            async with BleakClient(device, timeout=15.0) as client:
                raw = await client.read_gatt_char(INFO_UUID)
                peer = json.loads(raw.decode("utf-8"))
                print(f"[emu] read peer info: {peer}")
                await client.write_gatt_char(
                    INFO_UUID, self.info_json().encode("utf-8"),
                    response=True)
                print("[emu] wrote our info; disconnecting")
        except Exception as exc:  # keep searching on any failure
            print(f"[emu] exchange failed ({exc}); back to searching")
            return
        await self.run_battle(True, peer, device.address)

    # -- main --------------------------------------------------------------
    async def run(self):
        try:
            from bleak import BleakScanner
            from bless import (BlessServer, GATTAttributePermissions,
                               GATTCharacteristicProperties)
        except ImportError as exc:
            sys.exit(f"Import failed ({exc}); if bleak/bless are installed, "
                     "this is a version clash, not a missing package")

        self.own_address = (self.address_override or
                            local_adapter_address())
        if self.own_address:
            print(f"[emu] adapter address: {self.own_address}")
        else:
            print("[emu] WARNING: could not read the adapter address; "
                  "the role rule needs it. Pass --address if the emu "
                  "and the pet disagree about who dials.")

        # Peripheral half: advertise + hold our info block.
        server = BlessServer(name=f"OpenPET-{self.id}")
        server.add_new_service(SERVICE_UUID)
        props = (GATTCharacteristicProperties.read |
                 GATTCharacteristicProperties.write)
        perms = (GATTAttributePermissions.readable |
                 GATTAttributePermissions.writeable)
        server.add_new_characteristic(
            SERVICE_UUID, INFO_UUID, props,
            self.info_json().encode("utf-8"), perms)
        await server.start()
        print(f"[emu] advertising as OpenPET-{self.id}, "
              f"info: {self.info_json()}")

        watcher = asyncio.create_task(self.watch_for_writes(server))

        # Central half: scan for a searching pet.
        found = {}

        def on_advert(device, adv):
            if self.done.is_set() or found:
                return
            if SERVICE_UUID.lower() not in [u.lower() for u in
                                            (adv.service_uuids or [])]:
                return
            found["device"] = device
            print(f"[emu] found a searching pet: {device.address} "
                  f"({device.name or 'no name'})")

        scanner = BleakScanner(detection_callback=on_advert,
                               service_uuids=[SERVICE_UUID])
        await scanner.start()
        print(f"[emu] scanning (give up in {self.timeout}s). "
              "Hold OK on the pet to start her search...")
        deadline = time.monotonic() + self.timeout
        try:
            while not self.done.is_set():
                if "device" in found and self.own_address:
                    device = found.pop("device")
                    decider = initiator_for(self.own_address,
                                            device.address)
                    if decider == self.own_address.lower():
                        await self.try_connect(device)
                        if self.done.is_set():
                            break
                    else:
                        print("[emu] her address is lower - she "
                              "initiates; waiting to be dialled...")
                        # She should connect within seconds; if she
                        # missed us, rescan after a breather.
                        await asyncio.sleep(12)
                if time.monotonic() > deadline:
                    print("[emu] timeout - nobody completed an "
                          "encounter. (Her search times out at 45s; "
                          "keep both windows overlapping.)")
                    break
                await asyncio.sleep(0.25)
        finally:
            watcher.cancel()
            await scanner.stop()
            await server.stop()
            print("[emu] stopped")


def selftest():
    # Role rule: symmetric and case-insensitive.
    a, b = "28:84:85:67:B3:62", "aa:bb:cc:dd:ee:ff"
    assert initiator_for(a, b) == initiator_for(b, a) == a.lower()
    assert initiator_for(a.upper(), b.upper()) == a.lower()
    # Phase table: winner/loser frames are complementary.
    for _, _, name in PHASES:
        assert {frame_for(name, True), frame_for(name, False)} <= {
            "battle_ready", "battle_attack", "battle_damage",
            "battle_win", "battle_lose"}
        if name in ("exchange1", "exchange2"):
            assert frame_for(name, True) != frame_for(name, False)
    assert frame_for("result", True) == "battle_win"
    assert frame_for("result", False) == "battle_lose"
    # Stub rule.
    assert resolve_battle(True, {}, {}) is True
    assert resolve_battle(False, {}, {}) is False
    print("SELFTEST OK")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--id", default="emu-01", help="emulated device id")
    ap.add_argument("--hp", type=int, default=20)
    ap.add_argument("--atk", type=int, default=7)
    ap.add_argument("--spd", type=int, default=5)
    ap.add_argument("--def", dest="defense", type=int, default=3)
    ap.add_argument("--lvl", type=int, default=1)
    ap.add_argument("--timeout", type=float, default=90,
                    help="seconds to keep searching (default 90)")
    ap.add_argument("--address", default=None,
                    help="this adapter's Bluetooth address, if the "
                         "emu can't read it from /sys")
    ap.add_argument("--selftest", action="store_true",
                    help="check the role/phase logic and exit")
    args = ap.parse_args()
    if args.selftest:
        selftest()
        return
    try:
        asyncio.run(Emu(args).run())
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
