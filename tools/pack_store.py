#!/usr/bin/env python3
"""Build the store asset pack that is stored in the repository.

The plugin embeds its own page code and data files (store.js, store.css,
store-adapter.js, store-integration.js, title_videos, reviews). Every other file
under shop/ninja/store/ (original eShop styles, scripts, messages and templates,
Nintendo images/banners/icons/video covers, archived metadata and video list) is
written to store-pack/wiiu-eshop-store.pack.

The plugin downloads that file once from its raw GitHub URL on the main branch and
extracts it to sd:/wiiu/wiiu-eshop/store/. Commit the pack in the repository so the
raw URL works. Only wiiu-eshop.wps is uploaded to GitHub releases; users only copy
wiiu-eshop.wps to their SD card.

If the repository owner, name, branch or pack path changes, update HOST, REPO,
BRANCH and PACK_REL below, then run this tool again and rebuild the plugin.

Usage:
    python3 tools/pack_store.py           # write the pack and src/store_pack_data.h
    python3 tools/pack_store.py --check   # verify the pack and header are current
"""
import hashlib
import os
import re
import struct
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
STORE = ROOT / "shop" / "ninja" / "store"
PACK_REL = "store-pack/wiiu-eshop-store.pack"
PACK = ROOT / PACK_REL
HEADER = ROOT / "src" / "store_pack_data.h"

HOST = "raw.githubusercontent.com"
REPO = "Bob-Bobbinson-Bob/The-Wii-U-eShop"
BRANCH = "main"
ASSET_NAME = "wiiu-eshop-store.pack"
URL_PATH = "/%s/%s/%s" % (REPO, BRANCH, PACK_REL)
MAGIC = b"WUEPK001"

# Project-owned files served from inside the plugin. They are not in the pack.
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

# Runtime files that must exist in the generated pack.
REQUIRED_PACK = [
    "css/minified/index.css",
    "meta/index.json",
    "meta/d/00.json",
    "data/videos.json",
]


def fail(message):
    sys.stderr.write("error: %s\n" % message)
    raise SystemExit(1)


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


def collect():
    files = []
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
            files.append((rel, path))
    files.sort(key=lambda item: item[0].encode("ascii"))
    return files


def validate(files):
    rels = {rel for rel, _ in files}
    for rel in REQUIRED_PACK:
        if rel not in rels:
            fail("missing required pack file: shop/ninja/store/%s" % rel)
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


def build_pack(out_path, files):
    digest = hashlib.sha256()
    total = 0

    def write(data):
        nonlocal total
        out.write(data)
        digest.update(data)
        total += len(data)

    with open(out_path, "wb") as out:
        write(MAGIC)
        for rel, path in files:
            data = path.read_bytes()
            rel_bytes = rel.encode("ascii")
            if len(rel_bytes) > 65535 or len(data) > 0xFFFFFFFF:
                fail("file is too large for the pack format: %s" % rel)
            write(struct.pack("<H", len(rel_bytes)))
            write(rel_bytes)
            write(struct.pack("<I", len(data)))
            write(data)
        write(struct.pack("<H", 0))
    return total, digest.hexdigest()


def header_text(size, sha256, count):
    return """// Generated by tools/pack_store.py -- do not edit by hand.
#pragma once
#include <stdint.h>

// Store pack file stored in the repository (not a release asset) for the files the plugin does not embed.
#define STORE_PACK_HOST "%s"
#define STORE_PACK_PATH "%s"
#define STORE_PACK_MAGIC "%s"
#define STORE_PACK_SIZE %dULL
#define STORE_PACK_SHA256 "%s"
#define STORE_PACK_FILES %d
""" % (HOST, URL_PATH, MAGIC.decode("ascii"), size, sha256, count)


def file_sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def read_header():
    if not HEADER.is_file():
        return None
    text = HEADER.read_text(encoding="utf-8")
    values = {}
    for key in ("STORE_PACK_HOST", "STORE_PACK_PATH", "STORE_PACK_SIZE", "STORE_PACK_SHA256", "STORE_PACK_FILES"):
        match = re.search(r'^#define %s\s+"?([^"\n]+)"?' % key, text, re.M)
        value = match.group(1).strip() if match else None
        if value and value.endswith("ULL"):
            value = value[:-3]
        values[key] = value
    return values


def check_stored_pack():
    expected = read_header()
    if expected is None:
        fail("missing %s (run python3 tools/pack_store.py)" % HEADER.relative_to(ROOT))
    if expected.get("STORE_PACK_HOST") != HOST or expected.get("STORE_PACK_PATH") != URL_PATH:
        fail("src/store_pack_data.h has an old pack URL; run python3 tools/pack_store.py")
    if not PACK.is_file():
        fail("missing %s (commit the store pack from the repository)" % PACK.relative_to(ROOT))
    size = PACK.stat().st_size
    sha256 = file_sha256(PACK)
    if expected.get("STORE_PACK_SIZE") != str(size) or expected.get("STORE_PACK_SHA256") != sha256:
        fail("%s does not match src/store_pack_data.h" % PACK.relative_to(ROOT))
    print("store pack check OK (source store tree not present): %s bytes, sha256 %s" % (size, sha256))
    return 0


def main():
    check = "--check" in sys.argv[1:]
    if any(arg != "--check" for arg in sys.argv[1:]):
        fail("usage: pack_store.py [--check]")

    if check and not STORE.is_dir():
        return check_stored_pack()

    files = collect()
    validate(files)

    if check:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_pack = Path(tmp) / ASSET_NAME
            size, sha256 = build_pack(tmp_pack, files)
        expected = read_header()
        if expected is None:
            fail("missing %s (run python3 tools/pack_store.py)" % HEADER.relative_to(ROOT))
        want = {
            "STORE_PACK_HOST": HOST,
            "STORE_PACK_PATH": URL_PATH,
            "STORE_PACK_SIZE": str(size),
            "STORE_PACK_SHA256": sha256,
            "STORE_PACK_FILES": str(len(files)),
        }
        stale = [key for key, value in want.items() if expected.get(key) != value]
        if stale:
            fail("store_pack_data.h is stale (%s); run python3 tools/pack_store.py" % ", ".join(stale))
        if not PACK.is_file():
            fail("missing %s (run python3 tools/pack_store.py)" % PACK.relative_to(ROOT))
        if PACK.stat().st_size != size or file_sha256(PACK) != sha256:
            fail("%s does not match the current store files; run python3 tools/pack_store.py" % PACK.relative_to(ROOT))
        print("store pack check OK: %d files, %d bytes, sha256 %s" % (len(files), size, sha256))
        return 0

    PACK.parent.mkdir(parents=True, exist_ok=True)
    tmp_pack = PACK.with_name(PACK.name + ".tmp")
    size, sha256 = build_pack(tmp_pack, files)
    tmp_pack.replace(PACK)
    HEADER.write_text(header_text(size, sha256, len(files)), encoding="ascii")
    print("store pack: %d files, %d bytes, sha256 %s" % (len(files), size, sha256))
    print("  pack:   %s" % PACK.relative_to(ROOT))
    print("  header: %s" % HEADER.relative_to(ROOT))
    print("  embedded safe files: %s" % ", ".join(sorted(SAFE_FILES)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
