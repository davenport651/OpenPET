# Getting started with SeraLink

SeraLink is how an OpenPET device and its agent talk: both sides dial
**out** to a small WebSocket relay on your own server, and the relay
pairs them by device ID and forwards a short allow-list of messages
(moods one way; hello / heartbeat / events the other). Nothing dials
in to the device, so it works behind NAT with no port forwards. The
full design is in [`seralink-relay-design.md`](seralink-relay-design.md);
this file is the hands-on version.

> **Status (Nov 2026):** the relay is built and running in production
> for the first OpenPET unit. The firmware side — the Wi-Fi /
> provisioning console described in step 3 — arrives with firmware
> v3; the current v2 firmware speaks single-letter mood commands over
> the same serial port (see `mood-bridge/`). The relay implementation
> is being folded into this repo; until it lands, the commands below
> describe the reference deployment's layout.

## What you need

- A flashed OpenPET device (see `firmware-s3minipro/README.md`)
- A Docker host on your home network
- A reverse proxy you control, terminating TLS (Apache, nginx, Caddy…)
- `openssl` for key generation, and a serial terminal
  (PlatformIO's monitor, `screen`, PuTTY, the Arduino IDE — anything
  that does **115200 baud**)

## 1. Spin up the relay

The relay ships as a Docker Compose service:

```sh
cd seralink
docker compose up -d
```

The numbers that matter:

| Thing | Value |
|---|---|
| Relay port (container) | **8082**, bound to loopback (`127.0.0.1:8082`) |
| Public path | `/seralink` on your HTTPS host |
| Client URL | `wss://your-host.example/seralink` |

The relay itself does **not** need a public port. Point your reverse
proxy at `127.0.0.1:8082`, proxying the `/seralink` path **including
the WebSocket upgrade**, and both clients reach it over your existing
443. Setting up the proxy is assumed — every home lab's is different —
but if a client can't connect, the upgrade headers are the first
place to look.

## 2. Register your link and make its keys

A "link" is one device + one agent, paired under a name you choose
(the **device ID**). Register it by running the provision tool inside
the running container:

```sh
docker compose exec seralink python seralink_provision.py add my-pet-01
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

- **Title:** SeraLink — my-pet-01
- **Username:** `my-pet-01`
- **Field "Device key":** first value
- **Field "Agent key":** second value
- **Notes:** your relay URL (`wss://your-host.example/seralink`)

Then restart the relay so it picks the new link up:

```sh
docker compose restart seralink
```

Why two keys? Each side proves itself with its own. A leaked device
key lets someone impersonate the *device* (fake status, fake acks)
but not push moods; a leaked agent key could push moods — annoying,
not dangerous, because the message allow-list is tiny and the relay
reaches nothing else. Either key can be revoked and re-issued with
the same tool (`seralink_provision.py` also does `revoke` and
`list`) without touching the other side.

## 3. Provision the device over serial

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
>relay_url=wss://your-host.example/seralink
>device_id=my-pet-01
>device_key=<the device key from step 2>
```

Use the **same device ID** you registered in step 2, and the
**device key** — not the agent key. You can save more than one Wi-Fi
network (repeat `wifi_add` / `wifi_pass`) so the device can roam.
To wipe the Wi-Fi and relay configuration and start over:

```
>link_reset
```

## What happens next

On boot the device joins Wi-Fi, dials the relay, and introduces
itself with a `hello` (device ID, firmware version, current mood).
Your agent's relay client connects the same way, with the **agent
key**. From there the agent can push a mood (`mood.set` — it holds
for a while, then the device falls back to its own mood engine; any
button press, shake, or pickup cancels the hold instantly), clear it,
or ask for status. If the device is offline, the relay keeps only the
newest command and only for ~120 seconds — a mood pushed at noon
never pops up at 6 PM.

Local interaction always wins. The link is a way for the agent to
visit, not to drive.
