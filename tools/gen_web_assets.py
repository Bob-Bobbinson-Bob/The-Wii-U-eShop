#!/usr/bin/env python3
"""Embed the store page and the NUS catalogue into the plugin.

The eShop applet is redirected to http://127.0.0.1/ and the plugin answers with
these bytes, so the console needs no PC, no shop_server.py and no internet page
host: it browses its own store and downloads from the NUS CDN.

    python3 tools/build_nus_catalog.py --download   # once, or when the catalogue changes
    python3 tools/build_nus_art.py                  # once: one icon per catalogue title
    python3 tools/gen_web_assets.py                 # writes src/web_assets.{h,cpp}

Every page asset is stored deflated (zlib format) and inflated on the console
when it is requested (see web_serve() in src/local_server.cpp).

Most store front-end files under shop/ninja/store/ are NOT embedded: only the
project-owned page files are (store.js, store.css, js/store-adapter.js,
js/store-integration.js, data/title_videos.json and data/reviews.json). The other
original store files are packed by tools/pack_store.py into store-pack/wiiu-eshop-core.pack
and store-pack/wiiu-eshop-art.pack and downloaded once by the plugin to
sd:/wiiu/wiiu-eshop/store-core.pack and store-art.pack. Embedding them all would add
megabytes to the plugin's loaded .rodata and exhaust Aroma's plugin memory.

The catalogue icons are not embedded either: compiling their 8.8 MB blob into the
plugin made its loaded data about 12 MB, and Aroma then refused to load it ("Failed
to load plugin"). This script copies data/nus_art/<title id>.jpg to
shop/ninja/store/art/ instead, so tools/pack_store.py puts them in the artwork pack
and the plugin answers /ninja/art/<title id>.jpg from
sd:/wiiu/wiiu-eshop/store-art.pack (path art/<title id>.jpg).
"""
import json
import os
import re
import shutil
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT_H = os.path.join(ROOT, "src", "web_assets.h")
OUT_CPP = os.path.join(ROOT, "src", "web_assets.cpp")
ART_SRC = os.path.join(ROOT, "data", "nus_art")
ART_SHIP = os.path.join(ROOT, "shop", "ninja", "store", "art")
STORE_META = os.path.join(ROOT, "shop", "ninja", "store", "meta")
STORE_CATALOG = os.path.join(ROOT, "data", "store_catalog.json")

# Store archived title metadata, packed for the page into one small file (built below from
# shop/ninja/store/meta/*.json and the catalogues): id -> [ns, publisher index, genre index,
# release date, stars, votes, languages index]; "t" holds the three string tables.

# (file on disk, request path, content type)
FILES = [
    ("shop/ninja/wood_index.html", "/ninja/wood_index.html", "text/html; charset=utf-8"),
    ("shop/ninja/css/eshop.css", "/ninja/css/eshop.css", "text/css; charset=utf-8"),
    ("shop/ninja/js/eshop.js", "/ninja/js/eshop.js", "application/javascript; charset=utf-8"),
    ("shop/ninja/js/i18n.js", "/ninja/js/i18n.js", "application/javascript; charset=utf-8"),
    ("shop/favicon.svg", "/favicon.svg", "image/svg+xml"),
    ("shop/ninja/store/store.js", "/ninja/store/store.js", "application/javascript; charset=utf-8"),
    ("shop/ninja/store/store.css", "/ninja/store/store.css", "text/css; charset=utf-8"),
    ("shop/ninja/store/js/store-adapter.js", "/ninja/store/js/store-adapter.js", "application/javascript; charset=utf-8"),
    ("shop/ninja/store/js/store-integration.js", "/ninja/store/js/store-integration.js", "application/javascript; charset=utf-8"),
    ("data/store_catalog.json", "/catalog-store.json", "application/json; charset=utf-8"),
    ("data/title_videos.json", "/title-videos.json", "application/json; charset=utf-8"),
    ("shop/ninja/store/data/reviews.json", "/reviews.json", "application/json; charset=utf-8"),
]

# The inflate buffer must hold the largest embedded file (reviews.json is about 450 KB).
WEB_BUF_SIZE = 0x70000

