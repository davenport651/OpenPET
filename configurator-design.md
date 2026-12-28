# OpenPET Configurator — design note (filed 2026-12-04; BUILD ORDERED by Marcus 2026-12-05 — first in the roadmap, ahead of the local battle system; storage/partition visualizer panel added to scope per his Dec 5 spec)

**Status Dec 28, 2026: built and in daily use** (`tools/configurator.py`).
Dec 28 v3.5.1 updates: flash panel reads the selected bin's
embedded manifest (included plugins + versions only; absence =
not included; pre-v3.5.1 bins show contents unknown) and
displays it under the ROM picker. Dec 28 recore updates: plugin panel now shows the core list
(display/moods, buttons, buzzer, PetLink, authorize, postcards/text
cards, settings, pack push) locked-on with Battles (plugin #1,
measured 303 KB with/without delta incl. BLE stack) + Alarm clock
checkboxes — "Approval token" retired, authorize is core; board-
profile dropdown wired on the Firmware tab (selection recorded,
compile integration still future).
Landed since this note was filed: tabs + live storage bar + plugin
checkbox panel + full-vs-app guard (Dec 10), Security tab +
provisioning ceremony + Read-from-PET config read-back (Dec 17, see
bottom), venv launcher `tools/run-configurator.sh` with dialout
guidance (`afcfb47`) and esptool added to `tools/requirements.txt`
(`d86fa61`, Dec 22 fresh-laptop gap). Still NOT built: plugin compile
integration (the checkbox panel projects size only), theme-pack
viewer/editor, tunables editor. Next-step sequencing for the project
overall is Marcus's Dec 22 ruling (extract battles + plugin system,
then alarm) — the ROM builder rides that work.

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

- **One real dependency: pyserial.** *(Dec 2026 reality:
  `tools/requirements.txt` is pyserial + esptool — esptool joined
  Dec 22 because the flash tab needs it on a fresh laptop; the venv
  launcher installs both. `websockets` remains optional, for the
  relay test button only.)* Stdlib has no serial; pyserial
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
v3.2.1 firmware. *(Historical: build was ordered Dec 5, 2026 and it
has been built and extended since — see status at top.)* Filed
Dec 4, 2026 after the v3.2/v3.2.1 double-rebuild afternoon made the
serial workflow's friction undeniable.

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
  not a new face in the pack. *(Update Dec 22: postcards now also
  auto-save to the on-device Gallery — 16-card ring at 0x300000,
  v3.4.27, with stored jingles + Replay v3.4.30 — so "volatile"
  describes the pack slot, not the card's only copy. The pack
  viewer/editor itself is still unbuilt.)*
- Marcus's words for the editor's point: he has been suggesting
  graphics "completely blind" to their size — the viewer/editor pair
  plus the v1 storage bar close that loop.

## Tabs + live storage bar + plugin panel (built 2026-12-10)

Marcus's direction the same day, after the menu firmware landed:
tab out the configurator's functions, make the storage bar
actually work, and put plugin checkboxes where users can watch
the size consequence in real time.

- **Layout:** Connect (port + monitor) / Configure / Theme Packs
  / Firmware (ROM upload + device name + plugin checkboxes).
  The storage bar is **not** a tab and not Firmware-only: it is
  pinned in a frame at the bottom of the window, visible on
  every tab, because each page needs it (pack vs themepack
  partition, firmware/plugins vs app partition). Marcus's
  refinement, superseding the first sketch that put storage on
  the Firmware tab.
- **Storage-bar root cause:** the bar only recomputed on its own
  Reload button / flash-size change, and the ROM and pack
  pickers wrote to *different variables* than the storage panel
  read (duplicate file fields). Selecting files therefore never
  changed the bar — Marcus: "I have not seen anything change
  inside that bar chart." Fix: one source of truth (the Firmware
  tab's ROM field, the Theme Packs tab's pack field) with trace
  callbacks into a single `update_storage()`, plus over-budget
  state kept visible (used bytes are no longer silently clamped
  away; the segment records requested vs clamped and paints
  red).
- **Plugin panel:** core features shown locked-on; plugins
  Battles / Alarm clock as checkboxes per plugin-system-design.md
  (Dec 28, 2026 recore list — see status note at top; the original
  Dec 10 panel listed BLE as base and Approval token as a module,
  both superseded). Battles' size (303 KB) is the measured
  v3.5.0 with/without build delta including the BLE stack; Alarm
  (~8 KB) is a labeled estimate. Projection anchors on the
  selected ROM (or the current release size) and charges only
  the delta from the plugins already in that image.
- **Honesty rule:** selecting modules does **not** compile a
  custom ROM yet. The panel says so in plain text; the bar
  labels the number "estimated"; flashing writes the selected
  file unchanged. Next step when the ROM builder lands: invoke
  the firmware build with module defines from this panel and
  replace the projection with the real output size — the panel
  and bar are already shaped for it.
