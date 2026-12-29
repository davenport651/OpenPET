#!/usr/bin/env python3
"""PetLink relay — rendezvous for an OpenPET device and its agent.

Both peers dial OUT over WebSocket; this service pairs them by device id
and forwards a strict allow-list of JSON messages between them. It must
NEVER become a generic proxy: no shell, no file transfer, no LAN
relaying, no arbitrary message forwarding. Anything outside the
allow-list is dropped.

Design: ../petlink-relay-design.md

Environment:
    PETLINK_PORT            listen port (default 8082)
    PETLINK_KEYS            path to the key-hash store JSON (default /data/keys.json)
    PETLINK_CMD_TTL         seconds an offline command is kept (default 120)
    PETLINK_HELLO_TIMEOUT   seconds to receive the hello before closing (default 10)

Key-hash store format (plaintext keys are never stored, only SHA-256):
    {"<device_id>": {"device": "<sha256-hex>", "agent": "<sha256-hex>"}, ...}
"""

import asyncio
import hashlib
import json
import os
import re
import time
from datetime import datetime, timezone

import websockets

PORT = int(os.environ.get("PETLINK_PORT", "8082"))
KEYS_FILE = os.environ.get("PETLINK_KEYS", "/data/keys.json")
CMD_TTL = float(os.environ.get("PETLINK_CMD_TTL", "120"))
HELLO_TIMEOUT = float(os.environ.get("PETLINK_HELLO_TIMEOUT", "10"))
MAX_MSG_BYTES = 4096

# Directional allow-lists. "hello" is handled during the handshake.
DEVICE_TO_AGENT = {"heartbeat", "event", "mood.ack", "image.ack",
                   "approval.answer",
                   # v3.5.3 session-model acks (below)
                   "pack.manifest.ack", "pack.ack", "frame.ack",
                   "settings.ack"}
AGENT_TO_DEVICE = {"mood.set", "mood.clear", "status.get",
                   "image.begin", "image.chunk", "image.end",
                   "approval.request",
                   # v3.5.3: pack push + frame negotiation + settings
                   "pack.manifest", "pack.begin", "pack.chunk",
                   "pack.end", "frame.begin", "frame.chunk",
                   "frame.end", "settings.set"}

# Agent presence (firmware v3.5.2, dead mood): the relay is the only
# party that KNOWS whether the agent is in the room, so it reports
# that fact to the device as a relay-ORIGINATED message:
#   {"type": "agent.presence", "online": true|false}
# Sent to the device when the agent connects/disconnects, and once
# to a device right after its hello (current state). It is NOT in
# either directional allow-list: an agent (or device) sending
# agent.presence is dropped like any other unlisted type - presence
# cannot be forged by either peer. The device's dead-mood watchdog
# consumes it; the relay still decides nothing.
#
# mood.set validation (v3.5.2): the mood name must be one of the
# eight pushable moods. "dead" is deliberately NOT pushable - it is
# device-local truth (dead-mood-design.md); a mood.set for it (or
# any unknown name) is dropped here and would be dropped again by
# the firmware's moodFromWireName.
PUSHABLE_MOODS = {"content", "happy", "thinking", "excited", "smug",
                  "worried", "grumpy", "sleepy", "working"}

# Plugin namespace (firmware v3.5.1, Marcus Dec 28, 2026: "We
# can't have plugins changing the relay"). ONE generic pattern,
# allow-listed once, forever - a new plugin needs NO relay
# change. Core firmware dispatch routes by <id> to the matching
# compiled-in plugin only; a plugin can never claim a core verb
# (core types have no "plugin." prefix and are matched first on
# the device). Live-only both ways: no pending-slot queueing,
# an offline device gets a synthesized ok:false reply.
#   agent -> device:  plugin.<id>.set / plugin.<id>.get
#   device -> agent:  plugin.<id>.reply
# <id>: [a-z][a-z0-9_-]{0,23}. Request "id" (correlation) is a
# string of 1..64 chars; "data", when present, must be a JSON
# object (whole message already capped at MAX_MSG_BYTES; the
# firmware additionally bounds serialized data to 2048 B).
PLUGIN_ID = r"[a-z][a-z0-9_-]{0,23}"
PLUGIN_REQUEST_RE = re.compile(rf"^plugin\.({PLUGIN_ID})\.(set|get)$")
PLUGIN_REPLY_RE = re.compile(rf"^plugin\.({PLUGIN_ID})\.reply$")


