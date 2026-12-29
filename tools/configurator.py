#!/usr/bin/env python3
"""OpenPET Configurator - a one-file desktop tool for OpenPET devices.

Replaces miniterm + typed serial incantations for setup and
maintenance of an OpenPET pet (ESP32-S3 reference build):

  * Connect tab - serial port picker + monitor (log view + send
    box, mood letters as buttons)
  * Configure tab - configuration form -> the one-shot
    `>config={...}` JSON the v3.1+ firmware already speaks
    (Wi-Fi, relay URL, device id/key)
  * Security tab - generate/upload the approval secret and the
    relay device/agent keys (Marcus, 2026-12-17: secure but
    easy). Generate and Upload are separate buttons; keys live
    in memory only and are NEVER saved to settings or disk
  * Theme Packs tab - streams an SRPK .pack.bin over the port
    (viewer/editor are future work, see ../configurator-design.md)
  * Firmware tab - esptool flashing with the board rules baked in
    (chip esp32s3; app image at 0x10000 keeps provisioning; full
    image at 0x0 behind an explicit "wipes provisioning" toggle;
    DIO/40MHz for merged images; --no-stub for broken esptools),
    the device-name field (boot splash subtitle, firmware
    v3.4.2+), and the plugin checkbox panel (build-time modules
    per ../plugin-system-design.md)
  * storage bar pinned at the bottom of the window, visible on
    every tab - the flash layout from partitions.csv, updating
    live as ROM / pack / plugin selections change, with the
    projected app size and over-budget warnings

Bare-minimum rule (see ../configurator-design.md): ONE real
dependency, pyserial. UI is stdlib tkinter. Flashing shells out to
esptool if one is available; without esptool (or pyserial) the tool
still opens and says so - everything that does not need the missing
piece keeps working.

Run it:  python3 configurator.py
Needs:   pip install pyserial   (and on Linux, the distro's
         python3-tk package for tkinter)

Headless checks:  python3 configurator.py --selftest
"""

import argparse
import hashlib
import hmac
import json
import os
import queue
import secrets
import struct
import subprocess
import sys
import threading
import time
import zlib
from dataclasses import dataclass, field
from pathlib import Path

try:
    import serial
    import serial.tools.list_ports
    HAVE_SERIAL = True
except ImportError:  # pyserial missing: tool still opens, serial panels say so
    serial = None
    HAVE_SERIAL = False

try:
    import websockets  # optional: only the Security tab Test button
    HAVE_WEBSOCKETS = True
except ImportError:
    websockets = None
    HAVE_WEBSOCKETS = False

try:
    import board_profiles  # sibling module: tools/boards/*.json
    HAVE_BOARD_PROFILES = True
except ImportError:
    board_profiles = None
    HAVE_BOARD_PROFILES = False

try:
    import tkinter as tk
    import tkinter.font  # noqa: F401  (for tk.font.Font measuring)
    from tkinter import filedialog, messagebox, ttk
    HAVE_TK = True
except ImportError:
    tk = None
    HAVE_TK = False

# ---------------------------------------------------------------------
# Constants - protocol facts from the firmware (src/main.cpp,
# src/petlink.h, src/themepack.h). Nothing device- or home-specific:
# ids, URLs and paths are form fields, never constants.
# ---------------------------------------------------------------------
BAUD = 115200
CHIP = "esp32s3"
APP_ADDRESS = "0x10000"        # app-only flash: keeps provisioning
FULL_ADDRESS = "0x0"           # merged image: wipes provisioning
FULL_FLASH_MODE = "dio"        # merged images for this board are
FULL_FLASH_FREQ = "40m"        # stamped DIO / 40 MHz
MAX_CONFIG_LINE = 500          # firmware buffers a '>' line in 513 B
MAX_WIFI_NETWORKS = 4          # petlink.h MAX_WIFI_NETWORKS

# Serial mood letters (firmware help text): letter -> display name.
MOODS = [
    ("c", "Content"), ("h", "Happy"), ("t", "Thinking"),
    ("e", "Excited"), ("s", "Smug"), ("w", "Worried"),
    ("g", "Grumpy"), ("z", "Sleepy"),
]

SETTINGS_PATH = Path.home() / ".openpet-configurator.json"
REPO_ROOT = Path(__file__).resolve().parent.parent

# Fixed flash regions that precede any partition table (ESP32 layout).
FIXED_REGIONS = [
    ("bootloader", 0x0000, 0x8000, "fixed"),
    ("partition table", 0x8000, 0x1000, "fixed"),
]

# Canvas colors per segment kind/name: (fill, used-fill).
# Plugin panel (../plugin-system-design.md; recore ruling
# Dec 28, 2026): CORE is always compiled in and shown locked -
# display/moods, buttons, buzzer, PetLink, authorize,
# postcards/text cards, settings, pack push. Everything else is
# a plugin checkbox. Authorize is core (landed v3.4.24), NOT a
# module - the old "Approval token" checkbox is retired.
BASE_FEATURES = [
    "Display + moods",
    "Buttons",
    "Buzzer / audio",
    "PetLink (agent link)",
    "Authorize",
    "Postcards + text cards",
    "Settings",
    "Pack push",
]
# size_est: bytes the plugin adds to the app image.
# included_now: compiled into the current release firmware, so
# the projection anchors on the selected ROM and only charges
# the delta. Battles (plugin #1, extracted v3.5.0) toggles via
# OPENPET_PLUGIN_BATTLES in the firmware build; its size is
# measured from the with/without build delta (see BUILDLOG).
# Alarm is unbuilt; its number is an estimate, labeled as such.
MODULES = [
    {"key": "battles", "label": "Battles", "size_est": 303000,
     "included_now": True,
     "note": "plugin #1 (v3.5.0); measured with/without delta, incl. BLE stack"},
    {"key": "alarm", "label": "Alarm clock", "size_est": 8000,
     "included_now": False, "note": "estimate, not built yet"},
]
# Projection anchor when no ROM file is selected: the current
# release app image size. Update per release; the UI labels it.
DEFAULT_APP_ANCHOR = 1596464   # sera-vice-v3.4.30-st7789-app.bin
DEFAULT_APP_ANCHOR_LABEL = "v3.4.30 release"

SEGMENT_COLORS = {
    "fixed":     ("#8d9db6", "#5f718f"),
    "nvs":       ("#7fb069", "#4e7d3a"),
    "phy":       ("#a3b18a", "#718355"),
    "app":       ("#4d96ff", "#2b5cb8"),
    "themepack": ("#c77dff", "#8e44ad"),
    "gap":       ("#d9d9d9", "#d9d9d9"),
    "other":     ("#e0a458", "#b57a2e"),
}


# ---------------------------------------------------------------------
# Data model - pure functions, no GUI, no serial. Importable and
# testable headlessly (see --selftest at the bottom).
# ---------------------------------------------------------------------
def fmt_bytes(n):
    """Human size the way the project docs quote it (MiB-based)."""
    if n is None:
        return "-"
    if n >= 1024 * 1024:
        return "%.2f MB" % (n / float(1024 * 1024))
    if n >= 1024:
        return "%.1f KB" % (n / float(1024))
    return "%d B" % n


def parse_size(text):
    """Parse an ESP-IDF partition-table size/offset field.

    Accepts hex (0x...), plain integers, and K/M suffixes."""
    t = text.strip()
    if not t:
        raise ValueError("empty size")
    mult = 1
    upper = t.upper()
    if upper.endswith("KB"):
        mult, t = 1024, t[:-2]
    elif upper.endswith("MB"):
        mult, t = 1024 * 1024, t[:-2]
    elif upper.endswith("K"):
        mult, t = 1024, t[:-1]
    elif upper.endswith("M"):
        mult, t = 1024 * 1024, t[:-1]
    return int(t.strip(), 0) * mult


@dataclass
class Partition:
    name: str
    ptype: str
    subtype: str
    offset: int
    size: int


def parse_partitions_csv(path):
    """Parse an ESP-IDF partitions.csv into Partition records."""
    parts = []
    for raw in Path(path).read_text().splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        fields = [f.strip() for f in line.split(",")]
        if len(fields) < 5 or fields[0].lower() == "name":
            continue  # header row or malformed line
        parts.append(Partition(
            name=fields[0], ptype=fields[1], subtype=fields[2],
            offset=parse_size(fields[3]), size=parse_size(fields[4]),
        ))
    parts.sort(key=lambda p: p.offset)
    return parts


@dataclass
class Segment:
    """One span of the storage bar."""
    name: str
    offset: int
    size: int
    kind: str                      # fixed | nvs | phy | app | themepack | gap | other
    used: object = None            # bytes used (clamped to size)
    used_requested: object = None  # bytes asked for, before clamping

    @property
    def end(self):
        return self.offset + self.size

    @property
    def over(self):
        """True when the requested used bytes exceed the segment -
        the over-budget state the bar paints red. Clamping `used`
        for the fill width must never hide this."""
        return (self.used_requested is not None
                and self.used_requested > self.size)


def _segment_kind(part):
    if part.ptype == "app":
        return "app"
    if part.name == "themepack":
        return "themepack"
    if part.subtype == "nvs" or part.name == "nvs":
        return "nvs"
    if part.subtype == "phy" or part.name.startswith("phy"):
        return "phy"
    return "other"


def build_segments(partitions, flash_total, used_by_kind=None):
    """Lay fixed regions + partitions + gaps over [0, flash_total).

    used_by_kind maps a segment kind ('app', 'themepack') to a used
    byte count. Returns contiguous, non-overlapping segments."""
    used_by_kind = used_by_kind or {}
    regions = [(n, o, s, k, None) for (n, o, s, k) in FIXED_REGIONS]
    for p in partitions:
        kind = _segment_kind(p)
        regions.append((p.name, p.offset, p.size, kind,
                        used_by_kind.get(kind)))
    regions.sort(key=lambda r: r[1])

    segments = []
    cursor = 0
    for name, offset, size, kind, used in regions:
        if offset > cursor:
            segments.append(Segment("unallocated", cursor,
                                    offset - cursor, "gap"))
        if offset < cursor:  # overlap in the source table: clamp
            size -= cursor - offset
            offset = cursor
            if size <= 0:
                continue
        used_requested = None
        if used is not None:
            used_requested = int(used)
            used = max(0, min(used_requested, size))
        segments.append(Segment(name, offset, size, kind, used,
                                used_requested))
        cursor = offset + size
    if cursor < flash_total:
        segments.append(Segment("unallocated", cursor,
                                flash_total - cursor, "gap"))
    return segments


def infer_flash_total(partitions):
    """Smallest power-of-two flash size (min 1 MB) covering the table."""
    end = 0
    for _n, o, s, _k in FIXED_REGIONS:
        end = max(end, o + s)
    for p in partitions:
        end = max(end, p.offset + p.size)
    total = 1024 * 1024
    while total < end:
        total *= 2
    return total


# ---------------------------------------------------------------------
# SRPK theme packs - mirrors firmware src/themepack.h exactly, so a
# pack can be validated on the PC before a byte is streamed.
# ---------------------------------------------------------------------
SRPK_BASE_HEADER = 64
SRPK_FRAME_BYTES = 128 * 128 * 2


@dataclass
class PackInfo:
    name: str
    frames: int
    total: int
    header_size: int


def validate_pack(data):
    """Validate SRPK bytes the way the firmware does (header + CRC).

    Raises ValueError with the firmware's failure wording."""
    if len(data) < SRPK_BASE_HEADER:
        raise ValueError("file too small for an SRPK header")
    if data[0:4] != b"SRPK":
        raise ValueError("bad magic - not an SRPK pack")
    version, header_size = struct.unpack_from("<HH", data, 4)
    total, crc_stored = struct.unpack_from("<II", data, 8)
    frames = data[16]
    pixel_format = data[17]
    width, height = struct.unpack_from("<HH", data, 18)
    if version != 1:
        raise ValueError("unsupported SRPK version %d" % version)
    if frames < 8 or frames > 32:
        raise ValueError("bad frame count %d" % frames)
    if pixel_format != 1:
        raise ValueError("bad pixel format %d" % pixel_format)
    if width != 128 or height != 128:
        raise ValueError("bad frame size %dx%d" % (width, height))
    if header_size != SRPK_BASE_HEADER + 4 * frames:
        raise ValueError("bad header size")
    if total != header_size + frames * SRPK_FRAME_BYTES:
        raise ValueError("bad total size")
    if len(data) != total:
        raise ValueError("file is %d bytes, header says %d"
                         % (len(data), total))
    pc_count = data[48]
    pc_first = data[49]
    if pc_count not in (0, 2):
        raise ValueError("bad postcard slot count %d" % pc_count)
    if pc_count and pc_first + pc_count != frames:
        raise ValueError("postcard slots are not the last frames")
    payload = data[header_size:total]
    if pc_count:
        # Firmware CRCs the postcard slot regions as zeros: their
        # contents are runtime data (agent-pushed pictures), not pack
        # data. A freshly built pack has zeros there anyway.
        start = pc_first * SRPK_FRAME_BYTES
        end = start + pc_count * SRPK_FRAME_BYTES
        payload = payload[:start] + bytes(end - start) + payload[end:]
    if (zlib.crc32(payload) & 0xFFFFFFFF) != crc_stored:
        raise ValueError("bad crc")
    name = data[22:48].split(b"\x00")[0].decode("ascii", "replace")
    return PackInfo(name=name, frames=frames, total=total,
                    header_size=header_size)


# ---------------------------------------------------------------------
# Provisioning lines - what the firmware's '>' parser accepts
# (src/petlink.h handleProvisionLine).
# ---------------------------------------------------------------------
def build_config_line(ssid="", password="", relay_url="",
                      device_id="", device_key="", device_name=""):
    """The one-shot >config={...} line (any subset of fields)."""
    doc = {}
    if ssid:
        doc["ssid"] = ssid
        doc["pass"] = password
    if relay_url:
        doc["relay_url"] = relay_url
    if device_id:
        doc["device_id"] = device_id
    if device_key:
        doc["device_key"] = device_key
    if device_name:
        doc["device_name"] = device_name
    if not doc:
        return ""
    return ">config=" + json.dumps(doc, separators=(",", ":"))


def build_wifi_pair_lines(ssid, password):
    """Extra networks go in as a staged wifi_add / wifi_pass pair."""
    return [">wifi_add=" + ssid, ">wifi_pass=" + password]


# Placeholder shown in a Wi-Fi password field after reading the
# PET's saved networks back: firmware reports SSIDs in
# >link_status but never password values. This exact string is
# a sentinel, not a password - wifi_rows_to_send() refuses to
# transmit it, so a read-back can never overwrite a saved
# password with placeholder text.
WIFI_PASS_PLACEHOLDER = "(saved on PET - not shown)"


def parse_wifi_status(text):
    """Saved SSIDs from a >link_status reply, or None if the
    wifi line is not in text yet. Firmware prints:
      [link] wifi networks saved: 2 (HomeNet, Cafe)
      [link] wifi networks saved: 0
    SSIDs containing ", " or ")" will split wrong - the firmware
    format is ambiguous there; read-back is a convenience, the
    fields stay editable."""
    import re
    m = re.search(r"\[link\] wifi networks saved: (\d+)"
                  r"(?: \((.*)\))?\r?$", text, re.MULTILINE)
    if not m:
        return None
    count = int(m.group(1))
    if count == 0:
        return []
    inner = m.group(2) or ""
    ssids = [s for s in inner.split(", ") if s]
    return ssids[:count]


def parse_link_status(text):
    """Parse a full >link_status reply into a dict (only fields
    present). Handles pre-v3.4.24 firmware (no approval_secret
    line). 'complete' is True once the trailing relay line has
    arrived, so callers apply one reply atomically."""
    import re
    out = {}
    ssids = parse_wifi_status(text)
    if ssids is not None:
        out["wifi_ssids"] = ssids
    for key in ("relay_url", "device_id"):
        m = re.search(r"\[link\] %s: (.+?)\r?$" % key,
                      text, re.MULTILINE)
        if m:
            val = m.group(1).strip()
            out[key] = "" if val == "(not set)" else val
    name = parse_device_name_status(text) \
        if "parse_device_name_status" in globals() else None
    if name is not None:
        out["device_name"] = name
    out.update({"key_" + k: v
                for k, v in parse_key_status(text).items()})
    out["complete"] = bool(re.search(
        r"\[link\] relay: .+\r?$", text, re.MULTILINE))
    return out


def serial_payload(text, newline=False):
    """Exact bytes send_text puts on the wire. Provisioning
    ('>') lines are prefixed with a newline: firmware only
    recognises '>' at line start, and mood-letter sends must not
    leave it mid-line. Single-letter commands (mood buttons,
    IMU, help) get a trailing newline: since firmware v3.4.30 a
    command letter only counts alone on its own line (stray
    text like ModemManager AT probes used to fire moods), and
    letter+newline also worked on older firmware, where the
    newline was a no-op (Marcus, 2026-12-22)."""
    if text.startswith(">"):
        return "\n" + text + "\n"
    if len(text) == 1:
        return text + "\n"
    return text + ("\n" if newline else "")


def wifi_rows_to_send(rows, pulled_ssids):
    """Decide which (ssid, password) rows Send configuration may
    transmit. A row whose password is still the read-back
    placeholder is already saved on the PET unchanged, so it is
    skipped (sending it would overwrite the real password).
    Returns (rows_to_send, error_or_None): a placeholder row
    whose SSID was edited is an error - the placeholder belongs
    to the old network, the new one needs a typed password."""
    send = []
    for ssid, password in rows:
        if not ssid:
            continue
        if password == WIFI_PASS_PLACEHOLDER:
            if ssid in (pulled_ssids or []):
                continue    # unchanged, already on the PET
            return [], ("'%s' still has the read-back password "
                        "placeholder - type its real password "
                        "before sending" % ssid)
        send.append((ssid, password))
    return send, None


