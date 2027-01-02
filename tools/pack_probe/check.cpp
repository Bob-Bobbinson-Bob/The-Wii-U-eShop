// Host probe for the indexed store packs (no Wii U needed).
// Checks the shared parser/validator/lookup/resume code against the real packs, reads every
// asset through its pack and compares it byte-for-byte with shop/ninja/store, tests missing
// and invalid paths, cross-pack isolation, corrupted packs and manifest resume offsets, and
// prints measured timings and lookup I/O counts.
//
// Built and run by tools/pack_probe/check.sh.
#include "store_pack_data.h"
#include "store_pack_format.h"
#include "sha256.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { fprintf(stderr, "FAIL "); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); failures++; } } while (0)

struct FileCtx {
    FILE *f;
};

static bool file_read(void *ctx, uint32_t off, void *out, uint32_t len) {
    FILE *f = ((FileCtx *) ctx)->f;
    if (fseek(f, (long) off, SEEK_SET) != 0) return false;
    return fread(out, 1, len, f) == len;
}

struct CountCtx {
    FILE *f;
    uint64_t calls = 0, bytes = 0, maxLen = 0;
};

static bool count_read(void *ctx, uint32_t off, void *out, uint32_t len) {
    CountCtx *c = (CountCtx *) ctx;
    c->calls++;
    c->bytes += len;
    if (len > c->maxLen) c->maxLen = len;
    return file_read(c, off, out, len);
}

static bool sha_file(const char *path, char out[65], double *mbps) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    Sha256 sha;
    sha256_init(sha);
    uint8_t buf[65536];
    size_t n;
    uint64_t total = 0;
    auto t0 = std::chrono::steady_clock::now();
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        sha256_update(sha, buf, n);
        total += n;
    }
    auto t1 = std::chrono::steady_clock::now();
    fclose(f);
    sha256_hex(sha, out);
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    if (mbps && ms > 0) *mbps = (double) total / (1024.0 * 1024.0) / (ms / 1000.0);
    return true;
}

struct Pack {
    const char *name, *path, *sha;
    uint32_t size, files, buckets;
};

static FILE *open_header(const Pack &p, StorePackHeader *h) {
    FILE *f = fopen(p.path, "rb");
    if (!f) return nullptr;
    uint8_t raw[STORE_PACK_HEADER_SIZE];
    bool ok = fread(raw, 1, sizeof(raw), f) == sizeof(raw) && store_pack_header_parse(raw, h) &&
              store_pack_header_matches(h, p.size, p.files, p.buckets);
    if (!ok) { fclose(f); return nullptr; }
    return f;
}

static bool validate(const Pack &p, double *msOut = nullptr) {
    StorePackHeader h;
    FILE *f = open_header(p, &h);
    if (!f) return false;
    FileCtx fc{f};
    std::vector<uint8_t> hash(h.hashBuckets * 2u);
    auto t0 = std::chrono::steady_clock::now();
    bool ok = store_pack_validate(file_read, &fc, &h, hash.data(), (uint32_t) hash.size());
    auto t1 = std::chrono::steady_clock::now();
    fclose(f);
    if (msOut) *msOut = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return ok;
}

static bool validate_path(const char *path, const Pack &p) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t raw[STORE_PACK_HEADER_SIZE];
    StorePackHeader h;
    bool ok = fread(raw, 1, sizeof(raw), f) == sizeof(raw) && store_pack_header_parse(raw, &h) &&
              store_pack_header_matches(&h, p.size, p.files, p.buckets);
    if (ok) {
        FileCtx fc{f};
        std::vector<uint8_t> hash(h.hashBuckets * 2u);
        ok = store_pack_validate(file_read, &fc, &h, hash.data(), (uint32_t) hash.size());
    }
    fclose(f);
    return ok;
}

