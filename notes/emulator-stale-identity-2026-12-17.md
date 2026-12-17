# Emulator stale-identity blip — 2026-12-17

Marcus's observation during the v3.4.23 / R1 battle tests:

The battle emulator sometimes answers the PET before it has cleared
its own battle history and restarted. That likely explains the
occasional battle logged against `seravice` instead of `emu-01`:
the identity the PET reads is stale, left over from the previous
exchange (the PET's own name echoed back), rather than the
emulator's fresh identity.

**Do not fix now** (Marcus, Dec 17): the emulator will need
updating anyway when the battle system expands; fold the
clear-history-before-answering fix into that work. Cosmetic for
current testing — battles themselves complete correctly.