def plugin_request(mtype):
    """(plugin_id, verb) if mtype is a valid plugin request."""
    if not isinstance(mtype, str):
        return None
    m = PLUGIN_REQUEST_RE.match(mtype)
    return (m.group(1), m.group(2)) if m else None


def valid_plugin_payload(obj):
    """Bounds for a plugin request/reply body (either direction)."""
    req_id = obj.get("id")
    if not isinstance(req_id, str) or not 1 <= len(req_id) <= 64:
        return False
    data = obj.get("data")
    if data is not None and not isinstance(data, dict):
        return False
    return True

# Postcard discipline (v3.3; multipage v3.5.7): a postcard is
# 1-8 raw RGB565 frames of 32768 B (1 still / 2 animation / 3-8
# pages - multipage postcards are agent text cards, Marcus ruling
# Dec 29), base64-chunked at <= 3072 chars per chunk (which keeps
# every message under MAX_MSG_BYTES). Anything outside these bounds
# is dropped, never forwarded - the relay stays a rendezvous, not a
# file channel. The relay stays dumb about display class too:
# 1-bit ports will need simplified postcards, but that choice is
# the AGENT's, keyed off the device's advertised display class
# (future hello/heartbeat field, parallel to storage class) -
# the relay passes whatever it is given within these bounds.
IMAGE_FRAME_BYTES = 32768
IMAGE_MAX_FRAMES = 8
IMAGE_MAX_CHUNKS = 120  # 8 frames * 15 chunks
IMAGE_MAX_CHUNK_CHARS = 3072

# Session bundle (v3.5.3, Marcus Dec 29: "have the agent hold the
# session to verify the pet gets at least the dead mood and
# whatever else it needs"). Pack push, mood-frame negotiation,
# postcard ack and settings.set are all request/ack transactions
# the agent waits on, like authorize - timeout is a known failure,
# never a silent maybe. Everything here is LIVE-ONLY (never the
# pending slot) and the relay stays a dumb pipe: it bounds shapes
# and forwards; it stores no frames, caches nothing, decides
# nothing. Offline gets a synthesized ok:false ack so the agent's
# session ends honestly instead of hanging.
#   pack.manifest {id, name, frames:[{slot, name, hash}]}
#     -> pack.manifest.ack {id, ok, storage, have:[bool],
#                           missing:[slot], pack}
#   pack.begin {id, name, bytes, chunks} / pack.chunk / pack.end
#     -> pack.ack {id, ok, committed, reason?, name, frames}
#   frame.begin {id, slot, name, bytes, chunks} / frame.chunk /
#   frame.end -> frame.ack {id, ok, slot, reason?}
#   settings.set {id, mute?, brightness?}
#     -> settings.ack {id, ok, mute, brightness, reason?}
#   mood.set may carry frame_hash: a negotiation session - the
#   device answers mood.ack {have, applied}; have=false means the
#   face did NOT change and the agent streams the frame in the
#   same session, then re-sends mood.set. A frame_hash mood.set
#   is never queued offline (the agent must be there to answer
#   "don't have it").
PACK_MAX_BYTES = 1048576        # themepack partition size (1 MB)
PACK_MAX_CHUNKS = 512           # 2304 raw B/chunk -> 456 for 1 MB
FRAME_MAX_CHUNKS = 16           # 32768 B frame -> 15 chunks
MANIFEST_MAX_FRAMES = 32


def _valid_id(obj):
    req_id = obj.get("id")
    return isinstance(req_id, str) and 1 <= len(req_id) <= 64


def valid_manifest(obj):
    if not _valid_id(obj):
        return False
    name = obj.get("name")
    if not isinstance(name, str) or len(name) > 26:
        return False
    frames = obj.get("frames")
    if not isinstance(frames, list) or not 1 <= len(frames) <= MANIFEST_MAX_FRAMES:
        return False
    for f in frames:
        if not isinstance(f, dict):
            return False
        slot, fname, fhash = f.get("slot"), f.get("name"), f.get("hash")
        if (not isinstance(slot, int) or isinstance(slot, bool)
                or not 0 <= slot < MANIFEST_MAX_FRAMES
                or not isinstance(fname, str) or len(fname) > 24
                or not isinstance(fhash, str)
                or not 8 <= len(fhash) <= 64):
            return False
    return True


