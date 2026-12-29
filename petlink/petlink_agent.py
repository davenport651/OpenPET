#!/usr/bin/env python3
"""PetLink agent client — the agent's one-shot side of the relay.

The device dials OUT to the relay; this client dials out too, says
hello with the *agent* key, and the relay forwards an allow-list of
JSON messages between the pair. It never becomes a generic proxy:
only the allow-listed types go out (mood, postcards, authorize,
and the generic plugin namespace plugin.<id>.set/.get), and only
allow-listed replies come back.

Protocol: ../petlink-relay-design.md  |  Relay: petlink_relay.py
Firmware wire names: firmware-s3minipro/src/petlink.h

Usage (key is NEVER a CLI argument — it would land in shell history):
    export PETLINK_AGENT_KEY='<agent key>'   # or --key-file ~/.config/petlink/agent.key (0600)
    python3 petlink_agent.py hello [--listen 10]
    python3 petlink_agent.py status
    python3 petlink_agent.py mood happy [--hold 600] [--reason "build done"]
    python3 petlink_agent.py clear
    python3 petlink_agent.py approve "Run the build?" [--class shell]
    python3 petlink_agent.py plugin battles get                   # plugin stats
    python3 petlink_agent.py plugin alarm set '{"wake":"07:00"}'  # plugin config
    python3 petlink_agent.py postcard pic.png [--hold 600]        # still
    python3 petlink_agent.py pack push theme.pack.bin             # session
    python3 petlink_agent.py mood smug --pack theme.pack.bin      # negotiated
    python3 petlink_agent.py settings --unmute --brightness 100   # session
    python3 petlink_agent.py postcard f1.png f2.png [--hold 600]  # animation
    python3 petlink_agent.py postcard p1.png p2.png p3.png --pages --captions "One" "Two" "Three"  # multipage/text card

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
import hashlib
import hmac as hmac_mod
import secrets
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
         "smug", "worried", "grumpy", "sleepy", "working")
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
    frame = None
    if getattr(args, "pack", None):
        try:
            pack = parse_pack(args.pack)
        except (OSError, ValueError) as exc:
            print(f"mood --pack: {exc}", file=sys.stderr)
            sys.exit(2)
        frame = next((f for f in pack["frames"]
                      if f["name"] == args.mood), None)
        if frame is None and args.mood == "working":
            frame = next((f for f in pack["frames"]
                          if f["name"] == "thinking"), None)
    ws = await connect(args, key)
    try:
        for attempt in (1, 2):
            msg_id = str(uuid.uuid4())
            msg = {"type": "mood.set", "id": msg_id, "mood": args.mood,
                   "hold_s": args.hold}
            if args.reason:
                msg["reason"] = args.reason
            if frame is not None:
                msg["frame_hash"] = frame["hash"]
            await ws.send(json.dumps(msg))
            print(f"-> mood.set {args.mood} hold={args.hold}s id={msg_id}"
                  + (f" frame_hash={frame['hash']}" if frame else ""))
            if frame is None:
                print("Waiting for mood.ack (offline: relay holds "
                      "the command up to 120s)...")
                await listen_for(ws, args.wait)
                return
            ack = await wait_for(ws, {"mood.ack"}, msg_id,
                                 max(args.wait, 15.0))
            if ack is None:
                print("No mood.ack - session failed (timeout), "
                      "face unchanged.")
                sys.exit(4)
            if ack.get("applied"):
                print(f"Mood applied (have={ack.get('have')}).")
                return
            if attempt == 2 or ack.get("have"):
                print(f"Mood not applied: {ack.get('reason')}")
                sys.exit(5)
            print("PET doesn't hold that frame - streaming it in "
                  "the same session...")
            if not await push_frame(ws, frame, args.wait):
                print("Frame push failed - face unchanged.")
                sys.exit(5)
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


# ---- plugin namespace (firmware v3.5.1) ------------------------------
# plugin.<id>.set/.get -> plugin.<id>.reply {id, ok, data|error}.
# One generic pattern in the relay allow-list, forever: new
# plugins need no relay change. Live-only - an offline device
# gets a relay-synthesized ok:false "device offline" reply, and
# a PET without the plugin compiled in replies "not present".

async def cmd_plugin(args, key):
    data = None
    if args.data:
        try:
            data = json.loads(args.data)
        except ValueError:
            print("data must be a JSON object, e.g. '{\"wake\":\"07:00\"}'")
            return
        if not isinstance(data, dict):
            print("data must be a JSON object, e.g. '{\"wake\":\"07:00\"}'")
            return
    ws = await connect(args, key)
    try:
        msg_id = str(uuid.uuid4())
        msg = {"type": f"plugin.{args.plugin_id}.{args.verb}",
               "id": msg_id}
        if data is not None:
            msg["data"] = data
        await ws.send(json.dumps(msg))
        print(f"-> {msg['type']} id={msg_id}"
              + (f" data={args.data}" if args.data else ""))
        await listen_for(ws, args.wait)
    finally:
        await ws.close()


# ---- authorize primitive (v3.4.24) -----------------------------------
# approval.request / approval.answer, HMAC-SHA256 signed both ways
# with the approval secret (separate from device/agent keys;
# provisioned on the device over serial with >approval_secret=,
# held agent-side in PETLINK_APPROVAL_SECRET or --secret-file 0600).
# Canonical strings must match firmware authorize.h byte for byte.
# Exit codes: 0 approve, 3 deny, 4 timeout/no-answer, 5 busy/offline.

def load_approval_secret(args) -> str:
    if getattr(args, "secret_file", None):
        with open(args.secret_file, "r", encoding="utf-8") as fh:
            secret = fh.read().strip()
    else:
        secret = os.environ.get("PETLINK_APPROVAL_SECRET", "").strip()
    if not secret:
        print("No approval secret: set PETLINK_APPROVAL_SECRET or pass "
              "--secret-file (0600). It must match the device's "
              ">approval_secret= provisioning.", file=sys.stderr)
        sys.exit(2)
    return secret


def _mac(secret: str, canonical: str) -> str:
    return hmac_mod.new(secret.encode(), canonical.encode(),
                        hashlib.sha256).hexdigest()


async def cmd_approve(args, key):
    secret = load_approval_secret(args)
    nonce = secrets.token_hex(16)  # unpredictable, single-use
    prompt = args.prompt[:96]
    cls = (args.action_class or "approval")[:24]
    timeout_s = max(5, min(300, args.timeout))
    canonical = f"approval.request\n{nonce}\n{prompt}\n{cls}\n{timeout_s}"
    mac = _mac(secret, canonical)
    if args.bad_mac:  # test path: device must silently drop this
        mac = "00" * 32
    ws = await connect(args, key)
    try:
        await ws.send(json.dumps({
            "type": "approval.request", "id": nonce, "prompt": prompt,
            "class": cls, "timeout_s": timeout_s, "mac": mac,
        }))
        print(f"-> approval.request class={cls} timeout={timeout_s}s "
              f"id={nonce[:8]}... prompt={prompt!r}")
        print("Waiting for the button press (Left=deny, Right=approve; "
              "timeout denies)...")
        deadline = asyncio.get_event_loop().time() + timeout_s + 10
        while True:
            remaining = deadline - asyncio.get_event_loop().time()
            if remaining <= 0:
                print("No answer - treated as DENY (timeout).")
                sys.exit(4)
            try:
                raw = await asyncio.wait_for(ws.recv(), timeout=remaining)
            except (asyncio.TimeoutError, websockets.ConnectionClosed):
                print("No answer - treated as DENY (timeout).")
                sys.exit(4)
            try:
                obj = json.loads(raw)
            except ValueError:
                continue
            if obj.get("type") != "approval.answer" or obj.get("id") != nonce:
                continue  # heartbeats etc. are not answers
            verdict = obj.get("verdict", "")
            expect = _mac(secret, f"approval.answer\n{nonce}\n{verdict}")
            if not hmac_mod.compare_digest(expect, obj.get("mac", "")):
                # Unsigned/forged (incl. relay "offline" notice): not a
                # verdict. Offline ends the wait; anything else is
                # ignored and the request still expires into deny.
                print(f"<- unsigned answer verdict={verdict!r} - "
                      "not trusted, treated as no answer")
                sys.exit(5 if verdict == "offline" else 4)
            print(f"<- approval.answer verdict={verdict} (HMAC verified)")
            sys.exit({"approve": 0, "deny": 3, "timeout": 4,
                      "busy": 5}.get(verdict, 4))
    finally:
        await ws.close()


import base64 as _b64
import struct as _struct

# ---- settings encryption (v3.5.3, Marcus security design) -------------
# Wi-Fi credentials are encrypted end-to-end agent->device; the
# relay forwards ciphertext only (it terminates TLS and would
# otherwise see the password in plaintext). Key: HKDF-SHA256
# (salt=zeros, info="openpet-settings-enc-v1") over the approval
# secret - a DERIVED subkey, never the HMAC signing key raw.
# Cipher: ChaCha20-Poly1305 (RFC 8439), random 12-byte nonce per
# message, AAD binds device id + message type + timestamp
# (device enforces a +-300 s window + nonce single-use).
# Pure Python: payload is tiny, no crypto dependency needed.
# Verified against RFC 8439 AEAD + RFC 5869 HKDF test vectors
# in test_petlink_agent.py. Firmware: PSA AEAD decrypt.

def hkdf_sha256(ikm: bytes, info: bytes, length: int = 32,
                salt: bytes = bytes(32)) -> bytes:
    prk = hmac_mod.new(salt, ikm, hashlib.sha256).digest()
    okm, block, counter = b"", b"", 1
    while len(okm) < length:
        block = hmac_mod.new(prk, block + info + bytes([counter]),
                             hashlib.sha256).digest()
        okm += block
        counter += 1
    return okm[:length]


def _rotl32(v, n):
    return ((v << n) | (v >> (32 - n))) & 0xFFFFFFFF


def _quarter_round(x, a, b, c, d):
    x[a] = (x[a] + x[b]) & 0xFFFFFFFF
    x[d] = _rotl32(x[d] ^ x[a], 16)
    x[c] = (x[c] + x[d]) & 0xFFFFFFFF
    x[b] = _rotl32(x[b] ^ x[c], 12)
    x[a] = (x[a] + x[b]) & 0xFFFFFFFF
    x[d] = _rotl32(x[d] ^ x[a], 8)
    x[c] = (x[c] + x[d]) & 0xFFFFFFFF
    x[b] = _rotl32(x[b] ^ x[c], 7)


def _chacha20_block(key, counter, nonce):
    consts = b"expand 32-byte k"
    state = list(_struct.unpack("<4I", consts)
                 + _struct.unpack("<8I", key)
                 + (counter,) + _struct.unpack("<3I", nonce))
    work = state[:]
    for _ in range(10):
        _quarter_round(work, 0, 4, 8, 12)
        _quarter_round(work, 1, 5, 9, 13)
        _quarter_round(work, 2, 6, 10, 14)
        _quarter_round(work, 3, 7, 11, 15)
        _quarter_round(work, 0, 5, 10, 15)
        _quarter_round(work, 1, 6, 11, 12)
        _quarter_round(work, 2, 7, 8, 13)
        _quarter_round(work, 3, 4, 9, 14)
    return _struct.pack("<16I", *[((work[i] + state[i]) & 0xFFFFFFFF)
                                  for i in range(16)])


def _chacha20_xor(key, nonce, counter, data):
    out = bytearray()
    for i in range(0, len(data), 64):
        keystream = _chacha20_block(key, counter, nonce)
        counter += 1
        chunk = data[i:i + 64]
        out += bytes(a ^ b for a, b in zip(chunk, keystream))
    return bytes(out)


def _poly1305_mac(key32, msg):
    r = int.from_bytes(key32[:16], "little") & 0x0ffffffc0ffffffc0ffffffc0fffffff
    s = int.from_bytes(key32[16:], "little")
    p = (1 << 130) - 5
    acc = 0
    for i in range(0, len(msg), 16):
        chunk = msg[i:i + 16]
        n = int.from_bytes(chunk, "little") + (1 << (8 * len(chunk)))
        acc = ((acc + n) * r) % p
    return ((acc + s) % (1 << 128)).to_bytes(16, "little")


def _pad16(data):
    return b"" if len(data) % 16 == 0 else bytes(16 - len(data) % 16)


def chacha20poly1305_encrypt(key, nonce, plaintext, aad):
    """RFC 8439 AEAD: returns ciphertext || 16-byte tag."""
    poly_key = _chacha20_block(key, 0, nonce)[:32]
    ciphertext = _chacha20_xor(key, nonce, 1, plaintext)
    mac_data = (aad + _pad16(aad) + ciphertext + _pad16(ciphertext)
                + _struct.pack("<QQ", len(aad), len(ciphertext)))
    return ciphertext + _poly1305_mac(poly_key, mac_data)


def encrypt_settings_payload(secret: str, device_id: str,
                             payload: dict, ts: int) -> dict:
    """Encrypt sensitive settings (Wi-Fi creds) for the device."""
    key = hkdf_sha256(secret.encode(), b"openpet-settings-enc-v1")
    nonce = secrets.token_bytes(12)
    aad = f"{device_id}\nsettings.set\n{ts}".encode()
    ct = chacha20poly1305_encrypt(
        key, nonce, json.dumps(payload).encode(), aad)
    return {"v": 1, "alg": "chacha20poly1305", "ts": ts,
            "nonce": _b64.b64encode(nonce).decode(),
            "ct": _b64.b64encode(ct).decode()}



# ---- session bundle (v3.5.3) ------------------------------------------
# Marcus Dec 29: "have the agent hold the session to verify the pet
# gets at least the dead mood and whatever else it needs." Pack
# push, mood-frame negotiation, postcard ack and settings.set are
# request/ack transactions: the agent waits, timeout is a known
# failure (nonzero exit), never a silent maybe. Relay stays dumb.
FRAME_BYTES = 32768
# Positional art layout (themepack.h): 8 moods, battle x5, walk x2,
# dead (15, PINNED - always ensured, never evicted), working (16).
ART_NAMES = ["content", "happy", "thinking", "excited", "smug",
             "worried", "grumpy", "sleepy", "battle_ready",
             "battle_attack", "battle_damage", "battle_win",
             "battle_lose", "walk_1", "walk_2", "dead", "working"]
DEAD_SLOT = 15


def parse_pack(path):
    """Parse an SRPK pack file: name, art frames with hashes.

    Returns dict(name, data, frames=[{slot,name,hash,bytes}]).
    Postcard slots are excluded (runtime data, not art).
    Raises ValueError on anything malformed.
    """
    with open(path, "rb") as fh:
        data = fh.read()
    if len(data) < 64 or data[:4] != b"SRPK":
        raise ValueError("not an SRPK pack (bad magic)")
    _magic, version, hsize, total, _crc, count, fmt, w, h = \
        _struct.unpack_from("<4sHHIIBBHH", data, 0)
    if version != 1 or fmt != 1 or (w, h) != (128, 128):
        raise ValueError(f"unsupported pack format v{version} fmt{fmt} {w}x{h}")
    if total != len(data) or hsize != 64 + 4 * count or not 8 <= count <= 32:
        raise ValueError("pack header inconsistent with file size")
    name = data[22:48].split(b"\0")[0].decode("ascii", "replace")
    pc_count, pc_first = data[48], data[49]
    art_count = pc_first if pc_count else count
    offsets = [_struct.unpack_from("<I", data, 64 + 4 * i)[0]
               for i in range(count)]
    frames = []
    for slot in range(art_count):
        raw = data[offsets[slot]:offsets[slot] + FRAME_BYTES]
        if len(raw) != FRAME_BYTES:
            raise ValueError(f"frame {slot} truncated")
        frames.append({
            "slot": slot,
            "name": ART_NAMES[slot] if slot < len(ART_NAMES)
                    else f"extra_{slot}",
            "hash": hashlib.sha256(raw).hexdigest()[:16],
            "bytes": raw,
        })
    return {"name": name, "data": data, "frames": frames,
            "art_count": art_count}


async def wait_for(ws, want_types, msg_id, timeout):
    """Wait for a session ack; ignore heartbeats/events.

    Returns the ack dict, or None on timeout/close (known failure).
    """
    deadline = asyncio.get_event_loop().time() + timeout
    while True:
        remaining = deadline - asyncio.get_event_loop().time()
        if remaining <= 0:
            return None
        try:
            raw = await asyncio.wait_for(ws.recv(), timeout=remaining)
        except (asyncio.TimeoutError, websockets.ConnectionClosed):
            return None
        try:
            obj = json.loads(raw)
        except ValueError:
            continue
        if obj.get("type") in want_types and obj.get("id") == msg_id:
            print(f"<- {raw}")
            return obj


async def stream_chunks(ws, kind, msg_id, payload):
    chunks = (len(payload) + POSTCARD_CHUNK_RAW - 1) // POSTCARD_CHUNK_RAW
    for seq in range(chunks):
        part = payload[seq * POSTCARD_CHUNK_RAW:
                       (seq + 1) * POSTCARD_CHUNK_RAW]
        await ws.send(json.dumps({
            "type": f"{kind}.chunk", "id": msg_id, "seq": seq,
            "data": _b64.b64encode(part).decode("ascii"),
        }))
        await asyncio.sleep(0.03)  # let the device keep up
    return chunks


async def push_frame(ws, frame, wait):
    """Stream one art frame; True only on frame.ack ok."""
    msg_id = str(uuid.uuid4())
    raw = frame["bytes"]
    chunks = (len(raw) + POSTCARD_CHUNK_RAW - 1) // POSTCARD_CHUNK_RAW
    await ws.send(json.dumps({
        "type": "frame.begin", "id": msg_id, "slot": frame["slot"],
        "name": frame["name"], "bytes": len(raw), "chunks": chunks,
    }))
    print(f"-> frame.begin slot={frame['slot']} {frame['name']} "
          f"chunks={chunks}")
    await stream_chunks(ws, "frame", msg_id, raw)
    await ws.send(json.dumps({
        "type": "frame.end", "id": msg_id, "sha256": frame["hash"],
    }))
    ack = await wait_for(ws, {"frame.ack"}, msg_id, max(wait, 30.0))
    return bool(ack and ack.get("ok"))


async def push_whole_pack(ws, pack, wait):
    """Stream the whole SRPK file; True only on pack.ack committed."""
    msg_id = str(uuid.uuid4())
    data = pack["data"]
    chunks = (len(data) + POSTCARD_CHUNK_RAW - 1) // POSTCARD_CHUNK_RAW
    await ws.send(json.dumps({
        "type": "pack.begin", "id": msg_id, "name": pack["name"],
        "bytes": len(data), "chunks": chunks,
    }))
    print(f"-> pack.begin {pack['name']} bytes={len(data)} chunks={chunks}")
    await stream_chunks(ws, "pack", msg_id, data)
    await ws.send(json.dumps({"type": "pack.end", "id": msg_id}))
    ack = await wait_for(ws, {"pack.ack"}, msg_id, max(wait, 180.0))
    return bool(ack and ack.get("ok") and ack.get("committed"))


async def cmd_pack(args, key):
    try:
        pack = parse_pack(args.pack_file)
    except (OSError, ValueError) as exc:
        print(f"pack: {exc}", file=sys.stderr)
        sys.exit(2)
    ws = await connect(args, key)
    try:
        # Manifest first: device answers have/don't-have per frame.
        msg_id = str(uuid.uuid4())
        await ws.send(json.dumps({
            "type": "pack.manifest", "id": msg_id, "name": pack["name"],
            "frames": [{"slot": f["slot"], "name": f["name"],
                        "hash": f["hash"]} for f in pack["frames"]],
        }))
        print(f"-> pack.manifest {pack['name']} "
              f"frames={len(pack['frames'])} (dead slot "
              f"{DEAD_SLOT} pinned)")
        ack = await wait_for(ws, {"pack.manifest.ack"}, msg_id,
                             max(args.wait, 15.0))
        if ack is None:
            print("No manifest ack - session failed (timeout).")
            sys.exit(4)
        if not ack.get("ok"):
            print(f"Manifest refused: {ack.get('reason')}")
            sys.exit(5)
        missing = [pack["frames"][i] for i, f in enumerate(pack["frames"])
                   if f["slot"] in set(ack.get("missing", []))]
        have_dead = any(f["slot"] == DEAD_SLOT and
                        f["slot"] not in set(ack.get("missing", []))
                        for f in pack["frames"])
        print(f"storage={ack.get('storage')} current pack="
              f"{ack.get('pack')!r} missing={[f['name'] for f in missing]}")
        if not missing and not args.force_whole:
            print("PET already holds every frame incl. dead - "
                  "nothing to push. Verified in session.")
            return
        # Whole pack when forced, when the dead slot doesn't exist
        # on-device yet (frame push would be refused), or when
        # most frames are missing (one stream beats many).
        dead_missing = any(f["slot"] == DEAD_SLOT for f in missing)
        whole = (args.force_whole or len(missing) * 2 > len(pack["frames"])
                 or (dead_missing and not ack.get("pack")))
        if whole:
            ok = await push_whole_pack(ws, pack, args.wait)
        else:
            ok = True
            for frame in missing:
                if not await push_frame(ws, frame, args.wait):
                    print(f"frame {frame['name']} failed - "
                          "falling back to whole pack push")
                    ok = await push_whole_pack(ws, pack, args.wait)
                    break
        if not ok:
            # Commit can succeed while the ack dies (v3.5.3 crash
            # during verify-after-write, Dec 29): re-ask by manifest
            # on a fresh session before declaring failure. Missing
            # empty + same pack name = it landed.
            print("No ack - re-checking by manifest on a fresh "
                  "session (commit may have landed)...")
            try:
                ws2 = await connect(args, key)
                try:
                    mid = str(uuid.uuid4())
                    await ws2.send(json.dumps({
                        "type": "pack.manifest", "id": mid,
                        "name": pack["name"],
                        "frames": [{"slot": f["slot"],
                                    "name": f["name"],
                                    "hash": f["hash"]}
                                   for f in pack["frames"]]}))
                    ack2 = await wait_for(
                        ws2, {"pack.manifest.ack"}, mid, 30.0)
                finally:
                    await ws2.close()
                if (ack2 and ack2.get("ok")
                        and not ack2.get("missing")
                        and ack2.get("pack") == pack["name"]):
                    print("Pack verified on PET (ack was lost, "
                          "commit landed).")
                    return
            except Exception as exc:  # noqa: BLE001
                print(f"re-check failed: {exc}")
        print("Pack verified on PET." if ok else
              "Pack push FAILED - old pack/faces untouched.")
        sys.exit(0 if ok else 5)
    finally:
        await ws.close()


async def cmd_settings(args, key):
    wifi_pass = None
    if args.wifi_ssid:
        if args.wifi_pass_file:
            with open(args.wifi_pass_file, encoding="utf-8") as fh:
                wifi_pass = fh.read().strip()
        else:
            wifi_pass = os.environ.get("PETLINK_WIFI_PASS", "")
        if wifi_pass is None:
            wifi_pass = ""
    if (args.mute is None and args.brightness is None
            and not args.wifi_ssid):
        print("settings: pass --mute/--unmute, --brightness N, "
              "and/or --wifi-ssid SSID (password via "
              "PETLINK_WIFI_PASS env or --wifi-pass-file, never argv)")
        sys.exit(2)
    ws = await connect(args, key)
    try:
        msg_id = str(uuid.uuid4())
        msg = {"type": "settings.set", "id": msg_id}
        if args.mute is not None:
            msg["mute"] = args.mute
        if args.brightness is not None:
            msg["brightness"] = args.brightness
        if args.wifi_ssid:
            # E2E encrypted (v3.5.3): relay forwards ciphertext
            # only. Requires the approval secret (HKDF subkey).
            import time as _time
            secret = load_approval_secret(args)
            msg["enc"] = encrypt_settings_payload(
                secret, args.device,
                {"wifi_ssid": args.wifi_ssid,
                 "wifi_pass": wifi_pass}, int(_time.time()))
        await ws.send(json.dumps(msg))
        shown = {k: ("<ciphertext>" if k == "enc" else v)
                 for k, v in msg.items()}
        print(f"-> settings.set {shown}")
        ack = await wait_for(ws, {"settings.ack"}, msg_id,
                             max(args.wait, 15.0))
        if ack is None:
            print("No settings.ack - session failed (timeout).")
            sys.exit(4)
        if not ack.get("ok"):
            print(f"Settings refused: {ack.get('reason')}")
            sys.exit(5)
        print(f"Applied: mute={ack.get('mute')} "
              f"brightness={ack.get('brightness')}%")
        if ack.get("wifi") == "pending":
            print(f"Wi-Fi '{ack.get('wifi_ssid')}' stored and "
                  "acked before switching; she tries it first "
                  "and falls back to retained credentials if "
                  "the join fails. Result lands in heartbeat "
                  "wifi_push (joined/fallback) after reconnect. "
                  "Password was E2E-encrypted; relay saw "
                  "ciphertext only.")
    finally:
        await ws.close()



# ---- postcards (v3.3; multipage v3.5.7) -------------------------------
# A postcard is 1-8 one-off pictures: one image = a still, two =
# a two-frame animation, three+ (or --pages at any count) = a
# multipage postcard the user flips through (tap Right next, tap
# Left back/exit, hold Right dismiss). Multipage postcards ARE
# agent text cards (Marcus ruling Dec 29, 2026): no separate
# text-card system - for pure text, send a black/null background
# image per page and put the words in --captions (the caption
# frame overlays the image). --animate forces animation semantics
# (exactly 2 images). The conversion matches
# themepacks/build_pack.py exactly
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
    if not 1 <= len(args.images) <= 8:
        print("A postcard is 1 image (still), 2 (animation), or "
              "up to 8 pages (--pages).")
        return
    if args.animate and len(args.images) != 2:
        print("--animate needs exactly two images.")
        return
    pages = args.pages or len(args.images) > 2
    if args.animate:
        pages = False
    captions = [c[:47] for c in (args.captions or [])]
    if captions and not pages:
        print("--captions is per-page; add --pages.")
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
            **({"mode": "pages"} if pages else {}),
            **({"captions": captions} if captions else {}),
            **({"caption": args.caption[:47]} if args.caption
               else {"caption": captions[0]} if captions else {}),
            **({"jingle": args.jingle[:96]} if args.jingle else {}),
        }))
        print(f"-> image.begin id={msg_id} frames={frames}"
              f"{' pages' if pages else ''} "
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
                print("No image.ack before the wait expired - "
                      "session failed, delivery unknown.")
                sys.exit(4)
            try:
                raw = await asyncio.wait_for(ws.recv(), timeout=remaining)
            except asyncio.TimeoutError:
                print("No image.ack before the wait expired - "
                      "session failed, delivery unknown.")
                sys.exit(4)
            print(f"<- {raw}")
            try:
                obj = json.loads(raw)
            except ValueError:
                continue
            if obj.get("type") == "image.ack" and obj.get("id") == msg_id:
                if obj.get("shown"):
                    print("Postcard shown"
                          + ("" if obj.get("displayed") else
                             " (filed; not on screen right now)"))
                    return
                print(f"Postcard refused: {obj.get('reason')}")
                sys.exit(5)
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
    p_mood.add_argument("--pack", default=None, metavar="PACK",
                        help="negotiate the mood frame from this "
                             ".pack.bin in-session (v3.5.3)")
    p_mood.set_defaults(func=cmd_mood)

    sub.add_parser("clear", help="clear a pushed mood").set_defaults(func=cmd_clear)

    p_plugin = sub.add_parser(
        "plugin", help="plugin namespace: plugin.<id>.set/.get "
                       "(firmware v3.5.1+)")
    p_plugin.add_argument("plugin_id", help="plugin id, e.g. battles")
    p_plugin.add_argument("verb", choices=["get", "set"])
    p_plugin.add_argument("data", nargs="?", default=None,
                          help="optional JSON object, "
                               "e.g. '{\"wake\":\"07:00\"}'")
    p_plugin.set_defaults(func=cmd_plugin)

    p_pack = sub.add_parser("pack", help="theme pack session (v3.5.3)")
    pack_sub = p_pack.add_subparsers(dest="pack_command", required=True)
    p_push = pack_sub.add_parser(
        "push", help="manifest-negotiate, stream missing frames "
                     "(dead pinned), verify by ack")
    p_push.add_argument("pack_file", metavar="PACK")
    p_push.add_argument("--force-whole", action="store_true",
                        help="stream the whole pack even if frames match")
    p_push.set_defaults(func=cmd_pack)

    p_set = sub.add_parser("settings",
                           help="agent-pushed settings (v3.5.3, "
                                "newest wins, acked)")
    p_set.add_argument("--mute", dest="mute", action="store_true",
                       default=None)
    p_set.add_argument("--unmute", dest="mute", action="store_false")
    p_set.add_argument("--brightness", type=int, default=None,
                       metavar="PCT", help="0-100, snaps to device steps")
    p_set.add_argument("--wifi-ssid", default=None, metavar="SSID",
                       help="push new Wi-Fi credentials (acked "
                            "before switching, old retained as "
                            "fallback; password via PETLINK_WIFI_PASS "
                            "env or --wifi-pass-file, never argv)")
    p_set.add_argument("--wifi-pass-file", default=None,
                       help="0600 file holding only the Wi-Fi password")
    p_set.add_argument("--secret-file", default=None,
                       help="approval secret file (0600); required "
                            "for --wifi-ssid encryption")
    p_set.set_defaults(func=cmd_settings)

    p_card = sub.add_parser("postcard",
                            help="push a postcard: 1 image = still, "
                                 "2 = animation, 3-8 = multipage "
                                 "(agent text cards)")
    p_card.add_argument("images", nargs="+", metavar="IMAGE",
                        help="image file(s): one still, two animation, "
                             "up to eight pages")
    p_card.add_argument("--pages", action="store_true",
                        help="treat images as pages to flip through "
                             "(default for 3+ images; use for 2-page "
                             "cards). Pure text card: black bg image "
                             "+ --captions")
    p_card.add_argument("--animate", action="store_true",
                        help="force two-frame animation semantics")
    p_card.add_argument("--captions", nargs="+", default=None,
                        metavar="TEXT",
                        help="one caption per page (max 47 chars "
                             "each), overlaid in the caption frame")
    p_card.add_argument("--caption", default=None,
                        help="gallery card caption (max 47 chars; "
                             "firmware v3.4.27+, ignored by older)")
    p_card.add_argument("--jingle", default=None,
                        help="RTTTL tune played when the postcard lands "
                             "(max 96 chars, e.g. "
                             "\"Postcard:d=8,o=5,b=140:c,e,g,4c6\"; "
                             "firmware v3.4.28+, ignored by older; "
                             "menu Mute still governs)")
    p_card.add_argument("--hold", type=int, default=600,
                        help="seconds the postcard holds (default: %(default)s)")
    p_card.set_defaults(func=cmd_postcard)

    p_appr = sub.add_parser("approve",
                            help="raise an authorize prompt on the PET "
                                 "and wait for the button answer")
    p_appr.add_argument("prompt", help="short prompt shown on screen")
    p_appr.add_argument("--class", dest="action_class", default="approval",
                        help="action class label (shell/send/spend/...)")
    p_appr.add_argument("--timeout", type=int, default=60,
                        help="seconds before timeout=deny (5-300)")
    p_appr.add_argument("--secret-file", default=None,
                        help="file holding only the approval secret (0600)")
    p_appr.add_argument("--bad-mac", action="store_true",
                        help="send a deliberately invalid HMAC "
                             "(device must silently drop it)")
    p_appr.set_defaults(func=cmd_approve)

    args = parser.parse_args()
    key = load_key(args)
    try:
        asyncio.run(args.func(args, key))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
