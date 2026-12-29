// =====================================================================
//  themepack.h - SRPK theme packs: storage, validation, rendering,
//  and the serial upload receiver (Sera-vice v2)
// ---------------------------------------------------------------------
//  A theme pack is a single binary file holding one 128x128 RGB565
//  portrait per mood. Packs live in the dedicated "themepack" flash
//  partition (see partitions.csv: 1 MB at offset 0x200000), wholly
//  separate from the firmware and from NVS. Updating one never
//  touches the other.
//
//  If no valid pack is found at boot, the firmware quietly uses its
//  built-in TFT-primitive faces (faces.h) - the pack is a skin,
//  never a single point of failure.
//
// ---------------------------------------------------------------------
//  SRPK FORMAT v1 (all integers little-endian)
// ---------------------------------------------------------------------
//    offset  size  field
//    0       4     magic "SRPK"
//    4       2     format version (= 1)
//    6       2     header size in bytes (= 64 + 4 * frameCount)
//    8       4     total pack size in bytes (header + payload)
//    12      4     CRC32 of the payload (zlib crc32: polynomial
//                  0xEDB88320, init 0xFFFFFFFF, final XOR 0xFFFFFFFF,
//                  i.e. exactly Python's zlib.crc32 / binascii.crc32)
//    16      1     frame count (a full mood pack has 8; extras and
//                  postcard slots may follow - 32 max)
//    17      1     pixel format (1 = RGB565, one uint16 per pixel,
//                  value (R>>3)<<11 | (G>>2)<<5 | B>>3, stored HIGH
//                  byte first: pushImage() consumes the buffer
//                  big-endian on this stack, so low-byte-first packs
//                  display byte-swapped - verified on hardware
//                  2026-11-06; the fix lives in build_pack.py)
//    18      2     frame width  (128)
//    20      2     frame height (128)
//    22      26    pack name, NUL-padded ASCII ("chibi-sera")
//    48      1     postcard slot count (0 or 2; v3.3+)
//    49      1     first postcard frame index (slots are the LAST
//                  frames of the pack)
//    50      14    reserved, zero
//    64      4*N   frame offset table: N uint32 offsets from the
//                  start of the pack to each frame's data
//    headerSize..  payload: N frames back to back, each
//                  width*height*2 bytes (32768 for 128x128),
//                  row-major, top row first, in Mood enum order
//                  (Content, Happy, Thinking, Excited, Smug,
//                  Worried, Grumpy, Sleepy - see faces.h).
//
//  Standard extras layout (v3.3, extended v3.5.2), frames after
//  the 8 moods:
//    8 battle_ready, 9 battle_attack, 10 battle_damage,
//    11 battle_win, 12 battle_lose, 13 walk_1, 14 walk_2,
//    15 dead, 16 working, then the postcard slots (indices from
//    header bytes 48/49). Dead/working presence is positional:
//    a pack has them iff its NON-postcard frame count reaches
//    past them (older packs end extras at walk_2, so their frame
//    15 is a postcard slot, never mistaken for dead).
//
//  POSTCARD SLOTS (v3.3): the last frames of a pack may be reserved
//  writable slots the agent pushes one-off pictures into over
//  PetLink. Their contents change after the pack is built, so the
//  payload CRC32 treats the slot regions as ZERO - the builder
//  writes zeros there and every CRC check below zeroes them again
//  before summing, so a pushed postcard never invalidates the pack.
//  Writing a slot erases + rewrites just that frame's 32 KB span.
//  Worked example (the "chibi-sera" pack): headerSize = 96,
//  payload = 8 * 32768 = 262144 bytes, totalSize = 262240 bytes.
//
// ---------------------------------------------------------------------
//  UPLOAD (serial, sender-agnostic)
// ---------------------------------------------------------------------
//  The serial reader watches the raw byte stream for the "SRPK"
//  magic; every other byte goes to the normal command handler (the
//  matcher holds a partial magic prefix back and replays it as
//  commands if the match breaks, so single-letter commands are
//  unaffected). Once the magic is seen, the announced pack is staged
//  in PSRAM and CRC-verified BEFORE the partition is erased - a
//  truncated or corrupt transfer leaves the old pack (or built-in
//  faces) completely untouched. On success it prints
//  "PACK OK <name>", on any failure "PACK FAIL <reason>".
//  Because the sender never has to handshake, this works with:
//      stty -F /dev/ttyACM0 115200 raw -echo
//      cat chibi-sera.pack.bin > /dev/ttyACM0
//  A gap of more than PACK_RX_IDLE_TIMEOUT_MS with no bytes aborts
//  the transfer (PACK FAIL timeout). Writing the verified pack to
//  flash takes a couple of seconds; she pauses, then shows the new
//  face for the current mood.
// =====================================================================
#pragma once

