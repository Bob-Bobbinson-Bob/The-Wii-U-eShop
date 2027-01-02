#!/usr/bin/env node
/*
 * Host check for progressive artwork refresh in shop/ninja/js/eshop.js.
 *
 * Extracts the real lazy-loader and late-artwork watcher code and runs it against a small
 * DOM/XHR/timer mock. Covers catalogue icons, archived-video covers/tiles/rows/posters,
 * CSS background artwork, lazy images, dynamically inserted elements, batching, fallback
 * for missing/invalid paths, and no repeated reloads or idle polling.
 */
'use strict';

const fs = require('fs');
const path = require('path');
const vm = require('vm');

const root = path.resolve(__dirname, '..', '..');
const source = fs.readFileSync(path.join(root, 'shop', 'ninja', 'js', 'eshop.js'), 'utf8');
const start = source.indexOf('  // ------------------------------------------------------------------ lazy images');
const end = source.indexOf('  // Opened for one program', start);
if (start < 0 || end < 0) {
  console.error('FAIL cannot find the lazy/artwork block in shop/ninja/js/eshop.js');
  process.exit(1);
}
const block = source.slice(start, end);

let failures = 0;
function check(cond, msg) {
  if (!cond) {
    console.error('FAIL ' + msg);
    failures++;
  }
}
function section(name, fn) {
  try { fn(); console.log('ok   ' + name); }
  catch (e) {
    console.error('FAIL ' + name + ': ' + (e && e.stack ? e.stack : e));
    failures++;
  }
}

