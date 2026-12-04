# Open-Wi-Fi fallback ("dial home from anywhere") — design note
(filed 2026-12-04, Marcus's question from the road; NOT built)

## The idea

When the Sera-vice is disconnected from ALL saved Wi-Fi networks
(red link badge), she slowly polls for OPEN (unencrypted) access
points, joins one, and tries to reach the relay. If the relay hello
completes, she's home in every way that matters — moods, events,
heartbeats — until a saved network appears or the AP drops her.

Marcus's framing, Dec 4, watching her red Wi-Fi icon in the car:
program her so she can find "any open Wi-Fi access points that
might have an Internet connection to dial home."

## Why it's mostly already there

petlink.h's Wi-Fi state machine already round-robins her saved
networks (try, timeout, next, 2 s pause). The fallback is a new
lowest tier in that machine, not a new machine:

1. Saved networks keep absolute priority, on their existing cycle.
2. Only after saved attempts have failed for a while (say 2 min
   continuously down) does the fallback arm.
3. Slow scan cycle (every ~3–5 min, Marcus said "slowly"): scan,
   filter to open APs, try the strongest 1–2, ~15 s each.
4. "Has internet" is NOT the test — a completed relay hello is.
   Join → DHCP → open the wss socket → hello accepted = success.
   Anything less (no route, DNS dead, socket refused) = drop the
   AP, remember it as a dud for a while, resume the slow cycle.
5. The moment a saved network joins, the open AP is dropped.
   Roaming is a raft, never a residence.

## The honest catch: captive portals

Most open SSIDs in the wild (chains, cafes, big retail) sit behind
a captive-portal click-through she cannot complete — association
succeeds, everything after it goes nowhere, and the relay-hello
test correctly calls it a dud. Genuinely open, portal-free APs are
the minority of any scan list (small shops, some guest/municipal
networks). And association + DHCP + TLS takes ~10–20 s per attempt,
so drive-by hits at road speed mostly won't land; parked near the
right shop, they can.

Set expectations accordingly: this is a "sometimes she phones home
from a parking lot" feature, not a roaming data plan. The red
badge will still be her usual traveling face — with occasional
pale-green surprises.

## Hard prerequisite: pin the relay's certificate

Today's firmware opens wss via beginSSL with no CA or fingerprint
pinned — on Marcus's own networks that's an acceptable trade, but
on a stranger's open AP, DNS is attacker-controlled and an
unverified TLS session could be terminated by a fake relay. Her
hello carries her device key; a fake relay that harvests it can
impersonate her to the real one. Before ANY roaming build:

- Pin the relay cert (or its CA) in firmware; hello only ever goes
  to the real relay endpoint.
- With pinning in place, a rogue AP's worst case is a failed hello
  and a dropped AP — which the design already treats as a dud.

## Manners / safety rails

- Tiny footprint on a stranger's network: one TLS session,
  heartbeat-sized traffic. No scanning storms — the slow cycle is
  also good manners.
- Per-AP dud memory (in RAM) so she doesn't hammer the same
  portal-walled AP every cycle.
- While roaming, keep retrying saved networks on schedule; a
  neighbor's AP must never delay coming home to her own Wi-Fi.
- Face: the link badge already tells the story (red → orange →
  pale green). A slow blink on the badge during a scan attempt is
  an optional tell; decide at build time.

## Sequencing

Firmware-side only; pairs naturally with the config partition
(scan cadence and thresholds are exactly the kind of numbers that
shouldn't need a rebuild). Candidate for v3.4, or to ride with
v3.3 if Marcus wants it sooner. Cert pinning lands first or in the
same build — never after. No build ordered.
