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
    python3 petlink_agent.py postcard pic.png [--hold 600]        # still
    python3 petlink_agent.py postcard f1.png f2.png [--hold 600]  # animation

The defaults below are placeholders — pass --relay and --device for
your deployment, and use the exact relay URL your deployment expects,
including any trailing slash its reverse-proxy rules require. Keys
are deployment secrets: provision them at runtime (secret store or a
0600 key file), and never commit a real key anywhere. This file
contains none.

Deployment values can instead come from the environment
(PETLINK_RELAY, PETLINK_DEVICE, PETLINK_KEY_FILE) or from
local/petlink.env beside this script, which is loaded automatically
when present — see petlink.env.example. Flags win over both.
"""

import argparse
import asyncio
import json
import os
import sys
import uuid

import websockets


def _load_local_env():
    """Fill os.environ from local/petlink.env beside this script, if any.

    Deployment values — the real relay URL, device id, key file path —
    are facts about one installation, not code, so they live in
    local/petlink.env (gitignored) instead of in defaults baked into
    the source. Real environment variables win; the file only fills
    gaps. CLI flags win over both. Format: KEY=VALUE per line,
    # comments. See petlink.env.example.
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


# ---- postcards (v3.3) ---------------------------------------------------
# A postcard is 1-2 one-off pictures pushed into the theme pack's
# reserved postcard slots: one image = a still, two = a two-frame
# animation. The conversion matches themepacks/build_pack.py exactly
# (center-crop, resize 128x128, RGB565 stored high byte first) so the
# device reuses its pack draw path. Transfer follows
# image-push-design.md: begin/chunk/end, base64 chunks of 2304 raw
# bytes, SHA-256 verified by the device before anything is drawn.
POSTCARD_CHUNK_RAW = 2304  # -> 3072 base64 chars, under the relay cap


def image_to_frame(path):
    from PIL import Image  # lazy: only the postcard command needs it
    img = Image.open(path).convert("RGB")
    w, h = img.size
    side = min(w, h)
    img = img.crop(((w - side) // 2, (h - side) // 2,
                    (w + side) // 2, (h + side) // 2))
    img = img.resize((128, 128), Image.LANCZOS)
    out = bytearray(128 * 128 * 2)
    px = img.tobytes()
    for i in range(128 * 128):
        r, g, b = px[3 * i], px[3 * i + 1], px[3 * i + 2]
        v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
        out[2 * i] = v >> 8
        out[2 * i + 1] = v & 0xFF
    return bytes(out)


async def cmd_postcard(args, key):
    import base64
    import hashlib
    if len(args.images) not in (1, 2):
        print("A postcard is one image (still) or two (animation).")
        return
    payload = b"".join(image_to_frame(p) for p in args.images)
    frames = len(args.images)
    chunks = (len(payload) + POSTCARD_CHUNK_RAW - 1) // POSTCARD_CHUNK_RAW
    msg_id = str(uuid.uuid4())
    ws = await connect(args, key)
    try:
        await ws.send(json.dumps({
            "type": "image.begin", "id": msg_id, "slot": 0,
            "frames": frames, "bytes": len(payload), "chunks": chunks,
            "hold_s": args.hold,
        }))
        print(f"-> image.begin id={msg_id} frames={frames} "
              f"bytes={len(payload)} chunks={chunks} hold={args.hold}s")
        for seq in range(chunks):
            part = payload[seq * POSTCARD_CHUNK_RAW:
                           (seq + 1) * POSTCARD_CHUNK_RAW]
            await ws.send(json.dumps({
                "type": "image.chunk", "id": msg_id, "seq": seq,
                "data": base64.b64encode(part).decode("ascii"),
            }))
            await asyncio.sleep(0.05)  # let the device keep up
        digest = hashlib.sha256(payload).hexdigest()[:16]
        await ws.send(json.dumps({
            "type": "image.end", "id": msg_id, "sha256": digest,
        }))
        print("-> image.end; waiting for the device's image.ack...")
        wait = max(args.wait, 45.0)  # transfers + device flash writes take a while
        deadline = asyncio.get_event_loop().time() + wait
        while True:
            remaining = deadline - asyncio.get_event_loop().time()
            if remaining <= 0:
                print("No image.ack before the wait expired (the "
                      "postcard may still have landed - check her face).")
                return
            try:
                raw = await asyncio.wait_for(ws.recv(), timeout=remaining)
            except asyncio.TimeoutError:
                print("No image.ack before the wait expired.")
                return
            print(f"<- {raw}")
            try:
                obj = json.loads(raw)
            except ValueError:
                continue
            if obj.get("type") == "image.ack" and obj.get("id") == msg_id:
                return
    finally:
        await ws.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--relay", default=DEFAULT_RELAY,
                        help="relay WebSocket URL (default: %(default)s)")
    parser.add_argument("--device", default=DEFAULT_DEVICE,
                        help="device id (default: %(default)s)")
    parser.add_argument("--key-file",
                        default=os.environ.get("PETLINK_KEY_FILE"),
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

    p_card = sub.add_parser("postcard",
                            help="push a postcard: 1 image = still, "
                                 "2 = two-frame animation")
    p_card.add_argument("images", nargs="+", metavar="IMAGE",
                        help="image file(s): one for a still postcard, "
                             "two for an animation")
    p_card.add_argument("--hold", type=int, default=600,
                        help="seconds the postcard holds (default: %(default)s)")
    p_card.set_defaults(func=cmd_postcard)

    args = parser.parse_args()
    key = load_key(args)
    try:
        asyncio.run(args.func(args, key))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
