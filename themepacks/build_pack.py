#!/usr/bin/env python3
"""Build and verify Sera-vice theme packs (SRPK format v1).

The format is specified in ../firmware-s3minipro/src/themepack.h -
this script must match it byte for byte:

    header (all little-endian):
      0   char[4]  magic "SRPK"
      4   u16      format version (= 1)
      6   u16      header size (= 64 + 4 * frameCount)
      8   u32      total pack size (header + payload)
      12  u32      CRC32 of payload (binascii.crc32 / zlib semantics)
      16  u8       frame count
      17  u8       pixel format (1 = RGB565, one uint16 per pixel,
                   stored HIGH byte first - see load_frame())
      18  u16      frame width  (128)
      20  u16      frame height (128)
      22  char[26] pack name, NUL-padded
      48  u8       postcard slot count (0 or 2; v3.3+)
      49  u8       first postcard frame index (slots are the LAST
                   frames of the pack)
      50  u8[14]   reserved, zero
      64  u32[N]   frame offsets from pack start
    payload: N frames, 128*128*2 bytes each, row-major, in mood
    enum order (see MOODS below - it mirrors faces.h). Extra frames
    (battle sprites, walk cycle) may follow the 8 moods; the firmware
    accepts 8..32 frames total and ignores extras it doesn't know.
    The standard extras layout (v3.3, extended v3.5.2) is:
    battle_ready, battle_attack, battle_damage, battle_win,
    battle_lose, walk_1, walk_2, dead, working, then the
    postcard slots. Dead/working are positional extras (15/16);
    older packs without them are detected by non-postcard count.

    Postcard slots are reserved, writable frame slots: the agent can
    push one-off pictures into them over PetLink at runtime. Because
    their contents change after the pack is built, the payload CRC32
    is computed with the slot regions treated as ZERO - the builder
    writes zeros there and the firmware zeroes them again before
    checking, so a pushed postcard never invalidates the pack.

Usage:
    python3 build_pack.py                 # build chibi-sera.pack.bin
    python3 build_pack.py --name my-pack --src my-pack-dir --out my.pack.bin
    python3 build_pack.py --name winter --src winter-dir --out winter.pack.bin \
        --extras battle_ready,battle_attack,battle_damage,battle_win,battle_lose,walk_1,walk_2 \
        --postcard-slots 2
    python3 build_pack.py --verify chibi-sera.pack.bin
"""
import argparse
import binascii
import struct
import sys
from pathlib import Path

from PIL import Image

# Mood enum order from firmware src/faces.h - frame order is part of
# the format, never reorder this list.
MOODS = ["content", "happy", "thinking", "excited",
         "smug", "worried", "grumpy", "sleepy"]

FRAME_W = 128
FRAME_H = 128
FRAME_BYTES = FRAME_W * FRAME_H * 2
BASE_HEADER = 64
FORMAT_VERSION = 1
PIXEL_FORMAT_RGB565 = 1


