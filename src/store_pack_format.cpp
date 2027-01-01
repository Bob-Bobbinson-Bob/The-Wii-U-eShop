#include "store_pack_data.h"
#include "store_pack_format.h"
#include "sha256.h"

#include <cstring>

static uint32_t rd16(const uint8_t *p) {
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8);
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

static uint32_t align64(uint64_t value) {
    return (uint32_t) ((value + 63ull) & ~63ull);
}

bool store_pack_rel_ok(const char *rel) {
    if (!rel) return false;
    size_t n = strlen(rel);
    if (n == 0 || n > 120 || rel[0] == '.' || rel[0] == '/') return false;
    for (size_t i = 0; i < n; i++) {
        char ch = rel[i];
        bool plain = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                     ch == '.' || ch == '_' || ch == '-' || ch == '/';
        if (!plain) return false;
        if (ch == '/' && (i + 1 == n || rel[i + 1] == '/' || rel[i + 1] == '.')) return false;
    }
    return true;
}

uint32_t store_pack_hash(const char *rel) {
    uint32_t h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *) rel; *p; p++) {
        h ^= (uint32_t) *p;
        h *= 16777619u;
    }
    return h;
}

bool store_pack_header_parse(const uint8_t raw[STORE_PACK_HEADER_SIZE], StorePackHeader *out) {
    if (!raw || !out || memcmp(raw, STORE_PACK_MAGIC, 8) != 0) return false;
    StorePackHeader h;
    h.totalSize      = rd32(raw + 8);
    h.fileCount      = rd32(raw + 12);
    h.recordSize     = rd32(raw + 16);
    h.chunkSize      = rd32(raw + 20);
    h.chunkCount     = rd32(raw + 24);
    h.manifestOffset = rd32(raw + 28);
    h.manifestSize   = rd32(raw + 32);
    h.indexOffset    = rd32(raw + 36);
    h.indexSize      = rd32(raw + 40);
    h.hashOffset     = rd32(raw + 44);
    h.hashSize       = rd32(raw + 48);
    h.hashBuckets    = rd32(raw + 52);
    h.dataOffset     = rd32(raw + 56);
    h.dataSize       = rd32(raw + 60);

    if (h.recordSize != STORE_PACK_RECORD_SIZE) return false;
    if (h.chunkSize != STORE_PACK_CHUNK_SIZE) return false;
    if (h.fileCount == 0 || h.fileCount > STORE_PACK_MAX_FILES) return false;
    if (h.manifestOffset != STORE_PACK_HEADER_SIZE || h.chunkCount == 0) return false;
    if ((uint64_t) h.chunkCount * 32ull != (uint64_t) h.manifestSize) return false;
    if (h.indexOffset != align64((uint64_t) h.manifestOffset + h.manifestSize)) return false;
    if ((uint64_t) h.fileCount * h.recordSize != (uint64_t) h.indexSize) return false;
    if ((uint64_t) h.indexOffset + h.indexSize != (uint64_t) h.hashOffset) return false;
    if (h.hashBuckets < 2 || h.hashBuckets > STORE_PACK_MAX_BUCKETS) return false;
    if ((h.hashBuckets & (h.hashBuckets - 1)) != 0) return false;
    if ((uint64_t) h.hashBuckets < (uint64_t) h.fileCount * 2ull) return false;
    if ((uint64_t) h.hashBuckets * 2ull != (uint64_t) h.hashSize) return false;
    if (h.dataOffset != align64((uint64_t) h.hashOffset + h.hashSize)) return false;
    if (h.dataSize == 0 || (uint64_t) h.dataOffset + h.dataSize != (uint64_t) h.totalSize) return false;
    if (h.totalSize <= h.indexOffset) return false;
    uint64_t payload = (uint64_t) h.totalSize - h.indexOffset;
    uint64_t chunks  = (payload + STORE_PACK_CHUNK_SIZE - 1ull) / STORE_PACK_CHUNK_SIZE;
    if (chunks != (uint64_t) h.chunkCount) return false;
    *out = h;
    return true;
}

bool store_pack_header_matches(const StorePackHeader *h, uint32_t expectedSize, uint32_t expectedFiles,
                               uint32_t expectedBuckets) {
    return h && h->totalSize == expectedSize && h->fileCount == expectedFiles && h->hashBuckets == expectedBuckets;
}

bool store_pack_read_hash_table(StorePackReadAt rd, void *ctx, const StorePackHeader *h, uint8_t *hashOut,
                                uint32_t hashCap) {
    if (!rd || !h || !hashOut || hashCap < h->hashBuckets * 2u || h->hashSize > hashCap) return false;
    return rd(ctx, h->hashOffset, hashOut, h->hashSize);
}