def valid_settings(obj):
    if not _valid_id(obj):
        return False
    has_mute = "mute" in obj
    has_bright = "brightness" in obj
    has_enc = "enc" in obj
    if "wifi_ssid" in obj or "wifi_pass" in obj:
        return False  # plaintext credentials never transit (v3.5.3)
    if not (has_mute or has_bright or has_enc):
        return False
    if has_enc:
        # E2E-encrypted sensitive payload (Wi-Fi creds): relay
        # forwards ciphertext only. HKDF subkey from the approval
        # secret, ChaCha20-Poly1305, AAD binds device/type/ts.
        enc = obj["enc"]
        if not isinstance(enc, dict):
            return False
        if (enc.get("v") != 1
                or enc.get("alg") != "chacha20poly1305"
                or not isinstance(enc.get("ts"), int)
                or not isinstance(enc.get("nonce"), str)
                or len(enc["nonce"]) > 32
                or not isinstance(enc.get("ct"), str)
                or not 1 <= len(enc["ct"]) <= 1024):
            return False
    if has_mute and not isinstance(obj["mute"], bool):
        return False
    if has_bright:
        b = obj["brightness"]
        if not isinstance(b, int) or isinstance(b, bool) or not 0 <= b <= 100:
            return False
    return True


def sha256(value: str) -> str:
    return hashlib.sha256(value.encode("utf-8")).hexdigest()


def now_ts() -> float:
    return time.time()


def iso(ts: float) -> str:
    return datetime.fromtimestamp(ts, tz=timezone.utc).isoformat()