# Files that ship next to the store page on the SD card (sd:/wiiu/wiiu-eshop/store/data/):
# the archived video list, the title->video map and the critics' reception data.
STORE_DATA_SHIP = [
    (os.path.join(ROOT, "shop", "ninja", "store", "data", "videos.json"), os.path.join(ROOT, "shop", "ninja", "store", "data", "videos.json")),
    (os.path.join(ROOT, "data", "title_videos.json"), os.path.join(ROOT, "shop", "ninja", "store", "data", "title_videos.json")),
    (os.path.join(ROOT, "data", "reviews.json"), os.path.join(ROOT, "shop", "ninja", "store", "data", "reviews.json")),
]

CATALOGS = [
    ("data/nus_catalog_usa.json", "WEB_CATALOG_USA", "USA"),
    ("data/nus_catalog_eur.json", "WEB_CATALOG_EUR", "EUR"),
    ("data/nus_catalog_jpn.json", "WEB_CATALOG_JPN", "JPN"),
]


def deflate(data):
    return zlib.compress(data, 9)


def c_array(name, blob):
    lines = ["static const unsigned char %s[] = {" % name]
    for i in range(0, len(blob), 24):
        chunk = blob[i:i + 24]
        lines.append("    " + "".join("0x%02x," % b for b in chunk))
    lines.append("};")
    return "\n".join(lines)


