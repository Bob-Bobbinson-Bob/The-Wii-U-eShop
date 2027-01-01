#!/usr/bin/env python3
"""Give every title in the built-in NUS catalogue its real eShop artwork.

The public nus-info dump (dantheman827.github.io/nus-info) keeps the JSON the Wii U eShop
itself served for each title, including Nintendo's own `icon_url`: the square app icon the
console uses on the Wii U Menu. That image exists for every title Nintendo ever listed, so
the store can show real art instead of the generated colour/initials tiles.

This script downloads each icon, shrinks it to the size the store page has room for, and

  * writes the images to data/nus_art/<title id>.jpg,
  * writes data/nus_art.json (where each icon came from and its size),
  * adds {"icon": "/ninja/art/<title id>.jpg", "icon_shape": "square"} to the matching
    entries of data/nus_catalog_{usa,eur,jpn}.json and removes it from titles that have no
    art, so the page never asks for an image the plugin cannot answer.

Usage (from the project folder):

    python3 tools/build_nus_art.py --download          # everything (about 25 MB of icons)
    python3 tools/build_nus_art.py --download --limit 40   # a quick sample

Re-running is cheap: an icon already in data/nus_art is kept. The nus-info JSON is cached
under .cache/nus-info (only downloaded again with --download).

Resizing needs one of: Pillow (`python3 -m pip install pillow`) or macOS `sips`. The images
are already square, so the result is a straight scale.

The artwork belongs to Nintendo; it is downloaded here, not invented. See
docs/NUS_CATALOGUE.md.
"""
import argparse
import concurrent.futures
import json
import os
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA = os.path.join(ROOT, "data")
ART_DIR = os.path.join(DATA, "nus_art")
MANIFEST = os.path.join(DATA, "nus_art.json")
CACHE = os.path.join(ROOT, ".cache", "nus-info")
NUSINFO = "https://dantheman827.github.io/nus-info/"
REGIONS = [
    ("usa", "complete-wup-us.json"),
    ("eur", "complete-wup-gb.json"),
    ("jpn", "complete-wup-jp.json"),
]
# Size and quality measured against the page: a tile is 150x150, so a 112 px icon is
# scaled up 1.34x and keeps the plugin bundle around 8 MB for all three regions.
SIZE = 112
QUALITY = 42
MAX_DOWNLOAD = 1 << 20      # one 128x128 JPEG; anything near this is not an icon
THREADS = 8

_tls = threading.local()


def tls_context():
    if not hasattr(_tls, "context"):
        # The legacy Nintendo CDN serves an incomplete CA chain (same reason as
        # tools/download_archive_thumbnails.py). The requested host is fixed and the
        # response is checked for the JPEG signature before it is used.
        _tls.context = ssl._create_unverified_context()
    return _tls.context


def fetch(url, timeout=40):
    req = urllib.request.Request(url, headers={
        "User-Agent": "The Wii U Eshop catalogue artwork",
        "Accept": "application/json,image/jpeg",
        "Accept-Encoding": "identity",
    })
    with urllib.request.urlopen(req, timeout=timeout, context=tls_context()) as r:
        return r.read(), r.headers.get("Content-Type", "")


def load_json_cached(rel, quiet=False):
    """Fetch one nus-info JSON into .cache/nus-info; None when the site has no such page."""
    path = os.path.join(CACHE, rel)
    if os.path.exists(path):
        with open(path, "rb") as f:
            raw = f.read()
        return json.loads(raw) if raw else None
    os.makedirs(os.path.dirname(path) or CACHE, exist_ok=True)
    if not quiet:
        sys.stderr.write("downloading %s%s\n" % (NUSINFO, rel))
    try:
        raw, _ = fetch(NUSINFO + rel)
    except urllib.error.HTTPError as error:
        if error.code == 404:
            with open(path, "wb"):
                pass
            return None
        raise
    with open(path, "wb") as f:
        f.write(raw)
    return json.loads(raw)


def load_metadata(region_file):
    return load_json_cached(region_file) or {}


LANG = {"usa": "us", "eur": "gb", "jpn": "jp"}
OTHER_LANG = ["us", "gb", "jp"]


def per_title(tid, region):
    """The eShop page JSON of one title, for titles missing from the region dump."""
    order = [LANG[region]] + [l for l in OTHER_LANG if l != LANG[region]]
    for lang in order:
        doc = load_json_cached("titles/%s-%s.json" % (tid, lang), quiet=True)
        if doc and doc.get("icon_url"):
            return doc
    return None


def catalogs():
    out = {}
    for region, _ in REGIONS:
        path = os.path.join(DATA, "nus_catalog_%s.json" % region)
        with open(path, "r", encoding="utf-8") as f:
            out[region] = json.load(f)
    return out


def title_id(item):
    d = item.get("download") or {}
    return str(d.get("title_id", "")).lower()


def valid_jpeg(path):
    try:
        if os.path.getsize(path) < 128 or os.path.getsize(path) > 64 << 10:
            return False
        with open(path, "rb") as f:
            return f.read(3) == b"\xff\xd8\xff"
    except OSError:
        return False


