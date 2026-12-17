// =====================================================================
//  authorize.h - the authorize primitive (Release 1 pillar #1, v3.4.24)
// ---------------------------------------------------------------------
//  "The PET asks you 'may I?' and you answer with the buttons."
//
//  This is BASE-app plumbing (plugin-system-design.md): the naming
//  ceremony, the battle queue, and the approval-token module all
//  stand on it, so it is not a configurator checkbox. It is still
//  its own header module with hook seams, shaped for the later
//  base/plugin separation. Design: ../../approval-token-design.md;
//  protocol reference: ../../petlink/authorize-primitive.md.
//
//  PROTOCOL (over PetLink, relay forwards, relay never decides):
//    agent -> device  {"type":"approval.request","id":<nonce hex>,
//                      "prompt":<short text>,"class":<action class>,
//                      "timeout_s":<seconds>,"mac":<hex>}
//    device -> agent  {"type":"approval.answer","id":<same nonce>,
//                      "verdict":"approve"|"deny"|"timeout"|"busy",
//                      "mac":<hex>}
//
//  SECURITY MODEL (approval-token-design.md hardening):
//   * A separate approval secret lives in NVS (provisioned over
//     serial with >approval_secret=, never sent over the relay,
//     never echoed). It is NOT the device key and NOT the agent
//     key; leaking either of those leaks nothing about it.
//   * The request id is an unpredictable single-use nonce chosen
//     by the agent. Each id is answered exactly once; a bare
//     button press outside an outstanding request is NOT an
//     approval (main.cpp routes buttons here only while a prompt
//     is up, and the answer is bound to the nonce).
//   * Both directions are HMAC-SHA256 signed with the secret over
//     canonical strings (see canonicalRequest/canonicalAnswer).
//     Signing the REQUEST too (beyond the design doc, which only
//     required the answer) means only the paired agent can even
//     raise a prompt: a leaked agent key alone cannot spam the
//     screen or phish a press. Invalid MAC = silent drop, no
//     prompt, no answer (an attacker learns nothing).
//   * No secret provisioned = fail closed: requests are dropped.
//   * Timeout = deny. Silence never approves. One outstanding
//     request at a time; a second gets a signed "busy" answer so
//     the agent queues instead of overwriting the screen.
//   * The relay can drop/delay (fails safe into timeout) but
//     cannot forge a yes: it has never seen the secret.
//
//  LOCAL SERIAL TEST (v3.4.25): the configurator provisioning
//  ceremony. >approval_test=<nonce> over USB serial raises a
//  clearly-labelled local prompt with NO relay involved; the
//  verdict returns over serial signed over a DISTINCT canonical
//  string (approval.local_test.answer) so a local-test answer
//  can never be replayed as a relay approval.answer, or the
//  reverse. Physical serial access is the gate - anyone who can
//  send this line could already reprovision the secret - and
//  the prompt still needs a human button press. This proves
//  the uploaded secret matches the configurator's in-memory
//  copy before the relay chain exists.
//
//  DISPLAY / PREEMPTION: while a prompt is up this module owns the
//  screen. main.cpp checks Authorize::active() in drawCurrentFace()
//  (mood/postcard draws stand down), routes Left/Right here
//  (Left = deny, Right = approve, per the design's button dots),
//  and preempts the menu before the prompt lands. On answer or
//  timeout the restore hook repaints whatever was underneath -
//  mood layering state is untouched, so prior state resumes
//  cleanly. A battle in progress outranks a prompt: main.cpp
//  answers "busy" instead of preempting the battle script.
// =====================================================================
#pragma once

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <esp_arduino_version.h>
#if ESP_ARDUINO_VERSION_MAJOR >= 4
#include <psa/crypto.h>  // core 4.0: TF-PSA-Crypto MAC API
#else
#include "mbedtls/md.h"  // core 3.x: classic HMAC
#endif

