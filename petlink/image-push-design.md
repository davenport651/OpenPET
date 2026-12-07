# PetLink image push — one-off pictures from the agent (design note)

Requested by Marcus, 2026-12-03: moods cover most of what the agent
wants to say, but not everything. The agent needs a way to push **one
or two small generated photos** to the device — a totally unique,
one-off image that no theme pack could have anticipated.

Status: BUILT in firmware v3.3 (Dec 7, 2026), with one variation
Marcus chose at build time: the slots live **in the theme pack**
(its last 2 frames, SRPK header bytes 48/49) rather than in separate
device storage, and a push may carry **two frames shown as an
animation**, not just a still. The pack CRC sums the slot regions
as zeros so a pushed postcard never invalidates the pack. Relay
enforcement landed as designed, plus one rule the design implied
but didn't state: postcards are live-only — the relay never queues
them for an offline device (a stale postcard must not pop up hours
later), and an offline `image.begin` gets an immediate reject ack.

## Shape of the feature

- Agent-side command: `petlink_agent.py image <file> [--hold 600]
  [--reason "..."]`. The client does the heavy lifting: crop/resize
  to 128×128, encode, chunk, send. The device stays dumb: receive,
  verify, draw.
- On the device it behaves like a mood push, not a file transfer:
  the image displays for `hold_s`, **local interaction always wins**
  (button/shake/flip/pickup cancels), then her own engine resumes.
- One or two **one-off slots** on the device, separate from the theme
  pack. A new push overwrites the oldest slot. Slots may persist
  across reboots (a "postcard" she keeps until replaced) — hold
  expiry controls the *display*, not the storage.

## Encoding

- Match the theme-pack pipeline: whatever format the v3 faces use to
  draw is the format a pushed image should arrive in, so the device
  reuses its existing draw path. If faces are JPEG, send JPEG
  (128×128 ≈ 4–10 KB). If they're raw RGB565, budget 32,768 B/image.
- Encode on the agent side (Pillow): center-crop square, resize
  128×128, quality ~80 if JPEG. The agent never sends an unprocessed
  file; the relay never fetches URLs.

## Transport — chunked, allow-listed

Current message discipline is small JSON (the agent client caps WS
messages at 4 KB; the relay forwards a strict directional
allow-list). A base64 image (6–44 KB) does not fit that discipline in
one message, so chunk it:

```json
{"type":"image.begin","id":"…","slot":0,"format":"jpeg","bytes":8123,"chunks":3,"hold_s":600,"reason":"…"}
{"type":"image.chunk","id":"…","seq":0,"data":"<base64, ≤3 KB>"}
{"type":"image.end","id":"…","sha256":"<first 16 hex of payload hash>"}
```

Device replies `image.ack` (shown / rejected + why). Relay changes:
add `image.begin|chunk|end` to the agent→device allow-list and
`image.ack` to device→agent; enforce per-message and total-size caps
at the relay so a bad agent can't stream junk through it.

## Rules (inherited from the mood protocol, on purpose)

- **Offline = expires.** If she is away, an image command lives no
  longer than the existing command TTL (120 s). A photo pushed at
  noon must not pop up at 6 PM — same rule as moods.
- **Agent-only.** Images come only from the paired agent key, like
  mood.set. The device validates format + exact byte count + hash
  before drawing anything; a failed validation is a silent drop plus
  a reject ack, never a partial draw.
- **Not a tunnel.** Fixed size, fixed count, no filenames, no paths,
  no URLs. The relay stays a rendezvous, not a file channel — this
  is the design doc's standing red line.

## Open questions for the build pass

- Theme-pack format check first: JPEG vs RGB565 decides the encoder
  and whether the firmware needs a JPEG decoder (TJpg_Decoder) or
  just a blit.
- Slot storage: LittleFS file vs raw flash partition; wear is a
  non-issue at this write rate either way.
- Does a pushed image also get a caption/reason rendered under it
  (the mood.set `reason` pattern), or is the picture the whole
  message? (Recommendation: picture only — text rendering at 128 px
  is a second feature.)