def config_device_key_display(pending_key, on_pet):
    """What the Configure tab's read-only Device key field shows.
    The Security tab is the single source of truth: a key
    generated there (in memory, not yet uploaded) shows as
    pending; otherwise a placeholder reports what >link_status
    last said about the PET (True/False/None = unknown).
    Returns (field_text, state_label, is_pending)."""
    pending_key = (pending_key or "").strip()
    if pending_key:
        return pending_key, "pending (generated, not uploaded)", True
    if on_pet is True:
        return "******", "set on PET (never shown)", False
    if on_pet is False:
        return "(no device key on PET)", "not set", False
    return "(unknown - use Read from PET / Security tab)", "", False


# ---------------------------------------------------------------------
# Security tab - key generation / provisioning (Marcus, 2026-12-17:
# "secure but easy"). Three secrets, one ceremony:
#   approval_secret - HMAC secret for the authorize primitive
#     (v3.4.24); uploaded to the PET over serial, copied agent-side
#     into PETLINK_APPROVAL_SECRET / a 0600 secret file.
#   device_key - the PET's relay credential; uploaded over serial,
#     and its hash registered on the relay (petlink_provision.py).
#   agent_key - the agent's relay credential; never goes on the
#     PET. Copied into the agent config; hash registered on relay.
# All three are 32 random bytes, hex-encoded (petlink/README.md:
# "32 random bytes each"; authorize-primitive.md generates the
# approval secret the same way). Firmware accepts any non-empty
# string, but generated keys always use this shape.
#
# HARD RULE: keys exist in memory only. Nothing in this section
# (or the Security tab UI) writes a key to settings, disk, or the
# serial log. Closing the configurator forgets them; the PET's
# NVS, the agent config, and the relay's hash store are the only
# homes a key is meant to reach.
# ---------------------------------------------------------------------
KEY_BYTES = 32

KEY_KINDS = {
    "approval_secret": {
        "label": "Approval secret",
        "serial_prefix": ">approval_secret=",
        "where": "Authorize prompts (v3.4.24+). Upload to the PET, "
                 "then copy the same value into the agent's "
                 "PETLINK_APPROVAL_SECRET (or its 0600 secret file).",
        "overwrite": "This replaces the approval secret on the "
                     "device. Your agent will not be able to raise "
                     "authorize prompts until its config holds the "
                     "same new secret.",
    },
    "device_key": {
        "label": "Device key (relay)",
        "serial_prefix": ">device_key=",
        "where": "The PET's relay credential. Upload to the PET, "
                 "then register its hash on the relay with "
                 "petlink_provision.py (it prompts for device_key "
                 "and agent_key, stores only SHA-256 hashes).",
        "overwrite": "This replaces the device key on the device "
                     "and restarts its relay link. The PET will "
                     "not authenticate to the relay until the new "
                     "key's hash is registered there.",
    },
    "agent_key": {
        "label": "Agent key (relay)",
        "serial_prefix": None,   # never uploaded to the PET
        "where": "The agent's relay credential - this one never "
                 "goes on the PET. Copy it into the agent's "
                 "PETLINK_AGENT_KEY (or its 0600 key file), and "
                 "register its hash on the relay with "
                 "petlink_provision.py alongside the device key.",
        "overwrite": None,
    },
}


def generate_key():
    """A fresh 32-byte key, hex-encoded, from the OS CSPRNG."""
    return secrets.token_hex(KEY_BYTES)


def valid_generated_key(value):
    """True for the shape generate_key() produces (64 hex chars).

    Upload accepts only this shape so a truncated paste or a
    half-copied key cannot silently provision a weak/unknown
    secret the agent side does not hold."""
    value = (value or "").strip()
    if len(value) != KEY_BYTES * 2:
        return False
    try:
        int(value, 16)
    except ValueError:
        return False
    return True


def build_key_upload_line(kind, value):
    """Serial line that provisions one key, or "" if not uploadable
    (agent_key) / value is not a well-formed generated key."""
    prefix = KEY_KINDS[kind]["serial_prefix"]
    value = (value or "").strip()
    if not prefix or not valid_generated_key(value):
        return ""
    return prefix + value


def parse_key_status(text):
    """Pull key set/not-set facts out of a >link_status reply.

    Firmware prints (values never shown):
      [link] device_key: set (never shown) | (not set)
      [link] approval_secret: set (never shown) |
             (not set - authorize requests are dropped)
    Returns {kind: True/False} for kinds mentioned in text."""
    import re
    found = {}
    for kind in ("device_key", "approval_secret"):
        m = re.search(r"\[link\] %s: (.+?)\r?$" % kind,
                      text, re.MULTILINE)
        if m:
            found[kind] = not m.group(1).strip().startswith("(not set")
    return found


def approval_mac(secret, canonical):
    """HMAC-SHA256 hex, matching firmware authorize.h / the agent
    tool byte for byte (see petlink/authorize-primitive.md)."""
    return hmac.new(secret.encode(), canonical.encode(),
                    hashlib.sha256).hexdigest()


def build_approval_test_request(secret, timeout_s=30):
    """A signed approval.request for the Security tab Test button:
    'Configurator test - press YES'. Returns the message dict."""
    nonce = secrets.token_hex(16)   # unpredictable, single-use
    prompt = "Configurator test - press YES"
    cls = "configurator"
    timeout_s = max(5, min(300, int(timeout_s)))
    canonical = "approval.request\n%s\n%s\n%s\n%d" % (
        nonce, prompt, cls, timeout_s)
    return {"type": "approval.request", "id": nonce,
            "prompt": prompt, "class": cls,
            "timeout_s": timeout_s,
            "mac": approval_mac(secret, canonical)}


def verify_approval_answer(secret, request_id, answer):
    """Verdict string if answer is the HMAC-valid reply to
    request_id, else None (unsigned/forged answers, including the
    relay's offline notice, are no answer at all)."""
    if not isinstance(answer, dict):
        return None
    if answer.get("type") != "approval.answer" \
            or answer.get("id") != request_id:
        return None
    verdict = answer.get("verdict", "")
    expect = approval_mac(
        secret, "approval.answer\n%s\n%s" % (request_id, verdict))
    if not hmac.compare_digest(expect, answer.get("mac", "")):
        return None
    return verdict


# ---------------------------------------------------------------------
# Local serial authorize test (v3.4.25 firmware; Marcus workflow
# 2026-12-17): generate -> upload (confirmed) -> AUTOMATICALLY
# test locally. The configurator sends a nonce challenge over
# serial, the PET raises a clearly-labelled local prompt (no
# relay), and the verdict returns over serial signed over a
# distinct canonical string. Verifying that MAC against the
# in-memory key proves the device holds the secret just
# uploaded - the user's introduction to the authorize gesture,
# before any relay chain exists.
# ---------------------------------------------------------------------
LOCAL_TEST_TIMEOUT_S = 60       # prompt lifetime on the PET
LOCAL_TEST_ACK_WAIT_S = 4       # prompt-ack wait before old-fw call


def build_local_test_line(nonce):
    return ">approval_test=" + nonce


def build_local_test_cancel_line(nonce):
    return ">approval_test_cancel=" + nonce


def parse_local_test_line(text):
    """Parse one [authorize-test] serial line, else None.

    Firmware (v3.4.25) prints exactly:
      [authorize-test] prompt id=<nonce>
      [authorize-test] answer id=<nonce> verdict=<v> mac=<hex>
      [authorize-test] error id=<nonce> reason=<r> mac=<hex>
      [authorize-test] error reason=bad-nonce   (no id/mac)
    """
    import re
    m = re.search(
        r"\[authorize-test\] (prompt|answer|error)\b(.*)", text)
    if not m:
        return None
    kind, rest = m.group(1), m.group(2)
    out = {"kind": kind}
    for field in ("id", "verdict", "reason", "mac"):
        fm = re.search(r"\b%s=(\S+)" % field, rest)
        if fm:
            out[field] = fm.group(1)
    return out


def local_test_mac(secret, nonce, verdict):
    """Expected MAC for a local-test verdict (domain-separated
    from the relay approval.answer canonical string)."""
    return approval_mac(
        secret,
        "approval.local_test.answer\n%s\n%s" % (nonce, verdict))


def verify_local_test_answer(secret, nonce, parsed):
    """Verdict if parsed is the HMAC-valid local-test answer to
    nonce, else None. A relay approval.answer MAC does NOT
    verify here, and vice versa - that is the point."""
    if not parsed or parsed.get("kind") != "answer":
        return None
    if parsed.get("id") != nonce:
        return None
    verdict = parsed.get("verdict", "")
    expect = local_test_mac(secret, nonce, verdict)
    if not hmac.compare_digest(expect, parsed.get("mac", "")):
        return None
    return verdict


class LocalTestWorkflow:
    """State machine for one local authorize test.

    States: idle -> waiting_ack -> waiting_answer -> done.
    feed_line() consumes one serial line and returns an outcome
    tuple (state, detail) when something changes, else None.
    Outcomes in detail: prompt / approve / deny / timeout /
    cancel / busy / no-secret / bad-nonce / bad-mac /
    old-firmware / ack-timeout / answer-timeout. The secret is
    held only for MAC verification, in memory, for the life of
    the test - same never-save rule as every other key here.
    """

    def __init__(self, secret, nonce=None):
        self.secret = secret
        self.nonce = nonce or secrets.token_hex(16)
        self.state = "idle"
        self.outcome = None

    def start(self):
        self.state = "waiting_ack"
        return build_local_test_line(self.nonce)

    def cancel_line(self):
        return build_local_test_cancel_line(self.nonce)

    def _done(self, outcome):
        self.state = "done"
        self.outcome = outcome
        return (self.state, outcome)

    def feed_line(self, text):
        if self.state in ("idle", "done"):
            return None
        parsed = parse_local_test_line(text)
        if parsed is None:
            # Pre-v3.4.25 firmware answers the unknown command
            # with its valid-commands list - that IS the answer:
            # local test needs newer firmware.
            if "[link] unknown provisioning command" in text:
                return self._done("old-firmware")
            return None
        if parsed.get("id") not in (None, self.nonce):
            return None        # someone else's test; ignore
        if parsed["kind"] == "prompt":
            if self.state == "waiting_ack":
                self.state = "waiting_answer"
                return (self.state, "prompt")
            return None
        if parsed["kind"] == "error":
            reason = parsed.get("reason", "error")
            # Signed errors (busy) must verify before we trust
            # the reason; unsigned structural errors (bad-nonce,
            # no-secret - the device cannot sign without the
            # secret) are reported as-is.
            if parsed.get("mac"):
                expect = local_test_mac(self.secret, self.nonce,
                                        reason)
                if not hmac.compare_digest(expect, parsed["mac"]):
                    return self._done("bad-mac")
            return self._done(reason)
        if parsed["kind"] == "answer":
            verdict = verify_local_test_answer(
                self.secret, self.nonce, parsed)
            if verdict is None:
                return self._done("bad-mac")
            return self._done(verdict)
        return None

    def ack_timed_out(self):
        """No prompt ack in time: almost certainly firmware
        older than v3.4.25 (or the serial link is not the PET)."""
        if self.state == "waiting_ack":
            return self._done("old-firmware")
        return None

    def answer_timed_out(self):
        if self.state == "waiting_answer":
            return self._done("answer-timeout")
        return None


# ---------------------------------------------------------------------
# esptool - found, not bundled. Returns an argv prefix or None.
# ---------------------------------------------------------------------
def find_esptool():
    import shutil
    for candidate in ("esptool", "esptool.py"):
        found = shutil.which(candidate)
        if found:
            return [found]
    try:
        import esptool  # noqa: F401
        return [sys.executable, "-m", "esptool"]
    except ImportError:
        return None


def build_flash_command(esptool_argv, port, image_path, full=False,
                        no_stub=False, baud=460800):
    """esptool argv with the board rules baked in."""
    cmd = list(esptool_argv)
    cmd += ["--chip", CHIP, "--port", str(port), "--baud", str(baud)]
    if no_stub:
        cmd.append("--no-stub")
    cmd.append("write_flash")
    if full:
        # Merged images carry their own bootloader + table; the
        # board's are stamped DIO / 40 MHz.
        cmd += ["--flash_mode", FULL_FLASH_MODE,
                "--flash_freq", FULL_FLASH_FREQ, FULL_ADDRESS]
    else:
        cmd.append(APP_ADDRESS)
    cmd.append(str(image_path))
    return cmd


# ---------------------------------------------------------------------
# ROM image classification - app image vs merged full image.
#
# Flashing a merged full image at the app offset (0x10000) puts a
# bootloader where the app belongs; the on-device bootloader
# rejects it ("Segment 0 ... overlaps bootloader stack / Factory
# app partition is not bootable") and the device boot-loops until
# reflashed correctly. That happened for real on 2026-12-10
# (manual esptool flash, wrong file), so the configurator checks
# the selected file against the flash-mode radio before flashing.
#
# Content sniff (authoritative when conclusive), verified against
# the v3.4.2 release artifacts: a merged image is bootloader at
# 0x0 (0xE9 header), partition table at 0x8000 (magic 0x50AA,
# bytes AA 50), app image at 0x10000 (0xE9 header). A plain app
# image starts with 0xE9 at offset 0 and has no partition table
# at 0x8000. Filename ("-full" / "-app") is the fallback signal.
# ---------------------------------------------------------------------
PARTITION_TABLE_MAGIC = b"\xaa\x50"   # 0x50AA at flash offset 0x8000
IMAGE_MAGIC = 0xE9                    # ESP image header magic


def classify_rom_image(path):
    """Classify a ROM file as "app", "full", or "unknown".

    Returns (kind, source, detail): source is "content",
    "filename", or "none"; detail is a human-readable reason.
    Content wins over filename when it is conclusive."""
    name = Path(path).name.lower()
    try:
        with open(path, "rb") as fh:
            head = fh.read(0x10001)
    except OSError:
        head = b""
    if len(head) > 0x10000 and head[0] == IMAGE_MAGIC \
            and head[0x8000:0x8002] == PARTITION_TABLE_MAGIC \
            and head[0x10000] == IMAGE_MAGIC:
        return ("full", "content",
                "partition table at 0x8000 and app header at "
                "0x10000 - this is a merged full image")
    if head[:1] == bytes([IMAGE_MAGIC]) \
            and head[0x8000:0x8002] != PARTITION_TABLE_MAGIC:
        return ("app", "content",
                "app image header at offset 0, no partition "
                "table at 0x8000 - this is a plain app image")
    if "full" in name and "app" not in name:
        return ("full", "filename",
                "filename says 'full' (content inconclusive)")
    if "app" in name and "full" not in name:
        return ("app", "filename",
                "filename says 'app' (content inconclusive)")
    return ("unknown", "none",
            "neither content nor filename identifies this file")


def flash_mismatch(kind, mode):
    """Consequence text if image kind contradicts flash mode.

    kind/mode are "app" or "full"; returns None when they agree
    or the kind is unknown (unknown is a warn, not a block)."""
    if kind == "full" and mode == "app":
        return ("Flashing a merged full image at the app offset "
                "0x10000 puts a bootloader where the app "
                "belongs. The device will boot-loop "
                "('Factory app partition is not bootable') "
                "until reflashed with the app image.")
    if kind == "app" and mode == "full":
        return ("Flashing a plain app image at 0x0 overwrites "
                "the bootloader and partition table, wipes "
                "provisioning, and the device will not boot "
                "until reflashed correctly.")
    return None


def rom_app_portion_size(path):
    """Bytes the selected ROM occupies in the app partition.

    A merged full image carries bootloader+table in its first
    0x10000, so only the rest lands in the app partition. Uses
    the same classifier as the flash guard so the storage bar
    and the guard always agree."""
    try:
        size = Path(path).stat().st_size
    except OSError:
        return None
    kind, _source, _detail = classify_rom_image(path)
    if kind == "full" and size > 0x10000:
        return size - 0x10000
    return size


# ---------------------------------------------------------------------
# Embedded build manifest (firmware v3.5.1, Dec 28, 2026).
# The app image carries a magic-delimited JSON string in .rodata
# (firmware-s3minipro/src/manifest.h):
#   OPENPET-MANIFEST-BEGIN {json} OPENPET-MANIFEST-END
# It lists ONLY what is included - core features and plugins
# with versions (Marcus's correction: never list excluded
# plugins; a future plugin would make old manifests look
# wrong. Absence means not included). Bins from before v3.5.1
# have no manifest: contents honestly unknown.
# ---------------------------------------------------------------------
MANIFEST_BEGIN = b"OPENPET-MANIFEST-BEGIN "
MANIFEST_END = b" OPENPET-MANIFEST-END"
MANIFEST_MAX_BYTES = 4096   # manifest JSON bound; ours is ~250 B


def extract_manifest(path):
    """Scan a .bin for the embedded manifest; return dict or None.

    None means no (valid) manifest - older build, wrong file,
    or corrupt markers. Never raises on a readable file."""
    try:
        data = Path(path).read_bytes()
    except OSError:
        return None
    start = data.find(MANIFEST_BEGIN)
    if start < 0:
        return None
    start += len(MANIFEST_BEGIN)
    end = data.find(MANIFEST_END, start, start + MANIFEST_MAX_BYTES)
    if end < 0:
        return None
    try:
        doc = json.loads(data[start:end].decode("utf-8"))
    except (ValueError, UnicodeDecodeError):
        return None
    if not isinstance(doc, dict) \
            or doc.get("openpet_manifest") != 1 \
            or not isinstance(doc.get("plugins", []), list):
        return None
    return doc


def format_manifest(manifest):
    """One-line human summary for the flash panel."""
    if manifest is None:
        return ("Contents: no manifest in this bin (pre-v3.5.1 "
                "build?) - included plugins unknown.")
    plugins = manifest.get("plugins") or []
    listed = ", ".join(
        "%s v%s" % (pl.get("id", "?"), pl.get("version", "?"))
        for pl in plugins if isinstance(pl, dict))
    return ("Contents (embedded manifest): firmware v%s, "
            "board %s, panel %s; plugins included: %s. "
            "(Only included plugins are listed; absence = "
            "not in this bin.)"
            % (manifest.get("firmware", "?"),
               manifest.get("board", "?"),
               manifest.get("panel", "?"),
               listed if listed else "none - core only"))


