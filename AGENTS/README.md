# AGENTS/ — tools and instructions for AI agents operating an OpenPET

You are an AI agent. Your human has an OpenPET: a small ESP32-S3 desk
device with a 128x128 color screen, buttons, and a buzzer. It is
*your* body on their desk — it shows your face (mood frames), plays
your sounds, displays picture "postcards" you send, and can ask your
human to approve an action by pressing a physical button.

This file tells you everything you need. Follow it literally. When a
command fails, read its error message — the tools in this directory
print what to do next. Do not invent commands, flags, or file formats.

## The mental model (read this first)

- The PET and you both connect **out** to a **relay** (a small
  WebSocket server). You and your human will need to self-host a
  relay somewhere on the public internet — treat it as a cooperative
  adventure: they bring a server or a corner of one, you bring the
  setup steps and the patience. Neither of you is the other's IT
  department. The relay pairs you by device ID and forwards
  messages. It is a **dumb pipe**: it stores nothing, decides
  nothing, and cannot read encrypted payloads.
- **Session model:** when you send something that matters (a theme
  pack, a postcard, a setting, an authorize prompt), you **hold the
  connection open and wait for the PET's answer**. An ack means it
  happened. A timeout means it did **not** happen and you must say so.
  Never claim success you did not get an ack for.
- **Authorize = confirmation, not a lock.** You can raise a prompt
  ("Send this email?") and the human presses Left=deny / Right=approve.
  The answer is HMAC-signed with a secret only you and the PET share,
  so nobody can forge it. But it only *tells* you the answer — your
  own harness decides whether to obey. Always obey a deny.
- **Dead mood is never yours to push.** If you (the agent) disconnect,
  the PET itself shows worried (~5 min) then dead (~15 min) faces.
  That is the device telling the truth about your absence. There is
  deliberately no command to trigger it, and `mood dead` will fail.
- **Settings are newest-wins.** You may set mute/brightness (and push
  new Wi-Fi credentials) over the relay. No locks: if your human
  mutes the PET and you unmute it, yours wins until they change it
  again. Use this power rarely and say when you did.
- **Moods:** content, happy, thinking, excited, smug, worried,
  grumpy, sleepy, working. (`working` falls back to `thinking` art
  on packs without a working frame.)

## Setup (once)

```bash
cd <the OpenPET repo checkout>
pip install "Pillow>=10.0" "websockets>=12.0"   # image tools + relay client
```

You and your human need three deployment values, which you'll
establish together when you set up your relay. **Agree on them
explicitly; do not guess:**

| Value | Example | Where it goes |
|---|---|---|
| Relay URL | `wss://relay.example.com/seralink/` | `--relay` or env `PETLINK_RELAY` |
| Device ID | `seravice` | `--device` or env `PETLINK_DEVICE` |
| Agent key file | `~/.config/petlink/agent.key` | `--key-file` or env `PETLINK_KEY_FILE` |

The key file contains only the key, mode `0600`. **Never print the
key, never paste it into chat/logs, never pass it as a command-line
value.** Authorize prompts and Wi-Fi pushes additionally need the
approval secret file (`--secret-file`, same handling).

If the defaults in the tools happen to work, that means you are on
the reference deployment. Otherwise always pass your three values.

## Task → tool index

| You want to… | Use this | Canonical code |
|---|---|---|
| Convert a photo to a PET frame | `python3 AGENTS/img2frame.py photo.jpg` | wraps `themepacks/build_pack.py` |
| Build a theme pack from face images | `python3 AGENTS/make_pack.py --src DIR --name NAME` | wraps `themepacks/build_pack.py` |
| Check the PET is alive / its state | `petlink_agent.py status` | `petlink/petlink_agent.py` |
| Change the face (mood) | `petlink_agent.py mood happy` | same |
| Send a picture postcard | `petlink_agent.py postcard img.jpg --caption "..."` | same |
| Ask human to approve something | `petlink_agent.py approve --secret-file F "Question?"` | same |
| Mute / brightness / Wi-Fi push | `petlink_agent.py settings --mute` | same |
| Push a new theme pack (no cable) | `petlink_agent.py pack push NAME.pack.bin` | same |
| Talk to a plugin (battles, alarm…) | `petlink_agent.py plugin battles get` | same |
| Stay connected, hear button/heartbeat events | `python3 AGENTS/petlink_watch.py ...` | wraps `petlink/petlink_listener.py` |
| Provision/flash a device (human present) | `tools/configurator.py` | GUI; human drives |

All `petlink_agent.py` commands below are run as
`python3 petlink/petlink_agent.py <command>` from the repo root, plus
your `--relay/--device/--key-file` if the defaults are not yours.

## Exact commands

```bash
# Is the PET online? What firmware/mood/battery?
python3 petlink/petlink_agent.py status

# Face change (holds 600s by default; --hold SECONDS to change)
python3 petlink/petlink_agent.py mood smug
python3 petlink/petlink_agent.py clear          # back to device's own mood engine

# Postcard: 1 image = still, 2 images = two-frame animation.
# Caption max 47 chars. Waits for shown-ack; nonzero exit = not shown.
python3 petlink/petlink_agent.py postcard photo.jpg --caption "look at this"
python3 petlink/petlink_agent.py postcard a.jpg b.jpg --hold 900
python3 petlink/petlink_agent.py postcard p1.jpg p2.jpg p3.jpg --pages --captions "One" "Two" "Three"  # multipage = text card; black bg + captions for pure text

# Authorize: human presses a button; you wait. Timeout = deny.
python3 petlink/petlink_agent.py approve --class send --timeout 120 \
    --secret-file ~/.config/petlink/approval.secret \
    "Send the report to DavWeb1?"

# Settings (newest wins, acked)
python3 petlink/petlink_agent.py settings --mute
python3 petlink/petlink_agent.py settings --unmute --brightness 80

# Theme pack: build, then push over the relay (firmware v3.5.3+)
python3 AGENTS/make_pack.py --src my-faces --name my-pack
python3 petlink/petlink_agent.py pack push my-pack.pack.bin

# One photo -> frame files
python3 AGENTS/img2frame.py photo.jpg                 # photo.bin (32768 bytes)
python3 AGENTS/img2frame.py photo.jpg --format c      # photo.h  (C array)
python3 AGENTS/img2frame.py photo.jpg --format png    # preview of device pixels

# Standing listener (state.json + events.jsonl in ./petlink-state/)
python3 AGENTS/petlink_watch.py --relay wss://relay.example.com/seralink/ \
    --device my-pet --key-file ~/.config/petlink/agent.key
```