// Reads a file from a pack with a lookup and streaming 8 KiB reads (like the local server).
static bool read_asset(const Pack &p, const StorePackHeader &h, const std::vector<uint8_t> &hash, const char *rel,
                       std::vector<uint8_t> *out, CountCtx *count = nullptr) {
    FILE *f = fopen(p.path, "rb");
    if (!f) return false;
    FileCtx fc{f};
    CountCtx local{};
    CountCtx *rc = count ? count : &local;
    rc->f = f;
    uint32_t off = 0, size = 0;
    int r = store_pack_lookup(count_read, rc, &h, hash.data(), rel, &off, &size);
    if (r != 1) { fclose(f); return false; }
    out->resize(size);
    uint32_t done = 0;
    while (done < size) {
        uint32_t want = size - done;
        if (want > 8192) want = 8192;
        if (!file_read(&fc, off + done, out->data() + done, want)) { fclose(f); return false; }
        done += want;
    }
    fclose(f);
    return true;
}

static bool load_hash(const Pack &p, StorePackHeader *h, std::vector<uint8_t> *hash) {
    FILE *f = open_header(p, h);
    if (!f) return false;
    hash->resize(h->hashBuckets * 2u);
    FileCtx fc{f};
    bool ok = store_pack_read_hash_table(file_read, &fc, h, hash->data(), (uint32_t) hash->size());
    fclose(f);
    return ok;
}

static bool write_copy_prefix(const char *src, const char *dst, uint32_t bytes) {
    FILE *in = fopen(src, "rb");
    FILE *out = fopen(dst, "wb");
    if (!in || !out) { if (in) fclose(in); if (out) fclose(out); return false; }
    uint8_t buf[65536];
    uint32_t left = bytes;
    bool ok = true;
    while (left > 0) {
        uint32_t want = left < sizeof(buf) ? left : (uint32_t) sizeof(buf);
        size_t n = fread(buf, 1, want, in);
        if (n != want || fwrite(buf, 1, n, out) != n) { ok = false; break; }
        left -= (uint32_t) n;
    }
    fclose(in);
    fclose(out);
    return ok;
}

static bool flip_byte(const char *path, uint32_t off) {
    FILE *f = fopen(path, "r+b");
    if (!f) return false;
    if (fseek(f, (long) off, SEEK_SET) != 0) { fclose(f); return false; }
    int ch = fgetc(f);
    if (ch == EOF || fseek(f, (long) off, SEEK_SET) != 0) { fclose(f); return false; }
    bool ok = fputc(ch ^ 0x5A, f) != EOF;
    fclose(f);
    return ok;
}

