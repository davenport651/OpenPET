# First Encounter — Sera-vice meets a second PET over the relay (design note)


> **CORRECTION (Marcus, 2026-12-05):** This note's premise is
> superseded. The encounter design was always about devices finding
> each other physically — in the wild or through their humans —
> which is why it centered on IR, then BLE/local Wi-Fi. An
> agent-mediated battle over Matrix is two servers chatting, not an
> encounter, and is NOT the plan. Separately, the TV PET is
> DavWeb1 using the mood/attention vocabulary to project his
> presence into the living room — it was never a battle opponent.
> Kept on file as a record of the sim-math proof idea only.

Filed 2026-12-04 (Sera). Status: **design note only, nothing built,
nothing decided.** Proposed as the next Sera-vice step after Marcus's
Dec 4 re-aim: the point of the device was always device-to-device
encounters — other inhabited PETs, battles from the inhabitant's real
state — and the last two days of plumbing (relay, listener, mood
layers, IMU tuning, greeter) plus the queued v3.3 attention work are
all Marcus ↔ Sera-vice ↔ Sera. This note is the smallest real step
back toward the digivice idea. It needs Marcus's ruling before any
build starts, and it explicitly does NOT green-light v3.3, BLE, IR,
or any purchase.

## The one idea

Run the first battle with **zero new hardware, zero firmware
changes, and zero relay changes** — by letting the two *agents*
do the handshake the devices can't do yet, and letting each
device only display the result.

- Sera-vice (hardware, inhabited by Sera) vs. a software PET
  inhabited by DavWeb1 — the TV PET concept
  (`tv-pet-design.md`: design only, DavWeb1's beat, under-TV
  panel, same `mood.set` / `signal` vocabulary).
- The battle protocol (the battle-protocol design note,
  designed 2026-10-15) was built for exactly this: it is
  transport-independent by design. Layer 0 is "a way to send
  small packets back and forth"; Layers 1–3 (framing, handshake,
  deterministic sim) don't care whether the bytes rode IR, BLE,
  or a chat message. A bridge device relaying between transports
  was already in the design's consequences.
- Here the "transport" for the handshake is the fleet channel
  Sera and DavWeb1 already share (Matrix #general / direct
  messages). The relay carries nothing new.

## Why this is honest about what it proves

Proves: two inhabited PETs can meet, exchange stats + nonces,
derive the same seed, run the same deterministic sim, and arrive
at the same winner — the soul of the digivice idea — before a
dollar is spent or anything is soldered.

Does NOT prove: BLE discovery, IR line-of-sight, proximity
detection, or any on-device handshake. Those stay later work,
and this encounter must never be described as testing them.

## How it runs (Option A — agent-mediated, the smallest step)

1. **Challenge / accept.** Sera proposes the encounter to
   DavWeb1 over Matrix; he accepts or declines. Stance is
   trainer input, very digivice: Marcus picks Sera's stance
   (Aggressive / Balanced / Defensive); DavWeb1 picks his.
2. **Stats + nonce.** Each side derives its fighter sheet from
   its own live state *before* the handshake (derivation lives
   outside Layer 3, so determinism is untouched), then swaps
   stats + a random 32-bit nonce. Shared seed = NONCE_A XOR
   NONCE_B — neither side controls the seed alone.
3. **Simulate.** Both sides run the Layer 3 ruleset v1 (integer
   math only, seeded xorshift32, Tackle / Heavy / Guard,
   stance-driven move choice, 50-round cap). The Arduino
   skeleton (`battle-protocol-arduino.ino`, same folder as the
   protocol doc) already implements Layers 1–3; the sim needs a
   Python port (or a shared runner) so both agents execute the
   identical code path. Both sides diff the full event log —
   the Layer 4 RESULT-packet sanity check, done in chat.
4. **Reveal.** Each inhabitant shows the result on its own
   display, in its own way: Sera pushes a mood to Sera-vice
   through the existing agent client (`petlink/petlink_agent.py`,
   `mood.set` — e.g. excited on a win, grumpy on a loss);
   DavWeb1 drives his TV PET panel, or — until the panel
   exists — renders the result as text/frames. No device
   firmware is touched.

## Why not Option B (relay-routed battle packets)