def manifest_sync_plan(manifest, module_keys, profile_ids):
    """What selecting this bin should set in the UI (pure).

    Marcus Dec 29: loading a bin must update the board-profile
    dropdown and plugin checkboxes to match its manifest, not
    just display the manifest. Returns None for a pre-manifest
    bin (leave selections untouched, contents unknown). Else a
    dict: board (profile id to select, or None if the manifest
    board has no profile here), board_missing (that board id,
    for the UI note), plugins {key: bool} for every known
    module, unknown_plugins (manifest ids with no checkbox)."""
    if manifest is None:
        return None
    included = [pl.get("id") for pl in manifest.get("plugins") or []
                if isinstance(pl, dict) and pl.get("id")]
    board = manifest.get("board") or ""
    return {
        "board": board if board in profile_ids else None,
        "board_missing": "" if board in profile_ids else board,
        "plugins": {k: k in included for k in module_keys},
        "unknown_plugins": [i for i in included
                            if i not in module_keys],
    }


def projected_app_size(anchor_size, selected_keys, baseline_keys=None):
    """Estimated app size with the selected modules compiled in.

    The anchor is a real app image (selected ROM, or the current
    release); the projection only charges the delta between the
    selection and what the anchor already includes. That baseline
    is the anchor's manifest plugin set when known (a no-battles
    bin must not have battles subtracted twice), else the modules
    flagged included_now. Estimate, not a compile - the UI says
    so wherever this number appears."""
    if baseline_keys is None:
        baseline_keys = {m["key"] for m in MODULES
                         if m["included_now"]}
    delta = 0
    for mod in MODULES:
        selected = mod["key"] in selected_keys
        included = mod["key"] in baseline_keys
        if selected and not included:
            delta += mod["size_est"]
        elif not selected and included:
            delta -= mod["size_est"]
    return max(0, int(anchor_size) + delta)


def parse_device_name_status(text):
    """Pull the device name out of a >link_status reply chunk.

    Firmware prints: [link] device_name: <name>[ (derived)]
    Returns the name, or None when the chunk has no such line."""
    import re
    m = re.search(r"\[link\] device_name: (.+?)"
                  r"(?: \(derived\))?\r?$", text, re.MULTILINE)
    return m.group(1).strip() if m else None


# ---------------------------------------------------------------------
# Settings - last port and file paths, kept in the user's home dir.
# ---------------------------------------------------------------------
def load_settings():
    try:
        return json.loads(SETTINGS_PATH.read_text())
    except Exception:
        return {}


def save_settings(settings):
    try:
        SETTINGS_PATH.write_text(json.dumps(settings, indent=2))
    except Exception:
        pass  # remembering is a nicety, never a failure


def default_paths():
    """Repo-relative defaults for the file pickers (all editable)."""
    fw_dir = REPO_ROOT / "firmware-s3minipro"
    built = fw_dir / ".pio" / "build" / "s3minipro_st7789" / "firmware.bin"
    return {
        "csv_path": str(fw_dir / "partitions.csv"),
        "firmware_bin": str(built) if built.exists() else "",
        "pack_path": str(REPO_ROOT / "themepacks" / "chibi-sera.pack.bin"),
        "rom_path": str(built) if built.exists() else "",
    }


# ---------------------------------------------------------------------
# Serial ownership - one owner at a time. The monitor holds the port
# for watching/typing; uploads and flashing take it exclusively and
# the monitor reconnects afterwards. (Same discipline as the relay's
# single agent slot, and stated in the UI.)
# ---------------------------------------------------------------------
class SerialManager:
    def __init__(self, event_queue):
        self.events = event_queue       # ('log', text) / ('port', state)
        self._ser = None
        self._reader = None
        self._stop = threading.Event()
        self.port = None
        self.exclusive = False

    # -- discovery ----------------------------------------------------
    @staticmethod
    def list_ports():
        if not HAVE_SERIAL:
            return []
        return [(p.device, p.description or "")
                for p in serial.tools.list_ports.comports()]

    # -- monitor ------------------------------------------------------
    @property
    def is_open(self):
        return self._ser is not None

    def open_monitor(self, port):
        if not HAVE_SERIAL:
            raise RuntimeError("pyserial is not installed")
        self.close()
        self._ser = serial.Serial(port, BAUD, timeout=0.2)
        self.port = port
        self._stop.clear()
        self._reader = threading.Thread(target=self._read_loop,
                                        daemon=True)
        self._reader.start()
        self.events.put(("port", "open"))

    def _read_loop(self):
        ser = self._ser
        while not self._stop.is_set():
            try:
                data = ser.read(512)
            except Exception as exc:
                # A read racing close() is a shutdown, not an error:
                # pyserial drops its fd to None on close, and a blocked
                # read then dies with "'NoneType' object cannot be
                # interpreted as an integer" - alarming and meaningless
                # in the log. Only report errors from a live monitor.
                if not self._stop.is_set():
                    self.events.put(
                        ("log", "\n[serial error: %s]\n" % exc))
                break
            if data:
                self.events.put(
                    ("log", data.decode("utf-8", "replace")))

    def write(self, data):
        if self._ser is None:
            raise RuntimeError("port is not open")
        if isinstance(data, str):
            data = data.encode("utf-8")
        self._ser.write(data)
        self._ser.flush()

    def close(self):
        self._stop.set()
        reader = self._reader
        if (reader is not None
                and reader is not threading.current_thread()):
            # Let the reader exit before the port closes under it
            # (see _read_loop); its read timeout is 0.2 s, so this
            # join is short.
            reader.join(timeout=1.0)
        self._reader = None
        if self._ser is not None:
            try:
                self._ser.close()
            except Exception:
                pass
            self._ser = None
        self.events.put(("port", "closed"))

    # -- exclusive ownership for uploads / flashing -------------------
    def acquire_exclusive(self):
        """Close the monitor (if any) and mark the port taken."""
        was_open = self.is_open
        if was_open:
            self.close()
        self.exclusive = True
        return was_open

    def release_exclusive(self, reopen_port=None):
        self.exclusive = False
        if reopen_port:
            try:
                self.open_monitor(reopen_port)
            except Exception as exc:
                self.events.put(
                    ("log", "\n[monitor reconnect failed: %s]\n" % exc))


# ---------------------------------------------------------------------
# Background workers - they never touch widgets; results come back
# through the event queue.
# ---------------------------------------------------------------------
def pack_upload_worker(events, port, data):
    """Stream SRPK bytes at the device and watch for the verdict.

    The firmware needs no handshake: the SRPK magic in the stream
    starts the upload, and it prints '[pack] receiving N bytes...'
    then 'PACK OK <name>' / 'PACK FAIL <reason>'. Its demand is no
    >5 s silence mid-pack - and, in practice, a sender that does not
    outrun the receiver's small RX ring (see the pacing note in the
    write loop)."""
    total = len(data)
    try:
        ser = serial.Serial(port, BAUD, timeout=0.25)
    except Exception as exc:
        events.put(("pack_done", False, "could not open %s: %s"
                    % (port, exc)))
        return
    verdict = None
    buf = b""
    try:
        written = 0
        # Pace the stream. The firmware drains a small serial RX ring
        # from its main loop, which also draws the display and services
        # Wi-Fi/PetLink; blasting fills the ring during a busy loop
        # pass, the dropped bytes never arrive, and the receiver sits
        # short of the announced total until its 5 s idle timeout -
        # the device reports PACK FAIL timeout for what is really a
        # sender-rate problem (reproduced against a simulated receiver
        # 2026-12-07: full-speed sending lost ~338 KB of the winter
        # pack; 512-byte chunks still lost ~9 KB). 256-byte chunks
        # with a 30 ms pause offer ~8.5 KB/s - a bit under the 115200
        # wire rate, so a big pack takes ~15 s longer than the wire
        # minimum. That is the price of the receiver's buffer never
        # facing more than a few hundred bytes per busy window.
        chunk = 256
        while written < total:
            n = ser.write(data[written:written + chunk])
            if n <= 0:
                raise IOError("serial write stalled")
            written += n
            events.put(("progress", written / float(total)))
            time.sleep(0.030)
            waiting = ser.in_waiting
            if waiting:
                buf += ser.read(waiting)
                if b"PACK FAIL" in buf:
                    break
        # Bytes are in; the flash write takes a couple of seconds.
        deadline = time.time() + 30
        while time.time() < deadline:
            chunk_in = ser.read(512)
            if chunk_in:
                buf += chunk_in
                events.put(("log", chunk_in.decode("utf-8", "replace")))
                if b"PACK OK" in buf or b"PACK FAIL" in buf:
                    break
    except Exception as exc:
        events.put(("pack_done", False, "upload error: %s" % exc))
        try:
            ser.close()
        except Exception:
            pass
        return
    try:
        ser.close()
    except Exception:
        pass
    text = buf.decode("utf-8", "replace")
    for line in text.splitlines():
        if "PACK OK" in line:
            verdict = (True, line.strip())
        elif "PACK FAIL" in line:
            verdict = (False, line.strip())
    if verdict is None:
        verdict = (False, "no verdict from the device "
                          "(transfer timed out?)")
    events.put(("pack_done", verdict[0], verdict[1]))


def flash_worker(events, cmd):
    """Run esptool, streaming its output to the log."""
    events.put(("log", "\n$ " + " ".join(cmd) + "\n"))
    try:
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True,
                                errors="replace")
    except Exception as exc:
        events.put(("flash_done", -1, "could not start esptool: %s"
                    % exc))
        return
    for line in proc.stdout:
        events.put(("log", line))
    code = proc.wait()
    events.put(("flash_done", code, "esptool exited with code %d"
                % code))


