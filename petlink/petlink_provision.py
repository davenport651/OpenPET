#!/usr/bin/env python3
"""PetLink provisioning — register / revoke device+agent key hashes.

The relay stores ONLY SHA-256 hashes; plaintext keys are never written
to disk. Run this on the relay host to register the pair generated
during board provisioning.

Usage:
    petlink_provision.py add <device_id>      # prompts for device_key + agent_key (no echo)
    petlink_provision.py remove <device_id>   # drop the pair
    petlink_provision.py list                 # list device_ids + short hash prefixes
    petlink_provision.py revoke-device <device_id>   # re-key the device side only
    petlink_provision.py revoke-agent <device_id>    # re-key the agent side only

Environment:
    PETLINK_KEYS   path to the key-hash store JSON (default /data/keys.json)
"""

import getpass
import hashlib
import json
import os
import sys

KEYS_FILE = os.environ.get("PETLINK_KEYS", "/data/keys.json")


def sha256(value: str) -> str:
    return hashlib.sha256(value.encode("utf-8")).hexdigest()


def load():
    try:
        with open(KEYS_FILE, "r", encoding="utf-8") as fh:
            return json.load(fh)
    except FileNotFoundError:
        return {}
    except ValueError:
        print(f"ERROR: {KEYS_FILE} is not valid JSON", file=sys.stderr)
        sys.exit(1)


def save(data):
    os.makedirs(os.path.dirname(KEYS_FILE) or ".", exist_ok=True)
    tmp = KEYS_FILE + ".tmp"
    with open(tmp, "w", encoding="utf-8") as fh:
        json.dump(data, fh, indent=2, sort_keys=True)
        fh.write("\n")
    os.replace(tmp, KEYS_FILE)


def cmd_add(device_id):
    data = load()
    device_key = getpass.getpass("device_key (hidden): ").strip()
    agent_key = getpass.getpass("agent_key (hidden): ").strip()
    if not device_key or not agent_key:
        print("ERROR: both keys are required", file=sys.stderr)
        sys.exit(1)
    entry = data.setdefault(device_id, {})
    entry["device"] = sha256(device_key)
    entry["agent"] = sha256(agent_key)
    save(data)
    print(f"registered pair for device_id={device_id}")


def cmd_revoke(device_id, side):
    data = load()
    entry = data.get(device_id)
    if not entry:
        print(f"no entry for device_id={device_id}", file=sys.stderr)
        sys.exit(1)
    entry.pop(side, None)
    if not entry:
        data.pop(device_id, None)
    save(data)
    print(f"revoked {side} key for device_id={device_id}")


def cmd_remove(device_id):
    data = load()
    if device_id not in data:
        print(f"no entry for device_id={device_id}", file=sys.stderr)
        sys.exit(1)
    data.pop(device_id, None)
    save(data)
    print(f"removed device_id={device_id}")


def cmd_list():
    data = load()
    if not data:
        print("(no devices registered)")
        return
    for device_id, entry in sorted(data.items()):
        dev = entry.get("device", "")
        agt = entry.get("agent", "")
        print(f"{device_id}\n  device={dev[:12]}…\n  agent ={agt[:12]}…")


def main():
    args = sys.argv[1:]
    if len(args) < 1:
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    cmd, rest = args[0], args[1:]
    if cmd == "add" and len(rest) == 1:
        cmd_add(rest[0])
    elif cmd == "remove" and len(rest) == 1:
        cmd_remove(rest[0])
    elif cmd == "list" and not rest:
        cmd_list()
    elif cmd in ("revoke-device", "revoke-agent") and len(rest) == 1:
        cmd_revoke(rest[0], "device" if cmd == "revoke-device" else "agent")
    else:
        print(__doc__, file=sys.stderr)
        sys.exit(2)


if __name__ == "__main__":
    main()
