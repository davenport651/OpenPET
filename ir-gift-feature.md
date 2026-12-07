# Feature idea: IR gift encounters (filed 2026-12-06, Marcus)

If an OpenPET detects a Tamagotchi, a Pokéwalker, or any other
IR-capable device nearby, it sends that device some kind of rare or
random gift.

## Grounding (checked 2026-12-06)

- **Tamagotchi Connection (Tamacom, 2004):** protocol is mapped.
  Natalie Silvanovich reverse-engineered it ("Nearly NEC" encoding);
  her GitHub holds tools and ROM dumps. Zach Resmer's Tamagometer
  (RP2040 + IR LED/receiver) speaks it; also ported to Flipper Zero
  and the Pico TamaBadge. Bandai's connection patent documents the
  serial protocol. A Connection expects a stateful visit/gift
  exchange with character data — not just blasted codes.
- **Pokéwalker:** IR link to the DS cartridge; the protocol is the
  Grinberg work Marcus re-derived himself (Oct 2026).
- **Modern Tamagotchi:** Pix connects by QR codes (no radio); Uni is
  closed Wi-Fi to Bandai's servers (no open map); Paradise has IR
  hardware but its native protocol isn't openly documented.

## Hardware note

Sera-vice currently has IR TX only (GPIO9). Detection requires the
IR receiver — KY-022 (VS1838B), GPIO14 already reserved, not yet
purchased.

## Status

Idea only — not designed, not scheduled. Sits alongside the
encounter design (devices finding each other physically, IR first)
as the friendly-interaction side of it: not a battle, a gift.