function makeEnv(opts) {
  opts = opts || {};
  let now = 0, nextTimer = 1;
  const timers = [];
  const requests = [];
  const moInstances = [];

  function fakeSetTimeout(fn, ms) {
    const id = nextTimer++;
    timers.push({ id: id, due: now + Math.max(0, Number(ms) || 0), fn: fn });
    return id;
  }
  function fakeClearTimeout(id) {
    for (let i = 0; i < timers.length; i++) {
      if (timers[i].id === id) { timers.splice(i, 1); return; }
    }
  }
  function advance(ms) {
    const target = now + Math.max(0, Number(ms) || 0);
    let guard = 0;
    for (;;) {
      timers.sort(function (a, b) { return a.due - b.due; });
      const t = timers[0];
      if (!t || t.due > target) break;
      timers.shift();
      now = t.due;
      t.fn();
      if (++guard > 500) throw new Error('timer loop did not settle');
    }
    now = target;
  }

  function FakeMO(cb) {
    this.cb = cb;
    this.observed = null;
    moInstances.push(this);
  }
  FakeMO.prototype.observe = function (target, options) { this.observed = { target: target, options: options }; };
  FakeMO.prototype.disconnect = function () { this.observed = null; };

  function FakeXHR() {
    this.readyState = 0;
    this.status = 0;
    this.responseText = '';
    this.onreadystatechange = null;
    this.url = '';
  }
  FakeXHR.prototype.open = function (method, url) {
    this.method = method;
    this.url = url;
    this.readyState = 1;
  };
  FakeXHR.prototype.send = function () {
    requests.push(this);
  };
  FakeXHR.prototype.abort = function () {};
  function respond(xhr, body, status) {
    xhr.status = status == null ? 200 : status;
    xhr.readyState = 4;
    xhr.responseText = typeof body === 'string' ? body : JSON.stringify(body);
    if (xhr.onreadystatechange) xhr.onreadystatechange();
  }

  function makeStyle(el) {
    const style = { _url: '' };
    Object.defineProperty(style, 'backgroundImage', {
      get: function () { return style._url ? "url('" + style._url + "')" : ''; },
      set: function (v) {
        const m = /url\(\s*['"]?([^'")]+)['"]?\s*\)/i.exec(String(v || ''));
        style._url = m ? m[1] : '';
        el.attrs.style = style._url ? "background-image:url('" + style._url + "')" : (v ? String(v) : '');
        el.bgSets++;
      }
    });
    return style;
  }
  function FakeElement(tag, attrs) {
    this.nodeType = 1;
    this.tagName = String(tag).toUpperCase();
    this.attrs = {};
    this.parentNode = null;
    this.bgSets = 0;
    this.attrSets = {};
    this.style = makeStyle(this);
    attrs = attrs || {};
    for (const k in attrs) if (Object.prototype.hasOwnProperty.call(attrs, k)) {
      if (k === 'style') {
        const m = /background-image\s*:\s*url\(\s*['"]?([^'")]+)['"]?\s*\)/i.exec(attrs[k]);
        if (m) {
          this.style._url = m[1];
          this.attrs.style = attrs[k];
        } else {
          this.attrs.style = attrs[k];
        }
      } else {
        this.attrs[k] = String(attrs[k]);
      }
    }
  }
  FakeElement.prototype.getAttribute = function (k) {
    return Object.prototype.hasOwnProperty.call(this.attrs, k) ? this.attrs[k] : null;
  };
  FakeElement.prototype.setAttribute = function (k, v) {
    this.attrs[k] = String(v);
    this.attrSets[k] = (this.attrSets[k] || 0) + 1;
    if (k === 'style') {
      const m = /background-image\s*:\s*url\(\s*['"]?([^'")]+)['"]?\s*\)/i.exec(String(v));
      if (m) this.style._url = m[1];
    }
  };
  FakeElement.prototype.removeAttribute = function (k) { delete this.attrs[k]; };
  Object.defineProperty(FakeElement.prototype, 'className', {
    get: function () { return this.attrs['class'] || ''; },
    set: function (v) { this.attrs['class'] = String(v); }
  });
  Object.defineProperty(FakeElement.prototype, 'src', {
    get: function () { return this.attrs.src || ''; },
    set: function (v) {
      this.attrs.src = String(v);
      this.attrSets.src = (this.attrSets.src || 0) + 1;
    }
  });
  FakeElement.prototype.getBoundingClientRect = function () {
    if (this._zeroRect) return { width: 0, height: 0, top: 0, bottom: 0, left: 0, right: 0 };
    return { width: 100, height: 100, top: 0, bottom: 100, left: 0, right: 100 };
  };

  function parseSelectorPart(part) {
    let rest = part.trim();
    let tag = null, id = null, cls = null;
    const conds = [];
    let m = /^([a-zA-Z][a-zA-Z0-9]*)/.exec(rest);
    if (m) { tag = m[1].toUpperCase(); rest = rest.slice(m[0].length); }
    while (rest.length) {
      if (rest.charAt(0) === '#') {
        m = /^#([A-Za-z0-9_-]+)/.exec(rest);
        if (!m) throw new Error('bad selector ' + part);
        id = m[1]; rest = rest.slice(m[0].length);
      } else if (rest.charAt(0) === '.') {
        m = /^\.([A-Za-z0-9_-]+)/.exec(rest);
        if (!m) throw new Error('bad selector ' + part);
        cls = m[1]; rest = rest.slice(m[0].length);
      } else if (rest.charAt(0) === '[') {
        m = /^\[([^\]]+)\]/.exec(rest);
        if (!m) throw new Error('bad selector ' + part);
        conds.push(m[1]); rest = rest.slice(m[0].length);
      } else {
        throw new Error('bad selector ' + part);
      }
    }
    return { tag: tag, id: id, cls: cls, conds: conds };
  }
  const selectorCache = {};
  function parseSelector(sel) {
    if (selectorCache[sel]) return selectorCache[sel];
    const parts = sel.split(',').map(parseSelectorPart);
    selectorCache[sel] = parts;
    return parts;
  }
  function matchPart(el, part) {
    if (part.tag && el.tagName !== part.tag) return false;
    if (part.id && el.getAttribute('id') !== part.id) return false;
    if (part.cls && (' ' + el.className + ' ').indexOf(' ' + part.cls + ' ') < 0) return false;
    for (let i = 0; i < part.conds.length; i++) {
      const c = part.conds[i];
      let star = c.indexOf('*=');
      if (star > 0) {
        const name = c.slice(0, star);
        let val = c.slice(star + 2);
        if ((val.charAt(0) === '"' && val.charAt(val.length - 1) === '"') ||
            (val.charAt(0) === "'" && val.charAt(val.length - 1) === "'")) val = val.slice(1, -1);
        const actual = el.getAttribute(name) || '';
        if (actual.indexOf(val) < 0) return false;
      } else {
        let eq = c.indexOf('=');
        if (eq > 0) {
          const name = c.slice(0, eq);
          let val = c.slice(eq + 1);
          if ((val.charAt(0) === '"' && val.charAt(val.length - 1) === '"') ||
              (val.charAt(0) === "'" && val.charAt(val.length - 1) === "'")) val = val.slice(1, -1);
          if (el.getAttribute(name) !== val) return false;
        } else {
          if (el.getAttribute(c) === null) return false;
        }
      }
    }
    return true;
  }
  function matches(el, sel) {
    const parts = parseSelector(sel);
    for (let i = 0; i < parts.length; i++) if (matchPart(el, parts[i])) return true;
    return false;
  }

  const doc = {
    body: null,
    elements: [],
    getElementById: function (id) {
      for (let i = 0; i < this.elements.length; i++) if (this.elements[i].getAttribute('id') === id) return this.elements[i];
      return null;
    },
    getElementsByClassName: function (cls) {
      const out = [];
      for (let i = 0; i < this.elements.length; i++) {
        if ((' ' + this.elements[i].className + ' ').indexOf(' ' + cls + ' ') >= 0) out.push(this.elements[i]);
      }
      return out;
    },
    querySelectorAll: function (sel) {
      const out = [];
      for (let i = 0; i < this.elements.length; i++) if (matches(this.elements[i], sel)) out.push(this.elements[i]);
      return out;
    },
    querySelector: function (sel) {
      const list = this.querySelectorAll(sel);
      return list.length ? list[0] : null;
    },
    pendingAdded: [],
    create: function (tag, attrs) {
      const el = new FakeElement(tag, attrs);
      el.parentNode = this.body;
      this.elements.push(el);
      if (this.body) this.body.children.push(el);
      return el;
    },
    add: function (el) {
      el.parentNode = this.body;
      this.elements.push(el);
      if (this.body) this.body.children.push(el);
      this.pendingAdded.push(el);
      return el;
    },
    remove: function (el) {
      el.parentNode = null;
      const i = this.elements.indexOf(el);
      if (i >= 0) this.elements.splice(i, 1);
    },
    mutate: function (node) {
      const added = node ? [node] : this.pendingAdded.splice(0);
      for (let i = 0; i < moInstances.length; i++) if (moInstances[i].observed) moInstances[i].cb([{ type: 'childList', addedNodes: added }]);
    }
  };
  doc.body = new FakeElement('body', {});
  doc.body.children = [];
  doc.body.parentNode = doc.body;

  const windowRef = {
    MutationObserver: opts.noObserver ? undefined : FakeMO,
    addEventListener: function () {},
    removeEventListener: function () {}
  };
  const sandbox = {
    window: windowRef,
    document: doc,
    PLUG: { artpack: opts.artpack ? 1 : 0 },
    PC_WEB: false,
    XMLHttpRequest: FakeXHR,
    setTimeout: fakeSetTimeout,
    clearTimeout: fakeClearTimeout,
    console: console
  };
  const api = vm.runInNewContext(
    block + '\n;({ artScan: artScan, artWatch: artWatch, artKick: artKick, lazyScan: lazyScan, lazyPump: lazyPump, ' +
    'getState: function () { return { full: ART_FULL, done: ART_DONE, busy: ART_BUSY, timer: ART_TIMER !== null, ' +
    'ready: ART_READY, seq: ART_SEQ, delay: ART_DELAY }; } })',
    sandbox,
    { filename: 'shop/ninja/js/eshop.js#lazy-art' }
  );
  return {
    doc: doc, api: api, sandbox: sandbox, requests: requests, timers: timers,
    advance: advance, respond: respond, moInstances: moInstances, FakeElement: FakeElement
  };
}

