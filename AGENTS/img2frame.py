#!/usr/bin/env python3
"""Convert one photo (JPEG/PNG/etc.) to an OpenPET frame.

Output formats:
  bin (default)  raw RGB565 frame, 128x128x2 = 32768 bytes,
                 high byte first (the pack/postcard wire format)
  c              C array: static const uint16_t name[16384] = {...};
                 values are RGB565 words (use with TFT_eSPI pushImage)
  png            128x128 PNG preview of exactly what the PET shows

The conversion itself (center-crop square, resize 128x128, RGB565
high-byte-first) is imported from themepacks/build_pack.py so this
tool can never drift from the pack format.

Examples:
    python3 AGENTS/img2frame.py photo.jpg
    python3 AGENTS/img2frame.py photo.jpg -o happy.bin
    python3 AGENTS/img2frame.py photo.jpg --format c --name happy_frame
    python3 AGENTS/img2frame.py photo.jpg --format png -o preview.png

Needs Pillow:  pip install "Pillow>=10.0"   (already in tools/requirements.txt)
"""
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "themepacks"))
try:
    from build_pack import FRAME_BYTES, FRAME_H, FRAME_W, load_frame
except ImportError as e:
    sys.exit(f"ERROR: cannot import themepacks/build_pack.py ({e}).\n"
             "Run this script from inside the OpenPET repo checkout. "
             "If Pillow is missing: pip install \"Pillow>=10.0\"")


def main() -> int:
    ap = argparse.ArgumentParser(
        description="Convert a photo to an OpenPET 128x128 RGB565 frame.")
    ap.add_argument("image", type=Path, help="input image (JPEG, PNG, WebP...)")
    ap.add_argument("-o", "--out", type=Path,
                    help="output file (default: <image-stem>.bin/.h/.png)")
    ap.add_argument("--format", choices=("bin", "c", "png"), default="bin",
                    help="bin=raw RGB565 (default), c=C array, png=preview")
    ap.add_argument("--name", default=None,
                    help="C array name (default: <image-stem>_frame)")
    args = ap.parse_args()

    if not args.image.exists():
        sys.exit(f"ERROR: input image not found: {args.image}\n"
                 "Check the path. Any JPEG/PNG/WebP Pillow can open works.")
    try:
        frame = load_frame(args.image)
    except Exception as e:
        sys.exit(f"ERROR: could not read {args.image} as an image ({e}).\n"
                 "Is it really a JPEG/PNG? Try opening it in an image viewer.")
    assert len(frame) == FRAME_BYTES

    ext = {"bin": ".bin", "c": ".h", "png": ".png"}[args.format]
    out = args.out or args.image.with_suffix(ext)

    if args.format == "bin":
        out.write_bytes(frame)
    elif args.format == "c":
        name = args.name or (args.image.stem.replace("-", "_") + "_frame")
        words = [(frame[2 * i] << 8) | frame[2 * i + 1]
                 for i in range(FRAME_W * FRAME_H)]
        lines = [f"// {args.image.name} -> OpenPET frame "
                 f"{FRAME_W}x{FRAME_H} RGB565",
                 f"static const uint16_t {name}[{len(words)}] = {{"]
        for r in range(FRAME_H):
            row = words[r * FRAME_W:(r + 1) * FRAME_W]
            lines.append("    " + ",".join(f"0x{w:04X}" for w in row) + ",")
        lines.append("};")
        out.write_text("\n".join(lines) + "\n")
    else:  # png preview: decode RGB565 back so preview == device pixels
        from PIL import Image
        img = Image.new("RGB", (FRAME_W, FRAME_H))
        px = []
        for i in range(FRAME_W * FRAME_H):
            v = (frame[2 * i] << 8) | frame[2 * i + 1]
            px.append((((v >> 11) & 31) << 3, ((v >> 5) & 63) << 2,
                       (v & 31) << 3))
        img.putdata(px)
        img.save(out)

    print(f"wrote {out} ({out.stat().st_size} bytes, format={args.format}, "
          f"{FRAME_W}x{FRAME_H} RGB565)")
    if args.format == "bin" and out.stat().st_size != FRAME_BYTES:
        sys.exit("ERROR: output size wrong, do not use this file.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
