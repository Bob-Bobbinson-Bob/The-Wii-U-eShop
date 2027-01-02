/*
 * Derived from NUSspli (https://github.com/V10lator/NUSspli), GPLv3.
 * Copyright (c) 2019-2020 Pokes303, 2020-2024 V10lator.
 * This file is part of The Wii U eShop, distributed under the GNU GPLv3.
 */
#include "nus_ticket.h"

#include "nus_crypto.h"
#include "sdfs.h"

#include <coreinit/memory.h>

#include <cstdio>
#include <cstring>

#define APPVERSION_STR "1.6.0"

// NUSspli ticket.c: the header lives inside the signature field of the ticket.
static const uint8_t s_magic[10] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09};

static void generate_header(uint32_t sig_type, const char *type, NusHeader *out) {
    memset(out, 0, sizeof(*out));
    memcpy(out->magic_header, s_magic, sizeof(s_magic));
    // NUSspli writes its own name here; the backend identifies itself so a ticket can be told
    // apart from one produced by NUSspli itself.
    memcpy(out->app, "The Wii U eShop", 7);
    memcpy(out->app_version, APPVERSION_STR, sizeof(APPVERSION_STR) - 1);
    memcpy(out->file_type, type, strlen(type));
    out->sig_type     = nus_wr32(sig_type);
    out->meta_version = 0x01;
    nus_rng(nullptr, out->rand_area, sizeof(out->rand_area));
}

// The extra header section a DLC ticket needs (NUSspli ticket.c, TICKET_HEADER_SECTION).
struct NusDlcSection {
    uint32_t unk01, unk02, unk03, unk04;
    uint16_t unk05;
    uint8_t pad[0x06];
    uint32_t unk06[8];
    uint8_t pad2[0x60];
};
static_assert(sizeof(NusDlcSection) == 0x98, "DLC ticket section size");

bool nus_ticket_build(uint64_t tid, uint16_t version, uint8_t key_kind, const uint8_t *raw_key,
                      uint8_t *out, uint32_t cap, uint32_t *out_size, uint64_t *tiv, const char **why) {
    if (why) *why = "key";
    if (!out || cap < sizeof(NusTicket)) return false;
    NusTicket tik;
    memset(&tik, 0, sizeof(tik));

    // NUSspli generateTik(): title key first, so a missing OTP does not leave a file behind.
    if (raw_key) {
        if (!nus_wrap_title_key(tid, raw_key, tik.key)) {
            if (why) *why = "otp";
            return false;
        }
    } else if (!nus_title_key(tid, key_kind, tik.key)) {
        uint8_t probe[16];
        if (why) *why = nus_common_key(probe) ? "key" : "otp";
        return false;
    }

    generate_header(0x00010004, "Ticket", &tik.header);
    nus_rng(nullptr, tik.ecdsa_pubkey, sizeof(tik.ecdsa_pubkey));
    // A fixed ticket ID for a title: the bucket file name comes from it, so a second write for
    // the same title finds the same file instead of adding a duplicate ticket.
    uint64_t ticket_id = 0x0005000000000000ull | (tid & 0x0000FFFFFFFFFFFFull);
    tik.ticket_id = nus_wr64(ticket_id);
    if (tiv) *tiv = ticket_id;

    memcpy(tik.issuer, "Root-CA00000003-XS0000000c", 26);
    tik.version         = 0x01;
    tik.tid             = nus_wr64(tid);
    tik.title_version   = nus_wr16(version);
    tik.property_mask   = nus_wr16(0xFFFF);
    tik.header_version  = nus_wr16(0x0001);
    if (!nus_is_dlc(tid)) {
        // Normal tickets need no header sections; DLC does.
        tik.total_hdr_size = nus_wr32(0x00000014);
    } else {
        tik.total_hdr_size               = nus_wr32(0x000000AC);
        tik.sect_hdr_offset              = nus_wr32(0x00000014);
        tik.num_sect_headers             = nus_wr16(0x0001);
        tik.num_sect_header_entry_size   = nus_wr16(0x0014);
    }

    memcpy(out, &tik, sizeof(tik));
    uint32_t size = sizeof(tik);
    if (nus_is_dlc(tid)) {
        if (cap < sizeof(tik) + sizeof(NusDlcSection)) return false;
        NusDlcSection section;
        memset(&section, 0, sizeof(section));
        section.unk01 = nus_wr32(0x00000028);
        section.unk02 = nus_wr32(0x00000001);
        section.unk03 = nus_wr32(0x00000084);
        section.unk04 = nus_wr32(0x00000084);
        section.unk05 = nus_wr16(0x0003);
        for (int i = 0; i < 8; i++) section.unk06[i] = nus_wr32(0xFFFFFFFF);
        memcpy(out + sizeof(tik), &section, sizeof(section));
        size += sizeof(section);
    }
    if (out_size) *out_size = size;
    return true;
}

