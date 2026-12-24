# Authorize primitive — protocol reference (v3.4.24; local test v3.4.25)

Release 1 pillar #1. The PET asks "may I?", a human answers with
the buttons, and the answer is unforgeable. Base-app plumbing:
the naming ceremony, battle queue, and approval-token module all
stand on this. Design rationale: `../approval-token-design.md`.
Firmware: `../firmware-s3minipro/src/authorize.h` (state, crypto,
prompt UI) + glue in `main.cpp` (preemption policy) + transport in
`petlink.h`. Agent tool: `petlink_agent.py approve`.

**Proven on hardware** (last verified 2026-12-23, firmware
v3.4.30): local serial test; relay YES and NO with HMAC-verified
answers (2026-12-21); and a YES pressed on a foreign network away
from home, verified through the relay (2026-12-22). Timeout denies
and invalid-MAC requests are dropped, as specified below.

## Messages (PetLink JSON, relay forwards, relay never decides)

Agent → device:

```json
{"type":"approval.request","id":"<nonce hex>","prompt":"Run the build?",
 "class":"shell","timeout_s":60,"mac":"<hex hmac-sha256>"}
```

Device → agent:

```json
{"type":"approval.answer","id":"<same nonce>",
 "verdict":"approve|deny|timeout|busy","mac":"<hex hmac-sha256>"}
```

- `id` is an unpredictable, single-use nonce chosen by the agent.
  Each id is answered exactly once. A bare button press outside an
  outstanding request is not an approval.
- `prompt` ≤ 96 chars (detail lives agent-side; the screen shows
  class + short prompt). `class` ≤ 24 chars (shell/send/spend/…).
- `timeout_s` is clamped device-side to 5–300. **Timeout = deny.**
- One outstanding request at a time. A second request — or one
  arriving mid-battle — gets a signed `busy` answer; queue
  agent-side. The menu is preempted; mood/postcard state
  underneath is untouched and resumes after the answer.
- Left button denies, Right approves, OK is a deliberate no-op.
- Requests are live-only at the relay (never ride the pending
  slot). Offline device → relay sends an **unsigned**
  `verdict:"offline"` notice; agents must treat any unsigned or
  bad-MAC answer as no answer at all.

## HMAC hardening

A separate **approval secret** — not the device key, not the agent
key — is provisioned on the device over serial
(`>approval_secret=<secret>`, stored in NVS, never echoed, never
sent over the relay; empty value clears it) and held agent-side in
`PETLINK_APPROVAL_SECRET` or a 0600 `--secret-file`. No secret
provisioned = fail closed: requests are silently dropped.

Both directions are HMAC-SHA256 over canonical strings (the
request signing goes beyond the original design doc, which only
required the answer — it means a leaked agent key alone cannot
even raise a prompt or phish a press):

```
request: "approval.request\n<id>\n<prompt>\n<class>\n<timeout_s>"
answer:  "approval.answer\n<id>\n<verdict>"
```

Invalid request MAC = silent drop (no prompt, no answer). The
agent verifies the answer MAC before honoring any verdict; a
forged answer fails verification and the request expires into
deny. The relay has never seen the secret: it can drop or delay
(fails safe) but cannot manufacture a yes.

## Local serial test (v3.4.25, configurator ceremony)

The provisioning introduction to the authorize gesture — no
relay required. The configurator's Security tab runs this
automatically after an approval-secret upload (generate →
upload with confirmation → test), and can re-run it from the
Test section:

```
configurator -> device (serial):  >approval_test=<nonce hex>
device -> configurator (serial):  [authorize-test] prompt id=<nonce>
   ... PET shows "local test / Test - confirm on device";
       Right = approve, Left = deny, 60 s timeout = timeout ...
device -> configurator (serial):
   [authorize-test] answer id=<nonce> verdict=approve|deny|timeout|cancel mac=<hex>
configurator -> device (serial):  >approval_test_cancel=<nonce>
   (popup Cancel; signed verdict=cancel answer, as above)
errors: [authorize-test] error id=<nonce> reason=busy mac=<hex>
        [authorize-test] error id=<nonce> reason=no-secret
        [authorize-test] error reason=bad-nonce
```

The verdict MAC is HMAC-SHA256 over a **domain-separated**
canonical string, so a local-test answer can never be replayed
as a relay `approval.answer` or the reverse:

```
local test: "approval.local_test.answer\n<id>\n<verdict>"
```

Verifying it against the in-memory key proves the device holds
the secret just uploaded (challenge-response, not just a button
press). Physical serial access is the gate — that access could
reprovision the secret anyway — the prompt is clearly labelled
a local test, a battle outranks it (`busy`), and only a human
press approves. Firmware older than v3.4.25 answers
"unknown provisioning command"; the configurator reports that
the local test needs v3.4.25+ (the secret upload still landed).

## Test it (relay path)

```sh
# 1. Generate a secret, provision the device over serial, export it:
python3 -c "import secrets; print(secrets.token_hex(32))"
#    serial:  >approval_secret=<that value>
export PETLINK_APPROVAL_SECRET='<that value>'

# 2. Raise a prompt (Right = approve, Left = deny, wait = timeout).
#    --key-file is a global flag (before the subcommand);
#    --secret-file belongs to approve (or export the env var):
python3 petlink_agent.py --key-file ~/.config/petlink/agent.key \
    approve "Run the build?" --class shell --timeout 60 \
    --secret-file ~/.config/petlink/approval.secret
echo $?   # 0 approve, 3 deny, 4 timeout/no-answer, 5 busy/offline

# 3. Forgery check: device must silently drop this (no prompt):
python3 petlink_agent.py --key-file ~/.config/petlink/agent.key \
    approve "Forged?" --bad-mac --timeout 10 \
    --secret-file ~/.config/petlink/approval.secret
```

## Open decisions (not blocking v1)

- Icon/glyph frames per action class (v1: "?" + class text).
- Long-press friction for the riskiest class (v1: single press).
- Local cancel gesture distinct from deny (v1: none; timeout and
  deny both fail safe, verdicts distinguish them agent-side).
- ~~Configurator provisioning UI for the secret~~ — built
  2026-12-17: the configurator's Security tab generates/uploads
  the approval secret and relay device/agent keys (separate
  Generate/Upload buttons, memory-only, overwrite warnings,
  test prompt). See `../configurator-design.md`. Extended
  same day: upload auto-runs the local serial test above.
