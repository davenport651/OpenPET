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

### Panels

1. **Serial port** — picker with auto-refresh; remembers the last
   port used.
2. **Serial monitor** — scrolling log + send box; the firmware's
   mood letters (Content/Happy/Thinking/Excited/Smug/Worried/
   Grumpy/Sleepy, plus IMU dump and help) as buttons.
3. **Configuration** — Wi-Fi networks (up to 4), relay URL, device
   id and device key, sent as the one-shot `>config={...}` JSON
   the v3.1+ firmware speaks (extra networks go as
   `>wifi_add=` / `>wifi_pass=` pairs). Also Link status, Reboot,
   and Forget config (`>link_reset`, with a confirmation).
4. **Theme pack upload** — pick an SRPK `.pack.bin`; it is
   validated on the PC first (header + payload CRC, exactly as the
   firmware checks it), then streamed over the port with a
   progress bar while the tool watches for `PACK OK` / `PACK FAIL`.
5. **ROM upload** — esptool flashing with the board rules baked
   in: chip `esp32s3`; app image at `0x10000` by default (keeps
   provisioning); full image at `0x0` only behind an explicit
   "wipes provisioning" checkbox plus a confirmation, stamped
   DIO/40 MHz; a `--no-stub` toggle for broken distro esptool
   builds.
6. **Storage** — the flash layout as one horizontal bar: total on
   the far right, proportional segments with dividers for the
   bootloader, partition table, and every row of `partitions.csv`
   (path selectable), gaps shown as unallocated. The app segment
   shows the selected firmware `.bin`'s size as its used portion;
   the themepack segment does the same for a `.pack.bin`. Tiny
   regions get leader-line labels above the bar; a legend under
   the bar lists every segment's offset, size, used and free.

The monitor and the uploaders never fight over the port: uploads
and flashing take the port exclusively and the monitor reconnects
afterwards (stated in the UI).

Settings (last port, file paths, flash size) persist in
`~/.openpet-configurator.json`. Nothing device-specific is
hard-coded — ids, URLs and paths are form fields or defaults.

### Headless checks

```
python3 configurator.py --selftest   # data-model verification
python3 configurator.py --smoke      # build the window once (Xvfb)
```
