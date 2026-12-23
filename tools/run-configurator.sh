#!/usr/bin/env bash
# OpenPET Configurator launcher: creates/uses a local venv so the one
# dependency (pyserial) never touches system Python. tkinter comes from
# the system (python3-tk); the venv uses --system-site-packages so it
# can see it.
set -e
cd "$(dirname "$0")"
if [ ! -d .venv ]; then
  echo "First run: creating .venv and installing pyserial..."
  python3 -m venv --system-site-packages .venv
  .venv/bin/pip install -q -r requirements.txt
fi
exec .venv/bin/python configurator.py "$@"