const ICON_A = '/ninja/art/000500001010e600.jpg';
const ICON_B = '/ninja/art/0005000010144f00.jpg';
const THUMB_A = '/archive-thumbs/' + 'a'.repeat(64) + '.jpg';
const THUMB_B = '/archive-thumbs/' + 'b'.repeat(64) + '.jpg';
const THUMB_C = '/archive-thumbs/' + 'c'.repeat(64) + '.jpg';
const THUMB_D = '/archive-thumbs/' + 'd'.repeat(64) + '.jpg';
const THUMB_E = '/archive-thumbs/' + 'e'.repeat(64) + '.jpg';
const THUMB_F = '/archive-thumbs/' + 'f'.repeat(64) + '.jpg';
const THUMB_G = '/archive-thumbs/' + '1'.repeat(64) + '.jpg';
const EXTERNAL = 'https://kanzashi-wup.cdn.nintendo.net/i/' + '9'.repeat(64) + '.jpg';
const BAD_PATH = '/archive-thumbs/not-a-thumb.jpg';

function requestPaths(req) {
  const m = /[?&]p=([^&]*)/.exec(req.url);
  return m ? m[1].split(',').map(function (s) { return decodeURIComponent(s); }) : [];
}
function allUpdated(els) {
  return els.every(function (el) { return el.getAttribute('data-art-ok') === '1'; });
}

