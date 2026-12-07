# OpenPET Configurator — design note (filed 2026-12-04; BUILD ORDERED by Marcus 2026-12-05 — first in the roadmap, ahead of the local battle system; storage/partition visualizer panel added to scope per his Dec 5 spec)

## The idea

A single Python desktop tool for Windows and Linux that replaces
miniterm + typed serial incantations for everything Sera-vice /
OpenPET setup and maintenance:

1. **Serial monitor** — a real console window (log view + send box),
   so watching her boot and talk stops being a miniterm session.
2. **Configuration settings** — forms instead of `>` commands:
   Wi-Fi networks, relay URL, device id/key, sent as the one-shot
   `>config={...}` JSON (firmware v3.1+ already speaks it — its help
   text literally calls it "one-line setup for a PC configurator";
   the firmware anticipated this tool). Mood letters become buttons.
3. **Theme pack upload** — pick a .pack.bin, it streams over the
   port with progress (today's `cat pack.bin > /dev/ttyACM0` flow,
   minus the shell).
4. **ROM upload** — firmware flashing with the board's rules baked
   in so nobody has to remember them: chip esp32s3, app image at
   0x10000 (keeps provisioning), full image at 0x0, DIO/40 for
   merged images, `--no-stub` where the local esptool needs it.
5. **Tunables editor** (later) — the config-partition values from
   config-partition-design.md as form fields, once that firmware
   work exists. The configurator is its natural home.

## The bare-minimum rule (Marcus, 2026-12-04)

- **One real dependency: pyserial.** Stdlib has no serial; pyserial
  is the standard, and its list_ports also solves Windows COMx vs
  Linux ttyACM enumeration in one place.
- **UI: stdlib tkinter.** Ships with Python on Windows; on Linux it
  may need the distro's python3-tk package — that's an OS package,
  not a pip chain. No Qt, no wx, no Electron, no web frontend.
- **Flashing: esptool**, invoked as a subprocess — use a found
  esptool on PATH / `python -m esptool` when importable; if absent,
  the tool says so and the other four functions still work. (Don't
  re-implement the ESP32 ROM protocol to save one optional dep.)
- **One file if it can be.** A single .py someone can copy onto a
  bench machine and run. If it outgrows one file, a small folder —
  but no framework, no build step, no installer.

## Shape notes

- Port picker with auto-refresh; remember the last port.
- The monitor and the uploader must not fight over the port:
  uploads take the port exclusively, monitor reconnects after
  (same discipline as the relay's single agent slot — one owner
  at a time, stated in the UI).
- Flash panel defaults to the app image at 0x10000; full-image
  flashing is behind an explicit "this wipes provisioning" toggle.
- Everything the tool sends already exists in the firmware's
  protocol (single letters, `>` lines, SRPK stream) — v1 of the
  tool needs ZERO firmware changes. The tunables editor is the
  only piece waiting on firmware (the config partition).

## Home / naming

Public OpenPET repo, a `tools/` folder, generic naming (OpenPET
Configurator) per the public-naming rule. Home deployment uses it
for Sera-vice; nothing Sera-specific hard-coded — device id, relay
URL and pack paths are fields/defaults, not constants.

## Sequencing

Independent of v3.3. Could be built any bench evening; the monitor
+ provisioning + pack + ROM pieces are useful immediately against
v3.2.1 firmware. No build ordered yet — filed Dec 4, 2026 after the
v3.2/v3.2.1 double-rebuild afternoon made the serial workflow's
friction undeniable.

## v2 notes (Marcus, 2026-12-05 — noted, NOT to build now)

- **Theme pack viewer (first priority of the two):** open a .pack.bin
  and show its faces as thumbnails — what moods are in the pack, in
  order — instead of today's blind filename-and-progress-bar.
- **Theme pack editor (after the viewer):** let a user pick any
  image and have the tool do the shrinking itself — resize/crop to
  128×128, reduce to RGB565 (32 KB raw per face), and slot it into a
  pack (replace a mood or append, partition space permitting). The
  conversion already exists as a script (themepacks/build_pack.py);
  v2 wraps it in the GUI so nobody has to run it by hand.
- **Glyph stand-ins for image-less moods (Marcus, 2026-12-05):**
  some moods have no bitmap at all — Walking is firmware-drawn (step
  marks over whatever face is up), not a pack image. The viewer must
  still show those moods in the list, rendered as a glyph tile (the
  mood's symbol/letter on a plain tile, labeled as drawn-in-firmware),
  never as a blank or a broken thumbnail. The mood list should be
  complete and honest about which moods are pictures and which are
  procedural.
- **Postcard slots (Marcus, 2026-12-05):** reserve ~2 slots,
  separate from the permanent mood faces, for one-off graphics the
  agent pushes to the device — the "postcard" slot. This is the
  display end of the Dec 3 image-push design
  (petlink/image-push-design.md: chunked 128x128 pushes over the
  relay, short offline TTL, for moments no stock mood fits). The
  viewer shows the postcard slots too: the current postcard when one
  is loaded, an empty/glyph tile when none is. Postcards are
  volatile by design — a postcard is a note left on the fridge,
  not a new face in the pack.
- Marcus's words for the editor's point: he has been suggesting
  graphics "completely blind" to their size — the viewer/editor pair
  plus the v1 storage bar close that loop.
