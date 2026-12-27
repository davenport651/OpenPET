#!/usr/bin/env python3
"""OpenPET board profiles: loader, validator, header generator.

Board profiles are JSON files in ``tools/boards/`` - one file per
board, human-readable and portable (Marcus, Dec 27, 2026; design in
``../configurator-design.md``, "Board profiles + compile tab").
The configurator's board dropdown is a directory listing of these
files: adding a board means adding one profile, not forking the
firmware.

A profile is one source of truth for three consumers:
  * firmware build  -> ``generate_header()`` emits board_config.h
  * art pipeline    -> display width/height (frame dimensions)
  * configurator    -> flash chip/offsets, partition layout

Unknown hardware facts are explicit ``null`` values with a sibling
``_todo_<field>`` note saying how to find out. Never invent a pin
number to fill a null: the TODO report *is* the probing checklist
for when a candidate board arrives.

Stdlib only. CLI:
    python3 board_profiles.py list
    python3 board_profiles.py validate [profile-id]
    python3 board_profiles.py header <profile-id> [-o out.h]
"""

import json
import os
import sys

BOARDS_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "boards")

# ---------------------------------------------------------------- schema
# (path, type-or-tuple, required) - dotted paths into the profile dict.
# A required field may still be null IF a sibling _todo_<field> note
# explains it; that is reported as TODO, not as an error.
SCHEMA = [
    ("id", str, True),
    ("name", str, True),
    ("vendor", str, True),
    ("model", str, True),
    ("status", str, True),
    ("chip.family", str, True),
    ("chip.variant", str, True),
    ("chip.flash_mb", (int, float), True),
    ("chip.psram_mb", (int, float), True),
    ("chip.sram_kb", (int, float), True),
    ("display.width", int, True),
    ("display.height", int, True),
    ("display.drivers", list, True),
    ("display.interface", str, True),
    ("display.touch", bool, True),
    ("display.pins.mosi", int, True),
    ("display.pins.sck", int, True),
    ("display.pins.cs", int, True),
    ("display.pins.dc", int, True),
    ("display.pins.rst", int, True),
    ("display.pins.backlight", int, True),
    ("i2c.sda", int, True),
    ("i2c.scl", int, True),
    ("imu.model", str, True),
    ("imu.address", str, True),          # "0x6B" - JSON has no hex literals
    ("buttons.count", int, True),
    ("buttons.ux", str, True),
    ("buttons.pins", dict, True),
    ("piezo.onboard", bool, True),
    ("battery.charger_onboard", bool, True),
    ("usb.connector", str, True),
    ("dimensions_mm.width", (int, float), True),
    ("dimensions_mm.height", (int, float), True),
    ("partitions.entries", list, True),
    ("flash.chip", str, True),
    ("flash.app_offset", str, True),
    ("flash.full_offset", str, True),
    ("sources", list, True),
]

VALID_UX = {"three-button", "one-button"}
VALID_STATUS = {"reference", "candidate-unprobed", "supported", "retired"}


def _get(profile, path):
    node = profile
    for part in path.split("."):
        if not isinstance(node, dict) or part not in node:
            return None, False
        node = node[part]
    return node, True


def _todo_note(profile, path):
    """Sibling _todo_<field> note for a dotted path, or None."""
    parts = path.split(".")
    parent, found = _get(profile, ".".join(parts[:-1])) if len(parts) > 1 else (profile, True)
    if found and isinstance(parent, dict):
        return parent.get("_todo_" + parts[-1])
    return None


def collect_todos(profile, prefix=""):
    """Every null field that carries a _todo_ note, as (path, note)."""
    todos = []
    if isinstance(profile, dict):
        for key, value in profile.items():
            if key.startswith("_todo_"):
                continue
            path = f"{prefix}.{key}" if prefix else key
            if value is None:
                note = profile.get("_todo_" + key)
                todos.append((path, note or "(no _todo_ note - add one)"))
            elif isinstance(value, dict):
                todos.extend(collect_todos(value, path))
    return todos