#include <Arduino.h>
#include <TFT_eSPI.h>
#include "esp_partition.h"
#include "faces.h"  // for the Mood enum + MOOD_COUNT

namespace ThemePack {

const uint16_t FORMAT_VERSION = 1;
const uint8_t PIXEL_FORMAT_RGB565 = 1;
const int FRAME_W = 128;
const int FRAME_H = 128;
const size_t FRAME_BYTES = FRAME_W * FRAME_H * 2;  // 32768
const size_t BASE_HEADER = 64;                     // bytes before the offset table
const uint32_t RX_IDLE_TIMEOUT_MS = 5000;
const int MAX_FRAMES = 32;

// Standard extras layout (v3.3): frame indices after the 8 moods.
const uint8_t EXTRA_BATTLE_READY = 8;
const uint8_t EXTRA_BATTLE_ATTACK = 9;
const uint8_t EXTRA_BATTLE_DAMAGE = 10;
const uint8_t EXTRA_BATTLE_WIN = 11;
const uint8_t EXTRA_BATTLE_LOSE = 12;
const uint8_t EXTRA_WALK_0 = 13;
const uint8_t EXTRA_WALK_1 = 14;
const uint8_t EXTRA_DEAD = 15;     // v3.5.2 dead mood (device-local)
const uint8_t EXTRA_WORKING = 16;  // v3.5.2 working mood art

// ---- CRC32 (zlib semantics; chainable: pass the previous return) ---
inline uint32_t crc32(const uint8_t* data, size_t len, uint32_t crc = 0) {
  uint32_t c = crc ^ 0xFFFFFFFFu;
  for (size_t i = 0; i < len; i++) {
    c ^= data[i];
    for (int k = 0; k < 8; k++) c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
  }
  return c ^ 0xFFFFFFFFu;
}

// ---- little-endian field readers ------------------------------------
inline uint16_t rd16(const uint8_t* p) { return p[0] | (p[1] << 8); }
inline uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

// ---- state ------------------------------------------------------------
const esp_partition_t* g_part = nullptr;
bool g_active = false;
char g_name[27] = "";
uint8_t g_frameCount = 0;
uint32_t g_offsets[MAX_FRAMES] = {0};
uint8_t g_postcardCount = 0;   // reserved writable slots (0 or 2)
uint8_t g_postcardFirst = 0;   // frame index of slot 0
uint16_t* g_frameBuf = nullptr;  // one frame, staged in PSRAM

// Validate header fields (pointed to by h, at least BASE_HEADER bytes
// available in the source). Fills frameCountOut/headerSizeOut/
// totalSizeOut/nameOut/pcCountOut/pcFirstOut. Does NOT check the
// payload CRC.
inline bool parseHeader(const uint8_t* h, uint8_t& frameCountOut,
                        uint16_t& headerSizeOut, uint32_t& totalSizeOut,
                        char* nameOut, uint8_t& pcCountOut,
                        uint8_t& pcFirstOut) {
  if (memcmp(h, "SRPK", 4) != 0) return false;
  if (rd16(h + 4) != FORMAT_VERSION) return false;
  uint8_t frames = h[16];
  if (frames < MOOD_COUNT || frames > MAX_FRAMES) return false;
  if (h[17] != PIXEL_FORMAT_RGB565) return false;
  if (rd16(h + 18) != FRAME_W || rd16(h + 20) != FRAME_H) return false;
  uint16_t hsize = rd16(h + 6);
  if (hsize != BASE_HEADER + 4 * frames) return false;
  uint32_t total = rd32(h + 8);
  if (total != hsize + (uint32_t)frames * FRAME_BYTES) return false;
  uint8_t pcCount = h[48];
  uint8_t pcFirst = h[49];
  if (pcCount != 0 && pcCount != 2) return false;
  if (pcCount > 0 && pcFirst + pcCount != frames) return false;
  frameCountOut = frames;
  headerSizeOut = hsize;
  totalSizeOut = total;
  pcCountOut = pcCount;
  pcFirstOut = pcFirst;
  if (nameOut) {
    memcpy(nameOut, h + 22, 26);
    nameOut[26] = '\0';
  }
  return true;
}

// CRC32 of a payload image held in memory (the serial receiver's
// staging buffer), with the postcard slot regions summed as zeros.
inline uint32_t payloadCrc(const uint8_t* payload, uint8_t frames,
                           uint8_t pcFirst, uint8_t pcCount) {
  size_t total = (size_t)frames * FRAME_BYTES;
  if (pcCount == 0) return crc32(payload, total);
  size_t slotStart = (size_t)pcFirst * FRAME_BYTES;
  size_t slotBytes = (size_t)pcCount * FRAME_BYTES;
  static const uint8_t zeros[4096] = {0};
  uint32_t crc = crc32(payload, slotStart);
  for (size_t n = 0; n < slotBytes; n += sizeof(zeros)) {
    size_t k = slotBytes - n;
    if (k > sizeof(zeros)) k = sizeof(zeros);
    crc = crc32(zeros, k, crc);
  }
  return crc32(payload + slotStart + slotBytes,
               total - slotStart - slotBytes, crc);
}

// Read the pack currently in the partition and validate it fully
// (header + payload CRC). On success the pack becomes active.
inline bool loadFromPartition() {
  g_active = false;
  if (!g_part) return false;
  uint8_t hdr[BASE_HEADER + 4 * MAX_FRAMES];
  if (esp_partition_read(g_part, 0, hdr, sizeof(hdr)) != ESP_OK) return false;
  uint8_t frames;
  uint16_t hsize;
  uint32_t total;
  char name[27];
  uint8_t pcCount, pcFirst;
  if (!parseHeader(hdr, frames, hsize, total, name, pcCount, pcFirst))
    return false;
  if (total > g_part->size) return false;
  // CRC the payload, streaming from flash in 4 KB chunks, with the
  // postcard slot regions summed as zeros (their contents are
  // runtime data, not pack data - see the format note).
  uint32_t slotStart = pcCount ? hsize + (uint32_t)pcFirst * FRAME_BYTES : 0;
  uint32_t slotEnd = pcCount ? slotStart + (uint32_t)pcCount * FRAME_BYTES : 0;
  uint32_t crc = 0;
  // Static, NOT stack: v3.5.3 pack-push crash (Dec 29) - this 4 KB
  // buffer on loopTask's 8 KB stack, under the WebSockets callback
  // chain, tripped the stack canary during verify-after-write.
  static uint8_t chunk[4096];
  uint32_t off = hsize;
  while (off < total) {
    size_t n = total - off;
    if (n > sizeof(chunk)) n = sizeof(chunk);
    if (esp_partition_read(g_part, off, chunk, n) != ESP_OK) return false;
    if (pcCount && off + n > slotStart && off < slotEnd) {
      uint32_t z0 = off < slotStart ? slotStart - off : 0;
      uint32_t z1 = off + (uint32_t)n > slotEnd ? slotEnd - off : (uint32_t)n;
      memset(chunk + z0, 0, z1 - z0);
    }
    crc = crc32(chunk, n, crc);
    off += n;
  }
  if (crc != rd32(hdr + 12)) return false;
  for (int i = 0; i < frames; i++) g_offsets[i] = rd32(hdr + BASE_HEADER + 4 * i);
  g_frameCount = frames;
  g_postcardCount = pcCount;
  g_postcardFirst = pcFirst;
  memcpy(g_name, name, sizeof(g_name));
  g_active = true;
  return true;
}

// Call once from setup(). Safe when no pack / no partition exists.
inline bool init() {
  g_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                    ESP_PARTITION_SUBTYPE_ANY, "themepack");
  if (!g_part) {
    Serial.println("[pack] themepack partition NOT FOUND - built-in faces");
    return false;
  }
  if (loadFromPartition()) {
    Serial.printf("[pack] active: \"%s\" (%u frames)\n", g_name, g_frameCount);
    return true;
  }
  Serial.println("[pack] no valid pack in partition - built-in faces");
  return false;
}