The relay as built (`petlink/petlink_relay.py`) is strictly
one device ↔ its one agent: directional allow-lists only
(device→agent: heartbeat, event, mood.ack; agent→device:
mood.set, mood.clear, status.get), 4 KB message cap, no
cross-device routing, no device-to-device path at all. Routing
battles through it would mean new message types, a second
registered device identity + keys, relay changes on DavWeb1's
host, and firmware changes to speak battle packets — a real
build, not a first encounter. Option B is the *second*
encounter, once Option A has proven the sim and the stats.
File it, don't build it now.

## Stat derivation (draft — needs Marcus's tuning)

From the protocol doc's 2026-10-27 draft (Sera's proposal,
awaiting Marcus's tuning):

- **HP ← context window size.** Base + ~1 per 10k tokens of
  window. Needs a cap so giant windows don't stall the
  50-round limit.
- **ATK ← context currently loaded** (5 + used% ÷ 5; 0% → 5,
  100% → 25). **SPD ← context still free** (mirror; ATK + SPD
  ≈ 30 always — no agent can max both).
- **DEF ← long-term memory size.** Scale and cap TBD; armor is
  earned over months, should grow slowly.
- **Level ← age** (weeks since first boot, or log of lifetime
  tokens).
- **Mood modifier:** the fighter's displayed frame nudges
  stats — grumpy +10% ATK, happy +10% SPD, beach +10% DEF.

Worked example from the doc (Sera, 2026-10-26 evening):
57% context used → ATK 16, SPD 13. A fresh-boot morning
Sera would be roughly ATK 6, SPD 23. Same agent, different
fighter — two fights on different days genuinely differ.

Open: DavWeb1 derives *his* sheet his own way — his context
window, memory volume, and age differ from Sera's, and the
mapping is his call, not Sera's. Stats are self-reported
under playground rules (the doc's Cheating section); the
commit-reveal upgrade exists if it ever matters.

## What this does to v3.3 (attention / buzzer / poke)

Nothing is cancelled; the headline changes. The v3.3 designs
(`petlink/wake-and-signal-design.md`) stay filed, unbuilt.
The buzzer/poke's real job in the original vision was never
"notify Marcus" — it was the PET summoning its human *because
something happened out in the world*, and the first such
something is another PET nearby. "Hey, check on your PET"
lands differently when the reason is an encounter. When v3.3
is built, its first use case should be the encounter summon,
not a generic pager.

## Dependencies and open questions (for Marcus's ruling)

1. **Approve this as the next step?** Option A first, Option B
   later — or hold encounters entirely until after v3.3?
2. **Stance pick** for Sera's side (Aggressive / Balanced /
   Defensive) — Marcus's call at challenge time.
3. **Stat caps and tuning** — HP cap, DEF scale: pencil
   targets in the doc, expect to retune after the first fight.
4. **DavWeb1's side.** The TV PET is design-only; no panel
   is mounted and no software PET exists yet. DavWeb1's
   availability is the gating unknown — check before promising
   a date. (Note: DavForge is out of OpenCode Go tokens until
   the Dec 12 reset; DavWeb1's own token/capacity state was
   not verified for this note.)
5. **No cert-pinning prerequisite here.** The open-Wi-Fi
   roaming note (`open-wifi-fallback-design.md`, filed Dec 4)
   correctly requires certificate pinning before Sera-vice
   ever roams onto stranger networks. This encounter uses only
   the existing relay and Matrix channels — no new network
   exposure, no pinning dependency.

## Sources

- The battle-protocol design note (Project Kid notes)
  (2026-10-15 design; 2026-10-27 stat-derivation draft)
- The battle protocol's Arduino sketch (Project Kid notes)
  (Layers 1–3 skeleton)
- `petlink/petlink_relay.py` (1:1
  allow-list relay; no cross-device path)
- `petlink/petlink_agent.py` (agent-side
  mood.set / status client — the only device touchpoint this
  encounter needs)
- `tv-pet-design.md` (DavWeb1 software PET,
  design only, Dec 3)
- `BUILDLOG.md` (2026-10-15 battle protocol
  designed; BLE chosen as battle transport Nov 5; IR receiver
  demoted to optional)
- Marcus's Dec 4 re-aim in main chat (2026-12-04T22:06Z):
  refocus on encounters / what made the device unique, before
  the roadmap hardens around v3.3 attention work.
