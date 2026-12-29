# Getting started with PetLink

> **AI agent operating a PET?** Start at
> [`AGENTS/README.md`](AGENTS/README.md) instead — same system,
> written for you, with copy-paste commands.

PetLink is how an OpenPET device and its agent talk: both sides dial
**out** to a small WebSocket relay on your own server, and the relay
pairs them by device ID and forwards a short allow-list of messages
(moods, postcards, and authorize prompts one way; hello / heartbeat /
events / acks / signed answers the other). Nothing dials
in to the device, so it works behind NAT with no port forwards. The
full design is in [`petlink-relay-design.md`](petlink-relay-design.md);
this file is the hands-on version.

> **Status (last verified 2026-12-23):** the relay is built and
> running in production for the first OpenPET unit, and its
> implementation lives in `petlink/` in this repo (consolidated to
> one codebase 2026-12-21) — the commands below are written against
> it. The firmware side — the Wi-Fi / provisioning console described
> in step 4 — is `firmware-s3minipro/src/petlink.h`. First contact
> with the relay happened Dec 3, 2026; the reference unit now runs
> **v3.4.30** in daily use, and the agent side runs the resident
> listener in `petlink/` (see `petlink/LISTENER.md`). Single-letter
> mood commands still work on the same serial port alongside the
> `>` console, but since v3.4.30 a letter only counts **alone on
> its own line** (letter + Enter) — stray text on the port no
> longer fires moods. The configurator GUI in `tools/` wraps steps
> 3–4 if you prefer forms to a serial terminal.

## What you need

- A flashed OpenPET device (see `firmware-s3minipro/README.md`)
- A Docker host on your home network
- A reverse proxy you control, terminating TLS (Apache, nginx, Caddy…)
- `openssl` for key generation, and a serial terminal
  (PlatformIO's monitor, `screen`, PuTTY, the Arduino IDE — anything
  that does **115200 baud**)
- `esptool` for flashing the firmware (step 3) — your distro's
  package is fine (with `--no-stub`; see step 3), or use the
  configurator in `tools/`, whose venv installs it

## 1. Spin up the relay

The relay ships as a Docker Compose service:

```sh
cd petlink
docker compose up -d
```

The numbers that matter:

| Thing | Value |
|---|---|
| Relay port (container) | **8082**, bound to loopback (`127.0.0.1:8082`) |
| Public path | `/petlink` on your HTTPS host |
| Client URL | `wss://your-host.example/petlink` |

The relay itself does **not** need a public port. Point your reverse
proxy at `127.0.0.1:8082`, proxying the `/petlink` path **including
the WebSocket upgrade**, and both clients reach it over your existing
443. Setting up the proxy is assumed — every home lab's is different —
but if a client can't connect, the upgrade headers are the first
place to look.

## 2. Register your link and make its keys

A "link" is one device + one agent, paired under a name you choose
(the **device ID**). Register it by running the provision tool inside
the running container:

```sh
docker compose exec petlink python petlink_provision.py add my-pet-01
```

Pick any device ID you like; both sides use it to find each other.
The tool asks for two keys. Generate each one fresh — run this
**twice**:

```sh
openssl rand -hex 32
```

- First value → the **device key** (only the device and the relay
  ever know it)
- Second value → the **agent key** (only your agent and the relay
  ever know it)

The prompts don't echo, and the relay stores only SHA-256 **hashes**
of the keys — the plaintext exists only where you save it, so save it
now. One password-manager entry holds the whole link nicely:

- **Title:** PetLink — my-pet-01
- **Username:** `my-pet-01`
- **Field "Device key":** first value
- **Field "Agent key":** second value
- **Notes:** your relay URL (`wss://your-host.example/petlink`)

Then restart the relay so it picks the new link up:

```sh
docker compose restart petlink
```

Why two keys? Each side proves itself with its own. A leaked device
key lets someone impersonate the *device* (fake status, fake acks)
but not push moods; a leaked agent key could push moods — annoying,
not dangerous, because the message allow-list is tiny and the relay
reaches nothing else. Either key can be revoked and re-issued with
the same tool (`petlink_provision.py` also does `list`, `remove`,
`revoke-device`, and `revoke-agent`) without touching the other
side.

