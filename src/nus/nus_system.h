#pragma once
/**
 * Handoff of a title to the Wii U Download Management (nn::nim), following NUSspli PR #500
 * (src/ticket.c plantTicket() and src/nim.c). The system then downloads and installs the title
 * in the background; this backend downloads nothing itself.
 *
 * What PR #500 does, and this module does the same way:
 *  - plants @p tik (a public cetk record or a generated ticket) into the console's ticket
 *    bucket when there is none for @p tid (NUSspli plantTicket());
 *  - registers the title with nn::nim RegisterTitlePackageTask: a TitlePackageTaskConfig
 *    {title ID, version, title type, device 1/2 (1 = internal, 2 = USB), +0x15 = 1,
 *    +0x16 = 1 (install after download)}, called between Initialize() and Finalize();
 *  - the Download Management (IOSU NIM) then fetches title.tmd, the ticket and the contents
 *    from Nintendo's servers and installs them. No content list is passed (the list the plugin
 *    built was refused with 0xC0512E80 on 5.5.5E).
 *
 * Console runs 14-21 showed that NIM's register call needs the console's eShop (EC) account
 * connection: with a Pretendo account (PNID) the EC library answers -4069 (105-0229) and the
 * register call fails. The handoff therefore sets the connected flag of the EC object and
 * writes Nintendo's real service URLs (ECS, IAS, CAS, NUS, and the CCS content prefix
 * http://ccs.cdn.wup.shop.nintendo.net/ccs/download) into its URL buffers in IOSU memory
 * before the register call, without any result masks. The register call then makes NIM fetch
 * tmd.<version>, the contents and the .h3 files from Nintendo NUS for any title, and the task
 * installs from the Download Management.
 *
 * This file is part of The Wii U eShop, distributed under the GNU GPLv3.
 */
#include "nus_types.h"

#include <cstdint>

struct SdSession;

struct NusSystemOutcome {
    bool ok;
    bool already_ticket; // the ticket of this title was in the bucket already (nothing planted)
    bool fake_ticket;    // the planted ticket is a generated one (not a public cetk record)
    char err[24];        // error token for the store ("sys-nim", "sys-slc", "sys-plant", ...)
    char msg[256];       // short detail for the log and the store's error note
};

/**
 * Size of the public ticket record at the start of a NUS cetk response (NUSspli
 * ticketRecordSize()), or 0 when it is not a public ticket of @p tid. A cetk response can hold
 * the public ticket the console can use as is (no title key needed).
 */
uint32_t nus_system_public_ticket_size(const uint8_t *cetk, uint32_t cetk_size, uint64_t tid);

/**
 * Plants @p tik (a public cetk record or a generated ticket) into the console's ticket bucket
 * when there is none for @p tid, then registers the title with nn::nim. Since run 27 it lists
 * the Download Management tasks first and removes an old task of the same title, so the
 * register call does not fail with 105-0583 (already exists); after a failed register it lists
 * the tasks again before Finalize. Since run 28 the EC object gets the connected flag and
 * Nintendo's real service URLs (content prefix http://ccs.cdn.wup.shop.nintendo.net/ccs/download),
 * so NIM downloads the TMD, the contents and the .h3 files of any title from Nintendo NUS.
 *
 * @p sd is the job's open SD session, used for the ticket backup (wiiu/wiiu-eshop/tickets) and for
 * the note and diag copy.
 *
 * Blocks while the system registers the task (seconds). Safe for one call at a time.
 */
NusSystemOutcome nus_system_handoff(uint64_t tid, uint16_t version, uint8_t title_type, bool to_usb,
                                    const uint8_t *tik, uint32_t tik_size, bool is_public, SdSession *sd);

/**
 * Removes the Download Management task of @p tid (NUSspli PR #500 nimFindPackage() and
 * nimUnregister()). The package is found by the title ID in the task info block; the system
 * call takes the package ID, not the title ID. Blocks briefly.
 */
NusSystemOutcome nus_system_remove(uint64_t tid);

/**
 * State of the Download Management task of @p tid, for the store's download status screens
 * (the front-end polls /nus/task). Reads the same 0x50-byte TitlePackageInfo blocks as
 * nus_system_remove() and nus_system_task_report(): state 0/3 pending, 1 downloading,
 * 2 download complete, 4 installing, 5 installed, 6/7 error. Blocks briefly; the caller must
 * make sure no NUS job (nus_job_busy()) and no other nn::nim call is running.
 */
struct NusTaskInfo {
    bool ok;             // query answered (nn::nim opened and listed the tasks)
    bool found;          // a task of @p tid exists
    uint8_t state;       // TitlePackageInfo +0x48
    uint16_t version;    // TitlePackageInfo +0x08
    uint64_t total;      // bytes, +0x18
    uint64_t done;       // bytes, +0x20
    int32_t code;        // system error code (105-xxxx) when the two error words are set
    char err[24];        // "sys-nim" when the query itself failed
    char msg[128];
};
NusTaskInfo nus_system_task_query(uint64_t tid);

/**
 * Diagnostic after a successful handoff: checks NIM's title folder on the internal memory,
 * reads the NIM task objects through Mocha, opens nn::nim, lists the title package tasks (one
 * diag line per 0x50-byte TitlePackageInfo) and follows the task state for up to 8 s (run 27:
 * 45 s, shortened so /nus/task can report the real progress to the store right after it).
 * Copies the diag text to wiiu/wiiu-eshop/wiiu-eshop-diag.txt and
 * wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt. Does nothing when logging is off.
 */
void nus_system_task_report(SdSession *sd);

/**
 * Writes Nintendo's icon and shop hosts back in IOSU memory (where Inkay points them at dead
 * Pretendo hosts). Runs at Wii U Menu start, at the eShop's first socket_lib_init and when the
 * eShop opens. @p when names the call site in the diag text ("menu start", "first sockets",
 * "eShop open"). Idempotent.
 */
void nus_system_early_host_fix(const char *when);

/**
 * One diag line with the host repairs made before this eShop opened (call after diag_reset()).
 */
void nus_system_early_report();

/**
 * Starts the Mocha TCP syslog server in IOSU (MCP): it waits for a beacon on UDP port 4445
 * (the text "WIIU_TCP_SYSLOG_BEACON_V1") from a PC on the local network, then connects to that
 * PC on TCP port 7965 and sends the IOSU syslog to it (NIM, EC, NSEC, ...). Diagnostic switch:
 * ini iosu_syslog=1. Returns the Mocha status (0 = running or already running). Does its own
 * Mocha_InitLibrary() / Mocha_DeInitLibrary() pair.
 */
int nus_system_syslog_start();

/**
 * Stops the Mocha TCP syslog server in IOSU (MCP). Used when logging is turned off
 * while iosu_syslog=1. Returns the Mocha status.
 */
int nus_system_syslog_stop();
