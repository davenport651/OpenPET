# Firmware space note — 2026-12-17

**The ~1.5 MB factory section is Arduino core 4.0, not OpenPET code.**

- v3.4.23R1 app image: 1,581,344 bytes (~1.51 MiB); flash 76.5% of
  the 2,031,616-byte app partition (s3minipro_st7789_core40 env).
- The growth arrived with the Arduino core 3.3.12 → 4.0 migration
  (v3.4.23). Removing the per-search BLE-restart workaround
  (v3.4.23R1) saved only 288 bytes — workaround consolidation will
  not reclaim meaningful space.
- Top contributors, v3.4.23R1 linker map (flash/IRAM/data sections,
  ~1.45 MB attributed): main.cpp.o (our code + embedded assets)
  152 KiB, libnet80211 150, libbt 117, libtfpsacrypto 114,
  liblwip 109, libwpa_supplicant 69, libmbedtls 66, libbtdm_app 66,
  libBLE 61, libpp 51, libTFT_eSPI 39 KiB. Radio + TLS + network
  stack dominates; OpenPET's own code is ~10% of the image.
- Standing concern (Marcus): never run out of firmware space.
  Levers in order: (1) profile first via linker-map analysis by
  library before cutting features; (2) partition-layout resize
  (factory vs OTA slot sizes) is where the real headroom is.

Same day, repo binary cleanup: v3.4.1–v3.4.22 app+full binaries
(46 files incl. v3.4.10a) removed from the tree; milestone images
kept (unversioned, v2, v3, v3-usbfix, v3.1, v3.2, v3.2.1, v3.3,
v3.3.1, v3.4.0, v3.4.23, v3.4.23R1). Removed binaries are
recoverable from git history, e.g.
`git show a55887c:firmware-s3minipro/sera-vice-v3.4.22-st7789-app.bin`.