namespace Authorize {

// Bounds: a 128-px screen honestly shows a short prompt; the detail
// of what is being approved lives agent-side (design open question,
// resolved for v1: icon/class + short prompt on device).
const size_t MAX_ID_LEN = 64;
const size_t MAX_PROMPT_LEN = 96;
const size_t MAX_CLASS_LEN = 24;
const unsigned long MIN_TIMEOUT_S = 5;
const unsigned long MAX_TIMEOUT_S = 300;
const unsigned long DEFAULT_TIMEOUT_S = 60;

// Hooks into main.cpp / petlink.h (registered in setup()).
typedef void (*RestoreHook)();  // repaint the normal display
typedef void (*ChirpHook)();    // attention chirp (buzzer jingle)
typedef const char* (*SecretProvider)();  // NVS approval secret or ""
typedef void (*AnswerSender)(const char* id, const char* verdict,
                             const char* macHex);
RestoreHook g_restore = nullptr;
ChirpHook g_chirp = nullptr;
SecretProvider g_secret = nullptr;
AnswerSender g_sendAnswer = nullptr;
TFT_eSPI* g_tft = nullptr;

// Outstanding request state. Exactly one at a time, by design.
bool g_active = false;
bool g_localTest = false;  // outstanding prompt is a serial test
char g_id[MAX_ID_LEN + 1] = "";
char g_prompt[MAX_PROMPT_LEN + 1] = "";
char g_class[MAX_CLASS_LEN + 1] = "";
unsigned long g_deadlineAt = 0;
unsigned long g_timeoutMs = 0;
int g_lastShownSecs = -1;

inline void init(TFT_eSPI& tft, RestoreHook restore, ChirpHook chirp,
                 SecretProvider secret, AnswerSender sendAnswer) {
  g_tft = &tft;
  g_restore = restore;
  g_chirp = chirp;
  g_secret = secret;
  g_sendAnswer = sendAnswer;
}

inline bool active() { return g_active; }
inline bool secretProvisioned() {
  return g_secret && g_secret() && g_secret()[0] != '\0';
}

// ---- HMAC-SHA256 ------------------------------------------------------
// Canonical strings are part of the wire protocol; the agent tool
// (petlink_agent.py) builds byte-identical strings. Newline
// separators + a direction tag stop a request MAC being replayed
// as an answer MAC or fields being smuggled across boundaries.
inline bool hmacSha256Hex(const char* secret, const String& msg,
                          char outHex[65]) {
  uint8_t mac[32];
#if ESP_ARDUINO_VERSION_MAJOR >= 4
  psa_crypto_init();
  psa_key_attributes_t attrs = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attrs, PSA_KEY_TYPE_HMAC);
  psa_set_key_usage_flags(&attrs, PSA_KEY_USAGE_SIGN_MESSAGE);
  psa_set_key_algorithm(&attrs, PSA_ALG_HMAC(PSA_ALG_SHA_256));
  psa_key_id_t keyId = PSA_KEY_ID_NULL;
  psa_status_t st = psa_import_key(&attrs, (const uint8_t*)secret,
                                   strlen(secret), &keyId);
  if (st != PSA_SUCCESS) return false;
  size_t macLen = 0;
  st = psa_mac_compute(keyId, PSA_ALG_HMAC(PSA_ALG_SHA_256),
                       (const uint8_t*)msg.c_str(), msg.length(), mac,
                       sizeof(mac), &macLen);
  psa_destroy_key(keyId);
  if (st != PSA_SUCCESS || macLen != sizeof(mac)) return false;
#else
  const mbedtls_md_info_t* info =
      mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (!info) return false;
  if (mbedtls_md_hmac(info, (const uint8_t*)secret, strlen(secret),
                      (const uint8_t*)msg.c_str(), msg.length(),
                      mac) != 0)
    return false;
#endif
  for (int i = 0; i < 32; i++) snprintf(outHex + 2 * i, 3, "%02x", mac[i]);
  outHex[64] = '\0';
  return true;
}

// Constant-time compare so MAC checking leaks no prefix timing.
inline bool macEquals(const char* a, const char* b) {
  if (!a || !b) return false;
  size_t la = strlen(a), lb = strlen(b);
  uint8_t diff = (la == lb) ? 0 : 1;
  size_t n = la < lb ? la : lb;
  for (size_t i = 0; i < n; i++) {
    char ca = a[i], cb = b[i];
    if (ca >= 'A' && ca <= 'F') ca += 32;  // hex case-insensitive
    if (cb >= 'A' && cb <= 'F') cb += 32;
    diff |= (uint8_t)(ca ^ cb);
  }
  return diff == 0;
}