def resize_pillow(src, dst):
    from PIL import Image
    im = Image.open(src)
    im.load()
    im = im.convert("RGB")
    if im.size != (SIZE, SIZE):
        im = im.resize((SIZE, SIZE), Image.LANCZOS)
    im.save(dst, "JPEG", quality=QUALITY, optimize=True, progressive=False,
            subsampling=2)
    return True


def resize_sips(src, dst):
    cmd = ["sips", "-z", str(SIZE), str(SIZE), "--setProperty", "format", "jpeg",
           "--setProperty", "formatOptions", str(QUALITY), src, "--out", dst]
    r = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return r.returncode == 0 and valid_jpeg(dst)


def have_pillow():
    try:
        import PIL  # noqa: F401
        return True
    except ImportError:
        return False


RESIZE = resize_pillow if have_pillow() else resize_sips


# Nintendo's own icon database: the same 128x128 icon the Wii U Menu draws, for titles the
# eShop dump no longer lists. Format and keys: wiiubrew.org/wiki/Nn_idbe.rpl
IDBE = "https://idbe-wup.cdn.nintendo.net/icondata/%02X/%s.idbe"
IDBE_IV = "a46987ae47d82bb4fa8abc0450285fa4"
IDBE_KEYS = [
    "4ab9a40e146975a84bb1b4f3ecefc47b",
    "90a0bb1e0e864ae87d13a6a03d28c9b8",
    "ffbb57c14e98ec6975b384fcf40786b5",
    "80923799b41f36a6a75fb8b48c95f66f",
]


