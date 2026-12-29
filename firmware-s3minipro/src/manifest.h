// =====================================================================
//  manifest.h - embedded build manifest (v3.5.1, Dec 28, 2026)
// ---------------------------------------------------------------------
//  Marcus: "embed plugin-list metadata in the compiled .bin so
//  the configurator, when loading a bin to flash, shows exactly
//  which plugins are included" - with his correction: list ONLY
//  what is included, each with its version. Never list excluded
//  plugins: a future plugin would make every old manifest look
//  wrong. Absence from the list means not included.
//
//  Format: one magic-delimited JSON string in .rodata -
//      OPENPET-MANIFEST-BEGIN {json} OPENPET-MANIFEST-END
//  It lives INSIDE the app image (a used string constant), not
//  appended as a trailer: the ESP32 app image carries its own
//  checksum/SHA over its segments, and esptool/bootloader
//  validation must never see bytes the linker didn't place.
//  App-only flashing at 0x10000 is unaffected; merged full
//  images carry it too (the app portion is byte-identical).
//
//  JSON (openpet_manifest = format version):
//    {"openpet_manifest":1,"firmware":"3.5.2",
//     "board":"lolin-s3-mini-pro","panel":"st7789",
//     "core":["display-moods","buttons","buzzer","petlink",
//             "authorize","postcards","settings","pack-push"],
//     "plugins":[{"id":"battles","version":"1.0"}]}
//  Generated from the OPENPET_PLUGIN_* defines (plugins.h) -
//  the same defines the configurator checkboxes will drive -
//  plus each plugin's version constant. Adding a plugin means
//  adding its conditional entry here; forgetting means the
//  manifest under-reports, so plugins.h's "adding a plugin"
//  checklist points at this file.
//
//  The configurator scans the selected .bin for the markers
//  (tools/configurator.py extract_manifest) and displays the
//  included list; bins without one (pre-v3.5.1) display as
//  "no manifest - contents unknown", honestly.
// =====================================================================
#pragma once

#include "petlink.h"          // FW_VERSION
#include "plugins/plugins.h"  // OPENPET_PLUGIN_* defines

#ifndef OPENPET_BOARD_PROFILE
#define OPENPET_BOARD_PROFILE "lolin-s3-mini-pro"
#endif

namespace Manifest {

#if defined(SERA_PANEL_GC9A01)
constexpr const char* PANEL = "gc9a01";
#elif defined(SERA_PANEL_ST7789)
constexpr const char* PANEL = "st7789";
#else
constexpr const char* PANEL = "unknown";
#endif

// Plugin entries, included-only. Each plugin's version lives
// with its descriptor (plugin_api.h); the string here must
// match - battles_plugin.h carries the same "1.0".
#if OPENPET_PLUGIN_BATTLES
#define OPENPET_MANIFEST_BATTLES "{\"id\":\"battles\",\"version\":\"1.0\"}"
#else
#define OPENPET_MANIFEST_BATTLES ""
#endif

// The manifest string itself. __attribute__((used)) keeps the
// linker from garbage-collecting it: nothing references it at
// runtime except the boot log line, and even that must not be
// load-bearing for its survival in the image.
__attribute__((used)) static const char kManifest[] =
    "OPENPET-MANIFEST-BEGIN "
    "{\"openpet_manifest\":1,"
    "\"firmware\":\"" "3.5.2" "\","
    "\"board\":\"" OPENPET_BOARD_PROFILE "\","
    "\"panel\":\""
#if defined(SERA_PANEL_GC9A01)
    "gc9a01"
#elif defined(SERA_PANEL_ST7789)
    "st7789"
#else
    "unknown"
#endif
    "\","
    "\"core\":[\"display-moods\",\"buttons\",\"buzzer\",\"petlink\","
    "\"authorize\",\"postcards\",\"settings\",\"pack-push\"],"
    "\"plugins\":[" OPENPET_MANIFEST_BATTLES "]}"
    " OPENPET-MANIFEST-END";

// Firmware version is duplicated as a literal above because
// FW_VERSION is a runtime const char*, not a preprocessor
// string. This assert keeps the two from drifting silently:
// if FW_VERSION changes, the build breaks until both move.
// (strcmp in a static_assert needs constexpr - compare length
// and first chars via a small constexpr helper instead.)
constexpr bool versionMatches() {
  const char* a = PetLink::FW_VERSION;
  const char* b = "3.5.2";
  for (int i = 0;; i++) {
    if (a[i] != b[i]) return false;
    if (a[i] == '\0') return true;
  }
}
static_assert(versionMatches(),
              "manifest.h firmware literal != petlink.h FW_VERSION");

inline const char* text() { return kManifest; }

}  // namespace Manifest
