#!/usr/bin/env python3
"""PetLink agent client — the agent's one-shot side of the relay.

The device dials OUT to the relay; this client dials out too, says
hello with the *agent* key, and the relay forwards an allow-list of
JSON messages between the pair. It never becomes a generic proxy:
only hello / mood.set / mood.clear / status.get go out, and only
heartbeat / event / mood.ack come back.

Protocol: ../petlink-relay-design.md  |  Relay: petlink_relay.py
Firmware wire names: firmware-s3minipro/src/petlink.h

Usage (key is NEVER a CLI argument — it would land in shell history):
    export PETLINK_AGENT_KEY='<agent key>'   # or --key-file ~/.config/petlink/agent.key (0600)
    python3 petlink_agent.py hello [--listen 10]
    python3 petlink_agent.py status
    python3 petlink_agent.py mood happy [--hold 600] [--reason "build done"]
    python3 petlink_agent.py clear

The defaults below are placeholders — pass --relay and --device for
your deployment, and use the exact relay URL your deployment expects,
including any trailing slash its reverse-proxy rules require. Keys
are deployment secrets: provision them at runtime (secret store or a
0600 key file), and never commit a real key anywhere. This file
contains none.
"""

import argparse
import asyncio
import json
import os
import sys
import uuid

import websockets

DEFAULT_RELAY = "wss://relay.example.com/petlink/"
DEFAULT_DEVICE = "openpet-01"
MOODS = ("content", "happy", "thinking", "excited",
         "smug", "worried", "grumpy", "sleepy")
HELLO_TIMEOUT = 10


def load_key(args) -> str:
    if args.key_file:
        with open(args.key_file, "r", encoding="utf-8") as fh:
            key = fh.read().strip()
    else:
        key = os.environ.get("PETLINK_AGENT_KEY", "").strip()
    if not key:
        print("No agent key: set PETLINK_AGENT_KEY or pass --key-file "
              "(a 0600 file holding only the key).", file=sys.stderr)
        sys.exit(2)
    return key


async def connect(args, key):
    """Hello handshake. Raises on auth failure (relay just closes)."""
    # open_timeout 60 s: the sandbox egress proxy's CONNECT + TLS
    # handshake to the relay takes ~11-15 s from Sera's VM, over the
    # websockets default of 10 s (found the hard way 2026-12-04, when
    # the online-greeter's first two attempts died mid-handshake).
    ws = await websockets.connect(args.relay, max_size=4096, open_timeout=60)
    try:
        await ws.send(json.dumps({
            "type": "hello",
            "device": args.device,
            "key": key,
        }))
        raw = await asyncio.wait_for(ws.recv(), timeout=HELLO_TIMEOUT)
    except asyncio.TimeoutError:
        await ws.close()
        print("Relay closed the socket without a hello reply — "
              "wrong key, wrong device id, or relay down.", file=sys.stderr)
        sys.exit(1)
    except websockets.ConnectionClosed:
        print("Relay closed the socket without a hello reply — "
              "wrong key, wrong device id, or relay down.", file=sys.stderr)
        sys.exit(1)
    reply = json.loads(raw)
    if reply.get("type") != "hello":
        await ws.close()
        print(f"Unexpected first message from relay: {raw}", file=sys.stderr)
        sys.exit(1)
    print(f"hello accepted: device={reply.get('device')} "
          f"server_time={reply.get('server_time_iso') or reply.get('server_time')}")
    return ws


async def listen_for(ws, seconds: float):
    """Print anything the device sends back until the deadline."""
    deadline = asyncio.get_event_loop().time() + seconds
    while True:
        remaining = deadline - asyncio.get_event_loop().time()
        if remaining <= 0:
            return
        try:
            raw = await asyncio.wait_for(ws.recv(), timeout=remaining)
        except asyncio.TimeoutError:
            return
        except websockets.ConnectionClosed:
            print("(relay closed the socket)")
            return
        print(f"<- {raw}")


async def cmd_hello(args, key):
    ws = await connect(args, key)
    try:
        if args.listen > 0:
            print(f"listening {args.listen}s for heartbeats/events "
                  f"(Ctrl-C to stop)...")
            await listen_for(ws, args.listen)
    finally:
        await ws.close()


async def cmd_status(args, key):
    ws = await connect(args, key)
    try:
        msg_id = str(uuid.uuid4())
        await ws.send(json.dumps({"type": "status.get", "id": msg_id}))
        print(f"-> status.get id={msg_id}")
        # Device answers with a fresh heartbeat; relay answers from its
        # cache when the device is away. Either way, one reply is enough.
        await listen_for(ws, args.wait)
    finally:
        await ws.close()


async def cmd_mood(args, key):
    ws = await connect(args, key)
    try:
        msg_id = str(uuid.uuid4())
        msg = {"type": "mood.set", "id": msg_id, "mood": args.mood,
               "hold_s": args.hold}
        if args.reason:
            msg["reason"] = args.reason
        await ws.send(json.dumps(msg))
        print(f"-> mood.set {args.mood} hold={args.hold}s id={msg_id}"
              + (f" reason={args.reason!r}" if args.reason else ""))
        print("Waiting for the device's mood.ack "
              "(nothing arrives if she is offline — the relay holds the "
              "command up to 120s and delivers it on her next hello)...")
        await listen_for(ws, args.wait)
    finally:
        await ws.close()


async def cmd_clear(args, key):
    ws = await connect(args, key)
    try:
        msg_id = str(uuid.uuid4())
        await ws.send(json.dumps({"type": "mood.clear", "id": msg_id}))
        print(f"-> mood.clear id={msg_id}")
        await listen_for(ws, args.wait)
    finally:
        await ws.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--relay", default=DEFAULT_RELAY,
                        help="relay WebSocket URL (default: %(default)s)")
    parser.add_argument("--device", default=DEFAULT_DEVICE,
                        help="device id (default: %(default)s)")
    parser.add_argument("--key-file", default=None,
                        help="file holding only the agent key (0600)")
    parser.add_argument("--wait", type=float, default=5.0,
                        help="seconds to wait for a reply (default: %(default)s)")
    sub = parser.add_subparsers(dest="command", required=True)

    p_hello = sub.add_parser("hello", help="say hello, listen for device traffic")
    p_hello.add_argument("--listen", type=float, default=10.0)
    p_hello.set_defaults(func=cmd_hello)

    sub.add_parser("status", help="ask for status (live heartbeat or relay cache)").set_defaults(func=cmd_status)

    p_mood = sub.add_parser("mood", help="push a mood to the device")
    p_mood.add_argument("mood", choices=MOODS)
    p_mood.add_argument("--hold", type=int, default=600,
                        help="seconds the mood holds before her own engine "
                             "takes over (default: %(default)s)")
    p_mood.add_argument("--reason", default=None)
    p_mood.set_defaults(func=cmd_mood)

    sub.add_parser("clear", help="clear a pushed mood").set_defaults(func=cmd_clear)

    args = parser.parse_args()
    key = load_key(args)
    try:
        asyncio.run(args.func(args, key))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
