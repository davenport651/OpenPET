#!/usr/bin/env python3
"""PetLink agent listener — the agent's standing ear on its OpenPET.

The one-shot client (petlink_agent.py) only hears the device while a
command runs. This listener holds the agent hello open indefinitely
and records everything the device says: heartbeats (with her current
mood), interaction events (pickup / shake / flip / button), and
mood.acks. It writes two files any agent runtime can consume:

  * a STATE file (JSON, atomically replaced): her last known state —
    mood, online or not, signal, firmware, pack, last-seen times.
  * an EVENT LOG (JSON Lines, append-only): every event and every
    mood change, timestamped. An agent that wants to "notice" what
    its pet did while it was busy reads the tail of this log.

It sends nothing after hello. It is a listener, not a commander;
pushing moods stays with the one-shot client.

One agent slot per device: the relay forwards device traffic to the
most recent agent hello. A one-shot command briefly takes the slot;
this listener notices the silence (heartbeats stop) and re-hellos to
take the slot back. Expect a gap of up to ~2 minutes in the log
around one-shot commands — and note that a mood.ack for a one-shot
push may land in this listener's log instead of the command's output.

Key handling: --key-file (0600) or PETLINK_AGENT_KEY env. Never a
plain CLI argument, never printed, never logged.

Deployment values (relay, device, key/state/log paths) can instead
come from the environment (PETLINK_RELAY, PETLINK_DEVICE,
PETLINK_KEY_FILE, PETLINK_STATE_FILE, PETLINK_LOG_FILE) or from
local/petlink.env beside this script, loaded automatically when
present — see petlink.env.example. Flags win over both.

Usage:
    python3 petlink_listener.py --key-file ~/.config/petlink/agent.key \
        --state-file ~/petlink-state/state.json \
        --log-file  ~/petlink-state/events.jsonl

See LISTENER.md for how any agent engine (OpenCode, Codex, Muse,
a local-model backend, ...) wires this into its own runtime.
"""

import argparse
import asyncio
import json
import os
import sys
import time
from datetime import datetime, timezone

import websockets


def _load_local_env():
    """Fill os.environ from local/petlink.env beside this script, if any.

    Deployment values — the real relay URL, device id, key and state
    file paths — are facts about one installation, not code, so they
    live in local/petlink.env (gitignored) instead of in defaults
    baked into the source. Real environment variables win; the file
    only fills gaps. CLI flags win over both. Format: KEY=VALUE per
    line, # comments. See petlink.env.example.
    """
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                        "local", "petlink.env")
    try:
        with open(path, encoding="utf-8") as fh:
            for line in fh:
                line = line.strip()
                if not line or line.startswith("#") or "=" not in line:
                    continue
                key, _, value = line.partition("=")
                os.environ.setdefault(key.strip(),
                                      value.strip().strip("\"'"))
    except FileNotFoundError:
        pass


_load_local_env()

DEFAULT_RELAY = os.environ.get("PETLINK_RELAY",
                               "wss://relay.example.com/petlink/")
DEFAULT_DEVICE = os.environ.get("PETLINK_DEVICE", "openpet-01")
HEARTBEAT_EXPECTED_S = 30          # firmware HEARTBEAT_INTERVAL_MS
SILENCE_RECONNECT_S = 100          # >3 missed heartbeats: re-hello
DEVICE_ONLINE_WINDOW_S = 90        # heartbeat fresher than this = online
STATE_TICK_S = 15                  # rewrite state file this often


def iso(ts: float) -> str:
    return datetime.fromtimestamp(ts, tz=timezone.utc).isoformat()


def load_key(args) -> str:
    if args.key_file:
        with open(args.key_file, "r", encoding="utf-8") as fh:
            key = fh.read().strip()
    else:
        key = os.environ.get("PETLINK_AGENT_KEY", "").strip()
    if not key:
        print("No agent key: set PETLINK_AGENT_KEY or pass --key-file.",
              file=sys.stderr)
        sys.exit(2)
    return key


