#!/usr/bin/env python3
"""Build the store catalogue that ships inside the plugin.

The Wii U eShop only ever listed games that had a digital release.  This script
turns the public nus-info dump (every title the Nintendo Update Server still
serves) into one store catalogue per region, in the same JSON shape the store
page already reads (see shop/catalog.json).

    python3 tools/build_nus_catalog.py --download
    python3 tools/build_nus_catalog.py --nusdb /tmp/nusdb

Output: data/nus_catalog_{usa,eur,jpn}.json.  Those files are the source of
truth for src/web_assets.cpp (tools/gen_web_assets.py embeds them).
"""
import argparse
import json
import os
import re
import sys
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT_DIR = os.path.join(ROOT, "data")
NUSDB_URL = "https://dantheman827.github.io/nus-info/"

# Product code of a Wii U title: WUP-<N|P>-<4 chars>, the last one is the region.
WUP_CODE = re.compile(r"^WUP-[NP]-[A-Z0-9]{4}$")
REGION = {"E": "usa", "P": "eur", "J": "jpn"}
# Language preference for the displayed name (nus-info stores one name per country).
NAME_ORDER = {
    "usa": ["US", "CA", "MX", "GB"],
    "eur": ["GB", "US", "DE", "FR", "ES", "IT", "NL", "PT"],
    "jpn": ["JP", "US", "GB"],
}
# Titles that make a good "featured" row when the region has them.
POPULAR = [
    "Mario Kart 8",
    "Splatoon",
    "Super Mario 3D World",
    "Super Smash Bros. for Wii U",
    "The Legend of Zelda",
    "New Super Mario Bros. U",
    "Donkey Kong Country: Tropical Freeze",
    "Captain Toad",
    "Pikmin 3",
    "Yoshi's Woolly World",
    "Mario Party 10",
    "Super Mario Maker",
]
PALETTE = [
    "#2f6fb5", "#1f8a70", "#b23a48", "#7a4fa3", "#c25e1e", "#3f7f9e",
    "#8a5a2b", "#4b6cb7", "#a02c5a", "#2e8b57", "#5a5f8f", "#b8860b",
]


# The regional nus-info dumps: title id -> name, platform id (163 NES, 164 SNES, 170 N64,
# 168 GBA, 169 DS, 166 TurboGrafx-16, 171 Wii, 30/124/125 Wii U), icon and eShop data.
# They cover titles the old names.json dump never named (most Virtual Console games).
COMPLETE_DUMP = {"usa": "complete-wup-us.json", "eur": "complete-wup-gb.json", "jpn": "complete-wup-jp.json"}


def load_dump(src):
    """Read the regional complete-wup dumps (downloading them when missing)."""
    out = {}
    os.makedirs(src, exist_ok=True)
    for region, name in COMPLETE_DUMP.items():
        path = os.path.join(src, name)
        if not os.path.exists(path):
            url = NUSDB_URL + name
            sys.stderr.write("downloading %s\n" % url)
            with urllib.request.urlopen(url, timeout=120) as r:
                data = r.read()
            with open(path, "wb") as f:
                f.write(data)
        with open(path, "r", encoding="utf-8") as f:
            out[region] = json.load(f)
    return out


def display_name(names, region):
    if not names:
        return None
    for cc in NAME_ORDER[region]:
        if names.get(cc):
            return names[cc]
    # Any English-ish name beats nothing; nus-info is ordered by country code.
    for cc in sorted(names):
        if names[cc]:
            return names[cc]
    return None


def build(complete):
    """Return {region: [item, ...]} sorted by name.

    Each region's complete-wup-*.json is the list of Wii U software that eShop region
    listed (a few shared title ids are sold in more than one region; Virtual Console N64
    games sold in Europe use the American title ids, and delisted titles are only in this
    dump). The old product-code-suffix filter dropped those titles from the EUR/USA
    catalogues, which made their console categories incomplete or empty.
    """
    out = {}
    for region in REGION.values():
        seen = set()
        items = []
        for tid, meta in (complete.get(region) or {}).items():
            tid = tid.upper()
            if not tid.startswith("00050000"):    # games (00050002 demos, 0005000E updates, 0005000C DLC are not a store shelf)
                continue
            if not isinstance(meta, dict) or meta.get("platform_device") != "WUP":
                continue
            name = (meta.get("name") or "").strip()
            if not name:
                continue
            platform = meta.get("platform")
            key = name.lower() + "|" + str(platform or 0)
            if key in seen:
                continue          # the same game listed twice under two title ids
            seen.add(key)
            item = {
                "id": "nus-" + tid[8:].lower(),
                "name": name,
                "category": "wiiu",
                "color": PALETTE[int(tid[8:], 16) % len(PALETTE)],
                "download": {"dest": "nus", "title_id": tid},
            }
            if isinstance(platform, int) and platform > 0:
                item["platform"] = platform
            items.append(item)
        items.sort(key=lambda i: i["name"].lower())
        out[region] = items
    return out


def featured(items, region):
    ids = []
    lowered = [(i["name"].lower(), i["id"]) for i in items]
    for want in POPULAR:
        for name, iid in lowered:
            if want.lower() in name and iid not in ids:
                ids.append(iid)
                break
        if len(ids) == 2:
            break
    for item in items:
        if len(ids) == 2:
            break
        if item["id"] not in ids:
            ids.append(item["id"])
    return ids[:2]


def news():
    """The welcome entry already in shop/catalog.json, so the News screen is not empty."""
    try:
        with open(os.path.join(ROOT, "shop", "catalog.json"), "r", encoding="utf-8") as f:
            return json.load(f).get("news", [])
    except Exception:
        return []


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--nusdb", default=os.path.join(ROOT, ".cache", "nus-info"),
                    help="folder with complete-wup-*.json (downloaded when missing)")
    ap.add_argument("--download", action="store_true", help="refresh the nus-info dump first")
    args = ap.parse_args()

    src = args.nusdb
    if args.download:
        for name in list(COMPLETE_DUMP.values()) + ["titles.json", "names.json"]:
            path = os.path.join(src, name)
            if os.path.exists(path):
                os.remove(path)
    complete = load_dump(src)
    regions = build(complete)

    os.makedirs(OUT_DIR, exist_ok=True)
    for region, items in regions.items():
        doc = {
            "title": "The Wii U eShop",
            # Same site id as the default store, so reviews and star ratings use the shared
            # reviews service (through the plugin's /grev/ proxy) instead of a store server.
            "site": "eshop-u.surge.sh",
            "balance": "$0.00",
            "featured": featured(items, region),
            "sections": [],
            "categories": [{"id": "wiiu", "name": "Wii U"}],
            "items": items,
            "news": news(),
        }
        path = os.path.join(OUT_DIR, "nus_catalog_%s.json" % region)
        with open(path, "w", encoding="utf-8") as f:
            json.dump(doc, f, ensure_ascii=False, separators=(",", ":"))
            f.write("\n")
        print("%-4s %5d titles  %7d bytes  %s" % (region.upper(), len(items), os.path.getsize(path), path))

    total = sum(len(v) for v in regions.values())
    print("%d titles in total" % total)


if __name__ == "__main__":
    main()
