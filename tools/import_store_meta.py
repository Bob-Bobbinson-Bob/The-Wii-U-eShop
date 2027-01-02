#!/usr/bin/env python3
"""Vendor LarpShop's original Nintendo eShop frontend assets into The Wii U eShop.

LarpShop (https://github.com/Sudou64/LarpShop) keeps the original eShop web app:
its minified stylesheets, original interface images, page templates and the archived
store data. The Wii U eShop stays the foundation: this script only copies the visual assets
(CSS, images, home banners, templates) and builds a compact metadata adapter from
LarpShop's catalogue so the existing The Wii U eShop catalogue, NUS backend and Download
Management handoff keep working unchanged.

    python3 tools/import_store_meta.py /path/to/LarpShop
"""
import json
import os
import re
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "shop", "ninja", "store")
DATA_CAT = os.path.join(ROOT, "data")

CSS_FILES = ["index.css", "shelf02_01.css", "data03_01.css", "mymenu.css", "wish01_01.css",
             "always02_01.css", "data04_01.css"]
RUNTIME_JS = ["environment.js", "pc-shim.js", "minified/boot.js", "minified/woodlibs.js",
              "minified/shelf01_01.js", "minified/data01_01.js", "minified/top03_01.js",
              "minified/top02_01.js"]
META_STATIC = ["genres.json", "platforms.json", "publishers.json", "searchcategory.json",
               "rankings.json", "news.json", "telops.json", "languages.json",
               "eshop_message_about.json", "publishers_contacts.json"]


def call_site(fn, *a, **kw):
    return fn(*a, **kw)


def clean_text(s):
    if not s:
        return ""
    s = re.sub(r"<br\s*/?>", "\n", s, flags=re.I)
    s = re.sub(r"<[^>]+>", "", s)
    s = (s.replace("&nbsp;", " ").replace("&amp;", "&").replace("&lt;", "<")
          .replace("&gt;", ">").replace("&quot;", '"').replace("&#39;", "'"))
    s = re.sub(r"[ \t]+\n", "\n", s)
    s = re.sub(r"\n{3,}", "\n\n", s)
    return s.strip()


def shard_of(item_id):
    h = 0
    for ch in str(item_id):
        h = (h * 31 + ord(ch)) & 0xffff
    return h % 16


def copy_tree(src, dst):
    n = 0
    for dp, _, fs in os.walk(src):
        rel = os.path.relpath(dp, src)
        out = os.path.join(dst, rel) if rel != "." else dst
        os.makedirs(out, exist_ok=True)
        for f in fs:
            shutil.copyfile(os.path.join(dp, f), os.path.join(out, f))
            n += 1
    return n


