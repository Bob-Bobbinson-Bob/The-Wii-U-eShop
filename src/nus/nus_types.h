#pragma once
/**
 * The Wii U eShop x NUSspli - shared types of the NUS backend.
 *
 * The TMD/TICKET/CETK layouts and the NUS protocol constants are taken from NUSspli
 * (github.com/V10lator/NUSspli, GPLv3):
 *   include/tmd.h, include/ticket.h, include/titles.h, include/file.h
 * Only the packing/static-assert helpers were adapted to this project.
 *
 * This file is part of The Wii U eShop, distributed under the GNU GPLv3 as a whole because it
 * links the NUSspli implementation (see docs/NUSSPLI_INTEGRATION.md, "Licensing").
 */
#include <cstddef>
#include <cstdint>

// ---------------------------------------------------------------------------
// Byte order
//
// Every NUS structure is big-endian. NUSspli runs on the big-endian console and so reads and
// writes these fields without any conversion; this backend converts explicitly so the same
// code is correct in a host build too (tools/nus_probe).
// ---------------------------------------------------------------------------
#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
#define NUS_BIG_ENDIAN 1
#else
#define NUS_BIG_ENDIAN 0
#endif

inline uint16_t nus_rd16(uint16_t v) { return NUS_BIG_ENDIAN ? v : __builtin_bswap16(v); }
inline uint32_t nus_rd32(uint32_t v) { return NUS_BIG_ENDIAN ? v : __builtin_bswap32(v); }
inline uint64_t nus_rd64(uint64_t v) { return NUS_BIG_ENDIAN ? v : __builtin_bswap64(v); }
// Writing into an on-disk structure is the same conversion.
inline uint16_t nus_wr16(uint16_t v) { return nus_rd16(v); }
inline uint32_t nus_wr32(uint32_t v) { return nus_rd32(v); }
inline uint64_t nus_wr64(uint64_t v) { return nus_rd64(v); }

// ---------------------------------------------------------------------------
// NUS service endpoint (NUSspli's DOWNLOAD_URL, downloader.h)
// ---------------------------------------------------------------------------
#define NUS_DEFAULT_HOST "ccs.cdn.wup.shop.nintendo.net"
#define NUS_DEFAULT_PORT 80
#define NUS_URL_PREFIX   "/ccs/download/"

// The console filesystem path NUSspli uses for the staging folder on the SD card.
#define NUS_INSTALL_ROOT "install/"

// One H3 block covers 0x1000000D bytes of content and its hash entry is 0x14 bytes
// (NUSspli getH3size(), titles.h).
#define NUS_H3_BLOCK 0x1000000Dull
#define NUS_H3_ENTRY 0x14ull

// ---------------------------------------------------------------------------
// Title ID kinds (NUSspli titles.h, TID_HIGH)
// ---------------------------------------------------------------------------
enum : uint32_t {
    NUS_TID_HIGH_GAME         = 0x00050000,
    NUS_TID_HIGH_DEMO         = 0x00050002,
    NUS_TID_HIGH_SYSTEM_APP   = 0x00050010,
    NUS_TID_HIGH_SYSTEM_DATA  = 0x0005001B,
    NUS_TID_HIGH_SYSTEM_APPLET = 0x00050030,
    NUS_TID_HIGH_VWII_IOS     = 0x00000007,
    NUS_TID_HIGH_VWII_SYS_APP = 0x00070002,
    NUS_TID_HIGH_VWII_SYSTEM  = 0x00070008,
    NUS_TID_HIGH_DLC          = 0x0005000C,
    NUS_TID_HIGH_UPDATE       = 0x0005000E,
};