section('all pack artwork types register, wait for partial data, then refresh once', function () {
  const e = makeEnv();
  const icon = e.doc.create('span', { 'class': 'pic', 'data-art-path': ICON_A, style: "background-image:url('" + ICON_A + "')" });
  const archiveTile = e.doc.create('span', { 'class': 'pt-art archive-art', style: "background-image:url('" + THUMB_A + "')" });
  const archiveRow = e.doc.create('img', { src: THUMB_B, alt: '' });
  const nativePoster = e.doc.create('img', { 'class': 'archive-poster', src: THUMB_C, alt: '' });
  const video = e.doc.create('video', { id: 'archive-player', poster: THUMB_D });
  const genericPic = e.doc.create('span', { 'class': 'pic', style: "background-image:url('" + THUMB_E + "')" });
  const header = e.doc.create('div', { id: 'title-header', style: "background-image:url('" + THUMB_F + "');" });
  const externalHeader = e.doc.create('div', { id: 'title-header-external', style: "background-image:url('" + EXTERNAL + "');" });
  const externalImg = e.doc.create('img', { src: EXTERNAL, alt: '' });
  const invalidImg = e.doc.create('img', { src: BAD_PATH, alt: '' });
  const ordinary = e.doc.create('span', { 'class': 'pt-art' });
  const all = [icon, archiveTile, archiveRow, nativePoster, video, genericPic, header];

  e.api.artWatch();
  check(e.requests.length === 1, 'initial artWatch sends one batched request');
  const paths = requestPaths(e.requests[0]);
  check(paths.length <= 16, 'request is batched to 16 paths or fewer (' + paths.length + ')');
  const expectPaths = [ICON_A, THUMB_A, THUMB_B, THUMB_C, THUMB_D, THUMB_E, THUMB_F];
  for (let i = 0; i < expectPaths.length; i++) {
    check(paths.indexOf(expectPaths[i]) >= 0, 'request includes ' + expectPaths[i]);
  }
  check(paths.indexOf(EXTERNAL) < 0, 'external kanzashi URLs are not registered as pack paths');
  check(paths.indexOf(BAD_PATH) < 0, 'malformed artwork paths are not registered');
  check(all.every(function (el) { return el.getAttribute('data-art-pending') === '1'; }), 'pack elements are marked pending before data arrives');
  check(all.every(function (el) { return el.getAttribute('data-art-ok') !== '1'; }), 'elements are not marked ready before the server answers');
  check(icon.style.backgroundImage.indexOf(ICON_A) >= 0 && archiveRow.src === THUMB_B && video.getAttribute('poster') === THUMB_D,
    'placeholder sources are kept while the pack is unavailable');
  check(externalHeader.getAttribute('data-art-pending') === null && externalImg.getAttribute('data-art-pending') === null &&
        invalidImg.getAttribute('data-art-pending') === null, 'external/invalid/ordinary elements stay out of the watcher');
  check(ordinary.getAttribute('data-art-path') === null, 'ordinary layout elements without artwork are untouched');

  // First answer: not ready yet; no source may change.
  const first = e.requests[0];
  e.respond(first, { full: 0, r: '0'.repeat(paths.length) });
  check(icon.getAttribute('data-art-ok') !== '1' && archiveRow.src === THUMB_B && video.getAttribute('poster') === THUMB_D,
    'not-ready answer leaves placeholders in place');
  check(all.every(function (el) { return el.getAttribute('data-art-pending') === '1'; }), 'elements remain pending after a not-ready answer');
  check(e.api.getState().timer === true, 'a retry is scheduled while elements are pending');
  check(e.api.getState().delay === 4000, 'first retry uses the 2 s -> 8 s backoff');

  // Retry: all paths ready.
  e.advance(4000);
  check(e.requests.length === 2, 'one retry request after the backoff');
  const second = e.requests[1];
  const paths2 = requestPaths(second);
  e.respond(second, { full: 0, r: '1'.repeat(paths2.length) });
  check(allUpdated(all), 'all artwork types refresh when their paths become available');
  check(icon.style.backgroundImage.indexOf(ICON_A + '?a=') >= 0, 'icon background refreshed with a cache-busting URL');
  check(archiveTile.style.backgroundImage.indexOf(THUMB_A + '?a=') >= 0, 'archive filter/genre tile background refreshed');
  check(archiveRow.src.indexOf(THUMB_B + '?a=') === 0, 'archive video row image refreshed');
  check(nativePoster.src.indexOf(THUMB_C + '?a=') === 0, 'archive native poster image refreshed');
  check(video.getAttribute('poster').indexOf(THUMB_D + '?a=') === 0, 'video poster attribute refreshed');
  check(genericPic.style.backgroundImage.indexOf(THUMB_E + '?a=') >= 0, 'generic .pic CSS background refreshed');
  check(header.style.backgroundImage.indexOf(THUMB_F + '?a=') >= 0, 'title header background refreshed');
  check(externalImg.src === EXTERNAL && invalidImg.src === BAD_PATH, 'fallback/external image sources are unchanged');
  check(all.every(function (el) { return el.getAttribute('data-art-pending') === null; }), 'pending marker is cleared after refresh');
  check(e.api.getState().timer === false, 'polling stops when no artwork is waiting');
  check(e.doc.querySelector('[data-art-pending]') === null, 'no pending elements remain');
  const before = [icon.bgSets, archiveTile.bgSets, archiveRow.attrSets.src || 0, nativePoster.attrSets.src || 0,
    video.attrSets.poster || 0, genericPic.bgSets, header.bgSets];
  e.advance(20000);
  check(e.requests.length === 2, 'idle time does not add requests after everything is ready');
  const after = [icon.bgSets, archiveTile.bgSets, archiveRow.attrSets.src || 0, nativePoster.attrSets.src || 0,
    video.attrSets.poster || 0, genericPic.bgSets, header.bgSets];
  check(JSON.stringify(before) === JSON.stringify(after), 'already available artwork is not reloaded');
  check(icon.bgSets === 1 && video.attrSets.poster === 1, 'each refreshed element is changed exactly once');

  // A new element for an already-verified path is rechecked in one batched request but its
  // already loaded image is not reloaded while the server confirms the same download epoch.
  const secondIcon = e.doc.add(new e.FakeElement('span', { 'class': 'pic', 'data-art-path': ICON_A, style: "background-image:url('" + ICON_A + "')" }));
  e.doc.mutate();
  e.advance(60);
  check(e.requests.length === 3, 'a new element checks its cached path in one request');
  const secondPaths = requestPaths(e.requests[2]);
  check(secondPaths.length === 1 && secondPaths[0] === ICON_A, 'only the new element path is checked');
  check(secondIcon.getAttribute('data-art-ok') !== '1', 'the new element waits for the readiness answer');
  e.respond(e.requests[2], { full: 0, r: '1', e: 7 });
  check(secondIcon.getAttribute('data-art-ok') === '1', 'confirmed cached path is marked ready');
  check(secondIcon.bgSets === 0 && secondIcon.style.backgroundImage.indexOf('?a=') < 0,
    'already loaded artwork is not reloaded when the readiness answer confirms it');
  check(icon.bgSets === 1, 'older loaded elements are untouched');

  // Dynamically inserted artwork with a new path refreshes without navigating.
  const dynamic = e.doc.add(new e.FakeElement('img', { src: THUMB_G, alt: '' }));
  e.doc.mutate();
  check(e.api.getState().timer === true, 'MutationObserver schedules a scan for dynamically added artwork');
  e.advance(60);
  check(e.requests.length === 4, 'dynamic artwork causes one new batched request');
  const dynPaths = requestPaths(e.requests[3]);
  check(dynPaths.length === 1 && dynPaths[0] === THUMB_G, 'only the new dynamic artwork path is queried');
  e.respond(e.requests[3], { full: 0, r: '1', e: 7 });
  check(dynamic.src.indexOf(THUMB_G + '?a=') === 0 && dynamic.getAttribute('data-art-ok') === '1', 'dynamic artwork refreshes automatically');
  check(e.api.getState().timer === false, 'no idle poll remains after the dynamic artwork refresh');

  // Missing artwork (never ready) keeps the placeholder and stays pending; invalid paths are ignored.
  const missing = e.doc.add(new e.FakeElement('span', { 'class': 'pic', 'data-art-path': '/archive-thumbs/' + '8'.repeat(64) + '.jpg',
    style: "background-image:url('/archive-thumbs/" + '8'.repeat(64) + ".jpg')" }));
  e.doc.mutate();
  e.advance(60);
  const missReq = e.requests[e.requests.length - 1];
  check(e.requests.length === 5 && requestPaths(missReq).length === 1, 'missing artwork is queried once per pending batch');
  e.respond(missReq, { full: 0, r: '0', e: 7 });
  check(missing.getAttribute('data-art-ok') !== '1' && missing.getAttribute('data-art-pending') === '1', 'missing artwork stays on its placeholder');
  check(missing.style.backgroundImage.indexOf("?a=") < 0, 'missing artwork is not replaced with a broken cache-busted URL');
});

