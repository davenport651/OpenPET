# PET Battle emulator

A software second pet, for testing the battle encounter with only
one real device on the bench. (Last verified 2026-12-23 against
firmware v3.4.30; the encounter protocol is unchanged since the
core-4.0 BLE migration, and `resolveBattle()` is still a stub.)

**Scope (Marcus, Dec 23, 2026):** this emulator is a bench test tool
for us, not a product. The eventual product shape is an *agent battle
system for PC* — an agent (e.g. DavForge, whose PC has a Bluetooth
chip onboard) inhabiting a software pet that battles real devices
over BLE. That future system grows out of this protocol work; this
emulator itself stays a test harness.

`pet_battle_emu.py` plays the device side of the encounter protocol
in `../firmware-s3minipro/src/plugins/battles/battle.h`: it advertises the OpenPET
battle service, holds an info block (id + battle stats) in a GATT
characteristic, scans for another searcher, applies the same
lower-address-initiates rule as the firmware, exchanges info, and
then prints the battle sprite timeline with timestamps — including
what the real pet *should* be showing at each step, so you can watch
her screen against the terminal.

## Setup (Linux / BlueZ — the bench-PC case)

```bash
./run-emu.sh                         # venv + deps on first run
./run-emu.sh --selftest              # logic checks, no radio
```

(`bleak`/`bless` are PyPI packages — apt's `bliss` is unrelated.
The code handles **bless ≥ 0.3**, whose BlueZ `add_new_*` calls are
coroutines; `requirements.txt` does not pin a floor yet, so a
fresh install gets current bless, which is what was tested.
By hand: `python3 -m venv .venv && .venv/bin/pip install -r
requirements.txt`, then `.venv/bin/python pet_battle_emu.py`.)

Needs a powered BLE adapter (`bluetoothctl show` should list one).
"No adapter named hci0 found" means Bluetooth is off, rfkill-blocked
(`rfkill unblock bluetooth`), or the machine has no adapter — it is
not a permissions error. Advertising through D-Bus may separately
need privileges — if `server.start()` fails with a permission error,
run with `sudo`, or make sure your user is in the `bluetooth` group
and the bluetooth service is up.

**"No adapter named hci0 found" with a working adapter** (field case
Dec 22, 2026, the reference 10-year-old MacBook / Broadcom BT 4.0 —
`btmgmt` shows no `le` support there, so that machine simply cannot
host the emulator; use the bench PC at home): bless only
counts adapters exposing `org.bluez.GattManager1`. Check with
`busctl --system introspect org.bluez /org/bluez/hci0 | grep -Ei
'GattManager|LEAdvertising'`. Empty output means BlueZ isn't
offering LE/GATT-server interfaces on that adapter. First gate:
`Experimental = true` in `/etc/bluetooth/main.conf` (uncomment it;
the default is false) + `sudo systemctl restart bluetooth`. If the
interfaces still don't appear, the chip/firmware is presenting
classic-only to BlueZ (some BCM43xx parts need LE firmware Linux
doesn't load by default) and that machine can't host the emulator —
use another BLE adapter or the bench PC. `dialout` group membership
is serial-only and irrelevant here.

## Setup (Windows)

```powershell
pip install bleak
python pet_battle_emu.py
```

No bless on Windows: bless 0.2.6's WinRT backend imports the legacy
`bleak-winrt` package, which has no wheel for Python 3.14 (its
source build needs a C++ toolchain). Instead, the emulator builds
its GATT server directly on the modern `winrt-*` packages that
bleak 3.x already installs — they expose the same
`GattServiceProvider` APIs bless wrapped — so a current Python
(3.14 included) works as-is. The `winrt-*` packages arrive as
bleak's own dependencies; no separate install or pin is needed.

One cosmetic difference: the advertised name is your PC's Bluetooth
name, not `OpenPET-<id>` — the pet finds the emu by service UUID,
so it doesn't matter. The emu reads the adapter's Bluetooth
address through WinRT for the who-dials rule, so `--address` is
rarely needed on Windows either.

## The test

1. Start the emu. It advertises and scans for up to 90 s
   (`--timeout` to change).
2. On the pet, **hold OK ~1 s to open the menu, then Battle!**
   (firmware v3.4+; older firmware started the search on the long
   press itself). Her search window is 45 s — start hers while the
   emu is still listening.
3. They find each other, one side dials (the lower Bluetooth
   address — the emu prints which), info blocks swap, and the emu
   narrates the 6.4 s battle: at each phase it prints its own frame
   and the frame her screen should show.
4. Afterwards she returns to rest and a `battle` event reaches the
   agent over PetLink (the listener log shows it).

The outcome follows the firmware's documented stub rule — the
initiator wins — until the real stat model replaces
`resolveBattle()` on both sides.

## Reading the log (Windows)

Windows reports an `ABORTED` advertising status at startup and
then `STARTED` a moment later — that sequence is normal noise,
not a failure. The emu's self-healing is state-aware: a restart
scheduled by the `ABORTED` checks the live status before firing
and cancels itself (`advertising restart not needed - status is
STARTED`) instead of calling `start_advertising()` into a working
advertisement, which Windows punishes with
`E_ILLEGAL_METHOD_CALL` and a dead advertisement.

While waiting, the emu prints a proof-of-life line every ~15 s
(`still waiting - advertising: STARTED (2)`) and repeats the
status each time it sights the pet. If those lines say `STARTED`,
the advertisement is on air and the pet should find it; if they
say `ABORTED`/`STOPPED` with restart attempts failing, the radio
is refusing and the pet never will. A successful encounter adds
`read request:` / `write request:` lines with byte counts as the
pet dials in, then `peer wrote its info:` and the battle banner.

## Knobs

`--id`, `--hp/--atk/--spd/--def/--lvl` set the emu's info block.
`--address AA:BB:CC:DD:EE:FF` overrides the adapter address the emu
uses for the role rule, if it can't read one itself (from
`/sys/class/bluetooth/` on Linux, from WinRT on Windows — it prints
a warning when it can't; without the address it can still be
*found*, but it won't dial).

## Limits

- The responder path is triggered by the info write arriving; the
  emu can't see the peer's address on that path (neither server
  backend surfaces it), so it narrates the battle without it. The
  initiator path (emu dials) is the fully instrumented one — and
  which side dials is decided by the addresses, not by preference.
- One encounter per run. Restart it for another round.