inline bool active() { return g_active; }
inline const char* name() { return g_name; }

// Draw any frame (mood, extra, or postcard slot) fullscreen.
// Returns false if the frame isn't usable, so the caller can fall
// back to the primitive face.
inline bool drawExtraFrame(TFT_eSPI& tft, uint8_t frameIndex) {
  if (!g_active || frameIndex >= g_frameCount) return false;
  if (!g_frameBuf) {
    g_frameBuf = (uint16_t*)ps_malloc(FRAME_BYTES);
    if (!g_frameBuf) g_frameBuf = (uint16_t*)malloc(FRAME_BYTES);
    if (!g_frameBuf) return false;
  }
  if (esp_partition_read(g_part, g_offsets[frameIndex], g_frameBuf, FRAME_BYTES) != ESP_OK)
    return false;
  tft.pushImage(0, 0, FRAME_W, FRAME_H, g_frameBuf);
  return true;
}

// Draw mood's portrait fullscreen.
inline bool drawFrame(TFT_eSPI& tft, uint8_t moodIndex) {
  if (moodIndex >= MOOD_COUNT) return false;
  return drawExtraFrame(tft, moodIndex);
}

// Stage a frame's raw pixels into a caller buffer (FRAME_BYTES) for
// callers that transform before display - the menu's dimmed
// background (menu.h / drawMenuBackground in main.cpp) is the first.
// Pixels are exactly as stored in the pack: RGB565, HIGH byte first
// (see the format note at the top), which is also the byte order
// TFT_eSprite RAM uses, so a frame can be read straight into a
// sprite's buffer and pushed back out unchanged.
inline bool readFrame(uint8_t frameIndex, uint16_t* buf) {
  if (!g_active || frameIndex >= g_frameCount || !buf) return false;
  return esp_partition_read(g_part, g_offsets[frameIndex], buf,
                            FRAME_BYTES) == ESP_OK;
}