section('lazy-loaded artwork joins the watcher only after the lazy loader activates it', function () {
  const e = makeEnv();
  const lazy = e.doc.create('span', { 'class': 'pic lazy-img', 'data-src': THUMB_A });
  e.api.artWatch();
  check(e.requests.length === 0, 'lazy artwork offscreen is not registered before it is activated');
  check(lazy.getAttribute('data-art-pending') === null, 'inactive lazy artwork is not pending');
  e.api.lazyScan();
  check(lazy.getAttribute('data-lazy') === '1', 'lazy loader activates the image');
  check(lazy.style.backgroundImage.indexOf(THUMB_A) >= 0, 'lazy loader sets the initial source');
  e.advance(60);
  check(e.requests.length === 1, 'lazy artwork schedules a readiness scan after activation');
  const paths = requestPaths(e.requests[0]);
  check(paths.length === 1 && paths[0] === THUMB_A, 'activated lazy artwork path is registered');
  e.respond(e.requests[0], { full: 0, r: '1' });
  check(lazy.style.backgroundImage.indexOf(THUMB_A + '?a=') >= 0, 'lazy artwork refreshes when ready');
  check(lazy.getAttribute('data-src').indexOf(THUMB_A + '?a=') === 0, 'lazy data-src is updated so it cannot restore the placeholder');
  check(lazy.getAttribute('data-art-ok') === '1', 'lazy artwork is marked ready');
});