int main() {
    const Pack core{"core", "store-pack/wiiu-eshop-core.pack", STORE_CORE_SHA256, (uint32_t) STORE_CORE_SIZE,
                    STORE_CORE_FILES, STORE_CORE_HASH_BUCKETS};
    const Pack art{"art", "store-pack/wiiu-eshop-art.pack", STORE_ART_SHA256, (uint32_t) STORE_ART_SIZE,
                   STORE_ART_FILES, STORE_ART_HASH_BUCKETS};
    printf("core: %u files, %u bytes, %u hash buckets (%u bytes RAM)\n", core.files, core.size, core.buckets,
           core.buckets * 2u);
    printf("art : %u files, %u bytes, %u hash buckets (%u bytes RAM)\n", art.files, art.size, art.buckets,
           art.buckets * 2u);

    // Full SHA-256 of the real packs.
    for (const Pack &p : {core, art}) {
        char hex[65];
        double mbps = 0;
        bool ok = sha_file(p.path, hex, &mbps);
        CHECK(ok, "%s pack cannot be read", p.name);
        if (ok) {
            CHECK(strcmp(hex, p.sha) == 0, "%s pack SHA-256 mismatch", p.name);
            printf("%s SHA-256 OK (%s) at %.1f MB/s (host)\n", p.name, hex, mbps);
        }
        double ms = 0;
        bool v = validate(p, &ms);
        CHECK(v, "%s pack validation failed", p.name);
        printf("%s validation OK in %.2f ms (header, hash table, all index records, all hash chains)\n", p.name, ms);
    }

    StorePackHeader ch, ah;
    std::vector<uint8_t> chash, ahash;
    CHECK(load_hash(core, &ch, &chash), "cannot load core hash table");
    CHECK(load_hash(art, &ah, &ahash), "cannot load art hash table");

    // Sample runtime mappings used by the local server.
    struct Map {
        const Pack *p;
        const char *rel;
    };
    const Map maps[] = {
            {&core, "index.html"},
            {&core, "css/minified/index.css"},
            {&core, "meta/index.json"},
            {&core, "data/videos.json"},
            {&core, "image/placeholder/place_icon_wii_u.png"},
            {&core, "image/placeholder/place_icon_movie.png"},
            {&art, "art/000500001010e600.jpg"},
    };
    for (const Map &m : maps) {
        uint32_t off = 0, size = 0;
        FILE *f = fopen(m.p->path, "rb");
        CountCtx cc{f};
        int r = f ? store_pack_lookup(count_read, &cc, m.p == &core ? &ch : &ah, m.p == &core ? chash.data() : ahash.data(),
                                      m.rel, &off, &size) : 0;
        if (f) fclose(f);
        CHECK(r == 1 && size > 0, "mapping %s missing from %s pack", m.rel, m.p->name);
        CHECK(cc.calls <= 8 && cc.maxLen <= STORE_PACK_RECORD_SIZE,
              "%s lookup read too much (%llu calls, %llu bytes)", m.rel, (unsigned long long) cc.calls,
              (unsigned long long) cc.bytes);
    }

    // Negative paths.
    {
        FILE *f = fopen(core.path, "rb");
        CountCtx cc{f};
        uint32_t off = 0, size = 0;
        CHECK(f && store_pack_lookup(count_read, &cc, &ch, chash.data(), "this-file-does-not-exist.txt", &off, &size) == 0,
              "missing core asset must return 0");
        CHECK(f && store_pack_lookup(count_read, &cc, &ch, chash.data(), "art/000500001010e600.jpg", &off, &size) == 0,
              "artwork path must not be in core pack");
        CHECK(f && store_pack_lookup(count_read, &cc, &ch, chash.data(), "archive-thumbs/0000000000000000000000000000000000000000000000000000000000000000.jpg",
                                     &off, &size) == 0, "archive thumbnail path must not be in core pack");
        CHECK(f && store_pack_lookup(count_read, &cc, &ch, chash.data(), "../secret", &off, &size) == -1,
              "invalid path must be refused");
        if (f) fclose(f);
        f = fopen(art.path, "rb");
        CountCtx ac{f};
        CHECK(f && store_pack_lookup(count_read, &ac, &ah, ahash.data(), "image/placeholder/place_icon_wii_u.png", &off, &size) == 0,
              "core placeholder must not be in art pack");
        CHECK(f && store_pack_lookup(count_read, &ac, &ah, ahash.data(), "index.html", &off, &size) == 0,
              "core index must not be in art pack");
        if (f) fclose(f);
    }

    // Every asset from stdin ("C rel" or "A rel"): lookup in its pack, verify bytes, and ensure it is
    // absent from the other pack.
    char line[512];
    uint64_t countC = 0, countA = 0, mismatches = 0;
    double lookupMs = 0;
    uint64_t lookupCalls = 0, lookupBytes = 0, lookupMax = 0;
    while (fgets(line, sizeof(line), stdin)) {
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (len < 3 || (line[0] != 'C' && line[0] != 'A') || line[1] != ' ') continue;
        const char *rel = line + 2;
        const bool isCore = line[0] == 'C';
        const Pack &p = isCore ? core : art;
        const StorePackHeader &h = isCore ? ch : ah;
        const std::vector<uint8_t> &hash = isCore ? chash : ahash;
        const Pack &other = isCore ? art : core;
        const StorePackHeader &oh = isCore ? ah : ch;
        const std::vector<uint8_t> &ohash = isCore ? ahash : chash;
        if (isCore) countC++;
        else countA++;

        std::vector<uint8_t> fromPack, fromDisk;
        FILE *f = fopen(p.path, "rb");
        CountCtx cc{f};
        auto t0 = std::chrono::steady_clock::now();
        bool got = f && store_pack_lookup(count_read, &cc, &h, hash.data(), rel, nullptr, nullptr) == 1;
        auto t1 = std::chrono::steady_clock::now();
        lookupMs += std::chrono::duration<double, std::milli>(t1 - t0).count();
        lookupCalls += cc.calls;
        lookupBytes += cc.bytes;
        if (cc.maxLen > lookupMax) lookupMax = cc.maxLen;
        if (f) fclose(f);
        if (!got || !read_asset(p, h, hash, rel, &fromPack)) {
            mismatches++;
            if (mismatches <= 5) fprintf(stderr, "FAIL cannot read %s from %s pack\n", rel, p.name);
            continue;
        }
        FILE *sf = fopen((std::string("shop/ninja/store/") + rel).c_str(), "rb");
        if (sf) {
            fseek(sf, 0, SEEK_END);
            long sz = ftell(sf);
            fseek(sf, 0, SEEK_SET);
            fromDisk.resize((size_t) (sz > 0 ? sz : 0));
            if (sz > 0 && fread(fromDisk.data(), 1, fromDisk.size(), sf) != fromDisk.size()) fromDisk.clear();
            fclose(sf);
        }
        if (fromDisk != fromPack) {
            mismatches++;
            if (mismatches <= 5) fprintf(stderr, "FAIL %s bytes differ from shop/ninja/store\n", rel);
        }
        // Absent from the other pack.
        FILE *of = fopen(other.path, "rb");
        CountCtx oc{of};
        bool wrong = of && store_pack_lookup(count_read, &oc, &oh, ohash.data(), rel, nullptr, nullptr) != 0;
        if (of) fclose(of);
        if (wrong) {
            mismatches++;
            if (mismatches <= 5) fprintf(stderr, "FAIL %s also found in %s pack\n", rel, other.name);
        }
    }
    CHECK(countC == core.files, "core file count %llu != %u", (unsigned long long) countC, core.files);
    CHECK(countA == art.files, "art file count %llu != %u", (unsigned long long) countA, art.files);
    CHECK(mismatches == 0, "%llu asset checks failed", (unsigned long long) mismatches);
    uint64_t totalLookups = countC + countA;
    printf("served %llu assets from packs (%llu core, %llu art), byte-for-byte match with source: %s\n",
           (unsigned long long) totalLookups, (unsigned long long) countC, (unsigned long long) countA,
           mismatches ? "FAILED" : "OK");
    if (totalLookups > 0)
        printf("lookup: %.4f ms average (host), %.2f index reads, %.1f bytes read per asset (max %llu bytes); "
               "data streamed in 8 KiB chunks\n",
               lookupMs / (double) totalLookups, (double) lookupCalls / (double) totalLookups,
               (double) lookupBytes / (double) totalLookups, (unsigned long long) lookupMax);

    // Corrupted and incomplete pack checks on temporary copies.
    const char *tmp = "/tmp/wiiu-eshop-pack-probe.tmp";
    for (const Pack &p : {core, art}) {
        StorePackHeader hdr;
        FILE *hf = open_header(p, &hdr);
        CHECK(hf != nullptr, "%s header parse failed", p.name);
        if (hf) fclose(hf);

        // Bad magic / bad header fields.
        uint8_t raw[STORE_PACK_HEADER_SIZE];
        FILE *f = fopen(p.path, "rb");
        CHECK(f && fread(raw, 1, sizeof(raw), f) == sizeof(raw), "cannot read %s header", p.name);
        if (f) fclose(f);
        raw[0] ^= 0xFF;
        CHECK(!store_pack_header_parse(raw, &hdr), "%s corrupt magic accepted", p.name);

        // Truncated copy must fail validation (the server also checks the file size first).
        uint32_t truncBytes = hdr.indexOffset + hdr.indexSize / 2u;
        CHECK(truncBytes < p.size, "%s index larger than expected", p.name);
        CHECK(write_copy_prefix(p.path, tmp, truncBytes), "cannot write temp copy for %s", p.name);
        {
            FILE *tf = fopen(tmp, "rb");
            FileCtx fc{tf};
            if (tf) {
                std::vector<uint8_t> hash(hdr.hashBuckets * 2u);
                CHECK(!store_pack_validate(file_read, &fc, &hdr, hash.data(), (uint32_t) hash.size()),
                      "%s truncated pack accepted", p.name);
            }
            if (tf) fclose(tf);
        }

        // Corrupt an index byte, the hash table, and a manifest byte.
        CHECK(write_copy_prefix(p.path, tmp, p.size), "cannot copy %s", p.name);
        CHECK(flip_byte(tmp, hdr.indexOffset + 5), "cannot corrupt %s index", p.name);
        CHECK(!validate_path(tmp, p), "%s corrupt index accepted", p.name);

        CHECK(write_copy_prefix(p.path, tmp, p.size), "cannot copy %s", p.name);
        CHECK(flip_byte(tmp, hdr.hashOffset + 3), "cannot corrupt %s hash table", p.name);
        CHECK(!validate_path(tmp, p), "%s corrupt hash table accepted", p.name);

        // Data-chunk verification (the server checks the 1 MiB manifest chunk of every served
        // asset lazily): a flipped data byte passes index-only validation but fails the chunk
        // SHA-256, including for the final short chunk of the artwork pack.
        {
            const char *sample = strcmp(p.name, "core") == 0 ? "index.html" : "art/000500001010e600.jpg";
            uint32_t sampleOff = 0, sampleSize = 0;
            std::vector<uint8_t> hash(hdr.hashBuckets * 2u);
            FILE *sf = fopen(p.path, "rb");
            FileCtx sfc{sf};
            bool got = sf && store_pack_read_hash_table(file_read, &sfc, &hdr, hash.data(), (uint32_t) hash.size()) &&
                       store_pack_lookup(file_read, &sfc, &hdr, hash.data(), sample, &sampleOff, &sampleSize) == 1 &&
                       sampleSize > 0;
            if (sf) fclose(sf);
            CHECK(got, "%s sample asset %s lookup failed", p.name, sample);
            if (got) {
                uint32_t chunkIdx = (sampleOff - hdr.indexOffset) / STORE_PACK_CHUNK_SIZE;
                sf = fopen(p.path, "rb");
                FileCtx fc{sf};
                CHECK(sf && store_pack_check_chunk(file_read, &fc, &hdr, chunkIdx),
                      "%s good data chunk %u failed", p.name, chunkIdx);
                CHECK(sf && store_pack_check_chunk(file_read, &fc, &hdr, hdr.chunkCount - 1u),
                      "%s final chunk %u failed", p.name, hdr.chunkCount - 1u);
                if (sf) fclose(sf);
                CHECK(write_copy_prefix(p.path, tmp, p.size), "cannot copy %s for data test", p.name);
                CHECK(flip_byte(tmp, sampleOff), "cannot flip %s data byte", p.name);
                CHECK(validate_path(tmp, p), "%s data flip unexpectedly failed index validation", p.name);
                FILE *tf = fopen(tmp, "rb");
                FileCtx tfc{tf};
                CHECK(!(tf && store_pack_check_chunk(file_read, &tfc, &hdr, chunkIdx)),
                      "%s corrupted data chunk %u accepted", p.name, chunkIdx);
                if (tf) fclose(tf);
                printf("%s data-chunk check OK (corrupt byte rejected lazily)\n", p.name);
            }
        }

        // Manifest resume: keep 3 full chunks plus a torn tail, expect the offset at 3 chunks.
        uint32_t chunk = STORE_PACK_CHUNK_SIZE;
        uint32_t partSize = hdr.indexOffset + 3u * chunk + 777u;
        if (partSize > p.size - 100) partSize = hdr.indexOffset + 2u * chunk + 777u;
        uint32_t k = (partSize - hdr.indexOffset) / chunk;
        CHECK(write_copy_prefix(p.path, tmp, partSize), "cannot write %s partial", p.name);
        {
            FILE *tf = fopen(tmp, "rb");
            FileCtx fc{tf};
            uint32_t resume = 12345;
            int rr = tf ? store_pack_resume_offset(file_read, &fc, p.size, partSize, &resume, nullptr) : -99;
            CHECK(rr == 1 && resume == hdr.indexOffset + k * chunk,
                  "%s resume expected %u got %u (rr %d)", p.name, hdr.indexOffset + k * chunk, resume, rr);
            if (tf) fclose(tf);
        }
        // Corrupt the last complete chunk: resume must fall back one chunk.
        CHECK(flip_byte(tmp, hdr.indexOffset + (k - 1u) * chunk + 128u), "cannot corrupt %s chunk", p.name);
        {
            FILE *tf = fopen(tmp, "rb");
            FileCtx fc{tf};
            uint32_t resume = 0;
            int rr = tf ? store_pack_resume_offset(file_read, &fc, p.size, partSize, &resume, nullptr) : -99;
            CHECK(rr == 1 && resume == hdr.indexOffset + (k - 1u) * chunk,
                  "%s corrupted-tail resume expected %u got %u (rr %d)", p.name,
                  hdr.indexOffset + (k - 1u) * chunk, resume, rr);
            if (tf) fclose(tf);
        }
        // Oversized partial is refused.
        {
            FILE *tf = fopen(tmp, "rb");
            FileCtx fc{tf};
            uint32_t resume = 0;
            int rr = tf ? store_pack_resume_offset(file_read, &fc, p.size, p.size + 1u, &resume, nullptr) : -99;
            CHECK(rr == -1, "%s oversized partial must return -1", p.name);
            if (tf) fclose(tf);
        }
        // Partial pack prefix (header + index + hash + 4 payload chunks): the index/hash are
        // before the data, so a running artwork download can already be validated and its
        // downloaded chunks served. Chunks past the prefix and a corrupted data byte fail.
        {
            uint32_t prefixSize = hdr.indexOffset + 4u * STORE_PACK_CHUNK_SIZE;
            CHECK(prefixSize < p.size, "%s too small for prefix test", p.name);
            CHECK(write_copy_prefix(p.path, tmp, prefixSize), "cannot write %s prefix", p.name);
            FILE *tf = fopen(tmp, "rb");
            FileCtx fc{tf};
            std::vector<uint8_t> hash(hdr.hashBuckets * 2u);
            bool indexOk = tf && store_pack_validate(file_read, &fc, &hdr, hash.data(), (uint32_t) hash.size());
            CHECK(indexOk, "%s partial prefix index validation failed", p.name);
            if (indexOk) {
                uint8_t rec[STORE_PACK_RECORD_SIZE];
                bool gotRec = file_read(&fc, hdr.indexOffset, rec, sizeof(rec));
                char firstRel[STORE_PACK_PATH_MAX];
                size_t plen = 0;
                while (gotRec && plen < STORE_PACK_PATH_MAX - 1u && rec[plen] != 0) { firstRel[plen] = (char) rec[plen]; plen++; }
                firstRel[plen] = '\0';
                uint32_t off = 0, size = 0;
                bool found = gotRec && plen > 0 &&
                             store_pack_lookup(file_read, &fc, &hdr, hash.data(), firstRel, &off, &size) == 1 &&
                             size > 0 && off >= hdr.dataOffset && (uint64_t) off + size <= prefixSize;
                CHECK(found, "%s first asset not available in partial prefix", p.name);
                CHECK(tf && store_pack_check_chunk(file_read, &fc, &hdr, 0), "%s prefix chunk 0 failed", p.name);
                CHECK(tf && store_pack_check_chunk(file_read, &fc, &hdr, 3), "%s prefix chunk 3 failed", p.name);
                CHECK(!(tf && store_pack_check_chunk(file_read, &fc, &hdr, 4)), "%s chunk past prefix accepted", p.name);
                // Last index record is beyond the downloaded prefix.
                bool gotLast = file_read(&fc, hdr.indexOffset + (hdr.fileCount - 1u) * hdr.recordSize, rec, sizeof(rec));
                uint32_t lastOff = gotLast ? ((uint32_t) rec[STORE_PACK_PATH_MAX] | ((uint32_t) rec[STORE_PACK_PATH_MAX + 1] << 8) |
                                               ((uint32_t) rec[STORE_PACK_PATH_MAX + 2] << 16) | ((uint32_t) rec[STORE_PACK_PATH_MAX + 3] << 24)) : 0;
                CHECK(gotLast && lastOff > prefixSize, "%s last asset unexpectedly inside prefix", p.name);
            }
            if (tf) fclose(tf);
            if (indexOk) {
                CHECK(flip_byte(tmp, hdr.indexOffset + 2u * STORE_PACK_CHUNK_SIZE + 100u), "cannot corrupt %s prefix chunk", p.name);
                tf = fopen(tmp, "rb");
                FileCtx cfc{tf};
                CHECK(!(tf && store_pack_check_chunk(file_read, &cfc, &hdr, 2)), "%s corrupt prefix chunk accepted", p.name);
                CHECK(tf && store_pack_check_chunk(file_read, &cfc, &hdr, 3), "%s good prefix chunk 3 failed", p.name);
                if (tf) fclose(tf);
            }
            // Artwork pack: both artwork classes must be servable from a prefix, not only the
            // first file. The archived cover lives in the early chunks; the catalogue icon is
            // near the end of the same pack.
            if (strcmp(p.name, "art") == 0) {
                char coverRel[STORE_PACK_PATH_MAX];
                coverRel[0] = '\0';
                FILE *ff = fopen(p.path, "rb");
                uint8_t rec[STORE_PACK_RECORD_SIZE];
                bool got = ff && fseek(ff, (long) hdr.indexOffset, SEEK_SET) == 0 && fread(rec, 1, sizeof(rec), ff) == sizeof(rec);
                if (ff) fclose(ff);
                if (got) {
                    size_t n = 0;
                    while (n < STORE_PACK_PATH_MAX - 1u && rec[n] != 0) { coverRel[n] = (char) rec[n]; n++; }
                    coverRel[n] = '\0';
                }
                CHECK(got && strncmp(coverRel, "archive-thumbs/", 15) == 0, "art pack first asset is not an archived cover");
                const char *samples[2] = {coverRel, "art/000500001010e600.jpg"};
                for (int si = 0; si < 2; si++) {
                    const char *rel = samples[si];
                    uint32_t so = 0, ss = 0;
                    FILE *sf = fopen(p.path, "rb");
                    FileCtx sfc{sf};
                    std::vector<uint8_t> sh(hdr.hashBuckets * 2u);
                    bool found = sf && store_pack_read_hash_table(file_read, &sfc, &hdr, sh.data(), (uint32_t) sh.size()) &&
                                 store_pack_lookup(file_read, &sfc, &hdr, sh.data(), rel, &so, &ss) == 1 && ss > 0;
                    if (sf) fclose(sf);
                    CHECK(found, "art partial sample %s lookup failed", rel);
                    if (!found) continue;
                    uint32_t firstCh = (so - hdr.indexOffset) / hdr.chunkSize;
                    uint32_t lastCh = (uint32_t) (((uint64_t) so + ss - 1u - hdr.indexOffset) / hdr.chunkSize);
                    uint64_t end64 = (uint64_t) hdr.indexOffset + (uint64_t) (lastCh + 1u) * hdr.chunkSize;
                    uint32_t end = end64 > p.size ? p.size : (uint32_t) end64;
                    CHECK(write_copy_prefix(p.path, tmp, end), "cannot write art partial prefix for %s", rel);
                    sf = fopen(tmp, "rb");
                    FileCtx pfc{sf};
                    std::vector<uint8_t> ph(hdr.hashBuckets * 2u);
                    bool pidx = sf && store_pack_validate(file_read, &pfc, &hdr, ph.data(), (uint32_t) ph.size());
                    CHECK(pidx, "art partial prefix index invalid for %s", rel);
                    if (pidx) {
                        uint32_t po = 0, ps = 0;
                        bool ok = store_pack_lookup(file_read, &pfc, &hdr, ph.data(), rel, &po, &ps) == 1 &&
                                  po == so && ps == ss && (uint64_t) po + ps <= (uint64_t) end;
                        CHECK(ok, "art partial prefix cannot serve %s", rel);
                        CHECK(sf && store_pack_check_chunk(file_read, &pfc, &hdr, lastCh),
                              "art partial chunk %u for %s failed", lastCh, rel);
                        if (lastCh + 1u < hdr.chunkCount)
                            CHECK(!(sf && store_pack_check_chunk(file_read, &pfc, &hdr, lastCh + 1u)),
                                  "art chunk past prefix accepted for %s", rel);
                    }
                    if (sf) fclose(sf);
                    printf("art partial asset OK: %s (chunks %u..%u, prefix %u bytes)\n", rel, firstCh, lastCh, end);
                }
            }
            printf("%s partial-prefix checks OK (index valid before data is complete)\n", p.name);
        }
        remove(tmp);
        printf("%s corrupt/incomplete/resume checks OK\n", p.name);
    }

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all pack probe checks passed\n");
    return 0;
}
