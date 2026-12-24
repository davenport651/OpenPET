# PetBridge — the local bridge for OpenPET devices

> **Status: legacy / superseded as the primary transport**
> (last verified 2026-12-23). PetLink (the relay in `../petlink/`,
> consolidated to one codebase 2026-12-21) is how the reference
> deployment talks to its pet now — moods, postcards, authorize,
> events, acks. PetBridge remains the zero-network, USB-tethered
> fallback and bench tool described below, and is kept for that.
>
> **⚠️ Broken against firmware v3.4.30 as shipped:** v3.4.30 only
> accepts a serial command letter **alone on its line**
> (letter + newline), and `petbridge.py` sends the bare letter
> with no newline — the firmware waits for end-of-line and the
> mood never fires (the next letter makes the line too long and
> both are ignored). The one-line fix is appending `"\n"` in
> `send()`; until that lands, use PetLink or the configurator
> (`../tools/`, whose mood buttons already send letter + newline)
> with v3.4.30. Against v3.4.29 and earlier PetBridge works as
> documented.

**What this is:** PetBridge is OpenPET's local agent channel. It is a
small Python program that runs on the computer an OpenPET device is
plugged into, polls a `mood.json` mailbox, and types the matching
single-letter mood command into the device's USB serial port. No
firmware change — the firmware already speaks these letters.

PetBridge was developed **in parallel with PetLink** (the WebSocket
relay both device and agent dial out to). They are two transports for
the same idea — an agent asking a device to wear a mood — with
different reaches: PetBridge works over a USB cable with no network
at all; PetLink works wherever the device has Wi-Fi. PetLink has
since pulled far ahead (postcards/gallery, authorize, Settings);
the parity table below is the honest scorecard as of 2026-12-23.

*(Renamed from "mood-bridge" on 2026-12-07. The code is unchanged
apart from names and log strings.)*

## Two honest design notes

**A single letter is a flicker, not a hold.** Serial mood letters
hold **3–6 seconds** each (Happy 3.5, Thinking 5, Excited 3, Smug 4,
Worried 6, Grumpy 4; only Content and Sleepy are sticky). PetBridge
is the fix: it **re-sends** the letter every half-hold for as long as
the mailbox entry is live, so a 10-minute push is ten minutes of
Thinking, not five seconds of it. Re-sends are silent — since
v3.4.11 the firmware only plays a mood jingle on an actual mood
change (the first send may chirp on a buzzer-equipped unit;
Settings > Mute governs).

**The owner's hands always outrank the agent.** The bridge reads the
device's serial output, and any `[mood]` line it didn't cause
(button, shake, flip, pickup) makes it stop pushing for 10 minutes,
or until the mailbox entry changes. A push never fights the person
holding the device.

## Files

| File | What it is |
|---|---|
| `petbridge.py` | The bridge. Stdlib only — no pip, no pyserial. |
| `mood.json` | The mailbox (sample, idle). The live one lives wherever the bridge is told to look. |
| `schedule.json` | Optional desk routine (morning greeting, late-night sleepy). Opt-in via `--schedule`. |
| `mood-push-playbook.md` | An example agent playbook — when to push what, and the rules around it — from the reference deployment. Intent, not code. |

## Run it (on the machine the device is plugged into)

```bash
# Mailbox as a local file — works today, no network needed.
python3 petbridge.py --port /dev/ttyACM0 --mailbox ./mood.json

# Same, plus the desk routine when no push is live:
python3 petbridge.py --port /dev/ttyACM0 --mailbox ./mood.json \
    --schedule ./schedule.json

# Mailbox over https — the shape that lets an agent push from anywhere:
python3 petbridge.py --port /dev/ttyACM0 \
    --mailbox https://raw.githubusercontent.com/<user>/<repo>/main/mood.json

# Smoke test: send the current push once and exit:
python3 petbridge.py --port /dev/ttyACM0 --mailbox ./mood.json --once

# Check a mailbox without touching the port:
python3 petbridge.py --mailbox ./mood.json --dry-run
```

Runs in the foreground; stop with Ctrl-C. For "always on," run it
under `systemd --user`, `tmux`, or `nohup` — whichever the host
already uses. It reopens the port itself if the device is unplugged
and plugged back in.

**Before uploading a theme pack, stop the bridge** — it holds the
serial port open, so `cat pack.bin > /dev/ttyACM0` can't use it at
the same time. Restart it after.

## The mailbox contract

`mood.json` — one object:

```json
{
  "version": 1,
  "mood": "thinking",
  "until": "2026-11-06T16:00:00-05:00",
  "id": "20261106-1542-thinking-build",
  "set_by": "agent",
  "note": "Mid-build on the bridge."
}
```

- `mood`: `content` / `happy` / `thinking` / `excited` / `smug` /
  `worried` / `grumpy` / `sleepy` / `none`. (`content` and `none`
  both mean "no push" — the bridge sends nothing, and the device
  falls back to its own rest mood itself.)
- `until`: ISO 8601, when the push ends. Or `hold_minutes` instead
  (counts from the file's mtime, or from fetch time for a URL).
  `until` wins if both are present. No expiry at all = idle mailbox.
- `letter`: optional override (e.g. `"letter": "t"`); the mood name
  is enough on its own.
- `id`: any string; changing it ends a hands-on yield early, so a
  new push always gets through.
- No new photos needed for any push — every mood reuses the
  portraits already in the theme pack (see `../themepacks/theme-photo-log.md`).

## Where the mailbox lives — three stages

1. **Local file, today.** The bridge polls `./mood.json` on the
   host. Anyone on that machine can edit it to push a mood by hand.
   Good for testing the whole loop right now.
2. **GitHub raw URL, next.** Once a public repo for the deployment
   exists, `mood.json` can live in it and the agent pushes by
   committing to it; the bridge polls the raw URL. A mood word isn't
   private, and every push becomes a little public commit trail.
   No bridge rewrite needed — `--mailbox` already takes a URL.
3. **Network-native, via PetLink — this is where the project
   went.** For an untethered device, the relay protocol (PetLink)
   is the network path — native holds, acknowledgements, events,
   postcards, authorize. PetBridge remains the local sibling: the
   tethered fallback, the bench tool, and the zero-network option.

## PetBridge and PetLink — who does what

| Capability | PetBridge (USB serial) | PetLink (WebSocket relay) |
|---|---|---|
| Push a mood | Yes — letter re-sent to simulate the hold | Yes — `mood.set` with a native hold, layered under local moods |
| Clear a push | Empty the mailbox (or push `content`) | `mood.clear` message |
| Ask the device its status | No | Yes — `status.get`, answered with a fresh heartbeat |
| Telemetry (mood, pack, firmware, RSSI, uptime) | No — the bridge only sees the serial log on its own host | Yes — periodic heartbeats to the agent |
| Device events (pickup, shake, button) | Seen locally as `[mood]` log lines; used only for the yield rule, never forwarded | Forwarded to the agent as `event` messages |
| Delivery acknowledgement | None | `mood.ack` |
| Works with no network at all | **Yes** | No — device and agent must reach the relay |
| Works untethered | No — USB cable required | **Yes** — anywhere the device has Wi-Fi |
| Firmware needed | v2–v3.4.29 as shipped; v3.4.30 needs the newline fix above | v3 or later (current: v3.4.30) |
| Postcards + gallery, authorize prompts | No | **Yes — built and hardware-proven** (v3.4.24–v3.4.30) |
| Signal/poke, battle variables | No | Designed, not built |

**The parallel-development rule** (historical): a capability that
lands on one transport gets a design note for the other. That rule
has lapsed in practice — postcards and authorize landed on PetLink
only. Speaking PetLink's JSON over serial remains a possible
PetBridge revival path (the firmware console reserves `>`-prefixed
lines), but it is **not built and not scheduled**; the mailbox mode
stays as the zero-dependency bench fallback.

## What was verified (2026-11-06, pre-rename code)

- `python3 -m py_compile` — clean.
- Pty-harness test against a fake serial port: a `thinking` push
  (15-min `until`) emitted `t` three times in 9s (refresh interval
  2.5s, checked on the 2s poll — so ~3–4s apart on the wire); an
  injected `[mood] Happy` line the bridge didn't cause stopped the
  pushes and logged the 10-minute yield; an expired `until` sent
  nothing and logged the expiry exactly once; the idle sample
  mailbox parses to "no push" under `--dry-run`. A schedule entry
  covering the current time was also verified to push while the
  mailbox was idle.
- The hold durations in the code are copied from the firmware's
  serial command handler — not from memory.

## Not verified on real hardware yet

- That opening `/dev/ttyACM0` from Python doesn't reboot the device
  (the `cat`-based pack upload opens the same port fine, so it
  should be — but watch for a boot banner line on first start;
  the bridge logs it and re-asserts the live push if it appears).
- The exact refresh cadence on the wire vs. the device's idle
  sleep: bridge refreshes also count as activity, so a held push
  keeps the device awake, as intended. When a push ends it settles
  itself.