section('more than 16 paths are batched and all types complete without repeat reloads', function () {
  const e = makeEnv();
  const els = [];
  for (let i = 0; i < 20; i++) {
    const hex = ('000000000000' + (i + 1).toString(16)).slice(-12) + '0000';
    const p = '/ninja/art/' + hex + '.jpg';
    const el = e.doc.create('span', { 'class': 'pic', 'data-art-path': p, style: "background-image:url('" + p + "')" });
    els.push(el);
  }
  e.api.artWatch();
  check(e.requests.length === 1, 'one request starts the first batch');
  check(requestPaths(e.requests[0]).length === 16, 'first batch is capped at 16 paths');
  e.respond(e.requests[0], { full: 0, r: '1'.repeat(16) });
  check(els.filter(function (el) { return el.getAttribute('data-art-ok') === '1'; }).length === 16, 'only the first batch is refreshed');
  e.advance(2000);
  check(e.requests.length === 2, 'remaining paths are checked in a second request');
  const p2 = requestPaths(e.requests[1]);
  check(p2.length === 4, 'second batch contains the remaining 4 paths');
  e.respond(e.requests[1], { full: 0, r: '1'.repeat(4) });
  check(els.every(function (el) { return el.getAttribute('data-art-ok') === '1'; }), 'all 20 icons become ready');
  check(els.every(function (el) { return el.bgSets === 1; }), 'each icon is reloaded exactly once');
  e.advance(20000);
  check(e.requests.length === 2, 'no further requests after all icons are ready');
});

section('full pack answer refreshes all pending artwork once and then stops', function () {
  const e = makeEnv();
  const a = e.doc.create('span', { 'class': 'pic', 'data-art-path': ICON_A, style: "background-image:url('" + ICON_A + "')" });
  const b = e.doc.create('img', { src: THUMB_A, alt: '' });
  const c = e.doc.create('video', { poster: THUMB_B });
  e.api.artWatch();
  const paths = requestPaths(e.requests[0]);
  e.respond(e.requests[0], { full: 1, r: '1'.repeat(paths.length) });
  check([a, b, c].every(function (el) { return el.getAttribute('data-art-ok') === '1'; }), 'full answer refreshes all pending artwork');
  check(e.api.getState().done === true, 'watcher stops after a full answer with no pending artwork');
  const count = e.requests.length;
  e.advance(20000);
  check(e.requests.length === count, 'full-ready watcher makes no more requests');
  const late = e.doc.add(new e.FakeElement('img', { src: THUMB_C, alt: '' }));
  e.doc.mutate();
  e.advance(100);
  check(e.requests.length === count, 'after the full pack, new images load directly without watcher requests');
  check(late.getAttribute('data-art-ok') !== '1', 'full-ready mode does not add watcher bookkeeping to new elements');
});

section('no-observer fallback keeps slow polling for dynamic artwork on old WebKit', function () {
  const e = makeEnv({ noObserver: true });
  e.api.artWatch();
  check(e.requests.length === 0, 'empty page starts no request');
  check(e.api.getState().timer === true, 'browser without MutationObserver keeps a slow idle check');
  e.advance(8000);
  check(e.requests.length === 0, 'idle fallback still makes no request when no artwork exists');
  const img = e.doc.add(new e.FakeElement('img', { src: THUMB_A, alt: '' }));
  e.advance(8000);
  check(e.requests.length === 1, 'slow fallback finds dynamic artwork when MutationObserver is unavailable');
  e.respond(e.requests[0], { full: 0, r: '1' });
  check(img.src.indexOf(THUMB_A + '?a=') === 0, 'fallback path refreshes the dynamic image');
});

section('a partial-download epoch change rechecks cached paths instead of trusting stale placeholders', function () {
  const e = makeEnv();
  const first = e.doc.create('span', { 'class': 'pic', 'data-art-path': THUMB_A, style: "background-image:url('" + THUMB_A + "')" });
  e.api.artWatch();
  e.respond(e.requests[0], { full: 0, r: '1', e: 3 });
  check(first.bgSets === 1 && first.style.backgroundImage.indexOf(THUMB_A + '?a=') >= 0, 'initial artwork refreshes in epoch 3');

  const second = e.doc.add(new e.FakeElement('span', { 'class': 'pic', 'data-art-path': THUMB_A, style: "background-image:url('" + THUMB_A + "')" }));
  e.doc.mutate();
  e.advance(60);
  check(e.requests.length === 2 && requestPaths(e.requests[1]).join(',') === THUMB_A, 'same-path element is rechecked once');
  e.respond(e.requests[1], { full: 0, r: '1', e: 3 });
  check(second.getAttribute('data-art-ok') === '1' && second.bgSets === 0, 'same epoch does not reload the image again');

  // The partial file restarted/truncated: the server increments the epoch. A newly added
  // element for the cached path must be reloaded even if the path is ready again.
  const third = e.doc.add(new e.FakeElement('span', { 'class': 'pic', 'data-art-path': THUMB_A, style: "background-image:url('" + THUMB_A + "')" }));
  e.doc.mutate();
  e.advance(60);
  check(e.requests.length === 3, 'epoch-change path is rechecked');
  e.respond(e.requests[2], { full: 0, r: '1', e: 4 });
  check(third.getAttribute('data-art-ok') === '1' && third.bgSets === 1 &&
        third.style.backgroundImage.indexOf(THUMB_A + '?a=') >= 0, 'changed epoch reloads instead of trusting the stale placeholder');
  check(first.bgSets === 1 && second.bgSets === 0, 'already loaded elements keep their images across an epoch change');

  const fourth = e.doc.add(new e.FakeElement('span', { 'class': 'pic', 'data-art-path': THUMB_A, style: "background-image:url('" + THUMB_A + "')" }));
  e.doc.mutate();
  e.advance(60);
  e.respond(e.requests[3], { full: 0, r: '1', e: 4 });
  check(fourth.getAttribute('data-art-ok') === '1' && fourth.bgSets === 0, 'new epoch becomes the new cache baseline');
});