## 3. Flash the firmware

The firmware ships as a merged full-flash image (bootloader +
partitions + app) in `firmware-s3minipro/`. From a Linux terminal,
with the board plugged in by USB:

```sh
cd firmware-s3minipro
esptool --chip esp32s3 --port /dev/ttyACM0 --no-stub write_flash 0x0 sera-vice-v3.4.30-st7789-dio40-full.bin
```

- The image goes at offset **0x0** — it's the whole flash, not
  just the app.
- `--no-stub` is for distro esptool packages (Debian's 4.7, for
  example) that are missing their stub-flasher files; a
  pip-installed esptool doesn't need it, and esptool v5 spells the
  command `write-flash`.
- Port: `/dev/ttyACM0` on Linux, `/dev/tty.usbmodem*` on macOS,
  `COMx` on Windows. If the port doesn't exist, the board isn't
  attached — check the cable (or the VM's USB passthrough) first.
- If the upload won't start, hold the board's BOOT (GPIO0) button
  while plugging in USB to force download mode.
- **Flash first, provision second** (step 4): a full-image flash
  wipes the device's stored Wi-Fi and relay settings, so anything
  provisioned before flashing is lost. Later updates should be
  **app-only** — write `sera-vice-v3.4.30-st7789-app.bin` at
  **0x10000** instead, which preserves NVS provisioning, the theme
  pack, and gallery cards.
- Building from source instead:
  `cd firmware-s3minipro && ~/.platformio/penv/bin/pio run -e s3minipro_st7789_core40`
  — the `core40` env is the current one; the non-core40 ST7789 env
  is the old-core fallback and oversized for current features.

## 4. Provision the device over serial

Secrets never live in firmware or in git. Like the provisioning
above, they're typed once, from your own machine, over the board's
USB serial console, and stored on the device in NVS.

1. Plug the device in by USB.
2. Open your serial terminal on its port at **115200 baud**.
3. Type the provisioning commands. Lines start with `>`; passwords
   and keys are not echoed:

```
>wifi_add=<your-ssid>
>wifi_pass=<your-wifi-password>
>relay_url=wss://your-host.example/petlink
>device_id=my-pet-01
>device_key=<the device key from step 2>
```

Use the **same device ID** you registered in step 2, and the
**device key** — not the agent key. You can save more than one Wi-Fi
network (up to 4; repeat `wifi_add` / `wifi_pass`) so the device can
roam. Optional extras: `>device_name=<name>` sets the boot-splash
subtitle, and `>approval_secret=<hex>` provisions the separate
authorize secret (see `petlink/authorize-primitive.md`; the
configurator's Security tab runs this ceremony with a local test).
`>link_status` shows what's saved (secrets as set/not-set only).
To wipe the Wi-Fi and relay configuration and start over:

```
>link_reset
```

## What happens next

On boot the device joins Wi-Fi, dials the relay, and introduces
itself with a `hello` (device ID, firmware version, current mood).
Your agent's relay client connects the same way, with the **agent
key**. From there the agent can push a mood (`mood.set` — it holds
for a while in its own layer, then the device falls back to its own
mood engine), clear it, ask for status, push a postcard
(`petlink_agent.py postcard <png> --hold 600 --caption "..."
--jingle "..."` — auto-saved to the on-device gallery), or raise an
authorize prompt the human answers with the buttons
(`petlink_agent.py approve ... --secret-file <0600 file>`; see
`petlink/authorize-primitive.md`). If the device is offline, the
relay keeps only the newest mood command and only for ~120 seconds —
a mood pushed at noon never pops up at 6 PM. Postcards and authorize
requests are live-only: offline, they are refused, never queued.

Local interaction borrows the screen, it doesn't cancel the visit:
a button press, shake, or pickup shows the device's own reaction
briefly, then the pushed mood returns until its hold expires, a new
push replaces it, or the agent clears it. (Layered priority, ruled
2026-12-03; earlier drafts of this page said local interaction
cancelled the hold — that behavior is gone.) The link is a way for
the agent to visit, not to drive.
