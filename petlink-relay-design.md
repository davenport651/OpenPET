# PetLink — a call-home relay for OpenPET

Status: design proposed by Marcus 2026-11-06, modelled on how the
official Muse Gadget firmware reached Muse, and approved in
principle the same day. **The relay was built and deployed by
DavWeb1 on 2026-11-17** (Docker, loopback port 8082 behind the home
reverse proxy, key-hash store, provision tool) and the first unit's
keys were registered 2026-11-30. Still to come: the firmware v3
WebSocket client + provisioning console, and Sera's side of the
client — both Sera-vice work. The hands-on setup lives in
`GETTING_STARTED.md`.

> **Update 2026-12-23:** all of the above shipped. Firmware PetLink
> client + serial provisioning are live (current firmware v3.4.30);
> postcards, gallery, jingles, and HMAC-signed authorize run over the
> relay (authorize proven local, relay YES/NO Dec 21, and from a
> foreign network Dec 22). Relay consolidated Dec 21 to one codebase:
> DavWeb1 runs the public `petlink/` relay from `/srv/OpenPET/petlink/`,
> duplicate private relay deleted. This file remains the design
> rationale; `petlink/README.md` is the operational doc.

## The pattern we are copying (Muse Gadget, observed live 2026-11-05)

1. The gadget carried an SDK token (`mgst_…`), baked into the build or
   provisioned at runtime over serial (`>sdk_token=…` → stored in NVS).
2. After joining Wi-Fi, it called the account API
   (`GET api.muse.ai/fetch_vms`, Bearer = SDK token) and got back a
   **directory**: its assigned VM's `wss://<vm-id>.hatch.metaaivm.com`
   URL plus a *separate per-VM credential*.
3. It dialled OUT to that WebSocket and kept it open: TLS → WebSocket
   upgrade → **Noise-protocol** encrypted session → `link.register`
   (a JSON self-description listing the commands it answers) → then
   heartbeats and `link.invoke` calls from Muse, executed locally,
   results returned on the same socket. Ours advertised exactly two
   commands: `device.health` and `device.discover`.
4. Nobody dialled IN to the gadget. The outbound socket is why it
   worked behind NAT on an isolated office LAN with no port forwards.
   On a drop it reconnected with backoff (observed live: WS 502 →
   2 s → 4 s → TLS → Noise handshake → `link.register` acked → open).

## Our version: one small relay, two outbound clients

```
 Sera (this VM)                DavWeb1's relay                 Sera-vice
 --------------                ----------------                 ---------
 relay client  -- wss ------>  pairs by device id   <------ wss -- firmware v3
 (agent key)                   validates keys,                   (device key)
                               forwards mood.set,
                               stores last command
                               only until it expires
```

- The relay is a tiny WebSocket service at home (DavWeb1: Docker +
  reverse proxy for TLS), e.g. `wss://<relay-host>/petlink`.
  Public documentation uses placeholder hosts and no real keys.
- **Both** sides dial out to it. It is a rendezvous, not a tunnel into
  the home LAN: it forwards an allow-listed set of JSON messages
  between the two paired clients and nothing else. It must never
  become a generic proxy, shell, file, or LAN relay.

## Provisioning (serial, runtime — never in firmware or git)

Following the gadget's example, secrets are typed by Marcus from his
own machine over the board's existing serial console and stored in
NVS. Lines start with `>`; the console already reserves that style:

```
>wifi_add=<ssid>            (then) >wifi_pass=<password>
>relay_url=wss://<relay-host>/petlink
>device_id=my-pet-01
>device_key=<random secret>
>link_reset                 (forget Wi-Fi + relay config)
```

No echo for passwords/keys. Multiple saved Wi-Fi networks (home +
office) so she can roam between them. Firmware ships with NO
credentials compiled in; the published source contains placeholders.

## Pairing keys

Marcus's "one made-up API key" is the bootstrap; the slightly
stronger shape costs nothing extra:

- **Two keys, one pair:** a `device_key` (only the board + relay know
  it) and an `agent_key` (only Sera + relay know it), each 32 random
  bytes, generated at setup. The relay stores **hashes**, maps both to
  `device_id`, and only forwards between members of the pair.
- A leaked device key lets someone impersonate the *device* (fake
  status/acks) but not push moods. A leaked agent key could push
  moods — annoying, not dangerous, because the command allow-list is
  tiny and there is no path from the relay to anything else.
- Keys travel inside the TLS connection (first `hello` message),
  never in the URL (URLs land in proxy logs). Unauthenticated sockets
  are closed within seconds. Either key can be revoked/re-issued at
  the relay without reflashing; the board re-provisions over serial.

## Message protocol (v0, JSON, allow-listed)

Device → relay → Sera:

```json
{"type":"hello","device":"my-pet-01","fw":"3.0","pack":"chibi-sera","mood":"content"}
{"type":"heartbeat","uptime_s":1234,"rssi":-61,"mood":"content"}
{"type":"event","event":"button","detail":"ok"}        (also: shake, flip, pickup)
{"type":"mood.ack","id":"…","mood":"happy","held_until":1760000000}
```

Sera → relay → device:

```json
{"type":"mood.set","id":"…","mood":"thinking","hold_s":600,"reason":"build in progress"}
{"type":"mood.clear","id":"…"}
{"type":"status.get","id":"…"}
```

Rules:

- `mood.set` holds the pushed mood for `hold_s`, then the device
  falls back to its own mood engine. **Layered priority (Marcus's
  ruling, 2026-12-03, supersedes the original cancel-on-interaction
  rule — firmware v3.2):** the pushed mood lives in its own variable
  (`agent_mood` + expiry), separate from the local mood engine. A
  local interaction (button, shake, flip, pickup) may *temporarily
  outrank* it — her reaction face shows while the local mood lasts —
  but when the local mood passes, the display **returns to the
  pushed mood** for whatever of its hold remains. Only three things
  end a pushed mood: its hold expires, a new `mood.set` replaces it,
  or `mood.clear` removes it.
- If the device is offline, the relay keeps the newest command only
  until its expiry (suggested 120 s) — a mood pushed at noon must not
  pop up at 6 PM. `status.get` is answered from the relay's last
  heartbeat when the device is away.
- The relay stamps messages with server time in its `hello` reply, so
  the board gains a clock (desk-routine moods: morning greeting,
  evening sleepy) without NTP work.
- Reconnect with capped exponential backoff (2 s → 60 s), exactly
  like the gadget. Connectivity loss changes nothing locally: the
  mood engine is fully autonomous offline.

## Division of labour

- **DavWeb1:** relay service, TLS/reverse proxy, DNS, container,
  key-hash store, runbook. (Home server/network = his beat.)
- **Sera:** this protocol, the firmware v3 WebSocket client +
  provisioning console, and the Sera-side relay client (a small
  helper she calls to push a mood or read status) — plus the
  **agent-side listener** (`petlink/petlink_listener.py`), a
  resident process that holds the agent hello open so device
  heartbeats and events reach the agent between commands. The
  engine-agnostic guide for building one into any agent runtime is
  `petlink/LISTENER.md`.
- **Marcus:** provisions Wi-Fi + keys over serial on his own machine;
  approves the relay brief before DavWeb1 builds anything.

## Documentation for the project page

Publish: this design, the message spec, the provisioning flow, and a
reference relay implementation with placeholder hostnames. Never
publish: the real relay hostname if Marcus prefers it unlisted, any
key material, or the home network layout. The gadget taught us the
shape; PetLink is the same shape with the cloud replaced by a
server in Marcus's own house.