static bool read_record(StorePackReadAt rd, void *ctx, const StorePackHeader *h, uint32_t ordinal,
                        char pathOut[STORE_PACK_PATH_MAX], uint32_t *offset, uint32_t *size) {
    if (ordinal >= h->fileCount) return false;
    uint8_t raw[STORE_PACK_RECORD_SIZE];
    uint64_t pos = (uint64_t) h->indexOffset + (uint64_t) ordinal * h->recordSize;
    if (pos + h->recordSize > h->totalSize) return false;
    if (!rd(ctx, (uint32_t) pos, raw, h->recordSize)) return false;
    size_t len = 0;
    while (len < STORE_PACK_PATH_MAX && raw[len] != 0) len++;
    if (len == 0 || len >= STORE_PACK_PATH_MAX) return false;
    memcpy(pathOut, raw, len);
    pathOut[len] = '\0';
    if (!store_pack_rel_ok(pathOut)) return false;
    for (size_t i = len + 1; i < STORE_PACK_PATH_MAX; i++)
        if (raw[i] != 0) return false; // path bytes after the NUL must be zero
    uint32_t off = rd32(raw + STORE_PACK_PATH_MAX);
    uint32_t sz  = rd32(raw + STORE_PACK_PATH_MAX + 4);
    if (sz > STORE_PACK_MAX_ASSET_SIZE) return false;
    if (off < h->dataOffset || off > h->totalSize) return false;
    if ((uint64_t) off + sz > (uint64_t) h->totalSize) return false;
    if ((uint64_t) off + sz > (uint64_t) h->dataOffset + h->dataSize) return false;
    if (offset) *offset = off;
    if (size) *size = sz;
    return true;
}

int store_pack_lookup(StorePackReadAt rd, void *ctx, const StorePackHeader *h, const uint8_t *hashTable,
                      const char *rel, uint32_t *offset, uint32_t *size) {
    if (!rd || !h || !hashTable || !rel || !store_pack_rel_ok(rel)) return -1;
    uint32_t buckets = h->hashBuckets;
    uint32_t mask    = buckets - 1;
    uint32_t b       = store_pack_hash(rel) & mask;
    for (uint32_t probe = 0; probe < buckets; probe++) {
        uint32_t slot = rd16(hashTable + (size_t) b * 2u);
        if (slot == STORE_PACK_HASH_EMPTY) return 0;
        if (slot >= h->fileCount) return -1;
        char path[STORE_PACK_PATH_MAX];
        uint32_t off = 0, sz = 0;
        if (!read_record(rd, ctx, h, slot, path, &off, &sz)) return -1;
        if (strcmp(path, rel) == 0) {
            if (offset) *offset = off;
            if (size) *size = sz;
            return 1;
        }
        b = (b + 1) & mask;
    }
    return -1;
}

static bool hash_chain_has(const StorePackHeader *h, const uint8_t *table, const char *rel, uint32_t ordinal) {
    uint32_t mask = h->hashBuckets - 1;
    uint32_t b    = store_pack_hash(rel) & mask;
    for (uint32_t probe = 0; probe < h->hashBuckets; probe++) {
        uint32_t slot = rd16(table + (size_t) b * 2u);
        if (slot == STORE_PACK_HASH_EMPTY) return false;
        if (slot >= h->fileCount) return false;
        if (slot == ordinal) return true;
        b = (b + 1) & mask;
    }
    return false;
}

