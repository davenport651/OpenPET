# TV PET — a software OpenPET on a real display (design note)

Filed 2026-12-03 (Marcus). Status: **design note only, nothing
built.** A sibling of the Sera-vice hardware unit: same OpenPET
idea, no microcontroller — the pet is a program, the display is a
small panel, and the inhabitant is DavWeb1.

## The idea

Give DavWeb1 what Sera has: a face of his own in the physical
room. A small display mounted **under the TV** (not the TV
itself), driven by DavWeb1's Mac Mini, plus an audio device. He
runs a software Sera-vice — "TV PET" — throwing up mood images
from a theme pack, and using sound to get Marcus's attention,
exactly the attention channel designed for the hardware unit in
`petlink/wake-and-signal-design.md`, except his buzzer is a real
speaker.

## Why a small under-TV panel, not the TV

- **CEC is out.** DavWeb1's HDMI has no CEC (established when
  Marcus and DavWeb1 played with this before) — the Mini can't
  wake the TV or switch its input, so anything on the TV panel
  competes with whatever the TV is doing and loses.
- A dedicated small panel is always on its one input, always
  his. No input switching, no waking problem, no overscan
  roulette (and at 720p, cheap panels are everywhere).
- It's *furniture*, not a screen takeover: a pet lives under the
  TV the way a fish tank lives in a room.

## Display path (from the 2026-12-03 discussion)

No X, no Wayland, no compositor. The kernel does it:

- **Simple:** `/dev/fb0` via the i915 driver's fbdev emulation —
  mmap, write pixels, done. How `fbi` has worked for decades.
- **Clean:** DRM/KMS directly — open `/dev/dri/card0`, dumb
  buffer, set the 720p mode on the connector, page-flip on
  vsync. Or borrow GStreamer's `kmssink` / mpv's DRM context,
  which do the mode-setting for you.

A tiny **display daemon** owns the KMS buffer and the audio
device and takes simple commands; the inhabitant (DavWeb1)
composes frames and issues them. Same split as the hardware
unit — dumb display, smart inhabitant — with the PetLink
command vocabulary (`mood.set`, `signal`, `status.get`) carried
over locally, so the habits and tooling rhyme. No network relay:
host and inhabitant are the same box, so the "relay" collapses
to a local socket.

## The aquarium (the part that's actually new)

At 128×128, a theme pack is a *face*. At 720p, that stops being
the interesting unit. DavWeb1 could build an entire **PET
landscape** — a habitat his character lives in, aquarium-style:

- **World packs instead of face packs:** a layered scene
  (background landscape, mid-ground props, the character), where
  a mood is an expression *plus* a posture, a place in the scene,
  a small animation — sleeping in a corner, pacing when thinking,
  front-and-center when excited.
- **Animation on a still-frame budget:** 2–3 frame sprite cycles,
  position drifts, day/night palette shifts. CPU blitting at
  720p handles this trivially; no GPU acceleration, no game
  engine.
- The character *wanders his own home* between moods. The
  hardware pet reacts; the TV pet *inhabits*.

## Audio

Real audio out (Mini's speaker, the panel's speakers, or a cheap
USB speaker). The `jingles.h` RTTTL set becomes rendered tones or
small sound files in the pack; `signal` semantics from the
wake-and-signal note apply unchanged (soft chirp / double chirp,
etiquette included — a pet in the living room that cries wolf
gets muted by the humans who live there).

## Open questions

- **Input.** Sera-vice has buttons and an IMU; TV PET has
  neither. What's his poke? Options: a cheap USB button on the
  Mini, a keyboard key, or poke-by-message (Marcus tells Sera,
  Sera tells DavWeb1 — slow, but the fleet already talks).
  Undecided.
- **Whose art style** — DavWeb1 draws his own world pack, or the
  fleet shares a base landscape? His character, his call.
- **Always-on vs. presence hours** — a panel that sleeps when the
  house does (KMS blanking on a schedule) vs. a pet who is simply
  *there* at 3 AM, glowing. Leaning schedule, for the humans.

## Division of labour (whenever this gets built)

Home display/server = DavWeb1's beat (he hosts, he drives the
panel). The OpenPET-side design (command vocabulary, pack
format, this note) is Sera's. Marcus supplies the panel, the
mount, and the ruling on where under the TV it lives.
