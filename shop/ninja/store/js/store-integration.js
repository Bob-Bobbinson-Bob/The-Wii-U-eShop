/*
 * Connects the original Nintendo eShop SPA to The Wii U eShop host page.
 *
 * The SPA keeps its own rendering, navigation and templates. This layer only:
 *   - replaces the title/shelf purchase buttons with The Wii U eShop's existing
 *     "Send to Download Management" action (and the optional SD-only action),
 *   - sends menu links that belong to The Wii U eShop (My Menu, Add Funds, Download Code)
 *     to the host app, so every existing The Wii U eShop feature stays reachable,
 *   - blocks links to pages that are not part of this integration.
 * Download Management, NUS, queues and installation stay in the host app.
 */
(function () {
  "use strict";

  function bridge() {
    try {
      return (window.parent && window.parent !== window && window.parent.WIIUESHOP_STORE) || null;
    } catch (e) { return null; }
  }
  function currentNs() {
    var h = String(location.hash || "");
    var m = /(?:^|[#?&])title=(\d+)/.exec(h) || /#title\/(\d+)/.exec(h);
    if (m) return m[1];
    var el = document.querySelector("#data01_01 [data-ns]");
    return el ? el.getAttribute("data-ns") : null;
  }
  function rowNs(a) {
    var n = a.closest("[data-title-id], [data-titleid]");
    if (n) return n.getAttribute("data-title-id") || n.getAttribute("data-titleid");
    n = a.closest(".m-list-item, li");
    if (n) {
      var t = n.querySelector('a[href*="title="], a[href*="#title"]');
      if (t) {
        var m = /title=(\d+)/.exec(t.getAttribute("href") || "");
        if (m) return m[1];
      }
      if (n.getAttribute("data-ns")) return n.getAttribute("data-ns");
    }
    var m = /[?&](?:title|ns_uid)=(\d+)/.exec(a.getAttribute("href") || "");
    return m ? m[1] : null;
  }
  function askDownload(ns, sdOnly) {
    var b = bridge();
    if (!b || !ns) return;
    if (sdOnly) b.sdOnly(ns); else b.download(ns);
  }

  // ---- Title page: main button is always Send to Download Management ----
  function patchTitle() {
    var ns = currentNs();
    var box = document.getElementById("sel_buy");
    if (!box || !ns) return;
    var b = bridge();
    if (!b) return;
    var sig = ns + "|" + (b.askInstall() ? "1" : "0");
    if (box.getAttribute("data-wiiueshop") === sig && box.querySelector(".wiiueshop-dl")) return;
    // Wait until the original price view has rendered something into #sel_buy.
    if (!box.children.length) return;
    box.setAttribute("data-wiiueshop", sig);
    box.innerHTML = '<a href="#" class="buy se wiiueshop-dl" data-ns="' + ns + '"><span>' +
      b.esc(b.label("nus_sys_btn")) + "</span></a>";
    var ul = box.parentNode;
    var old = ul ? ul.querySelector("li.wiiueshop-sd") : null;
    if (old && old.parentNode) old.parentNode.removeChild(old);
    if (ul && b.askInstall()) {
      var li = document.createElement("li");
      li.className = "wiiueshop-sd";
      li.innerHTML = '<a href="#" class="aoc se wiiueshop-sd-btn" data-ns="' + ns + '"><span>' +
        b.esc(b.label("nus_only")) + "</span></a>";
      ul.insertBefore(li, box.nextSibling);
    }
    var head = document.getElementById("title-header");
    if (head) head.setAttribute("data-ns", ns);
  }

  // ---- Shelf rows: the purchase button becomes Send to Download Management ----
  function patchShelf() {
    var b = bridge();
    if (!b) return;
    var label = b.label("nus_sys_btn");
    var links = document.querySelectorAll(".el-purchase a.purchase, .el-purchase a.buy");
    for (var i = 0; i < links.length; i++) {
      var a = links[i];
      if (a.getAttribute("data-wiiueshop-label") === label) continue;
      var span = a.querySelector("span");
      if (!span) continue;
      span.textContent = label;
      a.setAttribute("data-wiiueshop-label", label);
    }
  }
  function patchPage() { patchTitle(); patchShelf(); }

  function scheduleTitle() {
    setTimeout(patchPage, 60);
    setTimeout(patchPage, 300);
  }

  // ---- Click routing ----
  function onClick(e) {
    var b = bridge();
    // The original menu bar: My Menu, Balance and Close belong to the host app.
    var menuLi = e.target && e.target.closest ? e.target.closest("#sel_menu_bar li") : null;
    if (menuLi && b) {
      if (menuLi.id === "top_link_02") {
        e.preventDefault(); e.stopPropagation(); if (e.stopImmediatePropagation) e.stopImmediatePropagation();
        b.navigate("mymenu"); return;
      }
      if (menuLi.id === "top_link_03") {
        e.preventDefault(); e.stopPropagation(); if (e.stopImmediatePropagation) e.stopImmediatePropagation();
        b.navigate("funds"); return;
      }
      if (menuLi.id === "top_link_06") {
        e.preventDefault(); e.stopPropagation(); if (e.stopImmediatePropagation) e.stopImmediatePropagation();
        b.close(); return;
      }
    }
    var a = e.target && e.target.closest ? e.target.closest("a") : null;
    if (!a) return;
    var href = a.getAttribute("href") || "";

    // Download Management buttons injected by patchTitle().
    if (a.classList.contains("wiiueshop-dl")) {
      e.preventDefault(); e.stopPropagation();
      askDownload(a.getAttribute("data-ns") || currentNs(), false);
      return;
    }
    if (a.classList.contains("wiiueshop-sd-btn")) {
      e.preventDefault(); e.stopPropagation();
      askDownload(a.getAttribute("data-ns") || currentNs(), true);
      return;
    }

    // Original purchase / download links anywhere (title page, shelf rows).
    if (/buy01_01\.html/.test(href) || a.closest("#sel_buy") || a.closest(".el-purchase")) {
      var ns = rowNs(a) || (a.closest("#data01_01") ? currentNs() : null);
      if (ns) {
        e.preventDefault(); e.stopPropagation();
        askDownload(ns, false);
        return;
      }
    }

    if (!b) return;

    // Top header buttons.
    if (a.classList.contains("top-header-download") || href === "#redeem") {
      e.preventDefault(); e.stopPropagation();
      b.navigate("code");
      return;
    }
    if (a.classList.contains("top-header-ranking") || /shelf02_01\.html/.test(href)) {
      e.preventDefault(); e.stopPropagation();
      b.navigate("list", "own|name|1");
      return;
    }
    if (a.classList.contains("top-header-news") || href === "#news") {
      return; // the SPA's own news page
    }
  }

  // Links to pages that are not served by this integration (legal pages, old purchase
  // pages, etc.) must not navigate the iframe to a missing page.
  function onAuxClick(e) {
    var a = e.target && e.target.closest ? e.target.closest("a") : null;
    if (!a) return;
    var href = a.getAttribute("href") || "";
    if (!/\.html(?:[?#]|$)/.test(href)) return;
    if (/^(?:https?:)?\/\//.test(href)) return;
    if (/shelf02_01\.html/.test(href)) return; // handled above
    // Screenshots / videos / legal / AOC pages are outside this integration.
    e.preventDefault(); e.stopPropagation();
  }

  // If a CDN image cannot load (desktop preview or offline), use the title icon.
  function onImgError(e) {
    var img = e.target;
    if (!img || img.tagName !== "IMG" || img.getAttribute("data-wiiueshop-fb")) return;
    var b = bridge();
    if (!b) return;
    img.setAttribute("data-wiiueshop-fb", "1");
    var ns = currentNs();
    if (!ns) {
      var row = img.closest ? img.closest(".m-list-item, [data-title-id], li") : null;
      if (row) {
        var t = row.querySelector ? row.querySelector('a[href*="title="]') : null;
        if (t) { var m = /title=(\d+)/.exec(t.getAttribute("href") || ""); if (m) ns = m[1]; }
      }
    }
    var icon = ns ? b.icon(ns) : "";
    if (icon && img.src.indexOf(icon) === -1) img.src = icon;
  }

  // ---- Progressive artwork refresh for the original storefront (console only) ----
  // The main page (eshop.js) has the full artwork watcher. This small copy also covers the
  // legacy /ninja/store/index.html page, whose icons come from /ninja/art/ via store-adapter.
  var ART_BUSY = false, ART_TIMER = null, ART_FULL = false, ART_DONE = false;
  var ART_DELAY = 2000, ART_CURSOR = 0, ART_SEQ = 0, ART_READY = {}, ART_EPOCH = null;
  var ART_SEL = 'img[src], img[data-src], video[poster], [style*="/ninja/art/"], [style*="/archive-thumbs/"], [style*="/title-art/"]';
  function artBasePath(u) {
    u = String(u || "");
    if (u.indexOf("//") === 0) {
      var sl = u.indexOf("/", 2);
      u = sl < 0 ? "" : u.substring(sl);
    } else if (u.indexOf("://") > 0) {
      var slash = u.indexOf("/", u.indexOf("://") + 3);
      if (slash < 0) return "";
      u = u.substring(slash);
    }
    var q = u.indexOf("?"); if (q >= 0) u = u.substring(0, q);
    var h = u.indexOf("#"); if (h >= 0) u = u.substring(0, h);
    if (u.indexOf("/ninja/art/") === 0) return /^\/ninja\/art\/[0-9a-fA-F]{16}\.jpg$/.test(u) ? u.toLowerCase() : "";
    if (u.indexOf("/archive-thumbs/") === 0) return /^\/archive-thumbs\/[0-9a-fA-F]{64}\.jpg$/.test(u) ? u.toLowerCase() : "";
    if (u.indexOf("/title-art/") === 0) return /^\/title-art\/[0-9a-fA-F]{64}\.(?:jpg|png)$/.test(u) ? u.toLowerCase() : "";
    return "";
  }
  function artElBase(el) {
    var tag = el.tagName ? el.tagName.toUpperCase() : "";
    var p = el.getAttribute ? el.getAttribute("data-art-path") : "";
    if (p) return artBasePath(p);
    if (tag === "IMG") {
      var b = artBasePath(el.getAttribute("src") || "");
      if (b) return b;
    } else if (tag === "VIDEO") {
      var bp = artBasePath(el.getAttribute("poster") || "");
      if (bp) return bp;
    }
    if (el.getAttribute) {
      var bd = artBasePath(el.getAttribute("data-src") || "");
      if (bd) return bd;
    }
    var bg = el.style ? el.style.backgroundImage : "";
    if (bg) {
      var m = /url\(['"]?([^'")]+)['"]?\)/i.exec(bg);
      if (m) return artBasePath(m[1]);
    }
    return "";
  }
  function artSetEl(el, base) {
    var tag = el.tagName ? el.tagName.toUpperCase() : "";
    var src = base + "?a=" + (++ART_SEQ);
    if (tag === "IMG") {
      if (el.getAttribute("data-src") != null) el.setAttribute("data-src", src);
      el.setAttribute("src", src);
    } else if (tag === "VIDEO") {
      el.setAttribute("poster", src);
    } else {
      if (el.getAttribute("data-src") != null) el.setAttribute("data-src", src);
      el.style.backgroundImage = "url('" + src.replace(/'/g, "%27") + "')";
    }
    el.setAttribute("data-art-path", base);
    el.setAttribute("data-art-ok", "1");
    el.removeAttribute("data-art-pending");
  }
  function artSchedule(ms) {
    if (ART_DONE || ART_TIMER) return;
    ART_TIMER = setTimeout(function () {
      ART_TIMER = null;
      if (ART_BUSY) { artSchedule(80); return; }
      artScan();
    }, ms == null ? ART_DELAY : ms);
  }
  function artTitlePending() {
    if (!document.querySelectorAll) return false;
    var els = document.querySelectorAll("[data-art-path], " + ART_SEL);
    for (var i = 0; i < els.length; i++) {
      if (els[i].getAttribute("data-art-ok") === "1") continue;
      var b = artElBase(els[i]);
      if (b && b.indexOf("/title-art/") === 0) return true;
    }
    return false;
  }
  function artKick() {
    if (ART_DONE) {
      if (!artTitlePending()) return;
      ART_DONE = false;
    }
    if (ART_TIMER) { clearTimeout(ART_TIMER); ART_TIMER = null; }
    artSchedule(50);
  }
  function artHasArtNode(node) {
    if (!node || node.nodeType !== 1) return false;
    try {
      if (artElBase(node)) return true;
      if (node.querySelectorAll) {
        var list = node.querySelectorAll(ART_SEL);
        for (var i = 0; i < list.length; i++) if (artElBase(list[i])) return true;
      }
    } catch (e) { return true; }
    return false;
  }
  function artScan() {
    if (ART_DONE) {
      if (!artTitlePending()) return;
      ART_DONE = false;
    }
    if (ART_BUSY || !document.querySelectorAll) return;
    if (ART_TIMER) { clearTimeout(ART_TIMER); ART_TIMER = null; }
    var els = document.querySelectorAll("[data-art-path], " + ART_SEL);
    var map = {}, paths = [], i;
    for (i = 0; i < els.length; i++) {
      var el = els[i];
      if (el.getAttribute("data-art-ok") === "1") continue;
      var base = artElBase(el);
      if (!base) continue;
      if (!el.getAttribute("data-art-path")) el.setAttribute("data-art-path", base);
      el.setAttribute("data-art-pending", "1");
      if (!map[base]) { map[base] = []; paths.push(base); }
      map[base].push(el);
    }
    if (!paths.length) {
      if (ART_FULL) ART_DONE = true;
      else artSchedule(8000);
      return;
    }
    var start = paths.length > 16 ? ART_CURSOR % paths.length : 0;
    var limit = paths.length < 16 ? paths.length : 16;
    var batch = [], k;
    for (k = 0; k < limit; k++) batch.push(paths[(start + k) % paths.length]);
    if (paths.length > 16) ART_CURSOR = (start + limit) % paths.length;
    var x = new XMLHttpRequest(), done = false;
    ART_BUSY = true;
    function finish(refreshed) {
      ART_BUSY = false;
      ART_DELAY = (ART_FULL || refreshed) ? 2000 : Math.min(ART_DELAY + 2000, 8000);
      if (ART_FULL) {
        if (document.querySelector && document.querySelector("[data-art-pending]"))
          artSchedule(artTitlePending() ? 2000 : 80);
        else ART_DONE = true;
        return;
      }
      if (document.querySelector && document.querySelector("[data-art-pending]")) artSchedule();
    }
    var t = setTimeout(function () { if (!done) { done = true; finish(false); } }, 4000);
    x.onreadystatechange = function () {
      if (x.readyState !== 4 || done) return;
      done = true; clearTimeout(t);
      if (x.status !== 200) { finish(false); return; }
      var j = null;
      try { j = JSON.parse(x.responseText); } catch (e) { finish(false); return; }
      if (!j) { finish(false); return; }
      if (j.full) ART_FULL = true;
      var ep = j.e == null ? null : String(j.e), epochChanged = false;
      if (ep !== null) {
        if (ART_EPOCH !== null && ART_EPOCH !== ep) { ART_READY = {}; epochChanged = true; }
        ART_EPOCH = ep;
      }
      var r = String(j.r || ""), refreshed = false;
      for (k = 0; k < batch.length; k++) {
        if (r.charAt(k) !== "1") {
          delete ART_READY[batch[k]];
          var failed = r.charAt(k) === "2";
          var isTitle = batch[k].indexOf("/title-art/") === 0;
          if (failed || (ART_FULL && !isTitle)) {
            var miss = map[batch[k]];
            if (miss) for (var z = 0; z < miss.length; z++) {
              miss[z].removeAttribute("data-art-pending");
              miss[z].setAttribute("data-art-ok", "1");
            }
          }
          continue;
        }
        refreshed = true;
        var cached = !!ART_READY[batch[k]] && !epochChanged;
        ART_READY[batch[k]] = 1;
        var list = map[batch[k]];
        if (!list) continue;
        for (var m = 0; m < list.length; m++) {
          if (list[m].parentNode == null) continue;
          if (cached) {
            list[m].setAttribute("data-art-ok", "1");
            list[m].removeAttribute("data-art-pending");
          } else artSetEl(list[m], batch[k]);
        }
      }
      finish(refreshed);
    };
    try { x.open("GET", "/__wiiueshop__/art-ready?p=" + batch.join(",") + "&t=" + new Date().getTime(), true); x.send(null); }
    catch (e) { clearTimeout(t); finish(false); }
  }
  function startArt() {
    // The partial pack and its local endpoint exist only on the console.
    if (!(window.wiiu || window.wiiuBrowser)) return;
    var MO = window.MutationObserver || window.WebKitMutationObserver;
    if (MO) {
      try {
        new MO(function (mutations) {
          for (var i = 0; i < (mutations ? mutations.length : 0); i++) {
            var added = mutations[i].addedNodes;
            if (!added) continue;
            for (var j = 0; j < added.length; j++) {
              var n = added.item ? added.item(j) : added[j];
              if (artHasArtNode(n)) { artKick(); break; }
            }
          }
        }).observe(document.body, { childList: true, subtree: true });
      } catch (e) {}
    }
    artScan();
  }
  function start() {
    document.addEventListener("click", onClick, true);
    document.addEventListener("click", onAuxClick, false);
    document.addEventListener("error", onImgError, true);
    window.addEventListener("hashchange", scheduleTitle);
    scheduleTitle();
    if (window.MutationObserver) {
      try {
        new MutationObserver(function () { patchPage(); }).observe(document.body, { childList: true, subtree: true });
      } catch (e) {}
    }
    setInterval(patchPage, 700);
    startArt();
  }
  if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", start);
  else start();
})();
