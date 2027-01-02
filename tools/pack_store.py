#!/usr/bin/env python3
"""Build the two indexed store asset packs that are stored in the repository.

The plugin embeds its own page code and data files (store.js, store.css,
store-adapter.js, store-integration.js, title_videos, reviews). Every other file
under shop/ninja/store/ is split into two indexed packs:

  store-pack/wiiu-eshop-core.pack   page files, CSS, JS, metadata, messages,
                                    banners and icons (everything needed to open
                                    and navigate the store)
  store-pack/wiiu-eshop-art.pack    art/ (catalogue icons) and archive-thumbs/
                                    (archived video covers)

Each pack is a single file with this little-endian layout:

  header     64 bytes, magic "WUEPK002" and 14 uint32 fields
  manifest   one SHA-256 per 1 MiB chunk of the payload (index + hash + data)
  index      fixed 136-byte records sorted by path:
               char path[128] (NUL padded), uint32 data offset, uint32 size
  hash table uint16 entry ordinals (0xFFFF empty), open addressing, FNV-1a hash
  data       the file bytes, one after another in index order

The manifest lets an interrupted download keep only the chunks that still match
the pack, and the hash table lets the Wii U local server find a file with one
hash table read and one record read. Nothing is extracted to the SD card.

The plugin downloads the packs once from their raw GitHub URLs on the main
branch. Commit both packs in the repository so the raw URLs work. Only
wiiu-eshop.wps is uploaded to GitHub releases; users only copy wiiu-eshop.wps to
their SD card.

If the repository owner, name, branch or pack paths change, update HOST, REPO,
BRANCH and PACK_REL below, then run this tool again and rebuild the plugin.

Usage:
    python3 tools/pack_store.py           # write both packs and src/store_pack_data.h
    python3 tools/pack_store.py --check   # verify the packs and header are current
"""
import hashlib
import os
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
STORE = ROOT / "shop" / "ninja" / "store"
PACK_DIR_REL = "store-pack"
CORE_PACK_REL = PACK_DIR_REL + "/wiiu-eshop-core.pack"
ART_PACK_REL = PACK_DIR_REL + "/wiiu-eshop-art.pack"
CORE_PACK = ROOT / CORE_PACK_REL
ART_PACK = ROOT / ART_PACK_REL
OLD_PACK = ROOT / PACK_DIR_REL / "wiiu-eshop-store.pack"
HEADER = ROOT / "src" / "store_pack_data.h"

HOST = "raw.githubusercontent.com"
REPO = "Bob-Bobbinson-Bob/The-Wii-U-eShop"
BRANCH = "main"
CORE_URL_PATH = "/%s/%s/%s" % (REPO, BRANCH, CORE_PACK_REL)
ART_URL_PATH = "/%s/%s/%s" % (REPO, BRANCH, ART_PACK_REL)

MAGIC = b"WUEPK002"
HEADER_SIZE = 64
PATH_MAX = 128
RECORD_SIZE = PATH_MAX + 8
CHUNK_SIZE = 1024 * 1024
MAX_ASSET_SIZE = 16 * 1024 * 1024
MAX_FILES = 65535
HASH_EMPTY = 0xFFFF
HEADER_FMT = "<8s14I"
HEADER_FIELDS = (
    "total_size", "file_count", "record_size", "chunk_size", "chunk_count",
    "manifest_offset", "manifest_size", "index_offset", "index_size",
    "hash_offset", "hash_size", "hash_buckets", "data_offset", "data_size",
)
assert struct.calcsize(HEADER_FMT) == HEADER_SIZE
assert RECORD_SIZE == 136

# Project-owned files served from inside the plugin. They are not in the packs.
SAFE_FILES = {
    "store.js",
    "store.css",
    "js/store-adapter.js",
    "js/store-integration.js",
    "data/title_videos.json",
    "data/reviews.json",
}