def validate_profile(profile):
    """Return (errors, warnings, todos) for one profile dict.

    errors   - schema violations; the profile cannot be trusted.
    warnings - legal but noteworthy (e.g. unexplained nulls).
    todos    - (path, note) probing checklist for unknown facts.
    """
    errors, warnings = [], []
    todos = collect_todos(profile)

    for path, types, required in SCHEMA:
        value, present = _get(profile, path)
        if not present:
            if required:
                errors.append(f"{path}: required field missing")
            continue
        if value is None:
            if _todo_note(profile, path) is None:
                errors.append(f"{path}: null with no _todo_ note explaining it")
            continue  # explained null -> already in todos
        # bool is a subclass of int; keep them distinct.
        if types is int and isinstance(value, bool):
            errors.append(f"{path}: expected int, got bool")
        elif not isinstance(value, types):
            errors.append(
                f"{path}: expected {types}, got {type(value).__name__} ({value!r})"
            )

    # Cross-field sanity.
    status = profile.get("status")
    if status is not None and status not in VALID_STATUS:
        warnings.append(f"status: {status!r} not in {sorted(VALID_STATUS)}")
    ux, _ = _get(profile, "buttons.ux")
    if ux is not None and ux not in VALID_UX:
        warnings.append(f"buttons.ux: {ux!r} not in {sorted(VALID_UX)}")
    count, _ = _get(profile, "buttons.count")
    pins, _ = _get(profile, "buttons.pins")
    if isinstance(count, int) and isinstance(pins, dict):
        named = [k for k in pins if not k.startswith("_todo_")]
        if ux == "three-button" and count != 3:
            warnings.append(f"buttons: three-button UX but count={count}")
        if ux == "one-button" and "single" not in named:
            warnings.append("buttons: one-button UX but no pins.single entry")
    addr, _ = _get(profile, "imu.address")
    if isinstance(addr, str):
        try:
            int(addr, 16)
        except ValueError:
            errors.append(f"imu.address: {addr!r} is not a hex string like '0x6B'")
    entries, _ = _get(profile, "partitions.entries")
    if isinstance(entries, list):
        for i, e in enumerate(entries):
            for field in ("name", "type", "subtype", "offset", "size"):
                if field not in e:
                    errors.append(f"partitions.entries[{i}]: missing {field!r}")
            for field in ("offset", "size"):
                if field in e:
                    try:
                        int(e[field], 16)
                    except (ValueError, TypeError):
                        errors.append(
                            f"partitions.entries[{i}].{field}: {e[field]!r} not hex"
                        )
    # Unexplained nulls anywhere (not just schema fields).
    for path, note in todos:
        if note.startswith("(no _todo_ note"):
            warnings.append(f"{path}: null without a _todo_ note")
    return errors, warnings, todos


def load_profiles(boards_dir=BOARDS_DIR):
    """Load every *.json profile in boards_dir -> {id: profile}."""
    profiles = {}
    for fname in sorted(os.listdir(boards_dir)):
        if not fname.endswith(".json"):
            continue
        with open(os.path.join(boards_dir, fname), encoding="utf-8") as fh:
            profile = json.load(fh)
        pid = profile.get("id")
        if not pid:
            raise ValueError(f"{fname}: profile has no 'id'")
        if pid in profiles:
            raise ValueError(f"{fname}: duplicate profile id {pid!r}")
        profile["_file"] = fname
        profiles[pid] = profile
    return profiles


# ------------------------------------------------------------ header gen
# (define name, profile path, format) - names match board_pins.h and
# the TFT_eSPI build flags in platformio.ini, so a generated header
# can stand in for both.
HEADER_DEFINES = [
    ("BOARD_FLASH_MB", "chip.flash_mb", "{}"),
    ("BOARD_PSRAM_MB", "chip.psram_mb", "{}"),
    ("TFT_WIDTH", "display.width", "{}"),
    ("TFT_HEIGHT", "display.height", "{}"),
    ("TFT_MOSI", "display.pins.mosi", "{}"),
    ("TFT_SCLK", "display.pins.sck", "{}"),
    ("TFT_MISO", "display.pins.miso", "{}"),
    ("TFT_CS", "display.pins.cs", "{}"),
    ("TFT_DC", "display.pins.dc", "{}"),
    ("TFT_RST", "display.pins.rst", "{}"),
    ("TFT_BL", "display.pins.backlight", "{}"),
    ("TFT_BL_PIN", "display.pins.backlight", "{}"),
    ("TFT_BACKLIGHT_ON", "display.backlight_on_level", "{}"),
    ("I2C_SDA_PIN", "i2c.sda", "{}"),
    ("I2C_SCL_PIN", "i2c.scl", "{}"),
    ("IMU_I2C_ADDR", "imu.address", "{}"),
    ("IMU_INT1_PIN", "imu.int1", "{}"),
    ("IMU_INT2_PIN", "imu.int2", "{}"),
    ("BTN_LEFT_PIN", "buttons.pins.left", "{}"),
    ("BTN_OK_PIN", "buttons.pins.ok", "{}"),
    ("BTN_RIGHT_PIN", "buttons.pins.right", "{}"),
    ("BTN_SINGLE_PIN", "buttons.pins.single", "{}"),
    ("RGB_LED_PIN", "rgb_led.pin", "{}"),
    ("RGB_PWR_PIN", "rgb_led.power_gate_pin", "{}"),
    ("IR_TX_PIN", "ir.tx_pin", "{}"),
    ("IR_RX_PIN", "ir.rx_pin", "{}"),
    ("BUZZER_PIN", "piezo.pin", "{}"),
]


