# OpenPET tools

![The OpenPET Configurator main window](configurator-screenshot.png)


## Configurator (`configurator.py`)

A one-file desktop GUI for setting up and maintaining an OpenPET
pet (ESP32-S3 reference build), replacing miniterm sessions and
typed serial incantations. Design: `../configurator-design.md`.

### Run it

Easiest (Linux/macOS) — creates a local `.venv` on first run
(`--system-site-packages`, for tkinter) and installs
`requirements.txt` (pyserial + esptool) into it, never touching
system Python:

```
./run-configurator.sh
```

Or by hand:

```
python3 -m venv --system-site-packages .venv
.venv/bin/pip install -r requirements.txt
.venv/bin/python configurator.py
```

(`--system-site-packages` matters: tkinter comes from the system
`python3-tk` package, and a plain venv can't see it.)

Requirements:

- **pyserial** — serial access (see `requirements.txt`). Without
  it the tool still opens and the storage panel works; the serial
  panels say what's missing.
- **websockets** — *optional, and not in `requirements.txt`, by
  design* (Marcus, Dec 23, 2026): the configurator stays serial-only;
  relay testing is the agent's job, done with the user over PetLink.
  The Security tab's **Test through relay** button remains for anyone
  who installs websockets manually (`.venv/bin/pip install websockets`);
  everything else works without it.
- **tkinter** — stdlib. Ships with Python on Windows; on Linux it
  may need the distro package (e.g. `sudo apt install python3-tk`).
- **esptool** (ROM flashing) — included in `requirements.txt`, so
  the venv launcher installs it and the Firmware tab works out of
  the box. A system esptool on PATH also works. (Dec 22, 2026:
  it was missing from requirements and the flash command failed
  on a fresh laptop.)

### Linux: "Permission denied: '/dev/ttyACM0'"

Serial ports belong to the `dialout` group; a fresh user usually
isn't in it. One-time fix:

```
sudo usermod -aG dialout $USER
```

Then **log out and back in** (group membership only applies to new
sessions — a new terminal is not enough). Verify with `groups`.
Quick-and-dirty alternative for one session:
`sudo chmod 666 /dev/ttyACM0` (resets on replug; not a habit).

No build step, no installer: copy this folder (script, launcher,
requirements) onto a bench machine and run the launcher.

### Tabs

Five tabs, with the storage bar pinned at the bottom of the
window, visible on every tab (it is needed on each page: pack
size vs the themepack partition, firmware/plugins vs the app
partition). The bar updates **live** as selections change on any
tab — ROM file, pack file, plugin checkboxes.

1. **Connect** — serial port picker (auto-refresh; remembers the
   last port) and the serial monitor: scrolling log + send box;
   the firmware's mood letters (Content/Happy/Thinking/Excited/
   Smug/Worried/Grumpy/Sleepy, plus IMU dump and help) as buttons.
   Buttons send letter + newline — required since firmware
   v3.4.30, where a command letter only counts alone on its line.
2. **Configure** — Wi-Fi networks (up to 4), relay URL and device
   id, sent as the one-shot `>config={...}` JSON the v3.1+
   firmware speaks (extra networks go as `>wifi_add=` /
   `>wifi_pass=` pairs). The Device key field is a read-only
   mirror of the Security tab (pending generated key, or a
   set/not-set placeholder) with a jump button into that tab.
   **Read from PET** (one button) pulls the whole
   `>link_status` reply back: saved SSIDs (passwords never
   shown - placeholder, never sent back), relay URL, device
   id, device name, and device key shown as `******` when set.
   Also Reboot and Forget config (`>link_reset`, confirmed).
   Provisioning lines are sent newline-prefixed: firmware only
   recognises `>` at line start, otherwise command letters
   leak into the single-letter mood parser.
3. **Security** — generate/upload the three keys (approval
   secret, relay device key, relay agent key) in one ceremony.
   **Generate** and **Upload** are separate buttons: generating
   makes a 32-byte key in memory only and never touches the
   device; uploading warns about the overwrite consequence
   first. Keys are **never saved** by the tool (no settings, no
   disk, no log) — copy each where it belongs (agent config;
   relay hashes via `petlink_provision.py`) before closing.
   The agent key has no upload button: it never goes on the
   PET. A status readback shows set/not-set from the device.
   Uploading the approval secret **automatically runs a local
   authorize test** over serial (firmware v3.4.25+): a popup
   says "Confirm on the device", the PET shows a test prompt,
   and the signed answer is verified against the new key —
   no relay needed; popup Cancel dismisses the device prompt
   too. **Test through relay** is the separate end-to-end
   proof (real signed prompt via the relay, HMAC-verified
   verdict; needs the optional `websockets` package, the PET
   online, and the agent key registered on the relay). The
   Instructions intro stays static at the top; the approval /
   device / agent / test sections collapse with dropdown
   arrows so the tab fits small screens.
