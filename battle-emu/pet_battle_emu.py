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
    pip install bleak bless     (Linux/macOS)
    pip install bleak           (Windows - the GATT server there is
                                 native WinRT, no bless; see
                                 WinRTInfoServer below)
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

from uuid import UUID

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


# GattServiceProviderAdvertisementStatus values (WinRT). Kept as
# plain ints so the restart decision below is testable without
# importing any BLE/WinRT module (see --selftest).
ADV_CREATED, ADV_STOPPED, ADV_STARTED, ADV_ABORTED = 0, 1, 2, 3


def advertising_needs_restart(status_value, want_advertising):
    """The whole advertising state machine in one decision: restart
    ONLY from a genuinely-down state (Stopped/Aborted) while the
    server is supposed to be up. Started means leave it alone -
    calling start_advertising() again raises E_ILLEGAL_METHOD_CALL
    and knocks a working advertisement off the air (the Dec 10
    field failure). Created means the first start is still in
    flight; its status event will say how it landed."""
    return bool(want_advertising) and status_value in (
        ADV_STOPPED, ADV_ABORTED)


def is_illegal_method_call(exc):
    """True for WinRT E_ILLEGAL_METHOD_CALL (0x8000000E), which
    start_advertising() raises when advertising is already started.
    The winrt projection surfaces it as OSError with the HRESULT in
    .winerror (and in args)."""
    return (getattr(exc, "winerror", None) == -2147483634 or
            -2147483634 in getattr(exc, "args", ()))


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


async def local_adapter_address_winrt():
    """This machine's Bluetooth adapter address via WinRT (Windows).

    Returns the same lowercase colon-separated form the firmware
    compares against, or None when there is no default adapter."""
    from winrt.windows.devices.bluetooth import BluetoothAdapter

    adapter = await BluetoothAdapter.get_default_async()
    if adapter is None:
        return None
    raw = "%012x" % adapter.bluetooth_address
    return ":".join(raw[i:i + 2] for i in range(0, 12, 2))


# -- peripheral (GATT server) backends -----------------------------------
# Emu.watch_for_writes() needs only one thing from the server: a
# `.value` holding the info characteristic's current bytes, plus
# async start()/stop(). Two backends provide that - bless everywhere
# except Windows, native WinRT on Windows.

class BlessInfoServer:
    """Peripheral half on bless (Linux/BlueZ, macOS/CoreBluetooth)."""

    def __init__(self, name, info_bytes):
        self._name = name
        self._info = bytes(info_bytes)
        self._server = None
        self._char = None

    @property
    def value(self):
        if self._char is None:
            return self._info
        return bytes(self._char.value or b"")

    def status_line(self):
        """One-line proof-of-life for the waiting loop's log."""
        return "advertising via bless (status not exposed)"

    async def start(self):
        try:
            from bless import (BlessServer, GATTAttributePermissions,
                               GATTCharacteristicProperties)
        except ImportError as exc:
            sys.exit(f"Import failed ({exc}); if bleak/bless are "
                     "installed, this is a version clash, not a "
                     "missing package")
        server = BlessServer(name=self._name)
        # bless >=0.3: add_new_* are coroutines on the BlueZ backend
        # (sync in 0.2.x, which the bench PC had). Await when needed
        # so both versions work. (Dec 22, 2026, in-laws laptop.)
        r = server.add_new_service(SERVICE_UUID)
        if asyncio.iscoroutine(r):
            await r
        # write_without_response too: firmware before v3.4.1 wrote
        # its info that way, and a characteristic that doesn't
        # declare the property silently drops such writes (the
        # Dec 9-10 "write never lands" field failure).
        props = (GATTCharacteristicProperties.read |
                 GATTCharacteristicProperties.write |
                 GATTCharacteristicProperties.write_without_response)
        perms = (GATTAttributePermissions.readable |
                 GATTAttributePermissions.writeable)
        r = server.add_new_characteristic(SERVICE_UUID, INFO_UUID,
                                          props, self._info, perms)
        if asyncio.iscoroutine(r):
            await r
        try:
            await server.start()
        except Exception as exc:
            if "No adapter" in str(exc):
                sys.exit(
                    "No Bluetooth adapter found (bless looked for "
                    "hci0).\nCheck: is Bluetooth on?  "
                    "`bluetoothctl show` / `rfkill list bluetooth`\n"
                    "If the adapter exists but is blocked: "
                    "`rfkill unblock bluetooth`, then "
                    "`bluetoothctl power on`.")
            raise
        self._server = server
        self._char = server.get_characteristic(INFO_UUID)

    async def stop(self):
        if self._server is not None:
            await self._server.stop()
            self._server = None


