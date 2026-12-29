# The "dead" mood — stale-state face (design note)

Filed 2026-12-10. Marcus's idea, same conversation as the battery
note and the OpenPET-Desk homelab-status sketch. **BUILT Dec 29,
2026 as firmware v3.5.2** (Marcus: "she needs dead mood added and
she needs a new theme pack that includes the dead mood. Make it
based on your new years avatar."). As built: relay presence events
(`agent.presence`, relay-originated, unforgeable by either peer;
relay redeploy required), worried at 5 min absent, dead at 15 min
(constants in main.cpp), escalation only while relay link is up
(no-Wi-Fi = link glyph only), dead frame = pack extra 15 with
worried fallback, "bumm bumm" entry jingle + revival chirp
(mute-aware), heartbeat `agent_state`/`agent_absent_s`, relay +
firmware both reject `mood.set dead`. New Year pack
`chibi-sera-newyear` carries dead (15) + working (16) frames.
Compile-verified; hardware behavior unverified until flashed. Release 1
scope, IN per Marcus Dec 10: device-local only, never
agent-pushable, the only PET-visible agent-link up/down signal.
Sequencing: after the plugin-system extraction (Marcus Dec 22:
extract battles + implement plugin system, then alarm); dead-mood
art may ride the pack-format-v2 overlay work (filed Dec 22,
undecided) as an X-eyes overlay instead of a full frame.

## The idea (Marcus's words)

> "Can we add a 'dead' mood where sera's eyes are X's with her
> mouth hanging open and clouds around her head or something
> else that reads 'not alive right now'?"

Spark: the stale-state problem. If the agent behind a PET dies,
mood pushes stop — and the device noticing its agent has gone
silent *is* the alarm. A face that says "not alive right now"
turns the one failure no report can self-report into something
you can see from across the room. Born in the DavWeb1
OpenPET-Desk homelab discussion (his twice-daily Matrix status
report can never report his own death), but it belongs on every
class: if Sera goes silent, the Sera-vice on Marcus's desk shows
X eyes. The body reports the familiar is gone.

## The load-bearing rule

**Dead is device-local truth, never agent-pushable.** If the
agent can `mood.set dead`, it means nothing. The face is driven
by the device's own watchdog over agent contact, and only the
device can enter or leave it. It outranks every layer — pushed
moods, postcards, local reactions — because it's not a mood,
it's a vital sign.

## What counts as dead (design questions)

The device can observe three different silences, and they are
not the same death:

1. **No Wi-Fi** — the device itself is cut off. The agent may be
   fine. (Today this is just the link glyph's job.)
2. **Wi-Fi up, relay unreachable** — infrastructure between
   device and agent is down.
3. **Relay connected, agent absent** — the true case: the
   agent process/host is gone while everything else works.

Case 3 needs the device to *know* agent presence. Options:

- **Relay presence events** (cleanest): the relay already knows
  when the agent connects/disconnects; it notifies the device
  (`agent.online` / `agent.offline` or a presence field in a
  periodic relay ping). Relay allow-list grows by one
  relay-originated message type; relay still decides nothing,
  it just reports who is in the room.
- **Agent heartbeat**: agent sends a periodic `ping`; device
  declares death after N missed. No relay change, but adds
  traffic and every agent implementation must remember to ping
  — a dead-man's switch the agent can forget to hold is a
  false-alarm machine.
- **Inference from last command**: weakest — a healthy quiet
  agent looks identical to a dead one. Rejected.

Leaning relay presence. Build-pass decision.

## Behavior sketch

- **Grace period, then escalate.** No instant death on a blip:
  agent absent > X minutes → worried (or the link glyph turns),
  > Y minutes → dead face. X/Y are build-pass numbers; think
  minutes, not seconds — VM replacements and relay restarts are
  routine and must not kill her nightly.
- **Dead persists** until agent contact resumes. Button presses
  do not revive her (that's the point) — at most a sad little
  button-dot acknowledgment that the *device* is still a device.
- **Revival moment:** on agent return, a gasp — Excited face +
  chirp (buzzer permitting) for a few seconds, then normal
  layers resume. Resurrection should be noticeable; it's the
  all-clear.
- **Heartbeat reports it:** device state in the PetLink
  heartbeat gains the stale/dead flag and time-since-agent, so
  when the agent comes back it can see how long it was gone.

## Art

- X eyes, mouth hanging open, little clouds (or stars/halo)
  around the head — reads instantly at 128×128 and across a
  room. Marcus's spec, 2026-12-10.
- Match the active pack's style (winter chibi for the
  Sera-vice). Per-pack art like every other mood — each theme
  pack draws its own death.
- Two-frame flip (clouds drifting / stars circling, walk-frame
  style) would sell it; single frame is fine for v1. Pack
  format already supports extra frames; under the named-asset
  manifest (plugin-system-design.md) it's just `mood_dead`
  (+ optional `mood_dead_2`), and a pack missing it falls back
  to worried — never a wrong-slot face.
- In the current slot format it appends as an extra frame
  (like battle/walk), drawn by the watchdog path, not added to
  the agent-pushable mood enum.

## Open questions

1. Presence mechanism: relay events vs. agent heartbeat
   (leaning relay).
2. Grace/escalation timings (X worried, Y dead).
3. Does no-Wi-Fi get its own face eventually, or is the link
   glyph enough? (Dead means *agent* dead; conflating the two
   would cry wolf every router reboot.)
4. Revival chirp needs the buzzer; face-only until then. *(Buzzer
   landed Dec 11, GPIO13; jingle playback exists — mute-aware since
   v3.4.29 — so this is no longer gated on hardware.)*
5. Name on the wire: `dead` (Marcus's word). A cuter public
   name (`ghost`?) is a naming-pass call — the face is the
   same either way.

## Sound (Marcus, Dec 12, 2026)
Dead-eyes mood jingle: two long, low-pitched tones — "bumm bumm" (descending, funereal). Play once on entering dead mood, respecting menu Mute. *(Mute is persisted as of v3.4.29; the jingle itself is not implemented — dead mood is not built.)*