4. **Theme Packs** — pick an SRPK `.pack.bin`; it is validated on
   the PC first (header + payload CRC, exactly as the firmware
   checks it), then streamed over the port with a progress bar
   while the tool watches for `PACK OK` / `PACK FAIL`. (Pack
   viewer/editor are future work — see
   `../configurator-design.md` v2 notes.)
5. **Firmware** — esptool flashing with the board rules baked
   in: chip `esp32s3`; app image at `0x10000` by default (keeps
   provisioning); full image at `0x0` only behind an explicit
   "wipes provisioning" checkbox plus a confirmation, stamped
   DIO/40 MHz; a `--no-stub` toggle for broken distro esptool
   builds. Before flashing, the selected file is classified
   (content sniff: partition-table magic at `0x8000` + app
   header at `0x10000` = merged full image; `0xE9` at offset 0
   with no partition table = app image; filename `-full`/`-app`
   as fallback) and checked against the mode radio — a
   mismatch blocks the flash with an explanation and a
   one-click mode switch, because a full image written at
   `0x10000` boot-loops the device ("Factory app partition is
   not bootable"; happened 2026-12-10). Unidentifiable files
   warn and need explicit confirmation. Also the **device
   name** field (boot splash subtitle,
   firmware v3.4.2+; send/read over serial) and the **plugin
   panel**: base features locked on, modules (Battles, Alarm
   clock, Approval token) as checkboxes with size estimates.
   Toggling modules updates the projected app size in the
   storage bar immediately. Status honesty: Battles and the
   authorize primitive are already compiled into current firmware
   (authorize is base-app plumbing, not a plugin), and the alarm
   clock is designed, not built — the checkboxes do not reflect
   that yet. **Projection only, for now:**
   selecting modules does not yet compile a custom ROM — the
   ROM builder compile step is coming, and the UI says so;
   flashing writes the selected file unchanged.

**Storage bar** (pinned bottom): the flash layout as one
horizontal bar — total on the far right, proportional segments
for the bootloader, partition table, and every row of
`partitions.csv` (path selectable), gaps shown as unallocated.
(Note: the gallery ring at 0x300000 is raw flash, not a
`partitions.csv` row, so the bar shows that megabyte as
unallocated even though firmware v3.4.27+ uses it.)
The app segment shows the selected ROM's size as its used
portion, with the plugin-projected size as a hatched overlay +
marker; the themepack segment does the same for the selected
pack. Over-budget states paint red and say so in the summary
line (selected / projected / headroom / pack). Tiny regions get
leader-line labels above the bar; a legend under the bar lists
every segment's offset, size, used and free.

The monitor and the uploaders never fight over the port: uploads
and flashing take the port exclusively and the monitor reconnects
afterwards (stated in the UI).

Settings (last port, file paths, flash size, device name,
plugin selection) persist in
`~/.openpet-configurator.json`. **Keys never do** — Security tab
values exist in memory only. Nothing device-specific is
hard-coded — ids, URLs and paths are form fields or defaults.

### Headless checks

```
python3 configurator.py --selftest   # data-model verification
python3 configurator.py --smoke      # build the window once (Xvfb)
```

## Board profiles (`boards/*.json`, `board_profiles.py`)

One JSON file per supported board — the configurator's board
dropdown is a directory listing of `boards/`, so adding a board
means adding one profile file, not forking the firmware (design:
`../configurator-design.md`, "Board profiles + compile tab",
Dec 27, 2026). JSON on purpose: human-readable and portable to
other agents/tools without Python.

A profile is one source of truth for three consumers: the
firmware build (generated `board_config.h`), the art pipeline
(display width/height = frame dimensions), and the configurator
(flash chip/offsets, partition layout, button UX mode).

Current profiles:

- `lolin-s3-mini-pro.json` — the original reference board
  (ESP32-S3FH4R2, 4 MB flash / 2 MB PSRAM, 128x128, three-button
  UX). Complete; transcribed from `board_pins.h`,
  `platformio.ini`, and `partitions.csv`.
- `gaqqee-esp32-s3-lcd-1.47b.json` — candidate replacement
  (ESP32-S3R8, 16 MB / 8 MB, 172x320 ST7789, QMI8658, onboard
  charger, no user buttons -> one-button UX: hold = YES,
  tap = NO). **Unprobed:** unknown pins are explicit `null`
  values with `_todo_<field>` notes. Never invent a pin number
  to fill a null — the TODO report is the probing checklist for
  when the board arrives.

`board_profiles.py` (stdlib only) loads, validates, and
generates headers:

```
python3 board_profiles.py list
python3 board_profiles.py validate [profile-id]
python3 board_profiles.py header <profile-id> [-o board_config.h]
python3 test_board_profiles.py   # smoke test, no hardware
```

Validation checks required fields and types; a required field
may be `null` only with a `_todo_` note explaining it, and those
are reported as TODOs, not errors. The header generator emits
`#define`s for known values (names match `board_pins.h` and the
TFT_eSPI build flags) and TODO comments for unknown ones, so an
unprobed board fails loudly at compile time instead of silently
using a wrong pin. The smoke test proves the generated LOLIN
header reproduces every `board_pins.h` define exactly.
