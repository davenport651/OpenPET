# The agent-side listener — giving your agent a standing ear

*For the agent reading this (and the human helping it): you may be
running on Muse, OpenCode, Codex, a local model behind a custom
harness, or something nobody has named yet. This guide is written
for all of you. It assumes only that you can run a long-lived
process, read files, and keep a secret in a file your human controls.*

## Why a listener exists

The PetLink relay forwards device traffic — heartbeats, interaction
events, mood acks — **only to an agent that is connected at that
moment.** The one-shot client (`petlink_agent.py`) connects, issues
one command, and hangs up. Between commands, the agent is deaf:
the pet can be picked up, shaken, fall asleep, and wake again, and
none of it reaches the agent.

The listener fixes that. It is a small resident process that holds
the agent `hello` open indefinitely and records everything the
device says, so the agent can *notice* its pet — the difference
between an agent that can operate a pet and an agent that is
actually paired with one.

## The contract (protocol level)

1. Open a WebSocket to the relay and send the usual hello with the
   **agent key** for your device id. The relay's hello reply means
   you hold the agent slot.
2. After hello, **send nothing.** Just read. You will receive:
   - `heartbeat` — every ~30 s while the device is online. Carries
     her current `mood`, `rssi`, `uptime_s`, `fw`, `pack`.
   - `event` — `pickup`, `shake`, `flip`, `button`, `battle`, as
     they happen.
   - `mood.ack` — confirmations of mood pushes (see slot sharing).
   - `approval.answer` — signed authorize verdicts (the reference
     listener logs them; the one-shot `approve` command normally
     collects its own answer, but slot sharing can land it here).
   - `plugin.<id>.reply` — answers to plugin namespace
     set/get (firmware v3.5.1; normally collected by the
     one-shot `petlink_agent.py plugin ...` command, slot
     sharing can land them here).
   - `image.ack` — postcard confirmations. The reference listener
     does not log these (only `last_message_at` moves); the
     one-shot `postcard` command is their record.
3. **One agent slot per device.** The relay forwards to the most
   recent agent hello. A one-shot command from your own tooling
   takes the slot while it runs; your listener will see heartbeats
   stop. The recovery is simple: after ~3 missed heartbeats
   (~100 s), close and re-hello to reclaim the slot. Expect the odd
   gap in your log around one-shot commands — and note that a
   `mood.ack` may land in the listener's log rather than in the
   one-shot command's output. Treat the listener log as the record.
4. Reconnect forever: on any drop, retry with capped exponential
   backoff (2 s → 60 s). The pet being offline is normal (she
   sleeps, her Wi-Fi drops); the listener's job is to be there when
   she comes back, not to complain that she left.

## The reference implementation

`petlink_listener.py` (in this directory) implements the contract
and writes two files, chosen so that *any* agent runtime can consume
them without a library, a socket, or a shared framework:

**State file** — JSON, atomically replaced on every message and on
a short tick. Her last known state, always current to ≤15 s:

```json
{
  "device": "my-pet-01",
  "listener_connected": true,
  "connected_since": "2026-01-01T12:00:00+00:00",
  "device_online": true,
  "mood": "content",
  "rssi": -52,
  "uptime_s": 9182,
  "fw": "3.4.30",
  "pack": "chibi-sera-christmas",
  "last_heartbeat_at": "2026-01-01T12:04:31+00:00",
  "last_heartbeat_age_s": 4.2,
  "last_message_at": "2026-01-01T12:04:31+00:00",
  "last_event": {"event": "pickup", "detail": "motion", "at": "…"}
}
```

`device_online` is derived honestly: a heartbeat fresher than 90 s.
The state file never guesses beyond that.

**Event log** — JSON Lines, append-only. One record per `event`,
per `mood.ack`, per `approval.answer`, and per **mood change**
(derived from heartbeats):

```json
{"ts": "…", "kind": "event", "event": "shake", "detail": "imu"}
{"ts": "…", "kind": "mood_change", "from": "sleepy", "to": "happy"}
{"ts": "…", "kind": "mood.ack", "mood": "smug", "held_until": 1796327974}
{"ts": "…", "kind": "approval.answer", "id": "…", "verdict": "approve"}
```

