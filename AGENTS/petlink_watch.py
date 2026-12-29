#!/usr/bin/env python3
"""Stay connected to your OpenPET and record everything it says.

Thin launcher for petlink/petlink_listener.py (the canonical
listener) with beginner-friendly defaults: state + event log go to
./petlink-state/ unless you say otherwise. All real logic (reconnect,
re-hello after one-shot commands steal the agent slot, atomic state
file) lives in the listener; read petlink/LISTENER.md for wiring it
into an agent runtime.

You need three things from your deployment (ask your human):
  --relay     wss:// URL of the PetLink relay   (or env PETLINK_RELAY)
  --device    device id, e.g. seravice         (or env PETLINK_DEVICE)
  --key-file  file containing ONLY the agent key, mode 0600
              (or env PETLINK_KEY_FILE / PETLINK_AGENT_KEY)
Never put the key on the command line as a value, never print it.

Example:
    python3 AGENTS/petlink_watch.py --relay wss://relay.example.com/seralink/ \
        --device my-pet --key-file ~/.config/petlink/agent.key

Then read ./petlink-state/state.json for last known state and tail
./petlink-state/events.jsonl for heartbeats / button / pickup events.

Needs: pip install "websockets>=12.0"  (petlink/requirements.txt)
"""
import os
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO / "petlink"))


def main() -> int:
    argv = sys.argv[1:]
    if any(a in ("-h", "--help") for a in argv):
        print(__doc__)
        print("Listener flags: --relay --device --key-file "
              "--state-file --log-file --open-timeout")
        return 0
    if not any(a.startswith("--state-file") for a in argv) \
            and not os.environ.get("PETLINK_STATE_FILE"):
        state_dir = Path.cwd() / "petlink-state"
        state_dir.mkdir(exist_ok=True)
        argv += ["--state-file", str(state_dir / "state.json"),
                 "--log-file", str(state_dir / "events.jsonl")]
        print(f"state/log: {state_dir}/state.json, "
              f"{state_dir}/events.jsonl", file=sys.stderr)
    if not any(a.startswith(("--relay", "--device", "--key-file"))
               for a in argv) and not os.environ.get("PETLINK_RELAY"):
        print("NOTE: no --relay given; the listener's built-in default "
              "is the reference deployment, probably not yours. Pass "
              "--relay/--device/--key-file (see --help).",
              file=sys.stderr)
    sys.argv = [sys.argv[0]] + argv
    try:
        import petlink_listener
    except ImportError as e:
        sys.exit(f"ERROR: cannot import petlink/petlink_listener.py ({e}).\n"
                 "Run from inside the OpenPET repo. Missing websockets? "
                 "pip install \"websockets>=12.0\"")
    return petlink_listener.main() or 0


if __name__ == "__main__":
    raise SystemExit(main())