inline uint8_t frameCount() { return g_frameCount; }
// The frame most recently drawn by drawExtraFrame, still staged in
// PSRAM - lets overlays (postcard caption blend) read source
// pixels without a second partition read. nullptr before first draw.
inline const uint16_t* lastFrameBuf() { return g_frameBuf; }

// True when the pack carries the standard extras layout far enough
// for the walk cycle / battle sprites (frames are positional).
inline bool hasWalkFrames() { return g_active && g_frameCount > EXTRA_WALK_1; }
inline bool hasBattleFrames() { return g_active && g_frameCount > EXTRA_BATTLE_LOSE; }

// Non-postcard frame count: where the pack's own art ends.
inline uint8_t artFrameCount() {
  return g_postcardCount ? g_postcardFirst : g_frameCount;
}
inline bool hasDeadFrame() { return g_active && artFrameCount() > EXTRA_DEAD; }
inline bool hasWorkingFrame() {
  return g_active && artFrameCount() > EXTRA_WORKING;
}

// ---- postcard slots ---------------------------------------------------
// Reserved writable frames at the end of the pack. A pushed postcard
// erases + rewrites one slot's 32 KB span; the pack CRC is unaffected
// (slots are summed as zeros - see the format note).
inline int postcardSlots() { return g_active ? g_postcardCount : 0; }

inline uint8_t postcardFrameIndex(int slot) {
  return (uint8_t)(g_postcardFirst + slot);
}

