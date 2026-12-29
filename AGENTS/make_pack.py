#!/usr/bin/env python3
"""Build an OpenPET theme pack (.pack.bin) from a folder of images.

This is a friendly wrapper around themepacks/build_pack.py (the
canonical builder). It finds images by slot name in ANY format
(.png/.jpg/.jpeg/.webp), includes whichever optional extras exist,
reserves postcard slots, builds, and verifies the CRC.

Frame slots, in pack order:
  REQUIRED (8 moods): content happy thinking excited
                      smug worried grumpy sleepy
  OPTIONAL extras, included only if the file exists, in this order:
                      battle_ready battle_attack battle_damage
                      battle_win battle_lose walk_1 walk_2
                      dead working
  Postcard slots: 2 reserved blank slots appended automatically
                  (agent pushes one-off pictures into them later).

IMPORTANT positions: dead must land at frame index 15 and working at
16 for firmware to find them, which only happens when ALL battle+walk
extras are present before them. This wrapper warns if dead/working
exist but earlier extras are missing. Fallbacks if absent: no dead
frame -> worried face is shown when the agent link is down; no
working frame -> thinking face. Missing battle/walk frames just
disable those animations.

Examples:
    python3 AGENTS/make_pack.py --src my-faces --name my-pack
    python3 AGENTS/make_pack.py --src my-faces --name my-pack --out my.pack.bin
    python3 AGENTS/make_pack.py --list-slots

Then push it to the PET (no cable needed, firmware v3.5.3+):
    python3 petlink/petlink_agent.py pack push my.pack.bin

Needs Pillow:  pip install "Pillow>=10.0"
"""
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "themepacks"))
try:
    import build_pack
except ImportError as e:
    sys.exit(f"ERROR: cannot import themepacks/build_pack.py ({e}).\n"
             "Run from inside the OpenPET repo. Missing Pillow? "
             "pip install \"Pillow>=10.0\"")

EXTRAS = ["battle_ready", "battle_attack", "battle_damage",
          "battle_win", "battle_lose", "walk_1", "walk_2",
          "dead", "working"]
EXTS = (".png", ".jpg", ".jpeg", ".webp")


def find(src: Path, slot: str) -> Path | None:
    for ext in EXTS:
        p = src / f"{slot}{ext}"
        if p.exists():
            return p
    return None


def main() -> int:
    ap = argparse.ArgumentParser(
        description="Build + verify an OpenPET theme pack from a folder.")
    ap.add_argument("--src", type=Path,
                    help="folder holding <slot>.png/.jpg images")
    ap.add_argument("--name", default="my-pack",
                    help="pack name stored in header (max 25 chars)")
    ap.add_argument("--out", type=Path,
                    help="output file (default: <name>.pack.bin)")
    ap.add_argument("--no-postcard-slots", action="store_true",
                    help="do not reserve the 2 postcard slots")
    ap.add_argument("--list-slots", action="store_true",
                    help="print required/optional slot names and exit")
    args = ap.parse_args()

    if args.list_slots:
        print("REQUIRED:", " ".join(build_pack.MOODS))
        print("OPTIONAL:", " ".join(EXTRAS))
        print("Name files <slot>.png (or .jpg/.jpeg/.webp) in one folder.")
        return 0
    if not args.src:
        ap.error("--src is required (folder of slot images); "
                 "try --list-slots")
    if not args.src.is_dir():
        sys.exit(f"ERROR: --src folder not found: {args.src}")

    missing = [m for m in build_pack.MOODS if not find(args.src, m)]
    if missing:
        sys.exit("ERROR: missing required mood images: "
                 + ", ".join(missing)
                 + f"\nPut {missing[0]}.png (etc.) in {args.src}. "
                   "All 8 moods are required; extras are optional.")

    # build_pack.build() wants <slot>.png exactly; stage symlinks/copies
    # of whatever format was found into a temp dir.
    import shutil
    import tempfile
    extras_present = [e for e in EXTRAS if find(args.src, e)]
    for special, want_index in (("dead", 15), ("working", 16)):
        if special in extras_present:
            index = 8 + extras_present.index(special)
            if index != want_index:
                print(f"WARNING: {special} lands at frame {index}, "
                      f"firmware looks at {want_index}. Add the missing "
                      "battle_*/walk_* images before it, or remove "
                      f"{special} (fallback face will be used).")

    out = args.out or Path(f"{args.name}.pack.bin")
    with tempfile.TemporaryDirectory() as td:
        stage = Path(td)
        for slot in build_pack.MOODS + extras_present:
            shutil.copyfile(find(args.src, slot), stage / f"{slot}.png")
        build_pack.build(args.name, stage, out,
                         extras=extras_present,
                         postcard_slots=0 if args.no_postcard_slots else 2)
    rc = build_pack.verify(out)
    if rc != 0:
        sys.exit("ERROR: pack built but VERIFY FAILED - do not push it.")
    print(f"OK: {out} verified. Push with:\n"
          f"  python3 petlink/petlink_agent.py pack push {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