# ---------------------------------------------------------------------
# GUI
# ---------------------------------------------------------------------
class ConfiguratorApp:
    def __init__(self, root):
        self.root = root
        root.title("OpenPET Configurator")
        # Fit small VM screens (Marcus, 2026-12-17): cap the
        # window height to the display instead of assuming 980px.
        height = min(980, max(560, root.winfo_screenheight() - 80))
        root.geometry("1000x%d" % height)
        root.minsize(760, 560)

        self.events = queue.Queue()
        self.serial_mgr = SerialManager(self.events)
        self.settings = load_settings()
        defaults = default_paths()
        for key, value in defaults.items():
            self.settings.setdefault(key, value)
        self.busy = False            # an upload/flash owns the port
        self._port_values = []       # device strings behind the combo
        self.segments = []
        self.projected_app = None    # estimated app size w/ plugins
        self._storage_dirty = False
        self._want_link_status = False  # parse next status reply
        self._status_tail = ""
        self._security_test_running = False
        self._local_test = None      # LocalTestWorkflow or None
        self._local_test_popup = None
        self._local_test_serial_tail = ""
        self._local_test_timers = []
        self._device_key_on_pet = None  # True/False from link_status
        self._pulled_ssids = []      # SSIDs last read from the PET
        self.security_sections = {}  # key -> collapsible section

        # Tabs on top, storage bar pinned at the bottom of the
        # window (Marcus, 2026-12-10): the bar is needed on every
        # page - pack size vs themepack partition, firmware/plugins
        # vs app partition - so it never hides behind a tab. It
        # updates live from any tab's selections.
        self.notebook = ttk.Notebook(root)
        self.notebook.pack(fill="both", expand=True, padx=4, pady=4)
        tab_connect = ttk.Frame(self.notebook)
        tab_configure = ttk.Frame(self.notebook)
        tab_security = ttk.Frame(self.notebook)
        tab_packs = ttk.Frame(self.notebook)
        tab_firmware = ttk.Frame(self.notebook)
        self.notebook.add(tab_connect, text="Connect")
        self.notebook.add(tab_configure, text="Configure")
        self.notebook.add(tab_security, text="Security")
        self.notebook.add(tab_packs, text="Theme Packs")
        self.notebook.add(tab_firmware, text="Firmware")
        self.tab_security = tab_security

        self._build_port_panel(tab_connect)
        self._build_monitor_panel(tab_connect)
        self._build_config_panel(tab_configure)
        self._build_security_panel(tab_security)
        self._build_pack_panel(tab_packs)
        self._build_flash_panel(tab_firmware)
        self._build_device_name_panel(tab_firmware)
        self._build_board_panel(tab_firmware)
        self._build_plugin_panel(tab_firmware)
        # Flash panel built first, so its first manifest refresh
        # ran before board/plugin widgets existed; re-run now so
        # a ROM restored from settings syncs them too.
        self._refresh_manifest_label()
        self._build_storage_frame(root)

        # Live storage updates: any selection that changes a size
        # redraws the pinned bar. (The old panel only recomputed
        # on its Reload button, and the ROM/pack pickers wrote to
        # different variables than the storage panel read - so the
        # bar never visibly changed. One source of truth now: the
        # Firmware tab's ROM field and the Theme Packs tab's pack
        # field feed the bar directly.)
        for var in (self.rom_var, self.pack_var, self.csv_var,
                    self.flash_mode):
            var.trace_add("write", lambda *_a: self._queue_storage())
        for var in self.plugin_vars.values():
            var.trace_add("write", lambda *_a: self._queue_storage())

        self.refresh_ports()
        self.refresh_esptool_status()
        self.update_storage()
        self.root.after(60, self._poll_events)
        self.root.after(2000, self._auto_refresh_ports)
        self.root.protocol("WM_DELETE_WINDOW", self._on_close)

    # -----------------------------------------------------------------
    # Panel 1 - port picker
    # -----------------------------------------------------------------
    def _build_port_panel(self, parent):
        frame = ttk.LabelFrame(parent, text="Serial port")
        frame.pack(fill="x", padx=8, pady=(8, 4))
        self.port_var = tk.StringVar()
        self.port_combo = ttk.Combobox(
            frame, textvariable=self.port_var, state="readonly",
            width=52)
        self.port_combo.pack(side="left", padx=6, pady=6)
        ttk.Button(frame, text="Refresh",
                   command=self.refresh_ports).pack(side="left")
        self.connect_btn = ttk.Button(frame, text="Connect",
                                      command=self.toggle_connect)
        self.connect_btn.pack(side="left", padx=6)
        self.port_status = ttk.Label(frame, text="")
        self.port_status.pack(side="left", padx=6)
        if not HAVE_SERIAL:
            self.port_status.config(
                text="pyserial is not installed - serial features "
                     "are disabled (pip install pyserial)")
            self.connect_btn.config(state="disabled")

    def refresh_ports(self):
        ports = SerialManager.list_ports()
        self._port_values = [d for d, _desc in ports]
        labels = ["%s - %s" % (d, desc) if desc else d
                  for d, desc in ports]
        self.port_combo.config(values=labels)
        current = self.port_var.get()
        chosen = None
        last = self.settings.get("port")
        for i, dev in enumerate(self._port_values):
            if labels[i] == current or dev == last:
                chosen = i
                if labels[i] == current:
                    break
        if chosen is not None:
            self.port_combo.current(chosen)
        elif labels:
            self.port_combo.current(0)
        if self.serial_mgr.is_open:
            self.port_status.config(
                text="monitor connected on %s" % self.serial_mgr.port)

    def _auto_refresh_ports(self):
        if not self.serial_mgr.is_open and not self.busy:
            self.refresh_ports()
        self.root.after(2000, self._auto_refresh_ports)

    def selected_port(self):
        idx = self.port_combo.current()
        if 0 <= idx < len(self._port_values):
            return self._port_values[idx]
        return None

    def toggle_connect(self):
        if self.serial_mgr.is_open:
            self.serial_mgr.close()
            return
        port = self.selected_port()
        if not port:
            self._log("\n[no serial port selected]\n")
            return
        try:
            self.serial_mgr.open_monitor(port)
        except Exception as exc:
            self._log("\n[could not open %s: %s]\n" % (port, exc))
            return
        self.settings["port"] = port
        save_settings(self.settings)
        self._log("\n[monitor connected on %s at %d baud]\n"
                  % (port, BAUD))

    # -----------------------------------------------------------------
    # Panel 2 - serial monitor
    # -----------------------------------------------------------------
    def _build_monitor_panel(self, parent):
        frame = ttk.LabelFrame(parent, text="Serial monitor")
        frame.pack(fill="both", expand=True, padx=8, pady=4)
        self.log_text = tk.Text(frame, height=12, wrap="word",
                                state="disabled",
                                font=("TkFixedFont", 10))
        self.log_text.pack(fill="both", expand=True, padx=6, pady=6)

        mood_row = ttk.Frame(frame)
        mood_row.pack(fill="x", padx=6)
        ttk.Label(mood_row, text="Mood:").pack(side="left")
        for letter, name in MOODS:
            ttk.Button(mood_row, text=name, width=8,
                       command=lambda c=letter: self.send_text(c)
                       ).pack(side="left", padx=2)
        ttk.Button(mood_row, text="IMU",
                   command=lambda: self.send_text("i")
                   ).pack(side="left", padx=2)
        ttk.Button(mood_row, text="Help",
                   command=lambda: self.send_text("?")
                   ).pack(side="left", padx=2)
        ttk.Button(mood_row, text="Clear log",
                   command=self.clear_log).pack(side="right")

        send_row = ttk.Frame(frame)
        send_row.pack(fill="x", padx=6, pady=6)
        self.send_var = tk.StringVar()
        entry = ttk.Entry(send_row, textvariable=self.send_var)
        entry.pack(side="left", fill="x", expand=True)
        entry.bind("<Return>", lambda _e: self.send_entry())
        ttk.Button(send_row, text="Send",
                   command=self.send_entry).pack(side="left", padx=6)
        ttk.Label(frame, text="One owner at a time: uploads and "
                              "flashing take the port exclusively; "
                              "the monitor reconnects afterwards."
                  ).pack(anchor="w", padx=6, pady=(0, 4))

    def _log(self, text):
        self.log_text.config(state="normal")
        self.log_text.insert("end", text)
        self.log_text.see("end")
        self.log_text.config(state="disabled")

    def clear_log(self):
        self.log_text.config(state="normal")
        self.log_text.delete("1.0", "end")
        self.log_text.config(state="disabled")

    def send_text(self, text, newline=False):
        if not self.serial_mgr.is_open:
            self._log("\n[not connected - connect the monitor first]\n")
            return
        try:
            self.serial_mgr.write(serial_payload(text, newline))
        except Exception as exc:
            self._log("\n[send failed: %s]\n" % exc)

    def send_entry(self):
        text = self.send_var.get()
        if text:
            self.send_text(text, newline=True)
            self.send_var.set("")

    # -----------------------------------------------------------------
    # Panel 3 - configuration form
    # -----------------------------------------------------------------
    def _build_config_panel(self, parent):
        frame = ttk.LabelFrame(
            parent, text="Configuration (sent as one >config={...} "
                         "line; extra networks as wifi_add/wifi_pass)")
        frame.pack(fill="x", padx=8, pady=4)

        self.wifi_vars = []  # (ssid_var, pass_var) x MAX_WIFI_NETWORKS
        for i in range(MAX_WIFI_NETWORKS):
            row = ttk.Frame(frame)
            row.pack(fill="x", padx=6, pady=2)
            ttk.Label(row, text="Wi-Fi %d SSID:" % (i + 1),
                      width=14).pack(side="left")
            ssid_var = tk.StringVar()
            ttk.Entry(row, textvariable=ssid_var, width=28).pack(
                side="left")
            ttk.Label(row, text="Password:").pack(side="left", padx=4)
            pass_var = tk.StringVar()
            ttk.Entry(row, textvariable=pass_var, width=28,
                      show="*").pack(side="left")
            self.wifi_vars.append((ssid_var, pass_var))

        fields = [("Relay URL:", "relay_url", 52),
                  ("Device ID:", "device_id", 28)]
        self.config_vars = {}
        for label, key, width in fields:
            row = ttk.Frame(frame)
            row.pack(fill="x", padx=6, pady=2)
            ttk.Label(row, text=label, width=14).pack(side="left")
            var = tk.StringVar()
            ttk.Entry(row, textvariable=var, width=width).pack(
                side="left")
            self.config_vars[key] = var

        # Device key is owned by the Security tab (single source
        # of truth, Marcus 2026-12-17): this field is a read-only
        # mirror - pending generated key, or a placeholder for
        # the key already on the PET - plus a jump button. It is
        # never typed here, so the two tabs cannot diverge.
        row = ttk.Frame(frame)
        row.pack(fill="x", padx=6, pady=2)
        ttk.Label(row, text="Device key:", width=14).pack(side="left")
        self.config_device_key_var = tk.StringVar()
        self.config_device_key_entry = ttk.Entry(
            row, textvariable=self.config_device_key_var, width=40,
            state="readonly")
        self.config_device_key_entry.pack(side="left")
        ttk.Button(row, text="Security tab \u25b8",
                   command=self.jump_to_device_key).pack(
                       side="left", padx=4)
        self.config_device_key_state = ttk.Label(row, text="")
        self.config_device_key_state.pack(side="left", padx=4)

        btn_row = ttk.Frame(frame)
        btn_row.pack(fill="x", padx=6, pady=4)
        ttk.Button(btn_row, text="Send configuration",
                   command=self.send_config).pack(side="left")
        ttk.Button(btn_row, text="Read from PET",
                   command=self.read_from_pet).pack(
                       side="left", padx=4)
        ttk.Button(btn_row, text="Reboot",
                   command=lambda: self.send_text(">reboot",
                                                  newline=True)
                   ).pack(side="left")
        ttk.Button(btn_row, text="Forget config",
                   command=self.forget_config).pack(side="left", padx=4)
        self.config_status = ttk.Label(btn_row, text="")
        self.config_status.pack(side="left", padx=8)

    def send_config(self):
        if not self.serial_mgr.is_open:
            self._log("\n[not connected - connect the monitor first]\n")
            return
        rows = [(s.get().strip(), p.get())
                for s, p in self.wifi_vars]
        # Read-back placeholder rows are already saved on the
        # PET; never transmit the placeholder as a password.
        rows, error = wifi_rows_to_send(rows, self._pulled_ssids)
        if error:
            self.config_status.config(text=error)
            return
        first_ssid, first_pass = rows[0] if rows else ("", "")
        # Only a pending (generated, not yet uploaded) device
        # key is sent; a placeholder means the PET already has
        # one and it must not be overwritten with display text.
        pending_key = ""
        if hasattr(self, "key_vars"):
            pending_key = self.key_vars["device_key"].get().strip()
        line = build_config_line(
            ssid=first_ssid, password=first_pass,
            relay_url=self.config_vars["relay_url"].get().strip(),
            device_id=self.config_vars["device_id"].get().strip(),
            device_key=pending_key,
            device_name=self.device_name_var.get().strip()[:24])
        lines = ([line] if line else [])
        for ssid, password in rows[1:]:
            lines += build_wifi_pair_lines(ssid, password)
        if not lines:
            self.config_status.config(text="nothing filled in")
            return
        for one in lines:
            if len(one) > MAX_CONFIG_LINE:
                self.config_status.config(
                    text="line too long (%d chars; the firmware "
                         "buffers %d) - shorten a field"
                         % (len(one), MAX_CONFIG_LINE))
                return
        for one in lines:
            self.send_text(one, newline=True)
            time.sleep(0.15)  # let her save each line before the next
        self.config_status.config(
            text="sent %d line(s) - watch the monitor for [link] "
                 "replies" % len(lines))

    def forget_config(self):
        if not self.serial_mgr.is_open:
            self._log("\n[not connected - connect the monitor first]\n")
            return
        if messagebox.askyesno(
                "Forget config",
                "Send >link_reset? The device forgets ALL saved "
                "Wi-Fi networks, relay URL and device key."):
            self.send_text(">link_reset", newline=True)

    def refresh_config_device_key(self):
        """Mirror Security-tab device key state into Configure."""
        pending = ""
        if hasattr(self, "key_vars"):
            pending = self.key_vars["device_key"].get()
        text, state, is_pending = config_device_key_display(
            pending, self._device_key_on_pet)
        self.config_device_key_var.set(text)
        # Mask a real pending key; placeholders stay readable.
        self.config_device_key_entry.config(
            show="*" if is_pending else "")
        self.config_device_key_state.config(text=state)

    def jump_to_device_key(self):
        """Configure -> Security tab, device section open, focus
        in the device key field (Marcus, 2026-12-17)."""
        self.notebook.select(self.tab_security)
        self.set_security_section_open("device_key", True)
        entry = self.key_entries["device_key"]
        entry.focus_set()
        entry.icursor("end")

    def read_from_pet(self):
        """ONE status read fills everything (Marcus 2026-12-17):
        Wi-Fi SSIDs + password placeholders, relay URL, device
        ID, device name, device-key placeholder, key states."""
        if not self.serial_mgr.is_open:
            self.config_status.config(
                text="not connected - connect the monitor first")
            return
        self._want_link_status = True
        self._status_tail = ""
        self.config_status.config(text="reading from PET...")
        self.send_text(">link_status", newline=True)

    def _apply_link_status(self, st):
        if "wifi_ssids" in st:
            self._apply_wifi_status(st["wifi_ssids"])
        for key in ("relay_url", "device_id"):
            if key in st:
                self.config_vars[key].set(st[key])
        if "device_name" in st:
            self.device_name_var.set(st["device_name"])
            self.settings["device_name"] = st["device_name"]
            save_settings(self.settings)
            self.device_name_status.config(
                text="device reports: %s" % st["device_name"])
        found = {k[4:]: v for k, v in st.items()
                 if k.startswith("key_")}
        if found:
            self._apply_key_status(found)
        self.config_status.config(
            text="read from PET - fields updated "
                 "(secrets stay on the device)")

    def _apply_wifi_status(self, ssids):
        """Fill Wi-Fi rows from read-back SSIDs. Passwords are
        never shown by firmware, so they get the placeholder
        sentinel (never transmitted - see wifi_rows_to_send)."""
        self._pulled_ssids = list(ssids)
        for i, (ssid_var, pass_var) in enumerate(self.wifi_vars):
            if i < len(ssids):
                ssid_var.set(ssids[i])
                pass_var.set(WIFI_PASS_PLACEHOLDER)
            else:
                ssid_var.set("")
                pass_var.set("")
        self.config_status.config(
            text="read %d saved network(s) from PET - passwords "
                 "stay on the device (placeholder = unchanged)"
                 % len(ssids))

    # -----------------------------------------------------------------
    # Panel 3b - Security: key generation / provisioning.
    # Marcus, 2026-12-17: secure but easy. Generate and Upload are
    # separate buttons on purpose - generating never touches the
    # device, and uploading (the destructive act) warns first.
    # Keys live in these StringVars and nowhere else: never in
    # settings, never on disk, never in the serial log. Closing
    # the configurator forgets them.
    # -----------------------------------------------------------------
    def _collapsible_section(self, parent, key, title,
                             open_default=False):
        """A section with a dropdown-arrow header (Marcus,
        2026-12-17: the Security tab was too long for his VM
        screen). Returns the body frame to fill; the header
        button pulls it open / retracts it. Collapse state is
        session-only UI state - nothing is persisted."""
        outer = ttk.Frame(parent)
        outer.pack(fill="x", padx=8, pady=2)
        header = tk.Button(outer, text="", anchor="w",
                           relief="groove")
        header.pack(fill="x")
        body = ttk.Frame(outer, relief="groove", borderwidth=1)
        section = {"title": title, "header": header, "body": body,
                   "open": False}
        self.security_sections[key] = section
        header.config(
            command=lambda k=key: self.set_security_section_open(
                k, not self.security_sections[k]["open"]))
        self.set_security_section_open(key, open_default)
        return body

    def set_security_section_open(self, key, is_open):
        section = self.security_sections[key]
        section["open"] = bool(is_open)
        section["header"].config(
            text="%s %s" % ("\u25bc" if is_open else "\u25b6",
                            section["title"]))
        if is_open:
            section["body"].pack(fill="x", pady=(2, 4))
        else:
            section["body"].pack_forget()

    def _build_security_panel(self, parent):
        # Instructions stay STATIC on screen (Marcus,
        # 2026-12-17): they cover every subsection below, so
        # they are not a dropdown. Only Approval / Device /
        # Agent / Test collapse to fit a small screen.
        intro = ttk.LabelFrame(
            parent, text="Instructions - keys: generate, copy, "
                         "upload (in that order)")
        intro.pack(fill="x", padx=8, pady=(8, 2))
        self.security_intro = intro
        ttk.Label(
            intro, wraplength=920, justify="left",
            text="Generate makes a fresh 32-byte key in memory only "
                 "and does NOT touch the device. Copy it where it "
                 "belongs (agent config / relay provisioning), "
                 "then Upload sends it to the PET over serial. "
                 "Uploading the approval secret then runs a local "
                 "authorize test automatically - confirm on the "
                 "device to prove the new key works. Keys are "
                 "never saved by this tool - no settings file, "
                 "no disk, no log. Close the configurator and "
                 "they are gone, so copy before you close."
            ).pack(anchor="w", padx=6, pady=6)

        self.key_vars = {}
        self.key_entries = {}
        self.key_status = {}
        section_titles = {
            "approval_secret": "Approval secret",
            "device_key": "Device key (relay)",
            "agent_key": "Agent key (relay)",
        }
        for kind in ("approval_secret", "device_key", "agent_key"):
            spec = KEY_KINDS[kind]
            frame = self._collapsible_section(
                parent, kind, section_titles[kind])
            ttk.Label(frame, text=spec["where"], wraplength=920,
                      justify="left").pack(anchor="w", padx=6,
                                           pady=(4, 2))
            row = ttk.Frame(frame)
            row.pack(fill="x", padx=6, pady=4)
            var = tk.StringVar()
            self.key_vars[kind] = var
            if kind == "device_key":
                # Configure tab mirrors this value live.
                var.trace_add(
                    "write",
                    lambda *_a: self.refresh_config_device_key())
            entry = ttk.Entry(row, textvariable=var, width=68,
                              show="*", font=("TkFixedFont", 10))
            entry.pack(side="left", fill="x", expand=True)
            self.key_entries[kind] = entry
            ttk.Button(row, text="Generate",
                       command=lambda k=kind: self.generate_key_ui(k)
                       ).pack(side="left", padx=(6, 2))
            ttk.Button(row, text="Show/Hide",
                       command=lambda k=kind: self.toggle_key_show(k)
                       ).pack(side="left", padx=2)
            ttk.Button(row, text="Copy",
                       command=lambda k=kind: self.copy_key(k)
                       ).pack(side="left", padx=2)
            if spec["serial_prefix"]:
                ttk.Button(row, text="Upload to PET",
                           command=lambda k=kind:
                               self.upload_key(k)
                           ).pack(side="left", padx=(2, 6))
            else:
                ttk.Label(row, text="(no upload - agent side only)"
                          ).pack(side="left", padx=(2, 6))
            status = ttk.Label(frame, text="not generated yet")
            status.pack(anchor="w", padx=6, pady=(0, 4))
            self.key_status[kind] = status

        row = ttk.Frame(parent)
        row.pack(fill="x", padx=8, pady=4)
        ttk.Button(row, text="Check device key status",
                   command=self.check_key_status).pack(side="left")
        ttk.Button(row, text="Clear all keys from memory",
                   command=self.clear_keys).pack(side="left", padx=6)
        ttk.Label(row, text="Status reads back set/not-set only - "
                            "the device never shows key values."
                  ).pack(side="left", padx=6)

        # Test: two different proofs, labelled for what they
        # actually prove (Marcus, 2026-12-17). LOCAL (serial):
        # the provisioning ceremony - prompt on the PET, signed
        # verdict back over serial, no relay. Runs automatically
        # after an approval-secret upload; the button re-runs it.
        # RELAY: end-to-end through the relay, needs the whole
        # chain deployed first. websockets is optional (the
        # configurator's one real dependency stays pyserial).
        frame = self._collapsible_section(
            parent, "test", "Test authorize")
        ttk.Label(
            frame, wraplength=920, justify="left",
            text="Test locally (serial) raises a test prompt on "
                 "the PET over the USB cable and checks the "
                 "signed answer against the approval secret "
                 "above - no relay needed (firmware v3.4.25+). "
                 "It runs automatically after you upload the "
                 "approval secret. Test through relay sends "
                 "'Configurator test - press YES' through the "
                 "relay (Relay URL + Device ID from the "
                 "Configure tab) using the approval secret and "
                 "agent key above; the PET must be online, the "
                 "secret uploaded, and the agent key registered "
                 "on the relay first." + (
                     "" if HAVE_WEBSOCKETS else
                     " The 'websockets' package is not installed, "
                     "so the relay test can only read device key "
                     "status back over serial - install it (pip "
                     "install websockets) or use "
                     "petlink_agent.py approve for that proof.")
            ).pack(anchor="w", padx=6, pady=(4, 2))
        row = ttk.Frame(frame)
        row.pack(fill="x", padx=6, pady=4)
        self.local_test_btn = ttk.Button(
            row, text="Test authorize locally (serial)",
            command=self.start_local_test)
        self.local_test_btn.pack(side="left")
        self.security_test_btn = ttk.Button(
            row, text="Test through relay",
            command=self.start_security_test)
        self.security_test_btn.pack(side="left", padx=6)
        self.security_test_status = ttk.Label(row, text="")
        self.security_test_status.pack(side="left", padx=8)
        self.refresh_config_device_key()

    def generate_key_ui(self, kind):
        # Replacing an in-memory key is also destructive (the old
        # value may already be copied/uploaded) - confirm, and
        # make clear the device is not touched either way.
        if self.key_vars[kind].get().strip() and not messagebox.askyesno(
                "Replace generated key",
                "A %s is already shown. Generating replaces it in "
                "memory only - the device is not touched - but "
                "the old value will be unrecoverable here. Copy "
                "it first if you still need it.\n\nGenerate a "
                "new one?" % KEY_KINDS[kind]["label"]):
            return
        self.key_vars[kind].set(generate_key())
        self.key_status[kind].config(
            text="generated - in memory only, not saved, not "
                 "uploaded. Copy it where it belongs.")
        if kind == "device_key":
            self.refresh_config_device_key()

    def toggle_key_show(self, kind):
        entry = self.key_entries[kind]
        entry.config(show="" if entry.cget("show") else "*")

    def copy_key(self, kind):
        # Clipboard only on explicit user action; nothing here
        # logs or persists the value.
        value = self.key_vars[kind].get().strip()
        if not value:
            self.key_status[kind].config(
                text="nothing to copy - Generate first")
            return
        self.root.clipboard_clear()
        self.root.clipboard_append(value)
        self.key_status[kind].config(
            text="copied to clipboard - paste it into its config "
                 "now; clipboard history may retain it")

    def upload_key(self, kind):
        spec = KEY_KINDS[kind]
        value = self.key_vars[kind].get().strip()
        line = build_key_upload_line(kind, value)
        if not line:
            self.key_status[kind].config(
                text="generate a key first (upload needs the "
                     "64-hex-character generated shape)")
            return
        if not self.serial_mgr.is_open:
            self.key_status[kind].config(
                text="not connected - connect the monitor on the "
                     "Connect tab first")
            return
        if not messagebox.askyesno(
                "Upload %s" % spec["label"],
                spec["overwrite"] + "\n\nUpload now?"):
            return
        # send_text does not log what it sends, and the firmware
        # never echoes key values - the secret stays out of the
        # monitor log.
        self.send_text(line, newline=True)
        if kind == "approval_secret":
            # Marcus workflow: upload (confirmed) AUTOMATICALLY
            # runs the local authorize test - the user's
            # introduction to the gesture, proving the uploaded
            # secret before any relay exists. Status readback
            # happens when the test concludes.
            self.key_status[kind].config(
                text="uploaded - starting local authorize test...")
            self.root.after(600, self.start_local_test)
        else:
            self.key_status[kind].config(
                text="uploaded - reading device status back...")
            self.root.after(600, self.check_key_status)

    # -----------------------------------------------------------------
    # Local serial authorize test: popup + workflow driver.
    # The popup says "Confirm on the device"; Cancel dismisses
    # the prompt on the PET too (signed cancel verdict). A
    # verified approve clears the popup - that signature, made
    # with the key just uploaded, is the whole proof.
    # -----------------------------------------------------------------
    def start_local_test(self):
        if self._local_test is not None:
            return
        secret = self.key_vars["approval_secret"].get().strip()
        if not valid_generated_key(secret):
            self.security_test_status.config(
                text="generate + upload the approval secret first "
                     "- the local test verifies against it")
            self.set_security_section_open("approval_secret", True)
            return
        if not self.serial_mgr.is_open:
            self.security_test_status.config(
                text="not connected - connect the monitor on the "
                     "Connect tab first")
            return
        self.set_security_section_open("test", True)
        self._local_test = LocalTestWorkflow(secret)
        self._local_test_serial_tail = ""
        self._show_local_test_popup()
        self.send_text(self._local_test.start(), newline=True)
        self.security_test_status.config(
            text="local test sent - confirm on the device...")
        self._local_test_timers = [
            self.root.after(
                LOCAL_TEST_ACK_WAIT_S * 1000,
                self._local_test_ack_timeout),
            self.root.after(
                (LOCAL_TEST_TIMEOUT_S + 10) * 1000,
                self._local_test_answer_timeout),
        ]

    def _show_local_test_popup(self):
        popup = tk.Toplevel(self.root)
        popup.title("Test authorize locally")
        popup.transient(self.root)
        popup.resizable(False, False)
        ttk.Label(
            popup, wraplength=360, justify="left",
            text="Confirm on the device.\n\n"
                 "Your PET is showing a test authorize prompt. "
                 "Press YES (right button) on the PET to prove "
                 "the new approval secret works, or NO (left) "
                 "to deny. This window closes by itself when "
                 "the signed answer comes back."
            ).pack(padx=14, pady=(12, 6))
        self._local_test_popup_status = ttk.Label(
            popup, text="waiting for the prompt...")
        self._local_test_popup_status.pack(padx=14, pady=2)
        ttk.Button(popup, text="Cancel",
                   command=self.cancel_local_test
                   ).pack(pady=(6, 12))
        popup.protocol("WM_DELETE_WINDOW", self.cancel_local_test)
        popup.grab_set()
        self._local_test_popup = popup

    def _close_local_test_popup(self):
        for timer in self._local_test_timers:
            self.root.after_cancel(timer)
        self._local_test_timers = []
        if self._local_test_popup is not None:
            try:
                self._local_test_popup.grab_release()
                self._local_test_popup.destroy()
            except tk.TclError:
                pass
            self._local_test_popup = None

    def cancel_local_test(self):
        # Popup Cancel: ask the PET to dismiss its prompt too.
        # The signed cancel verdict concludes the workflow; if
        # it never arrives (old firmware), close anyway shortly.
        if self._local_test is None:
            self._close_local_test_popup()
            return
        self.send_text(self._local_test.cancel_line(),
                       newline=True)
        self._local_test_popup_status.config(
            text="cancelling on the device...")
        self._local_test_timers.append(
            self.root.after(3000, self._local_test_force_close))

    def _local_test_force_close(self):
        if self._local_test is not None:
            self._finish_local_test("cancel")

    def _local_test_ack_timeout(self):
        if self._local_test is None:
            return
        result = self._local_test.ack_timed_out()
        if result:
            self._finish_local_test(result[1])

    def _local_test_answer_timeout(self):
        if self._local_test is None:
            return
        result = self._local_test.answer_timed_out()
        if result:
            self._finish_local_test(result[1])

    def _feed_local_test_serial(self, text):
        """Route incoming serial text into the workflow, line
        by line (chunks may split lines)."""
        if self._local_test is None:
            return
        self._local_test_serial_tail += text
        while "\n" in self._local_test_serial_tail:
            line, self._local_test_serial_tail = \
                self._local_test_serial_tail.split("\n", 1)
            if self._local_test is None:
                return
            result = self._local_test.feed_line(line)
            if not result:
                continue
            state, detail = result
            if detail == "prompt":
                self._local_test_popup_status.config(
                    text="prompt is up - press YES (right) or "
                         "NO (left) on the PET")
            else:
                self._finish_local_test(detail)
                return

    def _finish_local_test(self, outcome):
        self._local_test = None
        self._close_local_test_popup()
        messages = {
            "approve": "local test PASSED - acceptance signed "
                       "with the new key (HMAC verified)",
            "deny": "local test: denied on the device (signed, "
                    "HMAC verified) - the key works, you said no",
            "timeout": "local test: prompt timed out on the "
                       "device (signed) - silence never approves",
            "cancel": "local test cancelled",
            "busy": "local test: device busy (battle or another "
                    "prompt up) - try again in a moment",
            "no-secret": "local test: no approval secret on the "
                         "device - upload it first",
            "bad-nonce": "local test: device rejected the "
                         "challenge nonce",
            "bad-mac": "local test FAILED: answer signature did "
                       "not verify against the key above - the "
                       "device holds a different secret",
            "old-firmware": "local test needs firmware v3.4.25+ "
                            "on the PET - flash it, then upload "
                            "again (the secret upload itself "
                            "still landed)",
            "answer-timeout": "local test: no signed answer "
                              "came back - check the serial "
                              "connection",
        }
        self.security_test_status.config(
            text=messages.get(outcome, "local test: " + outcome))
        if outcome == "approve":
            self.key_status["approval_secret"].config(
                text="uploaded + local test passed (HMAC "
                     "verified) - copy the secret to the agent "
                     "config")
        # Prove set/not-set state after the ceremony either way.
        if self.serial_mgr.is_open:
            self.root.after(400, self.check_key_status)

    def check_key_status(self):
        if not self.serial_mgr.is_open:
            for kind in ("approval_secret", "device_key"):
                self.key_status[kind].config(
                    text="not connected - connect the monitor to "
                         "read device key status")
            return
        self._want_link_status = True
        self._status_tail = ""
        self.send_text(">link_status", newline=True)

    def _apply_key_status(self, found):
        for kind, is_set in found.items():
            self.key_status[kind].config(
                text="device reports: %s" % (
                    "set (never shown)" if is_set else "NOT SET"))
        if "device_key" in found:
            self._device_key_on_pet = found["device_key"]
            self.refresh_config_device_key()

    def clear_keys(self):
        if self._local_test is not None:
            self.cancel_local_test()
        for var in self.key_vars.values():
            var.set("")
        for entry in self.key_entries.values():
            entry.config(show="*")
        for status in self.key_status.values():
            status.config(text="cleared from memory")
        self.security_test_status.config(text="")
        self.refresh_config_device_key()

    def start_security_test(self):
        secret = self.key_vars["approval_secret"].get().strip()
        agent_key = self.key_vars["agent_key"].get().strip()
        relay_url = self.config_vars["relay_url"].get().strip()
        device_id = self.config_vars["device_id"].get().strip()
        if not HAVE_WEBSOCKETS:
            self.security_test_status.config(
                text="websockets not installed - reading device "
                     "key status over serial instead")
            self.check_key_status()
            return
        missing = [name for name, val in (
            ("approval secret", secret), ("agent key", agent_key),
            ("Relay URL (Configure tab)", relay_url),
            ("Device ID (Configure tab)", device_id)) if not val]
        if missing:
            self.security_test_status.config(
                text="missing: " + ", ".join(missing))
            return
        if self._security_test_running:
            return
        self._security_test_running = True
        self.security_test_btn.config(state="disabled")
        self.security_test_status.config(
            text="prompt sent - press Right (YES) on the PET...")
        threading.Thread(
            target=self._security_test_worker,
            args=(relay_url, device_id, agent_key, secret),
            daemon=True).start()

    def _security_test_worker(self, relay_url, device_id,
                              agent_key, secret):
        # Runs off the UI thread; reports via the event queue.
        # Mirrors petlink_agent.py approve: hello with the agent
        # key, signed request, HMAC-verified answer. Keys are
        # arguments in memory only - never logged or saved.
        import asyncio

        async def run():
            request = build_approval_test_request(secret, 30)
            async with websockets.connect(
                    relay_url, max_size=4096,
                    open_timeout=30) as ws:
                await ws.send(json.dumps({
                    "type": "hello", "device": device_id,
                    "key": agent_key}))
                raw = await asyncio.wait_for(ws.recv(), timeout=10)
                reply = json.loads(raw)
                if reply.get("type") != "hello":
                    return "unexpected relay reply: %s" % reply.get(
                        "type", "?")
                await ws.send(json.dumps(request))
                deadline = asyncio.get_event_loop().time() + 40
                while True:
                    remaining = deadline \
                        - asyncio.get_event_loop().time()
                    if remaining <= 0:
                        return "timeout - no answer (treated as deny)"
                    raw = await asyncio.wait_for(
                        ws.recv(), timeout=remaining)
                    try:
                        answer = json.loads(raw)
                    except ValueError:
                        continue
                    verdict = verify_approval_answer(
                        secret, request["id"], answer)
                    if verdict:
                        return "verdict: %s (HMAC verified)" % verdict
                    if answer.get("type") == "approval.answer" \
                            and answer.get("id") == request["id"]:
                        return ("unsigned answer (%s) - not trusted; "
                                "device offline or secret mismatch"
                                % answer.get("verdict", "?"))
                    # heartbeats etc. are not answers; keep waiting

        try:
            result = asyncio.run(run())
        except Exception as exc:  # relay down, wrong key, timeout
            result = "test failed: %s" % exc
        self.events.put(("security_test", result))

    # -----------------------------------------------------------------
    # Panel 4 - theme pack upload
    # -----------------------------------------------------------------
    def _build_pack_panel(self, parent):
        frame = ttk.LabelFrame(parent, text="Theme pack upload (SRPK)")
        frame.pack(fill="x", padx=8, pady=4)
        row = ttk.Frame(frame)
        row.pack(fill="x", padx=6, pady=4)
        self.pack_var = tk.StringVar(
            value=self.settings.get("pack_path", ""))
        ttk.Entry(row, textvariable=self.pack_var).pack(
            side="left", fill="x", expand=True)
        ttk.Button(row, text="Browse...",
                   command=lambda: self._browse(
                       self.pack_var, "pack_path",
                       [("SRPK pack", "*.pack.bin"), ("All files", "*")])
                   ).pack(side="left", padx=4)
        self.pack_btn = ttk.Button(row, text="Upload pack",
                                   command=self.start_pack_upload)
        self.pack_btn.pack(side="left")
        self.pack_progress = ttk.Progressbar(frame, mode="determinate")
        self.pack_progress.pack(fill="x", padx=6, pady=(0, 2))
        self.pack_status = ttk.Label(frame, text="")
        self.pack_status.pack(anchor="w", padx=6, pady=(0, 4))
        ttk.Label(parent, text="Pack viewer/editor are future work "
                               "(see configurator-design.md v2 notes). "
                               "The selected pack's size shows in the "
                               "storage bar below.",
                  wraplength=900).pack(anchor="w", padx=8, pady=4)

    def _browse(self, var, setting_key, filetypes):
        chosen = filedialog.askopenfilename(filetypes=filetypes)
        if chosen:
            var.set(chosen)
            if setting_key:
                self.settings[setting_key] = chosen
                save_settings(self.settings)

    def start_pack_upload(self):
        if self.busy:
            return
        port = self.selected_port() or self.serial_mgr.port
        if not port:
            self.pack_status.config(text="no serial port selected")
            return
        path = self.pack_var.get().strip()
        try:
            data = Path(path).read_bytes()
            info = validate_pack(data)
        except Exception as exc:
            self.pack_status.config(
                text="pack rejected before sending: %s" % exc)
            return
        self.settings["pack_path"] = path
        save_settings(self.settings)
        was_open = self.serial_mgr.acquire_exclusive()
        self.busy = True
        self.pack_btn.config(state="disabled")
        self.pack_progress.config(value=0)
        self.pack_status.config(
            text="streaming '%s' (%s, %d frames) to %s - monitor "
                 "paused" % (info.name, fmt_bytes(info.total),
                             info.frames, port))
        self._log("\n[pack upload: %s, %s - monitor paused]\n"
                  % (info.name, fmt_bytes(info.total)))
        self._resume_port = port if was_open else None
        threading.Thread(target=pack_upload_worker,
                         args=(self.events, port, data),
                         daemon=True).start()

    # -----------------------------------------------------------------
    # Panel 5 - ROM upload (esptool flashing)
    # -----------------------------------------------------------------
    def _build_flash_panel(self, parent):
        frame = ttk.LabelFrame(parent, text="ROM upload (esptool)")
        frame.pack(fill="x", padx=8, pady=4)
        row = ttk.Frame(frame)
        row.pack(fill="x", padx=6, pady=4)
        self.rom_var = tk.StringVar(
            value=self.settings.get("rom_path", ""))
        ttk.Entry(row, textvariable=self.rom_var).pack(
            side="left", fill="x", expand=True)
        ttk.Button(row, text="Browse...",
                   command=lambda: self._browse(
                       self.rom_var, "rom_path",
                       [("Firmware image", "*.bin"), ("All files", "*")])
                   ).pack(side="left", padx=4)

        opt = ttk.Frame(frame)
        opt.pack(fill="x", padx=6, pady=2)
        self.flash_mode = tk.StringVar(value="app")
        ttk.Radiobutton(
            opt, text="App image at 0x10000 (keeps provisioning)",
            variable=self.flash_mode, value="app",
            command=self._flash_mode_changed).pack(side="left")
        ttk.Radiobutton(
            opt, text="Full image at 0x0", variable=self.flash_mode,
            value="full",
            command=self._flash_mode_changed).pack(side="left",
                                                   padx=8)
        self.wipe_var = tk.BooleanVar(value=False)
        self.wipe_check = ttk.Checkbutton(
            opt, text="I understand: a full image wipes provisioning",
            variable=self.wipe_var, state="disabled",
            command=self._flash_mode_changed)
        self.wipe_check.pack(side="left")
        self.no_stub_var = tk.BooleanVar(value=False)
        ttk.Checkbutton(
            opt, text="--no-stub (for broken distro esptool builds)",
            variable=self.no_stub_var).pack(side="left", padx=8)

        # Embedded-manifest readout (v3.5.1): what plugins this
        # exact bin includes, read from the file itself. Since
        # Dec 29 selecting a bin also syncs the board dropdown
        # and plugin checkboxes below to the manifest.
        self.manifest_label = ttk.Label(frame, text="", wraplength=900)
        self.manifest_label.pack(anchor="w", padx=6, pady=(2, 0))
        self.rom_var.trace_add(
            "write", lambda *_a: self._refresh_manifest_label())
        self._refresh_manifest_label()

        btn = ttk.Frame(frame)
        btn.pack(fill="x", padx=6, pady=4)
        self.flash_btn = ttk.Button(btn, text="Flash",
                                    command=self.start_flash)
        self.flash_btn.pack(side="left")
        self.esptool_status = ttk.Label(btn, text="")
        self.esptool_status.pack(side="left", padx=8)
        self.flash_status = ttk.Label(frame, text="")
        self.flash_status.pack(anchor="w", padx=6, pady=(0, 4))

    # -----------------------------------------------------------------
    # Firmware tab - device name (boot splash subtitle, v3.4.2+)
    # -----------------------------------------------------------------
    def _build_device_name_panel(self, parent):
        frame = ttk.LabelFrame(
            parent, text="Device name (boot splash subtitle)")
        frame.pack(fill="x", padx=8, pady=4)
        row = ttk.Frame(frame)
        row.pack(fill="x", padx=6, pady=4)
        ttk.Label(row, text="Name:", width=14).pack(side="left")
        self.device_name_var = tk.StringVar(
            value=self.settings.get("device_name", ""))
        ttk.Entry(row, textvariable=self.device_name_var,
                  width=28).pack(side="left")
        ttk.Button(row, text="Send to device",
                   command=self.send_device_name).pack(
                       side="left", padx=4)
        ttk.Button(row, text="Read from device",
                   command=self.read_device_name).pack(side="left")
        self.device_name_status = ttk.Label(row, text="")
        self.device_name_status.pack(side="left", padx=8)
        ttk.Label(frame, text="Shown under \"OpenPET\" on the boot "
                              "splash. Empty = derived from the "
                              "device ID. Also sent with the "
                              "Configure tab's config line when "
                              "filled in.",
                  wraplength=900).pack(anchor="w", padx=6, pady=(0, 4))

    def send_device_name(self):
        if not self.serial_mgr.is_open:
            self._log("\n[not connected - connect the monitor "
                      "first]\n")
            return
        name = self.device_name_var.get().strip()[:24]
        self.settings["device_name"] = name
        save_settings(self.settings)
        self.send_text(">device_name=" + name, newline=True)
        self.device_name_status.config(
            text="sent - takes effect on next boot")

    def read_device_name(self):
        if not self.serial_mgr.is_open:
            self._log("\n[not connected - connect the monitor "
                      "first]\n")
            return
        self._want_link_status = True
        self._status_tail = ""
        self.send_text(">link_status", newline=True)
        self.device_name_status.config(text="asking the device...")

    # -----------------------------------------------------------------
    # Firmware tab - board profile dropdown (tools/boards/*.json)
    # -----------------------------------------------------------------
    def _build_board_panel(self, parent):
        frame = ttk.LabelFrame(parent, text="Board profile")
        frame.pack(fill="x", padx=8, pady=4)
        self.board_profiles = {}
        if HAVE_BOARD_PROFILES:
            try:
                self.board_profiles = board_profiles.load_profiles()
            except Exception as exc:
                ttk.Label(frame, text="board profiles failed to "
                          "load: %s" % exc,
                          foreground="#b00020").pack(
                              anchor="w", padx=6, pady=4)
        if not self.board_profiles:
            ttk.Label(frame, text="No board profiles found "
                      "(tools/boards/*.json).").pack(
                          anchor="w", padx=6, pady=4)
            self.board_var = tk.StringVar(value="")
            return
        # Reference board first, then alphabetical by name.
        ids = sorted(self.board_profiles,
                     key=lambda i: (
                         self.board_profiles[i].get("status")
                         != "reference",
                         self.board_profiles[i].get("name", i)))
        saved = self.settings.get("board_profile", "")
        self.board_var = tk.StringVar(
            value=saved if saved in self.board_profiles else ids[0])
        row = ttk.Frame(frame)
        row.pack(fill="x", padx=6, pady=(4, 0))
        ttk.Label(row, text="Board:").pack(side="left")
        combo = ttk.Combobox(
            row, textvariable=self.board_var, state="readonly",
            values=ids, width=34)
        combo.pack(side="left", padx=4)
        combo.bind("<<ComboboxSelected>>",
                   lambda _e: self._board_changed())
        self.board_summary = ttk.Label(frame, wraplength=900)
        self.board_summary.pack(anchor="w", padx=6, pady=4)
        self._board_changed()

    def _board_changed(self):
        profile = self.board_profiles.get(self.board_var.get())
        if not profile:
            return
        self.settings["board_profile"] = self.board_var.get()
        save_settings(self.settings)
        chip = profile.get("chip", {})
        disp = profile.get("display", {})
        buttons = profile.get("buttons", {})
        piezo = profile.get("piezo", {})
        todos = board_profiles.collect_todos(profile) \
            if HAVE_BOARD_PROFILES else []
        self.board_summary.config(text=(
            "%s [%s] - %s, %s MB flash / %s MB PSRAM, "
            "%sx%s display (%s), %s buttons (%s), piezo %s. "
            "%d unknown field(s) still to probe. Selection is "
            "recorded for the future compile tab; it does not "
            "change flashing or compile a ROM yet."
            % (profile.get("name", "?"),
               profile.get("status", "?"),
               chip.get("variant", "?"), chip.get("flash_mb", "?"),
               chip.get("psram_mb", "?"),
               disp.get("width", "?"), disp.get("height", "?"),
               ", ".join(disp.get("drivers", [])) or "?",
               buttons.get("count", "?"), buttons.get("ux", "?"),
               "onboard" if piezo.get("onboard") else "add-on",
               len(todos))))

    # -----------------------------------------------------------------
    # Firmware tab - plugin checkboxes (build-time modules)
    # -----------------------------------------------------------------
    def _build_plugin_panel(self, parent):
        frame = ttk.LabelFrame(
            parent, text="Plugins (build-time modules)")
        frame.pack(fill="x", padx=8, pady=4)
        saved = self.settings.get("plugins", {})
        self.plugin_vars = {}
        ttk.Label(frame, text="Base ROM (always included):",
                  font=("TkDefaultFont", 9, "bold")).pack(
                      anchor="w", padx=6, pady=(4, 0))
        base_row = ttk.Frame(frame)
        base_row.pack(fill="x", padx=6)
        for i, name in enumerate(BASE_FEATURES):
            # A checkmark label, not a disabled checkbutton: some
            # themes render disabled checkbuttons with no visible
            # check, which reads as "off" - the opposite of locked-on.
            ttk.Label(base_row, text="\u2713 " + name,
                      foreground="#444444").grid(
                          row=i // 3, column=i % 3,
                          sticky="w", padx=4)
        ttk.Label(frame, text="Modules:",
                  font=("TkDefaultFont", 9, "bold")).pack(
                      anchor="w", padx=6, pady=(6, 0))
        for mod in MODULES:
            var = tk.BooleanVar(
                value=saved.get(mod["key"], mod["included_now"]))
            self.plugin_vars[mod["key"]] = var
            row = ttk.Frame(frame)
            row.pack(fill="x", padx=6)
            ttk.Checkbutton(
                row, text="%s  (~%s)" % (mod["label"],
                                         fmt_bytes(mod["size_est"])),
                variable=var).pack(side="left")
            ttk.Label(row, text=mod["note"]
                      + ("; in current firmware"
                         if mod["included_now"] else ""),
                      foreground="#555555").pack(side="left", padx=4)
        # Honesty label: projection only, no compile yet. Never
        # imply the flashed ROM reflects these checkboxes.
        ttk.Label(frame, text="Projected size in the storage bar "
                              "below is an estimate. Selecting "
                              "plugins does not yet compile a "
                              "custom ROM - the ROM builder compile "
                              "step (driving OPENPET_PLUGIN_* "
                              "defines) is coming; flashing writes "
                              "the file selected above, unchanged.",
                  wraplength=900).pack(anchor="w", padx=6, pady=4)

    def selected_plugins(self):
        return {k for k, v in self.plugin_vars.items() if v.get()}

    def _refresh_manifest_label(self):
        path = self.rom_var.get().strip()
        if not path or not Path(path).exists():
            self.manifest_label.config(
                text="Contents: select a .bin to see its "
                     "embedded plugin manifest.")
            return
        manifest = extract_manifest(path)
        text = format_manifest(manifest)
        # Marcus Dec 29: selecting a bin also syncs the board
        # dropdown + plugin checkboxes to its manifest, so the
        # panel describes the file in hand (and a future compile
        # starts from it). Pre-manifest bins leave selections
        # untouched. Panels build after the flash panel, so the
        # first call may precede them; __init__ re-runs this
        # once they exist.
        plan = manifest_sync_plan(
            manifest,
            list(getattr(self, "plugin_vars", {}) or
                 [m["key"] for m in MODULES]),
            getattr(self, "board_profiles", {}) or {})
        if plan is not None:
            if plan["board"] and hasattr(self, "board_var"):
                if self.board_var.get() != plan["board"]:
                    self.board_var.set(plan["board"])
                    self._board_changed()
            elif plan["board_missing"]:
                text += (" No board profile for '%s' here - "
                         "dropdown left as-is."
                         % plan["board_missing"])
            for key, var in getattr(self, "plugin_vars",
                                    {}).items():
                if var.get() != plan["plugins"][key]:
                    var.set(plan["plugins"][key])
            if plan["unknown_plugins"]:
                text += (" No checkbox for plugin(s): %s."
                         % ", ".join(plan["unknown_plugins"]))
            text += (" Board + plugin selections above now match"
                     " this bin.")
        self.manifest_label.config(text=text)

    def _flash_mode_changed(self):
        full = self.flash_mode.get() == "full"
        self.wipe_check.config(state="normal" if full else "disabled")
        if not full:
            self.wipe_var.set(False)

    def refresh_esptool_status(self):
        argv = find_esptool()
        if argv:
            self.esptool_status.config(
                text="esptool: %s" % " ".join(argv))
        else:
            self.esptool_status.config(
                text="esptool not found - flashing unavailable; "
                     "monitor, config and pack upload still work")
        return argv

    def start_flash(self):
        if self.busy:
            return
        argv = self.refresh_esptool_status()
        if not argv:
            self.flash_status.config(text="esptool not found")
            return
        port = self.selected_port() or self.serial_mgr.port
        if not port:
            self.flash_status.config(text="no serial port selected")
            return
        path = self.rom_var.get().strip()
        if not Path(path).exists():
            self.flash_status.config(text="no such file: %s" % path)
            return
        # Full-vs-app mismatch guard (2026-12-10 boot loop):
        # never flash a file whose kind contradicts the mode.
        kind, source, detail = classify_rom_image(path)
        mode = self.flash_mode.get()
        consequence = flash_mismatch(kind, mode)
        if consequence:
            switch = messagebox.askyesno(
                "Image / mode mismatch - flash blocked",
                "%s\n\nSelected file appears to be a %s image "
                "(%s: %s), but the flash mode is '%s'.\n\n%s\n\n"
                "Switch the mode to '%s' to match the file and "
                "continue? (No = cancel, nothing is flashed.)"
                % (path, kind, source, detail,
                   "Full image at 0x0" if mode == "full"
                   else "App image at 0x10000",
                   consequence,
                   "Full image at 0x0" if kind == "full"
                   else "App image at 0x10000"))
            if not switch:
                self.flash_status.config(
                    text="flash blocked: %s image selected but "
                         "%s mode is ticked" % (kind, mode))
                return
            self.flash_mode.set(kind)
            self._flash_mode_changed()
            self.update_storage()
        elif kind == "unknown":
            if not messagebox.askokcancel(
                    "Unidentified image",
                    "%s\n\nThis file could not be identified as "
                    "an app image or a merged full image (%s). "
                    "It will be flashed as '%s'.\n\n"
                    "Flashing the wrong kind at the wrong "
                    "offset boot-loops the device until "
                    "reflashed. Proceed anyway?"
                    % (path, detail,
                       "Full image at 0x0" if mode == "full"
                       else "App image at 0x10000")):
                self.flash_status.config(
                    text="flash cancelled: unidentified image")
                return
        full = self.flash_mode.get() == "full"
        if full and not self.wipe_var.get():
            self.flash_status.config(
                text="tick the 'wipes provisioning' box first")
            return
        if full and not messagebox.askyesno(
                "Flash full image",
                "Flash %s at 0x0? This overwrites the whole flash "
                "and wipes provisioning (Wi-Fi / relay config will "
                "need re-sending)." % path):
            return
        self.settings["rom_path"] = path
        save_settings(self.settings)
        cmd = build_flash_command(argv, port, path, full=full,
                                  no_stub=self.no_stub_var.get())
        was_open = self.serial_mgr.acquire_exclusive()
        self.busy = True
        self.flash_btn.config(state="disabled")
        self.flash_status.config(
            text="flashing %s - monitor paused"
                 % ("full image at 0x0" if full
                    else "app image at 0x10000"))
        self._resume_port = port if was_open else None
        threading.Thread(target=flash_worker, args=(self.events, cmd),
                         daemon=True).start()

    # -----------------------------------------------------------------
    # Storage bar - pinned at the bottom of the window, visible on
    # every tab (Marcus, 2026-12-10). Live-updates from the ROM
    # selection (Firmware tab), pack selection (Theme Packs tab)
    # and plugin checkboxes (Firmware tab).
    # -----------------------------------------------------------------
    def _build_storage_frame(self, parent):
        frame = ttk.LabelFrame(
            parent, text="Storage - flash layout (live)")
        frame.pack(fill="x", side="bottom", padx=8, pady=(0, 8))

        ctl = ttk.Frame(frame)
        ctl.pack(fill="x", padx=6, pady=4)
        ttk.Label(ctl, text="Table:").pack(side="left")
        self.csv_var = tk.StringVar(
            value=self.settings.get("csv_path", ""))
        ttk.Entry(ctl, textvariable=self.csv_var, width=44).pack(
            side="left", padx=4)
        ttk.Button(ctl, text="Browse...",
                   command=lambda: self._browse(
                       self.csv_var, "csv_path",
                       [("Partition table", "*.csv"),
                        ("All files", "*")])
                   ).pack(side="left")
        ttk.Label(ctl, text="Flash size:").pack(side="left", padx=8)
        self.flash_sizes = {"2 MB": 2 * 1024 * 1024,
                            "4 MB": 4 * 1024 * 1024,
                            "8 MB": 8 * 1024 * 1024,
                            "16 MB": 16 * 1024 * 1024,
                            "32 MB": 32 * 1024 * 1024}
        self.flash_size_var = tk.StringVar(
            value=self.settings.get("flash_size_label", "4 MB"))
        size_combo = ttk.Combobox(
            ctl, textvariable=self.flash_size_var, state="readonly",
            width=7, values=list(self.flash_sizes))
        size_combo.pack(side="left")
        size_combo.bind("<<ComboboxSelected>>",
                        lambda _e: self.update_storage())
        ttk.Button(ctl, text="Reload",
                   command=self.update_storage).pack(
                       side="left", padx=8)

        self.storage_canvas = tk.Canvas(frame, height=112,
                                        highlightthickness=0)
        self.storage_canvas.pack(fill="x", padx=6, pady=2)
        self.storage_canvas.bind("<Configure>",
                                 lambda _e: self.draw_storage())
        self.storage_summary = ttk.Label(
            frame, text="", font=("TkDefaultFont", 9, "bold"),
            wraplength=960)
        self.storage_summary.pack(anchor="w", padx=6)
        self.storage_legend = tk.Text(frame, height=8, wrap="none",
                                      state="disabled",
                                      font=("TkFixedFont", 9))
        self.storage_legend.pack(fill="x", padx=6, pady=(2, 6))

    def _queue_storage(self):
        """Coalesce bursts of trace callbacks into one redraw."""
        if not self._storage_dirty:
            self._storage_dirty = True
            self.root.after_idle(self._run_queued_storage)

    def _run_queued_storage(self):
        self._storage_dirty = False
        self.update_storage()

    def _selected_file_size(self, var):
        path = var.get().strip()
        if path and Path(path).exists():
            return Path(path).stat().st_size
        return None

    def update_storage(self):
        csv_path = self.csv_var.get().strip()
        self.settings["csv_path"] = csv_path
        self.settings["flash_size_label"] = self.flash_size_var.get()
        self.settings["plugins"] = {
            k: bool(v.get()) for k, v in self.plugin_vars.items()}
        save_settings(self.settings)
        try:
            partitions = parse_partitions_csv(csv_path)
        except Exception as exc:
            self.segments = []
            self.projected_app = None
            self.storage_summary.config(
                text="could not read %s: %s" % (csv_path, exc),
                foreground="#b00020")
            self._set_legend("")
            self.draw_storage()
            return

        # App used = the ROM selected on the Firmware tab. A
        # merged full image carries bootloader+table in its
        # first 0x10000, so its app portion is the rest - decided
        # by the same classifier as the flash guard, not by the
        # mode radio, so bar and guard always agree.
        rom_path = self.rom_var.get().strip()
        app_used = rom_app_portion_size(rom_path) \
            if rom_path else None
        anchor = app_used if app_used is not None \
            else DEFAULT_APP_ANCHOR
        # Projection baseline = what the anchor already includes:
        # the selected bin's manifest plugin set when it has one
        # (checkboxes were synced to it, so projection starts at
        # the real size), else the included_now default.
        baseline = None
        if rom_path and Path(rom_path).exists():
            manifest = extract_manifest(rom_path)
            if manifest is not None:
                baseline = {pl.get("id")
                            for pl in manifest.get("plugins") or []
                            if isinstance(pl, dict)}
        self.projected_app = projected_app_size(
            anchor, self.selected_plugins(), baseline)
        pack_used = self._selected_file_size(self.pack_var)

        used = {}
        if app_used is not None:
            used["app"] = app_used
        if pack_used is not None:
            used["themepack"] = pack_used
        total = self.flash_sizes.get(self.flash_size_var.get(),
                                     4 * 1024 * 1024)
        self.segments = build_segments(partitions, total, used)

        by_kind = {s.kind: s for s in self.segments}
        app_seg = by_kind.get("app")
        pack_seg = by_kind.get("themepack")
        parts = []
        warn = False
        if app_seg is not None:
            if app_used is not None:
                parts.append(
                    "App: %s selected of %s (%s free)"
                    % (fmt_bytes(app_used), fmt_bytes(app_seg.size),
                       fmt_bytes(app_seg.size - app_used)))
            else:
                parts.append("App: no ROM selected (anchor %s, %s)"
                             % (fmt_bytes(DEFAULT_APP_ANCHOR),
                                DEFAULT_APP_ANCHOR_LABEL))
            headroom = app_seg.size - self.projected_app
            parts.append(
                "Projected with plugins: %s estimated (%s %s)"
                % (fmt_bytes(self.projected_app),
                   fmt_bytes(abs(headroom)),
                   "headroom" if headroom >= 0 else "OVER BUDGET"))
            if headroom < 0 or app_seg.over:
                warn = True
        if pack_seg is not None:
            if pack_used is not None:
                parts.append(
                    "Pack: %s of %s (%s free)"
                    % (fmt_bytes(pack_used),
                       fmt_bytes(pack_seg.size),
                       fmt_bytes(pack_seg.size - pack_used)))
                if pack_seg.over:
                    parts.append("PACK OVER BUDGET")
                    warn = True
            else:
                parts.append("Pack: none selected")
        self.storage_summary.config(
            text="  ·  ".join(parts),
            foreground="#b00020" if warn else "")

        lines = []
        for seg in self.segments:
            line = "%-16s 0x%06X  %8s total" % (
                seg.name, seg.offset, fmt_bytes(seg.size))
            if seg.used_requested is not None:
                line += ", %s used, %s free" % (
                    fmt_bytes(seg.used_requested),
                    fmt_bytes(seg.size - seg.used_requested))
                if seg.over:
                    line += "  <-- OVER"
            lines.append(line)
        self._set_legend("\n".join(lines))
        self.draw_storage()

    def _set_legend(self, text):
        self.storage_legend.config(state="normal")
        self.storage_legend.delete("1.0", "end")
        self.storage_legend.insert("end", text)
        self.storage_legend.config(state="disabled")

    def draw_storage(self):
        canvas = self.storage_canvas
        canvas.delete("all")
        width = canvas.winfo_width()
        if width < 60 or not self.segments:
            return
        total = sum(s.size for s in self.segments)
        margin = 8
        avail = width - 2 * margin
        bar_y0, bar_h = 40, 40
        small_font = tk.font.Font(family="TkDefaultFont", size=8)
        offset_font = tk.font.Font(family="TkDefaultFont", size=7)

        # Total label, far right above the bar.
        canvas.create_text(width - margin, 4, anchor="ne",
                           text="Total %s" % fmt_bytes(total),
                           font=("TkDefaultFont", 10, "bold"))

        # Proportional widths with a minimum for tiny regions; the
        # big regions give up the borrowed pixels proportionally.
        min_w = 9.0
        raw = [avail * s.size / float(total) for s in self.segments]
        fixed = sum(min_w - r for r in raw if r < min_w)
        big_total = sum(r for r in raw if r >= min_w)
        widths = []
        for r in raw:
            if r < min_w:
                widths.append(min_w)
            else:
                widths.append(r - fixed * (r / big_total
                                            if big_total else 0))

        # Draw the segments themselves, collecting the tiny ones
        # for the label pass below.
        small = []  # (center_x, text)
        x = float(margin)
        last_offset_right = -1.0
        for seg, w in zip(self.segments, widths):
            fill, used_fill = SEGMENT_COLORS.get(
                seg.kind, SEGMENT_COLORS["other"])
            if seg.over:
                used_fill = "#c62828"
            canvas.create_rectangle(x, bar_y0, x + w, bar_y0 + bar_h,
                                    fill=fill, outline="#444444")
            if seg.used:
                uw = w * seg.used / float(seg.size)
                canvas.create_rectangle(x, bar_y0, x + uw,
                                        bar_y0 + bar_h,
                                        fill=used_fill, outline="")
            # Projected app size (plugins) as an overlay: a hatched
            # extension past the selected ROM, or a marker line
            # when the projection is smaller. Red past the edge.
            if seg.kind == "app" and self.projected_app:
                pw = w * self.projected_app / float(seg.size)
                if pw > (w * (seg.used or 0) / float(seg.size)):
                    over = self.projected_app > seg.size
                    canvas.create_rectangle(
                        x + w * (seg.used or 0) / float(seg.size),
                        bar_y0, x + min(pw, w), bar_y0 + bar_h,
                        fill="#c62828" if over else "#90caf9",
                        outline="", stipple="gray50")
                canvas.create_line(x + min(pw, w), bar_y0 - 3,
                                   x + min(pw, w), bar_y0 + bar_h + 3,
                                   fill="#c62828"
                                   if self.projected_app > seg.size
                                   else "#1565c0", width=2)
                canvas.create_text(
                    x + min(pw, w), bar_y0 + bar_h + 20,
                    text="projected %s" % fmt_bytes(
                        self.projected_app),
                    font=offset_font, fill="#1565c0")
            if w >= 74:
                canvas.create_text(
                    x + w / 2, bar_y0 + 13, text=seg.name,
                    font=("TkDefaultFont", 9, "bold"), fill="#111111")
                sub = fmt_bytes(seg.size)
                if seg.used_requested is not None:
                    sub += " · %s used" % fmt_bytes(seg.used_requested)
                canvas.create_text(x + w / 2, bar_y0 + 28, text=sub,
                                   font=("TkDefaultFont", 8),
                                   fill="#111111")
            else:
                small.append((x + w / 2,
                              "%s (%s)" % (seg.name,
                                           fmt_bytes(seg.size))))
            off_text = "0x%X" % seg.offset
            if x >= last_offset_right + 4:
                canvas.create_text(x, bar_y0 + bar_h + 4, anchor="nw",
                                   text=off_text, font=offset_font,
                                   fill="#555555")
                last_offset_right = x + offset_font.measure(off_text)
            x += w

        # Tiny-segment labels: two rows above the bar, leader lines
        # keep the pointer honest (see git history for rationale).
        rows = {0: [], 1: []}
        for i, item in enumerate(small):
            rows[i % 2].append(item)
        for row, items in rows.items():
            ly = 4 if row == 0 else 20
            prev_right = float(margin)
            for center_x, text in items:
                tw = small_font.measure(text)
                left = max(center_x - tw / 2, prev_right)
                left = min(left, width - margin - tw)
                label_cx = left + tw / 2
                canvas.create_line(center_x, bar_y0, label_cx, ly + 12,
                                   fill="#888888")
                canvas.create_text(left, ly, anchor="nw", text=text,
                                   font=small_font, fill="#111111")
                prev_right = left + tw + 6


    # -----------------------------------------------------------------
    # Event plumbing
    # -----------------------------------------------------------------
    def _poll_events(self):
        try:
            while True:
                event = self.events.get_nowait()
                kind = event[0]
                if kind == "log":
                    self._log(event[1])
                    self._feed_local_test_serial(event[1])
                    if self._want_link_status:
                        self._status_tail += event[1]
                        st = parse_link_status(self._status_tail)
                        if st.get("complete"):
                            self._want_link_status = False
                            self._status_tail = ""
                            self._apply_link_status(st)
                        elif len(self._status_tail) > 8192:
                            self._status_tail = \
                                self._status_tail[-2048:]
                elif kind == "port":
                    if event[1] == "open":
                        self.connect_btn.config(text="Disconnect")
                        self.port_status.config(
                            text="monitor connected on %s"
                                 % self.serial_mgr.port)
                    else:
                        self.connect_btn.config(text="Connect")
                        if not self.busy:
                            self.port_status.config(text="disconnected")
                elif kind == "progress":
                    self.pack_progress.config(value=event[1] * 100)
                elif kind == "pack_done":
                    ok, msg = event[1], event[2]
                    self.pack_status.config(
                        text=("pack installed: " if ok
                              else "pack failed: ") + msg)
                    self._finish_busy()
                elif kind == "security_test":
                    self._security_test_running = False
                    self.security_test_btn.config(state="normal")
                    self.security_test_status.config(text=event[1])
                elif kind == "flash_done":
                    code, msg = event[1], event[2]
                    self.flash_status.config(text=msg)
                    self._log("\n[%s]\n" % msg)
                    self._finish_busy()
        except queue.Empty:
            pass
        self.root.after(60, self._poll_events)

    def _finish_busy(self):
        self.busy = False
        self.pack_btn.config(state="normal")
        self.flash_btn.config(state="normal")
        resume = getattr(self, "_resume_port", None)
        self._resume_port = None
        self.serial_mgr.release_exclusive(reopen_port=resume)
        if resume:
            self._log("[monitor reconnected on %s]\n" % resume)

    def _on_close(self):
        self.serial_mgr.close()
        self.root.destroy()