def idbe_icon(tid):
    """Fetch and decrypt one .idbe file; returns the TGA bytes inside it."""
    raw, _ = fetch(IDBE % ((int(tid, 16) >> 8) & 0xFF, tid.upper()))
    if len(raw) < 0x2060 or raw[0] != 0 or raw[1] > 3:
        raise ValueError("not an .idbe file (%d bytes)" % len(raw))
    with tempfile.NamedTemporaryFile(suffix=".enc", delete=False) as enc:
        enc.write(raw[2:])
        enc_path = enc.name
    dec_path = enc_path + ".dec"
    try:
        r = subprocess.run(["openssl", "enc", "-d", "-aes-128-cbc", "-K", IDBE_KEYS[raw[1]],
                            "-iv", IDBE_IV, "-nopad", "-in", enc_path, "-out", dec_path],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if r.returncode != 0:
            raise ValueError("openssl could not decrypt the icon")
        with open(dec_path, "rb") as f:
            data = f.read()
    finally:
        for p in (enc_path, dec_path):
            try:
                os.remove(p)
            except OSError:
                pass
    if data[0x40:0x44] != b"\xc0\xc0\xc0\xc0" or data[0x20:0x28] != bytes.fromhex(tid):
        raise ValueError("unexpected .idbe content")
    tga = data[0x2050:]
    if len(tga) < 18 or tga[2] not in (2, 10) or tga[16] not in (24, 32):
        raise ValueError("unexpected icon image")
    return tga


def make_icon(tid, url):
    """Download one eShop icon and store it at the size the page shows."""
    os.makedirs(ART_DIR, exist_ok=True)
    dst = os.path.join(ART_DIR, tid + ".jpg")
    if valid_jpeg(dst):
        return tid, "cached", os.path.getsize(dst)
    last = None
    for attempt in range(5):
        try:
            if url:
                raw, _ = fetch(url)
                if len(raw) < 128 or len(raw) > MAX_DOWNLOAD or raw[:3] != b"\xff\xd8\xff":
                    raise ValueError("not an icon JPEG (%d bytes)" % len(raw))
                suffix = ".jpg"
            else:
                raw = idbe_icon(tid)      # no eShop page left: Nintendo's icon database
                suffix = ".tga"
            fd, tmp_src = tempfile.mkstemp(suffix=suffix)
            os.close(fd)
            tmp_dst = dst + ".part"
            try:
                with open(tmp_src, "wb") as f:
                    f.write(raw)
                if not RESIZE(tmp_src, tmp_dst):
                    raise ValueError("could not resize the icon")
                os.replace(tmp_dst, dst)
            finally:
                for p in (tmp_src, tmp_dst):
                    try:
                        os.remove(p)
                    except OSError:
                        pass
            return tid, "downloaded", os.path.getsize(dst)
        except (OSError, ValueError, urllib.error.URLError, TimeoutError) as error:
            last = error
            if attempt < 4:
                time.sleep((0.5, 1, 2, 4)[attempt])
    return tid, "failed: %s" % last, 0


def write_manifest(entries):
    doc = {
        "version": 1,
        "size": SIZE,
        "quality": QUALITY,
        "note": "Nintendo eShop icons downloaded by tools/build_nus_art.py; "
                "tools/gen_web_assets.py embeds them.",
        "titles": {tid: n for tid, n in sorted(entries.items())},
    }
    with open(MANIFEST, "w", encoding="utf-8") as f:
        json.dump(doc, f, separators=(",", ":"), sort_keys=True)
        f.write("\n")


def apply_to_catalogs(docs, have):
    """Point each catalogue entry at its icon, and only where the file really exists."""
    changed = 0
    for region, doc in docs.items():
        touched = 0
        for item in doc.get("items", []):
            tid = title_id(item)
            if tid in have:
                want = {"icon": "/ninja/art/%s.jpg" % tid, "icon_shape": "square"}
            else:
                want = {}
            for key in ("icon", "icon_shape"):
                if key in want:
                    if item.get(key) != want[key]:
                        item[key] = want[key]
                        touched += 1
                elif key in item:
                    del item[key]
                    touched += 1
        if touched:
            with open(os.path.join(DATA, "nus_catalog_%s.json" % region), "w",
                      encoding="utf-8") as f:
                json.dump(doc, f, ensure_ascii=False, separators=(",", ":"))
                f.write("\n")
        with_art = sum(1 for i in doc.get("items", []) if "icon" in i)
        print("%-4s %4d titles, %d with artwork%s" %
              (region.upper(), len(doc.get("items", [])), with_art,
               "" if not touched else " (%d fields changed)" % touched))
        changed += touched
    return changed


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--limit", type=int, default=0, help="only fetch this many missing icons")
    ap.add_argument("--download", action="store_true",
                    help="download the nus-info JSON again instead of using the cache")
    args = ap.parse_args()

    if args.download:
        for _, name in REGIONS:
            try:
                os.remove(os.path.join(CACHE, name))
            except OSError:
                pass

    docs = catalogs()
    meta = {region: load_metadata(name) for region, name in REGIONS}

    # title id -> icon URL, over every region's catalogue (a title can be listed twice).
    wanted = {}
    names = {}
    lookup = {}
    for region, doc in docs.items():
        for item in doc.get("items", []):
            tid = title_id(item)
            if not tid:
                continue
            names.setdefault(tid, item.get("name", ""))
            url = ((meta[region].get(tid) or {}).get("icon_url")) or ""
            if url:
                wanted[tid] = url
            else:
                lookup.setdefault(tid, region)

    # The region dump only lists titles the eShop still showed; older ones keep their own
    # page JSON under titles/, which has the same icon_url.
    missing_meta = []
    if lookup:
        print("looking up %d titles that are not in the region dump" % len(lookup))
        with concurrent.futures.ThreadPoolExecutor(max_workers=THREADS) as pool:
            futures = {pool.submit(per_title, tid, region): tid for tid, region in lookup.items()}
            done = 0
            for fut in concurrent.futures.as_completed(futures):
                tid = futures[fut]
                done += 1
                doc = fut.result()
                if doc:
                    wanted[tid] = doc["icon_url"]
                else:
                    missing_meta.append((lookup[tid], tid, names.get(tid, "")))
                if done % 200 == 0 or done == len(lookup):
                    print("  %d/%d" % (done, len(lookup)))
    if missing_meta:
        print("%d titles have no eShop page; trying Nintendo's icon database" % len(missing_meta))
        for _, tid, _ in missing_meta:
            wanted[tid] = ""
        missing_meta = []

    if not wanted:
        sys.stderr.write("no catalogue entry has an eShop icon URL\n")
        return 1

    todo = sorted(tid for tid in wanted if not valid_jpeg(os.path.join(ART_DIR, tid + ".jpg")))
    if args.limit:
        todo = todo[:args.limit]
    print("%d titles with artwork, %d to download, %d without metadata" %
          (len(wanted), len(todo), len(missing_meta)))

    results = {}
    failed = 0
    if todo:
        with concurrent.futures.ThreadPoolExecutor(max_workers=THREADS) as pool:
            futures = {pool.submit(make_icon, tid, wanted[tid]): tid for tid in todo}
            done = 0
            for fut in concurrent.futures.as_completed(futures):
                tid, how, size = fut.result()
                done += 1
                if size:
                    results[tid] = size
                else:
                    failed += 1
                    sys.stderr.write("warning %s: %s\n" % (tid, how))
                if done % 100 == 0 or done == len(todo):
                    print("  %d/%d" % (done, len(todo)))

    # Include icons that were already on disk from an earlier run.
    have = {}
    for tid in wanted:
        path = os.path.join(ART_DIR, tid + ".jpg")
        if valid_jpeg(path):
            have[tid] = os.path.getsize(path)
    write_manifest(have)
    apply_to_catalogs(docs, have)

    total = sum(have.values())
    print("%d icons, %.1f MB on disk (avg %d bytes)" %
          (len(have), total / 1048576.0, total // max(1, len(have))))
    if missing_meta:
        print("%d catalogue entries have no eShop metadata (they keep generated art):" % len(missing_meta))
        for region, tid, name in missing_meta[:10]:
            print("  %s %s %s" % (region, tid, name))
    if failed:
        print("%d downloads failed; run again to retry them" % failed)
    return 0


if __name__ == "__main__":
    sys.exit(main())
