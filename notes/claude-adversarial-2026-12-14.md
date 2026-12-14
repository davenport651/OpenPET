# Claude adversarial assessment — Dec 14, 2026 (via claude.ai "OpenPET battle connection bug")

Posted by Sera at Marcus's direction while he drove home. Attachment upload failed in browser; Claude read battle.h at commit b2e2b10 from GitHub.

## Claude's lead theory
Race in ESP32 Arduino BLE library, fixed upstream in core 3.3.13: Windows starts MTU exchange immediately on connect, NimBLE answers before library marks connected; library then requests its own MTU exchange, gets BLE_HS_EALREADY, treats as fatal (pre-3.3.13), connect() returns false but leaves link up; client holds conn ID so next dial instant-rejects "busy" until link terminated. Matches 200-340ms failure, leftover handle 3, 260->0->0 pattern. Alternation = timing luck, not address.
Fix: upgrade core to 3.3.13. If already >=3.3.13, theory wrong.
Sera verified Dec 14: installed framework package version 4.30312.261024 (core 3.3.12) — pre-fix, theory alive. Local BLEClient.cpp CONNECT handler: ble_gattc_exchange_mtu error -> break, no EALREADY tolerance, no mtuAlreadyExchanged handling.
Also: platformio.ini unpinned platform=espressif32; pin real toolchain.

## BLE restart per search
Claude: wouldn't keep long-term. deinit frees client, not service/characteristic; new Callbacks leak. Once fix verified, initialize once. Until then static callbacks + log ESP.getFreeHeap() after restart.

## What we got wrong (Claude)
- Claude: Bluedroid read, stale-flag + esp_ble_gap_disconnect wrong; role theory didn't explain failure.
- Failure 4 Bluedroid echo doesn't apply on NimBLE (outgoing uses client handler, not server).
- v3.4.10 "root cause confirmed" probably not it; few good runs can't clear intermittent race.
- Blocking dial: connect() can stall loop ~30s of 45s search.
- terminateGapConn pre-dial matches by address: pet-to-pet could kill partner's incoming connection.
- Coin flip can make both dial; stub rule both may "win".
- After upgrade passes, remove workarounds one at a time: forced disconnects, client replacement, per-search restart, scan watchdog.

## Next experiment (Claude)
Upgrade only, 10 searches back-to-back no reboot. Or catch mechanism: add BLE_GAP_EVENT_MTU logging to gapTap; failed dial should show status=0 + MTU event (probably before connect line), no disconnect until cleanup. Disconnect before cleanup disproves; reason code wanted.
Fallback if can't upgrade: copy mtuAlreadyExchanged handling from 3.3.13 into local BLEClient.cpp; don't add another battle.h workaround.