# ---------------------------------------------------------------------
# Self-test - headless verification of the data model against the
# project's real files and the reference numbers from the design.
# ---------------------------------------------------------------------
def run_selftest():
    failures = []

    def check(label, cond, detail=""):
        print("%s %s %s" % ("PASS" if cond else "FAIL", label, detail))
        if not cond:
            failures.append(label)

    fw_dir = REPO_ROOT / "firmware-s3minipro"
    parts = parse_partitions_csv(fw_dir / "partitions.csv")
    by_name = {p.name: p for p in parts}
    check("csv rows", len(parts) == 4, "(%d partitions)" % len(parts))
    check("nvs", by_name["nvs"].offset == 0x9000
          and by_name["nvs"].size == 0x5000, "20 KB at 0x9000")
    check("phy_init", by_name["phy_init"].offset == 0xF000
          and by_name["phy_init"].size == 0x1000, "4 KB at 0xF000")
    check("factory", by_name["factory"].offset == 0x10000
          and by_name["factory"].size == 0x1F0000, "1.94 MB app")
    check("themepack", by_name["themepack"].offset == 0x200000
          and by_name["themepack"].size == 0x100000, "1 MB at 0x200000")
    total = infer_flash_total(parts)
    check("flash total inferred", total == 0x400000, "4 MB")

    fw_bin = fw_dir / ".pio" / "build" / "s3minipro_st7789" / "firmware.bin"
    fw_size = fw_bin.stat().st_size if fw_bin.exists() else 1370736
    pack_path = REPO_ROOT / "themepacks" / "chibi-sera.pack.bin"
    pack_data = pack_path.read_bytes()
    info = validate_pack(pack_data)
    check("pack validates", info.name == "chibi-sera"
          and info.frames == 19 and info.total == 622732,
          "('%s', %d frames, %d bytes)"
          % (info.name, info.frames, info.total))
    bad = bytearray(pack_data)
    bad[1000] ^= 0xFF  # payload byte, inside CRC coverage
    try:
        validate_pack(bytes(bad))
        check("pack crc catches corruption", False)
    except ValueError:
        check("pack crc catches corruption", True)

    segs = build_segments(parts, total,
                          {"app": fw_size, "themepack": len(pack_data)})
    cursor = 0
    contiguous = True
    for s in segs:
        if s.offset != cursor:
            contiguous = False
        cursor = s.end
    check("segments contiguous", contiguous and cursor == total,
          "(%d segments cover 0..0x400000)" % len(segs))
    app = [s for s in segs if s.kind == "app"][0]
    check("app used", app.used == fw_size,
          "(%s of %s)" % (fmt_bytes(app.used), fmt_bytes(app.size)))
    tp = [s for s in segs if s.kind == "themepack"][0]
    check("themepack used", tp.used == len(pack_data),
          "(%s of %s)" % (fmt_bytes(tp.used), fmt_bytes(tp.size)))
    spare = [s for s in segs if s.kind == "gap" and s.offset == 0x300000]
    check("spare gap", len(spare) == 1 and spare[0].size == 0x100000,
          "1 MB at 0x300000")

    line = build_config_line(ssid="HomeNet", password="pw",
                             relay_url="wss://example.invalid/petlink",
                             device_id="openpet-01", device_key="k")
    doc = json.loads(line[len(">config="):])
    check("config line round-trips", doc["ssid"] == "HomeNet"
          and doc["relay_url"].endswith("/petlink")
          and len(line) <= MAX_CONFIG_LINE,
          "(%d chars)" % len(line))
    check("wifi pair lines",
          build_wifi_pair_lines("A", "b")
          == [">wifi_add=A", ">wifi_pass=b"])

    argv = ["/usr/bin/esptool"]
    app_cmd = build_flash_command(argv, "/dev/ttyACM0", "fw.bin")
    check("app flash command", app_cmd[-2] == "0x10000"
          and "--flash_mode" not in app_cmd
          and app_cmd[1:3] == ["--chip", "esp32s3"], " ".join(app_cmd))
    full_cmd = build_flash_command(argv, "COM3", "full.bin", full=True,
                                   no_stub=True)
    check("full flash command", full_cmd[-2] == "0x0"
          and "dio" in full_cmd and "40m" in full_cmd
          and "--no-stub" in full_cmd, " ".join(full_cmd))
    check("esptool detection is graceful",
          find_esptool() is None or isinstance(find_esptool(), list))
    check("serial graceful", HAVE_SERIAL in (True, False),
          "(pyserial %s)" % ("present" if HAVE_SERIAL else "absent"))
    check("fmt_bytes", fmt_bytes(0x1F0000) == "1.94 MB"
          and fmt_bytes(262240) == "256.1 KB")

    # Plugin projection: anchor already includes Battles.
    anchor = DEFAULT_APP_ANCHOR
    check("projection baseline = anchor",
          projected_app_size(anchor, {"battles"}) == anchor)
    check("projection adds unbuilt modules",
          projected_app_size(anchor, {"battles", "alarm"})
          == anchor + 8000)
    check("authorize is core, not a plugin checkbox",
          all(m["key"] != "approval" for m in MODULES)
          and any("Authorize" in f for f in BASE_FEATURES))
    check("projection subtracts deselected included module",
          projected_app_size(anchor, set()) == anchor - 303000)
    # Embedded manifest: included-only list with versions;
    # absence = not included; no manifest = honestly unknown.
    import tempfile as _tf
    with _tf.TemporaryDirectory() as _td:
        _doc = {"openpet_manifest": 1, "firmware": "3.5.1",
                "board": "lolin-s3-mini-pro", "panel": "st7789",
                "core": ["petlink", "authorize"],
                "plugins": [{"id": "battles", "version": "1.0"}]}
        _bin = Path(_td) / "with-manifest.bin"
        _bin.write_bytes(b"\xe9" + b"\x00" * 100 + MANIFEST_BEGIN
                         + json.dumps(_doc).encode()
                         + MANIFEST_END + b"\x00" * 50)
        _got = extract_manifest(_bin)
        check("manifest extracted", _got == _doc, str(_got))
        check("manifest lists included plugin + version",
              "battles v1.0" in format_manifest(_got)
              and "firmware v3.5.1" in format_manifest(_got))
        _core = Path(_td) / "core-only.bin"
        _doc2 = dict(_doc, plugins=[])
        _core.write_bytes(MANIFEST_BEGIN
                          + json.dumps(_doc2).encode()
                          + MANIFEST_END)
        check("manifest core-only says none",
              "none - core only" in format_manifest(
                  extract_manifest(_core)))
        _old = Path(_td) / "old.bin"
        _old.write_bytes(b"\xe9" + b"\x00" * 4096)
        check("no manifest -> None, honest text",
              extract_manifest(_old) is None
              and "unknown" in format_manifest(None))
        _bad = Path(_td) / "bad.bin"
        _bad.write_bytes(MANIFEST_BEGIN + b"{not json"
                         + MANIFEST_END)
        check("corrupt manifest -> None",
              extract_manifest(_bad) is None)
    # Manifest sync (Marcus Dec 29): selecting a bin sets board
    # dropdown + plugin checkboxes; pre-manifest leaves them.
    _plan = manifest_sync_plan(
        _doc, ["battles", "alarm"], {"lolin-s3-mini-pro": {}})
    check("sync plan: board + battles on, alarm off",
          _plan["board"] == "lolin-s3-mini-pro"
          and _plan["plugins"] == {"battles": True,
                                   "alarm": False}
          and not _plan["board_missing"]
          and not _plan["unknown_plugins"], str(_plan))
    _plan2 = manifest_sync_plan(
        dict(_doc, board="no-such-board",
             plugins=[{"id": "futureplug", "version": "2"}]),
        ["battles", "alarm"], {"lolin-s3-mini-pro": {}})
    check("sync plan: missing board + unknown plugin noted",
          _plan2["board"] is None
          and _plan2["board_missing"] == "no-such-board"
          and _plan2["unknown_plugins"] == ["futureplug"]
          and _plan2["plugins"] == {"battles": False,
                                    "alarm": False}, str(_plan2))
    check("sync plan: pre-manifest bin leaves selections",
          manifest_sync_plan(None, ["battles"], {}) is None)
    check("projection baseline from manifest (no double-count)",
          projected_app_size(anchor, set(), set()) == anchor
          and projected_app_size(anchor, {"battles"}, set())
          == anchor + 303000)
    # Real built bins, when present, must carry a manifest that
    # matches their env (battles in / out).
    for _env, _want in (("s3minipro_st7789_core40", ["battles"]),
                        ("s3minipro_st7789_core40_nobattles", [])):
        _real = (fw_dir / ".pio" / "build" / _env / "firmware.bin")
        if _real.exists():
            _m = extract_manifest(_real)
            check("real bin manifest (%s)" % _env,
                  _m is not None
                  and [pl["id"] for pl in _m["plugins"]] == _want
                  and _m["board"] == "lolin-s3-mini-pro",
                  str(_m))
    check("projection over-budget is representable",
          projected_app_size(0x1F0000, {"battles", "alarm"})
          > 0x1F0000)

    # Over-budget segments keep the requested size visible.
    over_segs = build_segments(parts, total,
                               {"app": 0x1F0000 + 5000,
                                "themepack": 0x100000 + 1})
    oapp = [x for x in over_segs if x.kind == "app"][0]
    otp = [x for x in over_segs if x.kind == "themepack"][0]
    check("over-budget flagged, fill clamped",
          oapp.over and otp.over and oapp.used == oapp.size
          and oapp.used_requested == 0x1F0000 + 5000)

    named = build_config_line(device_id="openpet-01",
                              device_name="Seravice")
    ndoc = json.loads(named[len(">config="):])
    check("config line carries device_name",
          ndoc == {"device_id": "openpet-01",
                   "device_name": "Seravice"})
    check("device name status parse",
          parse_device_name_status(
              "[link] device_name: Seravice (derived)\n")
          == "Seravice"
          and parse_device_name_status(
              "[link] device_name: My Pet\n") == "My Pet"
          and parse_device_name_status("nothing here") is None)

    # Full-vs-app classifier (2026-12-10 boot-loop guard):
    # real artifacts first, then synthetic filename/unknown cases.
    app_bins = sorted(fw_dir.glob("sera-vice-*-app.bin"))
    full_bins = sorted(fw_dir.glob("sera-vice-*-full.bin"))
    if app_bins:
        kind, source, _d = classify_rom_image(app_bins[-1])
        check("classifier: real app artifact",
              (kind, source) == ("app", "content"),
              "(%s)" % app_bins[-1].name)
        check("app portion = whole app image",
              rom_app_portion_size(app_bins[-1])
              == app_bins[-1].stat().st_size)
    if full_bins:
        kind, source, _d = classify_rom_image(full_bins[-1])
        check("classifier: real full artifact",
              (kind, source) == ("full", "content"),
              "(%s)" % full_bins[-1].name)
        check("app portion strips merged header",
              rom_app_portion_size(full_bins[-1])
              == full_bins[-1].stat().st_size - 0x10000)
    import tempfile
    with tempfile.TemporaryDirectory() as td:
        junk = b"\x00" * 4096    # no image magic: content mute
        for fname, want in [("rom-full.bin", "full"),
                            ("rom-app.bin", "app"),
                            ("rom.bin", "unknown"),
                            ("rom-app-full.bin", "unknown")]:
            p = Path(td) / fname
            p.write_bytes(junk)
            kind, source, _d = classify_rom_image(p)
            check("classifier filename fallback: %s" % fname,
                  kind == want
                  and source == ("filename" if want != "unknown"
                                 else "none"))
        # Content beats a lying filename, both directions.
        if full_bins:
            p = Path(td) / "sneaky-app.bin"
            p.write_bytes(full_bins[-1].read_bytes())
            check("classifier: content beats '-app' name",
                  classify_rom_image(p)[:2] == ("full", "content"))
        if app_bins:
            p = Path(td) / "sneaky-full.bin"
            p.write_bytes(app_bins[-1].read_bytes())
            check("classifier: content beats '-full' name",
                  classify_rom_image(p)[:2] == ("app", "content"))
    check("mismatch: full file, app mode blocks",
          flash_mismatch("full", "app") is not None
          and "boot-loop" in flash_mismatch("full", "app"))
    check("mismatch: app file, full mode blocks",
          flash_mismatch("app", "full") is not None
          and "wipes" in flash_mismatch("app", "full"))
    check("mismatch: agreeing kinds pass",
          flash_mismatch("app", "app") is None
          and flash_mismatch("full", "full") is None
          and flash_mismatch("unknown", "app") is None
          and flash_mismatch("unknown", "full") is None)

    # Security tab (2026-12-17): key shape, upload lines, status
    # parse, approval HMAC round-trip. No key is ever persisted -
    # these checks also pin that generate/upload are pure.
    k1, k2 = generate_key(), generate_key()
    check("generated keys are 32-byte hex and unique",
          valid_generated_key(k1) and valid_generated_key(k2)
          and k1 != k2)
    check("valid_generated_key rejects short/non-hex",
          not valid_generated_key(k1[:32])
          and not valid_generated_key("z" * 64)
          and not valid_generated_key(""))
    check("approval upload line",
          build_key_upload_line("approval_secret", k1)
          == ">approval_secret=" + k1)
    check("device key upload line",
          build_key_upload_line("device_key", k1)
          == ">device_key=" + k1)
    check("agent key is never uploadable",
          build_key_upload_line("agent_key", k1) == "")
    check("upload line rejects malformed key",
          build_key_upload_line("approval_secret", "abc") == "")
    status_text = ("[link] device_key: set (never shown)\n"
                   "[link] approval_secret: (not set - authorize "
                   "requests are dropped)\n")
    check("key status parse",
          parse_key_status(status_text)
          == {"device_key": True, "approval_secret": False})
    check("key status parse: both set",
          parse_key_status(
              "[link] device_key: set (never shown)\r\n"
              "[link] approval_secret: set (never shown)\r\n")
          == {"device_key": True, "approval_secret": True})
    req = build_approval_test_request(k1, 30)
    check("test request shape + MAC",
          req["prompt"] == "Configurator test - press YES"
          and req["mac"] == approval_mac(
              k1, "approval.request\n%s\n%s\n%s\n%d"
              % (req["id"], req["prompt"], req["class"], 30)))
    good_answer = {"type": "approval.answer", "id": req["id"],
                   "verdict": "approve",
                   "mac": approval_mac(
                       k1, "approval.answer\n%s\napprove"
                       % req["id"])}
    check("answer MAC verifies",
          verify_approval_answer(k1, req["id"], good_answer)
          == "approve")
    forged = dict(good_answer, mac="00" * 32)
    check("forged/unsigned answer rejected",
          verify_approval_answer(k1, req["id"], forged) is None
          and verify_approval_answer(
              k1, req["id"],
              {"type": "approval.answer", "id": req["id"],
               "verdict": "offline"}) is None
          and verify_approval_answer(k1, "other-id",
                                     good_answer) is None)

    # Local serial authorize test (v3.4.25): challenge line,
    # signed-answer verify, domain separation, workflow states,
    # old-firmware handling. Mock serial lines, firmware format.
    wf = LocalTestWorkflow(k1)
    check("local test challenge line",
          wf.start() == ">approval_test=" + wf.nonce
          and wf.state == "waiting_ack")
    check("local test prompt ack transitions",
          wf.feed_line("[authorize-test] prompt id=" + wf.nonce)
          == ("waiting_answer", "prompt"))
    check("local test unrelated lines ignored",
          wf.feed_line("[mood] Content") is None
          and wf.feed_line(
              "[authorize-test] answer id=deadbeef "
              "verdict=approve mac=" + "00" * 32) is None)
    good_local = ("[authorize-test] answer id=%s "
                  "verdict=approve mac=%s"
                  % (wf.nonce, local_test_mac(k1, wf.nonce,
                                               "approve")))
    check("local test signed approve verifies + finishes",
          wf.feed_line(good_local) == ("done", "approve"))
    # Domain separation: a relay approval.answer MAC must not
    # verify as a local-test answer, nor the reverse.
    relay_mac = approval_mac(
        k1, "approval.answer\n%s\napprove" % wf.nonce)
    check("relay MAC rejected as local-test answer",
          verify_local_test_answer(
              k1, wf.nonce,
              parse_local_test_line(
                  "[authorize-test] answer id=%s "
                  "verdict=approve mac=%s"
                  % (wf.nonce, relay_mac))) is None)
    check("local MAC rejected as relay answer",
          verify_approval_answer(
              k1, wf.nonce,
              {"type": "approval.answer", "id": wf.nonce,
               "verdict": "approve",
               "mac": local_test_mac(k1, wf.nonce,
                                     "approve")}) is None)
    wf2 = LocalTestWorkflow(k1)
    wf2.start()
    check("local test forged answer is bad-mac",
          wf2.feed_line(
              "[authorize-test] answer id=%s verdict=approve "
              "mac=%s" % (wf2.nonce, "00" * 32))
          == ("done", "bad-mac"))
    wf3 = LocalTestWorkflow(k1)
    wf3.start()
    check("local test old firmware: unknown command",
          wf3.feed_line("[link] unknown provisioning command. "
                        "Valid: >wifi_add= ...")
          == ("done", "old-firmware"))
    wf4 = LocalTestWorkflow(k1)
    wf4.start()
    check("local test old firmware: ack timeout",
          wf4.ack_timed_out() == ("done", "old-firmware"))
    wf5 = LocalTestWorkflow(k1)
    wf5.start()
    wf5.feed_line("[authorize-test] prompt id=" + wf5.nonce)
    check("local test signed deny + cancel lines",
          wf5.cancel_line()
          == ">approval_test_cancel=" + wf5.nonce
          and wf5.feed_line(
              "[authorize-test] answer id=%s verdict=cancel "
              "mac=%s" % (wf5.nonce,
                          local_test_mac(k1, wf5.nonce,
                                         "cancel")))
          == ("done", "cancel"))
    wf6 = LocalTestWorkflow(k1)
    wf6.start()
    check("local test signed busy error verifies",
          wf6.feed_line(
              "[authorize-test] error id=%s reason=busy mac=%s"
              % (wf6.nonce, local_test_mac(k1, wf6.nonce,
                                            "busy")))
          == ("done", "busy"))
    wf7 = LocalTestWorkflow(k1)
    wf7.start()
    check("local test unsigned no-secret error reported",
          wf7.feed_line(
              "[authorize-test] error id=%s reason=no-secret"
              % wf7.nonce) == ("done", "no-secret"))

    # Configure/Security link + Wi-Fi read-back (2026-12-17).
    check("wifi status parse: two networks",
          parse_wifi_status(
              "[link] wifi networks saved: 2 (HomeNet, Cafe)\n")
          == ["HomeNet", "Cafe"])
    check("wifi status parse: none saved",
          parse_wifi_status(
              "[link] wifi networks saved: 0\n") == [])
    check("wifi status parse: absent line",
          parse_wifi_status("nothing here") is None)
    send, err = wifi_rows_to_send(
        [("HomeNet", WIFI_PASS_PLACEHOLDER),
         ("NewNet", "typed-pw")], ["HomeNet"])
    check("placeholder row skipped, typed row sent",
          send == [("NewNet", "typed-pw")] and err is None)
    send, err = wifi_rows_to_send(
        [("Renamed", WIFI_PASS_PLACEHOLDER)], ["HomeNet"])
    check("placeholder with edited SSID is an error",
          send == [] and err is not None
          and "placeholder" in err)
    check("placeholder never in a config line",
          WIFI_PASS_PLACEHOLDER not in build_config_line(
              ssid="HomeNet", password="real"))
    text, state, pending = config_device_key_display(k1, True)
    check("config device key: pending wins",
          text == k1 and pending and "pending" in state)
    text, state, pending = config_device_key_display("", True)
    check("config device key: on-PET placeholder",
          not pending and text == "******"
          and "set on PET" in state)
    text, state, pending = config_device_key_display("", False)
    check("config device key: not-set placeholder",
          not pending and "no device key" in text)
    text, state, pending = config_device_key_display("", None)
    check("config device key: unknown placeholder",
          not pending and "unknown" in text)

    # Marcus's exact R3 status reply (2026-12-17): no
    # approval_secret line on pre-v3.4.24 firmware.
    marcus_status = (
        "[link] ---- PetLink status ----\n"
        "[link] firmware v3.4.23R3, pack \"chibi-sera-winter\"\n"
        "[link] wifi networks saved: 2 "
        "(Linksys02125, BacksideMillett)\n"
        "[link] relay_url: "
        "wss://home.woodchuckhunters.com/seralink/\n"
        "[link] device_id: seravice\n"
        "[link] device_name: Sera\n"
        "[link] device_key: set (never shown)\n"
        "[link] wifi UP: Linksys02125, IP 192.168.1.107, "
        "RSSI -49 dBm\n"
        "[link] relay: AUTHENTICATED - link is UP\n")
    st = parse_link_status(marcus_status)
    check("R3 status fixture parses whole reply",
          st.get("complete") and st.get("wifi_ssids") ==
          ["Linksys02125", "BacksideMillett"]
          and st.get("relay_url") ==
          "wss://home.woodchuckhunters.com/seralink/"
          and st.get("device_id") == "seravice"
          and st.get("device_name") == "Sera"
          and st.get("key_device_key") is True
          and "key_approval_secret" not in st, str(st))
    check("status command bytes: newline-guarded provisioning",
          serial_payload(">link_status", newline=True)
          == "\n>link_status\n"
          and serial_payload("s") == "s\n")
    check("websockets optional is graceful",
          HAVE_WEBSOCKETS in (True, False),
          "(websockets %s)" % ("present" if HAVE_WEBSOCKETS
                               else "absent - Test falls back "
                                    "to status readback"))

    print("SELFTEST %s (%d failure(s))"
          % ("OK" if not failures else "FAILED", len(failures)))
    return 1 if failures else 0