- **Device name** lives on the Firmware tab next to the flash
  upload (Marcus): send/read over serial (`>device_name=`,
  parsed back from `>link_status`), and it rides the Configure
  tab's `>config={...}` line when filled in. Firmware contract
  in firmware v3.4.2: NVS `device_name`, derived from device_id
  when unset.

## Full-vs-app mismatch guard (built 2026-12-10)

Same day the tabs landed, Marcus manually flashed the merged
`-dio40-full.bin` at the app offset `0x10000` and got a boot
loop: "Segment 0 ... overlaps bootloader stack / Factory app
partition is not bootable", repeating. Recovery was reflashing
the `-app.bin` at `0x10000` (bootloader, partition table,
provisioning and theme pack were never touched). He asked for
a check in the configurator so the tool can't do the same.

- **Classifier** (`classify_rom_image`): content first,
  filename fallback. Merged full image = `0xE9` at 0,
  partition-table magic `0x50AA` (bytes `AA 50`) at `0x8000`,
  app header `0xE9` at `0x10000` — verified against the
  v3.4.2 release artifacts. Plain app image = `0xE9` at 0 and
  no partition magic at `0x8000`. Filename containing `full`
  or `app` (not both) decides only when content is mute;
  content beats a lying filename. Neither signal → `unknown`.
- **Guard** (`start_flash`, before any esptool run): kind vs
  mode-radio mismatch blocks the flash with a dialog naming
  what the file appears to be, the selected mode, and the
  consequence (boot loop for full-at-`0x10000`; bootloader
  overwrite + provisioning wipe for app-at-`0x0`), offering a
  one-click switch of the mode to match the file, or cancel.
  No silent proceed. `unknown` warns and requires explicit
  confirmation. Switching into full mode still passes through
  the existing "wipes provisioning" checkbox + confirmation.
- **Storage bar** uses the same classifier
  (`rom_app_portion_size`) instead of guessing from the mode
  radio, so the app segment shows the true app portion of a
  merged image regardless of which radio is ticked, and bar
  and guard always agree.
- Selftest covers both real artifacts, filename-only cases,
  the inconclusive case, content-beats-filename both ways,
  and both mismatch directions.

## Security tab (built 2026-12-17, Marcus: "secure but easy")

Marcus's design, after the v3.4.24 authorize primitive landed
with serial-only secret provisioning: a Security tab that
generates and uploads keys so nobody types
`>approval_secret=...` by hand.

- **Generate and Upload are separate buttons.** Generate makes a
  32-byte hex key (OS CSPRNG) in memory and shows it for copying;
  it never touches the device. Upload is the destructive act and
  warns first, naming the consequence (approval secret: agent
  cannot ask until its config matches; device key: PET cannot
  authenticate until the relay registers the new hash).
  Re-generating over a shown key also confirms, since the old
  value becomes unrecoverable in the tool.
- **Never saved.** Keys live in memory only - no settings file,
  no disk, no serial log (upload lines are not echoed by the
  tool or the firmware). Closing the configurator forgets them;
  the UI says so. Copy is user-initiated only, with a clipboard
  -history caveat in the status line. A Clear button wipes all
  three from memory.
- **Three keys, one ceremony:** approval secret (upload to PET +
  copy to agent `PETLINK_APPROVAL_SECRET`), device key (upload
  to PET + hash registered via `petlink_provision.py`), agent
  key (never on the PET; copy to agent `PETLINK_AGENT_KEY` +
  hash registered alongside the device key). Relay registration
  stays on the relay host by design - the configurator shows
  the values to paste into its no-echo prompts, it does not
  reach into the relay.
- **Status readback:** after upload (and on demand) the tab
  sends `>link_status` and parses set/not-set for device_key
  and approval_secret. Values are never shown by the device.
- **Two tests, labelled for what they prove** (Marcus,
  2026-12-17, after the relay-only test failed on a bench with
  no relay deployed yet):
  - **Test authorize locally (serial)** — the provisioning
    ceremony. Uploading the approval secret AUTOMATICALLY
    starts it: popup says "Confirm on the device", the PET
    shows a local test prompt (firmware v3.4.25+
    `>approval_test=<nonce>`), and the signed verdict returns
    over serial. The configurator verifies the HMAC against
    the in-memory key — acceptance signed with the new key
    clears the popup with a PASSED status. Popup Cancel
    dismisses the prompt on the device too (signed `cancel`
    verdict). Deny/timeout/busy/no-secret/bad-MAC each report
    distinctly; pre-v3.4.25 firmware (unknown command, or no
    prompt ack) reports that the local test needs v3.4.25+ and
    that the secret upload itself still landed. Protocol:
    `petlink/authorize-primitive.md`.
  - **Test through relay** — end-to-end proof: fires a real
    signed authorize prompt ("Configurator test - press YES")
    through the relay using the in-memory approval secret +
    agent key and the Configure tab's Relay URL / Device ID,
    and reports the HMAC-verified verdict. Prerequisites
    (PET online, secret uploaded, agent hash registered,
    relay allow-list deployed) are stated in the section.
    `websockets` is an optional dependency for this button
    only (bare-minimum rule: pyserial stays the one real
    dependency); without it, it falls back to the serial
    status readback and says so.