bool nus_ticket_generate_tik(SdSession &sd, const char *rel, uint64_t tid, uint16_t version, uint8_t key_kind,
                            const uint8_t *raw_key, const char **why) {
    // The FS API needs 0x40 alignment, so the ticket is built in a static aligned buffer.
    static uint8_t s_tik[sizeof(NusTicket) + sizeof(NusDlcSection)] __attribute__((aligned(0x40)));
    uint32_t size = 0;
    if (!nus_ticket_build(tid, version, key_kind, raw_key, s_tik, sizeof(s_tik), &size, nullptr, why)) return false;

    if (why) *why = "open";
    char path[256];
    sd_path(sd, rel, path, sizeof(path));
    FSFileHandle h;
    if (FSOpenFile(&sd.cli, &sd.blk, path, "w", &h, FS_ERROR_FLAG_ALL) != FS_STATUS_OK) return false;
    bool ok = FSWriteFile(&sd.cli, &sd.blk, s_tik, 1, size, h, 0, FS_ERROR_FLAG_ALL) == (FSStatus) size;
    FSCloseFile(&sd.cli, &sd.blk, h, FS_ERROR_FLAG_ALL);
    if (!ok && why) *why = "write";
    return ok;
}

// NUSspli getCert(): certificate id 0 is the CA chain, the others follow it.
static const uint8_t *tmd_cert(const uint8_t *tmd, uint16_t num_contents, int id) {
    const uint8_t *p = tmd + sizeof(NusTmdHeader) + (size_t) sizeof(NusTmdContent) * num_contents;
    if (id == 0) p += sizeof(NusOtherCert);
    return p;
}

bool nus_ticket_generate_cert(SdSession &sd, const char *rel, const uint8_t *tmd, uint32_t tmd_size,
                              uint16_t num_contents, const uint8_t *ticket, uint32_t ticket_size,
                              const uint8_t *default_xs, const char **why) {
    if (why) *why = "tmd";
    const uint32_t need = (uint32_t) (sizeof(NusTmdHeader) + (size_t) sizeof(NusTmdContent) * num_contents +
                                      NUS_TMD_CERTS_SIZE);
    if (!tmd || tmd_size < need) return false;

    static NusCetk cetk __attribute__((aligned(0x40)));
    memset(&cetk, 0, sizeof(cetk));

    if (ticket_size == 0) {
        // NUSspli: no ticket at hand, build a complete chain with random certificates.
        memcpy(cetk.cert1.issuer, "Root", 4);
        memcpy(cetk.cert1.type, "CA00000003", 10);
        memcpy(cetk.cert2.issuer, "Root-CA00000003", 15);
        memcpy(cetk.cert2.type, "CP0000000b", 10);
        memcpy(cetk.cert3.issuer, "Root-CA00000003", 15);
        memcpy(cetk.cert3.type, "XS0000000c", 10);

        nus_rng(nullptr, cetk.cert1.sig, sizeof(cetk.cert1.sig));
        nus_rng(nullptr, cetk.cert1.cert, sizeof(cetk.cert1.cert));
        nus_rng(nullptr, cetk.cert2.sig, sizeof(cetk.cert2.sig));
        nus_rng(nullptr, cetk.cert2.cert, sizeof(cetk.cert2.cert));
        nus_rng(nullptr, cetk.cert3.sig, sizeof(cetk.cert3.sig));

        cetk.cert1.sig_type  = nus_wr32(0x00010003);
        cetk.cert1.version   = nus_wr32(0x00000001);
        cetk.cert1.unknown_01 = nus_wr32(0x00010001);
        cetk.cert2.sig_type  = nus_wr32(0x00010004);
        cetk.cert2.version   = nus_wr32(0x00000001);
        cetk.cert2.unknown_01 = nus_wr32(0x00010001);
        cetk.cert3.sig_type  = nus_wr32(0x00010004);
        cetk.cert3.version   = nus_wr32(0x00000001);
        cetk.cert3.unknown_01 = nus_wr32(0x00010001);

        // The NUSspli header overwrites the first 0x140 bytes.
        generate_header(0x00010003, "Certificate", (NusHeader *) &cetk);
    } else {
        const uint8_t *xs = nullptr;
        if (ticket_size >= NUS_CETK_CERTS_OFFSET + sizeof(NusOtherCert)) {
            xs = ticket + NUS_CETK_CERTS_OFFSET;
        } else if (default_xs) {
            xs = default_xs;
        }
        if (!xs) {
            // NUSspli falls back to a fully random chain in this situation too.
            return nus_ticket_generate_cert(sd, rel, tmd, tmd_size, num_contents, nullptr, 0, nullptr, why);
        }
        memcpy(&cetk.cert1, tmd_cert(tmd, num_contents, 0), sizeof(NusCa3Cert));
        memcpy(&cetk.cert2, tmd_cert(tmd, num_contents, 1), sizeof(NusOtherCert));
        memcpy(&cetk.cert3, xs, sizeof(NusOtherCert));
    }

    if (why) *why = "open";
    char path[256];
    sd_path(sd, rel, path, sizeof(path));
    FSFileHandle h;
    if (FSOpenFile(&sd.cli, &sd.blk, path, "w", &h, FS_ERROR_FLAG_ALL) != FS_STATUS_OK) return false;
    bool ok = FSWriteFile(&sd.cli, &sd.blk, (uint8_t *) &cetk, 1, sizeof(cetk), h, 0, FS_ERROR_FLAG_ALL) ==
              (FSStatus) sizeof(cetk);
    FSCloseFile(&sd.cli, &sd.blk, h, FS_ERROR_FLAG_ALL);
    if (!ok && why) *why = "write";
    return ok;
}

bool nus_ticket_has_magic(const uint8_t *ticket, uint32_t size) {
    if (!ticket || size < sizeof(NusTicket)) return false;
    const NusTicket *t = (const NusTicket *) ticket;
    for (size_t i = 0; i < sizeof(s_magic); i++)
        if (t->header.magic_header[i] != s_magic[i]) return false;
    return t->header.meta_version == 0x01;
}