inline String canonicalRequest(const char* id, const char* prompt,
                               const char* cls, unsigned long timeoutS) {
  String s = "approval.request\n";
  s += id; s += "\n"; s += prompt; s += "\n"; s += cls; s += "\n";
  s += String(timeoutS);
  return s;
}

inline String canonicalAnswer(const char* id, const char* verdict) {
  String s = "approval.answer\n";
  s += id; s += "\n"; s += verdict;
  return s;
}

// Local serial test answers sign a different direction tag:
// domain separation between the provisioning ceremony and the
// real relay path (see header note).
inline String canonicalLocalTestAnswer(const char* id,
                                       const char* verdict) {
  String s = "approval.local_test.answer\n";
  s += id; s += "\n"; s += verdict;
  return s;
}

// Verify an incoming request MAC against the provisioned secret.
inline bool verifyRequest(const char* id, const char* prompt,
                          const char* cls, unsigned long timeoutS,
                          const char* macHex) {
  if (!secretProvisioned() || !macHex) return false;
  char expect[65];
  if (!hmacSha256Hex(g_secret(),
                     canonicalRequest(id, prompt, cls, timeoutS), expect))
    return false;
  return macEquals(expect, macHex);
}

// Send a signed answer for id/verdict through the PetLink hook.
inline void sendSignedAnswer(const char* id, const char* verdict) {
  char mac[65] = "";
  if (secretProvisioned())
    hmacSha256Hex(g_secret(), canonicalAnswer(id, verdict), mac);
  if (g_sendAnswer) g_sendAnswer(id, verdict, mac);
}

// Local test verdict over serial, signed with the approval
// secret. The configurator verifies this MAC against its
// in-memory key: a match proves the device holds the same
// secret that was just uploaded. Format is a stable parse
// target for the configurator - keep field order/spelling.
inline void sendLocalTestAnswer(const char* id, const char* verdict) {
  char mac[65] = "";
  if (secretProvisioned())
    hmacSha256Hex(g_secret(), canonicalLocalTestAnswer(id, verdict),
                  mac);
  Serial.printf("[authorize-test] answer id=%s verdict=%s mac=%s\n",
                id, verdict, mac);
}

// Signed local-test error (busy): same canonical string, the
// reason rides in the verdict slot so it is covered by the MAC.
inline void sendLocalTestError(const char* id, const char* reason) {
  char mac[65] = "";
  if (secretProvisioned())
    hmacSha256Hex(g_secret(), canonicalLocalTestAnswer(id, reason),
                  mac);
  Serial.printf("[authorize-test] error id=%s reason=%s mac=%s\n",
                id, reason, mac);
}

// ---- prompt UI ----------------------------------------------------------
// Dark panel in the menu's visual language: big "?", class line,
// wrapped prompt, countdown bar, and the button hints as the
// design's dots made literal - Left/red/NO, Right/green/YES.
inline void drawPrompt() {
  if (!g_tft) return;
  TFT_eSPI& t = *g_tft;
  const uint16_t bg = t.color565(18, 18, 22);
  t.fillScreen(bg);
  t.setTextDatum(MC_DATUM);
  t.setTextColor(t.color565(255, 190, 60), bg);
  t.drawString("?", 64, 22, 4);
  t.setTextColor(t.color565(140, 200, 255), bg);
  t.drawString(g_class[0] ? g_class : "approval", 64, 44, 2);
  // Word-wrap the prompt at font 2 (~21 chars/line on 128 px),
  // at most 3 lines; longer prompts were truncated on intake.
  t.setTextColor(TFT_WHITE, bg);
  String rest = g_prompt;
  int y = 62;
  for (int line = 0; line < 3 && rest.length(); line++) {
    String chunk = rest;
    if (rest.length() > 21 && line < 2) {
      int cut = rest.lastIndexOf(' ', 21);
      if (cut < 8) cut = 21;
      chunk = rest.substring(0, cut);
      rest = rest.substring(cut);
      rest.trim();
    } else {
      rest = "";
    }
    t.drawString(chunk, 64, y, 2);
    y += 16;
  }
  // Countdown bar: full width draining to the deadline.
  unsigned long now = millis();
  long leftMs = (long)(g_deadlineAt - now);
  if (leftMs < 0) leftMs = 0;
  int barW = g_timeoutMs ? (int)(112UL * (unsigned long)leftMs / g_timeoutMs)
                         : 0;
  t.fillRect(8, 104, 112, 5, t.color565(50, 50, 58));
  t.fillRect(8, 104, barW, 5, t.color565(255, 190, 60));
  // Button hints above the physical buttons.
  t.setTextColor(t.color565(255, 90, 80), bg);
  t.drawString("< NO", 24, 120, 2);
  t.setTextColor(t.color565(90, 230, 120), bg);
  t.drawString("YES >", 104, 120, 2);
}

