#!/usr/bin/env bash
# Verify the store data compiled into the plugin.
#
# 1. Every embedded page file inflates back to the exact bytes in shop/ninja.
# 2. The lookup table is sorted (the plugin binary-searches it).
# 3. Each catalogue is valid JSON with sane NUS entries.
# 4. Every file the page links to (html, css and literal js paths) is embedded, from
#    assets.cpp, or in shop/ninja/store/ (packed into store-core.pack/store-art.pack and
#    served from sd:/wiiu/wiiu-eshop/store-*.pack on the console), so the console cannot
#    ask for something nothing answers. Only the project-owned store integration scripts
#    and data stay embedded (plugin memory).
#
#   tools/web_probe/check.sh
set -euo pipefail
cd "$(dirname "$0")/../.."

mkdir -p obj
CXX="${CXX:-c++}"
"$CXX" -std=c++17 -O1 -Wall -o obj/web_probe tools/web_probe/check.cpp -lz
./obj/web_probe | tee obj/web_probe.log

python3 - <<'PY'
import json, os, re, sys

bad = 0

def fail(msg):
    global bad
    print("FAIL " + msg)
    bad += 1

paths = set()
art = set()
for line in open("obj/web_probe.log", encoding="utf-8"):
    if line.startswith("PATH "):
        paths.add(line.split()[1])
    elif line.startswith("ART "):
        art.add(line.split()[1])
if not paths:
    fail("the probe listed no asset paths")

embedded_store_ok = ("/ninja/store/store.js", "/ninja/store/store.css",
                     "/ninja/store/js/store-adapter.js", "/ninja/store/js/store-integration.js")
store_big = sorted(p for p in paths if p.startswith("/ninja/store/") and p not in embedded_store_ok)
if store_big:
    fail("unexpected embedded /ninja/store/ files: %s" % ", ".join(store_big[:5]))

def resolve(ref, base):
    ref = ref.split("?")[0].split("#")[0]
    if not ref or ref.startswith(("http://", "https://", "data:", "mailto:", "//")):
        return None
    if ref.startswith("/"):
        return ref
    parts = (base + ref).split("/")
    out = []
    for p in parts:
        if p == "..":
            if out:
                out.pop()
        elif p not in ("", "."):
            out.append(p)
    return "/" + "/".join(out)

def from_assets_cpp(full):
    # The original eShop PNGs (sprite sheets, payment icons, stars, native background)
    # come from assets.cpp in memory, not from the page bundle.
    return full.startswith(("/ninja/img/geisha/", "/ninja/img/native/")) and full.endswith(".png")

def from_sd_store(full):
    # The other store files are served from the indexed packs on the SD card (core pack, or
    # artwork pack for /ninja/art/), built from shop/ninja/store/ by tools/pack_store.py.
    if full.startswith("/ninja/store/") and full not in embedded_store_ok:
        return os.path.isfile(os.path.join("shop/ninja/store", full[len("/ninja/store/"):]))
    if full.startswith("/archive-thumbs/"):
        return os.path.isfile(os.path.join("shop/ninja/store", full.lstrip("/")))
    return False

def served(full):
    return full in paths or from_assets_cpp(full) or from_sd_store(full)

def check_refs(label, text, pattern, base):
    for m in re.finditer(pattern, text):
        ref = m.group(1).strip()
        full = resolve(ref, base)
        if full and not served(full):
            fail("%s asks for %s, which is neither embedded nor in shop/ninja/store" % (label, full))

html = open("shop/ninja/wood_index.html", encoding="utf-8").read()
check_refs("wood_index.html", html, r'(?:src|href)="([^"]+)"', "/ninja/")

css = open("shop/ninja/css/eshop.css", encoding="utf-8").read()
check_refs("eshop.css", css, r"url\(['\"]?([^'\")]+)", "/ninja/css/")

js = open("shop/ninja/js/eshop.js", encoding="utf-8").read()
for m in re.finditer(r"['\"](/ninja/[^'\"]+\.(?:svg|js|css))['\"]", js):
    if not served(m.group(1)):
        fail("eshop.js asks for %s, which is neither embedded nor in shop/ninja/store" % m.group(1))

for region in ("usa", "eur", "jpn"):
    path = "obj/builtin_catalog_%s.json" % region
    try:
        doc = json.load(open(path, encoding="utf-8"))
    except Exception as e:
        fail("%s is not valid JSON: %s" % (path, e))
        continue
    items = doc.get("items") or []
    ids, tids = set(), set()
    for it in items:
        if not re.match(r"^nus-[0-9a-f]{8}$", it.get("id", "")):
            fail("%s bad id %r" % (region, it.get("id")))
            break
        tid = (it.get("download") or {}).get("title_id", "")
        if not re.match(r"^00050000[0-9A-F]{8}$", tid):
            fail("%s bad title id %r" % (region, tid))
            break
        if it["download"].get("dest") != "nus":
            fail("%s item %s is not a NUS download" % (region, it["id"]))
            break
        if not it.get("name"):
            fail("%s item %s has no name" % (region, it["id"]))
            break
        if it.get("icon") not in art:
            fail("%s item %s has no built-in artwork (%r)" % (region, it["id"], it.get("icon")))
            break
        if it.get("icon_shape") != "square":
            fail("%s item %s does not mark its icon square" % (region, it["id"]))
            break
        if it["id"] in ids or tid in tids:
            fail("%s duplicate item %s" % (region, it["id"]))
            break
        ids.add(it["id"])
        tids.add(tid)
    else:
        for f in doc.get("featured") or []:
            if f not in ids:
                fail("%s featured %s is not in the catalogue" % (region, f))
        print("%-4s %4d items (%d with artwork), %d featured, %d news, first: %s"
              % (region.upper(), len(items), len(ids), len(doc.get("featured") or []),
                 len(doc.get("news") or []), items[0]["name"] if items else "-"))
        if len(items) < 500:
            fail("%s has only %d items" % (region, len(items)))

sys.exit(1 if bad else 0)
PY
echo "built-in store data OK"