bool store_pack_validate(StorePackReadAt rd, void *ctx, const StorePackHeader *h, uint8_t *hashOut,
                         uint32_t hashCap) {
    if (!rd || !h || !hashOut || hashCap < h->hashBuckets * 2u || h->hashSize > hashCap) return false;
    if (!store_pack_read_hash_table(rd, ctx, h, hashOut, hashCap)) return false;
    uint32_t used = 0;
    for (uint32_t i = 0; i < h->hashBuckets; i++) {
        uint32_t slot = rd16(hashOut + (size_t) i * 2u);
        if (slot == STORE_PACK_HASH_EMPTY) continue;
        if (slot >= h->fileCount) return false;
        used++;
    }
    if (used != h->fileCount) return false;

    const uint32_t BATCH = 16; // 16 records per index read: 2176 bytes on the stack
    uint8_t raw[BATCH * STORE_PACK_RECORD_SIZE];
    char prev[STORE_PACK_PATH_MAX];
    prev[0] = '\0';
    uint64_t expectedOffset = h->dataOffset;
    uint64_t end            = (uint64_t) h->dataOffset + h->dataSize;
    for (uint32_t first = 0; first < h->fileCount; first += BATCH) {
        uint32_t n = h->fileCount - first;
        if (n > BATCH) n = BATCH;
        uint64_t pos = (uint64_t) h->indexOffset + (uint64_t) first * h->recordSize;
        if (pos + (uint64_t) n * h->recordSize > h->totalSize) return false;
        if (!rd(ctx, (uint32_t) pos, raw, n * h->recordSize)) return false;
        for (uint32_t k = 0; k < n; k++) {
            const uint8_t *rec = raw + (size_t) k * h->recordSize;
            size_t len = 0;
            while (len < STORE_PACK_PATH_MAX && rec[len] != 0) len++;
            if (len == 0 || len >= STORE_PACK_PATH_MAX) return false;
            char path[STORE_PACK_PATH_MAX];
            memcpy(path, rec, len);
            path[len] = '\0';
            if (!store_pack_rel_ok(path)) return false;
            for (size_t i = len + 1; i < STORE_PACK_PATH_MAX; i++)
                if (rec[i] != 0) return false;
            if (prev[0] && strcmp(path, prev) <= 0) return false;
            uint32_t off = rd32(rec + STORE_PACK_PATH_MAX);
            uint32_t sz  = rd32(rec + STORE_PACK_PATH_MAX + 4);
            if (sz > STORE_PACK_MAX_ASSET_SIZE) return false;
            if ((uint64_t) off != expectedOffset) return false;
            if ((uint64_t) off + sz > end) return false;
            expectedOffset += sz;
            if (!hash_chain_has(h, hashOut, path, first + k)) return false;
            memcpy(prev, path, len + 1);
        }
    }
    return expectedOffset == end && prev[0] != '\0';
}

static bool chunk_matches(StorePackReadAt rd, void *ctx, const StorePackHeader *h, uint32_t chunk) {
    uint8_t digest[32];
    if (chunk >= h->chunkCount) return false;
    if (!rd(ctx, h->manifestOffset + chunk * 32u, digest, 32)) return false;
    uint64_t start = (uint64_t) h->indexOffset + (uint64_t) chunk * h->chunkSize;
    if (start >= h->totalSize) return false;
    uint64_t end = start + h->chunkSize;
    if (end > h->totalSize) end = h->totalSize; // the final chunk can be shorter
    uint32_t left = (uint32_t) (end - start);
    uint32_t off  = (uint32_t) start;
    Sha256 sha;
    sha256_init(sha);
    uint8_t buf[8192];
    while (left > 0) {
        uint32_t want = left < (uint32_t) sizeof(buf) ? left : (uint32_t) sizeof(buf);
        if (!rd(ctx, off, buf, want)) return false;
        sha256_update(sha, buf, want);
        off += want;
        left -= want;
    }
    uint8_t got[32];
    sha256_final(sha, got);
    return memcmp(got, digest, 32) == 0;
}

bool store_pack_check_chunk(StorePackReadAt rd, void *ctx, const StorePackHeader *h, uint32_t chunk) {
    return rd && ctx && h && chunk_matches(rd, ctx, h, chunk);
}

int store_pack_resume_offset(StorePackReadAt rd, void *ctx, uint32_t expectedSize, uint32_t partSize,
                             uint32_t *resumeOut, StorePackHeader *headerOut) {
    if (resumeOut) *resumeOut = 0;
    if (headerOut) memset(headerOut, 0, sizeof(*headerOut));
    if (partSize > expectedSize) return -1;
    if (partSize < STORE_PACK_HEADER_SIZE || !rd || !ctx) return 1;
    uint8_t raw[STORE_PACK_HEADER_SIZE];
    if (!rd(ctx, 0, raw, sizeof(raw))) return 1;
    StorePackHeader h;
    if (!store_pack_header_parse(raw, &h)) return 1;
    if (h.totalSize != expectedSize) return 1;
    if (headerOut) *headerOut = h;
    if (partSize <= h.indexOffset) return 1;
    uint64_t complete = ((uint64_t) partSize - h.indexOffset) / h.chunkSize;
    if (complete > h.chunkCount) complete = h.chunkCount;
    // A complete chunk range never includes the final short chunk unless the file is complete.
    if (partSize < expectedSize && complete >= h.chunkCount) complete = h.chunkCount - 1;
    uint32_t checked = 0;
    for (uint64_t i = complete; i > 0 && checked < 4; i--) {
        if (chunk_matches(rd, ctx, &h, (uint32_t) (i - 1))) {
            uint64_t resume = (uint64_t) h.indexOffset + i * h.chunkSize;
            if (resume > expectedSize) resume = expectedSize;
            if (resumeOut) *resumeOut = (uint32_t) resume;
            return 1;
        }
        checked++;
    }
    return 1;
}
