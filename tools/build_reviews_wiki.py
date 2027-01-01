#!/usr/bin/env python3
"""Build data/reviews.json with real critic reception from English Wikipedia.

For each title in the built-in catalogues this looks up the English Wikipedia
article (exact title or a verified regional-title alias), keeps only articles
that are about that exact video game released for the Wii U, and stores:
  - the "Reception" section summary (plain text, attribution required: CC BY-SA 4.0),
  - critic scores from the article's {{Video game reviews}} infobox (outlet + score).

Nothing is invented: a title without a matching article or without reception
text/scores is left out, and the store says that reviews are unavailable.
Matching is strict: an article is accepted only when its title (without a
disambiguator such as "(video game)") normalises to the catalogue title, or to
one of the small list of verified regional title aliases below. Scores come
only from known outlet codes of the Wikipedia review template, only Wii U
values of multi-platform cells, and only plain numeric scores; everything else
is dropped and counted in the report.

    python3 tools/build_reviews_wiki.py            # writes data/reviews.json

The output is also copied to shop/ninja/store/data/reviews.json (served from
the SD card as /reviews.json; tools/gen_web_assets.py ships the same file).
"""
import concurrent.futures
import json
import os
import re
import shutil
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "data", "reviews.json")
STORE_OUT = os.path.join(ROOT, "shop", "ninja", "store", "data", "reviews.json")
API = "https://en.wikipedia.org/w/api.php"
UA = "TheWiiUEshop/1.0 (offline store data build; https://github.com/eithancrea-true/eshop-u)"

# Outlet codes of Wikipedia's {{Video game reviews}} template (Template:Video game reviews/doc,
# codes valid for the Wii U era and later) -> display name. A key not listed here is dropped.
OUTLET_NAMES = {
    "MC": "Metacritic", "GR": "GameRankings", "OC": "OpenCritic", "1UP": "1Up.com", "4P": "4Players",
    "Allgame": "AllGame", "AVC": "The A.V. Club", "CVG": "Computer and Video Games",
    "Destruct": "Destructoid", "DT": "Digital Trends", "EZA": "Easy Allies", "Edge": "Edge",
    "EGM": "Electronic Gaming Monthly", "EuroG": "Eurogamer", "Fam": "Famitsu", "G4": "G4",
    "GI": "Game Informer", "Gamekult": "Gamekult", "GamePro": "GamePro", "GameRev": "GameRevolution",
    "GSpot": "GameSpot", "GSpy": "GameSpy", "GRadar": "GamesRadar+", "GStar": "GameStar",
    "GTM": "GamesTM", "GT": "GameTrailers", "Gamezebo": "Gamezebo", "GameZone": "GameZone",
    "GB": "Giant Bomb", "HCG": "Hardcore Gamer", "HC": "HobbyConsolas", "Hyper": "Hyper",
    "IGN": "IGN", "JXV": "Jeuxvideo.com", "Joystiq": "Joystiq", "NLife": "Nintendo Life",
    "NP": "Nintendo Power", "NWR": "Nintendo World Report", "ONM": "Official Nintendo Magazine",
    "PALGN": "PALGN", "PG": "Pocket Gamer", "Poly": "Polygon", "PCGUS": "PC Gamer",
    "PCGN": "PCGamesN", "PSQ": "Push Square", "SN": "Shacknews", "TA": "TouchArcade",
    "TRev": "Trusted Reviews", "TR": "TechRadar", "TG": "The Guardian", "USG": "USgamer",
    "VB": "VentureBeat", "VGC": "Video Games Chronicle", "VG247": "VG247", "VG": "VideoGamer.com",
    "XPlay": "X-Play",
    # long-form aliases that appear on a few pages
    "NintendoLife": "Nintendo Life", "Destructoid": "Destructoid", "Eurogamer": "Eurogamer",
    "Famitsu": "Famitsu", "Polygon": "Polygon", "USgamer": "USgamer", "GameSpot": "GameSpot",
}
OUTLET_BY_LOWER = {k.lower(): v for k, v in OUTLET_NAMES.items()}

