#pragma once
/**
 * First-run store files. The plugin embeds its own page code and data, and downloads two
 * indexed packs from the repository to sd:/wiiu/wiiu-eshop/ while the Wii U Menu has the
 * foreground:
 *
 *   store-core.pack  page files, CSS, JS, metadata, messages, banners and icons (about 11 MB).
 *                    The store opens as soon as this pack is verified; nothing is unpacked.
 *   store-art.pack   catalogue icons (art/) and archived video covers (archive-thumbs/) (about
 *                    63 MB). It downloads in the background, on the Wii U Menu and (when the
 *                    eShop is open) from the local server's own low-priority thread. Until it
 *                    is ready, artwork URLs answer with the built-in eShop placeholders.
 *
 * Each pack is checked against its size and SHA-256 and its index is validated before the
 * local server serves files from it. Both packs stay as single files on the SD card.
 */
#include <stdbool.h>
#include <stdint.h>

// SD paths relative to the SD root (used by the eShop FSA session and by the Menu).
#define STORE_PACK_BASE_REL   "wiiu/wiiu-eshop"
#define STORE_CORE_PACK_REL   "wiiu/wiiu-eshop/store-core.pack"
#define STORE_CORE_PART_REL   "wiiu/wiiu-eshop/store-core.pack.part"
#define STORE_CORE_MARKER_REL "wiiu/wiiu-eshop/.store-core-ready"
#define STORE_ART_PACK_REL    "wiiu/wiiu-eshop/store-art.pack"
#define STORE_ART_PART_REL    "wiiu/wiiu-eshop/store-art.pack.part"
#define STORE_ART_MARKER_REL  "wiiu/wiiu-eshop/.store-art-ready"

// Wii U Menu only. Starts the background work unless both packs are ready.
void store_pack_start();
void store_pack_stop();
void store_pack_pause(bool paused); // an applet has the screen: no Menu SD or network work
// True once the core pack marker matches and the pack file is present (shared BSS).
bool store_pack_ready();
// True once the artwork pack marker matches and the pack file is present (shared BSS).
bool store_pack_art_ready();
// True after the last core setup attempt failed (shared BSS); the setup page shows troubleshooting.
bool store_pack_failed();

// Setup phases (shared BSS) for the setup page and the Menu notification.
enum StorePackPhase {
    STORE_PACK_PHASE_IDLE = 0,
    STORE_PACK_PHASE_DOWNLOAD = 1,
    STORE_PACK_PHASE_CHECK = 2,
    STORE_PACK_PHASE_FINISH = 4,
    STORE_PACK_PHASE_READY = 5
};

// Core setup progress for the setup page and the Menu notification (shared BSS).
uint32_t store_pack_got_bytes();
uint32_t store_pack_total_bytes(); // core pack bytes
uint32_t store_pack_eta_seconds(); // 0 when the speed is not known yet
// Current setup phase and its progress: bytes for download/check.
int store_pack_phase();
uint32_t store_pack_phase_done();
uint32_t store_pack_phase_percent();

// eShop process helpers: update the shared progress while its artwork downloader runs, and
// publish the artwork-ready state for the Menu and the local server.
void store_pack_eshop_art_download(uint32_t got);
void store_pack_eshop_art_check(uint32_t done, uint32_t total);
void store_pack_eshop_art_ready();
// The local server found a pack corrupt after install: clear the shared ready flag so the Menu
// (after the eShop closes) verifies/redownloads it. The caller also removes the ready marker.
void store_pack_eshop_core_bad();
void store_pack_eshop_art_bad();
