# Battle v2 — sprite exchange + human-timescale encounters (design note)

**Status: FILED, NOT BUILT.** Marcus's idea, Dec 9, 2026, sketched
the same afternoon as the first completed battle (vs the PC
emulator). The current v3.3 battle (local sprite script, own-pack
frames only, stub resolver, 6.4 s auto-play) stays as-is until a
build pass is ordered.

## The idea (Marcus's words, condensed)

Shrink the battle sprites and **exchange them over BLE during the
encounter**, so each PET shows *both* fighters: your pet's
attack/defend sprites on the left, the opponent's on the right,
booping into each other as the battle plays out, best-of-three.
And because 6 seconds on-the-line is over before a human registers
it, the encounter needs a **queue on a human-focused timescale** —
the fight waits for its audience.

## Sprite exchange — the math

- Current frames are 128×128 RGB565 = 32 KB each. Too big to swap
  mid-encounter over BLE.
- At **64×64**, one sprite is 8 KB raw; attack + defend = 16 KB
  per direction. Two 64×64 sprites side by side exactly fill the
  128-px-wide screen — the size cut is also the layout.
- Flat chibi art compresses well: palette-indexed (16 colors,
  4-bit) halves it to ~4 KB/pair-of-sprites territory, and RLE on
  top crushes flat backgrounds further. Target: the whole exchange
  (both directions) under ~2 s of transfer.
- Exchange rides the existing encounter: after the info block
  swap, while the link is up. Payload chunking precedent is the
  postcard transfer (hash-verified, bounded). Sprites land in RAM
  (PSRAM), never flash — they're borrowed art for one encounter,
  not pack content.
- Fallback stays: no sprite received (old firmware peer, timeout)
  → current behavior, own-pack frames or mood fallback.

## The bout

- **Best of three rounds**, ~2 s a round ≈ the 6 seconds
  on-the-line Marcus named: sprites face off, round winner's
  sprite boops the loser (firmware-side offset animation — no
  extra data), round banner, next round.
- Needs the real deterministic resolver (same inputs → same
  outcome on both devices, no mid-bout traffic): rounds scored
  from the stat draft (HP/ATK/SPD/DEF) with the exchange's shared
  seed. The v3.3 stub (initiator wins) retires here.
- Both screens mirror: each device renders the same script from
  the same exchanged data, left/right flipped per owner.

## The human-timescale queue

The encounter splits into two clocks:

1. **Machine time** (seconds): discovery, info + sprite exchange.
   Ends with both devices holding everything the bout needs.
2. **Human time** (as long as it takes): both PETs show the
   face-off — your fighter left, theirs right, "ready?" — and
   *wait*. A chirp (buzzer, when fitted) says a challenger is
   here. Each owner presses OK when they're actually watching;
   the bout plays when both are ready, or when one is ready and
   the other device auto-readies after a long grace (build-pass
   call). Walking away lets the encounter expire politely
   (minutes, not the 45 s search window).

Open questions for the build pass: grace/timeout values; whether
a queued encounter survives one side sleeping (re-wake on press?);
rematch offer at the result screen; whether the exchanged sprite
pair is attack/defend only or attack/defend/win.

## Why it matters

Today's battle is a log event with a light show only the device
sees. Sprite exchange makes the opponent *present* on your screen
— the other person's actual pet, not a frame from your own pack —
and the queue makes it a moment two humans share instead of a
6-second animation one of them probably missed.

## Battles vs Battles Lite (Marcus, Dec 29, 2026 — idea, not ruled)
Two battle tiers: full Battles (sprite/avatar exchange, S3-class and
better) and Battles Lite (text + stats only, for C6/C3-class devices
with no PSRAM / 1-bit displays). Capability goes IN THE BLE
ADVERTISEMENT: a device advertises which tier(s) it speaks, so peers
negotiate down to Lite instead of failing. Full device meeting Lite
device falls back to text/stats battle; two full devices keep
multi-avatar battles. Same resolver/stats model both tiers — Lite is
a presentation/transport reduction, not a different game.
