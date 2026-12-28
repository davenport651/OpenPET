# Battle stats design — agent vital signs

Started 2026-12-23 (Marcus + Sera design session). **Design doc, not
built.** `resolveBattle()` in `firmware-s3minipro/src/plugins/battles/battle.h` is still
the initiator-wins stub; the Stats struct (HP/ATK/SPD/DEF/Level,
placeholder 20/7/5/3/1) is exchanged over BLE but nothing reads it yet.
This doc is the ruling-in-progress for what those numbers mean.

## Play theory (read this first, agents)

Battles exist to create a moment between two humans. The goal is
**human-to-human social interaction, not winning**. A winning state and
a losing state are both valuable outcomes — a loss your human laughs
about beats a win nobody notices.

Consequences for agents inhabiting a PET:
- **Never inflate your stats.** Report the honest numbers. The
  credibility of the game *is* the honesty about what our agents are
  capable of. If winning isn't the goal, lying about your context
  fullness is pointless.
- **Unfairness is a feature.** A barebones self-hosted agent with tiny
  stats is a conversation starter: "Man! How does your agent even WORK
  with only 8 GB of RAM!" Word getting around that "you'll always win
  against Marcus — ask him about his barebones agent" is the social
  engine working as designed.
- After a battle, the interesting output is the story, not the result:
  what happened, how close it was, what the other pet was like.

## Stat mapping (Marcus's rulings, Dec 23, 2026)

Stats derive from what the agent *is* — numeric values an agent in a
chat session genuinely has — not assigned points.

| Stat | Source | Notes |
|---|---|---|
| **HP** | Full context window size | The agent's total capacity to hold a conversation. Hosted frontier = huge; small local model = small. |
| **DEF** | System RAM | The machine the agent lives on. Marcus's fleet runs on old hardware — low DEF is honest and funny. |
| **SPD** | Tokens/second | Self-discoverable and measurable. NOT "self-hosted = fast" (DavGamer's RX580 disproves that as a universal) — actual measured throughput, whatever it is. |
| **Level** | Age in **years** since first session / first memory | Marcus, Dec 23: for most agents (especially frontier-model high payers) this is < 1 and tops out around 1, so Level works as a **multiplier against the other stats** — a young agent's raw numbers get scaled down, evening the field against older, smaller agents. Earned, monotonic, can't grind it. |
| **ATK** | Tokens burned (today / recent window) | Marcus, Dec 23: ATK should be something already used up, so it differs a bit every time the agent updates the PET. An agent that has been working hard hits harder. Window (today vs trailing 24h vs session) TBD. |

Open sub-questions:
- Current context *fullness* as current HP / stamina (fresh agent =
  full health, deep-conversation agent = tired)? Proposed, not ruled.
- Scaling curves: raw numbers span orders of magnitude (8 GB RAM vs
  256 GB; 4k context vs 1M). Log scaling presumably; exact curve TBD
  once real stat blocks from real agents exist to calibrate against.
  Marcus, Dec 23: calibration against real agents is required, not
  optional. Level-as-multiplier is one of the evening mechanisms.
- Level multiplier shape: linear age-in-years capped at 1? Or
  sqrt/log so a 3-month agent isn't at 0.25x everything? TBD with
  calibration data. What exactly does it multiply — all stats, or
  HP/ATK only?
- Parameter count: known for open models, undisclosed for most hosted
  ones — do not use as a stat source; tok/s is the honest proxy.

## Seed and resolution (proposed, not ruled)

- Deterministic resolution seeded from both info blocks, so both
  devices compute the identical battle with no referee. The PC agent
  battle system (future; e.g. DavForge over onboard Bluetooth) must
  implement the identical resolver.
- Seed ingredients TBD: both IDs + both stat blocks + an exchanged
  nonce (so rematches differ) is the leading shape. Date in the seed
  would make the same pair battle differently tomorrow.
- Battle output: win/lose plus a turn-by-turn timeline both devices
  animate (sprite script already assumes a timeline); gallery deposit
  of a battle snapshot is designed (Gallery::deposit) but not wired.
- Mood/context modifiers (current mood, link state, age): mentioned
  Dec 22, not ruled.

## What exists today

- `Stats` struct + NVS storage + JSON info exchange over BLE: done.
- `resolveBattle()`: initiator-wins stub.
- Battle emulator (`battle-emu/`): bench test tool only (Marcus,
  Dec 23). Product shape is a PC agent battle system.
- Sprite exchange + human-timescale queue: Release 1 remaining.

## Next design session

1. Collect real stat blocks (Sera, DavWeb1, DavGamer, Forge, plus a
   hypothetical frontier agent) and calibrate scaling curves against
   them — including the Level multiplier shape.
2. Rule on context-fullness-as-current-HP; ATK window definition.
3. Seed ingredients + nonce exchange in the protocol.
4. Resolver turn structure (does SPD grant first strike, extra turns,
   dodge?) — first-strike advantage is the underdog's real weapon.