# The URL paths where the plugin must serve those embedded files.
SAFE_EMBEDDED_PATHS = {
    "store.js": "/ninja/store/store.js",
    "store.css": "/ninja/store/store.css",
    "js/store-adapter.js": "/ninja/store/js/store-adapter.js",
    "js/store-integration.js": "/ninja/store/js/store-integration.js",
    "data/title_videos.json": "/title-videos.json",
    "data/reviews.json": "/reviews.json",
}

# Files that must be in the core pack: the store cannot open or list titles without them.
REQUIRED_CORE = [
    "index.html",
    "css/minified/index.css",
    "meta/index.json",
    "meta/d/00.json",
    "meta/home.json",
    "data/videos.json",
    "banners/",
    "image/",
    "message/",
    "template/",
]

# Artwork folders that go into the artwork pack (everything else goes into core).
ART_PREFIXES = ("art/", "archive-thumbs/")

# Runtime thumbnail placeholders that must stay in the core pack.
REQUIRED_PLACEHOLDERS = [
    "image/placeholder/place_icon_wii_u.png",
    "image/placeholder/place_icon_movie.png",
]


def fail(message):
    sys.stderr.write("error: %s\n" % message)
    raise SystemExit(1)


def align64(value):
    return (value + 63) & ~63


def safe_rel(rel):
    if not rel or len(rel) > 120 or rel[0] in "./":
        return False
    for ch in rel:
        if not (ch.isalnum() or ch in "._-/"):
            return False
    for part in rel.split("/"):
        if not part or part.startswith("."):
            return False
    return True


def fnv1a(path):
    h = 2166136261
    for byte in path.encode("ascii"):
        h ^= byte
        h = (h * 16777619) & 0xFFFFFFFF
    return h


def collect():
    core, art = [], []
    for dirpath, dirnames, filenames in os.walk(STORE):
        dirnames.sort()
        for name in sorted(filenames):
            if name == ".DS_Store" or name.startswith("._"):
                continue
            path = Path(dirpath) / name
            rel = path.relative_to(STORE).as_posix()
            if rel in SAFE_FILES:
                continue
            if not safe_rel(rel):
                fail("unsupported path in store folder: %r" % rel)
            size = path.stat().st_size
            if size > MAX_ASSET_SIZE:
                fail("file is too large for the pack format: %s (%d bytes)" % (rel, size))
            if rel.startswith(ART_PREFIXES):
                art.append((rel, path, size))
            else:
                core.append((rel, path, size))
    key = lambda item: item[0].encode("ascii")
    core.sort(key=key)
    art.sort(key=key)
    return core, art


def validate(core, art):
    core_rels = {rel for rel, _, _ in core}
    art_rels = {rel for rel, _, _ in art}
    if not core:
        fail("the core pack has no files")
    if not art:
        fail("the artwork pack has no files")
    for rel in REQUIRED_CORE:
        if rel.endswith("/"):
            if not any(r.startswith(rel) for r in core_rels):
                fail("core pack has no files under %s" % rel)
        elif rel not in core_rels:
            fail("missing required core file: shop/ninja/store/%s" % rel)
    for rel in REQUIRED_PLACEHOLDERS:
        if rel not in core_rels:
            fail("missing required core placeholder: shop/ninja/store/%s" % rel)
    for rel in core_rels:
        if rel.startswith(ART_PREFIXES):
            fail("artwork file in the core pack: %s" % rel)
    for rel in art_rels:
        if not rel.startswith(ART_PREFIXES):
            fail("non-artwork file in the artwork pack: %s" % rel)
    for rel in sorted(SAFE_FILES):
        if not (STORE / rel).is_file():
            fail("missing embedded store file: shop/ninja/store/%s" % rel)
    cpp = ROOT / "src" / "web_assets.cpp"
    if not cpp.is_file():
        fail("missing src/web_assets.cpp (run python3 tools/gen_web_assets.py)")
    embedded = cpp.read_text(encoding="utf-8", errors="replace")
    for rel, url in sorted(SAFE_EMBEDDED_PATHS.items()):
        if ('{"%s",' % url) not in embedded:
            fail("embedded asset %s (%s) is missing from src/web_assets.cpp; run python3 tools/gen_web_assets.py" % (url, rel))
    for sub, minimum in (("art", 1), ("archive-thumbs", 1), ("banners", 1), ("image", 1)):
        dirpath = STORE / sub
        count = sum(1 for _ in dirpath.rglob("*") if _.is_file()) if dirpath.is_dir() else 0
        if count < minimum:
            fail("shop/ninja/store/%s has no files (run tools/build_nus_art.py and tools/gen_web_assets.py first)" % sub)
    # Every asset belongs to exactly one pack.
    all_rels = core_rels | art_rels
    if core_rels & art_rels:
        fail("asset in both packs: %s" % sorted(core_rels & art_rels)[0])
    total_files = sum(1 for _ in STORE.rglob("*") if _.is_file() and _.name != ".DS_Store" and not _.name.startswith("._"))
    if len(all_rels) + len(SAFE_FILES) != total_files:
        fail("store folder has %d files but the packs and embedded list hold %d" % (total_files, len(all_rels) + len(SAFE_FILES)))


