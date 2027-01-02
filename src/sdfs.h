#pragma once
/**
 * SD card access from inside the eShop process, with our own FS client.
 * (The wut devoptab "fs:/" only works in the process that initialised it, so it is not used here.)
 * Paths are relative to the SD root, e.g. "wiiu/wiiu-eshop.ini".
 */
#include <coreinit/filesystem.h>
#include <cstdint>

struct SdSession {
    FSClient cli __attribute__((aligned(0x40)));
    FSCmdBlock blk __attribute__((aligned(0x40)));
    char mount[128];
    bool open;
    uint8_t buf[0x2000] __attribute__((aligned(0x40))); // per-session buffer (FS needs aligned buffers)
};

// Diagnostics shown by /ping.
extern volatile int g_sd_mount_status;  // last FSMount status (0 = ok)
extern volatile int g_sd_mocha_status;  // Mocha unlock result (-1 = not needed / not tried)

bool sd_begin(SdSession &s);
void sd_end(SdSession &s);
void sd_path(SdSession &s, const char *rel, char *out, int outSize);

// Whole small files (ini). Returns bytes read, or -1.
int sd_read_small(SdSession &s, const char *rel, char *buf, int max);
bool sd_write_small(SdSession &s, const char *rel, const char *data, int len);
// Append small text (launch marker). Opens r+ and seeks to the end; creates the file if missing.
bool sd_append_small(SdSession &s, const char *rel, const char *data, int len);

bool sd_exists(SdSession &s, const char *rel, uint32_t *size);
bool sd_remove(SdSession &s, const char *rel);
bool sd_rename(SdSession &s, const char *relFrom, const char *relTo);
void sd_mkdirs(SdSession &s, const char *relDir);

// Streaming write (downloads).
bool sd_open_write(SdSession &s, const char *rel, FSFileHandle *h);
bool sd_write_chunk(SdSession &s, FSFileHandle h, const void *alignedBuf, uint32_t len);
void sd_close(SdSession &s, FSFileHandle h);

// Random-access reads (indexed store packs).
bool sd_open_read(SdSession &s, const char *rel, FSFileHandle *h, uint32_t *size);
int sd_read_at(SdSession &s, FSFileHandle h, uint32_t off, void *out, int len);
// Reads up to max bytes at off into the session's aligned buffer (valid until the next call on
// this session). Returns bytes read, 0 at the end, or -1.
int sd_read_pos(SdSession &s, FSFileHandle h, uint32_t off, int max);

// Update/create a file for the eShop background downloader (resume at a byte offset).
bool sd_open_update(SdSession &s, const char *rel, bool existing, FSFileHandle *h);
bool sd_set_pos(SdSession &s, FSFileHandle h, uint32_t pos);
bool sd_truncate_here(SdSession &s, FSFileHandle h); // cut the file at the current position
bool sd_flush(SdSession &s, FSFileHandle h);
// Sequential read for streaming (store files): the bytes land in s.buf and stay valid
// until the next call on this session. Returns bytes read, 0 at the end, or -1.

// Lists "<dir>/*.<ext>" names (without extension) into out (comma separated, JSON-quoted). Returns count.
int sd_list_json(SdSession &s, const char *relDir, const char *ext, char *out, int outSize);

// Appends the files under relDir (and, if depth > 0, inside its sub-folders) as JSON strings
// "relDir/name" to out, comma separated. Folders are listed as "relDir/name/" when listDirs is set.
int sd_scan_json(SdSession &s, const char *relDir, int depth, bool listDirs, char *out, int *used, int outSize, int count);

// Give this client full access (Mocha), e.g. to read /vol/storage_mlc01 or /vol/storage_usb01.
bool sd_unlock(SdSession &s);
// Read up to max bytes of an absolute path into an 0x40-aligned buffer. Returns bytes read, or -1.
int sd_read_abs(SdSession &s, const char *absPath, void *alignedBuf, int max);

// The diag text of each eShop launch stays in memory. The Wii U Menu writes it to
// wiiu/wiiu-eshop/wiiu-eshop-diag.txt when it gets the screen back (save_eshop_files() in
// main.cpp), and the NUS job saves it (with the dialog note, wiiu/wiiu-eshop/wiiu-eshop-note.txt)
// through its own
// SD session at every job failure (save_note_diag(), nus_job.cpp).
#define WIIUESHOP_NOTE_SD_REL "wiiu/wiiu-eshop/wiiu-eshop-note.txt"
#define WIIUESHOP_DIAG_SD_REL "wiiu/wiiu-eshop/wiiu-eshop-diag.txt"
// Diag text of the last NUS job (success or failure), written by save_note_diag() next to the
// session copy: a later eShop session replaces wiiu/wiiu-eshop/wiiu-eshop-diag.txt with its own
// text (run 17).
#define WIIUESHOP_DIAG_JOB_SD_REL "wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt"
void diag_reset();
void diag(const char *fmt, ...);
const char *diag_text(int *len, uint32_t *serial);
// Copies the diag text to wiiu/wiiu-eshop/wiiu-eshop-diag.txt through an open SD session (creates
// the wiiu/wiiu-eshop folder first). False when logging is off, the session is closed, the text is
// empty, it is larger than the session buffer or the write fails. Used by save_note_diag()
// (nus_job.cpp).
bool diag_snapshot(SdSession &s);
// The same copy to another relative path, e.g. diag_snapshot_to(s, WIIUESHOP_DIAG_JOB_SD_REL).
bool diag_snapshot_to(SdSession &s, const char *rel);

// Mount the SD card on a client that is not ours (the applet's), so it can open SD paths.
bool sd_mount_on(FSClient *client, char *mountOut, int mountOutSize);