class Relay:
    def __init__(self):
        self.keys = {}
        self.devices = {}   # device_id -> websocket
        self.agents = {}    # device_id -> websocket
        self.heartbeats = {}  # device_id -> {"ts": float, "msg": dict}
        self.pending = {}   # device_id -> {"command": dict, "expires": float}

    def load_keys(self):
        try:
            with open(KEYS_FILE, "r", encoding="utf-8") as fh:
                self.keys = json.load(fh)
        except FileNotFoundError:
            self.keys = {}

    def save_keys(self):
        tmp = KEYS_FILE + ".tmp"
        with open(tmp, "w", encoding="utf-8") as fh:
            json.dump(self.keys, fh, indent=2, sort_keys=True)
        os.replace(tmp, KEYS_FILE)

    # -- key helpers -------------------------------------------------
    def identify(self, device_id: str, key: str):
        """Return ('device'|'agent') if key matches, else None."""
        entry = self.keys.get(device_id)
        if not entry:
            return None
        digest = sha256(key)
        if entry.get("device") == digest:
            return "device"
        if entry.get("agent") == digest:
            return "agent"
        return None

    # -- message helpers --------------------------------------------
    async def send(self, ws, obj):
        await ws.send(json.dumps(obj))

    async def forward_to_agent(self, device_id, obj):
        ws = self.agents.get(device_id)
        if ws is not None:
            try:
                await self.send(ws, obj)
            except Exception:
                self.agents.pop(device_id, None)

    async def forward_to_device(self, device_id, obj):
        ws = self.devices.get(device_id)
        if ws is not None:
            try:
                await self.send(ws, obj)
            except Exception:
                self.devices.pop(device_id, None)

    # -- device messages --------------------------------------------
    async def on_device_message(self, device_id, obj):
        mtype = obj.get("type")
        if mtype == "heartbeat":
            self.heartbeats[device_id] = {"ts": now_ts(), "msg": obj}
            await self.forward_to_agent(device_id, obj)
        elif mtype in ("event", "mood.ack", "image.ack",
                       "approval.answer", "pack.manifest.ack",
                       "pack.ack", "frame.ack", "settings.ack"):
            await self.forward_to_agent(device_id, obj)
        elif (isinstance(mtype, str) and PLUGIN_REPLY_RE.match(mtype)
              and valid_plugin_payload(obj)
              and isinstance(obj.get("ok"), bool)):
            await self.forward_to_agent(device_id, obj)
        # anything else: dropped

    # -- agent messages ---------------------------------------------
    async def on_agent_message(self, device_id, obj):
        mtype = obj.get("type")
        if mtype == "mood.set" and obj.get("mood") not in PUSHABLE_MOODS:
            return  # unknown/dead mood: never forwarded, never queued
        if mtype in ("mood.set", "mood.clear"):
            if self.devices.get(device_id) is not None:
                await self.forward_to_device(device_id, obj)
            elif mtype == "mood.set" and obj.get("frame_hash"):
                # Negotiation session (v3.5.3): never queued - the
                # agent must be present to answer "don't have it".
                await self.send(self.agents[device_id], {
                    "type": "mood.ack", "id": obj.get("id"),
                    "mood": obj.get("mood"), "have": False,
                    "applied": False, "reason": "device offline",
                })
            else:
                # newest command only, dropped after TTL
                self.pending[device_id] = {
                    "command": obj,
                    "expires": now_ts() + CMD_TTL,
                }
        elif mtype == "status.get":
            if self.devices.get(device_id) is not None:
                await self.forward_to_device(device_id, obj)
            else:
                hb = self.heartbeats.get(device_id)
                await self.send(self.agents[device_id], {
                    "type": "status",
                    "id": obj.get("id"),
                    "device": device_id,
                    "online": False,
                    "last": hb["msg"] if hb else None,
                })
        elif mtype in ("image.begin", "image.chunk", "image.end"):
            # Postcards are live-only: a multi-message transfer can't
            # ride the single pending-command slot, and a stale
            # postcard must never pop up hours later (the mood TTL
            # rule, applied to pictures). Bounds are enforced here so
            # a bad agent can't stream junk through the relay.
            if mtype == "image.begin":
                frames = obj.get("frames")
                captions = obj.get("captions")
                if (not isinstance(frames, int)
                        or not 1 <= frames <= IMAGE_MAX_FRAMES
                        or obj.get("bytes") != frames * IMAGE_FRAME_BYTES
                        or not isinstance(obj.get("chunks"), int)
                        or not 1 <= obj["chunks"] <= IMAGE_MAX_CHUNKS
                        or obj.get("mode") not in (None, "pages")
                        or (captions is not None and not (
                            isinstance(captions, list)
                            and len(captions) <= IMAGE_MAX_FRAMES
                            and all(isinstance(c, str) and len(c) <= 47
                                    for c in captions)))):
                    return  # malformed begin: dropped
            elif mtype == "image.chunk":
                data = obj.get("data")
                if (not isinstance(data, str)
                        or len(data) > IMAGE_MAX_CHUNK_CHARS):
                    return  # oversized chunk: dropped
            if self.devices.get(device_id) is not None:
                await self.forward_to_device(device_id, obj)
            elif mtype == "image.begin":
                await self.send(self.agents[device_id], {
                    "type": "image.ack",
                    "id": obj.get("id"),
                    "shown": False,
                    "reason": "device offline",
                })
            # chunks/end for an offline device: dropped
        elif mtype == "approval.request":
            # Authorize primitive (v3.4.24): live-only, like postcards.
            # An approval prompt must never ride the pending slot and
            # pop up stale; offline gets an unsigned "offline" notice
            # (not a verdict - the relay never decides, and only the
            # device can sign an answer; agents must treat unsigned
            # answers as no answer). Bounds keep junk off the screen;
            # HMAC verification is the device's job.
            prompt = obj.get("prompt")
            if (not isinstance(obj.get("id"), str)
                    or not 1 <= len(obj["id"]) <= 64
                    or not isinstance(prompt, str) or len(prompt) > 96
                    or not isinstance(obj.get("mac"), str)):
                return  # malformed request: dropped
            if self.devices.get(device_id) is not None:
                await self.forward_to_device(device_id, obj)
            else:
                await self.send(self.agents[device_id], {
                    "type": "approval.answer",
                    "id": obj.get("id"),
                    "verdict": "offline",
                    "mac": "",
                })
        elif mtype in ("pack.manifest", "pack.begin", "pack.chunk",
                       "pack.end", "frame.begin", "frame.chunk",
                       "frame.end", "settings.set"):
            # Session bundle (v3.5.3): live-only, bounded shapes,
            # offline -> synthesized ok:false ack (relay decides
            # nothing; it only reports the device isn't there).
            ack_type = {"pack.manifest": "pack.manifest.ack",
                        "pack.begin": "pack.ack",
                        "frame.begin": "frame.ack",
                        "settings.set": "settings.ack"}.get(mtype)
            if mtype == "pack.manifest" and not valid_manifest(obj):
                return
            if mtype == "settings.set" and not valid_settings(obj):
                return
            if mtype == "pack.begin":
                nbytes, chunks = obj.get("bytes"), obj.get("chunks")
                if (not _valid_id(obj)
                        or not isinstance(nbytes, int)
                        or not 1 <= nbytes <= PACK_MAX_BYTES
                        or not isinstance(chunks, int)
                        or not 1 <= chunks <= PACK_MAX_CHUNKS):
                    return
            if mtype == "frame.begin":
                slot = obj.get("slot")
                if (not _valid_id(obj)
                        or not isinstance(slot, int)
                        or isinstance(slot, bool)
                        or not 0 <= slot < MANIFEST_MAX_FRAMES
                        or obj.get("bytes") != IMAGE_FRAME_BYTES
                        or not isinstance(obj.get("chunks"), int)
                        or not 1 <= obj["chunks"] <= FRAME_MAX_CHUNKS):
                    return
            if mtype in ("pack.chunk", "frame.chunk"):
                data = obj.get("data")
                if (not isinstance(data, str)
                        or len(data) > IMAGE_MAX_CHUNK_CHARS):
                    return
            if self.devices.get(device_id) is not None:
                await self.forward_to_device(device_id, obj)
            elif ack_type is not None:
                await self.send(self.agents[device_id], {
                    "type": ack_type, "id": obj.get("id"),
                    "ok": False, "reason": "device offline",
                })
            # chunks/end for an offline device: dropped
        elif plugin_request(mtype) is not None:
            # Plugin namespace: live-only, like approval.request.
            # A set/get must never ride the pending slot and land
            # stale; offline gets an honest synthesized reply
            # (ok:false - the relay never fabricates plugin data).
            plugin_id, _verb = plugin_request(mtype)
            if not valid_plugin_payload(obj):
                return  # malformed: dropped
            if self.devices.get(device_id) is not None:
                await self.forward_to_device(device_id, obj)
            else:
                await self.send(self.agents[device_id], {
                    "type": f"plugin.{plugin_id}.reply",
                    "id": obj.get("id"),
                    "ok": False,
                    "error": "device offline",
                })
        # anything else: dropped

    async def notify_presence(self, device_id):
        """Tell the device whether its agent is currently connected."""
        await self.forward_to_device(device_id, {
            "type": "agent.presence",
            "online": self.agents.get(device_id) is not None,
        })

    async def flush_pending(self, device_id):
        p = self.pending.pop(device_id, None)
        if not p:
            return
        if p["expires"] > now_ts():
            await self.forward_to_device(device_id, p["command"])

    # -- connection handling ----------------------------------------
    async def handle(self, ws):
        peer = "?"
        device_id = None
        role = None
        try:
            hello = await asyncio.wait_for(ws.recv(), timeout=HELLO_TIMEOUT)
        except (asyncio.TimeoutError, websockets.ConnectionClosed):
            return

        if len(hello) > MAX_MSG_BYTES:
            return
        try:
            obj = json.loads(hello)
        except ValueError:
            return
        if obj.get("type") != "hello":
            return

        device_id = obj.get("device")
        key = obj.get("key")
        if not isinstance(device_id, str) or not isinstance(key, str):
            return

        role = self.identify(device_id, key)
        if role is None:
            # unauthenticated sockets are closed quickly
            await asyncio.sleep(0.2)
            return

        ts = now_ts()
        await self.send(ws, {
            "type": "hello",
            "device": device_id,
            "server_time": int(ts),
            "server_time_iso": iso(ts),
        })

        if role == "device":
            self.devices[device_id] = ws
            peer = f"device:{device_id}"
            await self.notify_presence(device_id)
            await self.flush_pending(device_id)
        else:
            self.agents[device_id] = ws
            peer = f"agent:{device_id}"
            await self.notify_presence(device_id)

        try:
            async for raw in ws:
                if len(raw) > MAX_MSG_BYTES:
                    continue
                try:
                    obj = json.loads(raw)
                except ValueError:
                    continue
                if not isinstance(obj, dict) or not isinstance(obj.get("type"), str):
                    continue
                if role == "device":
                    await self.on_device_message(device_id, obj)
                else:
                    await self.on_agent_message(device_id, obj)
        finally:
            if role == "device":
                if self.devices.get(device_id) is ws:
                    self.devices.pop(device_id, None)
            else:
                if self.agents.get(device_id) is ws:
                    self.agents.pop(device_id, None)
                    await self.notify_presence(device_id)


async def main():
    relay = Relay()
    relay.load_keys()
    async with websockets.serve(
        relay.handle,
        "0.0.0.0",
        PORT,
        max_size=MAX_MSG_BYTES,
    ):
        print(f"PetLink relay listening on 0.0.0.0:{PORT}", flush=True)
        await asyncio.Future()


if __name__ == "__main__":
    asyncio.run(main())
