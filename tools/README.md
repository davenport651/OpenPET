# OpenPET tools

![The OpenPET Configurator main window](configurator-screenshot.png)


## Configurator (`configurator.py`)

A one-file desktop GUI for setting up and maintaining an OpenPET
pet (ESP32-S3 reference build), replacing miniterm sessions and
typed serial incantations. Design: `../configurator-design.md`.

### Run it

```
python3 configurator.py
```

Requirements:

- **pyserial** — the tool's one real dependency:
  `pip install pyserial`. Without it the tool still opens and the
  storage panel works; the serial panels say what's missing.
- **tkinter** — stdlib. Ships with Python on Windows; on Linux it
  may need the distro package (e.g. `sudo apt install python3-tk`).
- **esptool** (optional, only for ROM flashing) — found on PATH or
  as `python -m esptool`. If absent, the flash panel says so and
  everything else still works.

No build step, no installer: copy the single file onto a bench
machine and run it.

### Tabs

Four tabs, with the storage bar pinned at the bottom of the
window, visible on every tab (it is needed on each page: pack
size vs the themepack partition, firmware/plugins vs the app
partition). The bar updates **live** as selections change on any
tab — ROM file, pack file, plugin checkboxes.

1. **Connect** — serial port picker (auto-refresh; remembers the
   last port) and the serial monitor: scrolling log + send box;
   the firmware's mood letters (Content/Happy/Thinking/Excited/
   Smug/Worried/Grumpy/Sleepy, plus IMU dump and help) as buttons.
2. **Configure** — Wi-Fi networks (up to 4), relay URL, device
   id and device key, sent as the one-shot `>config={...}` JSON
   the v3.1+ firmware speaks (extra networks go as
   `>wifi_add=` / `>wifi_pass=` pairs). Also Link status, Reboot,
   and Forget config (`>link_reset`, with a confirmation).
3. **Theme Packs** — pick an SRPK `.pack.bin`; it is validated on
   the PC first (header + payload CRC, exactly as the firmware
   checks it), then streamed over the port with a progress bar
   while the tool watches for `PACK OK` / `PACK FAIL`. (Pack
   viewer/editor are future work — see
   `../configurator-design.md` v2 notes.)
4. **Firmware** — esptool flashing with the board rules baked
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
   storage bar immediately. **Projection only, for now:**
   selecting modules does not yet compile a custom ROM — the
   ROM builder compile step is coming, and the UI says so;
   flashing writes the selected file unchanged.

**Storage bar** (pinned bottom): the flash layout as one
horizontal bar — total on the far right, proportional segments
for the bootloader, partition table, and every row of
`partitions.csv` (path selectable), gaps shown as unallocated.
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
`~/.openpet-configurator.json`. Nothing device-specific is
hard-coded — ids, URLs and paths are form fields or defaults.

### Headless checks

```
python3 configurator.py --selftest   # data-model verification
python3 configurator.py --smoke      # build the window once (Xvfb)
```