// Erase+rewrite one frame's 32 KB span at its pack offset,
// preserving neighbouring bytes in the aligned sectors.
inline bool writeFrameRaw(uint8_t frameIndex, const uint8_t* data) {
  if (!g_active || frameIndex >= g_frameCount) return false;
  uint32_t off = g_offsets[frameIndex];
  // Flash erase needs 4 KB sector alignment, but pack frame offsets
  // inherit the (unaligned) header size - e.g. a 132-byte header puts
  // slots at +132 past a boundary, and a bare erase_range there fails
  // every time (found 2026-12-22: postcards verified, shown=0).
  // Erase the aligned span covering the slot, preserving the bytes
  // before/after it that belong to neighbouring frames.
  const uint32_t SECTOR = 4096;
  uint32_t eraseStart = off & ~(SECTOR - 1);
  uint32_t eraseEnd = (off + FRAME_BYTES + SECTOR - 1) & ~(SECTOR - 1);
  uint32_t headLen = off - eraseStart;                    // bytes before slot
  uint32_t tailLen = eraseEnd - (off + FRAME_BYTES);      // bytes after slot
  static uint8_t head[4096];
  static uint8_t tail[4096];
  if (headLen && esp_partition_read(g_part, eraseStart, head, headLen) != ESP_OK)
    return false;
  if (tailLen && esp_partition_read(g_part, off + FRAME_BYTES, tail, tailLen) != ESP_OK)
    return false;
  if (esp_partition_erase_range(g_part, eraseStart, eraseEnd - eraseStart) != ESP_OK)
    return false;
  if (headLen && esp_partition_write(g_part, eraseStart, head, headLen) != ESP_OK)
    return false;
  if (esp_partition_write(g_part, off, data, FRAME_BYTES) != ESP_OK)
    return false;
  if (tailLen && esp_partition_write(g_part, off + FRAME_BYTES, tail, tailLen) != ESP_OK)
    return false;
  return true;
}

inline bool writePostcardFrame(int slot, const uint8_t* data) {
  if (!g_active || slot < 0 || slot >= g_postcardCount) return false;
  return writeFrameRaw(g_postcardFirst + slot, data);
}

// ---- single art-frame update (v3.5.3 mood-frame negotiation) --------
// Replacing one art frame (mood/dead/working/...) in the active
// pack: write the frame, then recompute the payload CRC from
// flash (postcard slots zeroed, as always) and patch the header
// CRC field, so the pack still validates at next boot. The dead
// frame is just slot EXTRA_DEAD here - pinned by protocol, not by
// storage magic. Failure mid-way can leave a CRC-invalid pack;
// loadFromPartition() then refuses it and built-in faces take
// over (never faceless) until a whole pack is pushed again.
inline bool refreshPayloadCrc() {
  if (!g_active) return false;
  uint8_t hdr[BASE_HEADER];
  if (esp_partition_read(g_part, 0, hdr, sizeof(hdr)) != ESP_OK)
    return false;
  uint8_t frames;
  uint16_t hsize;
  uint32_t total;
  char name[27];
  uint8_t pcCount, pcFirst;
  if (!parseHeader(hdr, frames, hsize, total, name, pcCount, pcFirst))
    return false;
  uint32_t slotStart = pcCount ? hsize + (uint32_t)pcFirst * FRAME_BYTES : 0;
  uint32_t slotEnd = pcCount ? slotStart + (uint32_t)pcCount * FRAME_BYTES : 0;
  uint32_t crc = 0;
  // Static, NOT stack: v3.5.3 pack-push crash (Dec 29) - this 4 KB
  // buffer on loopTask's 8 KB stack, under the WebSockets callback
  // chain, tripped the stack canary during verify-after-write.
  static uint8_t chunk[4096];
  uint32_t off = hsize;
  while (off < total) {
    size_t n = total - off;
    if (n > sizeof(chunk)) n = sizeof(chunk);
    if (esp_partition_read(g_part, off, chunk, n) != ESP_OK) return false;
    if (pcCount && off + n > slotStart && off < slotEnd) {
      uint32_t z0 = off < slotStart ? slotStart - off : 0;
      uint32_t z1 = off + (uint32_t)n > slotEnd ? slotEnd - off : (uint32_t)n;
      memset(chunk + z0, 0, z1 - z0);
    }
    crc = crc32(chunk, n, crc);
    off += n;
  }
  // Patch header bytes 12..15 (CRC) via aligned sector rewrite,
  // preserving the rest of sector 0 (header + offset table + the
  // first frame's head).
  static uint8_t sector[4096];
  if (esp_partition_read(g_part, 0, sector, sizeof(sector)) != ESP_OK)
    return false;
  sector[12] = crc & 0xFF;
  sector[13] = (crc >> 8) & 0xFF;
  sector[14] = (crc >> 16) & 0xFF;
  sector[15] = (crc >> 24) & 0xFF;
  if (esp_partition_erase_range(g_part, 0, sizeof(sector)) != ESP_OK)
    return false;
  return esp_partition_write(g_part, 0, sector, sizeof(sector)) == ESP_OK;
}