// ---- lifecycle ------------------------------------------------------------
// Raise a prompt. Caller (main.cpp glue) has already verified the
// MAC and checked preemption policy (menu/battle). Returns false
// if a prompt is already up - caller answers "busy".
inline bool beginInternal(const char* id, const char* prompt,
                          const char* cls, unsigned long timeoutS,
                          bool localTest) {
  if (g_active) return false;
  if (timeoutS < MIN_TIMEOUT_S) timeoutS = MIN_TIMEOUT_S;
  if (timeoutS > MAX_TIMEOUT_S) timeoutS = MAX_TIMEOUT_S;
  strncpy(g_id, id, MAX_ID_LEN); g_id[MAX_ID_LEN] = '\0';
  strncpy(g_prompt, prompt, MAX_PROMPT_LEN); g_prompt[MAX_PROMPT_LEN] = '\0';
  strncpy(g_class, cls, MAX_CLASS_LEN); g_class[MAX_CLASS_LEN] = '\0';
  g_timeoutMs = timeoutS * 1000UL;
  g_deadlineAt = millis() + g_timeoutMs;
  g_lastShownSecs = -1;
  g_localTest = localTest;
  g_active = true;
  Serial.printf("[authorize] prompt up id=%s class=%s timeout=%lus: %s\n",
                g_id, g_class, timeoutS, g_prompt);
  drawPrompt();
  if (g_chirp) g_chirp();
  return true;
}

inline bool begin(const char* id, const char* prompt, const char* cls,
                  unsigned long timeoutS) {
  return beginInternal(id, prompt, cls, timeoutS, false);
}

// Raise the local serial test prompt. Caller (main.cpp glue) has
// checked secret/battle policy. The prompt text says what it is:
// this is the user's introduction to the authorize gesture, and
// it must never be mistaken for a real agent request.
inline bool beginLocalTest(const char* id, unsigned long timeoutS) {
  if (!beginInternal(id, "Test - confirm on device", "local test",
                     timeoutS, true))
    return false;
  Serial.printf("[authorize-test] prompt id=%s\n", g_id);
  return true;
}

inline bool localTestActive() { return g_active && g_localTest; }

// Answer the outstanding request exactly once, then restore the
// display that was underneath. Verdicts: approve / deny / timeout.
inline void finish(const char* verdict) {
  if (!g_active) return;
  g_active = false;
  Serial.printf("[authorize] answer id=%s verdict=%s\n", g_id, verdict);
  if (g_localTest)
    sendLocalTestAnswer(g_id, verdict);  // serial, never the relay
  else
    sendSignedAnswer(g_id, verdict);
  g_localTest = false;
  g_id[0] = g_prompt[0] = g_class[0] = '\0';
  if (g_restore) g_restore();
}

// Button routing from main.cpp while a prompt is up. Left denies,
// Right approves (design: deny left, approve right). OK is a
// deliberate no-op - one gesture, one meaning, no accidental yes.
inline void onButton(bool left, bool right) {
  if (!g_active) return;
  if (left) finish("deny");
  else if (right) finish("approve");
}

// Configurator popup Cancel: dismiss a local test prompt by
// nonce. Only the local test can be cancelled this way - a real
// relay request is answered by button or timeout, never by a
// serial line. Returns false if no matching test is up.
inline bool cancelLocalTest(const char* id) {
  if (!localTestActive() || strcmp(g_id, id) != 0) return false;
  finish("cancel");
  return true;
}

// Drive the countdown + timeout=deny from main loop().
inline void loop() {
  if (!g_active) return;
  long leftMs = (long)(g_deadlineAt - millis());
  if (leftMs <= 0) {
    finish("timeout");  // silence never approves
    return;
  }
  int secs = (int)((leftMs + 999) / 1000);
  if (secs != g_lastShownSecs) {
    g_lastShownSecs = secs;
    drawPrompt();  // refresh countdown bar once a second
  }
}

}  // namespace Authorize