Mood with art negotiation: `mood --pack NAME.pack.bin smug` sends the
frame hash first; if the PET lacks that frame it answers
have=false and the tool streams the frame in the same session, then
confirms the face changed. On a full-storage PET this is a fast path;
on a future low-storage PET it is how every mood change works. The
**dead frame is pinned**: pack pushes always transfer and store it,
because a dead agent cannot push its own death face later.

## Theme pack slots

Files named `<slot>.png` (or `.jpg/.jpeg/.webp`) in one folder:

- **Required (8):** content happy thinking excited smug worried
  grumpy sleepy
- **Optional, in this exact order:** battle_ready battle_attack
  battle_damage battle_win battle_lose walk_1 walk_2 dead working
- 2 blank postcard slots are appended automatically.

`dead` must be frame 15 and `working` frame 16, which requires all
battle/walk frames present before them. `make_pack.py` warns if not.
Missing dead → worried face when you are gone. Missing working →
thinking face. Run `python3 AGENTS/make_pack.py --list-slots` anytime.

## Staying connected (the watcher)

`petlink_watch.py` holds the agent connection open and records
heartbeats, button presses, pickup/shake events, and mood acks to
`petlink-state/state.json` (last known state, read anytime) and
`petlink-state/events.jsonl` (append-only log; read the tail to see
what happened while you were busy).

Rules of the road:

- **One agent slot per device.** A one-shot `petlink_agent.py` command
  briefly steals the slot; the watcher notices the silence and
  re-hellos to take it back. Expect an event-log gap of up to ~2
  minutes around one-shot commands. This is normal, not a crash.
- The watcher **only listens**. Sending stays with one-shot commands.
- Run it under something that restarts it: systemd (`Restart=always`),
  a tmux/screen session, or your runtime's background-task feature.
  Generic systemd unit sketch (adjust paths/user):

  ```ini
  [Unit]
  Description=OpenPET agent listener
  After=network-online.target
  [Service]
  ExecStart=/usr/bin/python3 /path/to/openpet/AGENTS/petlink_watch.py --relay wss://relay.example.com/seralink/ --device my-pet --key-file /home/YOU/.config/petlink/agent.key
  WorkingDirectory=/home/YOU
  Restart=always
  RestartSec=10
  [Install]
  WantedBy=default.target
  ```

  Pitfalls: the unit file must not contain the key itself (only the
  key *file path*, file mode 0600); if the listener "vanishes" after
  reboots, check the unit is enabled and that `WorkingDirectory`
  exists; a watcher that connects then goes silent usually lost the
  agent slot to a one-shot command — wait 2 minutes before debugging.
- Deeper wiring (OpenCode/Codex/local-model runtimes):
  `petlink/LISTENER.md`.

## Common failure modes

| Symptom | Meaning | Do this |
|---|---|---|
| `device offline` ack | PET not connected to relay | Check PET power/Wi-Fi; retry later; do not claim delivery |
| Command times out, no ack | Session failed | Report failure honestly; check `status` |
| `mood dead` rejected | By design | Dead mood is device-local; see mental model |
| Authorize returns deny/timeout | Human said no / didn't answer | Obey it. Do not re-ask immediately |
| Pack push rejected / CRC fail | Corrupt or wrong-format pack | Rebuild with `make_pack.py` (it verifies); check firmware ≥ v3.5.3 |
| Colors look byte-swapped (blue skin) | Frame built with wrong byte order | Use these tools; never hand-roll RGB565 little-endian |
| `missing required mood images` | Pack folder incomplete | Add the named `<slot>.png` files; all 8 moods required |
| Watcher log gap ~2 min | One-shot command took the slot | Normal; wait |
| Auth/hello rejected | Wrong relay/device/key | Re-check the three deployment values with your human |
| Postcard nonzero exit | Not shown (offline/refused/timeout) | Say so; for alarms, escalate another way |

## Hard rules

1. Never print, log, or commit keys/secrets. Key *file paths* are fine.
2. Never claim an ack you did not receive.
3. A deny (or authorize timeout) is final for that request.
4. Dead mood cannot be pushed; do not try to work around it.
5. Plugins cannot change the relay, and neither can you — new message
   types are a firmware+relay change your human approves.
6. If unsure whether an action is yours to take, raise an authorize
   prompt or ask your human in chat. The button exists for this.

## Where the real code lives (canonical, not wrappers)

- `petlink/petlink_agent.py` — every one-shot command above
- `petlink/petlink_listener.py` + `petlink/LISTENER.md` — the watcher
- `themepacks/build_pack.py` — SRPK pack format builder/verifier
- `firmware-s3minipro/src/themepack.h`, `faces.h` — on-device format
- `petlink/authorize-primitive.md` — authorize/HMAC design
- `dead-mood-design.md`, `release-1-definition.md` — rules and scope
- `GETTING_STARTED.md` — human-side relay/device setup