class Listener:
    def __init__(self, args, key):
        self.args = args
        self.key = key
        self.state = {
            "device": args.device,
            "listener_connected": False,
            "connected_since": None,
            "device_online": False,
            "mood": None,
            "rssi": None,
            "uptime_s": None,
            "fw": None,
            "pack": None,
            "last_heartbeat_at": None,
            "last_message_at": None,
            "last_event": None,
        }
        self._last_hb_ts = 0.0
        self._write_state()

    # -- files ------------------------------------------------------
    def _write_state(self):
        age = (time.time() - self._last_hb_ts) if self._last_hb_ts else None
        self.state["device_online"] = bool(
            age is not None and age <= DEVICE_ONLINE_WINDOW_S)
        self.state["last_heartbeat_age_s"] = (
            round(age, 1) if age is not None else None)
        path = self.args.state_file
        os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
        tmp = path + ".tmp"
        with open(tmp, "w", encoding="utf-8") as fh:
            json.dump(self.state, fh, indent=2, sort_keys=True)
        os.replace(tmp, path)

    def _log(self, record):
        record = {"ts": iso(time.time()), **record}
        path = self.args.log_file
        os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
        with open(path, "a", encoding="utf-8") as fh:
            fh.write(json.dumps(record) + "\n")
        print(json.dumps(record), flush=True)

    # -- message handling -------------------------------------------
    def on_message(self, obj):
        now = time.time()
        self.state["last_message_at"] = iso(now)
        mtype = obj.get("type")
        if mtype == "heartbeat":
            self._last_hb_ts = now
            old_mood = self.state["mood"]
            self.state.update({
                "mood": obj.get("mood"),
                "rssi": obj.get("rssi"),
                "uptime_s": obj.get("uptime_s"),
                "fw": obj.get("fw"),
                "pack": obj.get("pack"),
                "last_heartbeat_at": iso(now),
            })
            if old_mood is not None and obj.get("mood") != old_mood:
                self._log({"kind": "mood_change",
                           "from": old_mood, "to": obj.get("mood")})
        elif mtype == "event":
            self.state["last_event"] = {
                "event": obj.get("event"), "detail": obj.get("detail"),
                "at": iso(now)}
            self._log({"kind": "event", "event": obj.get("event"),
                       "detail": obj.get("detail")})
        elif mtype == "approval.answer":
            self._log({"kind": "approval.answer", "id": obj.get("id"),
                       "verdict": obj.get("verdict")})
        elif mtype == "mood.ack":
            self._log({"kind": "mood.ack", "mood": obj.get("mood"),
                       "held_until": obj.get("held_until")})
        self._write_state()

    # -- connection loop ----------------------------------------------
    async def _state_tick(self):
        while True:
            await asyncio.sleep(STATE_TICK_S)
            self._write_state()

    async def run(self):
        backoff = 2.0
        tick = asyncio.create_task(self._state_tick())
        try:
            while True:
                try:
                    await self._session()
                    backoff = 2.0
                except Exception as exc:  # noqa: BLE001 - keep listening
                    print(f"listener: session ended ({exc!r}); "
                          f"reconnecting in {backoff:.0f}s",
                          file=sys.stderr, flush=True)
                    self.state["listener_connected"] = False
                    self._write_state()
                    await asyncio.sleep(backoff)
                    backoff = min(backoff * 2, 60.0)
        finally:
            tick.cancel()

    async def _session(self):
        async with websockets.connect(
                self.args.relay, max_size=16384,
                open_timeout=self.args.open_timeout) as ws:
            await ws.send(json.dumps({
                "type": "hello",
                "device": self.args.device,
                "key": self.key,
            }))
            raw = await asyncio.wait_for(ws.recv(), timeout=30)
            reply = json.loads(raw)
            if reply.get("type") != "hello":
                raise RuntimeError(f"unexpected hello reply: {raw!r}")
            self.state["listener_connected"] = True
            self.state["connected_since"] = iso(time.time())
            self._write_state()
            print(f"listener: hello accepted for "
                  f"{self.args.device}", flush=True)
            while True:
                try:
                    raw = await asyncio.wait_for(
                        ws.recv(), timeout=SILENCE_RECONNECT_S)
                except asyncio.TimeoutError:
                    # Heartbeats stopped: either she went offline or a
                    # one-shot command took the agent slot. Re-hello
                    # to reclaim it; state file keeps ageing honestly.
                    print("listener: silence > "
                          f"{SILENCE_RECONNECT_S}s; re-hello",
                          flush=True)
                    return
                try:
                    obj = json.loads(raw)
                except ValueError:
                    continue
                if isinstance(obj, dict):
                    self.on_message(obj)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--relay", default=DEFAULT_RELAY)
    parser.add_argument("--device", default=DEFAULT_DEVICE)
    parser.add_argument("--key-file",
                        default=os.environ.get("PETLINK_KEY_FILE"))
    parser.add_argument("--state-file",
                        default=os.environ.get("PETLINK_STATE_FILE"))
    parser.add_argument("--log-file",
                        default=os.environ.get("PETLINK_LOG_FILE"))
    parser.add_argument("--open-timeout", type=float, default=60.0,
                        help="WS handshake timeout; generous for slow "
                             "proxied routes (default 60)")
    args = parser.parse_args()
    if not args.state_file or not args.log_file:
        parser.error("--state-file and --log-file are required (or set "
                     "PETLINK_STATE_FILE / PETLINK_LOG_FILE)")
    listener = Listener(args, load_key(args))
    try:
        asyncio.run(listener.run())
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