def build_store_catalog():
    """Build data/store_catalog.json: store metadata, reliable prices and home tiles.

    The page loads this once at startup together with /catalog.json, so the home page never
    waits for the 571 KB meta/index.json or 48 KB meta/home.json on the SD card. Only prices
    recorded in prices.json for USD are kept (price_cents); no price is ever invented.
    """
    out = {"meta": {}, "price": {}, "home": [], "rank": {}, "t": {"p": [], "g": [], "l": []}}
    try:
        index = json.load(open(os.path.join(STORE_META, "index.json"), encoding="utf-8")).get("items", {})
        prices = json.load(open(os.path.join(STORE_META, "prices.json"), encoding="utf-8")).get("by_id", {})
        home = json.load(open(os.path.join(STORE_META, "home.json"), encoding="utf-8")).get("home", [])
        charts = json.load(open(os.path.join(STORE_META, "store.json"), encoding="utf-8")).get("charts", {})
    except Exception as e:
        sys.stderr.write("warning: store metadata not readable (%s); writing an empty store catalogue\n" % e)
        index, prices, home, charts = {}, {}, [], {}
    meta, price, tables = out["meta"], out["price"], out["t"]
    t_idx = {"p": {}, "g": {}, "l": {}}

    def intern(kind, val):
        if not val:
            return -1
        idx = t_idx[kind]
        if val not in idx:
            idx[val] = len(tables[kind])
            tables[kind].append(val)
        return idx[val]

    for path, _, _ in CATALOGS:
        for it in json.load(open(os.path.join(ROOT, path), encoding="utf-8")).get("items", []):
            m = index.get(it.get("id"))
            if not m:
                continue
            meta[it["id"]] = [m.get("ns") or 0, intern("p", m.get("p")), intern("g", m.get("g")),
                               m.get("r") or "", m.get("s") or 0, m.get("v") or 0, intern("l", m.get("langs"))]
            pr = prices.get(str(m.get("ns")))
            if pr and pr.get("currency") == "USD":
                try:
                    v = float(pr.get("raw_value"))
                    if v >= 0:
                        price[it["id"]] = int(round(v * 100))
                except (TypeError, ValueError):
                    pass
    # Home tiles (their directory item lists are fetched from meta/index.json on demand).
    for e in home:
        he = dict(e)
        he.pop("items", None)
        out["home"].append(he)
    # Best-seller rank from the archived real eShop charts (store.json): chart 2 = All Best
    # Sellers, chart 1 = Recent Best Sellers. Only the unfiltered "" list is used; it is a real
    # store order, not a download count. A lower number is more popular; absent = not ranked.
    ns_to_ids = {}
    for iid, m in index.items():
        ns = str(m.get("ns") or "")
        if ns and iid in meta:
            ns_to_ids.setdefault(ns, []).append(iid)
    rank, pos = out["rank"], 0
    for cid in ("2", "1"):
        chart = charts.get(cid) if isinstance(charts, dict) else None
        nsuids = chart.get("") if isinstance(chart, dict) else None
        if not isinstance(nsuids, list):
            continue
        for ns in nsuids:
            pos += 1
            for iid in ns_to_ids.get(str(ns), []):
                if iid not in rank:
                    rank[iid] = pos
    raw = (json.dumps(out, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8")
    with open(STORE_CATALOG, "wb") as f:
        f.write(raw)
    return len(meta), len(price), len(out["home"]), len(rank)


def ship_art():
    """Copy data/nus_art/<title id>.jpg to shop/ninja/store/art/ for the SD card.

    The icons are NOT compiled into the plugin any more: the 8.8 MB blob in the loaded
    .rodata made the plugin too big for Aroma's plugin memory ("Failed to load plugin").
    The plugin serves /ninja/art/<title id>.jpg from the artwork pack (art/<title id>.jpg).
    Returns (count, bytes, copied) or None when an icon is not a JPEG.
    """
    names = sorted(n for n in os.listdir(ART_SRC) if re.fullmatch(r"[0-9a-f]{16}\.jpg", n))
    os.makedirs(ART_SHIP, exist_ok=True)
    total = copied = 0
    for name in names:
        with open(os.path.join(ART_SRC, name), "rb") as f:
            data = f.read()
        if len(data) < 4 or data[:2] != b"\xff\xd8" or data[-2:] != b"\xff\xd9":
            sys.stderr.write("data/nus_art/%s is not a JPEG\n" % name)
            return None
        dst = os.path.join(ART_SHIP, name)
        if (not os.path.exists(dst)) or open(dst, "rb").read() != data:
            shutil.copyfile(os.path.join(ART_SRC, name), dst)
            copied += 1
        total += len(data)
    # Drop icons whose catalogue title is gone, so the SD folder matches the catalogue.
    want = set(names)
    for old in os.listdir(ART_SHIP):
        if re.fullmatch(r"[0-9a-f]{16}\.jpg", old) and old not in want:
            os.remove(os.path.join(ART_SHIP, old))
    return len(names), total, copied


def main():
    pages_only = "--pages-only" in sys.argv[1:]
    if any(arg != "--pages-only" for arg in sys.argv[1:]):
        sys.stderr.write("usage: gen_web_assets.py [--pages-only]\n")
        return 1
    n_meta, n_price, n_home, n_rank = build_store_catalog()
    print("store catalogue: %d titles, %d reliable prices, %d home tiles, %d ranked" % (n_meta, n_price, n_home, n_rank))
    for src, dst in STORE_DATA_SHIP:
        if os.path.abspath(src) == os.path.abspath(dst):
            continue
        if os.path.exists(src):
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            if (not os.path.exists(dst)) or open(src, "rb").read() != open(dst, "rb").read():
                shutil.copyfile(src, dst)
                print("store data: shipped %s -> %s" % (os.path.relpath(src, ROOT), os.path.relpath(dst, ROOT)))
    missing = [p for p, _, _ in FILES + CATALOGS if not os.path.exists(os.path.join(ROOT, p))]
    if missing:
        sys.stderr.write("missing input files:\n  " + "\n  ".join(missing) + "\n"
                         "Run tools/build_nus_catalog.py first for the catalogues.\n")
        return 1
    art_count = art_bytes = art_copied = 0
    if not pages_only:
        if not os.path.isdir(ART_SRC) or not os.listdir(ART_SRC):
            sys.stderr.write("data/nus_art is missing or empty: run tools/build_nus_art.py first "
                             "(it downloads one icon for every catalogue title).\n")
            return 1
        shipped = ship_art()
        if shipped is None or not shipped[0]:
            return 1
        art_count, art_bytes, art_copied = shipped

    entries = []          # (path, mime, array name, gz len, raw len)
    blobs = []            # (array name, deflated bytes)

    for path, url, mime in FILES:
        with open(os.path.join(ROOT, path), "rb") as f:
            raw = f.read()
        gz = deflate(raw)
        name = "W_" + str(len(entries))
        entries.append((url, mime, name, len(gz), len(raw)))
        blobs.append((name, gz))

    # Every SVG the page can ask for: the accent/dark variants are picked in JS.
    img_dir = os.path.join(ROOT, "shop", "ninja", "img")
    for fn in sorted(os.listdir(img_dir)):
        if not fn.endswith(".svg"):
            continue
        with open(os.path.join(img_dir, fn), "rb") as f:
            raw = f.read()
        gz = deflate(raw)
        name = "W_" + str(len(entries))
        entries.append(("/ninja/img/" + fn, "image/svg+xml", name, len(gz), len(raw)))
        blobs.append((name, gz))

    # The store front-end's other files (page, controllers, styles, images, XML messages, metadata)
    # are in the indexed store packs (tools/pack_store.py: store-core.pack or
    # store-art.pack) and served from them by the local server; they are not embedded.

    entries.sort(key=lambda e: e[0])
    max_raw = max(e[4] for e in entries)

    catalogs = []
    for path, symbol, region in CATALOGS:
        with open(os.path.join(ROOT, path), "rb") as f:
            raw = f.read()
        gz = deflate(raw)
        catalogs.append((symbol, region, gz, len(raw)))
        max_raw = max(max_raw, len(raw))

    out = []
    out.append("// Generated by tools/gen_web_assets.py -- do not edit by hand.")
    out.append("// Source: shop/ninja/** and data/nus_catalog_*.json.")
    out.append('#include "web_assets.h"')
    out.append("")
    for name, blob in blobs:
        out.append(c_array(name, blob))
    out.append("")
    for symbol, region, gz, raw_len in catalogs:
        out.append(c_array("W_" + symbol, gz))
    out.append("")
    out.append("const WebAsset WEB_ASSETS[] = {")
    for url, mime, name, gz_len, raw_len in entries:
        out.append('    {"%s", "%s", %s, %d, %d},' % (url, mime, name, gz_len, raw_len))
    out.append("};")
    out.append("const int WEB_ASSET_COUNT = (int) (sizeof(WEB_ASSETS) / sizeof(WEB_ASSETS[0]));")
    out.append("")
    for symbol, region, gz, raw_len in catalogs:
        out.append('const WebAsset %s = {"/catalog/%s.json", "application/json; charset=utf-8", W_%s, %d, %d};'
                   % (symbol, region.lower(), symbol, len(gz), raw_len))
    out.append("")
    if max_raw > WEB_BUF_SIZE:
        sys.stderr.write("largest asset is %d bytes but WEB_BUF_SIZE is %d\n" % (max_raw, WEB_BUF_SIZE))
        return 1
    out.append("const uint32_t WEB_MAX_RAW = %d;" % max_raw)
    out.append("")
    with open(OUT_CPP, "w", encoding="ascii") as f:
        f.write("\n".join(out))

    header = """// Generated by tools/gen_web_assets.py -- do not edit by hand.
#pragma once
#include <stdint.h>

// Inflate target shared by the plugin (src/local_server.cpp). The generator refuses to
// write an asset that does not fit.
#define WEB_BUF_SIZE %d
""" % WEB_BUF_SIZE + """// One store-page file, deflated (zlib format) so the plugin stays small.
struct WebAsset {
    const char *path;           // request path the eShop asks for
    const char *mime;
    const unsigned char *gz;    // zlib stream
    uint32_t gzLen;
    uint32_t rawLen;            // size after inflating
};

extern const WebAsset WEB_ASSETS[];   // sorted by path
extern const int WEB_ASSET_COUNT;

// Built-in NUS catalogue, one per console region.
extern const WebAsset WEB_CATALOG_USA;
extern const WebAsset WEB_CATALOG_EUR;
extern const WebAsset WEB_CATALOG_JPN;

// Largest rawLen above: the inflate buffer must be at least this big.
extern const uint32_t WEB_MAX_RAW;
"""
    with open(OUT_H, "w", encoding="ascii") as f:
        f.write(header)

    gz_total = sum(e[3] for e in entries) + sum(len(c[2]) for c in catalogs)
    print("%d page files + %d catalogues" % (len(entries), len(catalogs)))
    print("page data compressed %d bytes, largest inflated %d bytes" % (gz_total, max_raw))
    print("wrote %s and %s" % (os.path.relpath(OUT_H, ROOT), os.path.relpath(OUT_CPP, ROOT)))
    if not pages_only:
        print("%d game icons for the SD card (%d bytes, %.1f MB; %d copied to %s)"
              % (art_count, art_bytes, art_bytes / 1048576.0, art_copied, os.path.relpath(ART_SHIP, ROOT)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