bool g_frameUpdatedEvent = false;
inline bool takeFrameUpdatedEvent() {
  bool e = g_frameUpdatedEvent;
  g_frameUpdatedEvent = false;
  return e;
}

// Replace art frame `index` (must be < artFrameCount: postcard
// slots are not art and are never written through here, so an
// old pack's slot 15 can never be mistaken for a dead frame).
inline bool writeArtFrame(uint8_t index, const uint8_t* data,
                          const char** reasonOut) {
  if (!g_active) { *reasonOut = "no pack"; return false; }
  if (index >= artFrameCount()) { *reasonOut = "no such slot"; return false; }
  if (!writeFrameRaw(index, data)) { *reasonOut = "flash write"; return false; }
  if (!refreshPayloadCrc()) { *reasonOut = "crc refresh"; return false; }
  if (!loadFromPartition()) { *reasonOut = "verify after write"; return false; }
  g_frameUpdatedEvent = true;
  return true;
}

// =====================================================================
//  Serial receiver
// =====================================================================
enum RxState : uint8_t { RX_SCAN, RX_STAGE };
RxState g_rxState = RX_SCAN;
uint8_t g_magicHeld = 0;        // bytes of "SRPK" prefix matched so far
uint8_t* g_stage = nullptr;     // PSRAM staging buffer (partition-sized)
size_t g_staged = 0;
uint32_t g_stageTotal = 0;      // announced total size (0 until parsed)
unsigned long g_lastByteAt = 0;
bool g_installedEvent = false;

typedef void (*CommandByteHandler)(uint8_t b);

inline bool receiving() { return g_rxState == RX_STAGE; }

// Consume the install event (a new pack was written + activated).
inline bool takeInstalledEvent() {
  bool e = g_installedEvent;
  g_installedEvent = false;
  return e;
}

inline void rxFail(const char* reason) {
  Serial.printf("PACK FAIL %s\n", reason);
  g_rxState = RX_SCAN;
  g_staged = 0;
  g_stageTotal = 0;
  g_magicHeld = 0;
}

// The staged bytes are complete: validate header + payload CRC
// BEFORE touching flash, then erase + write the partition and
// activate from what's actually on the flash. Shared by the
// serial receiver and the PetLink pack push (v3.5.3) - one
// staging buffer, one commit path, so a truncated/corrupt
// transfer from either transport leaves the old pack (or
// built-in faces) completely untouched.
inline bool commitStaged(const char** reasonOut) {
  uint8_t frames;
  uint16_t hsize;
  uint32_t total;
  char nm[27];
  uint8_t pcCount, pcFirst;
  if (g_staged < g_stageTotal || g_stageTotal == 0) {
    *reasonOut = "incomplete";
    return false;
  }
  if (!parseHeader(g_stage, frames, hsize, total, nm, pcCount, pcFirst) ||
      total != g_stageTotal) {
    *reasonOut = "bad header";
    return false;
  }
  if (payloadCrc(g_stage + hsize, frames, pcFirst, pcCount) !=
      rd32(g_stage + 12)) {
    *reasonOut = "bad crc";
    return false;
  }
  uint32_t eraseSpan = (total + 0xFFF) & ~0xFFFu;
  if (esp_partition_erase_range(g_part, 0, eraseSpan) != ESP_OK) {
    *reasonOut = "flash erase";
    return false;
  }
  if (esp_partition_write(g_part, 0, g_stage, total) != ESP_OK) {
    *reasonOut = "flash write";
    return false;
  }
  if (!loadFromPartition()) {
    *reasonOut = "verify after write";
    return false;
  }
  Serial.printf("PACK OK %s\n", g_name);
  g_installedEvent = true;
  return true;
}

inline void rxCommit() {
  const char* reason = "";
  if (!commitStaged(&reason)) {
    rxFail(reason);
    return;
  }
  g_rxState = RX_SCAN;
  g_staged = 0;
  g_stageTotal = 0;
  g_magicHeld = 0;
}