def load_frame(path: Path) -> bytes:
    """Center-crop to square, resize to 128x128, encode RGB565.

    Byte order: each pixel's HIGH byte is stored first. The firmware
    hands the frame buffer straight to TFT_eSPI pushImage(), which
    consumes the words big-endian on this stack - storing low byte
    first (plain little-endian) made the panel show every pixel
    byte-swapped (blue skin, lime hair; confirmed on hardware and by
    simulation 2026-11-06). Swapping the bytes here fixes the colors
    with no firmware change; the SRPK version stays 1 so already-
    flashed v2 firmware accepts the pack unchanged.
    """
    img = Image.open(path).convert("RGB")
    w, h = img.size
    side = min(w, h)
    img = img.crop(((w - side) // 2, (h - side) // 2,
                    (w + side) // 2, (h + side) // 2))
    img = img.resize((FRAME_W, FRAME_H), Image.LANCZOS)
    out = bytearray(FRAME_BYTES)
    px = img.tobytes()
    for i in range(FRAME_W * FRAME_H):
        r, g, b = px[3 * i], px[3 * i + 1], px[3 * i + 2]
        v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
        out[2 * i] = v >> 8
        out[2 * i + 1] = v & 0xFF
    return bytes(out)


MAX_FRAMES = 32


def payload_crc(payload: bytes, postcard_first: int,
                postcard_count: int) -> int:
    """CRC32 of the payload with the postcard slot regions zeroed.

    Slot contents change at runtime (agent-pushed postcards), so they
    are excluded from the CRC by convention: both sides CRC the slots
    as zeros. See the format note at the top of this file.
    """
    if postcard_count:
        start = postcard_first * FRAME_BYTES
        end = start + postcard_count * FRAME_BYTES
        payload = payload[:start] + bytes(end - start) + payload[end:]
    return binascii.crc32(payload) & 0xFFFFFFFF


def build(name: str, src_dir: Path, out_path: Path,
          extras: list[str] | None = None,
          postcard_slots: int = 0) -> None:
    frames = []
    for frame_name in MOODS + list(extras or []):
        img_path = src_dir / f"{frame_name}.png"
        if not img_path.exists():
            sys.exit(f"missing frame image: {img_path}")
        frames.append(load_frame(img_path))
        print(f"  frame {frame_name:<14} <- {img_path.name}")
    if postcard_slots not in (0, 2):
        sys.exit("postcard slots must be 0 or 2 (single-frame postcards "
                 "use slot 0; two-frame animations use both)")
    postcard_first = len(frames) if postcard_slots else 0
    for i in range(postcard_slots):
        frames.append(bytes(FRAME_BYTES))  # reserved, starts blank
        print(f"  frame postcard_{i:<7}  (reserved slot, blank)")
    if not 8 <= len(frames) <= MAX_FRAMES:
        sys.exit(f"frame count {len(frames)} outside firmware range "
                 f"8..{MAX_FRAMES}")
    payload = b"".join(frames)
    crc = payload_crc(payload, postcard_first, postcard_slots)
    header_size = BASE_HEADER + 4 * len(frames)
    total = header_size + len(payload)
    name_bytes = name.encode("ascii")[:25]
    reserved = bytes([postcard_slots, postcard_first]) + bytes(14)
    header = struct.pack(
        "<4sHHIIBBHH26s16s",
        b"SRPK", FORMAT_VERSION, header_size, total, crc,
        len(frames), PIXEL_FORMAT_RGB565, FRAME_W, FRAME_H,
        name_bytes, reserved,
    )
    assert len(header) == BASE_HEADER, len(header)
    offsets = b"".join(
        struct.pack("<I", header_size + i * FRAME_BYTES)
        for i in range(len(frames))
    )
    out_path.write_bytes(header + offsets + payload)
    print(f"wrote {out_path} ({total} bytes, crc32 0x{crc:08x}, "
          f"header {header_size}, {len(frames)} frames)")


def verify(path: Path) -> int:
    data = path.read_bytes()
    problems = []

    def check(label, ok, detail=""):
        print(f"  [{'ok' if ok else 'FAIL'}] {label} {detail}")
        if not ok:
            problems.append(label)

    print(f"verifying {path} ({len(data)} bytes)")
    magic, version, hsize, total, crc_stored, count, fmt, w, h = \
        struct.unpack_from("<4sHHIIBBHH", data, 0)
    name = data[22:48].split(b"\0")[0].decode("ascii", "replace")
    check("magic", magic == b"SRPK", repr(magic))
    check("version", version == FORMAT_VERSION, str(version))
    check("total size", total == len(data), f"header {total} vs file {len(data)}")
    check("header size", hsize == BASE_HEADER + 4 * count,
          f"{hsize} for {count} frames")
    check("pixel format", fmt == PIXEL_FORMAT_RGB565, str(fmt))
    check("frame geometry", (w, h) == (FRAME_W, FRAME_H), f"{w}x{h}")
    # Firmware parseHeader accepts 8..32 frames (moods first, extras after).
    check("frame count", 8 <= count <= MAX_FRAMES, str(count))
    offsets = [struct.unpack_from("<I", data, BASE_HEADER + 4 * i)[0]
               for i in range(count)]
    want = [hsize + i * FRAME_BYTES for i in range(count)]
    check("frame offsets", offsets == want, str(offsets))
    payload = data[hsize:total]
    check("payload size", len(payload) == count * FRAME_BYTES,
          str(len(payload)))
    pc_count, pc_first = data[48], data[49]
    check("postcard slots", pc_count in (0, 2) and
          (pc_count == 0 or pc_first + pc_count == count),
          f"count {pc_count} first {pc_first}")
    crc = payload_crc(payload, pc_first, pc_count)
    check("payload crc32", crc == crc_stored,
          f"stored 0x{crc_stored:08x} computed 0x{crc:08x} "
          f"(postcard regions zeroed)")
    print(f"  pack name: {name!r}")
    if problems:
        print(f"VERIFY FAILED: {', '.join(problems)}")
        return 1
    print("VERIFY OK")
    return 0


def main() -> int:
    here = Path(__file__).resolve().parent
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--name", default="chibi-sera", help="pack name")
    ap.add_argument("--src", type=Path, default=here / "chibi-sera",
                    help="directory holding <mood>.png frames")
    ap.add_argument("--out", type=Path, default=here / "chibi-sera.pack.bin",
                    help="output pack file")
    ap.add_argument("--verify", type=Path, metavar="PACK",
                    help="verify an existing pack file and exit")
    ap.add_argument("--extras", default="",
                    help="comma-separated extra frame names appended "
                         "after the 8 mood frames (e.g. battle_ready,walk_1)")
    ap.add_argument("--postcard-slots", type=int, default=0, choices=(0, 2),
                    help="reserve 2 writable postcard slots at the end "
                         "of the pack (agent-pushed one-off pictures)")
    args = ap.parse_args()
    if args.verify:
        return verify(args.verify)
    extras = [e.strip() for e in args.extras.split(",") if e.strip()]
    build(args.name, args.src, args.out, extras, args.postcard_slots)
    return verify(args.out)


if __name__ == "__main__":
    sys.exit(main())