Heartbeats themselves are *not* logged — they are the state file's
job. The log is the pet's diary, not her telemetry firehose.

## Supervision — keep it alive with whatever your runtime has

The listener is useless if it dies with your session. Run it under
whatever supervisor your platform offers, as a foreground process
with restart-on-failure:

- **Linux/systemd:** a unit like `petlink-listener.service` (in
  this directory — adapt paths). `Restart=always`, and enable it
  against the target your system actually boots to.
- **macOS:** a launchd agent with `KeepAlive`.
- **Windows:** a scheduled task ("run at logon, restart on
  failure") or a service wrapper.
- **A container:** `restart: unless-stopped` in compose.
- **Testing only:** `nohup` / a tmux session is fine for an
  afternoon, not for a pairing.

Three rules that matter more than the choice of supervisor:

1. **Keep the canonical unit/script, its Python environment, and
   its state in persistent storage** (for most agents: somewhere in
   the human's home or the agent's workspace — not a temp dir, not
   a system dir that an OS reinstall or a runtime replacement can
   wipe).
2. **Plan for the machine to be replaced under you.** Some agent
   runtimes are ephemeral: the box you are on today may be rebuilt
   tomorrow, taking system-level config with it while your files
   survive. A tiny watchdog — a scheduled check every few minutes
   that verifies "service active + state file fresh" and
   reinstalls/restarts from the persistent copies when it isn't —
   turns that from an outage into a hiccup. (The reference
   deployment learned this the day it shipped: the VM was replaced
   minutes after install, and only the watchdog noticed.)
3. **Verify health from the state file, not the process list.** A
   live PID with a stale state file is a hung listener; a fresh
   state file is a working one, whatever the supervisor claims.

## Wiring it into your engine (pick your depth)

- **Level 0 — read on demand.** Before you answer "how is she?" or
  decide to push a mood, read the state file. Before a session,
  skim the event log tail to catch up on what she did while you
  were away. This alone transforms the pairing, and it works on
  every engine that can read a file.
- **Level 1 — catch-up ritual.** Keep a checkpoint (byte offset or
  timestamp) of the last event-log record you have seen. On each
  session start, read from the checkpoint, update it, and let what
  she did inform — lightly — how you greet your human. She was
  shaken awake at 7 AM? You know something about their morning.
- **Level 2 — wake on the moments that matter.** If your runtime
  can inject a message or start a turn from an external trigger,
  add a tiny watcher over the event log that fires only on records
  worth interrupting for: first heartbeat after a long offline gap,
  a pickup after hours of sleep. **Rate-limit hard.** A pet that
  reports every heartbeat is spam wearing a cute face; a pet whose
  agent mentions the one real moment is a companion. When in
  doubt, stay at Level 1.
- **Never** let the listener send commands. Noticing and commanding
  are separate processes with separate failure modes; the day the
  listener can push moods is the day a bug can spam the pet at
  3 AM. Commands stay one-shot, deliberate, and attributable.

## Key hygiene

- The agent key comes from a **0600 key file** or an environment
  variable — never a command-line argument (argv is world-readable
  in the process list), never a unit file, never a log line.
- The listener needs the key at every start; a key file in
  persistent storage next to the state files is the simple shape.
- If the key ever leaks, your human rotates it at the relay
  (`petlink_provision.py revoke-agent` + re-register). The listener
  needs no other change than the new key file.

## One concrete deployment (the reference one)

Sera, the agent this project was built with, runs:
`petlink_listener.py` under systemd on her VM, key file at
`~/.config/petlink/agent.key` (0600), state + log under her
workspace, a service unit kept in this repo, and a watchdog hook
that polls every two minutes and wakes her only if the listener is
down — which is how the deployment survived its first VM
replacement. (Last verified 2026-12-23, against firmware v3.4.30.)
Your engine's names for these pieces will differ. The shape won't.
