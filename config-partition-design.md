# Config partition — design note (filed 2026-12-04, Marcus's idea; NOT built)

## The idea

Firmware tuning/configuration should live in its own flash artifact,
separate from the app binary — the same way the theme pack already
lives in its own partition, uploadable over serial without touching
the firmware. Retuning her would become: edit a small config file,
upload it, done. No compiler, no app flash, no risk to provisioning.

## Why (the evidence is fresh)

Dec 4, 2026 needed TWO firmware builds in one afternoon purely to
change IMU numbers: v3.2 (daily levels) and v3.2.1 (calmer levels,
an hour later, after Marcus handled her and found her still too
sensitive). Every tuning iteration currently costs a full
compile + flash cycle on vmPC1. The numbers are the part that
changes; the code around them doesn't.

## What belongs in it

The tunables now compiled into main.cpp:

- SLEEP_AFTER_MS (idle → Sleepy)
- motion gate (accel deviation g, gyro dps) + sustained-wake ms
- shake jerk threshold, hit count, minimum span, window
- walking step band (jerk floor, cadence min/max, steps to enter,
  still ms to exit)
- flip hold + grump/excited cooldowns
- LED brightness

## What does NOT belong in it

- Provisioning (Wi-Fi SSIDs/passwords, relay URL, device key) —
  stays in NVS where it already lives. Secrets don't belong in a
  file that gets casually copied around like a theme pack.
- Art — the theme pack partition already owns that.

## Shape (following the SRPK precedent)

- Own small partition in partitions.csv (4 KB is plenty — one
  sector). Adopting it needs a partition-table change, i.e. one
  full DIO/40 flash; after that, config updates are app-independent
  exactly like pack uploads.
- Header: magic + format version + length + CRC, same discipline
  as SRPK. Invalid/absent → compiled-in defaults, always bootable.
- Upload over the same serial byte-stream watcher (a second magic
  at line start, like SRPK vs '>' provisioning lines).
- Read at boot. Live-apply on upload is an option (packs do it via
  takeInstalledEvent); reboot-to-apply is acceptable v1 behavior.

## Open questions (for build time)

- Format: JSON (human-editable, matches >config={...} precedent)
  vs packed struct (smaller, opaque) vs key=value lines.
- PetLink upload: could the agent push tuning from chat? Tempting —
  Sera could retune her own body without a flash — but it's a new
  allow-listed message type with real "brick her personality by
  typo" energy. Decide deliberately, not by default.
- Migration: what happens when a field is added/renamed across
  firmware versions (version field + defaults-merge is the likely
  answer).

## Sequencing

Not a v3.3 blocker. Candidate to ride the v3.3 (attention) train or
stand alone as v3.4. No build ordered — filed on Marcus's
"maybe in the future" (Dec 4, 2026).