# Verified regional / alternate titles: normalized catalogue name -> Wikipedia article title.
# Only add an entry after checking that both names are the same game.
ALIASES = {
    "kirby s adventure wii": "Kirby's Return to Dream Land",
    "kirby and the rainbow paintbrush": "Kirby and the Rainbow Curse",
    "beat the beat rhythm paradise": "Rhythm Heaven Fever",
    "pullblox world": "Pushmo World",
    "art academy atelier": "Art Academy: Home Studio",
    "splatoon": "Splatoon (video game)",   # the plain title is the franchise overview
    "castlevania": "Castlevania (1986 video game)",   # the plain title is the franchise overview
}

# Parameters of the review template that are not reviewer scores.
META_KEYS = {
    "title", "subtitle", "state", "align", "width", "na", "rev", "award", "wc", "award1", "award2",
    "wiiu", "wii", "ns", "switch", "ps4", "ps5", "ps3", "ps2", "vita", "psvita", "xone", "xsx",
    "x360", "pc", "3ds", "ds", "gba", "n64", "gc", "ios", "android", "stadia", "platforms",
}

# A score value must be a plain numeric score: 88/100, 9.5/10, 4/5, 38/40 or 85%.
SCORE_RE = re.compile(r"^\d{1,3}(?:\.\d+)?\s*/\s*\d{1,3}(?:\.\d+)?$|^\d{1,3}(?:\.\d+)?\s*%$")
# Platform tags: "PS4: 72/100", "(X360) 70/100" etc.
PLATFORMS = r"(?:NS|Switch|PS[1-5]|XONE|XSX|X360|Xbox|PC|PlayStation|Vita|3DS|DS|GBA|GBC|NES|SNES|N64|GC|Wii|iOS|Android|Stadia|Mac|Linux)"
OTHER_TAG = re.compile(r"\b" + PLATFORMS + r"\s*:")
OTHER_PAREN = re.compile(r"\(\s*" + PLATFORMS + r"\s*\)")
# Leftover wiki markup or citation parameters mean the text was not cleaned: drop it.
BAD_TEXT = re.compile(r"\{\{|\}\}|\[\[|\]\]|<ref|cite web|cite news|cite magazine|cite book|"
                      r"access-date|archive-url|archive-date|\|")


def norm(s):
    s = str(s or "").lower()
    for a, b in (("\u2122", ""), ("\u00ae", ""), ("\u00a9", ""), ("\u2019", "'"), ("\u2018", "'"),
                 ("\u2013", "-"), ("\u2014", "-")):
        s = s.replace(a, b)
    return re.sub(r"[^a-z0-9]+", " ", s).strip()


def lookup_name(s):
    """Catalogue names carry trademark signs; Wikipedia titles do not."""
    for a in ("\u2122", "\u00ae", "\u00a9"):
        s = str(s or "").replace(a, "")
    return re.sub(r"\s+", " ", s).strip()


def api(params):
    params = dict(params)
    params.setdefault("format", "json")
    params.setdefault("formatversion", "2")
    url = API + "?" + urllib.parse.urlencode(params)
    last = None
    for attempt in range(4):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": UA})
            with urllib.request.urlopen(req, timeout=30) as r:
                return json.loads(r.read().decode("utf-8"))
        except urllib.error.HTTPError as e:  # 429: wait longer before the next attempt
            last = e
            time.sleep((3.0 + attempt * 4.0) if e.code == 429 else (0.7 + attempt * 1.0))
        except Exception as e:  # network hiccup: retry with a short pause
            last = e
            time.sleep(0.7 + attempt * 1.0)
    raise last


