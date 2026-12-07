# Feature idea: ports to legacy devices (filed 2026-12-06, Marcus)

After the current ESP32 version of the hardware is established, port
the whole OpenPET thing to old devices — PalmOne (Palm OS), Nintendo
3DS, etc.

## Notes

- Sequencing is part of the idea: ESP32 hardware first, established
  and stable; ports come after, not instead.
- Fits the framework's founding premise: OpenPET is platform-agnostic,
  any agentic AI can inhabit it — the ESP32 unit is the reference
  build, not the only possible body.
- Each legacy device is its own porting project (same ruling as
  CoreP4X): its own toolchain, display/input model, and comms story.
  Not flash-and-pair.
- Palm is familiar ground: the Watch Ducks Palm rebuild (DavForge,
  parked until Dec 12 tokens) already lives in that toolchain world.

## Status

Idea only — not designed, not scheduled.
