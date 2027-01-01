#pragma once
/**
 * One NUS operation at a time: fetch title.tmd, the ticket and every content, then install.
 *
 * This is NUSspli's downloadTitle() (src/downloader.c) plus install() (src/installer.c)
 * driven from the store's front-end instead of NUSspli's menus.
 */
#include "nus_types.h"

#include <cstdint>

struct NusJobRequest {
    uint64_t tid;
    uint16_t version;   // 0 = whatever the TMD says
    bool to_usb;
    bool install;       // false = download only, keep the files on the SD card
    bool system;        // true = hand the title to the Download Management (nn::nim)
    bool keep_files;    // true = leave the staging folder after installing
    uint8_t key_kind;   // NusTitleKey used for a fake ticket
    uint8_t use_key;    // 0 = derive the key, 1 = use `key` verbatim
    uint8_t key[16];    // explicit title key (AES-CBC encrypted with the common key)
};

// Starts the job on its own thread. Returns false when one is already running ("busy").
bool nus_job_start(const NusJobRequest &req);

// Asks the running job to stop. Safe to call at any time.
void nus_job_cancel();

// The eShop is shutting its sockets down: stop a transfer between chunks.
void nus_job_closing();

// Marks the job of a closed eShop as dead (called from the Wii U Menu).
void nus_job_forget();

// Snapshot of the current status. Safe to call from any thread.
void nus_job_status(NusStatus *out);

// Periodic check from the local server loop: releases the HOME button lock when a handoff
// job ended or passed its time limit, even if no page polls /nus/status.
void nus_job_watchdog();

// True while a job thread exists. Do not call nn::nim from another thread while this is true.
bool nus_job_busy();

// True on the job thread, used so the plugin's own hooks stay out of the way.
bool nus_job_own_thread();
