#pragma once
/**
 * First-run store files. The plugin embeds its own page code and data, and downloads the
 * repository store pack (the original eShop CSS/JS/templates/messages and Nintendo images,
 * banners, icons, metadata and archive) to sd:/wiiu/wiiu-eshop/store/ while the Wii U Menu
 * has the foreground. The archive is checked against STORE_PACK_SIZE and STORE_PACK_SHA256.
 */
#include <stdbool.h>
#include <stdint.h>

// Wii U Menu only. Starts the background work unless the marker says the store is ready.
void store_pack_start();
void store_pack_stop();
void store_pack_pause(bool paused); // an applet has the screen: no SD or network work
// True once the store marker matches the embedded pack and the marker files exist (shared BSS).
bool store_pack_ready();
// True after the last setup attempt failed (shared BSS); the setup page shows troubleshooting text.
bool store_pack_failed();
// Setup phases (shared BSS) for the setup page and the Menu notification.
enum StorePackPhase {
    STORE_PACK_PHASE_IDLE = 0,
    STORE_PACK_PHASE_DOWNLOAD = 1,
    STORE_PACK_PHASE_CHECK = 2,
    STORE_PACK_PHASE_UNPACK = 3,
    STORE_PACK_PHASE_FINISH = 4,
    STORE_PACK_PHASE_READY = 5
};
// Download progress for the setup page and the Menu notification (shared BSS).
uint32_t store_pack_got_bytes();
uint32_t store_pack_total_bytes();
uint32_t store_pack_eta_seconds(); // 0 when the speed is not known yet
// Current setup phase and its progress: bytes for download/check, files for unpack.
int store_pack_phase();
uint32_t store_pack_phase_done();
uint32_t store_pack_phase_total();
uint32_t store_pack_phase_percent();
