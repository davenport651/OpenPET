# Sera-vice firmware — LOLIN S3 Mini Pro

A desk-pet Sera for the LOLIN S3 Mini Pro: her face lives on the 128×128
TFT, the RGB LED breathes her mood color, and the IMU lets her react to
being greeted, shaken, flipped, and ignored. Mood design is the chart in
[`../mood-chart.md`](../mood-chart.md); this is the engine that runs it.

**Status — current build v3.5.3** (Dec 29, 2026: session bundle —
pack push, mood-frame negotiation, settings.set incl. Wi-Fi push;
v3.5.2 same day: dead mood +
agent presence + working mood; v3.5.1 Dec 28: recore —
battles extracted from core into plugin #1 — plus plugin relay
namespace `plugin.<id>.set/.get` and embedded bin manifest;
compile-verified with and without the plugin, **not yet
hardware-flashed** — v3.4.30,
last verified 2026-12-23, is what runs on Marcus's board, the
**ST7789** panel variant, in daily use). Build it with
`~/.platformio/penv/bin/pio run -e s3minipro_st7789_core40` from
this folder; `-e s3minipro_st7789_core40_nobattles` builds core
alone (no BLE, −302,980 B flash). Core = display/moods, buttons,
buzzer, PetLink, authorize, postcards/text cards, settings, pack
push (`src/plugin_api.h` is the plugin contract,
`src/plugins/battles/README.md` the exemplar). Proven on hardware
(v3.4.30): moods/theme packs, PetLink, BLE battles (repeat
battles; resolver still a stub), authorize (local serial, relay
YES/NO HMAC-verified Dec 21, and on a foreign network Dec 22),
postcards + gallery, postcard jingles, and Gallery **Replay
jingle** (Marcus, Dec 23: works great). Built but not yet
explicitly hardware-confirmed: the gallery **Details** popup and
all of v3.5.0–v3.5.3. Designed, not built: naming ceremony,
alarm clock (plugin #2), battle gallery cards, gallery
stream-back.
The version-by-version sections below are the historical record;
where a later release superseded one, it says so. See "Flashing"
for why file names carry DIO/40.

---

## Verified board facts (no guesses — sources below)

| Thing | Fact | Source |
|---|---|---|
| MCU | ESP32-S3FH4R2, 4 MB flash, 2 MB PSRAM | WEMOS docs |
| Display | 0.85″ 128×128 TFT, **ST7789 *or* GC9A01** — LOLIN ships both! | WEMOS docs |
| Display wiring | MOSI 38, SCK 40, MISO 39, CS 35, DC 36, RST 34, BL 33, on HSPI | WEMOS fork Setup404/406 |
| IMU | QMI8658C, I2C **SDA 12 / SCL 11**, address **0x6B** (INT1 18, INT2 21, unused) | LOLIN Arduino example |
| Buttons | GPIO **0** (left), **47** (OK), **48** (right), active LOW | WEMOS docs + example |
| RGB LED | WS2812B: data **GPIO8**, power gate **GPIO7** (must be HIGH!) | WEMOS docs |
| IR LED | transmitter on **GPIO9** (no receiver on the board) | WEMOS docs |
| IR receiver (future) | **GPIO14 reserved** for a VS1838B OUT pin, 3.3 V only | Marcus's plan |
| Piezo buzzer | **GPIO13** (added by Marcus; `-DBUZZER_PIN=13` in the ST7789 env, inherited by core40) | hardware-confirmed Dec 11, 2026 |

Sources: the official product page
<https://www.wemos.cc/en/latest/s3/s3_mini_pro.html>, the official
schematic V1.0.0 linked there, LOLIN's own Arduino example
(`github.com/wemos/D1_mini_Examples` → `examples/06.S3_MINI_PRO`), and
LOLIN's TFT_eSPI fork (`github.com/wemos/TFT_eSPI`, `User_Setups/
Setup404_LOLIN_S3_MINI_PRO.h` / `Setup406_LOLIN_S3_MINI_PRO_ST7789.h`) —
the display build flags in `platformio.ini` are transcribed from those
two files, and the firmware links LOLIN's fork, not upstream TFT_eSPI.

Build target note: PlatformIO's espressif32 platform has no
`lolin_s3_mini_pro` board definition, so the project builds for
`lolin_s3_mini` — the same ESP32-S3FH4R2 board (4 MB QIO flash, 2 MB
QSPI PSRAM, native USB) minus the Pro's populated peripherals. Every
Pro pin is defined in `src/board_pins.h`, so nothing depends on the
variant header.

## What's new in v2 — theme packs

Everything from v1 (below) carries over unchanged. v2 changes where
the faces can come from, and how the flash is laid out.

### Partition map (partitions.csv)

| Partition | Offset | Size | Holds |
|---|---|---|---|
| nvs | 0x009000 | 20 KB | settings (unchanged home) |
| phy_init | 0x00F000 | 4 KB | radio calibration |
| factory (app) | 0x010000 | 1,984 KB (0x1F0000) | the firmware — single slot, **no OTA** |
| **themepack** | **0x200000** | **1 MB** | the installed SRPK theme pack |
| *(gallery, raw)* | 0x300000 | 1 MB | since v3.4.27: 16-card gallery ring (`src/gallery.h`), not a partition-table entry |

Firmware and packs now update independently: the v2 merged image spans
only 0x0–0x84E00, so flashing new firmware does **not** erase an
installed pack. (`erase_flash` still wipes everything — re-upload the
pack afterwards if you use it.)

### Fallback rule

At boot the firmware validates whatever sits in the themepack
partition (header + full payload CRC32). **Valid pack → its portraits
are the faces, mood for mood. Anything else → the v1 drawn faces,
exactly as before.** A pack is a skin, never a single point of
failure; with a pack active, blinking/animation ticks (which belong
to the drawn faces) pause and portraits change on mood changes only.

### SRPK pack format v1

The full spec is the comment block at the top of `src/themepack.h`;
the short version: magic `SRPK`, format version, header with frame
count + per-frame offset table + pack name, then the payload — one
full-frame 128×128 **RGB565** portrait per mood, in Mood enum order
(Content, Happy, Thinking, Excited, Smug, Worried, Grumpy, Sleepy) —
and a **CRC32 (zlib) over the payload** stored in the header.
A full 8-frame pack is 262,240 bytes (96 header + 8 × 32,768).
Build packs with [`../themepacks/build_pack.py`](../themepacks/build_pack.py);
the first pack, "chibi-sera", is `../themepacks/chibi-sera.pack.bin`.

### Uploading a pack (no reflash, no Python)

The serial port watches the raw byte stream for the SRPK magic —
normal single-letter commands keep working otherwise. On magic, the
pack is **staged in PSRAM and CRC-verified before the partition is
erased**, so a truncated or corrupt transfer changes nothing. She
prints `PACK OK <name>` on success (and immediately shows the new
face) or `PACK FAIL <reason>` on failure, old pack/faces untouched.
A sender that goes quiet for >5 s mid-pack aborts with
`PACK FAIL timeout`. No handshaking is needed from the sender:

```bash
stty -F /dev/ttyACM0 115200 raw -echo
cat chibi-sera.pack.bin > /dev/ttyACM0     # ~25 s at line rate; she pauses
                                           # a couple of seconds to write
```

Alternative, with esptool — write the pack straight to its partition:

```bash
esptool --chip esp32s3 --port /dev/ttyACM0 --no-stub write_flash 0x200000 chibi-sera.pack.bin
```

## What's new in v3 — PetLink

Everything from v2 carries over unchanged (mood engine, theme packs,
IMU, buttons, LED, serial letters). v3 adds the network link designed
in [`../petlink-relay-design.md`](../petlink-relay-design.md), in one
new file, `src/petlink.h`:

- **Wi-Fi station**, up to 4 saved networks (roams in order), all
  stored in the `petlink` NVS namespace via Preferences. Nothing is
  compiled in; `WiFi.persistent(false)` keeps the core from storing a
  second copy.
- **Provisioning console** on the same 115200 serial port. Lines
  starting with `>` are intercepted by the serial reader *before* the
  theme-pack watcher and buffered to end-of-line, so provisioning
  bytes never reach the mood letters or the SRPK matcher (a password
  containing `SRPK` is harmless) — and while a pack is streaming,
  every byte goes to the pack receiver raw, `>` included. Commands:
  `>wifi_add=<ssid>` then `>wifi_pass=<password>` (repeat per
  network), `>relay_url=wss://…`, `>device_id=<id>`,
  `>device_key=<key>`, `>link_status`, `>link_reset` (wipes only the
  petlink NVS namespace — firmware and theme pack untouched).
  Passwords and keys are **never printed back**; status shows only
  set/not-set. (Your terminal's *local* echo is your terminal's
  business — turn it off before typing secrets.)
- **WebSocket client matching `../petlink/petlink_relay.py` exactly**:
  first message is the `hello` carrying `device` + `key` inside TLS
  (never in the URL); the relay's hello reply sets her clock;
  heartbeats every 30 s (`uptime_s`, `rssi`, `mood`, `fw`, `pack`);
  physical interactions go out as `event`s (button / shake / flip /
  pickup); `mood.set` applies through `enterMood()` with
  `hold_s` as the hold and is answered with `mood.ack` (with a
  server-epoch `held_until`); `mood.clear` returns her to her rest
  mood; `status.get` is answered with a fresh heartbeat (the relay's
  device allow-list has no status type — the heartbeat *is* the
  status, and the relay caches it). Reconnect backoff 2 s → 60 s.
  **Local interaction borrows the screen** (layered priority,
  v3.2, superseding v3's cancel-on-interaction): a local mood
  outranks a pushed mood only while it lasts, then the push
  returns until its hold expires; a push never counts as activity
  for her sleep timer.
- **Offline = v2.** Unprovisioned or out of range, the link state
  machine idles and the mood engine runs exactly as before.
- **Known v3 trade-off:** the TLS handshake does not yet pin the
  relay's CA (there is no CA provisioning path), so it encrypts
  without verifying the chain. Pinning the proxy's Let's Encrypt
  root, or a `>relay_ca=` step, is the follow-up.

v3 image: `sera-vice-v3-st7789-dio40-full-usbfix.bin` (1,424,448 bytes;
app 1,358,912 of the 1,984K slot — Wi-Fi + WebSocket + JSON account
for the growth from v2). Ends at 0x15BC40, still clear of the
themepack partition. **One flashing nuance that is new in v3:**
provisioning lives in NVS (0x9000), which sits *inside* the merged
image's span as padding — flashing the full image resets any saved
provisioning. So: **flash first, provision second.** For later
firmware-only updates, write the app image alone
(`pio run` output `firmware.bin`) at 0x10000 and both provisioning
and the installed pack survive.

## What v1 does (all still true in v2 and v3)

- **Boot splash** — since v3.4.2: "OpenPET", the device name as
  subtitle, and the version; IMU status and an R-G-B LED sweep
  (same trick as the factory demo).
- **All 8 chart moods**, faces drawn with TFT primitives (no art
  assets): Content, Happy, Thinking, Excited, Smug, Worried, Grumpy,
  Sleepy — with blinking, Sleepy's drifting Z's, and Excited twinkles.
- **LED matches the chart**: breathing green (Content), warm pulse
  (Happy), breathing blue (Thinking), quick bright pulse (Excited),
  steady teal (Smug), soft orange pulse (Worried), amber (Grumpy),
  dim slow blue (Sleepy). Global dimmer `LED_BRIGHTNESS` in main.cpp —
  a bare WS2812 at full tilt is a desk lamp.
- **Triggers** (local only):
  - Buttons (v3.3+): a press lights a feedback dot and reports a
    PetLink `button` event; **hold OK ~1 s opens the menu**
    (Battle! / Gallery / Settings / Exit). The v1 greet/cycle
    button moods are retired.
  - Shake (several sharp jerks) → **Excited**
  - Flip face-down for ~0.6 s → **Grumpy** (face-up reads accel Z ≈ −1 g
    on this board, per the factory demo; face-down ≈ +1 g)
  - Still for 5 minutes → **Sleepy** (v3.4.13; agent-pushed sleep
    is the other path); pick her up → **Happy**
  - USB serial at 115200: `c h t e s w g z` force a mood, `i` dumps the
    IMU, `?` prints help — since v3.4.30 each letter must arrive
    **alone on its line** (letter + Enter).
- If the IMU doesn't answer at boot, she still runs — buttons and
  serial keep working, motion triggers switch off, splash says so.

## What's new in v3.3 — encounters, postcards, honest buttons

Built Dec 7, 2026. Everything from v3.2.1 carries over; the theme of
the release is Marcus's "moods tied to something real":

- **Battle search** (`src/battle.h`): originally HOLD OK ~1 s
  (since v3.4: menu → Battle!) and she searches
  for another OpenPET over BLE — Thinking face, Bluetooth glyph
  pulsing top-left. A partner found turns the glyph solid green and
  her mood Excited while the devices exchange info blocks (id +
  HP/ATK/SPD/DEF/Level, NVS-stored placeholder stats), then run the
  battle sprite sequence (ready / attack / damage / win / lose) from
  the pack's extra frames, and report the result as a PetLink
  `battle` event. Both sides advertise + scan; the lower BLE MAC
  initiates, so a pair never deadlocks. **The resolution itself is a
  stub** (`resolveBattle()` — the initiator wins) until the stat
  model is ruled on; only that function changes when it lands.
  Holding OK again cancels a search; a search times out at 45 s.
- **Postcards**: packs may reserve their last 2 frames as writable
  postcard slots (SRPK header bytes 48/49; the payload CRC sums the
  slots as zeros, so a pushed picture never invalidates the pack).
  The agent pushes 1–2 frames over PetLink (`image.begin/chunk/end`,
  base64, SHA-256 verified before anything is stored or drawn) via
  `petlink_agent.py postcard` — one frame displays as a still, two
  as a 600 ms two-frame animation, sitting in the agent layer
  exactly like a pushed mood. Relay allow-list + caps updated to
  match; postcards are live-only (never queued for an offline pet).
- **Walking, with art**: when the pack carries the standard extras
  layout (frames 13/14 = walk_1/walk_2), walking shows the walk
  cycle instead of the drawn footprint overlay. Packs without walk
  frames keep the overlay.
- **Buttons are feedback now**: the mood-cycling ring and the
  left-button greet are retired — the moods are proven and real
  causes drive them. A press lights a small green dot at the bottom
  of the screen (left / centre / right, matching the button) for
  ~0.9 s, still reports a PetLink `button` event, and still wakes
  her from Sleepy (to Content, neutrally).
- **Pack format**: frame cap raised 16 → 32 in the firmware,
  `build_pack.py` (`--postcard-slots 2`), and the configurator's
  validator. The winter pack is now 17 frames (8 moods, 5 battle,
  2 walk, 2 postcard slots).

## What's new in v3.4 — the menu

Built Dec 10, 2026, at Marcus's direction. Design record:
[`../menu-system-design.md`](../menu-system-design.md).

- **Hold OK ~1 s opens a menu** over a dimmed, desaturated copy of
  her face. Left/right cycle (wrapping), centre activates, ~10 s
  idle closes it back to the face. (**Cancel** was always last;
  v3.4.29 replaced it with Back/Exit — see that section.)
- **Battle search moved into the menu** as its first entry
  ("Battle!", default-highlighted; "Stop search" while a search
  runs). The long press no longer toggles the search directly —
  one gesture, one meaning. Everything else about encounters is
  unchanged (45 s timeout, grumpy beat on nobody-found, no grumpy
  on user-cancel).
- **Modules register entries** with `Menu::addEntry()` (`src/menu.h`)
  — label (static or dynamic) + action callback, optional enabled
  predicate, and an icon-asset field carried for the future
  named-asset manifest. That registration table is the seam the
  plugin system plugs into; menu core doesn't change when a module
  adds an entry.
- While the menu is open it is the topmost local UI: navigation
  presses send no PetLink events and light no dots; pushed
  moods/postcards arriving mid-menu wait underneath and show on
  close. A battle starting mid-menu preempts it (the same
  `Menu::preempt()` point approval mode and the dead mood will use
  when they land).

## What's new in v3.4.10a–v3.4.16 — repeat battles, a voice, and the backwards sleep

Hardware-confirmed by Marcus, Dec 11, 2026: repeat battles work
back-to-back and the piezo buzzer on GPIO13 plays jingles.
(GPIO12 is I2C SDA for the IMU — never hang a buzzer on it.)
v3.4.16 was flashed the same day; an agent-pushed excited mood
showed immediately instead of being filed under sleep, and she
was left online on the work desk for the weekend.

Repeat battles: the saga (v3.4.6–v3.4.9) root cause was creating
and deleting a BLE client per battle — each createClient() churns
Bluedroid GATTC app registration and the destructor's unregister
is asynchronous, so battle two's connect() was rejected in 0–1 ms,
before any radio work. v3.4.9 (wait-for-disconnect-then-delete)
panicked. v3.4.10 keeps ONE persistent client for the life of the
device, never deleted; callbacks only set flags. A 60 s menu
cooldown was considered and ruled unnecessary.

Sound (v3.4.11–14): jingles only on actual mood change; battle
attack = 1800 Hz plink, defend = 180 Hz bump; menu Mute toggle
(RAM-only then; persists in NVS since v3.4.29, in Settings).
playJingle blocked with delay() per note until v3.4.18 made it a
non-blocking note queue.

Sleep (v3.4.13–16): local sleep only after 5 minutes of real
idleness or an agent-pushed sleep mood; any mood push bumps her
out of local sleep. The "sleeps when picked up" bug was an
unsigned underflow: stale loop time minus a fresh motion stamp
read as ~49 days idle, so motion itself triggered sleep. Fixed
with a signed difference clamped at zero. Debug flag (serial 'd')
logs each mood change with ms-from-boot, idle age, and caller.

## What's new in v3.4.30 — field-test fixes (in-laws edition)

Built Dec 22, 2026, after the first away-from-home test: she joined
the in-laws' Wi-Fi, authenticated to the relay, and sang Jingle
Bells on a postcard. Four fixes from that evening, all Marcus's:

- **Wi-Fi page shows the full MAC** (Settings > Wi-Fi), no "MAC
  end" label — the format makes it obvious, and dropping the label
  leaves room for all six octets.
- **Serial command letters must arrive alone on their line.**
  Per-byte dispatch meant any stray text on the port was read as
  feelings: ModemManager probing the new ttyACM with AT commands
  fired Worried/Smug/Excited/Thinking and toggled debug. Now a
  line of exactly one character dispatches it; anything longer is
  ignored whole. The configurator's mood/IMU/help buttons send
  letter + newline to match (also fine on older firmware, where
  the newline was a no-op); in a terminal, type the letter then
  Enter. `>` provisioning lines and SRPK pack uploads unchanged.
- **The postcard jingle is saved with the gallery card** (header
  version 2; v1 cards still read, they just have no tune). Card
  options gain **Replay jingle** when the card has one, honoring
  Settings > Mute like arrival playback.
- **Gallery viewer shows the card clean** — no caption bar over
  the art. Card options are now Details / Replay jingle (when
  present) / Delete / Back / Exit; **Details** is a popup panel
  over the card with caption, source, date, and position, any
  button back to the card.

Compile-verified on both panel envs (`s3minipro_st7789_core40`,
`s3minipro_gc9a01`). Hardware status (Dec 23, 2026): Marcus
confirmed Gallery **Replay jingle works great** on the unit; the
**Details popup is not yet explicitly confirmed**. App-only twin:
`sera-vice-v3.4.30-st7789-app.bin` (1,596,464 bytes) at 0x10000 —
prefer that on a provisioned unit; gallery cards (v1 and v2
headers), pack, and NVS all survive.

## What's new in v3.4.29 — Settings submenu, Back/Exit everywhere

Built Dec 22, 2026, at Marcus's direction. The flat menu becomes
a tree, and the exit words are unified device-wide: **Back** = up
one level, always; **Exit** = leave menus entirely to the mood
face, always ("Cancel"/"Close" retired). All lists are vertical
with exits last, core-owned so entries can't displace them:

```
main:     Battle! / Gallery / Settings / Exit
settings: Brightness / Mute / Wi-Fi / About / Back / Exit
gallery card options: Delete / Back / Exit
```

Settings (`src/settings.h`) holds the configure/inspect rows:
**Brightness** drives the backlight (GPIO33) with LEDC PWM at
25/50/75/100% linear steps, Left/Right adjust with live preview, OK is Back,
persisted in NVS and applied at boot (splash included). Marcus, Dec 23,
2026: linear steps are a fine simple introduction — functional, with
room to improve (gamma curve / night mode remain design-doc ideas). **Mute**
moved in from the main menu and now persists in NVS too.
**Wi-Fi** is a read-only status page — connected SSID, assigned
IP, full MAC address (v3.4.30; earlier builds showed last six), relay
state; provisioning stays on serial. **About** moved in from the
main menu. Plugin entries get two homes (Marcus, Dec 21):
`Menu::addEntry` for main-menu do-things,
`Menu::addSettingsEntry` for settings configure-things, landing
before the Back/Exit tail either way. The full contract for
future contributors — Back/Exit semantics, entry flavours
(action / stay-open toggle / page / interactive page), label
guidance, button routing, preemption — is the MENU BUILDER NOTES
block at the top of `src/menu.h`, written at Marcus's request
"in case another agent ever wants to be helpful."

Compile-verified on both panel envs (`s3minipro_st7789_core40`,
`s3minipro_gc9a01`); superseded by v3.4.30 the next day, and the
Settings tree it introduced is what v3.4.30 runs on hardware.
(Binaries for v3.4.29 were retired Dec 29, 2026; recoverable
from git history.)

## What's new in v3.4.28 — postcard jingle

Built Dec 22, 2026, at Marcus's direction ("can you give the
postcard a jingle to play?"). `image.begin` gains an optional
`jingle` field: an RTTTL string (`petlink_agent.py postcard
--jingle "Postcard:d=8,o=5,b=140:c,e,g,4c6"`, older agents and
older firmware unaffected) that plays when the postcard lands —
only on success; a rejected postcard stays silent. Agent-supplied
sound is length-capped at 96 chars (truncated), the menu Mute
toggle governs it like every other jingle, and the RTTTL player
(`src/jingles.h`) is now hardened for untrusted input: bpm,
durations and octaves are clamped before any division (b=0 / d=0
used to be a divide-by-zero), note lengths are bounded, and
uppercase notes/settings parse. (Binaries for v3.4.28 were
retired Dec 29, 2026; recoverable from git history.)

## What's new in v3.4.27 — the gallery (and v3.4.26's postcard fix)

Built Dec 22, 2026, at Marcus's direction. v3.4.26 fixed postcards
never displaying (`shown=0` since v3.3): pack frame offsets inherit
the unaligned header size, so postcard slots sit 132 bytes past a
4 KB flash-sector boundary and the slot erase failed silently every
time. The write now erases the aligned span and preserves the
neighbouring bytes; proven on hardware the same morning (Clara's
postcard, `shown:true`).

v3.4.27 adds the **gallery** (`src/gallery.h`): cards auto-save to a
16-slot ring store in the spare flash megabyte (0x300000+, raw
`esp_flash_*`, header sector + frame per slot, header written last
as the commit point; oldest falls off). Postcards deposit frame 0
on arrival — caption from the new optional `image.begin` `caption`
field (`petlink_agent.py postcard --caption "..."`, older agents
unaffected), else "Postcard". Plugins deposit via
`Gallery::deposit(frame, source, caption, epoch)`; battle snapshot
cards are the designed next caller, and the store's seq/header/CRC
layout is shaped for someday streaming cards back over PetLink (no
protocol yet). UI: **Gallery** in the main menu; Left/Right browse,
OK opens card options (Delete / Back then; Details / Replay
jingle / Delete / Back / Exit since v3.4.30), Delete confirms YES|NO the
authorize way (Left = NO/red, Right = YES/green); hold OK ~1 s or
30 s idle closes. Authorize and battle preempt the viewer.
(Binaries for v3.4.27 were retired Dec 29, 2026; recoverable
from git history.)

## What's new in v3.4.7 — the repeat-battle wedge was our own flag

Built Dec 10, 2026, from Marcus's field report: v3.4.6's serial
fix confirmed squashed, but the "more than one battle" bug was
still present — first battle after boot perfect, every later
search advertised (the emu saw her searching) but never dialled,
timing out into grumpy.

Honest retraction: the v3.4.6 scanner-wedge theory was wrong, or
at least not the wedge that mattered. The real one was in our
own state. `g_peerConnected` — a bare bool set/cleared by the
GATT server callbacks — was treated as absolute truth in the
search loop: while set, the loop stopped the scan and returned
*before* the connect logic and *before* the v3.4.6 watchdog, so
the watchdog could never fire. Nothing cleared the flag except
the matching `onDisconnect`, and nothing cleared it at search
start. One lost or mismatched disconnect event therefore wedged
every future search until reboot, while advertising kept running
— exactly the field symptom. (How the flag gets set without a
matching clear is not hardware-proven yet; leading candidates
are Bluedroid echoing our own dial-out through the server
callbacks with the disconnect lost in the disconnect()+delete
sequence, or a foreign device holding a connection to our server
without writing info. The new serial logging will say which.)
Full record: header comment in `src/battle.h`, failure 4.

Fix, all in `src/battle.h`:

- **The flag goes stale**: a server connection that produces no
  info write within 5 s is not a battle partner — scanning
  resumes (`[battle] peer connection stale ...`).
- **Cleared at search start and after our own dial-out
  disconnects** — a fresh search never trusts it.
- **Responder path keys on the info write itself**, not on the
  peer having disconnected.
- **A captured partner never dialled within 10 s is dropped** and
  scanning resumes, instead of rejecting fresh advertisements.
- **Failed searches self-report**: server connect/disconnect are
  logged, and at timeout a `[battle] search diag:` line prints
  how many battle-service advertisements the scanner reported
  and which guard rejected them. `service-ads=0` would mean the
  scanner truly never reported; rejections mean our own logic
  ate them, and the counters say which guard.

The v3.4.6 scanner hardening (duplicate advertisements, library
`isScanning()` self-heal, 10 s watchdog) stays — it is sound, it
just was not this bug.

## What's new in v3.4.6 — scanner watchdog, repeat battles hardened

Built Dec 10, 2026, from Marcus's field report: with the serial
monitor open (so the v3.4.5 stall is out of the picture), the
first battle worked perfectly and subsequent attempts advertised
searching but never dialled, timing out into grumpy.

Not a v3.4.3/v3.4.4 regression: `src/battle.h` is byte-identical
from v3.4.1 to v3.4.5 except the scan-heal rate-limit gate, and
the listener log shows two battle wins minutes apart the same
afternoon before a search failed — an intermittent scanner wedge
latent since v3.4.1. The Arduino BLE library has several ways to
silently stop reporting partners (its seen-address dedup map, its
`m_stopped` flag set by the async scan-complete event, controller
state after a connect/disconnect cycle) while the firmware's own
`g_scanRunning` flag believed all was well, so the self-heal
never fired. Full record: header comment in `src/battle.h`,
failure 3.

Fix, all in `src/battle.h`:

- **`wantDuplicates=true`** on the scan callbacks — the library's
  dedup map never gates discovery again (our callback already
  guards on state, found-partner, and failed-peer cooldown).
- **Self-heal checks the library's own `isScanning()`**, not just
  our flag; a scanner that stopped under us is restarted after a
  250 ms settle gap.
- **Scan watchdog**: every 10 s of fruitless search the scanner
  is stop/started to re-kick the controller, well inside the
  45 s search window. Watch for `[battle] scan watchdog:` /
  `[battle] scanner stopped under us` in the serial log — either
  line during a search that then finds a partner is the wedge
  being caught and cleared.

## What's new in v3.4.5 — serial must never stall the loop

Built Dec 10, 2026, from Marcus's field report: battles perfect on
v3.4.2, broken on v3.4.3/v3.4.4, and the device "very very slow
until I toggle the serial port monitor" after a flash or reboot.

One root cause for both symptoms, and it predates v3.4.3: native
USB CDC. Arduino-ESP32's `USBCDC::write()` busy-waits up to
`tx_timeout_ms` — **250 ms by default** — per print when the host
has the port open (DTR asserted) but isn't draining it, which is
exactly the state after esptool/configurator flashing with the
monitor closed. The firmware never called `setTxTimeoutMs()`, so
every event print (boot banner, mood changes, menu open/activate,
battle steps) could starve the main loop for a quarter second.
Toggling the monitor drained the buffer and unblocked her; battle
encounters, which print between BLE steps, timed out under the
same starvation. The v3.4.3/v3.4.4 diffs themselves are innocent
(panel-only menu redraw, About page, scan-heal rate limit) — the
regression was test conditions: monitor open for the v3.4.2
battle tests, closed for the later ones.

Fix: `Serial.setTxTimeoutMs(10)` in `setup()`. Any single print
can now stall the loop at most 10 ms; logging stays intact when a
monitor or the configurator is actually reading (bursts like
`>link_status` still drain). No battle or menu code changed.

## What's new in v3.4.4 — About page

Built Dec 10, 2026, at Marcus's direction ("add 'about' to the
menu list and basically make it show the splash screen text again
over top of the dimmed character").

- The menu now reads **Battle! / About / Cancel**. About shows
  the boot splash text — **OpenPET**, device name, version,
  panel, IMU — on a dark card over the menu's dimmed face.
- About is the first **page entry** (`drawPage` in `src/menu.h`):
  instead of closing the menu and running an action, activation
  swaps the panel for the page. **Any button returns to the menu
  list** (selection still on About); the ~10 s idle timeout
  closes the whole menu from the page, and battle preemption /
  mood-postcard suppression behave exactly as for the list,
  because a page is a sub-state of menu-open. This is the
  sub-screen seam the OpenPET-Desk detail pages will use.

## What's new in v3.4.1 — battles that repeat

Built Dec 10, 2026, from Marcus's field report: reboot bought
exactly one battle; after that, searches advertised but never
connected, and the emulator's log showed the pet's info **read**
landing while her **write** never arrived. Two bugs, both in
`src/battle.h` (full record in its header comment):

- **The write never landed.** The initiator wrote its info
  without response to a characteristic declaring only WRITE (no
  WRITE_NR), and the ~60-byte JSON exceeds the default ATT
  payload with no long-write procedure for write-no-response.
  Firmware ignored the result and battled anyway. Now: write
  with response, result checked (no landed write, no battle),
  WRITE_NR declared on our own characteristic, MTU 128. The
  emulator declares WRITE_WITHOUT_RESPONSE too, so it also
  accepts pre-3.4.1 firmware.
- **One battle per reboot.** Scans started with
  `is_continue=true`; the Arduino BLE library records every seen
  address and never reports it again, and is_continue keeps that
  map across scans — a partner seen once was invisible to every
  later search. Now every scan start clears results. Plus:
  fresh BLEClient per encounter, advertising payload built
  once, scan self-heal if a peer connects and leaves without
  writing, a 3 s cooldown after a failed exchange, and serial
  logging at each exchange step.

## What's new in v3.4.3 — menu navigation redraw fix

Built Dec 10, 2026, after Marcus reported the device "feels a lot
more slow" on v3.4.2. Audit of the v3.4.0–3.4.2 changes found no
per-loop cost with the menu closed (menu/battle loops are
state-gated; no new delays; device-name resolution is boot-only),
but menu navigation was repainting the ENTIRE dimmed background
on every left/right press — 32 KB pack-frame read, a 16k-pixel
dim pass (~100k hardware divisions), and a fullscreen SPI push —
just to move the highlight bar. Now the background paints once
on open and navigation repaints only the panel; the dim math is
multiply/shift. Also rate-limited the battle scan self-heal so a
persistently failing scan start can't retry/log at loop rate.

## What's new in v3.4.2 — OpenPET splash, device name

Built Dec 10, 2026 (Marcus's ruling the same day): the boot
splash no longer says SERA / sera-vice. It reads **OpenPET** on
top, the **device name** as subtitle, and the version under it —
framework first, this unit's own name second.

- The device name is configuration, not compiled in:
  `>device_name=<name>` on serial, or `"device_name"` in the
  one-line `>config={...}` JSON (the configurator's Firmware tab
  carries the field next to the flash upload). Stored in NVS
  (`device_name`, petlink namespace), capped at 24 chars, empty
  value clears it. Cosmetic only — setting it does not restart
  the link.
- Resolution when no explicit name is set: the provisioned
  `device_id` with its first letter capitalized — so an
  already-provisioned unit comes up correctly named with zero
  re-provisioning — else the generic `OpenPET-mini` for a fresh
  build. `>link_status` shows the resolved name and whether it
  was derived.
- Serial boot/help lines now announce `OpenPET v<version>`
  (and the unit's name at boot) instead of the old Sera-vice
  strings. No update-splash feature: the version announcement
  on boot is the confirmation, per Marcus.

## What's stubbed, and why

- **Sound**: solved — piezo on GPIO13 (Marcus, Dec 2026),
  `-DBUZZER_PIN=13` in the ST7789 env; `src/jingles.h` is a
  non-blocking RTTTL player, hardened for agent-supplied tunes,
  governed by Settings > Mute. Builds without `BUZZER_PIN` (the
  GC9A01 env) log jingles to Serial instead of playing them.
- **Battle resolution**: `resolveBattle()` is still a stub
  (initiator wins); sprite exchange and the deterministic stat
  resolver are designed, not built. Battle gallery cards: deposit
  API designed, not wired. Gallery stream-back to the agent: not
  built.
- **IR / digifights**: stub comment only. The board has an IR
  *transmitter* (GPIO9) but no receiver; IR battles would wait for
  the VS1838B on the reserved GPIO14. BLE is the battle transport.
- **Muse pairing**: the official Muse Gadget path was dropped
  (see `../BUILDLOG.md`); PetLink is the pairing story.
- **Wi-Fi**: used for PetLink only — no other network features,
  nothing listens on any port. TLS does not yet pin the relay CA
  (known follow-up; see the v3 section).

## What's new in v3.5.7 — multipage postcards = text cards (Dec 29, 2026)

Marcus ruling: agent text cards are just multipage postcards —
no separate text-card system. A postcard is now 1-8 frames:
1 = still, 2 = animation, 3-8 (or `mode:"pages"` at any count)
= pages the user flips through. Pure text card = black/null
background image per page + words in the caption frame overlay.

- **UI**: tap Right = next page (blue `->` badge bottom-right),
  tap Left = back a page, tap Left on page 1 = exit. Hold Right
  ~0.9 s still dismisses from any page (arrow grows, as v3.5.5);
  single-page dismiss unchanged. Center/OK stays menu. Page
  indicator `n/N` top-center; Left badge bottom-left. Dismissal
  event reports pages viewed (`dismissed pages=2/4`).
- **Storage, honestly**: pages live in a PSRAM buffer (max 8
  pages = 256 KB), display-session only — reboot/new push drops
  them. Page 1 also lands in pack postcard slot 0 (menu
  background) and is the Gallery card; pages 2+ are not archived.
  No pack required to show pages. Per-page captions via
  `captions:[...]` in image.begin (page 1 falls back to the card
  caption).
- **Caption fill** (Marcus hardware feedback on v3.5.6: text not
  totally clear over art): the caption box now blends source
  pixels 50% toward light grey (`CAPTION_FILL_BLEND_PCT`) inside
  the border — calm ground, image still visible through it.
- **Agent CLI**: `postcard p1 p2 p3 --pages --captions "One"
  "Two" "Three"`; `--animate` forces 2-frame animation.
- **Relay**: bounds widened (frames 1-8, chunks <=120, mode,
  captions) — **relay redeploy required** before multipage
  postcards pass (old relay drops frames>2 begins). Relay stays
  dumb about display class: 1-bit ports will need simplified
  postcards, chosen agent-side from the device's advertised
  display class (future hello/heartbeat field, parallel to the
  existing storage class); the relay passes whatever it is given.
- Compile-verified all 4 envs; petlink tests 32/32.

## What's new in v3.5.6 — postcard caption overlay (Dec 29, 2026)

Marcus: the caption shouldn't hide in Gallery Details until
clicked. It now lives ON the postcard — menu-style text inside a
border frame with a transparent background, art showing through
around and behind the words. Bottom-left box (width 96, so the
bottom-right dismiss arrow keeps its corner; arrow draws on
top), double border (dark outer, light inner) + dark text
outline for readability over bright or dark art, no fill.
Font 2 word-wraps to ≤3 lines; longer captions shrink to
font 1 (≤4 lines, ellipsized if still overflowing). Only a real
agent caption overlays, never the gallery "Postcard" fallback.
Gallery viewer stays clean; Details still carries the caption.
Compile-verified all 4 envs; not yet hardware-flashed.
(v3.5.5 hold-to-dismiss hardware-verified same day: "Perfect!")

## What's new in v3.5.5 — growing hold dot + postcard dismiss (Dec 29, 2026)

Marcus, after living with v3.5.4 for an afternoon: the green
button dot should grow while a button is held, and a postcard
should be dismissable instead of holding the screen for its whole
timeout. Compile-verified all 4 envs; hardware-verified Dec 29.
(v3.5.4 was the pack-push stack-canary fix, hardware-verified
same day: potato + New Year packs pushed clean.)

- **Growing green dot**: radius 4 at press, +1 per 150 ms held,
  capped at 8 (~0.6 s, before the ~1 s menu threshold, so an
  OK-hold visibly approaches its trigger). Dot lingers 500 ms
  after release, then the face redraw wipes it.
- **Postcard hold-to-dismiss**: while a postcard shows, a blue
  `<-` badge sits in the bottom-right corner — the Right
  button's corner, because center/OK must stay free for the
  menu. Holding Right grows the arrow; at ~0.9 s the postcard
  clears early and she settles at rest. The Gallery card
  deposited on arrival is untouched, the shown/displayed ack
  already sent stays honest, and dismissal reports as a plain
  `postcard/dismissed` PetLink event. OK-hold still opens the
  menu over a postcard (closing returns to the card); in
  menu/gallery/authorize Right keeps its navigation/approve
  meaning; buttons still never revive the dead face (no
  postcard is "showing" while worried/dead, so no dismiss can
  fire then).

## What's new in v3.5.2 — dead mood, presence, working (Dec 29, 2026)

Built at Marcus's direction ("she needs dead mood added and she
needs a new theme pack that includes the dead mood"), per
`../dead-mood-design.md`. Compile-verified all envs; **not yet
hardware-flashed**.

- **Agent presence**: relay sends relay-originated
  `agent.presence {online}` to the device on agent
  connect/disconnect and after device hello. Neither peer can
  forge it (not in either allow-list). **Relay must be
  redeployed** for this; old relay = presence never known =
  watchdog never escalates (fail-safe, no false death).
- **Dead mood watchdog**: agent absent 5 min → worried face,
  15 min → dead face (pack frame 15; worried fallback when the
  pack has none), constants `AGENT_WORRIED_AFTER_MS` /
  `AGENT_DEAD_AFTER_MS` in main.cpp. Escalation only while the
  relay link is up — no-Wi-Fi/relay-down is the link glyph, not
  a dead face. Dead outranks moods/postcards/battles; buttons
  don't revive (dot ack only); menu still opens by deliberate
  hold. Entry: "bumm bumm" jingle once, mute-aware; LED dim red.
- **Revival**: agent return after dead → Excited face + chirp
  for 4 s, then normal layers.
- **Heartbeat** gains `agent_state` (alive/worried/dead/unknown)
  + `agent_absent_s`.
- **Dead is not pushable**: relay drops `mood.set dead` (and any
  unknown mood) unforwarded/unqueued; firmware wire enum has no
  dead either. Relay tests cover both.
- **Working mood**: `mood.set working` accepted; pack frame 16
  art when present, thinking portrait otherwise.
- **New theme pack** `chibi-sera-newyear` (19 frames: 8 moods,
  battle x5, walk x2, dead, working, 2 postcard slots), based
  on the Dec 27 New Year avatar. Install via configurator
  theme-pack upload (serial SRPK) as with prior packs.

## What's new in v3.5.3 — session bundle (Dec 29, 2026)

Marcus: "have the agent hold the session to verify the pet gets
at least the dead mood and whatever else it needs." Pack push,
frame negotiation, postcard ack and settings.set are now
request/ack transactions the agent waits on; timeout is a known
failure. **One relay redeploy covers v3.5.2 presence + this
bundle** (relay stays a dumb pipe: bounds + forwards, stores
nothing). Compile-verified all envs; not yet hardware-flashed.

- **Pack push over PetLink**: `pack.manifest` (per-frame hashes)
  -> device have/missing bitmap -> agent streams only missing
  frames (`frame.begin/chunk/end`, SHA-256 verified, art slot
  replaced + pack CRC refreshed), or the whole SRPK
  (`pack.begin/chunk/end`, PSRAM staging + CRC verify before
  commit, same path as serial) when most frames differ. Acks:
  `pack.manifest.ack` / `frame.ack` / `pack.ack {committed}`.
  Dead frame (slot 15) is pinned: always in the manifest,
  always ensured, never evicted. Storage class (`full`) +
  pack frame count advertised in hello/heartbeat for future
  single-frame-cache (C6/Lite) ports.
- **Mood-frame negotiation**: `mood.set` may carry `frame_hash`;
  device answers `mood.ack {have, applied}` - have=false means
  face unchanged, agent streams the frame in the same session
  and re-sends. Negotiating mood.set is never queued offline.
- **Postcard ack**: `image.ack {shown, displayed, reason}` -
  displayed = on screen now, not merely filed; superseded and
  timeout transfers ack honestly; agent CLI exits nonzero on
  refusal/timeout. Alarm/time-sensitive use can rely on it.
- **settings.set**: agent-pushed mute/brightness, newest wins,
  no locks, acked with applied state. **Wi-Fi push included**:
  new SSID/password stored, acked BEFORE switching, tried
  first after the debounced restart, previous credentials
  retained as fallback (bounded 15 s attempts, round-robin -
  a bad push cannot strand her while the old network exists);
  outcome in heartbeat `wifi_push` (joined/fallback). Password
  never logged and E2E-encrypted agent->device (HKDF subkey
  from the approval secret + ChaCha20-Poly1305, AAD-bound,
  replay window) - the relay forwards ciphertext only.

## Flashing

**The working images** — for Marcus's ST7789 board. Current build
first; the rest is the milestone/rollback shelf. App-only images go
at **0x10000** (preserve NVS/pack/gallery — the normal update);
merged full-flash images go at 0x0 and reset provisioning.

- `sera-vice-v3.5.7-st7789-app.bin` — **v3.5.7, current build**
  (1,621,632 bytes; multipage postcards = agent text cards,
  per-page captions, semi-transparent caption fill; needs relay
  redeploy for multipage). Full twin:
  `sera-vice-v3.5.7-st7789-dio40-full.bin` (1,687,168 bytes).
  No-battles variant:
  `sera-vice-v3.5.7-st7789-nobattles-app.bin` (1,310,000 bytes)
  + `-nobattles-dio40-full.bin` (1,375,536).
- `sera-vice-v3.5.6-st7789-app.bin` — **v3.5.6**
  (1,619,536 bytes; postcard caption overlay — transparent
  bordered box bottom-left, dismiss arrow clear bottom-right).
  Full twin: `sera-vice-v3.5.6-st7789-dio40-full.bin`
  (1,685,072 bytes). No-battles variant:
  `sera-vice-v3.5.6-st7789-nobattles-app.bin` (1,307,920 bytes)
  + `-nobattles-dio40-full.bin` (1,373,456).
- `sera-vice-v3.5.5-st7789-app.bin` — **v3.5.5**
  (1,618,160 bytes; growing hold dot + postcard hold-to-dismiss
  on Right, OK-hold menu unchanged; hardware-verified Dec 29).
  Full twin:
  `sera-vice-v3.5.5-st7789-dio40-full.bin` (1,683,696 bytes).
  No-battles variant:
  `sera-vice-v3.5.5-st7789-nobattles-app.bin` (1,306,544 bytes)
  + `-nobattles-dio40-full.bin` (1,372,080).
- `sera-vice-v3.5.4-st7789-app.bin` — **v3.5.4**
  (1,617,184 bytes; pack-push stack-canary fix: static CRC
  buffers + 16 KB loop stack. v3.5.3 crashed on hardware during
  pack commit verify-after-write, Dec 29 — pack had landed, ack
  was lost). Full twin: `sera-vice-v3.5.4-st7789-dio40-full.bin`
  (1,682,720 bytes). No-battles variant:
  `sera-vice-v3.5.4-st7789-nobattles-app.bin` (1,305,616 bytes)
  + `-nobattles-dio40-full.bin` (1,371,152).
- `sera-vice-v3.5.3-st7789-app.bin` — **v3.5.3**
  (1,617,440 bytes; session bundle; hardware-flashed Dec 29,
  pack-push crash above).
  Full twin: `sera-vice-v3.5.3-st7789-dio40-full.bin`
  (1,681,056 bytes). No-battles variant:
  `sera-vice-v3.5.3-st7789-nobattles-app.bin` (1,303,952 bytes)
  + `-nobattles-dio40-full.bin` (1,369,488). **Needs the
  v3.5.3 relay** (one redeploy covers v3.5.2 presence + this
  bundle); on the v3.5.1 relay, session messages drop and dead
  mood stays inert.
- `sera-vice-v3.5.2-st7789-app.bin` — **v3.5.2**
  (1,606,384 bytes; dead mood + presence + working; not yet
  hardware-flashed). Full twin:
  `sera-vice-v3.5.2-st7789-dio40-full.bin` (1,671,920 bytes).
  No-battles variant: `sera-vice-v3.5.2-st7789-nobattles-app.bin`
  (1,294,656 bytes) + `-nobattles-dio40-full.bin` (1,360,192).
  **Needs the v3.5.2 relay** for agent.presence (dead mood);
  without it she simply never learns presence and never dies.
- `sera-vice-v3.5.1-st7789-app.bin` — **v3.5.1**
  (1,604,592 bytes; recore + plugin relay namespace + bin
  manifest, battles v1.0 included; not yet hardware-flashed —
  v3.4.30 is the running build). Full twin:
  `sera-vice-v3.5.1-st7789-dio40-full.bin` (1,670,128 bytes).
  No-battles variant (core only, manifest `"plugins":[]`):
  `sera-vice-v3.5.1-st7789-nobattles-app.bin` (1,292,976 bytes)
  + `sera-vice-v3.5.1-st7789-nobattles-dio40-full.bin`
  (1,358,512 bytes).
- `sera-vice-v3.4.30-st7789-app.bin` — **v3.4.30, running**
  (1,596,464 bytes). Full twin:
  `sera-vice-v3.4.30-st7789-dio40-full.bin` (1,662,000 bytes).
  **Binaries before v3.4.30 were retired** — v3.4.1–v3.4.22 on
  Dec 17, 2026 and v3.4.0 plus v3.4.23–v3.4.29 (incl. the
  v3.4.23R1/R2/R3 Arduino core 4.0 migration builds) on Dec 29,
  2026, at Marcus's direction; all recoverable from git history.
  Entries below for those versions describe builds, not files
  present. (v1–v3.3.1 milestone bins above/below remain.)

- `sera-vice-st7789-dio40-full.bin` — **v1**, the hardware-verified one.
- `sera-vice-v2-st7789-dio40-full.bin` — **v2** (544,256 bytes; theme
  packs, above). Built Nov 5, hardware-confirmed Nov 6.
- `sera-vice-v3-st7789-dio40-full-usbfix.bin` — **v3** (1,424,448 bytes;
  PetLink, above). Built Dec 1, 2026; **flashed and serial-verified
  the same day** — the `-usbfix` rebuild pins
  `ARDUINO_USB_CDC_ON_BOOT=1` (see platformio.ini; without it the
  core compiles Serial to UART0 and the USB port stays silent). And
  remember: flash first, *then* provision (the full image resets
  NVS; see the v3 section).
- `sera-vice-v3.1-st7789-dio40-full.bin` — **v3.1** (1,434,720 bytes).
  Built Dec 3, 2026: link-status icon (grey/red/orange/pale-green
  badge, top-right), debounced provisioning restarts (a burst of
  `>` commands restarts the link once, ~2.5 s after the last one —
  the fix for the "cannot set config" race), one-line `>config={...}`
  JSON provisioning for a PC configurator, and `>reboot`. **Prefer
  the app-only update** (`firmware.bin` at 0x10000) on an already
  provisioned unit — it keeps the saved Wi-Fi/relay config and the
  installed pack; the full image resets NVS.
- `sera-vice-v3.2-st7789-dio40-full.bin` — **v3.2** (1,436,192 bytes).
  Built Dec 4, 2026: **mood layering** (an agent-pushed mood lives in
  its own layer; local reactions outrank it only while they last,
  then the display returns to the push — spec in
  `../petlink-relay-design.md`), IMU tuned to daily levels (10-minute
  sleep, calmer motion/shake gates), and the art-free **walking**
  mood (footprint marks under the face, cadence-gated steps).
- `sera-vice-v3.2.1-st7789-dio40-full.bin` — **v3.2.1** (1,436,272
  bytes). Built Dec 4, 2026: calmer still — waking from sleep needs
  ~500 ms of sustained motion, shake needs a 1.0 g jerk. Was the
  running build until v3.3.
- `sera-vice-v3.3-st7789-dio40-full.bin` — **v3.3** (1,844,544
  bytes). Built Dec 7, 2026: battle search, postcards, pack walk
  frames, button feedback dots — see "What's new in v3.3" below.
  App-only twin: `sera-vice-v3.3-st7789-app.bin` at 0x10000.
- `sera-vice-v3.3.1-st7789-dio40-full.bin` — **v3.3.1** (1,844,752
  bytes). Built Dec 9, 2026: a failed battle search (45 s, nobody
  found) now lands as Grumpy for ~3.5 s before she settles back,
  instead of dropping straight back to rest (Marcus's desk-side
  call). App-only twin: `sera-vice-v3.3.1-st7789-app.bin` at 0x10000.
- **v3.4.0** (1,880,768 bytes full image; binaries retired
  Dec 29, 2026). Built Dec 10, 2026: the menu sub-system — hold
  OK opens it, battle search is its first entry (see "What's new
  in v3.4" above). Superseded same day by v3.4.1 before flashing.
- `sera-vice-v3.4.1-st7789-dio40-full.bin` — **v3.4.1** (1,882,512
  bytes). Built Dec 10, 2026: menu plus the two battle fixes
  above (see "What's new in v3.4.1"). App-only twin:
  `sera-vice-v3.4.1-st7789-app.bin`
  (1,816,976 bytes) at 0x10000 — prefer that on a provisioned
  unit, it keeps Wi-Fi/relay config and the pack.

- `sera-vice-v3.4.2-st7789-dio40-full.bin` — **v3.4.2**
  (1,885,936 bytes). Built Dec 10, 2026: OpenPET splash +
  configurable device name (see "What's new in v3.4.2" above).
  App-only twin:
  `sera-vice-v3.4.2-st7789-app.bin` (1,820,400 bytes) at
  0x10000 — prefer that on a provisioned unit; NVS survives, so
  the splash derives the subtitle from the saved device_id.

- `sera-vice-v3.4.3-st7789-dio40-full.bin` — **v3.4.3**
  (1,885,936 bytes). Built Dec 10, 2026: menu navigation
  panel-only redraw + division-free dim + scan self-heal rate
  limit (see "What's new in v3.4.3" above). App-only twin:
  `sera-vice-v3.4.3-st7789-app.bin` (1,820,400 bytes) at
  0x10000 — prefer that on a provisioned unit.

- `sera-vice-v3.4.4-st7789-dio40-full.bin` — **v3.4.4**
  (1,887,360 bytes). Built Dec 10, 2026: About menu page (see
  "What's new in v3.4.4" above).
  App-only twin: `sera-vice-v3.4.4-st7789-app.bin`
  (1,821,824 bytes) at 0x10000 — prefer that on a provisioned
  unit.

- `sera-vice-v3.4.5-st7789-dio40-full.bin` — **v3.4.5**
  (1,887,408 bytes, ends 0x1CCCB0). Built Dec 10, 2026: USB CDC
  TX timeout capped at 10 ms so serial logging can never stall
  the loop with the monitor closed (see "What's new in v3.4.5"
  above).
  App-only twin: `sera-vice-v3.4.5-st7789-app.bin`
  (1,821,872 bytes) at 0x10000 — prefer that on a provisioned
  unit.

- `sera-vice-v3.4.6-st7789-dio40-full.bin` — **v3.4.6**
  (1,887,840 bytes, ends 0x1CCE60). Built Dec 10, 2026: scanner
  watchdog + duplicate advertisements accepted, so repeat
  battles can't wedge on library scan state (see "What's new
  in v3.4.6" above). Includes the v3.4.5 serial fix.
  App-only twin: `sera-vice-v3.4.6-st7789-app.bin`
  (1,822,304 bytes) at 0x10000 — prefer that on a provisioned
  unit.

- `sera-vice-v3.4.7-st7789-dio40-full.bin` — **v3.4.7**
  (1,888,912 bytes, ends 0x1CD290). Built Dec 10, 2026: the
  repeat-battle wedge was our own peer-connected flag, not the
  scanner — it now goes stale, clears at search start, and
  failed searches self-report (see "What's new in v3.4.7"
  above). Includes the v3.4.5 serial fix and v3.4.6 scanner
  hardening.
  App-only twin: `sera-vice-v3.4.7-st7789-app.bin`
  (1,823,376 bytes) at 0x10000. (Binary removed in the Dec 17
  cleanup — see above.)

```bash
# Normal update of a provisioned unit (keeps NVS, pack, gallery):
esptool --chip esp32s3 --port /dev/ttyACM0 --no-stub write_flash 0x10000 sera-vice-v3.4.30-st7789-app.bin
```

(v2's image ends at 0x84E00, well below the themepack partition at
0x200000 — flashing firmware never disturbs an installed pack.)

Two hard-won facts are baked into that file name:

- **ST7789**: LOLIN ships this board with ST7789 *or* GC9A01 panels.
  Marcus's is ST7789 (the GC9A01 build booted but showed garbage).
- **DIO / 40 MHz**: his rev v0.2 chip will not boot from flash at
  QIO / 80 MHz — the ROM dies loading the bootloader
  (`ets_loader.c 78`, TG0 watchdog loop). DIO/40 boots every time.
  Any future image for this board must be stamped DIO/40.

Cleanup note (Nov 5, Marcus's "only keep working output" rule): the
QIO/80 merged images, the GC9A01 builds, the app-only images, and the
diagnostic DIO/80 + QIO/40 variants were removed from this folder.
They're all regenerable from the source here: `pio run` rebuilds both
panel apps (splash prints its panel), and a flashable full image is
`esptool merge-bin` over the build's bootloader.bin (0x0),
partitions.bin (0x8000), firmware.bin (0x10000) — **always with
`--flash-mode dio --flash-freq 40m --flash-size 4MB` for this board.**
The DIO/40 stamp must happen here, at merge time: setting
`board_build.flash_mode = dio` in platformio.ini instead makes the
build fail outright (the Arduino package ships no prebuilt dio_40m
bootloader for this chip — v2 build trap, found Nov 5).

If upload won't start, hold the left (GPIO0/BOOT) button while plugging
in USB-C to force download mode. Marcus's distro esptool (Debian 4.7.0)
is missing its stub-flasher files — hence `--no-stub` above, or use a
pip-venv esptool.

## Files

- `src/main.cpp` — mood engine, IMU triggers, buttons, LED, serial
- `src/faces.h` — the eight faces, drawn with TFT primitives
  (in v2 these are the built-in **fallback** faces)
- `src/themepack.h` — v2: the SRPK pack format spec, partition
  validation + rendering, and the cat-first serial pack receiver
- `src/petlink.h` — v3: NVS config + provisioning console, Wi-Fi
  state machine, and the PetLink WebSocket client (hello / heartbeat
  / events / acks / approval.answer out; mood.set / mood.clear /
  status.get / image.* / approval.request / plugin.<id>.set|.get
  in, plugin.<id>.reply out); `FW_VERSION` lives here
- `src/plugin_api.h` — v3.5.1: the plugin contract (Services in,
  status out, optional relay handler); `src/plugins/plugins.h`
  — registry + toggles + relay dispatch; `src/manifest.h` —
  embedded .bin manifest (included plugins + versions only,
  read by the configurator before flashing)
- `src/plugins/battles/` — plugin #1 (v3.5.0; engine v3.3): BLE
  battle search + sprite script (resolver stubbed), exemplar README
- `src/menu.h` — v3.4: menu sub-system + entry registration API
  (`addEntry` / `addSettingsEntry`); MENU BUILDER NOTES at the top
- `src/settings.h` — v3.4.29: Brightness (PWM, NVS) / Mute (NVS) /
  Wi-Fi page / About
- `src/gallery.h` — v3.4.27: 16-card ring at 0x300000, viewer,
  Details/Replay/Delete (v3.4.30)
- `src/authorize.h` — v3.4.24: HMAC authorize primitive + local
  serial test (v3.4.25)
- `src/jingles.h` — chart RTTTL data + non-blocking player
  (GPIO13 piezo; silent-logging without `BUZZER_PIN`)
- `src/board_pins.h` — every pin, with its source
- `partitions.csv` — v2 flash layout (see the partition map above)
- `platformio.ini` — panel envs + `s3minipro_st7789_core40` (the
  current build env); display config lives here as build flags
  transcribed from LOLIN's Setup404/406
- `../themepacks/` — pack builder (`build_pack.py`) and the
  chibi-sera / winter / christmas packs

## Knobs worth turning

- `SLEEP_AFTER_MS` (main.cpp) — 300000 (5 min real idleness →
  Sleepy, v3.4.13).
- `LED_BRIGHTNESS` — 0.35 default. The case's diffuser helps too.
- Backlight brightness is a user setting now (Settings >
  Brightness, PWM on GPIO33, persisted), not a compile-time knob.
- Shake/flip sensitivity — shake `jerk > 1.0f`, flip `az > 0.55f`
  in `pollImu()`.

## Flashing WITHOUT PlatformIO — other routes

Arduino IDE cannot flash a bare .bin by itself — it only uploads sketches
it compiles. A merged full image (previous section; app-only images
work the same way at offset 0x10000) works with any of these:

- **esptool bundled in Arduino IDE**: look under
  `Arduino15/packages/esp32/tools/esptool_py/`, or `pip install esptool`
  in a venv. Same command as above (esptool v5 spells it `write-flash`;
  v4 uses `write_flash`). Port: COMx on Windows, /dev/ttyACM0 on Linux,
  /dev/cu.usbmodem* on macOS.
- **Browser flasher** (zero installs): the Adafruit WebSerial ESPTool
  page in Chrome or Edge — connect, offset 0x0, pick the file, flash.

## Related work

- **Case:** `../case/` — printable enclosures; v1.1 landscape brick
  (horizontal 18500, push-fit). The earlier chibi bust enclosure
  was a one-off personal piece and moved out of this repo Dec 4,
  2026.
- **Official Muse Gadget path:** explored Nov 5, 2026 and dropped
  (see `../BUILDLOG.md`); PetLink is the pairing story.