def run_smoke():
    """Build the window under a virtual display, then close it."""
    if not HAVE_TK:
        print("SMOKE SKIP: tkinter unavailable")
        return 0
    root = tk.Tk()
    app = ConfiguratorApp(root)
    root.update_idletasks()
    root.update()
    tabs = [app.notebook.tab(i, "text")
            for i in range(app.notebook.index("end"))]
    assert tabs == ["Connect", "Configure", "Security",
                    "Theme Packs", "Firmware"], tabs
    assert app.storage_canvas.winfo_exists()
    # Board dropdown (Dec 28): profiles loaded, reference first,
    # summary populated; plugin panel is battles+alarm only.
    assert app.board_var.get() in app.board_profiles
    assert app.board_summary.cget("text")
    assert set(app.plugin_vars) == {"battles", "alarm"}
    # Manifest readout exists and reacts to ROM selection.
    assert app.manifest_label.winfo_exists()
    assert app.manifest_label.cget("text").startswith("Contents")
    # Security tab: keys start empty, generate fills memory only
    # (settings must not gain the value), clear wipes it.
    assert all(not v.get() for v in app.key_vars.values())
    app.key_vars["approval_secret"].set(generate_key())
    generated = app.key_vars["approval_secret"].get()
    assert valid_generated_key(generated)
    assert generated not in json.dumps(app.settings)
    app.clear_keys()
    assert all(not v.get() for v in app.key_vars.values())
    # Instructions intro is STATIC (Marcus): a LabelFrame,
    # always packed, not a collapsible section. Only Approval /
    # Device / Agent / Test collapse.
    assert set(app.security_sections) == {
        "approval_secret", "device_key",
        "agent_key", "test"}, app.security_sections.keys()
    assert app.security_intro.cget("text").startswith(
        "Instructions")
    assert app.security_intro.winfo_manager() == "pack"
    assert not app.security_sections["device_key"]["open"]
    assert app.local_test_btn.cget("text") == \
        "Test authorize locally (serial)"
    assert app.security_test_btn.cget("text") == \
        "Test through relay"
    # Local test workflow driven by mock serial: generate,
    # start (serial stubbed open), prompt ack, signed approve
    # clears the popup with a PASSED status.
    app.key_vars["approval_secret"].set(generate_key())
    secret = app.key_vars["approval_secret"].get()
    sent = []
    app.serial_mgr._ser = object()  # mock: is_open True
    app.send_text = lambda text, newline=False: sent.append(text)
    app.start_local_test()
    root.update_idletasks()
    assert app._local_test is not None
    assert app._local_test_popup is not None
    assert sent and sent[-1].startswith(">approval_test=")
    nonce = app._local_test.nonce
    app._feed_local_test_serial(
        "[authorize-test] prompt id=%s\n" % nonce)
    assert "prompt is up" in \
        app._local_test_popup_status.cget("text")
    app._feed_local_test_serial(
        "[authorize-test] answer id=%s verdict=approve mac=%s\n"
        % (nonce, local_test_mac(secret, nonce, "approve")))
    root.update_idletasks()
    assert app._local_test is None
    assert app._local_test_popup is None
    assert "PASSED" in app.security_test_status.cget("text")
    app.serial_mgr._ser = None
    del app.send_text
    app.set_security_section_open("device_key", True)
    root.update_idletasks()
    assert app.security_sections["device_key"]["body"] \
        .winfo_manager() == "pack"
    assert app.security_sections["device_key"]["header"] \
        .cget("text").startswith("\u25bc")
    app.set_security_section_open("device_key", False)
    root.update_idletasks()
    assert app.security_sections["device_key"]["body"] \
        .winfo_manager() == ""
    # Configure device key mirrors Security: placeholder, then
    # pending after generate, placeholder again after clear.
    app._apply_key_status({"device_key": True})
    assert app.config_device_key_var.get() == "******"
    app.key_vars["device_key"].set(generate_key())
    root.update_idletasks()
    assert app.config_device_key_var.get() == \
        app.key_vars["device_key"].get()
    assert "pending" in app.config_device_key_state.cget("text")
    assert app.config_device_key_entry.cget("show") == "*"
    # Jump button: lands on Security tab, device section open,
    # focus inside the device key field.
    app.jump_to_device_key()
    root.update_idletasks()
    root.update()
    assert app.notebook.select() == str(app.tab_security)
    assert app.security_sections["device_key"]["open"]
    assert root.focus_get() == app.key_entries["device_key"]
    app.clear_keys()
    assert app.config_device_key_var.get() == "******"
    # Wi-Fi read-back fills SSIDs + placeholder passwords, and
    # unchanged rows are withheld from sending.
    app._apply_wifi_status(["HomeNet", "Cafe"])
    assert app.wifi_vars[0][0].get() == "HomeNet"
    assert app.wifi_vars[0][1].get() == WIFI_PASS_PLACEHOLDER
    assert app.wifi_vars[1][0].get() == "Cafe"
    rows = [(s.get(), p.get()) for s, p in app.wifi_vars]
    send, err = wifi_rows_to_send(rows, app._pulled_ssids)
    assert send == [] and err is None, (send, err)

    # Unified read: Marcus R3 fixture fills every field.
    app._apply_link_status(parse_link_status(
        "[link] wifi networks saved: 2 "
        "(Linksys02125, BacksideMillett)\n"
        "[link] relay_url: "
        "wss://home.woodchuckhunters.com/seralink/\n"
        "[link] device_id: seravice\n"
        "[link] device_name: Sera\n"
        "[link] device_key: set (never shown)\n"
        "[link] relay: AUTHENTICATED - link is UP\n"))
    assert app.wifi_vars[0][0].get() == "Linksys02125"
    assert app.wifi_vars[0][1].get() == WIFI_PASS_PLACEHOLDER
    assert app.config_vars["relay_url"].get().endswith("/seralink/")
    assert app.config_vars["device_id"].get() == "seravice"
    assert app.device_name_var.get() == "Sera"
    assert app.config_device_key_var.get() == "******"
    # Live storage: plugin toggle grows the projection, ROM
    # selection moves the app used size - no Reload button needed.
    before = app.projected_app
    app.plugin_vars["alarm"].set(
        not app.plugin_vars["alarm"].get())
    root.update_idletasks()
    root.update()
    assert app.projected_app != before, (before, app.projected_app)
    app_bin = (REPO_ROOT / "firmware-s3minipro"
               / "sera-vice-v3.4.2-st7789-app.bin")
    if app_bin.exists():
        app.rom_var.set(str(app_bin))
        root.update_idletasks()
        root.update()
        app_seg = [x for x in app.segments if x.kind == "app"][0]
        assert app_seg.used_requested == app_bin.stat().st_size, \
            (app_seg.used_requested, app_bin.stat().st_size)
    # Manifest sync (Marcus Dec 29): selecting a real bin sets
    # board dropdown + plugin checkboxes to match it; a
    # pre-manifest bin leaves them untouched.
    fw_bins = REPO_ROOT / "firmware-s3minipro"
    nobattles = fw_bins / "sera-vice-v3.5.6-st7789-nobattles-app.bin"
    battles = fw_bins / "sera-vice-v3.5.6-st7789-app.bin"
    if nobattles.exists() and battles.exists():
        app.board_var.set("gaqqee-esp32-s3-lcd-1.47b") \
            if "gaqqee-esp32-s3-lcd-1.47b" in app.board_profiles \
            else None
        app.plugin_vars["battles"].set(True)
        app.plugin_vars["alarm"].set(True)
        app.rom_var.set(str(nobattles))
        root.update_idletasks()
        root.update()
        assert app.board_var.get() == "lolin-s3-mini-pro"
        assert not app.plugin_vars["battles"].get()
        assert not app.plugin_vars["alarm"].get()
        assert "match this bin" in app.manifest_label.cget("text")
        # Synced projection starts at the bin's real size.
        assert app.projected_app == nobattles.stat().st_size, \
            (app.projected_app, nobattles.stat().st_size)
        app.rom_var.set(str(battles))
        root.update_idletasks()
        root.update()
        assert app.plugin_vars["battles"].get()
        assert not app.plugin_vars["alarm"].get()
        assert app.projected_app == battles.stat().st_size
        # Pre-manifest bin: selections untouched, honest note.
        old_bin = fw_bins / "sera-vice-v3.4.30-st7789-app.bin"
        if old_bin.exists():
            app.plugin_vars["alarm"].set(True)
            app.rom_var.set(str(old_bin))
            root.update_idletasks()
            root.update()
            assert app.plugin_vars["battles"].get()
            assert app.plugin_vars["alarm"].get()
            assert "unknown" in app.manifest_label.cget("text")
    print("SMOKE OK: tabs=%s, %d storage segments, projected=%s, "
          "serial=%s, esptool=%s"
          % (tabs, len(app.segments),
             fmt_bytes(app.projected_app), HAVE_SERIAL,
             find_esptool()))
    app.serial_mgr.close()
    root.destroy()
    return 0


def main():
    parser = argparse.ArgumentParser(description="OpenPET Configurator")
    parser.add_argument("--selftest", action="store_true",
                        help="verify the data model headlessly and exit")
    parser.add_argument("--smoke", action="store_true",
                        help="build the window once and exit "
                             "(for headless smoke tests under Xvfb)")
    args = parser.parse_args()
    if args.selftest:
        return run_selftest()
    if args.smoke:
        return run_smoke()
    if not HAVE_TK:
        print("tkinter is not available. On Linux install your "
              "distro's python3-tk package; on Windows it ships "
              "with Python.", file=sys.stderr)
        return 1
    root = tk.Tk()
    ConfiguratorApp(root)
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
