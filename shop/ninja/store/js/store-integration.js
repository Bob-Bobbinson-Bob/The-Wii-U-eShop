/*
 * Connects the original Nintendo eShop SPA to The Wii U Eshop host page.
 *
 * The SPA keeps its own rendering, navigation and templates. This layer only:
 *   - replaces the title/shelf purchase buttons with The Wii U Eshop's existing
 *     "Send to Download Management" action (and the optional SD-only action),
 *   - sends menu links that belong to The Wii U Eshop (My Menu, Add Funds, Download Code)
 *     to the host app, so every existing The Wii U Eshop feature stays reachable,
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
  }
  if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", start);
  else start();
})();