def clean_markup(v):
    v = re.sub(r"<ref[^>]*/>", "", v)
    v = re.sub(r"<ref.*?</ref>", "", v, flags=re.S)
    v = re.sub(r"<!--.*?-->", "", v, flags=re.S)
    v = re.sub(r"\{\|.*?\|\}", "", v, flags=re.S)  # wikitables (sortable scores, awards)
    v = re.sub(r"\[\[(?:File|Image|Media):[^\]]*\]\]", "", v, flags=re.I)  # image thumbnails
    for _ in range(8):
        nv = re.sub(r"\{\{[^{}]*\}\}", "", v)
        if nv == v:
            break
        v = nv
    v = re.sub(r"\[\[(?:[^|\]]*\|)?([^\]]*)\]\]", r"\1", v)
    v = re.sub(r"\[https?://[^\s\]]+\s*([^\]]*)\]", r"\1", v)
    v = v.replace("'''", "").replace("''", "")
    v = re.sub(r"<br\s*/?>", " ", v, flags=re.I)
    v = re.sub(r"<[^>]+>", "", v)
    for a, b in (("&nbsp;", " "), ("&amp;", "&"), ("&quot;", '"'), ("&#39;", "'"), ("&ndash;", "–"),
                 ("&mdash;", "—"), ("&minus;", "-")):
        v = v.replace(a, b)
    v = v.replace("\u00a0", " ")
    v = re.sub(r"(?m)^=+\s*[^=\n]+?\s*=+\s*$", " ", v)  # section headings
    return re.sub(r"\s+", " ", v).strip()


def template_body(wikitext, name):
    """Return the inside of the first {{name ...}} template, with balanced braces."""
    m = re.search(r"\{\{\s*" + name + r"\s*(?=[|}\n])", wikitext, re.I)
    if not m:
        return ""
    i = m.start()
    j = i
    depth = 0
    while j < len(wikitext) - 1:
        two = wikitext[j:j + 2]
        if two == "{{":
            depth += 1
            j += 2
            continue
        if two == "}}":
            depth -= 1
            j += 2
            if depth <= 0:
                return wikitext[i + 2:j - 2]
            continue
        j += 1
    return ""


def split_params(body):
    """Split template parameters on top-level pipes (nested templates/links stay whole)."""
    parts, cur, db, sb = [], [], 0, 0
    j = 0
    while j < len(body):
        two = body[j:j + 2]
        if two == "{{":
            db += 1
            cur.append(two)
            j += 2
            continue
        if two == "}}":
            db -= 1
            cur.append(two)
            j += 2
            continue
        if two == "[[":
            sb += 1
            cur.append(two)
            j += 2
            continue
        if two == "]]":
            sb -= 1
            cur.append(two)
            j += 2
            continue
        ch = body[j]
        if ch == "|" and db <= 0 and sb <= 0:
            parts.append("".join(cur))
            cur = []
        else:
            cur.append(ch)
        j += 1
    parts.append("".join(cur))
    return parts


def wiiu_value(val):
    """Keep only the Wii U value of a multi-platform score cell; drop other platforms."""
    i = val.lower().find("wii u:")
    if i >= 0:
        seg = val[i + 7:]
        m = OTHER_TAG.search(seg)
        if m:
            seg = seg[:m.start()]
        return seg.strip(" ;,")
    if OTHER_TAG.search(val) or OTHER_PAREN.search(val):
        return None
    return val.strip()