// ---- network staging (v3.5.3 pack push over PetLink) --------------
// Same PSRAM buffer + commit as serial, fed in chunks by
// petlink.h. Refused while a serial upload is in flight (one
// staging buffer, one writer at a time).
bool g_netStaging = false;
inline bool netStageBegin(uint32_t total, const char** reasonOut) {
  if (!g_part) { *reasonOut = "no partition"; return false; }
  if (receiving() || g_netStaging) { *reasonOut = "busy"; return false; }
  if (total < BASE_HEADER + FRAME_BYTES || total > g_part->size) {
    *reasonOut = "bad size";
    return false;
  }
  if (!g_stage) {
    g_stage = (uint8_t*)ps_malloc(g_part->size);
    if (!g_stage) g_stage = (uint8_t*)malloc(g_part->size);
    if (!g_stage) { *reasonOut = "out of memory"; return false; }
  }
  g_staged = 0;
  g_stageTotal = total;
  g_netStaging = true;
  g_lastByteAt = millis();
  return true;
}
inline bool netStageAppend(const uint8_t* data, size_t len) {
  if (!g_netStaging || g_staged + len > g_stageTotal) return false;
  memcpy(g_stage + g_staged, data, len);
  g_staged += len;
  g_lastByteAt = millis();
  return true;
}
inline bool netStageCommit(const char** reasonOut) {
  if (!g_netStaging) { *reasonOut = "no transfer"; return false; }
  bool ok = commitStaged(reasonOut);
  g_netStaging = false;
  g_staged = 0;
  g_stageTotal = 0;
  return ok;
}
inline void netStageAbort() {
  g_netStaging = false;
  g_staged = 0;
  g_stageTotal = 0;
}
inline bool netStaging() { return g_netStaging; }

inline void rxStageByte(uint8_t b) {
  if (!g_part) { rxFail("no partition"); return; }
  if (!g_stage) {
    g_stage = (uint8_t*)ps_malloc(g_part->size);
    if (!g_stage) g_stage = (uint8_t*)malloc(g_part->size);
    if (!g_stage) { rxFail("out of memory"); return; }
  }
  if (g_staged >= g_part->size) { rxFail("oversize"); return; }
  g_stage[g_staged++] = b;
  g_lastByteAt = millis();

  // Parse the announced total size as soon as it has arrived.
  if (g_stageTotal == 0 && g_staged >= 12) {
    g_stageTotal = rd32(g_stage + 8);
    if (g_stageTotal < BASE_HEADER + FRAME_BYTES || g_stageTotal > g_part->size) {
      rxFail("bad size");
      return;
    }
    Serial.printf("[pack] receiving %u bytes...\n", (unsigned)g_stageTotal);
  }
  if (g_stageTotal == 0 || g_staged < g_stageTotal) return;
  rxCommit();  // validates header + CRC before touching flash
}

// Feed one raw serial byte. Bytes that are not part of a pack are
// handed to onCommandByte (held magic-prefix bytes are replayed
// there if the match breaks, so commands see the stream unchanged).
inline void feedSerial(uint8_t b, CommandByteHandler onCommandByte) {
  static const char MAGIC[4] = {'S', 'R', 'P', 'K'};
  if (g_netStaging) { onCommandByte(b); return; }  // one writer
  if (g_rxState == RX_STAGE) {
    rxStageByte(b);
    return;
  }
  if (b == (uint8_t)MAGIC[g_magicHeld]) {
    g_magicHeld++;
    if (g_magicHeld == 4) {
      g_rxState = RX_STAGE;
      g_staged = 0;
      g_stageTotal = 0;
      g_lastByteAt = millis();
      for (int i = 0; i < 4; i++) rxStageByte((uint8_t)MAGIC[i]);
    }
    return;
  }
  // Match broke: replay whatever prefix we were holding, then treat
  // this byte on its own merits (it may itself start a new match).
  for (uint8_t i = 0; i < g_magicHeld; i++) onCommandByte((uint8_t)MAGIC[i]);
  g_magicHeld = 0;
  if (b == (uint8_t)MAGIC[0]) {
    g_magicHeld = 1;
  } else {
    onCommandByte(b);
  }
}

// Call every loop(): aborts a transfer whose sender went silent.
inline void pollTimeouts() {
  if (g_rxState == RX_STAGE && millis() - g_lastByteAt > RX_IDLE_TIMEOUT_MS) {
    rxFail("timeout");
  }
}

}  // namespace ThemePack