section('unrelated DOM updates do not cancel the retry backoff; new artwork wakes the watcher', function () {
  const e = makeEnv();
  const icon = e.doc.create('span', { 'class': 'pic', 'data-art-path': ICON_A, style: "background-image:url('" + ICON_A + "')" });
  e.api.artWatch();
  check(e.requests.length === 1, 'first scan starts a request');
  e.respond(e.requests[0], { full: 0, r: '0', e: 1 });
  check(icon.getAttribute('data-art-pending') === '1', 'not-ready icon stays pending');
  check(e.api.getState().timer === true, 'backoff timer is armed');

  // Typical download/queue progress update: text-only child replacement, no artwork.
  const noise = e.doc.add(new e.FakeElement('div', {}));
  e.doc.mutate();
  e.advance(100);
  check(e.requests.length === 1, 'unrelated DOM mutation does not trigger an early request');
  e.advance(3900);
  check(e.requests.length === 2, 'pending artwork still retries at the 4 s backoff');
  e.respond(e.requests[1], { full: 0, r: '0', e: 1 });
  check(e.api.getState().delay === 6000, 'repeated failure grows the backoff towards 8 s');

  // A real artwork insertion must still wake the watcher without waiting for the backoff.
  const added = e.doc.add(new e.FakeElement('span', { 'class': 'pic', 'data-art-path': ICON_B, style: "background-image:url('" + ICON_B + "')" }));
  e.doc.mutate();
  e.advance(60);
  check(e.requests.length === 3, 'artwork insertion wakes the watcher promptly');
  const paths = requestPaths(e.requests[2]);
  check(paths.indexOf(ICON_A) >= 0 && paths.indexOf(ICON_B) >= 0, 'retry batch includes old and newly added pending artwork');
  e.respond(e.requests[2], { full: 0, r: '11', e: 1 });
  check(icon.getAttribute('data-art-ok') === '1' && added.getAttribute('data-art-ok') === '1', 'both pending artworks refresh when ready');
  check(noise.getAttribute('data-art-path') === null, 'non-artwork node is ignored');
});

section('a lazy image with a zero-size rect loads immediately on old WebKit', function () {
  const e = makeEnv();
  const lazy = e.doc.create('span', { 'class': 'pic lazy-img', 'data-src': THUMB_A });
  lazy._zeroRect = true;
  e.api.lazyScan();
  check(lazy.getAttribute('data-lazy') === '1', 'zero-size lazy image is marked active');
  check(lazy.style.backgroundImage.indexOf(THUMB_A) >= 0, 'zero-size lazy image gets its source at once');
});

section('full artwork pack at /ping still checks pending elements once and then stops', function () {
  const e = makeEnv({ artpack: 1 });
  const icon = e.doc.create('span', { 'class': 'pic', 'data-art-path': ICON_A, style: "background-image:url('" + ICON_A + "')" });
  e.api.artWatch();
  check(e.requests.length === 1, 'watcher runs even when ping reports artpack=1');
  const paths = requestPaths(e.requests[0]);
  e.respond(e.requests[0], { full: 1, r: '1'.repeat(paths.length) });
  check(icon.getAttribute('data-art-ok') === '1', 'pending placeholder is marked ready');
  check(icon.style.backgroundImage.indexOf(ICON_A + '?a=') >= 0, 'pending placeholder is reloaded from the full pack');
  check(e.api.getState().done === true && e.api.getState().timer === false, 'watcher stops after the full-pack check');
});