class WinRTInfoServer:
    """Peripheral half on Windows: a GattServiceProvider built
    directly on the modern winrt-* packages (the ones bleak 3.x
    installs), instead of bless - bless 0.2.6's WinRT backend imports
    the legacy bleak_winrt package, which has no wheel for Python
    3.14. This mirrors that backend's logic against winrt.windows.*:
    create the provider, add one read/write characteristic, answer
    read/write requests dynamically from the request handlers."""

    # Advertising self-healing pacing: first retry after 1s,
    # doubling to a 15s cap, giving up (loudly) after 10 attempts.
    # A STARTED status resets the attempt counter - the counter
    # only grows across consecutive failures.
    ADV_RESTART_DELAY_S = 1.0
    ADV_RESTART_MAX_DELAY_S = 15.0
    ADV_RESTART_MAX_ATTEMPTS = 10

    def __init__(self, info_bytes):
        self._value = bytes(info_bytes)
        self._loop = None
        self._provider = None
        self._characteristic = None
        self._adv_parameters = None
        self._want_advertising = False
        self._adv_restarts = 0
        self._adv_restart_pending = False
        self._adv_status_value = None  # last status event seen
        self._adv_token = None
        self._read_token = None
        self._write_token = None
        # Strong references to the exact callables registered with
        # WinRT. A bound method is a fresh object on every attribute
        # access; if the projection doesn't retain the delegate, a
        # temporary could be garbage-collected and the handler
        # silently unregistered with it. These live exactly as long
        # as the server does.
        self._adv_status_handler = None
        self._read_handler = None
        self._write_handler = None
        # WinRT classes the request handlers need; start() fills
        # these in (the handlers run later, on WinRT threads).
        self._AdvertisementStatus = None
        self._GattWriteOption = None
        self._DataReader = None
        self._DataWriter = None

    @property
    def value(self):
        return self._value

    async def start(self):
        try:
            from winrt.windows.devices.bluetooth import BluetoothError
            from winrt.windows.devices.bluetooth.genericattributeprofile import (  # noqa: E501
                GattCharacteristicProperties,
                GattLocalCharacteristicParameters,
                GattProtectionLevel,
                GattServiceProvider,
                GattServiceProviderAdvertisementStatus,
                GattServiceProviderAdvertisingParameters,
                GattWriteOption,
            )
            from winrt.windows.storage.streams import DataReader, DataWriter
        except ImportError as exc:
            sys.exit(f"Import failed ({exc}); on Windows the server "
                     "needs the winrt-* packages - they arrive as "
                     "dependencies of bleak 3.x (pip install bleak)")
        self._AdvertisementStatus = GattServiceProviderAdvertisementStatus
        self._GattWriteOption = GattWriteOption
        self._DataReader = DataReader
        self._DataWriter = DataWriter
        self._loop = asyncio.get_running_loop()
        self._adv_status_handler = self._on_advertisement_status_changed
        self._read_handler = self._on_read_requested
        self._write_handler = self._on_write_requested

        result = await GattServiceProvider.create_async(UUID(SERVICE_UUID))
        if result.error != BluetoothError.SUCCESS:
            raise RuntimeError("GattServiceProvider.create_async "
                               f"failed: {result.error}")
        self._provider = result.service_provider
        self._adv_token = self._provider.add_advertisement_status_changed(
            self._adv_status_handler)

        # No static value: reads are answered dynamically by the
        # read-request handler, exactly as in bless's backend.
        params = GattLocalCharacteristicParameters()
        # WRITE_WITHOUT_RESPONSE declared too: firmware before
        # v3.4.1 wrote its info that way, and Windows silently
        # drops such writes to a characteristic that doesn't
        # declare the property (the Dec 9-10 field failure where
        # the read landed and the write never surfaced).
        params.characteristic_properties = (
            GattCharacteristicProperties.READ |
            GattCharacteristicProperties.WRITE |
            GattCharacteristicProperties.WRITE_WITHOUT_RESPONSE)
        params.read_protection_level = GattProtectionLevel.PLAIN
        params.write_protection_level = GattProtectionLevel.PLAIN
        char_result = await self._provider.service.create_characteristic_async(
            UUID(INFO_UUID), params)
        if char_result.error != BluetoothError.SUCCESS:
            raise RuntimeError("create_characteristic_async failed: "
                               f"{char_result.error}")
        self._characteristic = char_result.characteristic
        self._read_token = self._characteristic.add_read_requested(
            self._read_handler)
        self._write_token = self._characteristic.add_write_requested(
            self._write_handler)

        adv_parameters = GattServiceProviderAdvertisingParameters()
        adv_parameters.is_discoverable = True
        adv_parameters.is_connectable = True
        self._adv_parameters = adv_parameters
        self._want_advertising = True
        self._call_start_advertising()
        print(f"[emu] {self.status_line()}")

    async def stop(self):
        # Clear the flag first: the Stopped status our own
        # stop_advertising() raises must not trigger a restart.
        self._want_advertising = False
        if self._characteristic is not None:
            if self._read_token is not None:
                self._characteristic.remove_read_requested(self._read_token)
                self._read_token = None
            if self._write_token is not None:
                self._characteristic.remove_write_requested(self._write_token)
                self._write_token = None
            self._characteristic = None
        if self._provider is not None:
            if self._adv_token is not None:
                self._provider.remove_advertisement_status_changed(
                    self._adv_token)
                self._adv_token = None
            self._provider.stop_advertising()
            self._provider = None

    # -- WinRT event handlers -----------------------------------------
    # These fire on WinRT threads, not the asyncio loop, and follow
    # bless 0.2.6's WinRT backend (server.py read_characteristic /
    # write_characteristic) exactly: take the deferral, fetch the
    # request by running get_request_async() on a throwaway event
    # loop on THIS thread, serve it synchronously, complete the
    # deferral. The first version of this class handed the request
    # to the emu's main loop via run_coroutine_threadsafe instead;
    # in the first field run the pet's write never surfaced - no
    # log, no error, no capture. Processing in-thread removes that
    # whole failure class, and every request is now logged with its
    # byte count as it arrives, so whatever a peer actually sends
    # is visible in the emu's output.

    @staticmethod
    def _enum_label(value):
        """'NAME (n)' for a WinRT enum member, for honest logs."""
        try:
            return f"{value.name} ({int(value)})"
        except (AttributeError, TypeError, ValueError):
            return str(value)

    def _fetch_request(self, args):
        """Run args.get_request_async() to completion on the
        calling (WinRT) thread, bless-style."""
        async def _get():
            return await args.get_request_async()
        loop = asyncio.new_event_loop()
        try:
            return loop.run_until_complete(_get())
        finally:
            loop.close()

    def _on_read_requested(self, sender, args):
        try:
            deferral = args.get_deferral()
        except Exception as exc:
            print(f"[emu] read request failed: {exc!r}")
            return
        try:
            request = self._fetch_request(args)
            if request is None:
                print("[emu] read request arrived but produced no "
                      "request object (peer already gone?)")
                return
            writer = self._DataWriter()
            writer.write_bytes(self._value)
            request.respond_with_value(writer.detach_buffer())
            print(f"[emu] read request: served {len(self._value)} "
                  f"bytes {self._value!r}")
        except Exception as exc:
            print(f"[emu] read request failed: {exc!r}")
        finally:
            try:
                deferral.complete()
            except Exception as exc:
                print(f"[emu] read deferral failed: {exc!r}")

    def _on_write_requested(self, sender, args):
        try:
            deferral = args.get_deferral()
        except Exception as exc:
            print(f"[emu] write request failed: {exc!r}")
            return
        try:
            request = self._fetch_request(args)
            if request is None:
                print("[emu] write request arrived but produced no "
                      "request object (peer already gone?)")
                return
            # request.offset is ignored, as in bless's backend: the
            # pet sends its whole info block in a single write.
            reader = self._DataReader.from_buffer(request.value)
            value = bytearray()
            for _ in range(reader.unconsumed_buffer_length):
                value.append(reader.read_byte())
            self._value = bytes(value)
            try:
                peer = json.loads(self._value.decode("utf-8"))
                print(f"[emu] write request: {len(self._value)} "
                      f"bytes, peer info: {peer}")
            except (ValueError, UnicodeDecodeError):
                print(f"[emu] write request: {len(self._value)} "
                      f"bytes, not valid JSON: {self._value!r}")
            if request.option == self._GattWriteOption.WRITE_WITH_RESPONSE:
                request.respond()
        except Exception as exc:
            print(f"[emu] write request failed: {exc!r}")
        finally:
            try:
                deferral.complete()
            except Exception as exc:
                print(f"[emu] write deferral failed: {exc!r}")

    # -- advertising self-healing --------------------------------------
    # The state machine, and the field failure that shaped it:
    #
    # Windows fires AdvertisementStatusChanged on every transition,
    # including a startup sequence of ABORTED (error SUCCESS)
    # immediately followed by STARTED - the first start "aborts",
    # then advertising comes up anyway. The Dec 9 self-heal
    # scheduled a restart on that ABORTED and fired it 1s later
    # without re-checking state; by then advertising was STARTED,
    # so the redundant start_advertising() raised
    # E_ILLEGAL_METHOD_CALL and knocked the working advertisement
    # off the air. No further status event fired, so nothing ever
    # healed it, and the pet searched in vain. (Dec 9's first run
    # worked precisely because it had no restart logic.)
    #
    # Rules now:
    #   * A status event only *schedules* a heal; the decision is
    #     made at fire time from the provider's LIVE status
    #     (advertising_needs_restart). STARTED at fire time means
    #     the pending restart cancels itself, loudly.
    #   * E_ILLEGAL_METHOD_CALL from start_advertising means
    #     "already started" - success, not failure.
    #   * After any attempt the resulting status is logged; if it
    #     still isn't Started, another heal is scheduled with
    #     backoff, capped, and giving up is logged too. No silent
    #     bad states: status_line() is printed periodically while
    #     waiting, so a retest log alone proves whether the
    #     advertisement is on air.
    #   * The local GATT API surfaces no general peer-disconnect
    #     event; this status watch is also what catches advertising
    #     stopping after a connection ends.

    def _current_status_value(self):
        """Live advertisement status as an int, or the last event's
        value if the provider can't be asked."""
        if self._provider is not None:
            try:
                return int(self._provider.advertisement_status)
            except Exception:
                pass
        return self._adv_status_value

    def _status_label(self, value):
        names = {ADV_CREATED: "CREATED", ADV_STOPPED: "STOPPED",
                 ADV_STARTED: "STARTED", ADV_ABORTED: "ABORTED"}
        return f"{names.get(value, 'UNKNOWN')} ({value})"

    def status_line(self):
        """One-line proof-of-life for the waiting loop's log."""
        if self._provider is None:
            return "advertising: no provider (not started?)"
        return (f"advertising: "
                f"{self._status_label(self._current_status_value())}")

    def _call_start_advertising(self):
        """start_advertising() with the already-started case folded
        into success. Returns True if the call was accepted (or
        was redundant), False on a real failure."""
        try:
            self._provider.start_advertising(self._adv_parameters)
            return True
        except Exception as exc:
            if is_illegal_method_call(exc):
                print("[emu] start_advertising: already started "
                      "(E_ILLEGAL_METHOD_CALL) - treating as success")
                return True
            print(f"[emu] start_advertising failed: {exc!r}")
            return False

    def _on_advertisement_status_changed(self, sender, args):
        try:
            print(f"[emu] advertising status: "
                  f"{self._enum_label(args.status)} "
                  f"(error: {self._enum_label(args.error)})")
            self._adv_status_value = int(args.status)
            if self._adv_status_value == ADV_STARTED:
                # Healthy: consecutive-failure count resets. Any
                # pending restart will see STARTED at fire time
                # and cancel itself.
                self._adv_restarts = 0
            if advertising_needs_restart(self._adv_status_value,
                                         self._want_advertising):
                self._schedule_advertising_restart()
        except Exception as exc:
            print(f"[emu] advertising status handler failed: {exc!r}")

    def _schedule_advertising_restart(self):
        if self._adv_restart_pending or self._loop is None:
            return
        self._adv_restart_pending = True
        try:
            asyncio.run_coroutine_threadsafe(
                self._restart_advertising(), self._loop)
        except RuntimeError as exc:  # loop already closed (shutdown)
            self._adv_restart_pending = False
            print(f"[emu] advertising restart dropped: {exc}")

    async def _restart_advertising(self):
        reschedule = False
        try:
            delay = min(
                self.ADV_RESTART_DELAY_S * (2 ** self._adv_restarts),
                self.ADV_RESTART_MAX_DELAY_S)
            await asyncio.sleep(delay)
            if not self._want_advertising or self._provider is None:
                return
            # Decide from LIVE state, not from the event that
            # scheduled us - it may be stale (ABORTED then STARTED
            # is the normal Windows startup sequence).
            status = self._current_status_value()
            if not advertising_needs_restart(status,
                                             self._want_advertising):
                print(f"[emu] advertising restart not needed - "
                      f"status is {self._status_label(status)}; "
                      "leaving it alone")
                self._adv_restarts = 0
                return
            if self._adv_restarts >= self.ADV_RESTART_MAX_ATTEMPTS:
                print(f"[emu] advertising still "
                      f"{self._status_label(status)} after "
                      f"{self._adv_restarts} restart attempts - "
                      "giving up; the pet will not see this emu. "
                      "Check the Bluetooth radio / restart the emu.")
                return
            self._adv_restarts += 1
            print(f"[emu] restarting advertising "
                  f"(attempt {self._adv_restarts})")
            self._call_start_advertising()
            # Give Windows a beat to land the transition, then
            # report where we actually ended up.
            await asyncio.sleep(0.5)
            status = self._current_status_value()
            print(f"[emu] after restart attempt "
                  f"{self._adv_restarts}: {self.status_line()}")
            if status == ADV_STARTED:
                self._adv_restarts = 0
            elif advertising_needs_restart(status,
                                           self._want_advertising):
                reschedule = True
        finally:
            self._adv_restart_pending = False
        if reschedule:
            self._schedule_advertising_restart()