def parse_scores(wikitext, stats=None):
    body = template_body(wikitext, "Video game reviews")
    if not body:
        return []
    body = re.sub(r"<!--.*?-->", "", body, flags=re.S)
    scores, seen = [], set()
    for part in split_params(body)[1:]:
        if "=" not in part:
            continue
        key, val = part.split("=", 1)
        key = key.strip()
        val = clean_markup(val)
        if not key or not val:
            continue
        lowkey = key.lower()
        if lowkey in META_KEYS or lowkey.startswith(("award", "rev")):
            continue
        if "_" in key:  # platform-specific reviewer rows: keep only the Wii U rows
            base, suffix = key.rsplit("_", 1)
            if suffix.upper() != "WIIU" or base.lower() == "rev":
                continue
            key = base
        name = OUTLET_NAMES.get(key) or OUTLET_BY_LOWER.get(key.lower())
        if not name:
            if stats is not None:
                stats["unknown"].add(key)
            continue
        v = wiiu_value(val)
        if not v:
            if stats is not None:
                stats["platform"] += 1
            continue
        v = v.replace("\u2013", "-").replace("\u2014", "-").strip()
        if not SCORE_RE.match(v):
            if stats is not None and len(stats["badval"]) < 12:
                stats["badval"].append("%s=%s" % (key, v[:60]))
            continue
        if name.lower() in seen:
            continue
        seen.add(name.lower())
        scores.append([name, v])
    scores.sort(key=lambda x: 0 if x[0] == "Metacritic" else 1)
    return scores[:10]


RECEPTION_NAMES = ("reception", "critical response", "reviews", "reception and legacy",
                   "reception and sales", "critical reception", "critical reception and legacy",
                   "reception, sales and legacy", "reviews and reception", "commercial reception",
                   "reception and awards", "reception and accolades", "critical reception and awards")


def reception_from_wikitext(wikitext):
    headers = list(re.finditer(r"(?m)^(==+)\s*([^=\n]+?)\s*\1\s*$", wikitext))
    chosen = None
    for h in headers:
        if len(h.group(1)) == 2 and h.group(2).strip().lower() in RECEPTION_NAMES:
            chosen = h
            break
    if not chosen:
        return ""
    start = chosen.end()
    end = len(wikitext)
    first_sub = len(wikitext)
    for h in headers:
        if h.start() <= chosen.start():
            continue
        if len(h.group(1)) <= 2:
            end = h.start()
            break
        if h.start() < first_sub:
            first_sub = h.start()

    def clean_part(a, b):
        x = clean_markup(wikitext[a:b])
        x = re.sub(r"\[\d+\]", "", x)
        return re.sub(r"\s+", " ", x).strip(" :;•*")

    # 1. the introduction of the Reception section
    text = clean_part(start, first_sub) if first_sub < end else ""
    # 2. otherwise the first review sub-section ("Critical reception", "Reviews", ...). Sub-sections
    #    such as "Pre-release", "Release" or "Sales" are not review text; a section with only
    #    such sub-sections yields no text (its scores are still shown).
    if len(text) < 60:
        picked = ""
        has_sub = False
        for h in headers:
            if h.start() <= chosen.start() or h.start() >= end or len(h.group(1)) > 3:
                continue
            has_sub = True
            ttl = h.group(2).strip().lower()
            if picked or len(h.group(1)) != 3:
                continue
            if any(w in ttl for w in ("reception", "reviews", "response", "critical", "ratings",
                                      "contemporary", "acclaim")):
                sub_end = end
                for h2 in headers:
                    if h2.start() > h.start() and len(h2.group(1)) <= 3:
                        sub_end = min(h2.start(), end)
                        break
                picked = clean_part(h.end(), sub_end)
        if not picked and not has_sub:
            picked = clean_part(start, end)
        text = picked
    if len(text) < 60:
        return ""
    if len(text) > 1100:
        cut = text.rfind(". ", 0, 1100)
        text = text[:cut + 1] if cut > 300 else text[:1099].rsplit(" ", 1)[0] + "…"
    return text


def page_record(wikitext, title, stats=None):
    if not wikitext or "Wii U" not in wikitext:
        return None
    # Only a game article: a character, franchise or series article has no video game infobox
    # and must not be shown as the reception of a game (for example "X (Mega Man)").
    if not re.search(r"\{\{\s*Infobox (?:video game|game)\s*(?:\||\}\}|\n)", wikitext, re.I):
        return None
    text = reception_from_wikitext(wikitext)
    if text and BAD_TEXT.search(text):
        if stats is not None:
            stats["badtext"] += 1
        text = ""
    scores = parse_scores(wikitext, stats)
    if not text and not scores:
        return None
    rec = {"title": title, "url": "https://en.wikipedia.org/wiki/" + urllib.parse.quote(title.replace(" ", "_"))}
    if text:
        rec["text"] = text
    if scores:
        rec["scores"] = scores
    return rec


