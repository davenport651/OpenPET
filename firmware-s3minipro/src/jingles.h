// =====================================================================
//  jingles.h - Sera's RTTTL jingles, straight from the mood chart
// ---------------------------------------------------------------------
//  IMPORTANT HARDWARE NOTE: the LOLIN S3 Mini Pro has NO buzzer and
//  no speaker, so v1 ships SILENT on purpose (see mood-chart.md -
//  "a quiet device is a polite device" - for now, a silent one too).
//
//  The RTTTL strings below are the real chart data, and playJingle()
//  is a real RTTTL player - but it only makes noise when the firmware
//  is built with a buzzer defined. To enable sound later:
//    1. wire a piezo buzzer to a free GPIO (say GPIO13),
//    2. add  -DBUZZER_PIN=13  to build_flags in platformio.ini,
//    3. rebuild. No code changes needed.
//  Without BUZZER_PIN, playJingle() just logs the tune to Serial so
//  you can watch the mood engine "sing" in the monitor.
// =====================================================================
#pragma once

#include <Arduino.h>

// --- The chart's jingles, verbatim from mood-chart.md ---------------
namespace Jingles {
inline bool muted = false;  // Settings > Mute toggle (v3.4.14; persisted in NVS by settings.h since v3.4.29)
static const char GREETING[]     = "Greeting:d=8,o=5,b=140:c,e,g,4c6";
static const char DONE[]         = "Done:d=8,o=5,b=150:g,4c6";
static const char EXCITED[]      = "Excited:d=16,o=5,b=160:c,e,g,c6,8g,4c6";
static const char SMUG[]         = "Smug:d=8,o=5,b=140:g,e,a,g,e";
static const char ALERT[]        = "Alert:d=8,o=5,b=120:e,p,e";
static const char DISAPPOINTED[] = "Disappointed:d=4,o=4,b=90:a#,a,g#,2g";
static const char LULLABY[]      = "Lullaby:d=4,o=5,b=80:e,d,2c";
// Dead mood entry (Marcus Dec 12): two long low descending tones,
// "bumm bumm", played once on entering dead. Revival chirp: quick
// rising gasp. Both honor Mute via playJingle like every jingle.
static const char DEAD[]         = "Dead:d=2,o=3,b=60:g,2e";
static const char REVIVE[]       = "Revive:d=16,o=5,b=180:c,e,g,4c6";
}  // namespace Jingles

#ifdef BUZZER_PIN
// =====================================================================
//  Minimal RTTTL player (compiled only when a buzzer exists).
//  Parses "Name:d=8,o=5,b=140:notes..." - durations, sharps, dots,
//  per-note octaves and rests ('p') are all supported.
// =====================================================================
static float _rtttlNoteFreq(char note, bool sharp, int octave) {
  int semitone;  // semitones above C within the octave
  switch (note) {
    case 'c': semitone = 0; break;
    case 'd': semitone = 2; break;
    case 'e': semitone = 4; break;
    case 'f': semitone = 5; break;
    case 'g': semitone = 7; break;
    case 'a': semitone = 9; break;
    case 'b': semitone = 11; break;
    default:  return 0.0f;
  }
  if (sharp) semitone++;
  int midi = (octave + 1) * 12 + semitone;
  return 440.0f * powf(2.0f, (midi - 69) / 12.0f);
}

// Non-blocking player (v3.4.18, Marcus): tone() itself is async
// (LEDC hardware), the delay()s were the blocker - a mood jingle
// froze loop() for up to ~2.7 s (Disappointed), stalling buttons,
// PetLink and the IMU. Now playJingle() pre-parses the tune into
// a small note queue and returns immediately; jingleUpdate(),
// called every loop(), advances it. A new jingle/tone preempts
// whatever is playing.
struct _QueuedNote { unsigned freq; unsigned ms; };
static _QueuedNote _queue[24];
static int _queueLen = 0;
static int _queuePos = 0;
static unsigned long _noteEndsAt = 0;