inline uint32_t nus_tid_high(uint64_t tid) { return (uint32_t) (tid >> 32); }
inline bool nus_is_game(uint64_t tid) { return nus_tid_high(tid) == NUS_TID_HIGH_GAME; }
inline bool nus_is_demo(uint64_t tid) { return nus_tid_high(tid) == NUS_TID_HIGH_DEMO; }
inline bool nus_is_dlc(uint64_t tid) { return nus_tid_high(tid) == NUS_TID_HIGH_DLC; }
inline bool nus_is_update(uint64_t tid) { return nus_tid_high(tid) == NUS_TID_HIGH_UPDATE; }
// Titles this backend is willing to install. Nintendo's system titles (OS, system data,
// applets, vWii) are refused on purpose: they are not store content and a bad install
// bricks the console. NUSspli allows them from its own menus; here the store front-end
// only ever offers software, so the narrower rule is the safe one.
inline bool nus_tid_installable(uint64_t tid) {
    return nus_is_game(tid) || nus_is_demo(tid) || nus_is_update(tid) || nus_is_dlc(tid);
}

// ---------------------------------------------------------------------------
// TMD (NUSspli include/tmd.h, offsets from wiiubrew.org/wiki/Title_metadata)
// ---------------------------------------------------------------------------
#define NUS_TMD_CONTENT_TYPE_ENCRYPTED 0x0001
#define NUS_TMD_CONTENT_TYPE_HASHED    0x0002
#define NUS_TMD_CONTENT_TYPE_CONTENT   0x2000
#define NUS_TMD_CONTENT_TYPE_UNKNOWN   0x4000

#pragma pack(push, 1)
struct NusTmdContent {
    uint32_t cid;
    uint16_t index;
    uint16_t type;
    uint64_t size;
    uint32_t hash[8]; // SHA-256 of the decrypted content

    bool hashed() const { return (type & NUS_TMD_CONTENT_TYPE_HASHED) != 0; }
};
static_assert(sizeof(NusTmdContent) == 0x30, "TMD content layout");

struct NusTmdContentInfo {
    uint16_t index;
    uint16_t count;
    uint32_t hash[8];
};
static_assert(sizeof(NusTmdContentInfo) == 0x24, "TMD content info layout");

struct NusTmdHeader {
    uint32_t sig_type;      // 0x0000
    uint8_t sig[256];       // 0x0004
    uint8_t pad0[60];       // 0x0104
    uint8_t issuer[64];     // 0x0140
    uint8_t version;        // 0x0180
    uint8_t ca_crl_version; // 0x0181
    uint8_t signer_crl_version; // 0x0182
    uint8_t pad1;           // 0x0183
    uint64_t sys_version;   // 0x0184
    uint64_t tid;           // 0x018C
    uint32_t type;          // 0x0194
    uint16_t group;         // 0x0198
    uint8_t pad2[62];       // 0x019A
    uint32_t access_rights; // 0x01D8
    uint16_t title_version; // 0x01DC
    uint16_t num_contents;  // 0x01DE
    uint16_t boot_index;    // 0x01E0
    uint8_t pad3[2];        // 0x01E2
    uint32_t hash[8];       // 0x01E4
    NusTmdContentInfo content_infos[64]; // 0x0204
    // NusTmdContent contents[num_contents];  0x0B04
};
static_assert(offsetof(NusTmdHeader, issuer) == 0x0140, "TMD issuer");
static_assert(offsetof(NusTmdHeader, tid) == 0x018C, "TMD title id");
static_assert(offsetof(NusTmdHeader, title_version) == 0x01DC, "TMD title version");
static_assert(offsetof(NusTmdHeader, num_contents) == 0x01DE, "TMD content count");
static_assert(offsetof(NusTmdHeader, content_infos) == 0x0204, "TMD content infos");
static_assert(sizeof(NusTmdHeader) == 0x0B04, "TMD header size");

