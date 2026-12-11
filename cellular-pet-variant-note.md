# Cellular PET variant — filed Dec 11, 2026 (Marcus: sidetrack, "just in case")

Idea: SIM + cell modem so a PET is online anywhere, not just Wi-Fi range.

- Module: LTE-M/NB-IoT (SIM7000-class) $10-20 + data SIM a few $/mo;
  PetLink traffic is tiny. Breaks $10/project cap + adds recurring bill.
- Power: cellular TX bursts (100s of mA spikes) strain ~1000 mAh budget;
  module + antenna don't fit Release 1 case concept.
- Cheap 80%: phone hotspot or BLE-to-phone relay = online anywhere the
  owner is, $0/mo, no new hardware. Modem only wins when PET is
  somewhere the owner isn't.
- Status: POST-Release-1. Not built, not scoped further.