def fetch_wikitext(titles):
    d = api({"action": "query", "titles": "|".join(titles), "prop": "revisions", "rvprop": "content",
             "rvslots": "main", "redirects": 1})
    out = {}
    normmap = {}
    for n in d.get("query", {}).get("normalized", []) or []:
        normmap[n.get("from")] = n.get("to")
    for r in d.get("query", {}).get("redirects", []) or []:
        normmap[r.get("from")] = r.get("to")
    pages = {}
    for p in d.get("query", {}).get("pages", []):
        revs = p.get("revisions") or []
        if not revs or not p.get("title"):
            continue
        text = ((revs[0].get("slots") or {}).get("main") or {}).get("content") or ""
        if text:
            pages[p["title"]] = text
    return pages, normmap


def resolve_title(t, normmap):
    seen = set()
    while t in normmap and t not in seen:
        seen.add(t)
        t = normmap[t]
    return t


def search_titles(name):
    q = '"' + re.sub(r'["\\]', " ", lookup_name(name)) + '" Wii U video game'
    try:
        d = api({"action": "query", "list": "search", "srsearch": q, "srlimit": 3, "srnamespace": 0})
    except Exception:
        return []
    return [h["title"] for h in d.get("query", {}).get("search", []) or []]


def main():
    names = {}
    for region in ("usa", "eur", "jpn"):
        path = os.path.join(ROOT, "data", "nus_catalog_%s.json" % region)
        try:
            cat = json.load(open(path, encoding="utf-8"))
        except Exception as e:
            sys.stderr.write("warning: %s: %s\n" % (path, e))
            continue
        for it in cat.get("items", []):
            nm = (it.get("name") or "").strip()
            if nm:
                names.setdefault(nm, norm(nm))
    unique = sorted(set(names.values()))
    disp = {}
    for nm, n in names.items():
        disp.setdefault(n, nm)
    print("catalogue titles:", len(names), "unique normalized:", len(unique), flush=True)

    stats = {"unknown": set(), "platform": 0, "badval": [], "badtext": 0}
    found = {}
    keys = list(unique)

    # 1. exact title lookup, 20 titles per wikitext request (redirects are followed)
    for i in range(0, len(keys), 20):
        batch = keys[i:i + 20]
        try:
            pages, normmap = fetch_wikitext([lookup_name(disp[k]) for k in batch])
        except Exception as e:
            print("exact batch %d failed: %s" % (i // 20, e), flush=True)
            continue
        for req in batch:
            t = resolve_title(lookup_name(disp[req]), normmap)
            wt = pages.get(t)
            if not wt:
                for pt, pwt in pages.items():
                    if norm(pt) == req or norm(pt) == req + " video game":
                        t, wt = pt, pwt
                        break
            if not wt:
                continue
            # Only an article about this exact game: its title (without a disambiguator)
            # must normalise to the catalogue name (or to "name (video game)").
            pn = norm(t)
            if pn != req and pn != req + " video game":
                continue
            rec = page_record(wt, t) if page_record else None
            if rec:
                found[req] = rec
        if i % 400 == 0:
            print("exact %d/%d: %d found" % (min(i + 20, len(keys)), len(keys), len(found)), flush=True)
    print("exact lookup: %d of %d found" % (len(found), len(keys)), flush=True)

    # 2. verified regional-title aliases (also replace an exact hit with the better alias, for
    #    example "Splatoon" -> the game article instead of the franchise overview)
    alias_todo = [k for k in keys if k in ALIASES]
    if alias_todo:
        print("alias lookup for", len(alias_todo), "titles", flush=True)
        for i in range(0, len(alias_todo), 20):
            batch = alias_todo[i:i + 20]
            try:
                pages, normmap = fetch_wikitext([ALIASES[k] for k in batch])
            except Exception as e:
                print("alias batch failed:", e, flush=True)
                continue
            for k in batch:
                want = norm(ALIASES[k].split("(")[0])
                t = resolve_title(ALIASES[k], normmap)
                wt = pages.get(t)
                if not wt:
                    for pt, pwt in pages.items():
                        if norm(pt.split("(")[0]) == want:
                            t, wt = pt, pwt
                            break
                if not wt or norm(t.split("(")[0]) != want:
                    continue
                rec = page_record(wt, t, stats)
                if rec:
                    found[k] = rec

    # 3. strict search fallback: handles titles whose article name has a disambiguator
    #    (for example "The Cave (video game)"). The article must still match exactly.
    todo = [k for k in keys if k not in found]
    print("search fallback for", len(todo), "titles", flush=True)

    def work(k):
        return k, search_titles(disp[k])

    cand = {}
    done = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as ex:
        for k, ts in ex.map(work, todo):
            done += 1
            for t in ts:
                cand.setdefault(t, []).append(k)
            if done % 200 == 0:
                print("search %d/%d: %d candidate articles" % (done, len(todo), len(cand)), flush=True)

    titles = list(cand.keys())
    print("fetching", len(titles), "candidate articles", flush=True)
    for i in range(0, len(titles), 20):
        batch = titles[i:i + 20]
        try:
            pages, normmap = fetch_wikitext(batch)
        except Exception as e:
            print("search batch failed:", e, flush=True)
            continue
        for at in batch:
            t = resolve_title(at, normmap)
            wt = pages.get(t)
            if not wt:
                continue
            an = norm(t.split("(")[0])
            if not an:
                continue
            for k in cand[at]:
                if k in found:
                    continue
                if an != k:  # strict: same game name only
                    continue
                rec = page_record(wt, t)
                if rec:
                    found[k] = rec

    # 4. validation pass: no leftover markup, only known outlets, numeric scores
    clean = {}
    n_scores = n_text = 0
    for k, rec in found.items():
        o = {"title": rec["title"], "url": rec["url"]}
        text = rec.get("text") or ""
        if text and not BAD_TEXT.search(text):
            o["text"] = text
            n_text += 1
        scores = []
        for row in rec.get("scores") or []:
            if (isinstance(row, list) and len(row) == 2 and row[0] in OUTLET_NAMES.values()
                    and SCORE_RE.match(str(row[1]))):
                scores.append([row[0], str(row[1])])
        if scores:
            o["scores"] = scores
            n_scores += 1
        if "text" in o or "scores" in o:
            clean[k] = o

    doc = {
        "generated": time.strftime("%Y-%m-%d"),
        "source": "Wikipedia (en.wikipedia.org)",
        "license": "CC BY-SA 4.0",
        "license_url": "https://creativecommons.org/licenses/by-sa/4.0/",
        "items": dict(sorted(clean.items())),
    }
    with open(OUT, "w", encoding="utf-8") as f:
        json.dump(doc, f, ensure_ascii=False, separators=(",", ":"))
    if os.path.isdir(os.path.dirname(STORE_OUT)):
        shutil.copyfile(OUT, STORE_OUT)
    print("reviews: %d titles (%d with text, %d with scores) -> %s (%d bytes)" %
          (len(clean), n_text, n_scores, os.path.relpath(OUT, ROOT), os.path.getsize(OUT)), flush=True)
    print("validation: dropped %d platform-only score rows, %d unclean texts; unknown outlet keys: %s" %
          (stats["platform"], stats["badtext"], ", ".join(sorted(stats["unknown"])[:25]) or "-"), flush=True)
    if stats["badval"]:
        print("validation: rejected non-numeric score values:", "; ".join(stats["badval"]), flush=True)


if __name__ == "__main__":
    main()