// Big-endian readers for the TMD fields (see "Byte order" above).
inline uint16_t nus_tmd_num_contents(const NusTmdHeader *h) { return nus_rd16(h->num_contents); }
inline uint16_t nus_tmd_title_version(const NusTmdHeader *h) { return nus_rd16(h->title_version); }
inline uint16_t nus_tmd_boot_index(const NusTmdHeader *h) { return nus_rd16(h->boot_index); }
inline uint64_t nus_tmd_tid(const NusTmdHeader *h) { return nus_rd64(h->tid); }
inline uint32_t nus_tmd_type(const NusTmdHeader *h) { return nus_rd32(h->type); }
inline uint16_t nus_tmd_info_count(const NusTmdHeader *h, int i) { return nus_rd16(h->content_infos[i].count); }
inline uint32_t nus_content_cid(const NusTmdContent *c) { return nus_rd32(c->cid); }
inline uint16_t nus_content_index(const NusTmdContent *c) { return nus_rd16(c->index); }
inline uint16_t nus_content_type(const NusTmdContent *c) { return nus_rd16(c->type); }
inline uint64_t nus_content_size(const NusTmdContent *c) { return nus_rd64(c->size); }
inline bool nus_content_hashed(const NusTmdContent *c) {
    return (nus_content_type(c) & NUS_TMD_CONTENT_TYPE_HASHED) != 0;
}

// TICKET + the NUSspli metadata header hidden in the signature field (NUSspli ticket.h).
struct NusHeader {
    uint32_t sig_type;        // 0x0000
    uint8_t magic_header[0x0A]; // 0x0004
    uint8_t pad0[2];          // 0x000E
    char app[0x10];           // 0x0010
    char app_version[0x10];   // 0x0020
    char file_type[0x10];     // 0x0030
    uint8_t pad1[0xAF];       // 0x0040
    uint8_t meta_version;     // 0x00EF
    uint8_t rand_area[0x50];  // 0x00F0
};
static_assert(sizeof(NusHeader) == 0x0140, "NUS ticket header size");

struct NusTicket {
    NusHeader header;         // 0x0000 (sig_type at 0x0000, our data in the signature field)
    char issuer[0x40];        // 0x0140
    uint8_t ecdsa_pubkey[0x3C]; // 0x0180
    uint8_t version;          // 0x01BC
    uint8_t ca_crl_version;   // 0x01BD
    uint8_t signer_crl_version; // 0x01BE
    uint8_t key[0x10];        // 0x01BF
    uint8_t pad0;             // 0x01CF
    uint64_t ticket_id;       // 0x01D0
    uint32_t device_id;       // 0x01D8
    uint64_t tid;             // 0x01DC
    uint16_t sys_access;      // 0x01E4
    uint16_t title_version;   // 0x01E6
    uint8_t pad1[0x08];       // 0x01E8
    uint8_t license_type;     // 0x01F0
    uint8_t ckey_index;       // 0x01F1
    uint16_t property_mask;   // 0x01F2
    uint8_t pad2[0x28];       // 0x01F4
    uint32_t account_id;      // 0x021C
    uint8_t pad3;             // 0x0220
    uint8_t audit;            // 0x0221
    uint8_t pad4[0x42];       // 0x0222
    uint8_t limit_entries[0x40]; // 0x0264
    uint16_t header_version;  // 0x02A4
    uint16_t header_size;     // 0x02A6
    uint32_t total_hdr_size;  // 0x02A8
    uint32_t sect_hdr_offset; // 0x02AC
    uint16_t num_sect_headers; // 0x02B0
    uint16_t num_sect_header_entry_size; // 0x02B2
    uint32_t header_flags;    // 0x02B4
};
static_assert(offsetof(NusTicket, issuer) == 0x0140, "ticket issuer");
static_assert(offsetof(NusTicket, key) == 0x01BF, "ticket title key");
static_assert(offsetof(NusTicket, ticket_id) == 0x01D0, "ticket id");
static_assert(offsetof(NusTicket, tid) == 0x01DC, "ticket title id");
static_assert(offsetof(NusTicket, total_hdr_size) == 0x02A8, "ticket header size field");
static_assert(sizeof(NusTicket) == 0x02B8, "ticket size");

struct NusCa3Cert {
    uint32_t sig_type;
    uint8_t sig[0x200];
    uint8_t pad0[0x3C];
    char issuer[0x40];
    uint32_t version;
    char type[0x40];
    uint8_t cert[0x104];
    uint32_t unknown_01;
    uint8_t pad1[0x34];
};
static_assert(sizeof(NusCa3Cert) == 0x400, "CA3 certificate size");

