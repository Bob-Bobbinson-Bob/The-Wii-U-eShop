/*
 * Derived from NUSspli (https://github.com/V10lator/NUSspli), GPLv3.
 * Copyright (c) 2019-2020 Pokes303, 2020-2024 V10lator.
 * This file is part of The Wii U eShop, distributed under the GNU GPLv3.
 */
#include "nus_tmd.h"

#include "sha256.h"

#include <cstdio>
#include <cstring>

static bool sha256_matches(const uint8_t *data, uint32_t len, const uint32_t expected[8]) {
    Sha256 c;
    sha256_init(c);
    sha256_update(c, data, len);
    uint8_t digest[32];
    sha256_final(c, digest);
    return memcmp(digest, expected, 32) == 0;
}

bool nus_tmd_parse(const uint8_t *data, uint32_t size, NusTitleMeta *out, const char **why) {
    if (why) *why = nullptr;
    if (!data || size < NUS_TMD_MIN_SIZE) {
        if (why) *why = "short";
        return false;
    }
    const NusTmdHeader *h = (const NusTmdHeader *) data;
    const uint16_t n = nus_tmd_num_contents(h);

    // NUSspli verifyTmd(): num_contents is mirrored in the first content info block.
    if (n == 0 || nus_tmd_info_count(h, 0) != n) {
        if (why) *why = "count";
        return false;
    }
    const uint64_t need = (uint64_t) sizeof(NusTmdHeader) + (uint64_t) sizeof(NusTmdContent) * n;
    if (size != (uint32_t) need && size != (uint32_t) (need + NUS_TMD_CERTS_SIZE)) {
        if (why) *why = "size";
        return false;
    }

    // NUSspli skips the signature hashes for NUSPacker "Teconmoon" images whose hashes are all
    // zeroes; for genuine CDN images both hashes must match.
    bool zeroed = true;
    for (int i = 0; i < 8; i++) {
        if (h->hash[i] != 0) {
            zeroed = false;
            break;
        }
    }
    const uint8_t *base = data + sizeof(NusTmdHeader) - sizeof(NusTmdContentInfo) * 64;
    if (!zeroed) {
        if (!sha256_matches(base, sizeof(NusTmdContentInfo) * 64, h->hash)) {
            if (why) *why = "hash";
            return false;
        }
        if (!sha256_matches(data + sizeof(NusTmdHeader), sizeof(NusTmdContent) * n, h->content_infos[0].hash)) {
            if (why) *why = "content-hash";
            return false;
        }
    }

    uint64_t contents = 0, h3 = 0;
    for (uint16_t i = 0; i < n; i++) {
        const NusTmdContent *c = (const NusTmdContent *) (data + sizeof(NusTmdHeader) + sizeof(NusTmdContent) * i);
        // NUSspli verifyTmd(): index order, content type and a sane size per content.
        const uint16_t ctype = nus_content_type(c);
        if (nus_content_index(c) != i || (ctype & (NUS_TMD_CONTENT_TYPE_CONTENT | NUS_TMD_CONTENT_TYPE_ENCRYPTED)) !=
                                                 (NUS_TMD_CONTENT_TYPE_CONTENT | NUS_TMD_CONTENT_TYPE_ENCRYPTED)) {
            if (why) *why = "content";
            return false;
        }
        const uint64_t csize = nus_content_size(c);
        if (csize == 0 || csize > (uint64_t) 4 * 1024 * 1024 * 1024) {
            if (why) *why = "content-size";
            return false;
        }
        contents += csize;
        if (nus_content_hashed(c)) h3 += nus_h3_size(csize);
    }
    if (nus_tmd_boot_index(h) >= n) {
        if (why) *why = "boot-index";
        return false;
    }

    if (out) {
        out->tid            = nus_tmd_tid(h);
        out->version        = nus_tmd_title_version(h);
        out->num_contents   = n;
        out->boot_index     = nus_tmd_boot_index(h);
        out->type           = nus_tmd_type(h);
        out->raw_size       = size;
        out->size_contents  = contents;
        out->size_h3        = h3;
        out->size_total     = contents + h3;
    }
    return true;
}

uint64_t nus_h3_size(uint64_t content_size) {
    // NUSspli getH3size(): (uint64_t) ceil(appSize / 0x1000000D) * 0x14, integer form.
    uint64_t blocks = (content_size + NUS_H3_BLOCK - 1) / NUS_H3_BLOCK;
    return blocks * NUS_H3_ENTRY;
}

const NusTmdContent *nus_tmd_content(const uint8_t *tmd, uint16_t index) {
    const NusTmdHeader *h = (const NusTmdHeader *) tmd;
    if (index >= nus_tmd_num_contents(h)) return nullptr;
    return (const NusTmdContent *) (tmd + sizeof(NusTmdHeader) + sizeof(NusTmdContent) * index);
}

bool nus_parse_tid(const char *text, uint64_t *tid) {
    if (!text) return false;
    size_t n = strlen(text);
    if (n != 16) return false;
    uint64_t v = 0;
    for (size_t i = 0; i < 16; i++) {
        char c = text[i];
        uint8_t d;
        if (c >= '0' && c <= '9') d = (uint8_t) (c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint8_t) (c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint8_t) (c - 'A' + 10);
        else return false;
        v = (v << 4) | d;
    }
    if (v == 0) return false;
    if (tid) *tid = v;
    return true;
}

void nus_format_tid(uint64_t tid, char out[17]) {
    snprintf(out, 17, "%016llx", (unsigned long long) tid);
}