def generate_header(profile):
    """Emit board_config.h text from a profile.

    Defined values become #defines; null/TODO values become comments
    carrying their _todo_ note, so an unprobed board fails loudly at
    compile time instead of silently using a wrong pin.
    """
    lines = [
        "// =====================================================================",
        f"//  board_config.h - GENERATED from tools/boards/{profile.get('_file', profile['id'] + '.json')}",
        f"//  Board: {profile['name']} ({profile['id']}, status: {profile['status']})",
        "//  Do not edit by hand - edit the JSON profile and regenerate:",
        f"//    python3 tools/board_profiles.py header {profile['id']}",
        "// =====================================================================",
        "#pragma once",
        "",
        f'#define BOARD_ID "{profile["id"]}"',
        f'#define BOARD_NAME "{profile["name"]}"',
        f'#define BOARD_CHIP_FAMILY "{profile["chip"]["family"]}"',
        f'#define BOARD_CHIP_VARIANT "{profile["chip"]["variant"]}"',
        f'#define BOARD_BUTTON_UX "{profile["buttons"]["ux"]}"',
        f"#define BOARD_BUTTON_COUNT {profile['buttons']['count']}",
        "",
    ]
    for define, path, fmt in HEADER_DEFINES:
        value, present = _get(profile, path)
        if present and value is not None:
            lines.append(f"#define {define} {fmt.format(value)}")
        elif present:
            note = _todo_note(profile, path) or "unknown - probe before use"
            lines.append(f"// TODO {define}: {note}")
        # absent optional paths (e.g. buttons.pins.left on a
        # one-button board) are simply not this board's shape.
    lines.append("")
    return "\n".join(lines)


# ------------------------------------------------------------------- CLI
def _report(pid, profile):
    errors, warnings, todos = validate_profile(profile)
    print(f"== {pid} ({profile['name']}, status: {profile['status']})")
    for e in errors:
        print(f"   ERROR   {e}")
    for w in warnings:
        print(f"   warning {w}")
    for path, note in todos:
        print(f"   TODO    {path}: {note}")
    state = "INVALID" if errors else ("valid, probing pending" if todos else "valid, complete")
    print(f"   -> {state} ({len(errors)} errors, {len(warnings)} warnings, {len(todos)} TODOs)")
    return errors


def main(argv=None):
    argv = list(sys.argv[1:] if argv is None else argv)
    if not argv:
        print(__doc__)
        return 2
    cmd, args = argv[0], argv[1:]
    profiles = load_profiles()
    if cmd == "list":
        for pid, p in profiles.items():
            print(f"{pid:32s} {p['name']}  [{p['status']}]")
        return 0
    if cmd == "validate":
        ids = args or sorted(profiles)
        bad = 0
        for pid in ids:
            if pid not in profiles:
                print(f"unknown profile {pid!r}; have: {', '.join(sorted(profiles))}")
                return 2
            bad += len(_report(pid, profiles[pid]))
        return 1 if bad else 0
    if cmd == "header":
        if not args or args[0] not in profiles:
            print(f"usage: header <profile-id>; have: {', '.join(sorted(profiles))}")
            return 2
        text = generate_header(profiles[args[0]])
        if "-o" in args:
            out = args[args.index("-o") + 1]
            with open(out, "w", encoding="utf-8") as fh:
                fh.write(text)
            print(f"wrote {out}")
        else:
            print(text, end="")
        return 0
    print(f"unknown command {cmd!r} (list | validate | header)")
    return 2


if __name__ == "__main__":
    sys.exit(main())