struct NusOtherCert {
    uint32_t sig_type;
    uint8_t sig[0x100];
    uint8_t pad0[0x3C];
    char issuer[0x40];
    uint32_t version;
    char type[0x40];
    uint8_t cert[0x104];
    uint32_t unknown_01;
    uint8_t pad1[0x34];
};
static_assert(sizeof(NusOtherCert) == 0x300, "PPKI certificate size");

struct NusCetk {
    NusCa3Cert cert1;
    NusOtherCert cert2;
    NusOtherCert cert3;
};
static_assert(sizeof(NusCetk) == 0xA00, "certificate chain size");
#pragma pack(pop)

// A certificate chain travels behind the TMD content table (0x700 bytes) and behind the
// ticket inside a cetk file (NUSspli generateCert()).
#define NUS_TMD_CERTS_SIZE 0x700
#define NUS_CETK_CERTS_OFFSET 0x350

// Title key derivation passwords (NUSspli TITLE_KEY, gtitles.h). Which one a title uses is in the
// generated database (src/nus/nus_gtitles.cpp); the store can override it per entry.
#define NUS_KEY_UNKNOWN 0xFF // NUSspli's key value 99: no derivable title key
enum NusTitleKey : uint8_t {
    NUS_KEY_mypass = 0,
    NUS_KEY_nintendo = 1,
    NUS_KEY_test = 2,
    NUS_KEY_1234567890 = 3,
    NUS_KEY_Lucy131211 = 4,
    NUS_KEY_fbf10 = 5,
    NUS_KEY_5678 = 6,
    NUS_KEY_1234 = 7,
    NUS_KEY_none = 8,
    NUS_KEY_MAGIC = 9,
};

// ---------------------------------------------------------------------------
// Parsed TMD (the raw buffer stays owned by the caller)
// ---------------------------------------------------------------------------
struct NusTitleMeta {
    uint64_t tid;
    uint16_t version;
    uint16_t num_contents;
    uint16_t boot_index;
    uint32_t type;
    uint32_t raw_size;       // bytes of title.tmd downloaded (content table + certificates)
    uint64_t size_contents;  // sum of the .app files
    uint64_t size_h3;        // sum of the .h3 files
    uint64_t size_total;     // size_contents + size_h3
};

// ---------------------------------------------------------------------------
// Job / status reported to the front-end
// ---------------------------------------------------------------------------
// The Download Management handoff normally takes 10-25 s; nus_job_status() reports an error
// when the job stays in NUS_SYSTEM longer than this (sticky until the job is reset).
#define NUS_SYSTEM_LIMIT_MS 60000u
// Upper limit of the HOME button lock for a handoff job: it starts before NUS_SYSTEM (title.tmd
// and ticket) and must never outlive a hung job. It is above the 60 s NUS_SYSTEM timeout.
#define NUS_HOME_LIMIT_MS 75000u

enum NusState : uint8_t {
    NUS_IDLE = 0,
    NUS_INFO,      // fetching and verifying title.tmd
    NUS_DOWNLOAD,  // title.tik / title.cert / .app / .h3
    NUS_INSTALL,   // MCP is installing
    NUS_SYSTEM,    // the title is handed to the Download Management (nn::nim)
    NUS_DONE,
    NUS_ERROR,
    NUS_CANCELING,
    NUS_CANCELLED,
};

struct NusStatus {
    NusState state;
    uint64_t tid;
    uint16_t version;
    uint64_t got;        // bytes downloaded
    uint64_t total;      // bytes to download
    uint32_t contents;   // number of files to fetch (apps + h3 + ticket/cert)
    uint32_t current;    // 1-based index of the file being fetched
    uint32_t install_got; // bytes MCP reported
    uint32_t install_total;
    bool to_usb;
    bool install;       // 0 = the files stay in the staging folder on the SD card
    bool system;        // true = the Download Management handoff job (NUS_SYSTEM)
    char phase[24];      // short machine readable phase: tmd, tik, cert, app, h3, install, cleanup
    char file[24];       // file being fetched
    char err[40];        // machine readable error ("net", "http404", "tmd", ...)
    char msg[256];       // last human readable detail (diagnostics / error text)
};