class Emu:
    def __init__(self, args):
        self.id = args.id
        self.stats = {"hp": args.hp, "atk": args.atk, "spd": args.spd,
                      "def": args.defense, "lvl": args.lvl}
        self.timeout = args.timeout
        self.address_override = args.address
        self.never_dial = args.never_dial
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
        seen = server.value
        while not self.done.is_set():
            await asyncio.sleep(0.1)
            value = server.value
            if value == seen:
                continue
            seen = value
            try:
                peer = json.loads(value.decode("utf-8"))
            except (ValueError, UnicodeDecodeError):
                print(f"[emu] ignoring unparseable write "
                      f"({len(value)} bytes): {value!r}")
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
        except ImportError as exc:
            sys.exit(f"Import failed ({exc}); if bleak is installed, "
                     "this is a version clash, not a missing package")

        self.own_address = (self.address_override or
                            local_adapter_address())
        if self.own_address is None and sys.platform == "win32":
            try:
                self.own_address = await local_adapter_address_winrt()
            except Exception as exc:
                print(f"[emu] could not read the adapter address "
                      f"from WinRT ({exc})")
        if self.own_address:
            print(f"[emu] adapter address: {self.own_address}")
        else:
            print("[emu] WARNING: could not read the adapter address; "
                  "the role rule needs it. Pass --address if the emu "
                  "and the pet disagree about who dials.")

        # Peripheral half: advertise + hold our info block. Native
        # WinRT server on Windows; bless everywhere else.
        info = self.info_json().encode("utf-8")
        if sys.platform == "win32":
            server = WinRTInfoServer(info)
        else:
            server = BlessInfoServer(f"OpenPET-{self.id}", info)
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
        last_status_log = time.monotonic()
        try:
            while not self.done.is_set():
                # Proof-of-life: a retest log should settle whether
                # our advertisement is on air without guesswork.
                if time.monotonic() - last_status_log >= 15:
                    last_status_log = time.monotonic()
                    print(f"[emu] still waiting - "
                          f"{server.status_line()}")
                if "device" in found and self.own_address:
                    device = found.pop("device")
                    decider = initiator_for(self.own_address,
                                            device.address)
                    if decider == self.own_address.lower() and \
                            not self.never_dial:
                        await self.try_connect(device)
                        if self.done.is_set():
                            break
                    else:
                        print("[emu] waiting to be dialled "
                              "(her address is lower, or "
                              "--never-dial)... "
                              f"({server.status_line()})")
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
    # Advertising state machine: restart only from genuinely-down
    # states while the server should be up. STARTED must never
    # restart (the Dec 10 E_ILLEGAL_METHOD_CALL failure).
    assert advertising_needs_restart(ADV_ABORTED, True)
    assert advertising_needs_restart(ADV_STOPPED, True)
    assert not advertising_needs_restart(ADV_STARTED, True)
    assert not advertising_needs_restart(ADV_CREATED, True)
    assert not advertising_needs_restart(ADV_ABORTED, False)
    assert not advertising_needs_restart(None, True)
    # E_ILLEGAL_METHOD_CALL detection, as the winrt projection
    # surfaces it (HRESULT in args / .winerror).
    illegal = OSError(22, "A method was called at an unexpected "
                      "time.", None, -2147483634)
    assert is_illegal_method_call(illegal)
    assert not is_illegal_method_call(OSError(22, "other"))
    assert not is_illegal_method_call(RuntimeError("nope"))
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
    ap.add_argument("--never-dial", "--never-wait", dest="never_dial",
                    action="store_true",
                    help="never initiate; always wait for the pet to "
                         "dial (Windows advertises a randomized "
                         "address, so the lower-MAC rule can be "
                         "computed on different inputs by each side)")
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
