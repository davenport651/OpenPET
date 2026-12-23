#!/usr/bin/env bash
# Battle emulator launcher: local venv on first run (bleak + bless
# from PyPI - apt's "bliss" is a different thing entirely).
set -e
cd "$(dirname "$0")"
if [ ! -d .venv ]; then
  echo "First run: creating .venv and installing bleak + bless..."
  python3 -m venv .venv
  .venv/bin/pip install -q -r requirements.txt
fi
exec .venv/bin/python pet_battle_emu.py "$@"