def main():
    if len(sys.argv) < 2:
        sys.stderr.write("usage: import_store_meta.py /path/to/LarpShop\n")
        return 1
    src = os.path.abspath(sys.argv[1])
    site = os.path.join(src, "site")
    data = os.path.join(site, "data", "US", "en")
    if not os.path.isdir(data):
        sys.stderr.write("LarpShop data not found: %s\n" % data)
        return 1

    os.makedirs(os.path.join(OUT, "css", "minified"), exist_ok=True)
    # Original eShop stylesheets and interface images, at the same relative paths so
    # their url(../../image/...) references resolve unchanged.
    for f in CSS_FILES:
        s = os.path.join(site, "css", "minified", f)
        if os.path.exists(s):
            shutil.copyfile(s, os.path.join(OUT, "css", "minified", f))
    n_img = copy_tree(os.path.join(site, "image"), os.path.join(OUT, "image"))
    os.makedirs(os.path.join(OUT, "template"), exist_ok=True)
    for f in os.listdir(os.path.join(site, "template")):
        if f.endswith(".html"):
            shutil.copyfile(os.path.join(site, "template", f), os.path.join(OUT, "template", f))

    # LarpShop's original SPA runtime (index.html + boot/woodlibs and the top/shelf/title
    # controllers). The original index.html loads js/store-adapter.js instead of the
    # offline mock data, and js/store-integration.js wires the UI to The Wii U eShop.
    os.makedirs(os.path.join(OUT, "js", "minified"), exist_ok=True)
    for f in RUNTIME_JS:
        src = os.path.join(site, "js", f)
        if os.path.exists(src):
            shutil.copyfile(src, os.path.join(OUT, "js", f))
    idx_src = open(os.path.join(site, "index.html"), encoding="utf-8").read()
    idx_src = idx_src.replace('<script src="js/pc-mock-data.js"></script>',
                              '<script src="js/store-adapter.js?v=2"></script>')
    # The console caches scripts for a day, so every file this integration adds or
    # owns carries a version query. The original controllers keep their ?ts= stamp.
    idx_src = idx_src.replace('<script src="js/pc-shim.js"></script>',
                              '<script src="js/pc-shim.js?v=2"></script>')
    idx_src = idx_src.replace('<link rel="stylesheet" href="css/minified/index.css">',
                              '<link rel="stylesheet" href="css/minified/index.css?v=2">')
    idx_src = idx_src.replace('<script type="text/javascript" src="js/environment.js"',
                              '<script type="text/javascript" src="js/environment.js?v=2"')
    idx_src = idx_src.replace('src="js/store-integration.js"', 'src="js/store-integration.js?v=2"')
    if 'store-integration.js' not in idx_src:
        idx_src = idx_src.replace('<script type="text/javascript" src="js/minified/top02_01.js?ts=1661318669" onerror="wiiuErrorViewer.openByCode(1119000);wiiuBrowser.jumpToHomeButtonMenu();"></script>',
                                  '<script type="text/javascript" src="js/minified/top02_01.js?ts=1661318669" onerror="wiiuErrorViewer.openByCode(1119000);wiiuBrowser.jumpToHomeButtonMenu();"></script>\n<script type="text/javascript" src="js/store-integration.js?v=2"></script>')
        if 'store-integration.js' not in idx_src:
            idx_src = idx_src.replace('</body>', '<script src="js/store-integration.js"></script></body>')
    # Expand-close: keep a unique marker so repeated imports do not duplicate anything.
    open(os.path.join(OUT, "index.html"), "w", encoding="utf-8").write(idx_src)
    # Original localized UI messages (data-message attributes).
    msg_src = os.path.join(site, "message")
    if os.path.isdir(msg_src):
        copy_tree(msg_src, os.path.join(OUT, "message"))

    # Original home banners that LarpShop ships locally (banners/final/*).
    os.makedirs(os.path.join(OUT, "banners"), exist_ok=True)

    # Map The Wii U eShop catalogue titles -> LarpShop archived title records.
    ids = json.load(open(os.path.join(data, "title_ids.json"), encoding="utf-8"))
    by_tid = {str(k).upper(): v for k, v in ids.get("by_title_id", {}).items()}
    nsuid_to_item = {}
    item_icons = {}
    item_names = {}
    matched = {}
    store_index = {}
    try:
        for t in json.load(open(os.path.join(data, "index.json"), encoding="utf-8")).get("titles", []):
            store_index[str(t.get("id"))] = t
    except Exception:
        pass

    index = {}
    shards = {}
    collections = {}
    cat_files = ["nus_catalog_usa.json", "nus_catalog_eur.json", "nus_catalog_jpn.json"]
    for cf in cat_files:
        p = os.path.join(DATA_CAT, cf)
        if not os.path.exists(p):
            continue
        cat = json.load(open(p, encoding="utf-8"))
        for it in cat.get("items", []):
            d = it.get("download") or {}
            tid = str(d.get("title_id", "")).upper()
            if d.get("dest") != "nus" or not re.fullmatch(r"[0-9A-F]{16}", tid):
                continue
            ns = by_tid.get(tid)
            if not ns:
                continue
            tp = os.path.join(data, "title", "%s.json" % ns)
            if not os.path.exists(tp):
                continue
            try:
                doc = json.load(open(tp, encoding="utf-8")).get("title")
            except Exception:
                continue
            if not doc:
                continue
            nsuid_to_item[str(ns)] = it["id"]
            matched[it["id"]] = (str(ns), it)
            item_names[it["id"]] = it.get("name") or ""
            if it.get("icon"):
                item_icons[it["id"]] = it["icon"]
            rating = (doc.get("rating_info") or {}).get("rating") or {}
            star = doc.get("star_rating_info") or {}
            pub = (doc.get("publisher") or {}).get("name") or ""
            langs = [x.get("name") for x in ((doc.get("languages") or {}).get("language") or [])
                     if x.get("name")]
            index[it["id"]] = {
                "ns": ns,
                "p": pub,
                "g": doc.get("display_genre") or "",
                "r": doc.get("release_date_on_eshop") or doc.get("release_date_on_retail") or "",
                "s": star.get("score") or 0,
                "v": star.get("votes") or 0,
                "age": rating.get("name") or "",
                "sys": (doc.get("rating_info") or {}).get("rating_system", {}).get("name") or "",
                "form": clean_text(doc.get("formal_name") or doc.get("name") or ""),
                "players": doc.get("number_of_players") or "",
                "langs": ", ".join(x for x in langs if x),
            }
            shots = []
            for sc in ((doc.get("screenshots") or {}).get("screenshot") or []):
                urls = sc.get("image_url") or []
                if urls and urls[0].get("value"):
                    shots.append(urls[0]["value"])
            detail = {
                "d": clean_text(doc.get("description"))
                or clean_text(doc.get("network_feature_description")),
                "shots": shots[:8],
                "banner": doc.get("banner_url") or "",
                "top": (doc.get("top_image") or {}).get("url") or "",
                "copy": clean_text((doc.get("copyright") or {}).get("text")),
            }
            web = (doc.get("web_sites") or {}).get("web_site") or []
            if web:
                detail["web"] = web[0].get("url") or ""
                detail["webname"] = web[0].get("name") or ""
            shard = shard_of(it["id"])
            shards.setdefault(shard, {})[it["id"]] = detail

    # Home page layout: LarpShop's archived original eShop home, with each tile and
    # directory linked to The Wii U eShop title / collection where one exists.
    store = json.load(open(os.path.join(data, "store.json"), encoding="utf-8"))
    coll_by_id = {str(c.get("id")): c for c in store.get("collections", [])}
    home = []
    used_banners = set()
    for h in store.get("home", []):
        banner = h.get("banner")
        local = None
        if isinstance(banner, str) and not banner.startswith("http"):
            bp = os.path.join(data, banner)
            if os.path.exists(bp):
                fn = os.path.basename(banner)
                local = "/ninja/store/banners/" + fn
                used_banners.add((bp, fn))
        typ = h.get("type")
        if typ == "partition":
            home.append({"t": "p", "text": h.get("text") or "", "img": local,
                         "w": h.get("w") or 1056, "h": h.get("h") or 107,
                         "c": h.get("color") or "#6d6d6d"})
            continue
        name = h.get("name")
        if name is None:
            name = (coll_by_id.get(str(h.get("id"))) or {}).get("name") or ""
        entry = {"t": "s" if typ == "single" else "d", "name": name, "img": local,
                 "w": h.get("w") or 488, "h": h.get("h") or 302,
                 "c": h.get("color") or "#0096c8"}
        if typ == "single":
            ns = str(h.get("title") or "")
            entry["ns"] = ns
            entry["item"] = nsuid_to_item.get(ns) or ""
            if entry["item"] and item_icons.get(entry["item"]):
                entry["art"] = item_icons[entry["item"]]
        else:
            cid = str(h.get("id") or "")
            entry["id"] = cid
            c = coll_by_id.get(cid) or {}
            items = []
            for ns in c.get("titles") or []:
                iid = nsuid_to_item.get(str(ns))
                if iid and iid not in items:
                    items.append(iid)
            entry["items"] = items[:400]
            collections[cid] = {"name": name, "items": items}
        home.append(entry)

    # Copy only the home banners that are needed.
    for bp, fn in used_banners:
        shutil.copyfile(bp, os.path.join(OUT, "banners", fn))

    os.makedirs(os.path.join(OUT, "meta"), exist_ok=True)
    json.dump({"items": index, "nsuid": nsuid_to_item, "collections": collections},
              open(os.path.join(OUT, "meta", "index.json"), "w", encoding="utf-8"),
              ensure_ascii=False, separators=(",", ":"))
    json.dump({"home": home}, open(os.path.join(OUT, "meta", "home.json"), "w", encoding="utf-8"),
              ensure_ascii=False, separators=(",", ":"))
    shard_dir = os.path.join(OUT, "meta", "d")
    os.makedirs(shard_dir, exist_ok=True)
    for sh in range(16):
        json.dump(shards.get(sh, {}), open(os.path.join(shard_dir, "%02d.json" % sh), "w", encoding="utf-8"),
                  ensure_ascii=False, separators=(",", ":"))

    # Filtered LarpShop store layout (home tiles, collections, charts) to the catalogue.
    # The SPA's adapter builds samurai/ninja responses at runtime from the host's real
    # The Wii U eShop catalogue plus the compact metadata above, so no duplicate index is stored.
    ns_set = {str(v[0]) for v in matched.values()}
    try:
        os.remove(os.path.join(OUT, "meta", "api_index.json"))
    except OSError:
        pass
    store_src = json.load(open(os.path.join(data, "store.json"), encoding="utf-8"))
    kept_coll = []
    coll_ids = set()
    for c in store_src.get("collections", []):
        cc = dict(c)
        cc["titles"] = [n for n in (c.get("titles") or []) if str(n) in ns_set]
        if cc["titles"]:
            kept_coll.append(cc)
            coll_ids.add(str(c.get("id")))
    store_home = []
    for h in store_src.get("home", []):
        typ = h.get("type")
        if typ == "single":
            if str(h.get("title")) not in ns_set:
                continue
        elif typ == "directory":
            if str(h.get("id")) not in coll_ids:
                continue
        elif typ != "partition":
            continue
        hh = dict(h)
        b = hh.get("banner")
        if isinstance(b, str) and not b.startswith("http"):
            bp = os.path.join(data, b)
            if os.path.exists(bp):
                fn = os.path.basename(b)
                shutil.copyfile(bp, os.path.join(OUT, "banners", fn))
                hh["banner"] = "banners/" + fn
                used_banners.add((bp, fn))
        store_home.append(hh)
    charts = {}
    for cid, chart in (store_src.get("charts") or {}).items():
        if isinstance(chart, dict):
            charts[cid] = {k: [n for n in v if str(n) in ns_set] for k, v in chart.items() if isinstance(v, list)}
    json.dump({"home": store_home, "collections": kept_coll, "charts": charts},
              open(os.path.join(OUT, "meta", "store.json"), "w", encoding="utf-8"),
              ensure_ascii=False, separators=(",", ":"))
    for f in META_STATIC:
        src = os.path.join(data, f)
        if os.path.exists(src):
            shutil.copyfile(src, os.path.join(OUT, "meta", f))
    try:
        prices = json.load(open(os.path.join(data, "prices.json"), encoding="utf-8"))
        prices["by_id"] = {k: v for k, v in (prices.get("by_id") or {}).items() if str(k) in ns_set}
        json.dump(prices, open(os.path.join(OUT, "meta", "prices.json"), "w", encoding="utf-8"),
                  ensure_ascii=False, separators=(",", ":"))
    except Exception:
        pass

    print("LarpShop assets vendored into %s" % os.path.relpath(OUT, ROOT))
    print("  %d interface images, %d home banners" % (n_img, len(used_banners)))
    print("  %d catalogue titles matched, %d home tiles" % (len(index), len(store_home)))


if __name__ == "__main__":
    sys.exit(main())
