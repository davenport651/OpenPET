#!/usr/bin/env python3
"""Smoke test for board_profiles.py (stdlib only, no hardware).

    python3 tools/test_board_profiles.py

Checks:
  1. Both shipped profiles load and validate with zero errors.
  2. The LOLIN profile is complete except its one documented null
     (no onboard battery connector); the Gaqqee profile reports its
     probing TODOs instead of inventing pins.
  3. The generated LOLIN board_config.h reproduces every pin define
     in firmware-s3minipro/src/board_pins.h with the same value,
     plus the TFT_eSPI build-flag pins from platformio.ini.
"""

import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import board_profiles as bp

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FAILURES = []


def check(label, ok, detail=""):
    print(f"  {'ok  ' if ok else 'FAIL'} {label}" + (f" - {detail}" if detail and not ok else ""))
    if not ok:
        FAILURES.append(label)


def parse_defines(text):
    return {
        m.group(1): m.group(2)
        for m in re.finditer(r"^#define\s+(\w+)\s+(\S+)", text, re.M)
    }


def main():
    profiles = bp.load_profiles()
    print(f"loaded {len(profiles)} profiles: {', '.join(sorted(profiles))}")
    check("both boards present",
          {"lolin-s3-mini-pro", "gaqqee-esp32-s3-lcd-1.47b"} <= set(profiles))

    for pid in sorted(profiles):
        errors, warnings, todos = bp.validate_profile(profiles[pid])
        print(f"\n== {pid}: {len(errors)} errors, {len(warnings)} warnings, {len(todos)} TODOs")
        for e in errors:
            print(f"   ERROR   {e}")
        for w in warnings:
            print(f"   warning {w}")
        for path, note in todos:
            print(f"   TODO    {path}: {note}")
        check(f"{pid} validates with no errors", not errors)

    lolin = profiles["lolin-s3-mini-pro"]
    _, _, lolin_todos = bp.validate_profile(lolin)
    check("LOLIN TODOs are only the battery connector",
          [p for p, _ in lolin_todos] == ["battery.connector"],
          str(lolin_todos))

    gaqqee = profiles["gaqqee-esp32-s3-lcd-1.47b"]
    _, _, gaqqee_todos = bp.validate_profile(gaqqee)
    todo_paths = {p for p, _ in gaqqee_todos}
    for expected in ("display.pins.mosi", "display.pins.backlight",
                     "i2c.sda", "imu.address", "buttons.pins.single",
                     "battery.connector", "partitions.entries"):
        check(f"Gaqqee TODO includes {expected}", expected in todo_paths)

    # --- header fidelity vs board_pins.h + platformio.ini flags ---
    print("\n== LOLIN header fidelity")
    header = bp.generate_header(lolin)
    generated = parse_defines(header)
    with open(os.path.join(REPO, "firmware-s3minipro/src/board_pins.h"),
              encoding="utf-8") as fh:
        reference = parse_defines(fh.read())
    for name, value in sorted(reference.items()):
        check(f"{name} == {value}",
              generated.get(name) == value,
              f"generated {generated.get(name)!r}")
    # TFT_eSPI build flags from platformio.ini [common] tft_flags.
    for name, value in {"TFT_WIDTH": "128", "TFT_HEIGHT": "128",
                        "TFT_MISO": "39", "TFT_MOSI": "38", "TFT_SCLK": "40",
                        "TFT_CS": "35", "TFT_DC": "36", "TFT_RST": "34",
                        "TFT_BL": "33", "TFT_BACKLIGHT_ON": "1",
                        "BUZZER_PIN": "13"}.items():
        check(f"{name} == {value} (platformio.ini)",
              generated.get(name) == value,
              f"generated {generated.get(name)!r}")

    # --- Gaqqee header: TODOs as comments, no invented pins ---
    print("\n== Gaqqee header honesty")
    g_header = bp.generate_header(gaqqee)
    g_defines = parse_defines(g_header)
    check("known facts defined (172x320, 16MB/8MB)",
          g_defines.get("TFT_WIDTH") == "172"
          and g_defines.get("TFT_HEIGHT") == "320"
          and g_defines.get("BOARD_FLASH_MB") == "16"
          and g_defines.get("BOARD_PSRAM_MB") == "8")
    for name in ("TFT_MOSI", "TFT_BL_PIN", "I2C_SDA_PIN",
                 "IMU_I2C_ADDR", "BTN_SINGLE_PIN", "BUZZER_PIN"):
        check(f"{name} is a TODO comment, not a define",
              name not in g_defines and f"// TODO {name}:" in g_header)

    print(f"\n{'ALL OK' if not FAILURES else 'FAILURES: ' + ', '.join(FAILURES)}")
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main())
