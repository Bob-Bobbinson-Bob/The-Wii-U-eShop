/*
 * Store visual integration layer for The Wii U eShop.
 *
 * LarpShop (github.com/Sudou64/LarpShop, by Sudou64) keeps the original Nintendo eShop web app:
 * its archived catalogue metadata, home layout, stylesheets and interface images.
 * This file adapts that data to the existing The Wii U eShop frontend. It does NOT touch any
 * The Wii U eShop backend: downloads, NUS, Download Management, queues and installation all
 * stay in eshop.js and the plugin.
 *
 * Startup: this file does no network request when it is parsed. The page passes the
 * small prebuilt /catalog-store.json (metadata, reliable prices, home tiles) to
 * setCatalog(). Title descriptions, screenshots and collection lists are loaded on
 * demand from the SD card (async XHR, cached by the browser for a day).
 */
(function () {
  "use strict";
  var BASE = "/ninja/store/";
  var XHR = window.XMLHttpRequest;

  var META = {};        // item id -> { ns, p, g, r, s, v, langs }
  var PRICE = {};       // item id -> cents (only reliable USD prices from prices.json)
  var HOME = [];        // original home tiles
  var COLL = {};        // collection id -> { name, items } once loaded
  var NSUID = {};       // nsuid -> item id
  var SHARDS = {};      // shard number -> parsed map
  var SHARD_TRIED = {};
  var SHARD_WAIT = {};
  var DETAIL = {};      // item id -> detail record
  var TRIED = {};       // item ids whose detail was looked up (found or not)
  var RANK = {};        // item id -> best-seller chart position (1 = most popular)
  var INDEX_TRIED = false;
  var INDEX_OK = false;
  var INDEX_WAIT = [];

  function hash(id) {
    var h = 0;
    id = String(id);
    for (var i = 0; i < id.length; i++) h = (h * 31 + id.charCodeAt(i)) & 0xffff;
    return h % 16;
  }
  function pad(n) { return n < 10 ? "0" + n : String(n); }
  function esc(s) {
    return String(s == null ? "" : s).replace(/&/g, "&amp;").replace(/</g, "&lt;")
      .replace(/>/g, "&gt;").replace(/"/g, "&quot;");
  }
  // Cache-busting tag for home banners: an old cached error/placeholder image must not hide
  // the real file in the core pack after a plugin update.
  function bannerUrl(u) {
    u = String(u == null ? "" : u);
    if (!u) return "";
    return u + (u.indexOf("?") >= 0 ? "&" : "?") + "v=202";
  }
  // Title-page media: Nintendo CDN URLs become the plugin's local /title-art/ route,
  // which serves the cached copy and fetches it on demand when missing.
  function artUrl(u) {
    u = String(u == null ? "" : u);
    var m = /^https?:\/\/kanzashi-wup\.cdn\.nintendo\.net\/i\/([0-9a-f]{64}\.(?:jpg|png))$/i.exec(u);
    return m ? "/title-art/" + m[1].toLowerCase() : u;
  }
  function localizeShard(map) {
    if (!map || typeof map !== "object") return {};
    for (var id in map) if (map.hasOwnProperty(id)) {
      var d = map[id];
      if (!d || typeof d !== "object") continue;
      if (d.banner) d.banner = artUrl(d.banner);
      if (d.top) d.top = artUrl(d.top);
      if (d.shots && d.shots.length) for (var i = 0; i < d.shots.length; i++) d.shots[i] = artUrl(d.shots[i]);
    }
    return map;
  }
  // Clean title for the search fallback: no trademark signs, no query separators.
  function cleanQuery(s) {
    return String(s == null ? "" : s).replace(/[\u2122\u00ae\u00a9]/g, "").replace(/\|/g, " ")
      .replace(/\s+/g, " ").replace(/^\s+|\s+$/g, "");
  }
  function getJsonAsync(url, done) {
    var settled = false, timer = null, x = null;
    function finish(j) {
      if (settled) return;
      settled = true;
      if (timer) { clearTimeout(timer); timer = null; }
      try { done(j); } catch (e) {}
    }
    try {
      x = new XHR();
      x.onreadystatechange = function () {
        if (x.readyState !== 4) return;
        var j = null;
        if (x.status === 200 || (x.status === 0 && x.responseText)) {
          try { j = JSON.parse(x.responseText); } catch (e) { j = null; }
        }
        finish(j);
      };
      // A missing or dead store file must not leave a page loading forever.
      timer = setTimeout(function () {
        try { x.abort(); } catch (e) {}
        finish(null);
      }, 12000);
      x.open("GET", url, true);
      x.send(null);
    } catch (e) { finish(null); }
  }

  // Called once the page has /catalog-store.json: builds the lookup tables.
  function setCatalog(doc) {
    doc = doc || {};
    var meta = doc.meta || {}, price = doc.price || {}, tb = doc.t || {};
    var tp = tb.p || [], tg = tb.g || [], tl = tb.l || [];
    var id, m, i;
    META = {}; PRICE = {}; NSUID = {};
    for (id in meta) if (meta.hasOwnProperty(id)) {
      m = meta[id] || [];
      var pm = {
        ns: m[0] || 0,
        p: (m[1] >= 0 && tp[m[1]]) || "",
        g: (m[2] >= 0 && tg[m[2]]) || "",
        r: m[3] || "",
        s: +m[4] || 0,
        v: +m[5] || 0,
        langs: (m[6] >= 0 && tl[m[6]]) || "",
        form: "", age: "", sys: "", players: ""
      };
      META[id] = pm;
      if (pm.ns && !NSUID[String(pm.ns)]) NSUID[String(pm.ns)] = id;
    }
    for (id in price) if (price.hasOwnProperty(id)) PRICE[id] = +price[id];
    RANK = {};
    var rk = doc.rank || {};
    for (id in rk) if (rk.hasOwnProperty(id)) RANK[id] = +rk[id] || 0;
    var oldColl = COLL;
    HOME = doc.home || [];
    COLL = {};
    for (i = 0; i < HOME.length; i++) {
      if (HOME[i].t === "d" && HOME[i].id) {
        var cid = String(HOME[i].id), prev = oldColl[cid];
        COLL[cid] = { name: HOME[i].name || (prev && prev.name) || "", items: prev && prev.items ? prev.items : null };
      }
    }
    StoreMeta.loaded = true;
  }

  function meta(id) { return META[id] || null; }
  function collection(id) {
    var c = COLL[String(id)];
    return c && c.items ? c : null;
  }
  function itemForNsuid(ns) { return NSUID[String(ns)] || ""; }
  function rankOf(id) { return RANK[id] || 0; }
  function collectionName(id) {
    var c = COLL[String(id)];
    return c && c.name ? c.name : "";
  }
  function indexFailed() { return INDEX_TRIED && !INDEX_OK; }
  function resetIndex() {
    INDEX_TRIED = false;
    INDEX_OK = false;
    INDEX_WAIT = [];
  }

  // Add LarpShop's archived metadata and reliable price to The Wii U eShop items.
  function applyPrices(items) {
    if (!items) return;
    for (var i = 0; i < items.length; i++) {
      var it = items[i], p = PRICE[it.id];
      if (typeof it.price_cents !== "number" && typeof p === "number") it.price_cents = p;
    }
  }
  function enrich(items) {
    if (!items) return;
    for (var i = 0; i < items.length; i++) {
      var it = items[i], m = META[it.id];
      if (!m) continue;
      if (!it.publisher && m.p) it.publisher = m.p;
      if (!it.genre && m.g) it.genre = m.g;
      if (!it.release && m.r) it.release = m.r;
      if (!it.store) it.store = m;
    }
    applyPrices(items);
  }

  function applyDetailFields(it, d) {
    if (!it || !d) return;
    if (!it.description && d.d) it.description = d.d;
    if ((!it.screens || !it.screens.length) && d.shots && d.shots.length) it.screens = d.shots;
    if (!it.url && d.web) it.url = d.web;
    if (!it.publisher) it.publisher = (META[it.id] || {}).p || "";
    if (!it.genre) it.genre = (META[it.id] || {}).g || "";
    if (!it.release) it.release = (META[it.id] || {}).r || "";
  }

  // Detail record of an item when its shard is in memory already (never blocks).
  function detail(id) { return DETAIL[id] || null; }
  function applyDetail(it) {
    var d = it ? DETAIL[it.id] : null;
    if (d) applyDetailFields(it, d);
    return d || null;
  }

  // Async: loads the item's shard once (16 shards on the SD card, browser-cached a day).
  function wantDetail(it, cb) {
    if (!it) return false;
    if (DETAIL[it.id]) { applyDetailFields(it, DETAIL[it.id]); if (cb) cb(DETAIL[it.id]); return true; }
    if (TRIED[it.id]) return false;
    var sh = hash(it.id);
    if (SHARD_TRIED[sh]) {
      TRIED[it.id] = 1;
      if (SHARDS[sh] && SHARDS[sh][it.id]) {
        DETAIL[it.id] = SHARDS[sh][it.id];
        applyDetailFields(it, DETAIL[it.id]);
        if (cb) cb(DETAIL[it.id]);
        return true;
      }
      return false;
    }
    if (SHARD_WAIT[sh]) { SHARD_WAIT[sh].push({ it: it, cb: cb }); return true; }
    SHARD_WAIT[sh] = [{ it: it, cb: cb }];
    getJsonAsync(BASE + "meta/d/" + pad(sh) + ".json?v=2", function (j) {
      SHARDS[sh] = j ? localizeShard(j) : {};
      // A timeout or HTTP error must not hide this shard's titles for the whole session: only a
      // real answer is final, so the next view can retry a failed request.
      if (j) SHARD_TRIED[sh] = 1;
      var wait = SHARD_WAIT[sh] || [];
      delete SHARD_WAIT[sh];
      for (var i = 0; i < wait.length; i++) {
        var w = wait[i], d = j ? (SHARDS[sh][w.it.id] || null) : null;
        if (d) { DETAIL[w.it.id] = d; applyDetailFields(w.it, d); }
        else if (j) TRIED[w.it.id] = 1;
        if (w.cb) { try { w.cb(d); } catch (e) {} }
      }
    });
    return true;
  }

  // Collection item lists (home directory tiles): async from meta/index.json, once a session.
  function wantCollection(id, cb) {
    id = String(id);
    var c = COLL[id];
    if (c && c.items) { if (cb) cb(c); return true; }
    if (INDEX_TRIED) { if (cb) cb(c || null); return INDEX_OK; }
    INDEX_WAIT.push({ id: id, cb: cb });
    if (INDEX_WAIT.length > 1) return true;
    getJsonAsync(BASE + "meta/index.json?v=1", function (j) {
      INDEX_TRIED = true;
      INDEX_OK = !!(j && j.collections);
      var cols = (j && j.collections) || {};
      var wait = INDEX_WAIT;
      INDEX_WAIT = [];
      for (var k in cols) if (cols.hasOwnProperty(k) && cols[k]) {
        var old = COLL[k];
        // Keep a name from the home tiles when the index has none (or a blank placeholder).
        var name = (old && old.name) || cols[k].name || "";
        if (old && old.items && old.name) name = old.name;
        COLL[k] = { name: name, items: cols[k].items || [] };
      }
      for (var i = 0; i < wait.length; i++) {
        var cc = COLL[wait[i].id] || null;
        if (wait[i].cb) { try { wait[i].cb(cc); } catch (e) {} }
      }
    });
    return true;
  }

  // Original eShop home tile grid (top01_01 / .top-main) built from LarpShop's
  // archived front page, with each tile linked to the matching The Wii U eShop title or list.
  // `resolve(e)` is provided by the page: it returns the item id of the running region's
  // catalogue (by item id, nsuid or title name), so a tile never opens an item that is not
  // in this store's own catalogue. Without it, the tile's nsuid is mapped from LarpShop meta.
  // Home banners use a normal src: the original page loads them directly, and an <img>
  // without src shows the browser's broken-image mark on the Wii U (lazy loading is kept
  // for title screenshots only).
  function homeHtml(resolve) {
    var h = HOME;
    if (!h.length) return "";
    var hasResolve = typeof resolve === "function";
    var out = '<div id="top01_01" class="store-home"><ul id="el-top" class="top-main">';
    for (var i = 0; i < h.length; i++) {
      var e = h[i], w = e.w || 488, hh = e.h || 302;
      if (e.t === "p") {
        if (e.img) out += '<li class="top-subhead"><img src="' + esc(bannerUrl(e.img)) + '" width="' + w +
          '" height="' + hh + '" alt="' + esc(e.text || "") + '"></li>';
        else out += '<li class="top-subhead store-subhead" style="width:' + w + "px;height:" + hh +
          "px;background:" + esc(e.c || "#6d6d6d") + '">' + esc(e.text || "") + "</li>";
        continue;
      }
      var act = "", arg = "", img, target = null;
      if (e.t === "d") {
        // The original category tiles: resolve() may map one to the Archived Videos browser.
        if (hasResolve) target = resolve(e);
        if (target && typeof target === "object" && target.act) { act = target.act; arg = target.arg || ""; }
        else { act = "list"; arg = "store:" + e.id + "|dl|1"; }
      } else {
        if (hasResolve) target = resolve(e);
        if (target && typeof target === "object") { act = target.act || ""; arg = target.arg || ""; }
        else if (target) { act = "title"; arg = String(target); }
        else if (hasResolve) { act = "list"; arg = "q:" + cleanQuery(e.name) + "|dl|1"; }
        else {
          var iid = (e.ns && NSUID[String(e.ns)]) || (e.item && META[e.item] ? e.item : "");
          if (iid) { act = "title"; arg = iid; }
          else { act = "list"; arg = "q:" + cleanQuery(e.name) + "|dl|1"; }
        }
      }
      img = bannerUrl(e.img || e.art || "");
      out += '<li class="top-content"><a href="#" class="se f" data-act="' + act + '" data-arg="' + esc(arg) + '">';
      if (img) out += '<img class="top-content-img" src="' + esc(img) + '" width="' + w + '" height="' + hh + '" alt="">';
      else out += '<span class="store-tile-gen" style="width:' + w + "px;height:" + hh + "px;background:" +
        esc(e.c || "#0096c8") + '">' + esc(e.name || "") + "</span>";
      out += '</a><span class="top-content-caption" style="width:' + w + 'px;">' + esc(e.name || "") + "</span></li>";
    }
    return out + "</ul></div>";
  }

  window.StoreMeta = {
    base: BASE,
    loaded: false,
    setCatalog: setCatalog,
    meta: meta,
    detail: detail,
    enrich: enrich,
    applyPrices: applyPrices,
    applyDetail: applyDetail,
    wantDetail: wantDetail,
    collection: collection,
    collectionName: collectionName,
    wantCollection: wantCollection,
    rank: rankOf,
    indexFailed: indexFailed,
    resetIndex: resetIndex,
    itemForNsuid: itemForNsuid,
    homeHtml: homeHtml,
    homeCount: function () { return HOME.length; }
  };
})();
