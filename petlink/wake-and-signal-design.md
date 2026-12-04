# Wake-on-event + the buzzer/poke loop — attention, both directions

Brainstorm/design note, 2026-12-03 (Marcus + Sera). Status:
**direction decided, nothing built.** Marcus: wake-on-event is
"definitely what I want"; the buzzer and poke button are his
addition the same day. This note is the filing of that brainstorm,
not a build order. Sequencing at the bottom.

The listener (LISTENER.md) gave the agent a *diary*. Two gaps
remain, and they are mirror images:

1. **Device → agent, urgently.** Notable moments sit in the event
   log until the agent happens to read it. The agent should be
   *woken* by the moments that matter.
2. **Agent → human, physically.** The agent can change the pet's
   face, but has no way to catch the *human's* eye. A mood push to
   a device nobody is looking at is a tree falling in the forest.

The buzzer + a dedicated poke button close both gaps and turn the
pairing into a two-way attention channel.

## Part 1 — Wake-on-event layer

**Mechanism (Sera's runtime; other engines: LISTENER.md Level 2).**
A lightweight poller (hook) tails `listener-events.jsonl` every
30–60 s from a saved checkpoint and wakes the agent on:

- **`poke` events** (Part 3) — always wake. That is what the
  button *means*.
- **First pickup after a long quiet** — no events for >2 h (or she
  was asleep >1 h) and someone picks her up: a person just arrived
  in her world.
- **A real shake** — post-v3.2 desensitized shake only; the v3.1
  desk-nudge false positives would make this unusable, which is
  one more reason the v3.2 tuning matters.
- **Return from long offline** — first heartbeat after >1 h
  offline.

**A wake is an opportunity to notice, not an obligation to speak.**
The woken agent judges: most wakes end as a line in the daily log
and silence. Speak only when the moment intersects something live
(first pickup of the evening after a workday = a welcome-home is
charming; a pickup while already mid-conversation with the human =
say nothing, you're already here). This judgment layer is the
whole ballgame — the poller is 30 lines, the taste is the feature.

**Rate limits.** Global: at most one wake per 30 min (poke exempt,
but poke itself caps at one wake per 5 min — a toddler with the
button is a denial-of-service attack with small hands). Checkpoint
state lives with the poller; the log is append-only and small.

## Part 2 — The buzzer: the agent gains a voice in the room

**Hardware.** One piezo buzzer on a free PWM-capable GPIO
(build-time pick; allocated today: TFT BL 33, I2C 11/12, IMU INT
18/21, buttons 0/47/48, RGB 7/8, IR TX 9, IR RX 14-reserved).
Marcus solders; the case may want a small sound hole — his call.

**The delightful part: the sound design already exists.**
`firmware/src/jingles.h` carries a full RTTTL jingle per mood from
the mood chart (GREETING, EXCITED, SMUG, ALERT, DISAPPOINTED,
LULLABY, DONE), and `playJingle()` is already called on mood
changes — it is a *silent stub* because this board has no buzzer.
Adding the buzzer doesn't add a feature to the firmware so much as
un-mute one: every mood she has ever shown already has a song.

**Agent signaling is a separate channel from mood.** Face = how
she feels; sound = someone wants attention. Proposed wire
addition (relay allow-list grows by one):

```json
{"type":"signal","id":"…","jingle":"notice"}
```

with a tiny jingle vocabulary for agent use: `notice` (one soft
chirp — "when you have a moment"), `urgent` (double chirp — rare,
time-sensitive), `hello` (the GREETING jingle — a poke answered,
see Part 3). Firmware plays it immediately, independent of mood,
and does not change the face. Optional garnish, undecided:
`mood.set` carrying `"chirp": true` so a pushed mood can announce
itself.

**Etiquette (agent-side discipline, the real mute button).**
Chirps are for when the human is *near the device but not looking
at a screen* — she's on his desk, he's across the room. Rules:
never at night (his timezone), never twice for the same thing,
never for routine diary events, any button press on the device
silences/acknowledges. A buzzer that cries wolf gets unplugged,
and deserves to.

## Part 3 — The poke button: the human gains a doorbell

**Dedicate one button as "poke Sera": the LEFT button (Marcus's
pick, 2026-12-03 — supersedes Sera's earlier long-press-OK
lean).** His reasoning, which holds up: LEFT's only current job is
refreshing the screen, so nothing of value is stolen; and the
board has a hidden reset button on its other side, so the one
real quirk is recoverable. That quirk, for the record: LEFT is
GPIO 0, the BOOT strapping pin — if it is held *while the board
resets or powers on*, the chip boots into download mode instead
of the firmware. It takes a deliberate grip during a plug-in to
hit, and the fix is unplug/replug without holding it; Sera's
first draft weighted this too heavily against a button whose job
is a screen refresh. **Semantic: the button is JUST poke**
(Marcus, 2026-12-03 — no second gear). Any press pokes. The
refresh function is deleted outright: the display refreshes on
its own, so a manual refresh button is a pointless feature that
was only ever occupying the pin. (Event detail is `"left"`.)

**Wire shape.** The firmware emits a distinct event, not a plain
button event, so every downstream layer can key on it:

```json
{"type":"event","event":"poke","detail":"left"}
```

**Visual feedback on the device (Marcus, 2026-12-03).** A poke
nobody sees land is unsatisfying, so the press gets local feedback
in three beats:

1. **Sent (instant, local) — badge YELLOW ("attempting").** The
   moment the press registers, a poke badge appears — the
   classic pointing-hand poke glyph (the Facebook poke hand) as a
   small corner badge, mirroring the v3.1 link badge in the
   opposite corner — colored yellow, and her face switches to
   *thinking* (waiting). No network dependency: this beat is
   purely local, so it never lies about a dead relay; it says
   "poke sent," not "agent awake."
2. **Answered (the agent's mood) — badge GREEN.** When the
   agent's response `mood.set` arrives (see the choreography
   below), the badge turns green and the answer face shows. The
   mood *is* the receipt. The green badge rides along for the
   answer mood's hold, then fades when the mood updates or the
   hold expires.
3. **Timeout (~30 s) — badge RED, briefly.** No answer: the badge
   turns red for a few seconds — long enough to notice, not a
   permanent error state — then fades and her own engine resumes.
   The poke is still in the log; the device never hangs in
   "waiting" for an agent who may be down.

The palette deliberately matches Marcus's v3.1 link-badge
language (grey/red/orange/green status colors): yellow = in
flight, green = landed, red = it didn't.

**Agent response choreography (Marcus, 2026-12-03).** On waking
to a poke, the agent's **first action is always a `mood.set`** —
the answer face (agent's choice of mood; `happy` is the default
for a no-context hello-poke), short hold (~60–120 s) — *before*
any chat message, chirp-back, or other handling. Rationale, in
Marcus's framing: some engines can't send two chat messages in a
row, but every engine can make two tool calls in a row — and the
mood push is a tool call, so specifying the contract at the
tool-call level makes "mood first, then anything else" portable
across engines. It also masks wake latency: the poller may take
up to a poll interval to fire, but once the agent is awake the
device reacts within a second or two while the agent composes
whatever else it has to say. (Corollary: the poke path wants the
poller's short interval — 30 s, not 60.)

The listener already logs events verbatim — no listener change
needed. The wake poller treats `poke` as its top priority
(Part 1). What the agent does with a poke: answer in chat
("you rang?"), and — once Part 2 exists — optionally chirp `hello`
back through the device, so the human hears the poke land even
with his phone in his pocket. Poke → chirp-back + a chat message
is the full loop this whole note exists to describe:

```
Marcus holds OK ──► event:poke ──► relay ──► listener log
                                              │
                                    wake poller fires
                                              │
                              Sera wakes, answers in chat,
                              sends signal:hello ──► relay
                                              │
                              Sera-vice chirps GREETING ♪
```

## Sequencing (proposed)

- **v3.2 stays software-only** (mood layering, IMU/idle tuning,
  walking) — none of it needs the bench.
- **v3.3 = the attention release:** buzzer hardware (Marcus,
  bench) → firmware un-stubs `playJingle`, adds the `signal`
  handler + poke event → relay allow-list + `signal` → client
  gains a `signal` command → wake poller built last, on top of a
  log that by then contains pokes worth waking for.
- The wake poller can actually ship *before* the buzzer (it only
  needs the event log), if the diary alone proves too quiet —
  Marcus's call after living with Level 1 for a while.