section('title-page artwork uses the local /title-art/ route and stays pending with the full pack', function () {
  const H1 = 'a'.repeat(64), H2 = 'B'.repeat(64), H3 = 'c'.repeat(64);
  const SHOT = '/title-art/' + H1 + '.jpg';
  const BANNER = '/title-art/' + H2 + '.png';
  const BANNER_LOWER = BANNER.toLowerCase();
  const LATE = '/title-art/' + H3 + '.jpg';
  const e = makeEnv();
  const shot = e.doc.create('span', { 'class': 'pic', 'data-src': SHOT, style: "background-image:url('" + SHOT + "')" });
  const banner = e.doc.create('div', { id: 'title-header', style: "background-image:url('" + BANNER + "')" });
  e.api.artWatch();
  check(e.requests.length === 1, 'title artwork starts one batched request');
  const paths = requestPaths(e.requests[0]);
  check(paths.indexOf(SHOT) >= 0, 'title screenshot path is registered');
  check(paths.indexOf(BANNER_LOWER) >= 0, 'title banner path is normalized to lower-case .png');
  check(shot.getAttribute('data-art-pending') === '1' && banner.getAttribute('data-art-pending') === '1',
    'title artwork is marked pending');
  e.respond(e.requests[0], { full: 0, r: '00' });
  check(shot.getAttribute('data-art-ok') !== '1' && banner.getAttribute('data-art-ok') !== '1',
    'missing title artwork keeps the placeholder while it is fetched');
  check(e.api.getState().timer === true, 'a retry is scheduled for pending title artwork');
  e.advance(4000);
  check(e.requests.length === 2, 'title artwork is polled again after the backoff');
  // Full artwork pack is ready now: the screenshot arrives, the banner failed permanently.
  e.respond(e.requests[1], { full: 1, r: '12' });
  check(shot.style.backgroundImage.indexOf(SHOT + '?a=') >= 0 && shot.getAttribute('data-art-ok') === '1',
    'ready title screenshot is refreshed');
  check(banner.getAttribute('data-art-ok') === '1' && banner.getAttribute('data-art-pending') === null,
    'permanently failed title banner is not polled forever');
  check(banner.style.backgroundImage.indexOf(BANNER) >= 0, 'failed title banner keeps its placeholder source');
  check(e.api.getState().done === true && e.api.getState().timer === false,
    'watcher stops when no title artwork remains pending');

  // Opening a title page later adds new title artwork after the watcher stopped.
  const late = e.doc.add(new e.FakeElement('div', { style: "background-image:url('" + LATE + "')" }));
  e.doc.mutate();
  e.advance(60);
  check(e.requests.length === 3, 'new title artwork wakes the watcher after ART_DONE');
  const latePaths = requestPaths(e.requests[2]);
  check(latePaths.length === 1 && latePaths[0] === LATE, 'only the new title artwork path is queried');
  // The full pack is already here, but the title image must stay pending, not be marked missing.
  e.respond(e.requests[2], { full: 1, r: '0' });
  check(late.getAttribute('data-art-pending') === '1' && late.getAttribute('data-art-ok') !== '1',
    'title artwork stays pending even when the full pack is ready');
  check(e.api.getState().timer === true && e.api.getState().delay === 2000,
    'pending title artwork retries at 2 s instead of spinning');
  e.advance(2000);
  check(e.requests.length === 4, 'title artwork is checked again');
  e.respond(e.requests[3], { full: 1, r: '1' });
  check(late.style.backgroundImage.indexOf(LATE + '?a=') >= 0 && late.getAttribute('data-art-ok') === '1',
    'late title artwork is refreshed when it arrives');
  check(e.api.getState().done === true && e.api.getState().timer === false,
    'watcher stops again after late title artwork is ready');
  e.advance(20000);
  check(e.requests.length === 4, 'no idle polling after title artwork completes');
});

section('title artwork wakes on render even without MutationObserver', function () {
  const e = makeEnv({ noObserver: true });
  const H = 'd'.repeat(64), P = '/title-art/' + H + '.jpg';
  const first = e.doc.create('div', { style: "background-image:url('" + P + "')" });
  e.api.artWatch();
  check(e.requests.length === 1, 'no-observer title artwork starts a request');
  e.respond(e.requests[0], { full: 1, r: '1' });
  check(first.getAttribute('data-art-ok') === '1' && e.api.getState().done === true,
    'no-observer title artwork becomes ready and the watcher stops');
  const LATE = '/title-art/' + 'e'.repeat(64) + '.jpg';
  const late = e.doc.add(new e.FakeElement('div', { style: "background-image:url('" + LATE + "')" }));
  e.api.artScan(); // render() calls artScan() directly; this browser has no MutationObserver
  check(e.requests.length === 2, 'render wakes the watcher for new title artwork without MutationObserver');
  const paths = requestPaths(e.requests[1]);
  check(paths.length === 1 && paths[0] === LATE, 'only the new title artwork path is queried after render');
  e.respond(e.requests[1], { full: 1, r: '1' });
  check(late.style.backgroundImage.indexOf(LATE + '?a=') >= 0 && late.getAttribute('data-art-ok') === '1',
    'new title artwork is refreshed after the render-triggered scan');
});

if (failures) {
  console.error(failures + ' artwork watcher check(s) failed');
  process.exit(1);
}
console.log('all artwork watcher checks passed');
