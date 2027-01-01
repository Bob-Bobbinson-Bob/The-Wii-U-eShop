#pragma once
/**
 * Indexed store pack format (WUEPK002), shared by the Menu setup thread and the
 * local server in the eShop process. All pack numbers are little-endian; the
 * host is big-endian, so every field is decoded byte by byte.
 *
 * Layout: 64-byte header, SHA-256 manifest for 1 MiB payload chunks, sorted
 * 136-byte index records (path[128], offset, size), a uint16 open-addressing
 * hash table (0xFFFF empty), then the file data. Lookups need one small record
 * read; nothing loads a whole pack into RAM.
 */
#include <stdint.h>

#define STORE_PACK_HEADER_SIZE 64
#define STORE_PACK_RECORD_SIZE 136
#define STORE_PACK_PATH_MAX 128
#ifndef STORE_PACK_CHUNK_SIZE
#define STORE_PACK_CHUNK_SIZE 1048576u
#endif
#define STORE_PACK_HASH_EMPTY 0xFFFFu
#define STORE_PACK_MAX_FILES 65535u
#define STORE_PACK_MAX_BUCKETS 131072u
#ifndef STORE_PACK_MAX_ASSET_SIZE
#define STORE_PACK_MAX_ASSET_SIZE (16u * 1024u * 1024u)
#endif

struct StorePackHeader {
    uint32_t totalSize;
    uint32_t fileCount;
    uint32_t recordSize;
    uint32_t chunkSize;
    uint32_t chunkCount;
    uint32_t manifestOffset;
    uint32_t manifestSize;
    uint32_t indexOffset;
    uint32_t indexSize;
    uint32_t hashOffset;
    uint32_t hashSize;
    uint32_t hashBuckets;
    uint32_t dataOffset;
    uint32_t dataSize;
};

// Reads exactly len bytes at an absolute pack offset. Returns false on a short read or I/O error.
typedef bool (*StorePackReadAt)(void *ctx, uint32_t offset, void *out, uint32_t len);

// Same rules as the local server's store path check: plain relative path below store/.
bool store_pack_rel_ok(const char *rel);

// FNV-1a 32-bit over the ASCII path bytes (same as tools/pack_store.py).
uint32_t store_pack_hash(const char *rel);

// Decode and check the internal consistency of a 64-byte header. No file size needed.
bool store_pack_header_parse(const uint8_t raw[STORE_PACK_HEADER_SIZE], StorePackHeader *out);

// True when the header describes the pack built into this plugin.
bool store_pack_header_matches(const StorePackHeader *h, uint32_t expectedSize, uint32_t expectedFiles,
                               uint32_t expectedBuckets);

// Load the hash table into hashOut (must hold h->hashBuckets * 2 bytes).
bool store_pack_read_hash_table(StorePackReadAt rd, void *ctx, const StorePackHeader *h, uint8_t *hashOut,
                                uint32_t hashCap);

// Full validation: index order, every path, contiguous data bounds, every hash table lookup and
// the hash table size. hashOut must hold h->hashBuckets * 2 bytes.
bool store_pack_validate(StorePackReadAt rd, void *ctx, const StorePackHeader *h, uint8_t *hashOut,
                         uint32_t hashCap);

// 1 = found (offset and size set), 0 = not in the pack, -1 = corrupt index or hash table.
int store_pack_lookup(StorePackReadAt rd, void *ctx, const StorePackHeader *h, const uint8_t *hashTable,
                      const char *rel, uint32_t *offset, uint32_t *size);

// Check one payload chunk (0 .. chunkCount-1) against its SHA-256 in the manifest. A server can
// call this lazily for the chunks an asset touches, so a corrupted data byte is never served.
// (chunkCount includes the final short chunk; it is hashed over its real length.)
bool store_pack_check_chunk(StorePackReadAt rd, void *ctx, const StorePackHeader *h, uint32_t chunk);

// For a partial pack file, find the highest chunk boundary that still matches the manifest.
// Checks the last few complete chunks so a torn write loses at most a few chunks, not the
// whole download. Returns 1 with *resumeOut set (0 = start again), or -1 if partSize is too big.
int store_pack_resume_offset(StorePackReadAt rd, void *ctx, uint32_t expectedSize, uint32_t partSize,
                             uint32_t *resumeOut, StorePackHeader *headerOut);