### Security tab layout + Configure link (2026-12-17, same day)

Marcus's VM screen could not fit the tab, so its four key/test
sections (approval secret, device key, agent key, test) are
collapsible with dropdown-arrow headers, collapse state is
session-only, and the window height now caps to the display.
The intro is NOT a dropdown (Marcus correction, same day): it
covers every subsection, so it stays static on screen under a
generic "Instructions" header. The Configure tab's Device key
field is a read-only mirror of the Security tab (single source
of truth): a generated-but-not-uploaded key shows masked and
labelled "pending", otherwise a placeholder reports set/not-set
from the last `>link_status`; a "Security tab" button beside it
switches tabs, pulls the device section open, and focuses the
field. Send configuration transmits only a pending key, never
placeholder text. Configure also gained one "Read from PET" button (unified
2026-12-17 after hardware feedback - separate Read Wi-Fi /
Link status buttons were redundant, and an unguarded
`>link_status` sent mid-line leaked s/t/t/s into the mood
parser; provisioning sends are now newline-prefixed):
firmware already lists saved SSIDs in `>link_status` (passwords
are never shown), so read-back fills SSIDs with a placeholder
password sentinel that send logic withholds - an unchanged
network is skipped, an edited SSID with the placeholder still
in place is an error demanding the real password. No firmware
change was needed.

2026-12-17 follow-up: Read from PET fills Wi-Fi, relay URL,
device id, device name, and the device-key field (`******`
when set, like the Wi-Fi password placeholder); the reply is
parsed atomically on the trailing relay line and tolerates
pre-v3.4.24 firmware with no approval_secret line.

## Launcher + fresh-machine path (built Dec 22–23, 2026)

`tools/run-configurator.sh` creates/uses a local venv
(`--system-site-packages` so system tkinter is visible) and installs
`tools/requirements.txt` (pyserial + esptool) on first run — the
Dec 22 in-laws trip found a fresh laptop missing both. Dialout-group
guidance for serial-port permission is in the launcher/tooling
(`afcfb47`). Config read-back status, for the record: **partial but
real** — one "Read from PET" button fills Wi-Fi SSIDs (passwords
never shown; placeholder sentinel withheld on send), relay URL,
device id/name, and key set/not-set from `>link_status`
(`e7d8b5c`/`6441102`, verified in `tools/configurator.py`). Secrets
themselves are never read back, by design.

## Board profiles + compile tab (Marcus, Dec 27, 2026)

Context: LOLIN S3 Mini Pro US-shipping-blocked (Dec 25); Gaqqee
ESP32-S3-LCD-1.47B chosen as go-to board (Dec 27) — 8MB PSRAM /
16MB flash, 172x320 ST7789, QMI8658, built-in charger, no user
buttons (one-button UX: hold=YES, tap=NO; menu tap=next,
long-press=activate), buzzer always an add-on. Two boards minimum
from now on; more will come. Revives the early idea: configurator
builds firmware from source instead of only downloading binaries.

### Board profiles
- `boards/` folder of small profile files (JSON/dict): name, chip,
  flash/PSRAM, display W x H + driver, pin map (the board_pins.h
  contents as data), button count/UX mode, partition table.
- The dropdown is a directory listing. Another agent adding a
  board = adding one profile file, not forking firmware. Plugin
  philosophy applied to hardware.
- Auto-selection: esptool chip-ID + flash-size read before flash;
  firmware reports its board ID once running. Configurator proposes
  the board, human confirms. Dropdown for first flash, auto after.
- Profile is one source of truth, three consumers: firmware build
  flags / generated board_config.h, art pipeline frame dimensions
  (tall aspect fine — not married to square; text legibility win),
  configurator flash parameters.
- Pin the PlatformIO platform version for reproducible builds.

### Compile tab (Marcus's shape, Dec 27)
- New tab, blank by default, with an activation checkbox.
- Check it -> confirm dialog naming the download size (x GB
  toolchain) -> download runs with output tee'd into a progress
  frame in the tab.
- Once toolchain present: compiling options (board profile picker,
  plugin checkboxes — the existing size-projection panel gets its
  compile integration here).
- Bare-minimum rule preserved: pyserial+esptool path stays the
  default; toolchain is opt-in weight for builders. Prebuilt
  binaries for known boards remain the light path.

### Flash tab changes
- Board-type dropdown (starts with LOLIN S3 Mini Pro + Gaqqee
  1.47B), fed by the same profiles. **Dropdown landed Dec 28,
  2026** on the Firmware tab (summary + probing-TODO count;
  selection persisted; does not yet drive compile/flash).
- Can be handed the .bin filename just produced by the compile
  tab — compile -> flash is one flow, no file hunt.
- Profile format: JSON (Marcus, Dec 27) — human-readable and
  portable; other agents/tools can read it without Python.