inline void jingleUpdate() {
  if (_queuePos >= _queueLen) return;
  unsigned long now = millis();
  if ((long)(now - _noteEndsAt) < 0) return;
  if (_queuePos >= _queueLen) { noTone(BUZZER_PIN); return; }
  _QueuedNote n = _queue[_queuePos++];
  if (n.freq) tone(BUZZER_PIN, n.freq, (unsigned)(n.ms * 0.9));
  else noTone(BUZZER_PIN);
  _noteEndsAt = now + n.ms;
  if (_queuePos >= _queueLen) {
    // Last note is sounding via tone()'s own duration; nothing
    // left to schedule. _noteEndsAt guards re-entry until it ends,
    // then the early return above leaves the pin to tone().
  }
}

inline void playJingle(const char* rtttl) {
  if (Jingles::muted || !rtttl || !rtttl[0]) return;
  const char* settings = strchr(rtttl, ':');
  const char* notes = settings ? strchr(settings + 1, ':') : nullptr;
  if (!settings || !notes) return;
  Serial.printf("[jingle] %.*s\n", (int)(settings - rtttl), rtttl);

  // v3.4.28: RTTTL can now arrive over PetLink (postcard jingle),
  // so treat it as untrusted input. Every number is clamped before
  // it reaches a division or the note queue: b=0 / d=0 / a "0c" note
  // used to be a divide-by-zero, and a negative or huge bpm made
  // note lengths wrap to ~forever and wedge the queue.
  int defDuration = 4, defOctave = 6, bpm = 120;
  for (const char* p = settings + 1; p < notes; p++) {
    char k = (*p >= 'A' && *p <= 'Z') ? *p + 32 : *p;
    if (k == 'd' && *(p + 1) == '=') defDuration = atoi(p + 2);
    if (k == 'o' && *(p + 1) == '=') defOctave = atoi(p + 2);
    if (k == 'b' && *(p + 1) == '=') bpm = atoi(p + 2);
  }
  if (defDuration < 1) defDuration = 1;
  if (defDuration > 64) defDuration = 64;
  if (defOctave < 2) defOctave = 2;
  if (defOctave > 8) defOctave = 8;
  if (bpm < 30) bpm = 30;
  if (bpm > 400) bpm = 400;
  const long wholeNoteMs = (60000L / bpm) * 4;

  _queueLen = 0;
  const char* p = notes + 1;
  while (*p && _queueLen < 24) {
    int duration = defDuration;
    if (isdigit((uint8_t)*p)) {
      duration = atoi(p);
      while (isdigit((uint8_t)*p)) p++;
      if (duration < 1) duration = 1;
      if (duration > 64) duration = 64;
    }
    char note = *p ? *p++ : 'p';
    if (note >= 'A' && note <= 'Z') note += 32;  // RTTTL is lowercase
    bool sharp = false;
    if (*p == '#') { sharp = true; p++; }
    int octave = defOctave;
    if (isdigit((uint8_t)*p)) octave = *p++ - '0';
    if (octave < 2) octave = 2;
    if (octave > 8) octave = 8;
    bool dotted = false;
    if (*p == '.') { dotted = true; p++; }
    long noteMs = wholeNoteMs / duration;
    if (dotted) noteMs += noteMs / 2;
    if (noteMs < 20) noteMs = 20;
    if (noteMs > 3000) noteMs = 3000;
    unsigned freq = 0;
    if (note != 'p') {
      float f = _rtttlNoteFreq(note, sharp, octave);
      if (f > 0) freq = (unsigned)f;
    }
    _queue[_queueLen++] = {freq, (unsigned)noteMs};
    if (*p == ',') p++;
  }
  _queuePos = 0;
  _noteEndsAt = 0;  // first note starts on next jingleUpdate()
}

inline void playTone(unsigned freq, unsigned ms) {
  if (Jingles::muted) return;
  _queue[0] = {freq, ms};
  _queueLen = 1;
  _queuePos = 0;
  _noteEndsAt = 0;
}

#else  // no buzzer on this board (yet) - log instead of playing
inline void playTone(unsigned, unsigned) {}
inline void jingleUpdate() {}
inline void playJingle(const char* rtttl) {
  if (!rtttl || !rtttl[0]) return;
  const char* colon = strchr(rtttl, ':');
  Serial.printf("[silent] jingle would play: %.*s\n",
                colon ? (int)(colon - rtttl) : (int)strlen(rtttl), rtttl);
}
#endif