def layout(file_count, data_size):
    buckets = 2
    while buckets < file_count * 2:
        buckets <<= 1
    if buckets > 131072:
        fail("too many files for the 16-bit hash table (%d)" % file_count)
    chunk_count = 1
    for _ in range(8):
        manifest_size = chunk_count * 32
        index_offset = align64(HEADER_SIZE + manifest_size)
        index_size = file_count * RECORD_SIZE
        hash_offset = index_offset + index_size
        hash_size = buckets * 2
        data_offset = align64(hash_offset + hash_size)
        total_size = data_offset + data_size
        payload_size = total_size - index_offset
        new_chunk_count = max(1, (payload_size + CHUNK_SIZE - 1) // CHUNK_SIZE)
        if new_chunk_count == chunk_count:
            break
        chunk_count = new_chunk_count
    else:
        fail("pack layout did not settle")
    if total_size > 0xFFFFFFFF:
        fail("pack is too large (over 4 GiB)")
    return {
        "total_size": total_size,
        "file_count": file_count,
        "record_size": RECORD_SIZE,
        "chunk_size": CHUNK_SIZE,
        "chunk_count": chunk_count,
        "manifest_offset": HEADER_SIZE,
        "manifest_size": manifest_size,
        "index_offset": index_offset,
        "index_size": index_size,
        "hash_offset": hash_offset,
        "hash_size": hash_size,
        "hash_buckets": buckets,
        "data_offset": data_offset,
        "data_size": data_size,
    }


def pack_header(info):
    values = [info[name] for name in HEADER_FIELDS]
    return struct.pack(HEADER_FMT, MAGIC, *values)


def build_hash_table(files, buckets):
    table = [HASH_EMPTY] * buckets
    mask = buckets - 1
    for ordinal, (rel, _, _) in enumerate(files):
        b = fnv1a(rel) & mask
        while table[b] != HASH_EMPTY:
            b = (b + 1) & mask
        table[b] = ordinal
    return struct.pack("<%dH" % buckets, *table)


def build_pack(out_path, files):
    if len(files) > MAX_FILES:
        fail("too many files for the pack format (%d)" % len(files))
    data_size = sum(size for _, _, size in files)
    info = layout(len(files), data_size)
    buckets = info["hash_buckets"]

    with open(out_path, "wb") as out:
        out.write(b"\0" * info["index_offset"])  # header + manifest filled below

        records = []
        offset = info["data_offset"]
        for rel, _, size in files:
            name = rel.encode("ascii")
            if len(name) >= PATH_MAX:
                fail("path too long for the pack: %s" % rel)
            records.append(struct.pack("<128sII", name, offset, size))
            offset += size
        if offset != info["total_size"]:
            fail("internal size mismatch")
        out.write(b"".join(records))
        if out.tell() != info["hash_offset"]:
            fail("internal index offset mismatch")
        out.write(build_hash_table(files, buckets))
        if out.tell() > info["data_offset"]:
            fail("internal hash offset mismatch")
        out.write(b"\0" * (info["data_offset"] - out.tell()))
        for rel, path, size in files:
            with open(path, "rb") as f:
                left = size
                while left:
                    chunk = f.read(min(left, 1024 * 1024))
                    if not chunk:
                        fail("file changed while packing: %s" % rel)
                    out.write(chunk)
                    left -= len(chunk)
        if out.tell() != info["total_size"]:
            fail("internal pack size mismatch")

    # Per-chunk SHA-256 over the payload (index + hash table + padding + data).
    manifest = []
    with open(out_path, "rb") as f:
        f.seek(info["index_offset"])
        left = info["total_size"] - info["index_offset"]
        while left:
            want = min(left, CHUNK_SIZE)
            digest = hashlib.sha256()
            got = 0
            while got < want:
                block = f.read(min(want - got, 1024 * 1024))
                if not block:
                    fail("pack ended early while hashing %s" % out_path)
                digest.update(block)
                got += len(block)
            manifest.append(digest.digest())
            left -= want
    if len(manifest) != info["chunk_count"]:
        fail("manifest chunk count mismatch")
    with open(out_path, "r+b") as f:
        f.seek(0)
        f.write(pack_header(info))
        f.seek(info["manifest_offset"])
        f.write(b"".join(manifest))

    sha256 = file_sha256(out_path)
    if os.path.getsize(out_path) != info["total_size"]:
        fail("pack size mismatch after build")
    return info, sha256, len(manifest)


def file_sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def parse_pack_header(text, prefix):
    values = {}
    for key in ("PATH", "SIZE", "SHA256", "FILES", "HASH_BUCKETS"):
        macro = "STORE_%s_%s" % (prefix, key)
        match = re.search(r'^#define %s\s+"?([^"\n]+)"?' % macro, text, re.M)
        if not match:
            fail("src/store_pack_data.h is missing %s" % macro)
        value = match.group(1).strip()
        if value.endswith("ULL"):
            value = value[:-3]
        values[key] = value
    return values


def read_header():
    if not HEADER.is_file():
        return None
    text = HEADER.read_text(encoding="utf-8")
    values = {"HOST": None, "MAGIC": None}
    match = re.search(r'^#define STORE_PACK_HOST\s+"?([^"\n]+)"?', text, re.M)
    if match:
        values["HOST"] = match.group(1).strip()
    match = re.search(r'^#define STORE_PACK_MAGIC\s+"?([^"\n]+)"?', text, re.M)
    if match:
        values["MAGIC"] = match.group(1).strip()
    values["CORE"] = parse_pack_header(text, "CORE")
    values["ART"] = parse_pack_header(text, "ART")
    return values


def parse_header_bytes(raw):
    if len(raw) != HEADER_SIZE:
        fail("pack header is truncated")
    magic = raw[:8]
    if magic != MAGIC:
        fail("bad pack magic %r" % magic)
    nums = struct.unpack("<14I", raw[8:])
    return dict(zip(HEADER_FIELDS, nums))


def check_header_fields(info):
    total = info["total_size"]
    count = info["file_count"]
    if info["record_size"] != RECORD_SIZE:
        fail("bad record size")
    if info["chunk_size"] != CHUNK_SIZE:
        fail("bad chunk size")
    if not (1 <= count <= MAX_FILES):
        fail("bad file count %d" % count)
    if info["manifest_offset"] != HEADER_SIZE:
        fail("bad manifest offset")
    chunks = info["chunk_count"]
    if chunks < 1 or info["manifest_size"] != chunks * 32:
        fail("bad manifest size")
    if info["index_offset"] != align64(HEADER_SIZE + info["manifest_size"]):
        fail("bad index offset")
    if info["index_size"] != count * RECORD_SIZE:
        fail("bad index size")
    if info["hash_offset"] != info["index_offset"] + info["index_size"]:
        fail("bad hash offset")
    buckets = info["hash_buckets"]
    if buckets < 2 or buckets & (buckets - 1) or buckets < count * 2:
        fail("bad hash buckets %d" % buckets)
    if info["hash_size"] != buckets * 2:
        fail("bad hash size")
    if info["data_offset"] != align64(info["hash_offset"] + info["hash_size"]):
        fail("bad data offset")
    if info["data_size"] == 0 or info["data_offset"] + info["data_size"] != total:
        fail("bad data size")
    payload = total - info["index_offset"]
    if chunks != max(1, (payload + CHUNK_SIZE - 1) // CHUNK_SIZE):
        fail("bad chunk count")
    if info["data_offset"] > total:
        fail("data outside pack")


def validate_pack_file(path, expected=None):
    """Validate a pack file: header, index order and bounds, hash table, manifest, SHA-256."""
    if not path.is_file():
        fail("missing pack: %s" % path)
    size = path.stat().st_size
    if size > 0xFFFFFFFF:
        fail("%s is too large" % path)
    with open(path, "rb") as f:
        info = parse_header_bytes(f.read(HEADER_SIZE))
        check_header_fields(info)
        if info["total_size"] != size:
            fail("%s size %d does not match header %d" % (path.name, size, info["total_size"]))
        if expected is not None:
            if expected.get("SIZE") and expected["SIZE"] != str(size):
                fail("%s is stale: size %d, header says %s" % (path.name, size, expected["SIZE"]))
        buckets = info["hash_buckets"]
        f.seek(info["hash_offset"])
        raw_hash = f.read(info["hash_size"])
        if len(raw_hash) != info["hash_size"]:
            fail("%s hash table is truncated" % path.name)
        table = struct.unpack("<%dH" % buckets, raw_hash)
        used = 0
        for slot in table:
            if slot != HASH_EMPTY:
                if slot >= info["file_count"]:
                    fail("%s hash table has bad ordinal %d" % (path.name, slot))
                used += 1
        if used != info["file_count"]:
            fail("%s hash table holds %d entries, index has %d" % (path.name, used, info["file_count"]))
        mask = buckets - 1

        f.seek(info["index_offset"])
        raw_index = f.read(info["index_size"])
        if len(raw_index) != info["index_size"]:
            fail("%s index is truncated" % path.name)
        prev = None
        expected_offset = info["data_offset"]
        for i in range(info["file_count"]):
            rec = raw_index[i * RECORD_SIZE:(i + 1) * RECORD_SIZE]
            name_bytes, offset, fsize = struct.unpack("<128sII", rec)
            nul = name_bytes.find(b"\0")
            if nul <= 0:
                fail("%s record %d has no path" % (path.name, i))
            raw_name = name_bytes[:nul]
            try:
                rel = raw_name.decode("ascii")
            except UnicodeDecodeError:
                fail("%s record %d path is not ASCII" % (path.name, i))
            if not safe_rel(rel) or rel.encode("ascii") != raw_name:
                fail("%s record %d has an unsafe path %r" % (path.name, i, rel))
            if any(name_bytes[nul:]):
                fail("%s record %d has bytes after the path NUL" % (path.name, i))
            if prev is not None and rel.encode("ascii") <= prev.encode("ascii"):
                fail("%s index is not sorted at %s" % (path.name, rel))
            if offset != expected_offset:
                fail("%s record %s offset %d != expected %d" % (path.name, rel, offset, expected_offset))
            if fsize > MAX_ASSET_SIZE:
                fail("%s record %s is too large" % (path.name, rel))
            if offset + fsize > info["data_offset"] + info["data_size"]:
                fail("%s record %s is outside the data area" % (path.name, rel))
            expected_offset += fsize
            # The hash table must find this exact ordinal for this path.
            b = fnv1a(rel) & mask
            found = None
            for _ in range(buckets):
                slot = table[b]
                if slot == HASH_EMPTY:
                    break
                if slot == i:
                    found = i
                    break
                b = (b + 1) & mask
            if found != i:
                fail("%s hash table does not map %s to record %d" % (path.name, rel, i))
            prev = rel
        if expected_offset != info["data_offset"] + info["data_size"]:
            fail("%s index sizes do not cover the data area" % path.name)
        if prev is None:
            fail("%s has no files" % path.name)

        # Manifest: every chunk hash and the whole-file SHA-256.
        f.seek(info["manifest_offset"])
        raw_manifest = f.read(info["manifest_size"])
        if len(raw_manifest) != info["manifest_size"]:
            fail("%s manifest is truncated" % path.name)
        f.seek(info["index_offset"])
        left = info["total_size"] - info["index_offset"]
        idx = 0
        while left:
            want = min(left, CHUNK_SIZE)
            digest = hashlib.sha256()
            got = 0
            while got < want:
                block = f.read(min(want - got, 1024 * 1024))
                if not block:
                    fail("%s ended early in payload" % path.name)
                digest.update(block)
                got += len(block)
            if digest.digest() != raw_manifest[idx * 32:(idx + 1) * 32]:
                fail("%s chunk %d SHA-256 does not match the manifest" % (path.name, idx))
            idx += 1
            left -= want
        if idx != info["chunk_count"]:
            fail("%s manifest chunk count mismatch" % path.name)
    sha256 = file_sha256(path)
    if expected is not None and expected.get("SHA256") and expected["SHA256"] != sha256:
        fail("%s SHA-256 does not match src/store_pack_data.h" % path.name)
    return info, sha256


def header_text(core_info, core_sha, art_info, art_sha):
    return """// Generated by tools/pack_store.py -- do not edit by hand.
#pragma once
#include <stdint.h>

// Two indexed store packs stored in the repository (not release assets) for the files the
// plugin does not embed. The core pack opens the store; the artwork pack adds icons and
// archived video covers. Both are downloaded once from raw.githubusercontent.com.
#define STORE_PACK_HOST "%s"
#define STORE_CORE_PATH "%s"
#define STORE_CORE_SIZE %dULL
#define STORE_CORE_SHA256 "%s"
#define STORE_CORE_FILES %d
#define STORE_CORE_HASH_BUCKETS %d
#define STORE_ART_PATH "%s"
#define STORE_ART_SIZE %dULL
#define STORE_ART_SHA256 "%s"
#define STORE_ART_FILES %d
#define STORE_ART_HASH_BUCKETS %d
#define STORE_PACK_MAGIC "%s"
#define STORE_PACK_RECORD_SIZE %d
#define STORE_PACK_PATH_MAX %d
#define STORE_PACK_CHUNK_SIZE %dU
#define STORE_PACK_MAX_ASSET_SIZE (16U * 1024U * 1024U)
""" % (
        HOST, CORE_URL_PATH, core_info["total_size"], core_sha, core_info["file_count"],
        core_info["hash_buckets"], ART_URL_PATH, art_info["total_size"], art_sha,
        art_info["file_count"], art_info["hash_buckets"], MAGIC.decode("ascii"),
        RECORD_SIZE, PATH_MAX, CHUNK_SIZE,
    )


def check_stored_packs():
    expected = read_header()
    if expected is None:
        fail("missing %s (run python3 tools/pack_store.py)" % HEADER.relative_to(ROOT))
    if expected.get("HOST") != HOST or expected.get("MAGIC") != MAGIC.decode("ascii"):
        fail("src/store_pack_data.h has an old host or magic; run python3 tools/pack_store.py")
    for key, want, path in (("CORE", CORE_URL_PATH, CORE_PACK), ("ART", ART_URL_PATH, ART_PACK)):
        exp = expected[key]
        if exp.get("PATH") != want:
            fail("src/store_pack_data.h has an old %s pack URL; run python3 tools/pack_store.py" % key.lower())
        info, sha = validate_pack_file(path, exp)
        if exp.get("FILES") != str(info["file_count"]) or exp.get("HASH_BUCKETS") != str(info["hash_buckets"]):
            fail("%s does not match src/store_pack_data.h; run python3 tools/pack_store.py" % path.name)
        print("store pack check OK (%s): %d files, %d bytes, %d buckets, sha256 %s"
              % (key.lower(), info["file_count"], info["total_size"], info["hash_buckets"], sha))
    if OLD_PACK.exists():
        fail("old store pack still exists: %s (remove it)" % OLD_PACK.relative_to(ROOT))
    return 0


def main():
    check = "--check" in sys.argv[1:]
    if any(arg != "--check" for arg in sys.argv[1:]):
        fail("usage: pack_store.py [--check]")

    if not STORE.is_dir():
        if check:
            return check_stored_packs()
        fail("missing shop/ninja/store (run tools/build_nus_art.py and tools/gen_web_assets.py first)")

    core, art = collect()
    validate(core, art)

    if check:
        expected = read_header()
        if expected is None:
            fail("missing %s (run python3 tools/pack_store.py)" % HEADER.relative_to(ROOT))
        if expected.get("HOST") != HOST or expected.get("MAGIC") != MAGIC.decode("ascii"):
            fail("src/store_pack_data.h has an old host or magic; run python3 tools/pack_store.py")
        for key, files, want_path, pack_path in (("CORE", core, CORE_URL_PATH, CORE_PACK),
                                                 ("ART", art, ART_URL_PATH, ART_PACK)):
            exp = expected[key]
            if exp.get("PATH") != want_path:
                fail("src/store_pack_data.h has an old %s pack URL; run python3 tools/pack_store.py" % key.lower())
            info, sha = validate_pack_file(pack_path, exp)
            data_size = sum(size for _, _, size in files)
            want_info = layout(len(files), data_size)
            for name in HEADER_FIELDS:
                if info[name] != want_info[name]:
                    fail("%s does not match the current store files (%s); run python3 tools/pack_store.py" % (pack_path.name, name))
            if exp.get("SIZE") != str(info["total_size"]) or exp.get("FILES") != str(len(files)) or \
                    exp.get("HASH_BUCKETS") != str(info["hash_buckets"]) or exp.get("SHA256") != sha:
                fail("src/store_pack_data.h is stale for %s; run python3 tools/pack_store.py" % key.lower())
            # Compare the actual bytes with a fresh pack would be slow; size, layout and SHA-256
            # of the committed pack are checked, and the source file list is validated above.
            print("store pack check OK (%s): %d files, %d bytes, %d buckets, sha256 %s"
                  % (key.lower(), info["file_count"], info["total_size"], info["hash_buckets"], sha))
        if OLD_PACK.exists():
            fail("old store pack still exists: %s (remove it)" % OLD_PACK.relative_to(ROOT))
        return 0

    PACK_DIR = ROOT / PACK_DIR_REL
    PACK_DIR.mkdir(parents=True, exist_ok=True)
    tmp_core = CORE_PACK.with_name(CORE_PACK.name + ".tmp")
    tmp_art = ART_PACK.with_name(ART_PACK.name + ".tmp")
    core_info, core_sha, _ = build_pack(tmp_core, core)
    art_info, art_sha, _ = build_pack(tmp_art, art)
    tmp_core.replace(CORE_PACK)
    tmp_art.replace(ART_PACK)
    if OLD_PACK.exists():
        OLD_PACK.unlink()
    HEADER.write_text(header_text(core_info, core_sha, art_info, art_sha), encoding="ascii")
    print("core pack:   %d files, %d bytes, %d buckets, sha256 %s" % (core_info["file_count"], core_info["total_size"], core_info["hash_buckets"], core_sha))
    print("artwork pack: %d files, %d bytes, %d buckets, sha256 %s" % (art_info["file_count"], art_info["total_size"], art_info["hash_buckets"], art_sha))
    print("  packs:  %s, %s" % (CORE_PACK.relative_to(ROOT), ART_PACK.relative_to(ROOT)))
    print("  header: %s" % HEADER.relative_to(ROOT))
    print("  embedded safe files: %s" % ", ".join(sorted(SAFE_FILES)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
