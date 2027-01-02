/*
 * The Wii U eShop front-end. Layout and flow modeled on the Wii U eShop.
 * ES5 only (the applet is NX 3.0 / old WebKit): var, function, no arrow functions, no fetch.
 *
 * Navigation: the applet's NATIVE cursor (all buttons are <a href>, A/taps arrive as clicks).
 * Pages use the URL hash so the native B button (history back) works.
 * Texts: js/i18n.js (8 languages, chosen in Settings).
 * Catalog: catalog.json from the store (the plugin ships its own NUS catalogue).
 */
(function () {
  var VERSION = '1.7.1';

  // ------------------------------------------------------------------ utils
  function $(id) { return document.getElementById(id); }
  function esc(s) {
    return String(s == null ? '' : s).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;').replace(/"/g, '&quot;');
  }
  function initials(name) {
    var p = String(name || '?').split(' ');
    return (p[0] ? p[0].charAt(0) : '?') + (p[1] ? p[1].charAt(0) : '');
  }
  function shade(hex, pct) {
    var m = /^#?([0-9a-f]{6})$/i.exec(hex || '');
    if (!m) return hex;
    var n = parseInt(m[1], 16), r = n >> 16, g = (n >> 8) & 255, b = n & 255;
    function f(c) { c = Math.round(c + (pct > 0 ? (255 - c) : c) * pct); return Math.max(0, Math.min(255, c)); }
    return 'rgb(' + f(r) + ',' + f(g) + ',' + f(b) + ')';
  }
  function hasClass(el, c) { return (' ' + el.className + ' ').indexOf(' ' + c + ' ') >= 0; }
  function addClass(el, c) { if (!hasClass(el, c)) el.className = (el.className + ' ' + c).replace(/^\s+/, ''); }
  function delClass(el, c) { el.className = (' ' + el.className + ' ').replace(' ' + c + ' ', ' ').replace(/^\s+|\s+$/g, ''); }

  var PC_WEB = /(^|\.)eshop-u\.surge\.sh$/i.test(location.hostname) || /(?:^|[?&])preview=1(?:&|$)/.test(location.search || '');
  var ARCHIVE_PROXY = false, ARCHIVE_PROXY_PROBED = PC_WEB;
  function probeArchiveProxy() {
    if (PC_WEB) return;
    var x = new XMLHttpRequest(), done = false;
    function finish(ok) {
      if (done) return;
      done = true;
      ARCHIVE_PROXY = !!ok;
      ARCHIVE_PROXY_PROBED = true;
      if (parseHash().view === 'archive-video') route();
    }
    x.onreadystatechange = function () {
      if (x.readyState !== 4) return;
      finish(x.status === 200 && x.responseText === 'archive-proxy-v1');
    };
    // A probe that never answers must not leave the video page loading forever.
    setTimeout(function () {
      if (done) return;
      try { x.abort(); } catch (e) {}
      finish(false);
    }, 5000);
    try { x.open('GET', '/__plugin__/archive-proxy', true); x.send(null); }
    catch (e) { finish(false); }
  }
  probeArchiveProxy();
  // Old versions saved settings under "eshopu.": copy them once to the new "wiiueshop." keys so
  // wallet, purchases, language, currency and the eShop Mii stay after the rename.
  (function () {
    try {
      var LS = window.localStorage, old = [], i, k;
      if (!LS) return;
      for (i = 0; i < LS.length; i++) { k = LS.key ? LS.key(i) : null; if (k && k.indexOf('eshopu.') === 0) old.push(k); }
      for (i = 0; i < old.length; i++) {
        var nk = 'wiiueshop.' + old[i].substr(7), v = LS.getItem(old[i]);
        if (v != null) {
          var has = LS.getItem(nk);
          if (has == null || has === '') LS.setItem(nk, v);
          LS.removeItem(old[i]);
        }
      }
    } catch (e) {}
    try {
      if (WLS && WLS.key && WLS.length != null) {
        var olds = [], j, wk;
        for (j = 0; j < WLS.length; j++) { wk = WLS.key(j); if (wk && wk.indexOf('eshopu.') === 0) olds.push(wk); }
        for (j = 0; j < olds.length; j++) {
          var wv = WLS.getItem(olds[j]), nwk = 'wiiueshop.' + olds[j].substr(7);
          if (wv != null) { if (!WLS.getItem(nwk)) WLS.setItem(nwk, wv); if (WLS.removeItem) WLS.removeItem(olds[j]); }
        }
        if (olds.length && WLS.write) WLS.write();
      }
    } catch (e) {}
  })();
  var PC_GUEST = '';
  if (PC_WEB) {
    try {
      PC_GUEST = localStorage.getItem('wiiueshop.pc_guest') || '';
      if (!/^guest_[a-f0-9]{10}$/.test(PC_GUEST)) {
        PC_GUEST = 'guest_' + (Math.random().toString(16) + '00000').substr(2, 5) + (Math.random().toString(16) + '00000').substr(2, 5);
        localStorage.setItem('wiiueshop.pc_guest', PC_GUEST);
      }
    } catch (e) { PC_GUEST = 'guest_' + (Math.random().toString(16) + '00000').substr(2, 5) + (Math.random().toString(16) + '00000').substr(2, 5); }
  }

  // Beacon to the PC server log (/__wiiueshop__/event?e=...)
  var reported = {};
  function report(ev, once) {
    if (once) { if (reported[ev]) return; reported[ev] = 1; }
    try { new Image().src = '/__wiiueshop__/event?e=' + encodeURIComponent(ev) + '&t=' + new Date().getTime(); } catch (e) {}
    if (PC_WEB && PC_GUEST) {
      var what = '', item = '';
      if (/^ui-start:/.test(ev)) what = 'store-open';
      else if (/^buy:/.test(ev)) { what = 'buy'; item = ev.split(':')[1] || ''; }
      else if (/^guest-credit:/.test(ev)) what = 'guest-credit';
      else if (/^pc-download:/.test(ev)) { what = 'download'; item = ev.split(':')[1] || ''; }
      if (what) try {
        var last = parseInt(localStorage.getItem('wiiueshop.pc_event_' + what) || '0', 10) || 0;
        var now = new Date().getTime();
        if (now - last > 4000) {
          localStorage.setItem('wiiueshop.pc_event_' + what, String(now));
          new Image().src = 'https://eshop-u-reviews.mirnuvikiara.workers.dev/event?user=' + encodeURIComponent(PC_GUEST) +
            '&name=PC%20Guest&what=' + encodeURIComponent(what) + '&id=' + encodeURIComponent(item) + '&t=' + now;
        }
      } catch (e) {}
    }
  }
  window.onerror = function (msg, url, line) { report('js-error:' + msg + '@' + line); };
  report('ui-start:' + VERSION);

  // ------------------------------------------------------------------ storage
  var WLS = null;
  try { WLS = window.wiiuLocalStorage || null; } catch (e) {}
  function load(key, def) {
    var v = null;
    try { if (WLS) v = WLS.getItem('wiiueshop.' + key); } catch (e) {}
    if (v == null || v === '') { try { v = window.localStorage.getItem('wiiueshop.' + key); } catch (e) {} }
    if (v != null && v !== '') { try { return JSON.parse(v); } catch (e) {} }
    return def;
  }
  function save(key, val) {
    var s = JSON.stringify(val);
    try { if (WLS) { WLS.setItem('wiiueshop.' + key, s); if (WLS.write) WLS.write(); } } catch (e) { report('wls-error:' + e, true); }
    try { window.localStorage.setItem('wiiueshop.' + key, s); } catch (e) {}
  }

  // User-selectable accent palette. Injected rules also work on older WebKit versions
  // that cannot be assumed to support CSS custom properties.
  var ACCENT_COLORS = {
    orange: { main: '#f07a1a', bright: '#ff8a00', hot: '#ff7d00', light: '#f39a1e', deep: '#c75d0c', soft: '#ffb347', text: '#e05a00', iconHue: 0 },
    blue: { main: '#2877cf', bright: '#2588e5', hot: '#1768bd', light: '#3b91df', deep: '#124e91', soft: '#66b0f4', text: '#185a9e', iconHue: 182 },
    green: { main: '#238b4c', bright: '#2aa55b', hot: '#237c43', light: '#43ae65', deep: '#166333', soft: '#72cf8d', text: '#18763d', iconHue: 90 },
    pretendo: { main: '#7650b8', bright: '#8d63d2', hot: '#633d9e', light: '#9268cc', deep: '#512f83', soft: '#b08be3', text: '#644093', iconHue: 242 },
    protarium: { main: '#c44756', bright: '#d95863', hot: '#a93243', light: '#d04d58', deep: '#942b3a', soft: '#ed7e88', text: '#a92d3f', iconHue: 322 }
  };
  var ACCENTS = [
    { id: 'orange', label: 'accent_orange' }, { id: 'blue', label: 'accent_blue' }, { id: 'green', label: 'accent_green' },
    { id: 'pretendo', label: 'accent_pretendo' }, { id: 'protarium', label: 'accent_protarium' }
  ];
  var ACCENT = load('accent', 'orange');
  if (!ACCENT_COLORS[ACCENT]) ACCENT = 'orange';
  var DARK_MODE = !!load('dark_mode', false);
  function applyAccent() {
    var c = ACCENT_COLORS[ACCENT] || ACCENT_COLORS.orange;
    var sprite = ACCENT === 'orange' ? '' : '-' + ACCENT;
    var spriteSet = 'menu' + sprite + (DARK_MODE ? '-dark' : '');
    var topSet = 'top' + sprite + (DARK_MODE ? '-dark' : '');
    var pageSet = 'pagination' + sprite + (DARK_MODE ? '-dark' : '');
    // Nintendo's legacy CDN now rejects direct browser requests; load the archived originals directly
    // from their existing public asset source instead of publishing copied Nintendo images here.
    var nativeUi = 'https://raw.githubusercontent.com/Greeeeen-lol/Greeeeen-lol.github.io/main/geisha_wup.cdn.nintendo.net/geisha-wup.cdn.nintendo.net/geisha/image/';
    var menuSprite = 'url(' + nativeUi + 'menu-s86d7c3ff7b.png)';
    var topSprite = 'url(' + nativeUi + 'top-sf60fceedc4.png)';
    var pageSprite = 'url(' + nativeUi + 'pagination-s043213fe99.png)';
    var iconFilter = 'hue-rotate(' + (c.iconHue || 0) + 'deg)' + (DARK_MODE ? ' brightness(1.32)' : '');
    var pcIcons = PC_WEB ?
      '#side .hint{background-image:' + menuSprite + '!important;background-repeat:no-repeat!important;background-size:auto!important;color:transparent!important;}' +
      '#side-home .hint{background-position:0 -430px!important;}#side-mymenu .hint{background-position:0 -474px!important;}' +
      '#side-balance .hint{background-position:0 -880px!important;}#side-search .hint{background-position:0 -674px!important;}#side-back .hint{background-position:0 -386px!important;}' +
      '#side-balance .side-ico{width:64px!important;height:54px!important;background-image:' + menuSprite + '!important;background-repeat:no-repeat!important;background-position:0 -718px!important;background-size:auto!important;}' +
      '#side-balance:focus .side-ico,#side-balance.pressed .side-ico,#side-balance:active .side-ico{background-position:0 -826px!important;}' +
      '#side-search .side-ico{width:52px!important;height:52px!important;background-image:' + menuSprite + '!important;background-repeat:no-repeat!important;background-position:0 -924px!important;background-size:auto!important;}' +
      '#side-search:focus .side-ico,#side-search.pressed .side-ico,#side-search:active .side-ico{background-position:0 -1028px!important;}' +
      '#side-back .ico-back{width:50px!important;height:56px!important;background-image:' + menuSprite + '!important;background-repeat:no-repeat!important;background-position:0 -518px!important;background-size:auto!important;}' +
      '#side-back:focus .ico-back,#side-back.pressed .ico-back,#side-back:active .ico-back{background-position:0 -574px!important;}' +
      '#side-back .ico-close{width:42px!important;height:44px!important;background-image:' + menuSprite + '!important;background-repeat:no-repeat!important;background-position:0 -630px!important;background-size:auto!important;}' +
      '#side .hint,#side-balance .side-ico,#side-search .side-ico,#side-back .side-ico,#topbar .top-ico,.pg-arrow{-webkit-filter:' + iconFilter + '!important;filter:' + iconFilter + '!important;}' +
      /* Keep the original eShop sprite sheet on the PC portal too. The PC rule in
         eshop.css must keep its native pixel size or the sheet gets squeezed into
         each icon box after the page switches to PC layout. */
      '#topbar .top-ico{background-image:' + topSprite + '!important;background-repeat:no-repeat!important;background-size:auto!important;}' +
      '#topbar .ico-pencil{background-position:0 0!important;}#topbar .ico-charts{background-position:0 -123px!important;}#topbar .ico-news{background-position:0 -38px!important;}' +
      '#topbar .top-search .ico-search-o{background-position:0 -165px!important;}' +
      '.pg-arrow{background-image:' + pageSprite + '!important;background-repeat:no-repeat!important;background-size:auto!important;position:static!important;}' +
      '.pg-prev{background-position:0 -122px!important;}.pg-next{background-position:0 -184px!important;}' +
      '.pg-prev:focus,.pg-prev.pressed{background-position:0 -246px!important;}.pg-next:focus,.pg-next.pressed{background-position:0 -308px!important;}' :
      '#side .hint,#side-balance .side-ico,#side-search .side-ico,#side-back .side-ico.ico-back,#side-back .side-ico.ico-close,.vw-close{' +
      'background-image:url(/ninja/img/geisha/' + spriteSet + '.png?v=136)!important;}' +
      (DARK_MODE ? 'body.dark-mode #side-back .side-ico.ico-back,body.dark-mode #side-back:focus .side-ico.ico-back,' +
        'body.dark-mode #side-back.pressed .side-ico.ico-back,body.dark-mode #side-back:active .side-ico.ico-back{' +
        'background-image:url(/ninja/img/geisha/' + spriteSet + '.png?v=136)!important;}' : '') +
      '#topbar .top-ico{background-image:url(/ninja/img/geisha/' + topSet + '.png?v=134)!important;}' +
      '.pg-arrow{background-image:url(/ninja/img/geisha/' + pageSet + '.png?v=134)!important;}';
    var css = '#top-search,.top-search{border-color:' + c.main + '!important;}' + pcIcons +
      (DARK_MODE ? 'body.dark-mode #side .hint{background-image:url(/ninja/img/geisha/menu' + sprite + '.png?v=136)!important;}' : '') +
      '.badge{color:' + c.text + '!important;}.tp-stars{color:' + c.light + '!important;}' +
      '.lrow .rank{color:' + c.main + '!important;}.lrow.sel{border-color:' + c.main + '!important;}' +
      '.tab.on{background:' + c.main + '!important;background:-webkit-linear-gradient(top,' + c.soft + ' 0%,' + c.main + ' 100%)!important;border-color:' + c.deep + '!important;}' +
      '.pill-tab.on{background:' + c.light + '!important;background:-webkit-linear-gradient(top,' + c.soft + ' 0%,' + c.main + ' 100%)!important;}' +
      '.spinner{border-top-color:' + c.main + '!important;}.sec{border-left-color:' + c.light + '!important;}' +
      '.tsec:before{background-color:' + c.bright + '!important;}' +
      '.pg.on{background:' + c.main + '!important;background:-webkit-linear-gradient(top,' + c.soft + ' 0%,' + c.bright + ' 100%)!important;}' +
      '.side-item:focus .side-label,.side-item.pressed .side-label,.side-item:active .side-label,.side-item.cur .side-label,' +
      '.side-bottom.light:focus .side-label,.side-bottom.light.pressed .side-label,.side-bottom.light:active .side-label,' +
      'body.dark-mode #side-back.side-bottom.light:focus .side-label,body.dark-mode #side-back.side-bottom.light.pressed .side-label,' +
      'body.dark-mode #side-back.side-bottom.light:active .side-label,' +
      '.dlg-small,.sim-note,.rvopt.sel{color:' + c.hot + '!important;}' +
      '.side-bottom.light:focus,.side-bottom.light.pressed,.side-bottom.light:active{color:' + c.hot + '!important;}' +
      '.selbox:focus,.selbox.pressed,.selbox.focus,.erow-main:focus,.erow-main.pressed,.ncard:focus,.ncard.pressed,' +
      '.portrait:focus .pt-art,.portrait.pressed .pt-art,.shot3:focus,.shot3.pressed,.rvopt.sel,.cc-tbtn.sel,' +
      '.rel-btn:focus,.rel-btn.pressed{border-color:' + c.bright + '!important;}' +
      '.erow-buy:focus,.erow-buy.pressed,.erow-wish:focus,.erow-wish.pressed{box-shadow:inset 0 0 0 3px ' + c.bright + '!important;}' +
      '.pg:focus,.pg.pressed{box-shadow:0 0 0 3px ' + c.bright + ',0 3px 10px 0 rgba(0,0,0,.6)!important;}' +
      '.selbox:focus,.selbox.pressed,.selbox.focus{box-shadow:0 0 0 2px ' + c.bright + '!important;}' +
      '.chev{border-right-color:' + c.bright + '!important;border-bottom-color:' + c.bright + '!important;}' +
      '.rel-btn:focus .rel-arr,.rel-btn.pressed .rel-arr{border-color:' + c.bright + '!important;}' +
      '.ico-home,.ico-pencil,.ico-charts,.ico-news,.ico-check,.ico-list,.ico-download,.ico-gear,.ico-funds,.ico-music,.ico-dpad{' +
      '-webkit-filter:hue-rotate(' + c.iconHue + 'deg);filter:hue-rotate(' + c.iconHue + 'deg);}' +
      '.fi-prepaid,.fi-credit{-webkit-filter:hue-rotate(' + c.iconHue + 'deg);filter:hue-rotate(' + c.iconHue + 'deg);}' +
      '#topbar .top-ico,#side-balance .side-ico,#side-search .side-ico,#side-back .side-ico{-webkit-filter:none!important;filter:none!important;}' +
      '.upd-bar,#ticker-txt{color:' + c.text + '!important;}.dl-badge{background:' + c.bright + '!important;}' +
      '.accent-btn.sel{border-color:' + c.bright + '!important;}' +
      '.dark-mode .tick.ico-check:after,.dark-mode .chk.ico-check:after{border-color:' + c.bright + '!important;}';
    var iconNames = ['home','pencil','charts','news','check','list','download','gear','activity','funds','music','dpad','search-o'];
    var iconCss = '', ii;
    for (ii = 0; ii < iconNames.length; ii++)
      iconCss += '.ico-' + iconNames[ii] + '{background-image:url(/ninja/img/' + iconNames[ii] + sprite + (DARK_MODE ? '-dark' : '') + '.svg?v=156)!important;-webkit-filter:none!important;filter:none!important;}';
    iconCss += '.fi-prepaid{background-image:url(/ninja/img/geisha/ico_money06_prepaid' + sprite + '.png?v=134)!important;-webkit-filter:none!important;filter:none!important;}' +
      '.fi-credit{background-image:url(/ninja/img/geisha/ico_money06_credit' + sprite + '.png?v=134)!important;-webkit-filter:none!important;filter:none!important;}';
    css += iconCss;
    var style = document.getElementById('wiiueshop-accent-style');
    if (!style) { style = document.createElement('style'); style.id = 'wiiueshop-accent-style'; document.head.appendChild(style); }
    style.textContent = css;
  }
  applyAccent();

  function applyDarkMode() {
    if (DARK_MODE) {
      addClass(document.documentElement, 'dark-mode');
      addClass(document.body, 'dark-mode');
    } else {
      delClass(document.documentElement, 'dark-mode');
      delClass(document.body, 'dark-mode');
    }
    applyAccent();
  }
  applyDarkMode();

  // ------------------------------------------------------------------ language
  var LANGS = window.WIIUESHOP_LANGS || [{ id: 'en', name: 'English' }];
  var TEXT = window.WIIUESHOP_TEXT || {};
  var LANG = 1; // English default
  function hasLang(id) {
    for (var i = 0; i < LANGS.length; i++) if (LANGS[i].id === id) return true;
    return false;
  }
  function setLang(id) {
    for (var i = 0; i < LANGS.length; i++) if (LANGS[i].id === id) { LANG = i; return; }
    for (i = 0; i < LANGS.length; i++) if (LANGS[i].id === 'en') { LANG = i; return; }
    LANG = 0;
  }
  var SYS_LANG_NUM = { 0: 'ja', 1: 'en', 2: 'fr', 3: 'de', 4: 'it', 5: 'es', 8: 'nl', 9: 'pt' };
  function normLang(v) {
    if (v == null) return null;
    if (typeof v === 'number' || /^\d+$/.test(String(v))) return SYS_LANG_NUM[parseInt(v, 10)] || 'en';
    var s = String(v).toLowerCase().replace(/^\s+|\s+$/g, '').replace(/_/g, '-');
    if (!s) return null;
    var names = { japanese: 'ja', english: 'en', french: 'fr', german: 'de', italian: 'it', spanish: 'es', dutch: 'nl', portuguese: 'pt' };
    if (names[s]) return names[s];
    var p = s.split('-')[0];
    return hasLang(p) ? p : 'en';
  }
  function detectConsoleLang() {
    try {
      var ss = window.wiiuSystemSetting;
      if (ss && typeof ss.getLanguage === 'function') {
        var l = normLang(ss.getLanguage());
        if (l) return l;
      }
    } catch (e) {}
    try {
      var nav = navigator.language || navigator.userLanguage || '';
      if (nav) return normLang(nav) || 'en';
    } catch (e) {}
    return 'en';
  }
  var LANG_MIGRATION_VER = '1.4.2';
  var savedLang = load('lang', null);
  var langMigVer = load('lang_v', '');
  if (langMigVer !== LANG_MIGRATION_VER) {
    setLang(detectConsoleLang());
    save('lang', LANGS[LANG].id);
    save('lang_v', LANG_MIGRATION_VER);
  } else {
    setLang(savedLang || 'en');
  }
  // T('key', a, b, ...): text in the chosen language (HTML-safe keys only contain <br>).
  // {0}, {1}, ... are replaced by the arguments after the key.
  function T(k, a, b) {
    var e = TEXT[k], s = e ? (e[LANG] || e[1] || e[0]) : k;
    for (var i = 1; i < arguments.length; i++) if (arguments[i] != null) s = s.split('{' + (i - 1) + '}').join(arguments[i]);
    return s;
  }

  // ------------------------------------------------------------------ native APIs
  var B = null;
  try { B = window.wiiuBrowser || null; } catch (e) {}
  if (B) {
    try { B.endStartUp(true); report('startup-ok'); } catch (e) { report('startup-error:' + e); }
    // HOME is unlocked once the plugin answers /nus/status (watchNus -> homeLock): a page reload
    // during a Download Management handoff must not unlock the button before that job is over.
  } else report('browser-missing');

  // Discovery: list what each native object offers (sent once to the PC log).
  (function () {
    var names = ['wiiuSound', 'wiiuBrowser', 'wiiuDevice', 'wiiuSystemSetting', 'wiiuEC', 'wiiuDialog', 'wiiu'];
    for (var i = 0; i < names.length; i++) {
      try {
        var o = window[names[i]], k = [];
        if (!o) continue;
        for (var p in o) k.push(p);
        report('api:' + names[i] + ':' + k.join(','), true);
      } catch (e) {}
    }
  })();

  function closeApp() {
    try { if (B) { B.closeApplication(); return; } } catch (e) {}
    dialog(T('not_console'), [{ label: T('ok'), primary: true }]);
  }

  // System sounds (names from the applet's own sound archive, wiiu_sounddata.bfsar)
  var SND = {
    decide: 'SE_WOOD_DECIDE', back: 'SE_WOOD_BACK', cursor: 'SE_CMN_CURSOR_SELECT', dialog: 'SE_WOOD_OPEN_MENU',
    check: 'SE_WOOD_CHECKBUTTON_CHECK', uncheck: 'SE_WOOD_CHECKBUTTON_UNCHECK', tab: 'SE_WOOD_SELECT_TAB',
    banner: 'SE_WOOD_SELECT_BANNER', error: 'SE_WOOD_INVALID', top: 'SE_WOOD_TOP', ok: 'SE_WOOD_OK', radio: 'SE_WOOD_RADIOBUTTON_CHECK'
  };
  function sound(n) {
    var name = SND[n] || n;
    try { if (window.wiiuSound) wiiuSound.playSoundByName(name, 1); } catch (e) { report('snd-error:' + name + ':' + e, true); }
  }

  // Background music switch for the download screens (the original eShop plays the Settings music there).
  // The applet's BGM call is not documented: use one only if the native object really offers it.
  var BGM_FN = null;
  (function () {
    try {
      var s = window.wiiuSound;
      if (!s) return;
      var cands = ['playBgmByName', 'playBGMByName', 'playBgm', 'playBGM', 'changeBgm', 'changeBGM', 'setBgm', 'setBGM'];
      for (var i = 0; i < cands.length; i++) if (typeof s[cands[i]] === 'function') { BGM_FN = cands[i]; break; }
      report('bgm-fn:' + (BGM_FN || 'none'), true);
    } catch (e) {}
  })();
  var bgmNow = 'main';
  function bgmFor(view) {
    var selected = (PLUG && PLUG.bgm) || load('bgm', 'auto');
    // A track chosen in Settings is persistent. Only auto mode follows the applet's
    // normal main/settings transitions while navigating through the store.
    if (selected !== 'auto') return;
    var want = (view === 'dl' || view === 'dlc' || view === 'dlp') ? 'setting' : 'main';
    if (want === bgmNow || !BGM_FN) return;
    bgmNow = want;
    var name = want === 'setting' ? 'BGM_WOOD_SETTING' : 'BGM_WOOD_MAIN';
    try { wiiuSound[BGM_FN](name); report('bgm-switch:' + name, true); } catch (e) { report('bgm-switch-error:' + e, true); }
  }

  // ------------------------------------------------------------------ The Wii U eShop plugin
  // The plugin serves this page through 127.0.0.1 inside the eShop; its own endpoints are under /__plugin__/.
  var LOCAL = 'http://127.0.0.1:8571';
  var PLUG = null; // /ping answer once the plugin answered
  var lastApiError = '';
  function api(path, done, timeoutMs, base) {
    var x = new XMLHttpRequest(), finished = false;
    var t = setTimeout(function () { if (finished) return; finished = true; lastApiError = 'timeout'; try { x.abort(); } catch (e) {} done(null); }, timeoutMs || 5000);
    x.onreadystatechange = function () {
      if (x.readyState !== 4 || finished) return;
      finished = true; clearTimeout(t);
      var j = null;
      if (x.status === 200) { try { j = JSON.parse(x.responseText); } catch (e) { lastApiError = 'json'; } }
      else lastApiError = 'status ' + x.status;
      done(j);
    };
    try { x.open('GET', (base || LOCAL) + path + (path.indexOf('?') < 0 ? '?' : '&') + 't=' + new Date().getTime(), true); x.send(null); }
    catch (e) { finished = true; clearTimeout(t); lastApiError = 'exception ' + e; done(null); }
  }

  function findPlugin(done) {
    var bases = ['/__plugin__', 'http://127.0.0.1:8571', 'http://localhost:8571'], i = 0;
    function next() {
      if (i >= bases.length) { done(null); return; }
      var b = bases[i++];
      api('/ping', function (j) {
        if (!findPlugin.quiet || (j && j.v)) report('ping ' + b + ': ' + (j && j.v ? 'ok' : lastApiError));
        if (j && j.v) { LOCAL = b; done(j); return; }
        if (i === bases.length && bases.length === 3) {
          var x = new XMLHttpRequest(), wdone = false, wt = null;
          function wfinish(ip) {
            if (wdone) return;
            wdone = true;
            if (wt) clearTimeout(wt);
            if (ip) bases.push('http://' + ip + ':8571');
            next();
          }
          x.onreadystatechange = function () {
            if (x.readyState !== 4) return;
            wfinish(x.status === 200 && /^[0-9.]+$/.test(x.responseText) ? x.responseText : null);
          };
          // A whoami request that never answers must not stop plugin discovery for the session.
          wt = setTimeout(function () { try { x.abort(); } catch (e) {} wfinish(null); }, 4000);
          try { x.open('GET', '/__wiiueshop__/whoami?t=' + new Date().getTime(), true); x.send(null); } catch (e) { wfinish(null); }
          return;
        }
        next();
      }, 2500, b);
    }
    next();
  }

  // Background music. "Automatic" = the user's own seasonal files on the SD (wiiu/wiiu-eshop/music/<season>.bfstm).
  var SEASON_KEYS = ['christmas', 'halloween', 'winter', 'spring', 'summer', 'autumn'];
  var SEASON_OLD = { navidad: 'christmas', invierno: 'winter', primavera: 'spring', verano: 'summer', otono: 'autumn' };
  function seasonName(s) {
    s = SEASON_OLD[s] || s;
    for (var i = 0; i < SEASON_KEYS.length; i++) if (SEASON_KEYS[i] === s) return T('s_' + s);
    return s;
  }
  function bgmList() {
    var l = [
      { id: 'auto', name: T('bgm_auto'), sub: T('bgm_auto_sub') },
      { id: 'BGM_WOOD_MAIN', name: T('bgm_main'), sub: T('bgm_main_sub') },
      { id: 'BGM_WOOD_SETTING', name: T('bgm_setting'), sub: T('bgm_setting_sub') },
      { id: 'BGM_WOOD_BOOT_0', name: T('bgm_boot'), sub: T('bgm_boot_sub') }
    ], m = (PLUG && PLUG.music) || [];
    for (var i = 0; i < m.length; i++) l.push({ id: 'sd:' + m[i], name: seasonName(m[i]), sub: T('your_file', 'wiiu/wiiu-eshop/music/' + m[i] + '.bfstm') });
    return l;
  }
  function saveBgm(id, done) {
    if (PLUG) {
      api('/bgm?id=' + encodeURIComponent(id), function (j) { report('bgm-save-local:' + id + ':' + (j && j.ok)); done(!!(j && j.ok)); });
      return;
    }
    var x = new XMLHttpRequest();
    x.open('GET', '/__wiiueshop__/bgm?id=' + encodeURIComponent(id) + '&t=' + new Date().getTime(), true);
    x.onreadystatechange = function () {
      if (x.readyState !== 4) return;
      done(x.status === 204);
    };
    x.send(null);
  }

  // The user's Mii: from the plugin (console account), else the PC server's copy.
  function getPid() {
    try {
      var n = window.wiiuNNA;
      if (!n) return null;
      var p = n.principalId;
      if (typeof p === 'function') p = n.principalId();
      p = parseInt(p, 10);
      return p > 0 ? p : null;
    } catch (e) { return null; }
  }
  var PID = getPid();
  var MII = '';
  function miiImg(className, src) {
    return '<img class="' + className + '"' + (src ? ' src="' + esc(src) + '"' : '') +
      ' onerror="this.onerror=null;this.removeAttribute(\'src\')" alt="">';
  }
  function loadMii() {
    var list = [];
    if (PLUG) list.push(LOCAL + '/mii.bmp?t=' + new Date().getTime());
    if (PID) list.push('/mii/' + PID + '.png');
    var im = new Image(), i = 0;
    function next() {
      if (i < list.length) { im.src = list[i++]; return; }
      var side = $('mii-side'); if (side) side.removeAttribute('src');
      var all = document.getElementsByTagName('img');
      for (var k = 0; k < all.length; k++) if (hasClass(all[k], 'mm2-mii')) all[k].removeAttribute('src');
    }
    im.onload = function () {
      MII = im.src;
      uploadMii(MII);
      var side = $('mii-side'); if (side) side.src = MII;
      var all = document.getElementsByTagName('img');
      for (var k = 0; k < all.length; k++) if (hasClass(all[k], 'mm2-mii')) all[k].src = MII;
    };
    im.onerror = next;
    next();
  }

  // Global reviews show each writer's Mii. The eShop's browser only reaches 127.0.0.1, so the plugin
  // sends this console's Mii to the reviews server (/grev/mii_up), at most once a week,
  // and the pictures come back through the plugin at /__rev__/mii/<pid>.png.
  function uploadMii(src) {
    if (!PLUG || !LOCAL || src.indexOf(LOCAL) !== 0) return; // the plugin adds the account itself
    var pid = PID || PLUG.pid || PLUG.user || 'me';
    var last = load('miiUp', null), now = new Date().getTime();
    if (last && last.pid === pid && now - last.t < 7 * 864e5) return;
    api('/grev/mii_up', function (j) {
      if (j && j.ok) save('miiUp', { pid: pid, t: now });
      report('mii-up:' + (j ? (j.ok ? 'ok' : j.err) : lastApiError));
    }, 20000);
  }


  // ------------------------------------------------------------------ state
  var data = { title: 'The Wii U eShop', balance: '$0.00', items: [], news: [], sections: [] };
  var byId = {};
  var ARCHIVE_DATA = null, ARCHIVE_LOADING = false, ARCHIVE_ERROR = false, ARCHIVE_QUALITY = {};
  var ARCHIVE_QUERY = '', ARCHIVE_SEARCH_PAGE = 1;
  var wish = load('wish', {});
  var dialogOpen = false;
  var dialogButtons = [];
  var scrollPos = {};


  // ------------------------------------------------------------------ art
  function gradStyle(it) {
    var c = it.color || '#7a7a7a';
    return 'background:' + c + ';background:-webkit-linear-gradient(-45deg,' + shade(c, 0.25) + ' 0%,' + c + ' 55%,' + shade(c, -0.25) + ' 100%)';
  }
  function genArt(it, kind) {
    var bg = gradStyle(it);
    if (kind === 'icon') return '<span class="gen" style="' + bg + '"><span class="big">' + esc(initials(it.name)) + '</span></span>';
    return '<span class="gen" style="' + bg + '"><span class="big">' + esc(it.name) + '</span><span class="sub">' + esc(it.publisher || '') + '</span></span>';
  }
  function art(it, kind) {
    var src = kind === 'icon' ? it.icon : (kind === 'tile' ? (it.tile || it.icon) : it.banner);
    if (src) return pic(src);
    return genArt(it, kind === 'tile' ? 'icon' : kind);
  }
  function iconShapeClass(it) { return it && it.icon_shape === 'square' ? ' icon-square' : ''; }
  // Image proportions are stored with each app: custom stores can use square icons.
  function artAttr(src) {
    var p = artBasePath(src);
    return p ? ' data-art-path="' + esc(p) + '"' : '';
  }
  function pic(src) {
    var mat = DARK_MODE ? '#252c38' : '#ffffff';
    var artPath = artBasePath(src);
    return '<span class="pic"' + (artPath ? ' data-art-path="' + esc(artPath) + '"' : '') +
      ' style="background-image:url(\'' + esc(src).replace(/'/g, '%27') + '\');background-color:' + mat + '"></span>';
  }
  // This store's own texts (catalog.json) may carry translations: "i18n": {"en": {"description": "..."}}
  function loc(o, f) {
    var t = o && o.i18n && o.i18n[LANGS[LANG].id];
    return t && t[f] != null ? t[f] : (o ? o[f] : '');
  }
  function price(it) { var cents = priceCents(it); return cents ? money(cents) : T('free'); }
  function link(cls, act, arg, inner, extra) {
    return '<a href="#" class="' + cls + ' f" data-act="' + act + '"' + (arg != null ? ' data-arg="' + esc(arg) + '"' : '') + (extra || '') + '>' + inner + '</a>';
  }
  function nl2br(s) { return esc(s).replace(/\r?\n/g, '<br>'); }

  // ------------------------------------------------------------------ views
  var views = {};

  function row4(list, max) {
    var h = '<div class="row4">';
    for (var i = 0; i < list.length && (!max || i < max); i++) h += tileHtml(list[i]);
    return h + '</div>';
  }
  function seeAll(key, n, sort) { return '<div class="see-all">' + link('btn-white small', 'list', key + '|' + (sort || 'name') + '|1', esc(T('seeall', n))) + '</div>'; }

  // ---- Lists (categories, charts, search, wish list). key: 'top' | 'new' | 'cat:<c>' | 'wish' | 'q:<text>'
  var CAT_COLOR = { top: '#e8862a', 'new': '#2fa3d6', aroma: '#7b4fc9', game: '#e0532f', tool: '#2a8fd6', legacy: '#4a9a3a', emu: '#d6a21a',
    advanced: '#5a5a5a', concept: '#1aa39a', _misc: '#8a8a8a', wish: '#e0457b' };
  var PER_PAGE = 10;
  function dateNum(s) {
    var m = /^(\d{4})[-/](\d{1,2})[-/](\d{1,2})$/.exec(s || '');
    if (m) return +m[1] * 10000 + +m[2] * 100 + +m[3];
    m = /^(\d{1,2})\/(\d{1,2})\/(\d{4})$/.exec(s || '');
    return m ? +m[3] * 10000 + +m[2] * 100 + +m[1] : 0;
  }
  // Popularity order: real numeric download counts first (none in the catalogue today, but a
  // catalogue may carry them), then the archived real eShop best-seller chart position
  // (StoreMeta.rank, 1 = most popular), then the archived star-rating vote count, then name.
  // No count is ever invented.
  function byPopularity(a, b) {
    var ad = typeof a.downloads === 'number' && isFinite(a.downloads) ? a.downloads : -1;
    var bd = typeof b.downloads === 'number' && isFinite(b.downloads) ? b.downloads : -1;
    if (ad !== bd) return bd - ad;
    var ar = (window.StoreMeta && StoreMeta.rank) ? StoreMeta.rank(a.id) : 0;
    var br = (window.StoreMeta && StoreMeta.rank) ? StoreMeta.rank(b.id) : 0;
    if (ar || br) {
      if (!ar) return 1;
      if (!br) return -1;
      if (ar !== br) return ar - br;
    }
    var am = (window.StoreMeta && StoreMeta.meta) ? StoreMeta.meta(a.id) : null;
    var bm = (window.StoreMeta && StoreMeta.meta) ? StoreMeta.meta(b.id) : null;
    var av = (am && am.v) || 0, bv = (bm && bm.v) || 0;
    if (av !== bv) return bv - av;
    var an = String(a.name || '').toLowerCase(), bn = String(b.name || '').toLowerCase();
    return an < bn ? -1 : an > bn ? 1 : 0;
  }
  function sortList(l, how) {
    l = l.slice(0);
    if (how === 'name') l.sort(function (a, b) { return a.name.toLowerCase() < b.name.toLowerCase() ? -1 : 1; });
    else if (how === 'new') l.sort(function (a, b) { return dateNum(b.release) - dateNum(a.release); });
    else l.sort(byPopularity);
    return l;
  }

  // ---- Search: normalised + fuzzy title matching (ES5; works on the old Wii U WebKit).
  // Tiers: 0 exact after normalisation, 1 very close (small typo), 2 partial (substring or
  // every word starts a title word), 3 every word matches a title word with a small typo,
  // 4 publisher/genre/description. Within a tier: score, then popularity order.
  var SEARCH_NORM = {};
  var FOLD = {
    '\u00e0':'a','\u00e1':'a','\u00e2':'a','\u00e3':'a','\u00e4':'a','\u00e5':'a','\u0101':'a','\u0103':'a','\u0105':'a',
    '\u00e7':'c','\u0107':'c','\u0109':'c','\u010b':'c','\u010d':'c','\u010f':'d','\u0111':'d',
    '\u00e8':'e','\u00e9':'e','\u00ea':'e','\u00eb':'e','\u0113':'e','\u0115':'e','\u0117':'e','\u0119':'e','\u011b':'e',
    '\u011d':'g','\u011f':'g','\u0121':'g','\u0123':'g','\u0125':'h','\u0127':'h',
    '\u00ec':'i','\u00ed':'i','\u00ee':'i','\u00ef':'i','\u0129':'i','\u012b':'i','\u012d':'i','\u012f':'i','\u0131':'i',
    '\u0135':'j','\u0137':'k','\u013a':'l','\u013c':'l','\u013e':'l','\u0140':'l','\u0142':'l',
    '\u00f1':'n','\u0144':'n','\u0146':'n','\u0148':'n','\u0149':'n',
    '\u00f2':'o','\u00f3':'o','\u00f4':'o','\u00f5':'o','\u00f6':'o','\u00f8':'o','\u014d':'o','\u014f':'o','\u0151':'o',
    '\u0155':'r','\u0157':'r','\u0159':'r','\u015b':'s','\u015d':'s','\u015f':'s','\u0161':'s','\u00df':'ss',
    '\u0163':'t','\u0165':'t','\u0167':'t','\u00f9':'u','\u00fa':'u','\u00fb':'u','\u00fc':'u','\u0169':'u','\u016b':'u',
    '\u016d':'u','\u016f':'u','\u0171':'u','\u0173':'u','\u0175':'w','\u00fd':'y','\u00ff':'y','\u0177':'y',
    '\u017a':'z','\u017c':'z','\u017e':'z','\u00e6':'ae','\u0153':'oe','\u00fe':'th','\u00f0':'d'
  };
  function normText(s) {
    s = String(s == null ? '' : s).toLowerCase();
    try { if (s.normalize) s = s.normalize('NFD'); } catch (e) {}
    s = s.replace(/[\u0300-\u036f]/g, '');
    s = s.replace(/[^\x00-\x7f]/g, function (c) { var f = FOLD[c]; return f !== undefined ? f : c; });
    s = s.replace(/[\u2122\u00ae\u00a9\u2120]/g, ' ');
    s = s.replace(/['\u2018\u2019\u02bc\u201c\u201d"`\u00b4]/g, '');
    s = s.replace(/[\u0000-\u002f\u003a-\u0040\u005b-\u0060\u007b-\u00bf\u00d7\u00f7\u2000-\u206f\u2e00-\u2e7f\u3000-\u303f\uff00-\uff0f\uff1a-\uff20\uff3b-\uff40\uff5b-\uff65]/g, ' ');
    return s.replace(/\s+/g, ' ').replace(/^\s+|\s+$/g, '');
  }
  // Optimal string alignment distance (Levenshtein + adjacent swaps); stops above max.
  function editDist(a, b, max) {
    var la = a.length, lb = b.length;
    if (Math.abs(la - lb) > max) return max + 1;
    var prev2 = null, prev = [], cur, i, j;
    for (j = 0; j <= lb; j++) prev[j] = j;
    for (i = 1; i <= la; i++) {
      cur = [i];
      var rowMin = i;
      for (j = 1; j <= lb; j++) {
        var cost = a.charAt(i - 1) === b.charAt(j - 1) ? 0 : 1;
        var v = Math.min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost);
        if (i > 1 && j > 1 && a.charAt(i - 1) === b.charAt(j - 2) && a.charAt(i - 2) === b.charAt(j - 1)) {
          var tv = prev2[j - 2] + 1;
          if (tv < v) v = tv;
        }
        cur[j] = v;
        if (v < rowMin) rowMin = v;
      }
      if (rowMin > max) return max + 1;
      prev2 = prev;
      prev = cur;
    }
    return prev[lb];
  }
  function tokenDist(qt, tokens) {
    var lim = qt.length <= 3 ? 0 : (qt.length <= 7 ? 1 : 2);
    var best = lim + 1, i;
    for (i = 0; i < tokens.length; i++) {
      var t = tokens[i];
      if (qt === t) return 0;
      if (Math.abs(t.length - qt.length) > lim) continue;
      var d = editDist(qt, t, lim < best - 1 ? lim : best - 1);
      if (d < best) { best = d; if (best === 0) return 0; }
    }
    // -1: no title token is within the allowed typo distance, so the query token is unrelated.
    return best <= lim ? best : -1;
  }
  function normItem(it) {
    var c = SEARCH_NORM[it.id];
    if (c) return c;
    var norm = normText(it.name);
    c = { norm: norm, compact: norm.replace(/ /g, ''), tokens: norm ? norm.split(' ') : [] };
    SEARCH_NORM[it.id] = c;
    return c;
  }
  function searchTitles(q) {
    var qn = normText(q), out = [];
    if (!qn) return out;
    var qc = qn.replace(/ /g, ''), qt = qn.split(' '), sys = [], i;
    var allowFuzzy = qn.length >= 4;
    for (i = 0; i < data.items.length; i++) {
      var it = data.items[i], s = normItem(it), tier = -1, score = 0, a, b;
      if (s.norm === qn || (qc && s.compact === qc)) { tier = 0; score = 0; }
      else if (allowFuzzy) {
        // 1 edit for short/mid titles, 2 for long titles, 3 for very long titles: tolerant of
        // real typos without turning partial names ("mario party") into unrelated matches.
        var maxD = qn.length < 16 ? 1 : (qn.length < 24 ? 2 : 3);
        var d = editDist(s.norm, qn, maxD);
        if (d <= maxD) {
          // Numbers in the query ("Mario Party 10") must match exactly, so "Mario Party 2"
          // and "Mario Party DS" are not treated as a typo of "Mario Party 10".
          var numsOk = true;
          if (/[0-9]/.test(qn)) {
            for (a = 0; a < qt.length; a++) {
              if (/^[0-9]+$/.test(qt[a]) && s.tokens.indexOf(qt[a]) < 0) { numsOk = false; break; }
            }
          }
          if (numsOk) { tier = 1; score = d; }
        }
      }
      if (tier < 0) {
        var pos = s.norm.indexOf(qn);
        if (pos >= 0) { tier = 2; score = pos === 0 ? 0 : (s.norm.charAt(pos - 1) === ' ' ? 1 : 2); }
        else if (qc.length >= 3 && s.compact.indexOf(qc) >= 0) { tier = 2; score = 2; }
        else {
          var allPre = true, exactTokens = 0, ok = allowFuzzy, fscore = 0;
          for (a = 0; a < qt.length && allPre; a++) {
            var found = false, exact = false;
            for (b = 0; b < s.tokens.length; b++) {
              if (s.tokens[b] === qt[a]) { found = true; exact = true; break; }
              if (s.tokens[b].indexOf(qt[a]) === 0) found = true;
            }
            if (!found) allPre = false;
            else if (exact) exactTokens++;
          }
          if (allPre && qt.length) { tier = 2; score = 3 + (qt.length - exactTokens); }
          else if (ok) {
            for (a = 0; a < qt.length && ok; a++) {
              var td = tokenDist(qt[a], s.tokens);
              if (td < 0) ok = false; else fscore += td;
            }
            if (ok) { tier = 3; score = fscore; }
          }
        }
      }
      if (tier < 0 && qn.length >= 3) {
        var hay = normText((it.publisher || '') + ' ' + (it.genre || '') + ' ' + String(it.description || '').substr(0, 200));
        if (hay && hay.indexOf(qn) >= 0) { tier = 4; score = 0; }
      }
      if (tier >= 0) out.push({ it: it, tier: tier, score: score });
    }
    out.sort(function (x, y) {
      if (x.tier !== y.tier) return x.tier - y.tier;
      if (x.score !== y.score) return x.score - y.score;
      return byPopularity(x.it, y.it);
    });
    for (i = 0; i < out.length; i++) sys.push(out[i].it);
    return sys;
  }
  function listTitle(key) {
    if (key === 'top') return T('popular');
    if (key === 'new') return T('chart_new');
    if (key === 'own') return T('all_titles');
    if (key === 'wish') return T('wish_sec');
    if (key.indexOf('cat:') === 0) return ownCatName(key.substr(4));
    if (key.indexOf('own:') === 0) return ownCatName(key.substr(4));
    if (key.indexOf('store:') === 0) {
      var lk = key.substr(6);
      if (lk === '9001') return 'Wii U';
      var nm = (window.StoreMeta && StoreMeta.collectionName) ? StoreMeta.collectionName(lk) : '';
      if (!nm) { var lc = window.StoreMeta && StoreMeta.collection ? StoreMeta.collection(lk) : null; nm = lc ? lc.name : ''; }
      return nm || lk;
    }
    if (key === 'updates') return T('upd_title');
    if (key.indexOf('q:') === 0) return T('search') + ': ' + key.substr(2);
    return key;
  }
  // Console home tiles -> nus-info platform ids (see tools/build_nus_catalog.py).
  var CONSOLE_PLATFORMS = {
    '9100': [163],             // NES
    '9101': [164],             // Super Nintendo
    '9102': [170],             // Nintendo 64
    '9103': [168],             // Game Boy Advance
    '9104': [169],             // Nintendo DS
    '9105': [166],             // TurboGrafx-16
    '9004': [171],             // Wii
    '9001': [124, 125, 30]     // Wii U: games, Virtual Console and applications
  };
  function listItems(key) {
    var l = [], i, seen = {};
    if (key === 'top' || key === 'new' || key === 'own') { for (i = 0; i < data.items.length; i++) l.push(data.items[i]); }
    else if (key === 'wish') { for (i = 0; i < data.items.length; i++) if (wish[data.items[i].id]) l.push(data.items[i]); }
    else if (key.indexOf('cat:') === 0) { for (i = 0; i < data.items.length; i++) if (data.items[i].category === key.substr(4)) l.push(data.items[i]); }
    else if (key.indexOf('own:') === 0) { for (i = 0; i < data.items.length; i++) if (data.items[i].category === key.substr(4)) l.push(data.items[i]); }
    else if (key.indexOf('store:') === 0) {
      var skey = key.substr(6);
      var plats = CONSOLE_PLATFORMS[skey] || null;
      // Console categories: every catalogue title of that console (nus-info platform ids).
      if (plats) {
        for (i = 0; i < data.items.length; i++) {
          if (plats.indexOf(data.items[i].platform) >= 0) { l.push(data.items[i]); seen[data.items[i].id] = 1; }
        }
      }
      var col = (window.StoreMeta && StoreMeta.collection(skey)) || null, ids = col ? col.items : [];
      for (i = 0; i < ids.length; i++) {
        var id = ids[i];
        if (byId[id] && !seen[id]) { l.push(byId[id]); seen[id] = 1; continue; }
        if (!byId[id] && window.StoreMeta && StoreMeta.meta) {
          // Archived collection ids are mostly the Japanese listing's ids. Their NSUID is shared
          // across regions: map it to this region's catalogue item.
          var m = StoreMeta.meta(id);
          if (m && m.ns) {
            var rid = storeItemForNs(m.ns);
            if (rid && byId[rid] && !seen[rid] && (!plats || plats.indexOf(byId[rid].platform) >= 0)) { l.push(byId[rid]); seen[rid] = 1; }
          }
        }
      }
    }
    else if (key === 'updates') l = updList();
    else if (key.indexOf('q:') === 0) {
      l = searchTitles(key.substr(2));
    }
    return l;
  }
  function platform(it) {
    return T(kindOf(it) === 'plugin' ? 'plat_plugin' : 'plat_app');
  }

  // One row in the original eShop shelf layout (shelf02_01 / template_title).
  // The actions are the same The Wii U eShop actions: title, download (NUS -> Download Management), wish.
  function eRow(it, rank) {
    var owned = isOwned(it.id), inst = INST[it.id];
    var lm = (window.StoreMeta && StoreMeta.meta(it.id)) || null;
    var genre = it.genre || (lm && lm.g) || '';
    var rel = it.release || (lm && lm.r) || '';
    var sub = genre + (rel ? (genre ? ' \u00b7 ' : '') + rel : '');
    var status = '';
    if (rank) status += '<li class="status-conditional"><span>#' + rank + '</span></li>';
    if (lm && lm.s) status += '<li class="status-new"><span>&#9733; ' + (Math.round(lm.s * 10) / 10) + '</span></li>';
    var act;
    if (it.download && it.download.dest === 'nus') {
      if (owned) {
        if (inst) act = '<div class="disable"><span>' + esc(T('installed')) + '</span></div>';
        else if (dmActive(it.id)) act = link('purchase', 'queue', null, '<span>' + esc(T('dl_downloading')) + '</span>');
        else if (dmStateOf(it.id) === 'failed') act = link('purchase', 'dlretry', it.id, '<span>' + esc(T('dl_retry')) + '</span>');
        else act = link('purchase', 'dlretry', it.id, '<span>' + esc(T('download')) + '</span>');
      } else {
        act = link('purchase', 'buy', it.id, '<span>' + esc(T(hasPrice(it) ? 'buy_btn' : 'download')) + '</span>');
      }
    }
    else if (owned) act = '<div class="disable"><span>' + esc(T('owned_tag')) + '</span></div>';
    else if (it.download) act = link('purchase', 'download', it.id, '<span>' + esc(it.download.dest === 'nus' ? T('download') : T('goto_buy')) + '</span>');
    else act = '<div class="disable"><span>' + esc(T('soon')) + '</span></div>';
    return '<li class="m-list-item">' +
      (status ? '<ul class="list-status">' + status + '</ul>' : '') +
      link('list-title-outline', 'title', it.id,
        '<div class="list-title-icon"><div class="p-icon-wup-M">' + art(it, 'icon') + '</div></div>' +
        '<div class="list-title-summary">' +
          '<div class="name">' + esc(it.name) + '</div>' +
          '<div class="star-rating">' + rateLine(it.id) + '<span class="rate-dl">' + esc(it.downloads ? T('dl_count', it.downloads) : '') + '</span></div>' +
          '<div class="platform text-wup">' + esc(platform(it)) + '</div>' +
          '<div class="information"><span class="publisher">' + esc(it.publisher || '') + '</span>' +
            '<span class="rating">' + esc(sub) + '</span>' +
            '<div class="el-price"><span class="price">' + esc(owned ? T('owned_tag') : priceLabel(it)) + '</span></div></div>' +
        '</div>') +
      '<div class="list-title-action">' +
        '<div class="el-purchase">' + act + '</div>' +
        '<div class="el-wish">' + link('wish' + (wish[it.id] ? ' on' : ''), 'wish', it.id, '<span>' + (wish[it.id] ? esc(T('wish_on')) : T('wish_add')) + '</span>') + '</div>' +
      '</div></li>';
  }
  function pager(base, page, pages) {
    if (pages < 2) return '';
    var h = '<div class="pager">';
    if (page > 1) h += link('pg pg-arrow pg-prev', 'list', base + '|' + (page - 1), '');
    var from = Math.max(1, Math.min(page - 2, pages - 5)), to = Math.min(pages, from + 5);
    if (from > 1) h += link('pg', 'list', base + '|1', '1') + (from > 2 ? '<span class="pg-dots">…</span>' : '');
    for (var p = from; p <= to; p++) h += link('pg' + (p === page ? ' on' : ''), 'list', base + '|' + p, String(p));
    if (to < pages) h += (to < pages - 1 ? '<span class="pg-dots">…</span>' : '') + link('pg', 'list', base + '|' + pages, String(pages));
    if (page < pages) h += link('pg pg-arrow pg-next', 'list', base + '|' + (page + 1), '');
    return h + '</div>';
  }
  var SORTS = ['name', 'new', 'dl'];
  // #list/<key>|<sort>|<page>
  // Drop-down box like the original eShop: a real <select>, so the console opens its native list.
  // opts: [[value, label], ...]; value is the full hash argument of the view to show.
  function selBox(view, opts, cur) {
    var h = '<div class="selbox"><select class="selbox-sel f" data-act="select" data-view="' + view + '">', lbl = '';
    for (var i = 0; i < opts.length; i++) {
      var on = opts[i][0] === cur;
      if (on) lbl = opts[i][1];
      h += '<option value="' + esc(opts[i][0]) + '"' + (on ? ' selected' : '') + '>' + esc(opts[i][1]) + '</option>';
    }
    return h + '</select><span class="selbox-txt">' + esc(lbl) + '</span><span class="selbox-btn"><span class="tri"></span></span></div>';
  }
  var STORE_MISS = {};
  views.list = function (arg) {
    var p = String(arg || 'top').split('|'), key = p[0];
    var isQ = key.indexOf('q:') === 0, isStore = key.indexOf('store:') === 0;
    // Default order is popularity (most downloaded / best-seller chart), never A-Z.
    var sort = p[1] || (key === 'new' ? 'new' : 'dl'), page = parseInt(p[2], 10) || 1;
    var lcol = null, lmiss = 0;
    if (isStore && window.StoreMeta) {
      var lkey = key.substr(6);
      lcol = StoreMeta.collection(lkey);
      lmiss = STORE_MISS[lkey] || 0;
      if (!lcol && StoreMeta.wantCollection) {
        if (StoreMeta.indexFailed && StoreMeta.indexFailed()) {
          lmiss = 4;
          STORE_MISS[lkey] = 4;
        } else if (lmiss !== 1) {
          STORE_MISS[lkey] = 1;
          lmiss = 1;
          (function (lk) {
            StoreMeta.wantCollection(lk, function (c) {
              if (c && c.items) STORE_MISS[lk] = 2;
              else if (StoreMeta.indexFailed && StoreMeta.indexFailed()) STORE_MISS[lk] = 4;
              else STORE_MISS[lk] = 3;
              // Always re-render when the request settles (success, missing or error).
              setTimeout(function () {
                var ph = parseHash();
                if (ph.view === 'list' && String(ph.arg || '').indexOf('store:' + lk) === 0) refreshIf(['list']);
              }, 0);
            });
          })(lkey);
        }
      }
    }
    var rawList = listItems(key);
    // A search list keeps the relevance order (tiers + popularity within a tier) for its default
    // sort; an explicit A-Z / newest choice still re-sorts it.
    var l = (isQ && sort === 'dl') ? rawList : sortList(rawList, sort), pages = Math.max(1, Math.ceil(l.length / PER_PAGE));
    if (page > pages) page = pages;
    var curSort = key + '|' + sort + '|1';
    var opts = [[key + '|dl|1', T('sort_dl')], [key + '|name|1', T('sort_name')], [key + '|new|1', T('sort_new')]];
    var sortSel = '<select id="el-sort" class="f" data-act="select" data-view="list">';
    for (var oi = 0; oi < opts.length; oi++) sortSel += '<option value="' + esc(opts[oi][0]) + '"' + (opts[oi][0] === curSort ? ' selected' : '') + '>' + esc(opts[oi][1]) + '</option>';
    sortSel += '</select>';
    var h = '<div id="shelf01_01" class="store-page store-shelf">' +
      '<div id="shelf-header"><div id="el-header" class="shelf-headline"><h1>' + esc(listTitle(key)) + '</h1><span>' + esc(T('items_n', l.length)) + '</span></div>' +
      '<div class="shelf-filter"><span>' + esc(T('sort_by')) + '</span> ' + sortSel + '</div></div>' +
      '<div id="shelf-main">' + pager(key + '|' + sort, page, pages) +
      '<ul id="shelf-list" class="shelf-list-item list-item">';
    if (!l.length) {
      var emptyHtml;
      if (lmiss === 1) emptyHtml = esc(T('loading'));
      else if (lmiss === 4) emptyHtml = esc(T('list_load_fail')) + ' ' + link('btn-white small', 'store-retry', key.substr(6), esc(T('archive_retry')));
      else emptyHtml = esc(T(isQ || isStore ? 'no_results' : 'acq_none'));
      return h + '</ul><div class="empty">' + emptyHtml + '</div></div></div>';
    }
    for (var i = (page - 1) * PER_PAGE; i < l.length && i < page * PER_PAGE; i++) h += eRow(l[i]);
    return h + '</ul>' + pager(key + '|' + sort, page, pages) + '</div></div>';
  };
  views.cat = function (c) { return views.list('cat:' + c); };

  // ---- Home
  // Categories of this store's own catalog: catalog.json "categories": [{ "id", "name" | "i18n" }],
  // or just the "category" text of each item.
  function ownCatName(c) {
    var cs = data.categories || [];
    for (var i = 0; i < cs.length; i++) if (cs[i].id === c) return loc(cs[i], 'name') || c;
    return c;
  }
  function ownCats() {
    var seen = {}, l = [], i, cs = data.categories || [];
    for (i = 0; i < cs.length; i++) if (cs[i].id && !seen[cs[i].id]) { seen[cs[i].id] = 1; l.push(cs[i].id); }
    for (i = 0; i < data.items.length; i++) {
      var c = data.items[i].category;
      if (c && !seen[c]) { seen[c] = 1; l.push(c); }
    }
    return l;
  }
  function updList() {
    var l = [];
    for (var i = 0; i < data.items.length; i++) if (isUpdate(data.items[i])) l.push(data.items[i]);
    return l;
  }
  function portrait(key, title, list) {
    var c = CAT_COLOR[key.replace('cat:', '')] || '#888';
    var bg = 'background:' + c + ';background:-webkit-linear-gradient(-60deg,' + shade(c, 0.3) + ' 0%,' + c + ' 50%,' + shade(c, -0.25) + ' 100%)';
    var count = Math.min(list.length, 4), icons = '', i, it, slot;
    for (i = 0; i < count; i++) {
      it = list[i]; slot = i + 1;
      icons += '<span class="pt-ic pt-ic' + slot + (count === 1 ? ' single' : '') + iconShapeClass(it) + '">' + art(it, 'icon') + '</span>';
    }
    return link('portrait', 'list', key,
      '<span class="pt-art" style="' + bg + '">' +
        '<span class="pt-dots"></span>' +
        icons +
      '</span><span class="pt-cap">' + esc(title) + '</span>');
  }
  views.home = function () {
    // Original-style Wii U eShop front page: only the archived home tiles/banners of the
    // original store (StoreMeta.homeHtml), each linked to a title, list, collection or the
    // Archived Videos browser. No extra shelves are added.
    var h = '';
    if (window.StoreMeta && StoreMeta.homeHtml) h += StoreMeta.homeHtml(storeTileTarget);
    if (!h && data.items.length) {
      // Metadata not loaded yet (or empty): plain original-style portrait grid as a fallback.
      h = '<div class="pgrid">';
      for (var i = 0; i < data.items.length && i < 24; i++) h += portrait('title:' + data.items[i].id, data.items[i].name, [data.items[i]]);
      h += '</div>';
    }
    return h;
  };

  function archiveImage(url) {
    var m = /^https:\/\/kanzashi-wup\.cdn\.nintendo\.net\/i\/([0-9a-f]{64}\.jpg)$/i.exec(url || '');
    if (!m) return '';
    // Keep thumbnails same-origin so the legacy Wii U browser needs no external
    // CDN certificate, Wayback replay, CORS permission, or image proxy route.
    return '/archive-thumbs/' + m[1].toLowerCase();
  }
  function archiveStreamUrl(name) {
    if (!/^[0-9a-f]{64}\.mp4$/i.test(name || '')) return '';
    var lower = name.toLowerCase();
    var capture = ARCHIVE_DATA && ARCHIVE_DATA.captures && ARCHIVE_DATA.captures[lower];
    if (capture && /^\d{14}$/.test(capture.timestamp || '')) {
      // Wii U: the plugin relays the archived MP4 from the Internet Archive over HTTP with
      // byte ranges (same-origin local server). A PC preview uses the shop server's
      // /ninja/wayback/ route, which streams the same capture. The old Cloudflare Worker is gone.
      if (!PC_WEB) return ARCHIVE_PROXY ? '/__archive__/' + capture.timestamp + '/' + lower : '';
      return '/ninja/wayback/' + lower;
    }
    // No Wayback capture: the old Nintendo CDN host is dead, so report the failure at once.
    return '';
  }
  function archiveCount(genre) {
    var n = 0, vs = ARCHIVE_DATA ? ARCHIVE_DATA.videos : [];
    for (var i = 0; i < vs.length; i++) if (!genre || vs[i].genres.indexOf(genre) >= 0) n++;
    return n;
  }
  function archiveFilterMatches(video, filter) {
    var text = (video.name + ' ' + video.title).toLowerCase();
    if (filter === 'switch') return /\bswitch\b/.test(text);
    if (filter === 'reviews') return /\breviews?\b/.test(text);
    return /^nintendo/i.test(video.publisher || '') || /\bnintendo\s+(direct|minute|switch|3ds|wii|presents?)\b/i.test(text);
  }
  function archiveFilterCount(filter) {
    var n = 0, vs = ARCHIVE_DATA ? ARCHIVE_DATA.videos : [];
    for (var i = 0; i < vs.length; i++) if (archiveFilterMatches(vs[i], filter)) n++;
    return n;
  }
  function archiveFilterTile(filter, label) {
    var count = archiveFilterCount(filter);
    var representative = null, videos = ARCHIVE_DATA ? ARCHIVE_DATA.videos : [];
    for (var i = 0; i < videos.length; i++) if (archiveFilterMatches(videos[i], filter)) { representative = videos[i]; break; }
    var image = representative ? archiveImage(representative.icon || representative.banner) : '';
    var art = '<span class="pt-art archive-art"' + artAttr(image) + (image ? ' style="background-image:url(\'' + esc(image) + '\')"' : '') + '>' +
      (image ? '' : '<span class="pt-dots"></span>') + '<span class="archive-glyph">&#9654;</span></span>';
    return link('portrait', 'archive-filter', filter,
      art +
      '<span class="pt-cap">' + esc(label) + '<small>' + esc(count) + '</small></span>');
  }
  function archiveSearchResults() {
    var q = String(ARCHIVE_QUERY || '').toLowerCase().replace(/^\s+|\s+$/g, ''), list = [];
    if (!q) return '';
    var vs = ARCHIVE_DATA.videos;
    for (var i = 0; i < vs.length; i++) {
      var haystack = (vs[i].name + ' ' + vs[i].title + ' ' + vs[i].publisher + ' ' + vs[i].genres.join(' ')).toLowerCase();
      if (haystack.indexOf(q) >= 0) list.push(vs[i]);
    }
    if (!list.length) return '<div class="empty">' + esc(T('no_results')) + '</div>';
    var pageSize = 12, pages = Math.ceil(list.length / pageSize);
    ARCHIVE_SEARCH_PAGE = Math.max(1, Math.min(ARCHIVE_SEARCH_PAGE, pages));
    var h = '<div class="archive-total">' + esc(T('items_n', list.length)) + '</div>';
    if (pages > 1) {
      h += '<div class="archive-pager">';
      if (ARCHIVE_SEARCH_PAGE > 1) h += link('pg', 'archive-search-page', String(ARCHIVE_SEARCH_PAGE - 1), '‹');
      h += '<span>' + esc(ARCHIVE_SEARCH_PAGE + ' / ' + pages) + '</span>';
      if (ARCHIVE_SEARCH_PAGE < pages) h += link('pg', 'archive-search-page', String(ARCHIVE_SEARCH_PAGE + 1), '›');
      h += '</div>';
    }
    for (i = (ARCHIVE_SEARCH_PAGE - 1) * pageSize; i < list.length && i < ARCHIVE_SEARCH_PAGE * pageSize; i++) h += archiveVideoRow(list[i]);
    return h;
  }
  function updateArchiveSearch() {
    var results = $('archive-search-results'), browse = $('archive-browse');
    if (results) results.innerHTML = archiveSearchResults();
    if (browse) browse.style.display = ARCHIVE_QUERY.replace(/^\s+|\s+$/g, '') ? 'none' : '';
    artKick();
  }
  function archiveGenreTile(genre) {
    var first = null, vs = ARCHIVE_DATA.videos;
    for (var i = 0; i < vs.length; i++) if (vs[i].genres.indexOf(genre) >= 0) { first = vs[i]; break; }
    var image = first ? archiveImage(first.banner || first.icon) : '';
    var art = image ? '<span class="pt-art archive-art"' + artAttr(image) + ' style="background-image:url(\'' + esc(image) + '\')"></span>' :
      '<span class="pt-art archive-art"><span class="pt-dots"></span><span class="archive-glyph">&#9654;</span></span>';
    return link('portrait', 'archive-category', genre,
      art + '<span class="pt-cap">' + esc(genre) + '<small>' + esc(archiveCount(genre)) + '</small></span>');
  }
  function archiveVideoRow(video) {
    var image = archiveImage(video.icon || video.banner);
    return link('archive-row', 'archive-video', video.id,
      '<span class="archive-thumb">' + (image ? '<img src="' + esc(image) + '" alt=""' + artAttr(image) + '>' : '') + '<span class="archive-thumb-play">&#9654;</span></span>' +
      '<span class="archive-row-copy"><b>' + esc(video.name) + '</b><small>' + esc(video.title || video.genres.join(' · ')) + (video.duration ? ' · ' + esc(formatDuration(video.duration)) : '') + '</small></span><span class="archive-chevron">›</span>');
  }
  function formatDuration(seconds) {
    seconds = parseInt(seconds, 10) || 0;
    return Math.floor(seconds / 60) + ':' + ('0' + (seconds % 60)).slice(-2);
  }
  function archiveFind(id) {
    if (!ARCHIVE_DATA) return null;
    for (var i = 0; i < ARCHIVE_DATA.videos.length; i++) if (ARCHIVE_DATA.videos[i].id === id) return ARCHIVE_DATA.videos[i];
    return null;
  }
  views.archive = function () {
    var h = crumb(T('archived_videos')) + '<div class="archive-search-wrap"><input class="field f" id="archive-search" data-act="input" placeholder="' + esc(T('archive_search')) + '" value="' + esc(ARCHIVE_QUERY) + '" autocomplete="off"></div>' +
      '<div id="archive-search-results">' + archiveSearchResults() + '</div><div id="archive-browse"' + (ARCHIVE_QUERY.replace(/^\s+|\s+$/g, '') ? ' style="display:none"' : '') + '>' +
      '<div class="section-title">' + esc(T('archive_specials')) + '</div><div class="pgrid archive-genres archive-specials">' +
      archiveFilterTile('nintendo', T('archive_nintendo')) + archiveFilterTile('switch', T('archive_switch')) + archiveFilterTile('reviews', T('archive_reviews')) +
      '</div><div class="section-title">' + esc(T('archive_genres')) + '</div><div class="pgrid archive-genres">';
    for (var i = 0; i < ARCHIVE_DATA.genres.length; i++) h += archiveGenreTile(ARCHIVE_DATA.genres[i]);
    h += '</div><div class="archive-total">' + esc(T('archive_video_count', ARCHIVE_DATA.videos.length)) + '</div></div>';
    return h;
  };
  views['archive-filter'] = function (arg) {
    var parts = String(arg || '').split('|'), filter = parts[0], page = Math.max(1, parseInt(parts[1], 10) || 1), list = [];
    for (var i = 0; i < ARCHIVE_DATA.videos.length; i++) if (archiveFilterMatches(ARCHIVE_DATA.videos[i], filter)) list.push(ARCHIVE_DATA.videos[i]);
    var pageSize = 12, pages = Math.max(1, Math.ceil(list.length / pageSize));
    if (page > pages) page = pages;
    var label = filter === 'switch' ? T('archive_switch') : filter === 'reviews' ? T('archive_reviews') : T('archive_nintendo');
    var h = crumb(T('archived_videos')) + '<div class="section-title">' + esc(label) + '</div><div class="archive-total">' + esc(T('items_n', list.length)) + '</div>';
    if (pages > 1) {
      h += '<div class="archive-pager">';
      if (page > 1) h += link('pg', 'archive-filter', filter + '|' + (page - 1), '‹');
      h += '<span>' + esc(page + ' / ' + pages) + '</span>';
      if (page < pages) h += link('pg', 'archive-filter', filter + '|' + (page + 1), '›');
      h += '</div>';
    }
    for (i = (page - 1) * pageSize; i < list.length && i < page * pageSize; i++) h += archiveVideoRow(list[i]);
    return h;
  };
  views['archive-category'] = function (arg) {
    var parts = String(arg || '').split('|'), genre = parts[0], page = Math.max(1, parseInt(parts[1], 10) || 1);
    var matching = [], pageSize = 12;
    for (var i = 0; i < ARCHIVE_DATA.videos.length; i++) if (ARCHIVE_DATA.videos[i].genres.indexOf(genre) >= 0) matching.push(ARCHIVE_DATA.videos[i]);
    var pages = Math.max(1, Math.ceil(matching.length / pageSize));
    if (page > pages) page = pages;
    var h = crumb(T('archived_videos')) + '<div class="section-title">' + esc(genre || T('archive_other')) + '</div>';
    if (pages > 1) {
      h += '<div class="archive-pager">';
      if (page > 1) h += link('pg', 'archive-category', genre + '|' + (page - 1), '‹');
      h += '<span>' + esc(page + ' / ' + pages) + '</span>';
      if (page < pages) h += link('pg', 'archive-category', genre + '|' + (page + 1), '›');
      h += '</div>';
    }
    if (!matching.length) return h + '<div class="empty">' + esc(T('no_results')) + '</div>';
    for (i = (page - 1) * pageSize; i < matching.length && i < page * pageSize; i++) h += archiveVideoRow(matching[i]);
    return h;
  };
  // ---- Archived videos: the player follows the original LarpShop code. On the console a hidden
  // 1x1 <video> element per quality (hq / lq) is filled with the stream URL; Play calls load()
  // and play() and switches window.wiiu.videoplayer.viewMode to false (native full-screen
  // player). The browser then fires "wiiu_videoplayer_end" on the element: the handler calls
  // window.wiiu.videoplayer.end() and returns to the previous page. On a PC the same streams
  // play in an inline <video controls>. Nothing here runs while another page is open.
  var ARCHIVE_PLAYING = false, ARCHIVE_PLAYER_VID = null, ARCHIVE_PLAYER_EL = null, ARCHIVE_STATE = 'idle', ARCHIVE_TIMER = null, LAST_VIEW = '';
  var ARCHIVE_START_MS = 30000, ARCHIVE_STALL_MS = 30000;
  function isWiiUVideo() {
    try { return !PC_WEB && !!(window.wiiu && window.wiiu.videoplayer); } catch (e) { return false; }
  }
  function archiveVideoUrl(video, quality) {
    var q = quality === 'lq' ? 'lq' : 'hq';
    var streams = video && video.streams ? video.streams : {};
    var hash = streams[q] || streams.hq || streams.lq;
    return hash ? archiveStreamUrl(hash) : '';
  }
  function archivePlayerStatus(msg) {
    var el = $('archive-player-status');
    if (el) el.innerHTML = msg ? esc(msg) : '';
  }
  function archiveClearTimer() {
    if (ARCHIVE_TIMER) { clearTimeout(ARCHIVE_TIMER); ARCHIVE_TIMER = null; }
  }
  // A watchdog for loading and for a stalled buffer: a stream that never starts, or stops
  // sending data, shows an error instead of loading forever.
  function archiveArm(ms, vid) {
    archiveClearTimer();
    ARCHIVE_TIMER = setTimeout(function () {
      ARCHIVE_TIMER = null;
      if (ARCHIVE_PLAYER_VID === vid && ARCHIVE_PLAYING && ARCHIVE_STATE !== 'playing') archiveVideoFailed();
    }, ms);
  }
  function archivePlaybackStarted() {
    if (!ARCHIVE_PLAYING) return;
    archiveClearTimer();
    ARCHIVE_STATE = 'playing';
    archivePlayerStatus('');
  }
  function archivePlaybackBuffering() {
    if (!ARCHIVE_PLAYING) return;
    ARCHIVE_STATE = 'buffering';
    archivePlayerStatus(T('archive_buffering'));
    if (!ARCHIVE_TIMER) archiveArm(ARCHIVE_STALL_MS, ARCHIVE_PLAYER_VID);
  }
  function archiveOnPlaying() {
    if (!ARCHIVE_PLAYING || this !== ARCHIVE_PLAYER_EL) return;
    archivePlaybackStarted();
  }
  function archiveOnWaiting() {
    if (!ARCHIVE_PLAYING || this !== ARCHIVE_PLAYER_EL) return;
    archivePlaybackBuffering();
  }
  function archiveOnError() {
    if (!ARCHIVE_PLAYING || this !== ARCHIVE_PLAYER_EL) return;
    archiveVideoFailed();
  }
  function stopArchivePlayback() {
    archiveClearTimer();
    var was = ARCHIVE_PLAYING;
    ARCHIVE_PLAYING = false;
    ARCHIVE_STATE = 'idle';
    ARCHIVE_PLAYER_EL = null;
    ARCHIVE_PLAYER_VID = null;
    if (!was) return;
    try { if (window.wiiu && window.wiiu.videoplayer && window.wiiu.videoplayer.end) window.wiiu.videoplayer.end(); } catch (e) {}
    var ids = ['archive-hq', 'archive-lq', 'archive-player'];
    for (var i = 0; i < ids.length; i++) {
      var v = $(ids[i]);
      if (!v) continue;
      try { v.pause(); } catch (e) {}
      try { v.removeAttribute('src'); v.load(); } catch (e) {}
    }
  }
  function archiveVideoEnd() {
    if (!ARCHIVE_PLAYING) return;
    archiveClearTimer();
    ARCHIVE_PLAYING = false;
    ARCHIVE_STATE = 'ended';
    ARCHIVE_PLAYER_VID = null;
    ARCHIVE_PLAYER_EL = null;
    try { if (window.wiiu && window.wiiu.videoplayer && window.wiiu.videoplayer.end) window.wiiu.videoplayer.end(); } catch (e) {}
    report('archive-video:end', true);
    // Original LarpShop behaviour: the end of the movie goes back to the page before the player.
    if (parseHash().view === 'archive-video') setTimeout(function () { if (parseHash().view === 'archive-video') back(); }, 40);
  }
  function archiveVideoFailed() {
    var was = ARCHIVE_PLAYING || ARCHIVE_STATE === 'loading' || ARCHIVE_STATE === 'buffering';
    archiveClearTimer();
    ARCHIVE_PLAYING = false;
    ARCHIVE_STATE = 'error';
    ARCHIVE_PLAYER_VID = null;
    ARCHIVE_PLAYER_EL = null;
    archivePlayerStatus(T('archive_play_failed'));
    try { if (window.wiiu && window.wiiu.videoplayer && window.wiiu.videoplayer.end) window.wiiu.videoplayer.end(); } catch (e) {}
    if (was) report('archive-video:error', true);
  }
  function playArchiveVideo(id) {
    var video = archiveFind(id);
    if (!video) { archivePlayerStatus(T('not_exist')); return; }
    var quality = ARCHIVE_QUALITY[id] === 'lq' ? 'lq' : 'hq', url = archiveVideoUrl(video, quality);
    if (!url) { sound('error'); archiveVideoFailed(); return; }
    sound('decide');
    if (isWiiUVideo()) {
      var player = $(quality === 'lq' ? 'archive-lq' : 'archive-hq');
      var other = $(quality === 'lq' ? 'archive-hq' : 'archive-lq');
      if (!player) { archiveVideoFailed(); return; }
      if (ARCHIVE_PLAYING) stopArchivePlayback();
      if (other) { try { other.pause(); other.removeAttribute('src'); other.load(); } catch (e) {} }
      try {
        player.pause();
        player.setAttribute('src', url);
        player.load();
        try { window.wiiu.videoplayer.viewMode = false; } catch (e) {}
        archiveClearTimer();
        ARCHIVE_PLAYING = true;
        ARCHIVE_PLAYER_VID = id;
        ARCHIVE_PLAYER_EL = player;
        ARCHIVE_STATE = 'loading';
        archivePlayerStatus(T('archive_loading'));
        archiveArm(ARCHIVE_START_MS, id);
        var pr = player.play();
        if (pr && pr['catch']) pr['catch'](function () { if (ARCHIVE_PLAYER_VID === id && ARCHIVE_PLAYER_EL === player) archiveVideoFailed(); });
      } catch (e) { archiveVideoFailed(); }
    } else {
      var pl = $('archive-player');
      if (!pl) { archiveVideoFailed(); return; }
      try {
        var pcRetry = ARCHIVE_STATE === 'error';
        if (pl.getAttribute('data-src-url') !== url) {
          pl.setAttribute('src', url);
          pl.setAttribute('data-src-url', url);
          pcRetry = true;
        }
        // After a failed attempt the media element must be reloaded to try the same URL again.
        if (pcRetry) pl.load();
        archiveClearTimer();
        ARCHIVE_PLAYING = true;
        ARCHIVE_PLAYER_VID = id;
        ARCHIVE_PLAYER_EL = pl;
        ARCHIVE_STATE = 'loading';
        archivePlayerStatus(T('archive_loading'));
        archiveArm(ARCHIVE_START_MS, id);
        var p2 = pl.play();
        if (p2 && p2['catch']) p2['catch'](function () { if (ARCHIVE_PLAYER_VID === id && ARCHIVE_PLAYER_EL === pl) archiveVideoFailed(); });
      } catch (e) { archiveVideoFailed(); }
    }
  }
  views['archive-video'] = function (id) {
    var video = archiveFind(id);
    if (!video) return crumb(T('archived_videos')) + '<div class="empty">' + esc(T('not_exist')) + '</div>';
    if (!ARCHIVE_PROXY_PROBED) return crumb(T('archived_videos')) + '<div class="empty">' + esc(T('loading')) + '</div>';
    var quality = ARCHIVE_QUALITY[id] === 'lq' ? 'lq' : 'hq';
    var hqUrl = archiveVideoUrl(video, 'hq'), lqUrl = archiveVideoUrl(video, 'lq');
    var streamUrl = quality === 'lq' ? (lqUrl || hqUrl) : (hqUrl || lqUrl);
    var poster = archiveImage(video.banner || video.icon);
    var posterAttr = artAttr(poster);
    var nativePlayer = isWiiUVideo();
    var stage;
    if (nativePlayer) {
      // Hidden 1x1 elements exactly like the original LarpShop page; the console's native video
      // player is the visible player.
      var initialUrl = quality === 'lq' ? (lqUrl || hqUrl) : (hqUrl || lqUrl);
      stage = '<div class="archive-native-videos">' +
        '<video id="archive-hq" width="1" height="1" controls preload="none"' + (quality === 'hq' && initialUrl ? ' src="' + esc(initialUrl) + '"' : '') + '></video>' +
        '<video id="archive-lq" width="1" height="1" controls preload="none"' + (quality === 'lq' && initialUrl ? ' src="' + esc(initialUrl) + '"' : '') + '></video>' +
        '</div><div class="archive-native-note">' + (poster ? '<img class="archive-poster" src="' + esc(poster) + '" alt=""' + posterAttr + '>' : '') +
        '<p>' + esc(T('archive_native_hint')) + '</p></div>';
    } else {
      stage = '<video id="archive-player" controls preload="metadata" playsinline' + posterAttr +
        (poster ? ' poster="' + esc(poster) + '"' : '') + (streamUrl ? ' src="' + esc(streamUrl) + '" data-src-url="' + esc(streamUrl) + '"' : '') + '></video>';
    }
    var h = crumb(T('archived_videos')) + '<div class="archive-detail"><h1>' + esc(video.name) + '</h1>' +
      '<div class="archive-video-box">' + stage + '</div>' +
      link('btn-blue archive-play', 'archive-play', id, '<span class="archive-play-content"><span class="archive-play-icon">&#9654;</span><span class="archive-play-label">' + esc(T('archive_play')) + '</span></span>', ' id="archive-play-button"') +
      '<div id="archive-player-status" class="archive-player-status" aria-live="polite"></div>' +
      '<div class="archive-quality">' + esc(T('archive_quality')) + ': ' +
      link('btn-white' + (quality === 'hq' ? ' on' : ''), 'archive-quality', id + '|hq', esc(T('archive_hq'))) +
      link('btn-white' + (quality === 'lq' ? ' on' : ''), 'archive-quality', id + '|lq', esc(T('archive_lq'))) + '</div>' +
      '<p>' + esc(video.title) + (video.duration ? ' · ' + esc(formatDuration(video.duration)) : '') + '</p><p>' + esc(video.genres.join(' · ')) + '</p></div>';
    return h;
  };
  function loadArchiveData() {
    if (ARCHIVE_LOADING || ARCHIVE_DATA) return;
    ARCHIVE_LOADING = true;
    ARCHIVE_ERROR = false;
    var x = new XMLHttpRequest(), done = false, t = null;
    function finish(ok) {
      if (done) return;
      done = true;
      if (t) clearTimeout(t);
      ARCHIVE_LOADING = false;
      if (!ok) ARCHIVE_ERROR = true;
      var ph = parseHash(), v = ph.view;
      if (v === 'title' && ph.arg) updateTitleVideos(ph.arg);
      // A failed archive list must not re-render the home page (it would reset lazy images and scroll).
      if (v === 'archive' || v === 'archive-category' || v === 'archive-filter' || v === 'archive-video') route();
    }
    // A stalled request must unlock the page and offer the retry instead of loading forever.
    t = setTimeout(function () { try { x.abort(); } catch (e) {} finish(false); }, 15000);
    x.onreadystatechange = function () {
      if (x.readyState !== 4) return;
      var ok = false;
      try { if (x.status === 200) { ARCHIVE_DATA = JSON.parse(x.responseText); ok = true; } } catch (e) { ok = false; }
      finish(ok);
    };
    try { x.open('GET', '/archived-videos.json', true); x.send(null); }
    catch (e) { finish(false); }
  }

  // ---- Videos of a title (built-in /title-videos.json: catalogue item id -> archived video ids)
  var TITLE_VIDEOS = null, TITLE_VIDEOS_LOADING = false, TITLE_VIDEOS_ERR = false;
  function loadTitleVideos() {
    if (TITLE_VIDEOS || TITLE_VIDEOS_LOADING) return;
    TITLE_VIDEOS_LOADING = true;
    TITLE_VIDEOS_ERR = false;
    var x = new XMLHttpRequest(), done = false, t = null;
    function finish(ok) {
      if (done) return;
      done = true;
      if (t) clearTimeout(t);
      TITLE_VIDEOS_LOADING = false;
      if (!ok) TITLE_VIDEOS_ERR = true;
      if (!TITLE_VIDEOS_ERR) loadArchiveData();
      var ph = parseHash();
      if (ph.view === 'title' && ph.arg) updateTitleVideos(ph.arg);
    }
    t = setTimeout(function () { try { x.abort(); } catch (e) {} finish(false); }, 15000);
    x.onreadystatechange = function () {
      if (x.readyState !== 4) return;
      var ok = false;
      try {
        if (x.status === 200) { var j = JSON.parse(x.responseText); TITLE_VIDEOS = j && j.videos ? j : { videos: j || {} }; ok = true; }
      } catch (e) { ok = false; }
      finish(ok);
    };
    try { x.open('GET', '/title-videos.json', true); x.send(null); } catch (e) { finish(false); }
  }
  function titleVideosInner(id) {
    if (!TITLE_VIDEOS) return TITLE_VIDEOS_ERR ? '<div class="tsec">' + esc(T('videos_sec')) + '</div><div class="ur-msg">' + esc(T('archive_unavailable')) + '</div>' : '';
    var ids = (TITLE_VIDEOS.videos || {})[id];
    if (!ids || !ids.length) return '';
    if (!ARCHIVE_DATA) return ARCHIVE_ERROR ? '' : '<div class="tsec">' + esc(T('videos_sec')) + '</div><div class="ur-msg">' + esc(T('loading')) + '</div>';
    var rows = '', n = 0;
    for (var i = 0; i < ids.length && n < 8; i++) { var v = archiveFind(ids[i]); if (v) { rows += archiveVideoRow(v); n++; } }
    if (!rows) return '';
    return '<div class="tsec">' + esc(T('videos_sec')) + '</div>' + rows +
      (ids.length > n ? '<div class="tsec-btn">' + link('btn-white small', 'archive', '', esc(T('archive_view_all'))) + '</div>' : '');
  }
  function updateTitleVideos(id) {
    var box = $('videos-box'), ph = parseHash();
    if (box && ph.view === 'title' && ph.arg === id) { box.innerHTML = titleVideosInner(id); artKick(); }
  }

  function tileHtml(it) {
    return link('tile' + iconShapeClass(it), 'title', it.id, '<span class="art" style="display:block">' + art(it, 'tile') +
      (it.badge ? '<span class="badge">' + esc(loc(it, 'badge')) + '</span>' : '') +
      '</span><span class="cap" style="display:block">' + esc(it.name) + '</span>');
  }

  // ---- Title page
  // Original eShop title page (data01_01 / template_title). Every action is the
  // same The Wii U eShop action: nussys (Download Management handoff), nussd (SD only, setting),
  // wish, download/update/redownload, dlremove. The live boxes (#nus-box, #space-box,
  // #rv-box) and related items are the existing The Wii U eShop renderers.
  views.title = function (id) {
    var it = byId[id];
    if (!it) return '<div class="empty">' + esc(T('not_exist')) + '</div>';
    // The console title list is what proves an installed title. Load it here.
    if (PLUG && !TITLES) loadTitles();
    // Archived title text, screenshots and banner (read-only metadata).
    // The detail shard is loaded on demand; the title page refreshes once when it arrives.
    var ld = window.StoreMeta ? StoreMeta.applyDetail(it) : null;
    var lm = (window.StoreMeta && StoreMeta.meta(it.id)) || null;
    if (window.StoreMeta && StoreMeta.wantDetail && !StoreMeta.detail(it.id)) {
      StoreMeta.wantDetail(it, function (d) { if (d) setTimeout(function () { refreshIf(['title']); }, 0); });
    }
    var i, inst = INST[it.id], owned = isOwned(it.id), upd = isUpdate(it);
    loadVersion(it);
    loadNus(it);
    loadReviews(it.id);
    loadReception();
    loadTitleVideos(it.id);
    var rows = [
      [T('t_title'), (lm && lm.form) || it.name], [T('t_updated'), it.release], [T('t_author'), it.publisher],
      [T('t_genre'), loc(it, 'genre')], [T('t_size'), it.size], [T('t_version'), it.version],
      [T('t_license'), it.license]
    ];
    if (lm && lm.langs) rows.push([T('language'), lm.langs]);
    var t = '';
    for (i = 0; i < rows.length; i++) if (rows[i][1]) t += '<dt>' + esc(rows[i][0]) + '</dt><dd>' + esc(rows[i][1]) + '</dd>';
    if (ld && ld.copy) t += '<dt></dt><dd>' + esc(ld.copy) + '</dd>';
    var shots = '';
    if (it.screens && it.screens.length) {
      shots = '<div class="title-screenshot"><ul id="el_screenshot">';
      for (i = 0; i < it.screens.length; i++) shots += '<li>' + link('', 'shot', it.id + '|' + i,
        '<span class="pic lazy-img" data-src="' + esc(it.screens[i]) + '"' + artAttr(it.screens[i]) + '></span>') + '</li>';
      shots += '</ul></div>';
    }
    var main;
    if (!it.download) main = '<span class="no_sale">' + esc(T('soon')) + '</span>';
    // NUS titles: original-style purchase flow when not owned; when owned, the download or
    // retry action (Download Management is started automatically after the purchase).
    else if (it.download.dest === 'nus') {
      if (!owned) main = link('buy', 'buy', it.id, esc(T(hasPrice(it) ? 'buy_proceed' : 'download')));
      else if (inst) main = upd ? link('buy', 'dlretry', it.id, esc(T('update_btn'))) : '<span class="bought">' + esc(T('installed')) + '</span>';
      else if (dmActive(it.id)) { var dmp = dmPctV(DL[it.id]); main = link('buy dim', 'queue', null, esc(T('dl_downloading')) + (dmp ? ' ' + dmp + '%' : '')); }
      else if (dmStateOf(it.id) === 'failed') main = link('buy', 'dlretry', it.id, esc(T('dl_retry')));
      else main = link('buy', 'dlretry', it.id, esc(T('download')));
    }
    else if (inst) main = link('buy', 'download', it.id, esc(T(upd ? 'update_btn' : 'redownload_s')));
    else if (owned) main = link('buy', 'dlnow', it.id, esc(T('download')));
    else main = link('buy', 'download', it.id, esc(T('goto_buy')));
    var action = '<li id="sel_buy">' + main + '</li>';
    // Settings -> Downloads -> Download to SD option (ask_install): the extra SD-only button.
    if (nusOk(it) && PLUG && PLUG.ask_install) action += '<li>' + link('aoc sdonly', 'nussd', it.id, '<span>' + esc(T('nus_only')) + '</span>') + '</li>';
    action += '<li class="el-wish">' + link('wish' + (wish[it.id] ? ' on' : ''), 'wish', it.id,
      '<span>' + (wish[it.id] ? esc(T('wish_on')) : T('wish_add')) + '</span>') + '</li>';
    if (inst && !nusOk(it)) action += '<li>' + link('ticket', 'dlremove', it.id, '<span>' + esc(T('del')) + '</span>') + '</li>';
    var desc = loc(it, 'description') || '';
    var long = desc.length > 260 || (desc.match(/\n/g) || []).length > 3;
    var banner = (ld && (ld.banner || ld.top)) || '';
    var bannerAttr = artAttr(banner);
    var headStyle = banner ? 'background-image:url(\'' + esc(banner).replace(/'/g, '%27') + '\');' : '';
    return '<div id="data01_01" class="store-page">' +
      '<div id="title-header" style="' + headStyle + '"' + bannerAttr + '>' +
        (banner ? '<img src="' + esc(banner) + '" alt=""' + bannerAttr + ' onerror="this.style.display=\'none\'">' : '') +
      '</div>' +
      '<div id="title-main">' +
        '<div class="title-outline">' +
          '<div id="el_headline" class="title-lead">' +
            '<div class="title-headline">' +
              '<div class="p-icon-wup-L">' + art(it, 'icon') + '</div>' +
              '<div class="name"><h1>' + esc(it.name) + '</h1>' +
                '<div class="top"><div class="left">' +
                  '<div class="votes">' + rateLine(it.id) + '<span class="rate-dl">' + esc(it.downloads ? T('dl_count', it.downloads) : '') + '</span></div>' +
                  (priceLabel(it) ? '<span class="store-price">' + esc(priceLabel(it)) + '</span>' : '') +
                '</div><div class="status"><ul>' +
                  (inst ? '<li class="bought">' + esc(T('installed')) + '</li>' : '') +
                  (owned && !inst ? '<li class="bought">' + esc(T('owned_tag')) + '</li>' : '') +
                '</ul></div></div>' +
              '</div>' +
            '</div>' +
            '<div class="title-basic-spec">' +
              '<h3 class="text-wup">' + esc(platform(it)) + '</h3>' +
              '<dl>' + t + '</dl>' +
            '</div>' +
          '</div>' +
          '<div id="el_action_item" class="title-action"><ul>' + action + '</ul></div>' +
        '</div>' +
        shots +
        (desc ? '<div id="sel_description" class="title-description"><h2>' + esc(T('desc_sec')) + '</h2>' +
          '<p id="tdesc" class="title-description-content' + (long ? ' clamp' : '') + '">' + nl2br(desc) + '</p>' +
          (long ? '<div class="tsec-btn">' + link('btn-white small expand', 'expand', null, '<span class="chev"></span>' + esc(T('view_all'))) + '</div>' : '') + '</div>' : '') +
        (it.url ? '<div class="tsec">' + esc(T('more_info')) + '</div><div class="tdesc">' + esc(T('website')) + ': ' + esc(it.url) + '</div>' : '') +
        (owned && nusOk(it) && DL[it.id] ? '<div id="dm-title-box" class="store-dm-title dm-live" data-id="' + esc(it.id) + '" data-noact="1"></div>' : '') +
        '<div class="store-extra">' +
          '<div id="nus-box">' + nusBoxHtml(it) + '</div>' +
          '<div id="space-box">' + spaceHtml(it) + '</div>' +
          '<div id="rv-box">' + reviewsHtml(it.id) + '</div>' +
          '<div id="videos-box">' + titleVideosInner(it.id) + '</div>' +
          relatedHtml(it) +
        '</div>' +
      '</div>' +
    '</div>';
  };

  // ---- Space requirements: size of the program and free space where it goes
  var SPACE = null, spaceAt = 0, spaceTries = 0;
  function loadSpace() {
    if (!PLUG || spaceTries >= 3 || (SPACE && new Date().getTime() - spaceAt < 30000)) return;
    spaceAt = new Date().getTime();
    api('/space', function (j) {
      if (j && !j.busy) report('space:' + JSON.stringify(j), true);
      if (!j || !j.ok) { // the plugin did not answer: try a few times, then say so
        spaceAt = 0; spaceTries++;
        if (spaceTries >= 3) { SPACE = { fail: 1 }; refreshIf(['title']); return; }
        setTimeout(loadSpace, 3000); return;
      }
      spaceTries = 0;
      if (j.busy) { spaceAt = 0; setTimeout(loadSpace, 2000); } // still measuring: ask again
      SPACE = j.busy && !(j.sd >= 0 || j.mlc >= 0 || j.usb >= 0) ? null : j;
      var v = parseHash();
      if (v.view === 'title' && byId[v.arg] && $('space-box')) $('space-box').innerHTML = spaceHtml(byId[v.arg]);
    });
  }
  function needBytes(it) {
    var d = it.download || {};
    if (d.dest === 'nus' && NUSINFO[it.id] && NUSINFO[it.id].ok) return +NUSINFO[it.id].size;
    if (d.size) return +d.size;
    var m = /([0-9.]+)\s*(KB|MB|GB)/i.exec(it.size || '');
    if (!m) return 0;
    return parseFloat(m[1]) * { KB: 1024, MB: 1048576, GB: 1073741824 }[m[2].toUpperCase()];
  }
  function sizeParts(b) {
    if (b >= 1073741824) return [(b / 1073741824).toFixed(1), 'GB'];
    if (b >= 1048576) return [(b / 1048576).toFixed(1), 'MB'];
    return [Math.max(0.1, b / 1024).toFixed(1), 'KB'];
  }
  function sizeHtml(b) { var p = sizeParts(b); return esc(p[0]) + ' <span class="unit unit-' + p[1].toLowerCase() + '">' + p[1] + '</span>'; }
  // Free space is only measured for WUP channels (console memory or USB): measuring the SD card
  // takes close to a minute on the console and blocks the file system meanwhile.
  function spaceHtml(it) {
    if (!it.download) return '';
    var need = needBytes(it), d = it.download, wup = d.dest === 'nus', where = 'sd', free = -1;
    if (wup) {
      loadSpace();
      if (SPACE) { if (SPACE.usb >= 0) { where = 'usb'; free = SPACE.usb; } else { where = 'mlc'; free = SPACE.mlc; } }
    }
    var failed = !!(SPACE && SPACE.fail), known = free >= 0 && SPACE && !failed, ok = known && free >= need;
    var h = '<div class="tsec">' + esc(T('space_sec')) + '</div><div class="space">';
    if (known) h += '<div class="space-ok' + (ok ? '' : ' low') + '"><span class="' + (ok ? 'space-chk' : 'space-x') + '"></span>' + esc(T(ok ? 'space_ok' : 'space_low')) + '</div>';
    h += '<table class="space-t"><tr><td class="k">' + esc(T('space_need')) + '</td><td>' + (need ? sizeHtml(need) : '-') + '</td></tr>' +
      (wup ? '<tr><td class="k">' + esc(T('space_free')) + '</td><td>' + (known ? sizeHtml(free) + ' <span class="space-dev">(' + esc(T('dest_' + where)) + ')</span>' : esc(T(failed ? 'space_err' : 'loading'))) + '</td></tr>' : '') +
      '</table></div>';
    return h;
  }

  // ---- Related software: buttons with the program's categories
  function relatedHtml(it) {
    var keys = [], i;
    if (it.category) keys.push('cat:' + it.category);
    var cats = ownCats();
    for (i = 0; i < cats.length && keys.length < 3; i++) {
      var k = 'cat:' + cats[i];
      if (k !== keys[0] && listItems(k).length) keys.push(k);
    }
    if (!keys.length) return '';
    var h = '<div class="tsec">' + esc(T('related_sec')) + '</div><div class="related">', shown = {};
    for (i = 0; i < keys.length; i++) {
      var lt = listTitle(keys[i]);
      if (shown[lt]) continue;
      shown[lt] = 1;
      h += link('rel-btn raised', 'list', keys[i], '<span class="rel-t">' + esc(lt) + '</span><span class="rel-arr"></span>');
    }
    return h + '</div>';
  }
  function wishInner(on) {
    return '<span class="chk ico-check"></span>' + (on ? esc(T('wish_on')) : T('wish_add'));
  }

  function listRow(it, extra, right) {
    return link('lrow raised', 'title', it.id, (extra || '') +
      '<span class="licon">' + art(it, 'icon') + '</span>' +
      '<span class="ltext"><span class="lname" style="display:block">' + esc(it.name) + '</span><span class="lsub" style="display:block">' +
      esc(it.publisher || '') + ' &middot; ' + esc(price(it)) + '</span></span>' + (right || '') + '<span class="arrow">&rsaquo;</span>');
  }
  function menuRow(act, arg, ico, name, sub, selected) {
    return link('lrow raised' + (selected ? ' sel' : ''), act, arg,
      '<span class="lico ' + ico + '"></span><span class="ltext"><span class="lname" style="display:block">' + esc(name) +
      '</span><span class="lsub" style="display:block">' + esc(sub) + '</span></span>' +
      (selected != null ? '<span class="tick ico-check"></span>' : '<span class="arrow">&rsaquo;</span>'));
  }

  function crumb(t) { return '<div class="crumb">' + esc(t) + '</div>'; }
  function sec(t) { return '<div class="sec">' + esc(t) + '</div>'; }
  function bigBtn(act, arg, label, extra) { return '<div class="bb-wrap">' + link('bigbtn raised', act, arg, label, extra) + '</div>'; }
  function userName() { return (PLUG && (PLUG.name || PLUG.user)) ? (PLUG.name || PLUG.user) : (PC_WEB ? 'Guest' : T('mymenu')); }
  // CSS arrow (the console's font has no arrow glyphs)
  var ARROW = '<span class="arr"></span>';

  // Original eShop My Menu (mymenu.css / template_mymenu). The buttons keep all
  // existing The Wii U eShop actions: funds, cards, offers, wish items, rate, downloads, queue,
  // activity and settings.
  views.mymenu = function () {
    var h = '<div id="header-menu" class="store-page store-mymenu"><h1>' + esc(T('mymenu')) + '</h1></div>' +
      '<div id="main-menu" class="store-page store-mymenu">' +
        '<div class="profile">' +
          '<div class="profile-info">' +
            '<div class="mii">' + miiImg('mm2-mii', MII) + '</div>' +
            '<div class="balance"><span class="name">' + esc(userName()) + '</span>' +
              '<div class="current"><span>' + esc(T('balance')) + '</span><span class="amount">' + esc(data.balance || '$0.00') + '</span></div>' +
            '</div>' +
          '</div>' +
          '<div class="purchase-relation">' +
            '<div class="add">' + link('', 'funds', null, '<span>' + esc(T('add_funds')) + '</span>') + '</div>' +
            '<div class="ccard">' + link('', 'cards', null, '<span>' + esc(T('cc_info')) + '</span>') + '</div>' +
          '</div>' +
        '</div>' +
        '<div class="owned-coupon"><h2>' + esc(T('offers_sec')) + '</h2>' +
          link('show-owned-coupon-list', 'offers', null, '<span>' + esc(T('offers_btn')) + '</span>') + '</div>';
    h += '<div class="wishlist"><h2>' + esc(T('wish_sec')) + '</h2>';
    var any = false, shown = 0;
    for (var i = 0; i < data.items.length; i++) if (wish[data.items[i].id]) {
      if (!any) h += '<ul>';
      any = true;
      if (shown < 5) {
        h += '<li>' + link('', 'title', data.items[i].id, '<div class="p-icon-wup-M">' + art(data.items[i], 'icon') + '</div>') + '</li>';
        shown++;
      }
    }
    if (any) h += '</ul>' + link('show-detail', 'list', 'wish|name|1', '<span>' + esc(T('view_all')) + '</span>');
    else h += '<p>' + esc(T('wish_empty')) + '</p>';
    h += '</div>';
    h += '<div class="recommend"><h2>' + esc(T('rate_sec')) + '</h2>';
    if (!PC_WEB) h += link('show-detail', 'rate', null, '<span>' + esc(T('rate_btn')) + '</span>');
    h += '</div>';
    h += '<div class="history"><h2>' + esc(T('history')) + '</h2><ul>' +
      '<li>' + link('', 'downloads', null, '<span>' + esc(T('your_dl')) + '</span>') + '</li>' +
      '<li>' + link('', 'queue', null, '<span>' + esc(T('dl_status')) + '</span>') + '</li>' +
      '<li>' + link('', 'activity', null, '<span>' + esc(T('activity')) + '</span>') + '</li>' +
      '<li>' + link('', 'archive', null, '<span>' + esc(T('archived_videos')) + '</span>') + '</li>' +
      '</ul></div>';
    h += '<div class="setting"><h2>' + esc(T('settings_sec')) + '</h2><ul>' +
      '<li>' + link('', 'settings', null, '<span>' + esc(T('settings_btn')) + '</span>') + '</li>' +
      '</ul></div>';
    return h + '</div>';
  };

  // ------------------------------------------------------------------ downloads ("Your Downloads")
  // What this store has put on the SD card or installed on the console.
  var mine = load('mine', {});
  function rememberDownload(id) { mine[id] = new Date().getTime(); save('mine', mine); }

  // Acquired software: like the eShop, a free title is first added to your account ("acquired"),
  // then downloaded. Kept on the console (applet storage). id -> time acquired.
  var ACQ = load('acq', {});
  (function () { var ch = false; for (var k in mine) if (!ACQ[k]) { ACQ[k] = mine[k]; ch = true; } if (ch) save('acq', ACQ); })();
  function acquire(id) {
    if (ACQ[id]) return false;
    ACQ[id] = new Date().getTime();
    save('acq', ACQ);
    report('acquire:' + id);
    return true;
  }
  function acqList() {
    var l = [];
    for (var id in ACQ) if (byId[id]) l.push(byId[id]);
    l.sort(function (a, b) { return ACQ[b.id] - ACQ[a.id]; });
    return l;
  }
  // Simulated eShop purchases and Download Management tracking. Separate from ACQ/INST:
  //   PURCH[id] = { t, price, cur, tran, name }  (purchase state, never refunded)
  //   DL[id]    = { state, to, t, got, total, err, msg, code }  (download state)
  var PURCH = load('purch', {}) || {};
  var DL = load('dl', {}) || {};
  function fmtDay(t) {
    var d = new Date(t);
    function two(n) { return (n < 10 ? '0' : '') + n; }
    return two(d.getDate()) + '/' + two(d.getMonth() + 1) + '/' + d.getFullYear();
  }
  function dlKey(it) { var d = it.download; return d.pkg ? 'pkg=' + encodeURIComponent(d.pkg) : 'dest=' + encodeURIComponent(d.dest) + '&file=' + encodeURIComponent(d.file); }

  var INST = {};          // item id -> { how, ver }
  var SDFILES = null;     // lower-case paths on the SD (from the plugin's /sdscan)
  var scanBusy = false;
  function instHow(i) { return i.how === 'nus' ? 'inst_nus' : 'inst_store'; }
  // NUS content is installed when the plugin's title list (MCP) knows its title ID.
  function nusComputeInstalled() {
    for (var i = 0; i < data.items.length; i++) {
      var o = data.items[i], d = o.download;
      if (!d || d.dest !== 'nus' || !d.title_id) continue;
      if (INST[o.id]) continue;
      var tid = String(d.title_id).toLowerCase();
      var t = titleById[tid];
      if (t || NUSINST[o.id]) INST[o.id] = { how: 'nus', ver: (NUSINST[o.id] && String(NUSINST[o.id].ver)) || (t ? String(t.ver) : '') };
    }
  }
  function isUpdate(it) {
    var i = INST[it.id];
    // Catalogue versions can be numbers; INST.ver is always a string.
    return !!(i && i.ver && it.download && it.download.ver != null && String(i.ver) !== String(it.download.ver));
  }
  function hasFile(p) { return !!(SDFILES && SDFILES[String(p).replace(/^\/+/, '').toLowerCase()]); }

  var SVER = load('sver', {});   // this store's items: version last downloaded
  var PLUGIN_UPDATE_ID = 'wiiu-eshop-plugin-update';
  var PLUGIN_UPDATE = { state: 'idle', info: null, checkedAt: 0 };
  function versionCompare(a, b) {
    var aa = String(a || '').match(/\d+/g) || [], bb = String(b || '').match(/\d+/g) || [];
    for (var i = 0; i < Math.max(aa.length, bb.length); i++) {
      var av = parseInt(aa[i] || '0', 10), bv = parseInt(bb[i] || '0', 10);
      if (av !== bv) return av > bv ? 1 : -1;
    }
    return 0;
  }
  function checkPluginUpdate(force) {
    // This fork carries the NUSspli backend. The upstream release does not, so offering it here
    // would replace the plugin with one that has no /nus/* endpoints.
    if (PLUG && PLUG.nus) {
      PLUGIN_UPDATE.state = 'fork';
      PLUGIN_UPDATE.checkedAt = new Date().getTime();
      refreshIf(['settings']);
      return;
    }
    if (PLUGIN_UPDATE.state === 'checking' || (!force && PLUGIN_UPDATE.checkedAt && new Date().getTime() - PLUGIN_UPDATE.checkedAt < 900000)) return;
    PLUGIN_UPDATE.state = 'checking';
    var x = new XMLHttpRequest();
    x.onreadystatechange = function () {
      if (x.readyState !== 4) return;
      PLUGIN_UPDATE.checkedAt = new Date().getTime();
      if (x.status === 200) {
        try {
          var j = JSON.parse(x.responseText);
          if (j && j.ok && j.version && j.url && /^[0-9a-f]{64}$/i.test(j.sha256 || '') && +j.size > 0) {
            PLUGIN_UPDATE.info = j;
            PLUGIN_UPDATE.state = PLUGIN_UPDATE.state === 'downloaded' ? 'downloaded' :
              (versionCompare(j.version, PLUG && PLUG.v) > 0 ? 'available' : 'current');
          } else PLUGIN_UPDATE.state = 'error';
        } catch (e) { PLUGIN_UPDATE.state = 'error'; }
      } else PLUGIN_UPDATE.state = 'error';
      refreshIf(['settings']);
    };
    try { x.open('GET', '/__wiiueshop__/plugin-update?t=' + new Date().getTime(), true); x.send(null); }
    catch (e) { PLUGIN_UPDATE.checkedAt = new Date().getTime(); PLUGIN_UPDATE.state = 'error'; refreshIf(['settings']); }
  }
  function pluginUpdateSection() {
    if (PLUGIN_UPDATE.state === 'idle') setTimeout(function () { checkPluginUpdate(false); }, 0);
    var h = '<div class="group-title">' + esc(T('plugin_update_title')) + '</div><div class="panel">';
    if (PLUGIN_UPDATE.state === 'checking' || PLUGIN_UPDATE.state === 'idle') h += esc(T('plugin_update_checking'));
    else if (PLUGIN_UPDATE.state === 'fork') h += esc(T('plugin_update_fork'));
    else if (PLUGIN_UPDATE.state === 'error') h += esc(T('plugin_update_unavailable'));
    else if (PLUGIN_UPDATE.state === 'downloaded') h += esc(T('plugin_update_restart'));
    else if (PLUGIN_UPDATE.state === 'available') h += esc(T('plugin_update_available', PLUGIN_UPDATE.info.version, PLUG && PLUG.v || '?'));
    else h += esc(T('plugin_update_current', PLUG && PLUG.v || VERSION));
    h += '</div>';
    if (PLUGIN_UPDATE.state === 'available' && PLUG)
      h += '<div style="width:390px;margin:10px auto">' + link('btn-blue', 'pluginupdate', null, esc(T('plugin_update_download'))) + '</div>';
    else if (PLUGIN_UPDATE.state === 'error' || PLUGIN_UPDATE.state === 'current')
      h += '<div style="width:300px;margin:10px auto">' + link('btn-white small', 'pluginupdatecheck', null, esc(T('plugin_update_check'))) + '</div>';
    if (!PLUG) h += '<div class="note">' + esc(T('plugin_update_need')) + '</div>';
    return h;
  }
  function startPluginUpdate() {
    var info = PLUGIN_UPDATE.info;
    if (PLUG && PLUG.nus) { dialog(esc(T('plugin_update_fork')), [{ label: T('ok'), primary: true }]); return; }
    if (!PLUG || PLUGIN_UPDATE.state !== 'available' || !info) {
      sound('error'); dialog(esc(T('plugin_update_unavailable')), [{ label: T('ok'), primary: true }]); return;
    }
    // Older installed plugins know how to replace a .wps in Aroma's folder but do not know the
    // staged-update destination. Use the safe staging path only once that support exists.
    var staged = versionCompare(PLUG.v, '1.4.2') >= 0;
    var it = { id: PLUGIN_UPDATE_ID, name: 'The Wii U eShop', icon: 'img/wiiu-eshop-logo.svg', kind: 'plugin',
      download: { url: info.url, dest: staged ? 'plugin-update' : 'plugins', file: 'wiiu-eshop.wps', sha256: info.sha256, size: info.size, ver: info.version } };
    byId[PLUGIN_UPDATE_ID] = it;
    startDownload(PLUGIN_UPDATE_ID);
  }
  // Work out INST from the SD listing, the records and the cached manifests.
  function computeInstalled() {
    INST = {};
    // NUS entries are installed when the console's title list knows their title ID.
    nusComputeInstalled();
  }

  // Ask the plugin what is on the SD, then fetch the manifests we still need (once; cached).
  function scanSd(done) {
    if (scanBusy) return; // the scan already running will refresh the page
    if (!PLUG) { if (done) setTimeout(done, 0); return; }
    scanBusy = true;
    api('/sdscan', function (j) {
      scanBusy = false;
      if (j && j.files) {
        SDFILES = {};
        for (var i = 0; i < j.files.length; i++) SDFILES[String(j.files[i]).toLowerCase()] = 1;
        report('sdscan:' + j.files.length, true);
      }
      computeInstalled();
      if (done) done();
    }, 15000);
  }
  function refreshIf(list) {
    var v = parseHash().view;
    for (var i = 0; i < list.length; i++) if (v === list[i] && !dialogOpen) {
      scrollPos[curKey()] = window.pageYOffset;
      route(); return;
    }
  }

  views.downloads = function (tab) {
    var all = tab === 'all';
    var h = crumb(T(all ? 'tab_console' : 'dl_sw')) + '<div class="pill">' +
      link('pill-tab' + (all ? '' : ' on'), 'tab', 'sw', esc(T('tab_dl'))) +
      link('pill-tab' + (all ? ' on' : ''), 'tab', 'all', esc(T('tab_console'))) + '</div>';
    var i, it, ins;
    if (PLUG && !SDFILES) scanSd(function () { refreshIf(['downloads']); });
    if (!all) {
      h += menuRow('native-redownload-help', null, 'ico-download', T('native_redownload'), T('native_redownload_sub'));
      // Everything acquired with this account, ready to download again.
      h += '<div class="sel-text">' + esc(T('acq_text')) + '</div>';
      var acq = acqList();
      if (!acq.length) return h + '<div class="empty">' + esc(T('acq_none')) + '</div>';
      for (i = 0; i < acq.length; i++) {
        it = acq[i]; ins = INST[it.id];
        var upd = isUpdate(it);
        h += '<div class="srow">' +
          '<div class="srow-icon">' + art(it, 'icon') + '</div>' +
          '<div class="srow-name">' + esc(it.name) + '</div>' +
          '<div class="srow-sub">' + esc(T('acq_on', fmtDay(ACQ[it.id]))) + ' &middot; ' +
            (ins ? '<span class="ok">' + esc(T(upd ? 'update_av' : 'on_console')) + '</span>' : esc(T('not_on_console_s'))) + '</div>' +
          '<div class="srow-btns">' + link('btn-white', 'title', it.id, esc(T('more'))) +
            link('btn-white', 'dlnow', it.id, esc(T(ins ? (upd ? 'update_btn' : 'redownload_s') : 'download'))) + '</div>' +
        '</div>';
      }
      return h;
    }
    // What is on this console now: software from this store, then Wii U software.
    h += '<div class="sel-text">' + esc(T('console_text')) + '</div>';
    if (!PLUG) return h + '<div class="empty">' + esc(T('no_plugin')) + ' (' + esc(lastApiError || '-') + ')</div>';
    h += sec(T('sec_installed'));
    if (!TITLES) h += '<div class="empty">' + esc(T('loading')) + '</div>';
    else {
      var list = [];
      for (i = 0; i < data.items.length; i++) if (INST[data.items[i].id]) list.push(data.items[i]);
      list.sort(function (a, b) { return a.name.toLowerCase() < b.name.toLowerCase() ? -1 : 1; });
      if (!list.length) h += '<div class="mm2-text">' + esc(T('no_installed')) + '</div>';
      for (i = 0; i < list.length; i++) {
        it = list[i]; ins = INST[it.id];
        var up = isUpdate(it);
        h += '<div class="srow">' +
          '<div class="srow-icon">' + art(it, 'icon') + '</div>' +
          '<div class="srow-name">' + esc(it.name) + '</div>' +
          '<div class="srow-sub">' + esc(T(instHow(ins))) + (ins.ver ? ' &middot; v' + esc(ins.ver) : '') +
            (up ? ' &middot; <span class="ok">' + esc(T('update_av')) + '</span>' : '') + '</div>' +
          '<div class="srow-btns">' + link('btn-white', 'title', it.id, esc(T('more'))) +
            (nusOk(it) ? '' : link('btn-white', 'dlremove', it.id, esc(T('del')))) +
            (up ? link('btn-white', 'download', it.id, esc(T('update_btn'))) : '') + '</div>' +
        '</div>';
      }
    }
    h += sec(T('wiiu_sw'));
    if (!TITLES) { setTimeout(loadTitles, 30); return h + '<div class="empty">' + esc(T('loading')) + '</div>'; }
    if (!TITLES.length) return h + '<div class="empty">' + esc(T(TITLES_NOCACHE ? 'cache_wait' : 'no_sw')) + '</div>';
    for (var t = 0; t < TITLES.length; t++) h += gameRow(TITLES[t]);
    return h;
  };
  // Version of what The Wii U eShop installed (from its record), shown on the title page.
  function loadVersion(it) {
    var i = INST[it.id];
    if (!PLUG || !i || i.how !== 'store' || i.ver || !it.download.pkg) return;
    api('/installed?' + dlKey(it), function (j) {
      if (j && j.ver && INST[it.id]) { INST[it.id].ver = j.ver; refreshIf(['title', 'downloads']); }
    });
  }

  // ------------------------------------------------------------------ console software (plugin)
  var TITLES = null, titleById = {}, TITLES_NOCACHE = false;
  function loadTitles() {
    api('/titles', function (j) {
      TITLES = (j && j.titles) || [];
      TITLES_NOCACHE = !!(j && j.nocache);
      titleById = {};
      for (var i = 0; i < TITLES.length; i++) {
        if (!TITLES[i].name) TITLES[i].name = TITLES[i].id.toUpperCase();
        titleById[TITLES[i].id] = TITLES[i];
      }
      TITLES.sort(function (a, b) { return a.name.toLowerCase() < b.name.toLowerCase() ? -1 : 1; });
      report('titles:' + TITLES.length + (j ? '' : ':' + lastApiError), true);
      computeInstalled();
      if (JUMP) { jumpTitle(); return; }
      var r = parseHash();
      if (r.view === 'title') refreshIf(['title']);
      if ((r.view === 'downloads' && r.arg === 'all') || r.view === 'game') route();
    }, 30000);
  }
  function gameIcon(t) { return LOCAL + '/icon?id=' + t.id; }
  function devName(d) { return T(/usb/i.test(d || '') ? 'usb' : 'nand'); }
  function gameRow(t) {
    return '<div class="srow">' +
      '<div class="srow-icon">' + pic(gameIcon(t)) + '</div>' +
      '<div class="srow-name">' + esc(t.name) + '</div>' +
      '<div class="srow-sub">' + esc(t.pub || 'Wii U') + ' &middot; ' + esc(devName(t.dev)) + (SIZES[t.id] ? ' &middot; ' + esc(gb(SIZES[t.id])) : '') + '</div>' +
      '<div class="srow-btns">' + link('btn-white', 'game', t.id, esc(T('more'))) + '</div>' +
    '</div>';
  }
  // Sizes measured by the plugin in the Wii U Menu (cache/sizes.txt: "id ver bytes").
  var SIZES = {}, sizesAsked = false;
  function gb(n) { return n >= 1073741824 ? (n / 1073741824).toFixed(2) + ' GB' : (n / 1048576).toFixed(n < 10485760 ? 1 : 0) + ' MB'; }
  function loadSizes() {
    if (sizesAsked || !PLUG) return;
    sizesAsked = true;
    var x = new XMLHttpRequest();
    x.onreadystatechange = function () {
      if (x.readyState !== 4 || x.status !== 200) return;
      var l = String(x.responseText || '').split('\n');
      for (var i = 0; i < l.length; i++) {
        var p = l[i].split(' ');
        if (p.length >= 3 && /^[0-9a-f]{16}$/.test(p[0])) SIZES[p[0]] = parseFloat(p[2]) || 0;
      }
      refreshIf(['game', 'downloads']);
    };
    try { x.open('GET', LOCAL + '/sizes?t=' + new Date().getTime(), true); x.send(null); } catch (e) {}
  }
  views.game = function (id) {
    loadSizes();
    if (!TITLES) { setTimeout(loadTitles, 30); return '<div class="empty">' + esc(T('loading')) + '</div>'; }
    var t = titleById[id];
    if (!t) return '<div class="empty">' + esc(T('not_on_console')) + '</div>';
    var tid = t.id.toUpperCase();
    return '<div class="tp" style="margin-top:10px"><div class="tp-head">' +
        '<div class="tp-icon">' + pic(gameIcon(t)) + '</div>' +
        '<div class="tp-name">' + esc(t.name) + '</div>' +
        '<div class="tp-price">' + esc(T('installed')) + '</div>' +
      '</div>' +
      '<div class="tp-cat">' + esc(T('wiiu_sw')) + '</div>' +
      '<table class="tp-table">' +
        '<tr><td class="k">' + esc(T('t_title')) + '</td><td>' + esc(t.name) + '</td></tr>' +
        '<tr><td class="k">' + esc(T('t_author')) + '</td><td>' + esc(t.pub || '-') + '</td></tr>' +
        '<tr><td class="k">' + esc(T('location')) + '</td><td>' + esc(devName(t.dev)) + '</td></tr>' +
        (t.ver != null ? '<tr><td class="k">' + esc(T('g_version')) + '</td><td>v' + esc(t.ver) + '</td></tr>' : '') +
        (t.upd != null ? '<tr><td class="k">' + esc(T('g_update')) + '</td><td>' + esc(t.upd >= 0 ? 'v' + t.upd : T('g_none')) + '</td></tr>' : '') +
        (t.dlc != null ? '<tr><td class="k">' + esc(T('g_dlc')) + '</td><td>' + esc(T(t.dlc ? 'g_dlc_yes' : 'g_none')) + '</td></tr>' : '') +
        '<tr><td class="k">' + esc(T('g_size')) + '</td><td>' + esc(SIZES[t.id] ? gb(SIZES[t.id]) : T('g_size_wait')) + '</td></tr>' +
        '<tr><td class="k">' + esc(T('title_id')) + '</td><td>' + esc(tid.substr(0, 8) + '-' + tid.substr(8)) + '</td></tr>' +
      '</table>' +
      '<div class="tp-desc">' + esc(T('game_desc')) + '</div>' +
      '</div>';
  };

  // ------------------------------------------------------------------ download screens
  function mb(n) { return (n / 1048576).toFixed(n < 10485760 ? 1 : 0) + ' MB'; }
  function kindOf(it) { return it.kind || (it.download && it.download.dest === 'plugins' ? 'plugin' : 'app'); }

  // Step 1: "Please Review the Following Information" — the program's own icon and name.
  views.dl = function (id) {
    var it = byId[id];
    if (!it || !it.download) return '<div class="empty">' + esc(T('not_exist')) + '</div>';
    var k = kindOf(it);
    return crumb(T('review')) +
      '<div class="rv-top">' + link('btn-blue rv-next', 'dlnext', it.id, esc(T('next')) + ARROW) + '</div>' +
      '<div class="rv-box">' +
        '<div class="rv-icon">' + art(it, 'icon') + '</div>' +
        '<div class="rv-name">' + esc(it.name) + '</div>' +
        '<div class="rv-sub">' + esc(it.publisher ? T('rv_by', it.publisher) : '') + (it.version ? ' &middot; v' + esc(it.version) : '') + '</div>' +
      '</div>' +
      '<div class="rv-notes">' +
        '<p>' + esc(T('rv_sd')) + '</p>' +
        '<p>' + esc(T(k === 'plugin' ? 'rv_plugin' : 'rv_app')) + '</p>' +
        '<p>' + esc(T('rv_notnin')) + '</p>' +
      '</div>';
  };

  // Step 2: "Final Confirmation"
  views.dlc = function (id) {
    var it = byId[id];
    if (!it || !it.download) return '<div class="empty">' + esc(T('not_exist')) + '</div>';
    var d = it.download, inst = INST[it.id];
    loadNus(it);
    var nusSize = d.dest === 'nus' && NUSINFO[it.id] && NUSINFO[it.id].ok ? mb(NUSINFO[it.id].size) : '';
    return crumb(T('final')) +
      '<div class="rv-top">' + link('btn-blue rv-next', PC_WEB ? 'pcdownload' : 'dlgo', it.id, esc(PC_WEB ? (!ACQ[it.id] && priceCents(it) ? T('buy_btn') + ' (' + money(priceCents(it)) + ')' : T('free_dl')) : (inst || ACQ[it.id] || !priceCents(it) ? T(inst ? (isUpdate(it) ? 'update_btn' : 'redownload_s') : 'free_dl') : T('buy_btn') + ' (' + money(priceCents(it)) + ')')), ' id="dl-go"') + '</div>' +
      '<div class="fc-box">' +
        '<div class="fc-head"><div class="fc-icon">' + art(it, 'icon') + '</div><div class="fc-name">' + esc(it.name) + '</div></div>' +
        '<div class="fc-row"><div class="fc-cell">' + esc(T('free_dl')) + '</div><div class="fc-cell fc-size">' + esc(T('size')) + '<b>' + esc(it.size || nusSize || (d.size ? mb(d.size) : '-')) + '</b></div></div>' +
      '</div>' +
      '<div class="dl-state" id="dl-state">' + (PC_WEB ? esc(T('pc_download_note')) : (PLUG ? (inst ? esc(T('already')) + '<br>' + esc(T(instHow(inst))) : '') : esc(T('no_plugin')))) + '</div>' +
      (inst && !nusOk(it) ? '<div style="width:360px">' + link('btn-white small', 'dlremove', it.id, esc(T('remove_sd'))) + '</div>' : '');
  };

  // ---- Downloads run one at a time in the plugin; this page keeps a queue and a history.
  var QUEUE = [];               // item ids waiting
  var CUR = null;               // { id, state, got, total }
  var HIST = load('hist', []);  // [{ id, name, ok, err, t }] newest first
  var monitorOn = false;

  function queueAdd(id) {
    if (CUR && CUR.id === id) return false;
    for (var i = 0; i < QUEUE.length; i++) if (QUEUE[i] === id) return false;
    QUEUE.push(id);
    return true;
  }
  function busy() { return !!CUR; }

  function pcDownload(id) {
    var it = byId[id], d = it && it.download;
    if (!PC_WEB || !d) return;
    if (d.dest === 'nus') { buy(id); return; }
    if (!ACQ[id]) {
      if (priceCents(it) > 0) { buy(id); return; }
      acquire(id);
    }
    var url = d.url || ((d.base || '/files/') + (d.file || ''));
    var file = d.file || url.substring(url.lastIndexOf('/') + 1).split('?')[0] || it.name;
    if (!/^https?:\/\//i.test(url)) url = location.protocol + '//' + location.host + (url.charAt(0) === '/' ? '' : '/') + url;
    if (!/^https?:\/\/[A-Za-z0-9._:-]+\//i.test(url)) { dialog(esc(T('start_fail'))); return; }
    report('pc-download:' + id);
    var a = document.createElement('a');
    a.href = url;
    a.setAttribute('download', file);
    a.style.display = 'none';
    document.body.appendChild(a);
    try { a.click(); } catch (e) { window.location.href = url; }
    setTimeout(function () { if (a.parentNode) a.parentNode.removeChild(a); }, 1000);
  }

  // Ask the plugin to start one download.
  function begin(it, done) {
    var d = it.download;
    var url = /^http:\/\//.test(d.url) || LOCAL === '/__plugin__' ? d.url : 'http://' + location.host + d.url;
    var q = '/dl?url=' + encodeURIComponent(url) + '&dest=' + encodeURIComponent(d.dest) + '&file=' + encodeURIComponent(d.file) +
      '&sha=' + encodeURIComponent(d.sha256 || '') + '&size=' + (d.size || 0);
    api(q, function (j) {
      if (j && j.ok) { CUR = { id: it.id, state: 'connect', got: 0, total: 0, cancelRequested: false }; monitor(); }
      done(j);
    });
  }

  // ------------------------------------------------------------------ NUS backend (NUSspli)
  // Content whose download block says dest: "nus" is fetched from the NUS CDN by the plugin's
  // NUSspli backend (/nus/*): real title.tmd metadata, real progress, real installation.
  var NUSINFO = {};   // item id -> last /nus/info answer
  var NUSINST = {};   // item id -> { ver, dev } as reported installed
  var NUS_CUR = null; // the running NUS operation, or null
  var NUS_ON = false; // the status poll is running
  var NUS_BG = false; // the user dismissed the progress dialog; the job continues in the background

  function nusTid(it) {
    var d = it && it.download;
    return d && d.title_id ? String(d.title_id).toLowerCase() : '';
  }
  function nusOk(it) { return !!(it && it.download && it.download.dest === 'nus' && /^[0-9a-f]{16}$/.test(nusTid(it))); }
  function nusInfo(id, done) {
    var it = byId[id], tid = nusTid(it);
    if (!PLUG) return; // the page re-renders when the plugin answers; do not cache a failure
    if (!tid) { if (done) done(null); return; }
    if (NUSINFO[id]) { if (done) done(NUSINFO[id]); return; }
    api('/nus/info?tid=' + tid, function (j) {
      if (j && j.ok) {
        NUSINFO[id] = j;
        if (j.installed) NUSINST[id] = { ver: j.inst_ver, dev: j.dev };
        else delete NUSINST[id];
      }
      if (done) done(j && j.ok ? j : null);
    }, 25000);
  }
  function loadNus(it) {
    if (!nusOk(it) || NUSINFO[it.id]) return;
    nusInfo(it.id, function (j) {
      if (j) refreshIf(['title', 'downloads', 'dlc']);
      else if (!j) NUSINFO[it.id] = { ok: 0 };
    });
  }
  function nusPct(c) { return c && c.total ? Math.min(100, Math.round(c.got * 100 / c.total)) : 0; }
  function nusProgressText(c) {
    if (!c) return '';
    if (c.state === 'install') return T('nus_installing') + (c.itotal ? ' ' + Math.floor(c.igot * 100 / c.itotal) + '%' : '');
    if (c.state === 'system') return T('nus_sys_sending');
    if (c.state === 'canceling') return T('cancelling_download');
    if (c.state === 'info') return T('nus_meta');
    if (c.state === 'done') return T('nus_done_short');
    if (c.state === 'error') return nusErrText(c.err);
    if (c.state === 'cancelled') return T('e_cancelled');
    return mb(c.got) + (c.total ? ' ' + T('of') + ' ' + mb(c.total) + ' (' + nusPct(c) + '%)' : '');
  }
  // NUS backend error codes -> the store's own error texts.
  var NUS_ERRS = {
    'not-available': 'nus_err_avail', 'tmd': 'nus_err_tmd', 'version': 'nus_err_tmd',
    'space': 'nus_err_space', 'content': 'nus_err_content',
    'ticket': 'nus_err_key', 'otp': 'nus_err_key', 'key': 'nus_err_key',
    'install': 'nus_err_install', 'mcp': 'nus_err_install', 'info': 'nus_err_install',
    'not-installed': 'nus_err_install', 'deps': 'nus_err_install', 'corrupt': 'nus_err_install',
    'uninstall': 'nus_err_install', 'usb': 'nus_err_install', 'nand': 'nus_err_install',
    'not-allowed': 'nus_err_allowed', 'net': 'e_net', 'sd': 'e_sd', 'sd-open': 'e_sd',
    'busy': 'e_busy', 'cancelled': 'e_cancelled',
    // Download Management handoff errors
    'sys-slc': 'nus_err_sys_slc', 'sys-ticket': 'nus_err_sys_ticket', 'sys-plant': 'nus_err_sys_plant',
    'sys-nim': 'nus_err_sys_nim', 'sys-registered': 'nus_err_sys_registered',
    'sys-timeout': 'nus_err_sys_timeout', 'sys-installed': 'nus_err_sys_installed',
    'sys-gone': 'nus_err_sys_gone', 'sys-icon': 'nus_err_sys_icon', 'sys-shop': 'nus_err_sys_shop',
    'sys-refused': 'nus_err_sys_refused', 'sys-nodev': 'nus_err_sys_nodev', 'sys-not-in': 'nus_err_sys_not_in'
  };
  function nusErrText(e) {
    var k = NUS_ERRS[e];
    return k ? T(k) : T('nus_err_install') + ' (' + (e || '?') + ')';
  }
  // Detail page block: real NUS metadata, availability and installation status.
  function nusBoxHtml(it) {
    if (!nusOk(it)) return '';
    var info = NUSINFO[it.id], ins = NUSINST[it.id] || (INST[it.id] ? { ver: INST[it.id].ver, dev: '' } : null), h;
    h = '<div class="tsec">' + esc(T('nus_sec')) + '</div><div class="space"><table class="space-t">';
    if (info && info.ok) {
      h += '<tr><td class="k">' + esc(T('nus_version')) + '</td><td>' + esc(String(info.ver)) + '</td></tr>';
      h += '<tr><td class="k">' + esc(T('nus_contents')) + '</td><td>' + esc(String(info.contents)) + '</td></tr>';
      h += '<tr><td class="k">' + esc(T('t_size')) + '</td><td>' + sizeHtml(info.size) + '</td></tr>';
    }
    h += '<tr><td class="k">' + esc(T('nus_installed')) + '</td><td>' +
      (ins ? esc(T('nus_inst_yes', ins.ver, devName(ins.dev))) : esc(T('nus_inst_no'))) + '</td></tr>';
    if (NUS_CUR && NUS_CUR.id === it.id) h += '<tr><td class="k">' + esc(T('nus_progress')) + '</td><td>' + esc(nusProgressText(NUS_CUR)) + '</td></tr>';
    h += '</table></div>';
    // Settings -> Downloads -> "Download to SD option" (ask_install): shows the extra option to
    // only download the title's files to the install folder on the SD card. Off, a NUS title has
    // one action only: Send to Download Management.
    if (PLUG && PLUG.ask_install) h += '<div class="tsec-btn">' + link('btn-white small', 'nussd', it.id, esc(T('nus_only'))) + '</div>';
    return h;
  }

  function nusBusy() { return !!NUS_CUR; }

  // Settings -> Downloads -> "Download to SD option" (ask_install): only download the title's
  // files to the install folder on the SD card (/nus/download with install=0); nothing is installed.
  function nusSdOnly(id) {
    var it = byId[id];
    if (!PLUG) { sound('error'); dialog(esc(T('no_plugin')) + '<br>(' + esc(lastApiError || '-') + ')', [{ label: T('ok'), primary: true }]); return; }
    if (!it || !nusOk(it)) { sound('error'); dialog(esc(T('nus_no_id')), [{ label: T('ok'), primary: true }]); return; }
    if (nusBusy() || busy()) { sound('error'); dialog(esc(T('wup_busy')), [{ label: T('ok'), primary: true }]); return; }
    nusRun(it);
  }

  // Send to Download Management: the default action for every NUS title (title-page button
  // ---- Installation destination and storage checks ------------------------------------------
  // Settings -> Downloads -> "Ask where to install titles" (PLUG.ask_dest): every handoff asks
  // for the destination first, with only the connected, usable destinations selectable. With
  // the setting off the console's normal default is used: USB when a USB drive is connected,
  // else system memory (NAND/MLC). Free space is measured fresh before each handoff; a
  // destination that is too small is never used silently, and if neither destination has
  // enough room the download does not start.
  var INSTALL_FLOW = null;
  function sizeLabel(b) { var p = sizeParts(Math.max(0, +b || 0)); return p[0] + ' ' + p[1]; }
  function requestInstall(id, poll) {
    var it = byId[id];
    if (!it || !nusOk(it)) { sound('error'); dialog(esc(T('nus_no_id')), [{ label: T('ok'), primary: true }]); return; }
    if (!isOwned(id)) { sound('decide'); buy(id); return; }
    if (dmActive(id) || DM_GOING[id] || INSTALL_FLOW || HANDOFF) { sound('decide'); return; } // duplicate request guard
    if (!PLUG) { startOwnedDownload(id, autoDest()); return; }
    INSTALL_FLOW = id;
    // fresh=1 asks the plugin to measure free space again (the first call only; later polls reuse it).
    api(poll ? '/space' : '/space?fresh=1', function (sp) {
      if (INSTALL_FLOW !== id) return;
      if (sp && sp.busy && !(sp.sd >= 0 || sp.mlc >= 0 || sp.usb >= 0)) {
        INSTALL_FLOW = null; SPACE = null; spaceAt = 0;
        setTimeout(function () {
          var ph = parseHash();
          if (ph.view === 'title' && ph.arg === id && !dialogOpen) requestInstall(id, true);
        }, 1500);
        return;
      }
      SPACE = sp && sp.ok ? sp : { fail: 1 };
      spaceAt = new Date().getTime();
      if (SPACE.fail) {
        INSTALL_FLOW = null;
        sound('error');
        dialog(esc(T('space_unknown')), [{ label: T('ok'), primary: true }]);
        return;
      }
      nusInfo(id, function () {
        INSTALL_FLOW = null;
        var need = needBytes(it);
        var mlcOk = typeof SPACE.mlc === 'number' && SPACE.mlc > 0;
        var usbOk = typeof SPACE.usb === 'number' && SPACE.usb > 0;
        if (!mlcOk && !usbOk) { sound('error'); dialog(esc(T('space_none')), [{ label: T('ok'), primary: true }]); return; }
        if (PLUG.ask_dest) openDestDialog(id, need, mlcOk, usbOk);
        else checkSpaceThenStart(id, usbOk ? 'usb' : 'mlc', need);
      });
    }, 20000);
  }
  function openDestDialog(id, need, mlcOk, usbOk) {
    var it = byId[id];
    function row(to, ok, free) {
      return '<div class="dest-row ' + (ok ? 'ok' : 'off') + '"><b>' + esc(destName(to)) + '</b><span>' +
        (ok ? esc(T('dest_connected')) + ' · ' + esc(sizeLabel(free)) + ' ' + esc(T('dest_free'))
            : esc(T(to === 'usb' ? 'dest_usb_none' : 'dest_not_avail'))) + '</span></div>';
    }
    var h = '<b>' + esc(T('install_dest_title', it.name)) + '</b>' +
      (need > 0 ? '<br>' + esc(T('install_dest_need', sizeLabel(need))) : '') +
      '<div class="dest-list">' + row('mlc', mlcOk, SPACE.mlc) + row('usb', usbOk, SPACE.usb) + '</div>';
    var btns = [{ label: T('cancel') }];
    if (mlcOk) btns.push({ label: T('dest_mlc') + ' (' + sizeLabel(SPACE.mlc) + ' ' + T('dest_free') + ')',
      primary: !usbOk, fn: function () { checkSpaceThenStart(id, 'mlc', need); } });
    if (usbOk) btns.push({ label: T('dest_usb') + ' (' + sizeLabel(SPACE.usb) + ' ' + T('dest_free') + ')',
      primary: true, fn: function () { checkSpaceThenStart(id, 'usb', need); } });
    dialog(h, btns);
  }
  function checkSpaceThenStart(id, to, need) {
    var it = byId[id];
    if (!it) return;
    if (!SPACE || SPACE.fail) { sound('error'); dialog(esc(T('space_unknown')), [{ label: T('ok'), primary: true }]); return; }
    var free = typeof SPACE[to] === 'number' ? SPACE[to] : -1;
    if (free < 0) { sound('error'); dialog(esc(T('space_none')), [{ label: T('ok'), primary: true }]); return; }
    if (!need || need <= 0 || free >= need) { startOwnedDownload(id, to); return; }
    // The chosen destination is too small: offer the other one when it has enough room.
    var other = to === 'usb' ? 'mlc' : 'usb';
    var oFree = typeof SPACE[other] === 'number' ? SPACE[other] : -1;
    if (oFree > 0 && (!need || oFree >= need)) {
      sound('error');
      dialog(esc(T('space_switch_q', destName(to), sizeLabel(free), it.name, sizeLabel(need), destName(other), sizeLabel(oFree))), [
        { label: T('cancel') },
        { label: T('space_use_other', destName(other)), primary: true, fn: function () { startOwnedDownload(id, other); } }
      ]);
      return;
    }
    sound('error');
    dialog('<b>' + esc(T('space_both_low_title')) + '</b><br>' + esc(T('space_both_low', sizeLabel(need),
      typeof SPACE.mlc === 'number' && SPACE.mlc > 0 ? sizeLabel(SPACE.mlc) : T('dest_not_avail'),
      typeof SPACE.usb === 'number' && SPACE.usb > 0 ? sizeLabel(SPACE.usb) : T('dest_usb_none'))), [{ label: T('ok'), primary: true }]);
  }

  // nussys and every Download / Update button of a NUS title). The title is handed to the Wii U
  // Download Management (NUSspli PR #500): the system downloads and installs it in the
  // background, also in standby. The first question is the target storage.
  function nusSystemStart(id) {
    var it = byId[id];
    if (!it || !it.download || it.download.dest !== 'nus') { sound('error'); dialog(esc(T('only_nus')), [{ label: T('ok'), primary: true }]); return; }
    // Owned title: hand it to Download Management (retry or first download, never charged again).
    // Not owned yet: The Wii U eShop simulated purchase starts the same handoff after Purchase.
    if (isOwned(id)) requestInstall(id);
    else { sound('decide'); buy(id); }
  }

  // Download to SD only: the files go to the install folder on the SD card (install=0); nothing
  // is installed.
  function nusRun(it) {
    var d = it.download, tid = nusTid(it);
    NUS_BG = false;
    var q = '/nus/download?tid=' + tid + '&to=mlc&install=0&keep=1' +
      (d.key ? '&key=' + encodeURIComponent(d.key) : '') +
      (d.ver ? '&ver=' + encodeURIComponent(d.ver) : '');
    dialog(esc(T('nus_meta')), []);
    api(q, function (j) {
      if (!j || !j.ok) {
        sound('error');
        dialog(esc(T('nus_fail')) + '<br>' + esc(nusErrText(j ? j.err : 'net')), [{ label: T('ok'), primary: true }]);
        return;
      }
      NUS_CUR = { id: it.id, state: 'info', got: 0, total: 0, igot: 0, itotal: 0, install: false };
      nusMsg(it, true);
      nusPoll(it);
    }, 20000);
  }

  function nusBarPct(c) {
    if (!c) return 0;
    if (c.state === 'install' && c.itotal) return Math.min(100, Math.floor(c.igot * 100 / c.itotal));
    return nusPct(c);
  }
  function nusDlgHtml(it) {
    var ind = NUS_CUR && NUS_CUR.state === 'info';
    var pct = ind ? 100 : nusBarPct(NUS_CUR);
    return '<b>' + esc(it.name) + '</b><br>' + esc(nusProgressText(NUS_CUR)) +
      '<div class="bar dlg-bar"><div class="bar-fill' + (ind ? ' ind' : '') + '" style="width:' + pct + '%"></div></div>';
  }
  function nusMsg(it, cancellable) {
    var html = nusDlgHtml(it);
    if (cancellable) {
      dialog(html, [{ label: T('cancel'), fn: function () {
        api('/nus/cancel', function (j) {
          if (j && j.ok) { if (NUS_CUR) NUS_CUR.state = 'canceling'; nusMsg(it, false); }
          else { sound('error'); nusMsg(it, true); }
        }, 8000);
      } }, { label: T('ok'), primary: true, fn: function () { NUS_BG = true; paintQueue(); } }]);
    } else dialog(html, [{ label: T('ok'), primary: true, fn: function () { NUS_BG = true; paintQueue(); } }]);
    $('dlg').setAttribute('data-nus', '1');
    $('dlg').setAttribute('data-nus-cancel', cancellable ? '1' : '0');
  }

  function nusPoll(it) {
    if (NUS_ON) return;
    NUS_ON = true;
    (function tick() {
      api('/nus/status', function (st) {
        if (!st) { // the plugin did not answer: try again, the operation keeps running
          setTimeout(tick, 2000);
          return;
        }
        if (NUS_CUR) {
          NUS_CUR.state = st.state; NUS_CUR.got = st.got || 0; NUS_CUR.total = st.total || 0;
          NUS_CUR.igot = st.igot || 0; NUS_CUR.itotal = st.itotal || 0; NUS_CUR.err = st.err;
          NUS_CUR.phase = st.phase; NUS_CUR.file = st.file;
        }
        var cancelable = st.state === 'info' || st.state === 'download';
        if (!dialogOpen) {
          // The queue page has its own live row: do not put a modal dialog on top of it. If the
          // user dismissed the dialog, keep the job in the background instead of reopening it.
          if (parseHash().view === 'queue' || NUS_BG) paintQueue();
          else if (cancelable) nusMsg(it, true);
          else nusMsg(it, false);
        }
        else if ($('dlg').getAttribute('data-nus') === '1') {
          // A running job cannot be cancelled at every step: drop the Cancel button.
          if (!cancelable && $('dlg').getAttribute('data-nus-cancel') === '1') nusMsg(it, false);
          else $('dlg-text').innerHTML = nusDlgHtml(it);
        }
        if (st.state === 'done' || st.state === 'error' || st.state === 'cancelled' || st.state === 'idle') {
          NUS_ON = false;
          nusFinished(it, st);
          return;
        }
        setTimeout(tick, 700);
      }, 6000);
    })();
  }

  function nusFinished(it, st) {
    var ok = st.state === 'done', cancelled = st.state === 'cancelled', system = !!st.system;
    NUS_CUR = null;
    NUS_BG = false;
    report('nus-end:' + st.state + ':' + (st.err || ''));
    HIST.unshift({ id: it.id, name: it.name, ok: ok, err: ok ? '' : (cancelled ? 'cancelled' : (st.err || '')), t: new Date().getTime() });
    if (HIST.length > 30) HIST.length = 30;
    save('hist', HIST);
    NUSINFO = {};
    // A NUS job of this title ended: if this page held the HOME lock for a handoff, release it
    // (also when the plugin reports a plain terminal state without the system flag).
    handoffRelease(it.id);
    if (system) {
      // The handoff job ended: move a title that is still "starting" on.
      var dm = DL[it.id];
      if (dm && dm.state === 'starting') {
        if (ok) { dm.state = 'queued'; dm.err = ''; dm.msg = ''; dm.code = 0; dmSave(); }
        else {
          dm.state = 'failed'; dm.err = cancelled ? 'cancelled' : (st.err || 'sys-refused');
          dm.msg = st.msg || ''; dm.code = 0; dm.t = new Date().getTime(); dmSave();
        }
        paintDm(); dmRefreshViews();
      }
    }
    if (ok) {
      sound('ok');
      if (system) {
        // The Download Management downloads and installs the title in the background; the plugin
        // installs nothing and does not see the progress. The task stays in the Download
        // Management applet, which also removes it.
        rememberDownload(it.id);
        dialog(T('nus_sys_done', '<b>' + esc(it.name) + '</b>') + '<br><span class="note">' + esc(T('nus_sys_done_note')) + '</span>', [{ label: T('ok'), primary: true }]);
        refreshIf(['title', 'downloads']);
        return;
      }
      // Download to SD only: the files stay in the install folder on the SD card.
      acquire(it.id);          // shows up in Your Downloads and on the store shelves
      rememberDownload(it.id);
      dialog(T('dl_ok', '<b>' + esc(it.name) + '</b>') + '<br><span class="note">' + esc(T('nus_only_note')) + '</span>', [{ label: T('ok'), primary: true }]);
      refreshIf(['title', 'downloads']);
    } else if (cancelled) {
      sound('back');
      dialog(esc(T('e_cancelled')), [{ label: T('ok'), primary: true }]);
    } else {
      sound('error');
      dialog(esc(system ? T('nus_sys_fail') : T('nus_fail')) + '<br>' + esc(nusErrText(st.err)) +
        (st.msg ? '<br><span class="note">' + esc(st.msg) + '</span>' : ''), [{ label: T('ok'), primary: true }]);
    }
  }

  // A NUS job lives in the plugin, not in this page. After a reload, or when the job was started
  // from another screen, this quiet watcher finds it and shows it on the download bar. It does
  // not open a modal dialog: only a job started here asks for choices.
  var NUS_WATCH = false, HOME_SYNCED = false;
  function nusActiveState(st) {
    return !!st && (st.state === 'info' || st.state === 'download' || st.state === 'install' || st.state === 'system' || st.state === 'canceling');
  }
  function nusItemByTid(tid) {
    tid = String(tid || '').toLowerCase();
    if (!tid || tid === '0000000000000000') return null;
    for (var i = 0; i < data.items.length; i++) if (nusTid(data.items[i]) === tid) return data.items[i];
    return null;
  }
  function watchNus() {
    if (NUS_WATCH || !PLUG) return;
    NUS_WATCH = true;
    (function tick() {
      if (!PLUG) { NUS_WATCH = false; return; }
      if (NUS_ON) { setTimeout(tick, 1500); return; }
      api('/nus/status', function (st) {
        // Keep the HOME lock in step with the plugin and with the page's own "Adding…" entries:
        // a system job (handoff) holds it, also when this page was reloaded or opened while the
        // job runs; a reload with a title still starting holds it until that entry resolves.
        // The first status answer unlocks a normal launch; later ones only release our own lock.
        if (st) {
          var sysActive = !!(st.system && nusActiveState(st));
          if (sysActive || (!HANDOFF && dmHasStarting())) { homeLock(true); HOME_SYNCED = true; }
          else if (!HANDOFF && (!HOME_SYNCED || HOME_LOCKED === true)) { homeLock(false); HOME_SYNCED = true; }
        }
        if (st && nusActiveState(st)) {
          var it = nusItemByTid(st.tid);
          if (it && !NUS_ON && !DM_OWN[String(st.tid || '').toLowerCase()] && !DM_OWN[nusTid(it)]) {
            NUS_CUR = { id: it.id, state: st.state, got: st.got || 0, total: st.total || 0,
              igot: st.igot || 0, itotal: st.itotal || 0, install: !!st.install, err: st.err };
            NUS_BG = true; // found after a reload: keep the dialog closed
            nusPoll(it);
          }
        } else if (st && NUS_CUR && !NUS_ON) {
          NUS_CUR = null;
          refreshIf(['queue', 'downloads', 'title']);
        }
        paintDlStrip();
        setTimeout(tick, (!HOME_SYNCED || dmHasStarting()) ? 1500 : 6000);
      }, 6000);
    })();
  }

  function startDownload(id) {
    var it = byId[id];
    if (!it || !it.download) return;
    // NUS titles: owned titles download or retry at once (never charged again); titles not
    // owned yet open the original-style purchase screen.
    if (it.download.dest === 'nus') { nusSystemStart(id); return; }
    // The homebrew app and WUP channel installers were removed with the homebrew support.
    sound('error');
    dialog(esc(T('only_nus')), [{ label: T('ok'), primary: true }]);
  }

  // Polls the plugin while something is downloading, whatever page is open.
  function monitor() {
    if (monitorOn) return;
    monitorOn = true;
    (function tick() {
      api('/status', function (j) {
        if (!j) { monitorOn = false; paintQueue(T('lost')); return; }
        var wasCancelable = CUR && (CUR.state === 'connect' || CUR.state === 'download');
        if (CUR) {
          CUR.state = CUR.cancelRequested && j.state !== 'cancelled' && j.state !== 'error' ? 'canceling' : j.state;
          CUR.got = j.got || 0; CUR.total = j.total || 0;
        }
        var isCancelable = CUR && (CUR.state === 'connect' || CUR.state === 'download');
        if (wasCancelable !== isCancelable && parseHash().view === 'queue') route();
        else paintQueue();
        if (j.state === 'done' || j.state === 'error' || j.state === 'cancelled' || j.state === 'idle') {
          monitorOn = false;
          finished(j);
          return;
        }
        setTimeout(tick, 500);
      }, 4000);
    })();
  }

  var ERRS = { busy: 'e_busy', sd: 'e_sd', 'sd-open': 'e_sd', write: 'e_sd', sha: 'e_check', md5: 'e_check', connect: 'e_net', dns: 'e_net', host: 'e_net', cancelled: 'e_cancelled',
    'dm-fail': 'dl_failed', 'no-plugin': 'no_plugin', 'sys-busy': 'wup_busy', 'sys-gone': 'dl_task_gone' };
  function errText(e) {
    if (ERRS[e]) return T(ERRS[e]);
    if (NUS_ERRS[e]) return T(NUS_ERRS[e]); // sys-* handoff errors in the history
    return 'Error: ' + (e || '?');
  }

  function finished(j) {
    var it = CUR && byId[CUR.id];
    var isPluginUpdate = !!(it && it.id === PLUGIN_UPDATE_ID);
    CUR = null;
    report('dl-end:' + j.state + ':' + j.file + ':' + (j.err || ''));
    if (it && (j.state === 'done' || j.state === 'error' || j.state === 'cancelled')) {
      var ok = j.state === 'done';
      var cancelled = j.state === 'cancelled';
      HIST.unshift({ id: it.id, name: it.name, ok: ok, err: ok ? '' : (cancelled ? 'cancelled' : (j.err || '')), t: new Date().getTime() });
      if (HIST.length > 30) HIST.length = 30;
      save('hist', HIST);
      if (ok) {
        rememberDownload(it.id);
        INST[it.id] = { how: 'store', ver: it.download.ver || '' };
        SVER[it.id] = it.download.ver || '';
        save('sver', SVER);
        sound('ok');
      } else if (!cancelled) sound('error');
      if (isPluginUpdate) PLUGIN_UPDATE.state = ok ? 'downloaded' : 'available';
      var v = parseHash().view;
      if (v === 'queue' && !dialogOpen) route(); // show the finished state and the history
      if (v === 'queue' && !QUEUE.length && !cancelled) {
        var k = kindOf(it);
        dialog(ok ? T('dl_ok', '<b>' + esc(it.name) + '</b>') + '<br>' + esc(T(isPluginUpdate ? 'plugin_update_restart' : (k === 'plugin' ? 'rv_plugin' : 'rv_app')))
                  : esc(T('dl_fail')) + '<br>' + esc(errText(j.err)), [{ label: T('ok'), primary: true }]);
      }
    }
    SDFILES = null; // the SD changed: scan again when needed
    scanSd(function () { refreshIf(['downloads', 'title', 'dlc']); });
    next();
  }
  function next() {
    paintQueue();
    if (!QUEUE.length || busy()) return;
    var it = byId[QUEUE.shift()];
    if (!it) { next(); return; }
    begin(it, function (j) {
      if (!(j && j.ok)) {
        HIST.unshift({ id: it.id, name: it.name, ok: false, err: j ? j.err : 'plugin', t: new Date().getTime() });
        save('hist', HIST);
        next();
      }
      paintQueue();
    });
  }

  // "Download status" page: current download, queue and history.
  function fmtDate(t) {
    var d = new Date(t);
    function two(n) { return (n < 10 ? '0' : '') + n; }
    return two(d.getDate()) + '/' + two(d.getMonth() + 1) + ' ' + two(d.getHours()) + ':' + two(d.getMinutes());
  }
  function curText() {
    if (!CUR) return '';
    var pct = CUR.total ? Math.min(100, Math.round(CUR.got * 100 / CUR.total)) : 0;
    if (CUR.state === 'canceling') return T('cancelling_download');
    if (CUR.state === 'download') return mb(CUR.got) + (CUR.total ? ' ' + T('of') + ' ' + mb(CUR.total) + ' (' + pct + '%)' : '');
    if (CUR.state === 'verify') return T('verifying');
    if (CUR.state === 'extract') return T('installing') + (CUR.total ? ' (' + pct + '%)' : '');
    return T('connecting');
  }
  function cancelCurrentDownload() {
    if (!CUR || (CUR.state !== 'connect' && CUR.state !== 'download')) return;
    CUR.state = 'canceling';
    CUR.cancelRequested = true;
    paintQueue(T('cancelling_download'));
    api('/cancel', function (j) {
      if (j && j.ok) {
        if (CUR) CUR.state = 'canceling';
        if (parseHash().view === 'queue') route();
        else paintQueue(T('cancelling_download'));
      } else {
        sound('error');
        api('/status', function (st) {
          if (CUR) {
            CUR.cancelRequested = false;
            if (st) { CUR.state = st.state; CUR.got = st.got || 0; CUR.total = st.total || 0; }
          }
          if (parseHash().view === 'queue') route();
          else paintQueue(T('e_not_cancellable'));
        });
      }
    });
  }
  function qRow(it, right, sub) {
    return '<div class="srow qrow">' +
      '<div class="srow-icon">' + art(it, 'icon') + '</div>' +
      '<div class="srow-name">' + esc(it.name) + '</div>' +
      '<div class="srow-sub">' + sub + '</div>' +
      (right ? '<div class="srow-btns">' + right + '</div>' : '') +
    '</div>';
  }
  views.queue = function () {
    var h = crumb(T('dl_status')), i, it;
    // Purchased titles tracked in the Download Management (independent of the purchase state).
    var dmIds = [], did;
    for (did in DL) if (DL.hasOwnProperty(did) && DL[did] && byId[did] && !INST[did] && DL[did].state !== 'completed') dmIds.push(did);
    dmIds.sort(function (a, b) { return (DL[b].t || 0) - (DL[a].t || 0); });
    if (dmIds.length) {
      h += sec(T('dl_status_sec'));
      for (i = 0; i < dmIds.length; i++) {
        h += '<div class="store-dm-card"><h3>' + esc(byId[dmIds[i]].name) + '</h3>' +
          '<div class="dm-live" data-id="' + esc(dmIds[i]) + '"></div></div>';
      }
    }
    // NUS operations (NUSspli backend) run on their own state machine in the plugin.
    if (NUS_CUR && byId[NUS_CUR.id]) {
      var nit = byId[NUS_CUR.id];
      var nbar = nusBarPct(NUS_CUR);
      h += sec(T('nus_sec')) + '<div class="dl-box"><div class="dl-icon">' + art(nit, 'icon') + '</div>' +
        '<div class="dl-info"><div class="dl-name">' + esc(nit.name) + '</div>' +
        '<div class="bar"><div class="bar-fill" id="nus-bar-fill" style="width:' + nbar + '%"></div></div>' +
        '<div class="dl-state" id="nus-dl-prog">' + esc(nusProgressText(NUS_CUR)) + '</div></div></div>' +
        ((NUS_CUR.state === 'info' || NUS_CUR.state === 'download') ? '<div class="see-all">' + link('btn-white small', 'nuscancel', null, esc(T('cancel'))) + '</div>' : '');
    }
    h += sec(T('q_history'));
    if (!HIST.length) h += '<div class="mm2-text">' + esc(T('q_nohist')) + '</div>';
    for (i = 0; i < HIST.length && i < 15; i++) {
      var e = HIST[i];
      it = byId[e.id] || { name: e.name, id: e.id };
      h += qRow(it, byId[e.id] ? link('btn-white', 'title', e.id, esc(T('more'))) : '',
        fmtDate(e.t) + ' &middot; ' + (e.ok ? '<span class="ok">' + esc(T('q_ok')) + '</span>' : '<span class="bad">' + esc(errText(e.err)) + '</span>'));
    }
    if (HIST.length) h += '<div class="see-all">' + link('btn-white small', 'clearhist', null, esc(T('q_clear'))) + '</div>';
    return h;
  };
  // Update the progress bar in place (no full redraw while the cursor is on the page).
  function paintQueue(msg) {
    if (parseHash().view !== 'queue') return;
    var fill = $('bar-fill'), txt = $('dl-prog');
    if (CUR && fill) {
      var pct = CUR.total ? Math.min(100, Math.round(CUR.got * 100 / CUR.total)) : 0;
      fill.style.width = pct + '%';
      if (txt) txt.innerHTML = esc(msg || curText());
    }
    var nfill = $('nus-bar-fill'), ntxt = $('nus-dl-prog');
    if (NUS_CUR && nfill) {
      var npct = nusBarPct(NUS_CUR);
      nfill.style.width = npct + '%';
      if (ntxt) ntxt.innerHTML = esc(nusProgressText(NUS_CUR));
    }
    paintDlStrip();
    if (!CUR && !NUS_CUR && !dialogOpen) route();
  }
  // A small bar on every page while a download runs. Tapping it opens Download status.
  function dlBarPct(c) {
    if (!c) return 0;
    if (c.state === 'install' && c.itotal) return Math.min(100, Math.floor(c.igot * 100 / c.itotal));
    return c.total ? Math.min(100, Math.round(c.got * 100 / c.total)) : 0;
  }
  function paintDlStrip() {
    var el = $('dlstrip');
    if (!el) return;
    var nus = !!NUS_CUR, c = NUS_CUR || CUR, it = c && byId[c.id];
    if (!c || !it) {
      // Download Management task of a purchased title: real state and progress on the bar.
      var dids = dmActiveIds();
      if (dids.length) {
        var did = dids[0], dd = DL[did], dit = byId[did];
        if (dit && dd) {
          var dstate = dd.state, dpct = dmPctV(dd), dind = dstate === 'starting' || dstate === 'queued';
          var dtxt = dmStateText(did) + (dstate === 'installing' && dd.total ? ' ' + dpct + '%' : '');
          var dkey = 'dm|' + did + '|' + dstate + '|' + dpct + '|' + dtxt;
          el.style.display = 'block';
          addClass(document.body, 'dl-on');
          if (el.getAttribute('data-key') === dkey) return;
          el.setAttribute('data-key', dkey);
          $('dlstrip-name').innerHTML = esc(dit.name);
          $('dlstrip-pct').innerHTML = dind ? '' : dpct + '%';
          $('dlstrip-state').innerHTML = esc(dtxt);
          var dfill = $('dlstrip-fill');
          if (dind) addClass(dfill, 'ind'); else delClass(dfill, 'ind');
          dfill.style.width = (dind ? 100 : dpct) + '%';
          return;
        }
      }
      el.style.display = 'none'; delClass(document.body, 'dl-on'); return;
    }
    var pct = dlBarPct(c), txt = nus ? nusProgressText(c) : curText();
    var key = c.id + '|' + c.state + '|' + pct + '|' + txt;
    el.style.display = 'block';
    addClass(document.body, 'dl-on');
    if (el.getAttribute('data-key') === key) return;
    el.setAttribute('data-key', key);
    var info = c.state === 'info';
    $('dlstrip-name').innerHTML = esc(it.name);
    $('dlstrip-pct').innerHTML = info || !pct ? '' : pct + '%';
    $('dlstrip-state').innerHTML = esc(txt);
    var fill = $('dlstrip-fill');
    if (info) addClass(fill, 'ind'); else delClass(fill, 'ind');
    fill.style.width = (info ? 100 : pct) + '%';
  }
  // Small badge on "My Menu" while something is downloading.
  setInterval(function () {
    var b = $('dl-badge');
    if (b) b.style.display = CUR || NUS_CUR || QUEUE.length || dmActiveIds().length ? 'block' : 'none';
    paintDlStrip();
  }, 1000);

  // Delete: through The Wii U eShop's record when it has one, else the package's own file list.
  function removeDownload(id) {
    var it = byId[id], inst = INST[id];
    if (!it || !it.download || !PLUG) return;
    dialog(T('remove_q', '<b>' + esc(it.name) + '</b>'), [{ label: T('cancel') }, { label: T('del'), primary: true, fn: function () {
      $('loading').style.display = 'block';
      removeFiles(it, inst, function (ok) {
        $('loading').style.display = 'none';
        if (ok) {
          sound('ok');
          delete INST[id];
          delete mine[id]; save('mine', mine);
          SDFILES = null;
          scanSd(function () { route(); });
        } else { sound('error'); dialog(esc(T('remove_fail')), [{ label: T('ok'), primary: true }]); }
      });
    } }]);
  }
  function removeFiles(it, inst, done) {
    api('/remove?' + dlKey(it), function (j) { done(!!(j && j.ok)); });
  }

  // ------------------------------------------------------------------ other pages
  views.dlp = function () { return views.queue(); };

  // Account activity: every title acquired with this account, newest first.
  views.activity = function () {
    var h = crumb(T('activity')), l = [];
    for (var id in ACQ) l.push({ id: id, t: ACQ[id] });
    for (var fi = 0; fi < WALLET.hist.length; fi++) l.push({ fund: WALLET.hist[fi], t: WALLET.hist[fi].t });
    l.sort(function (a, b) { return b.t - a.t; });
    if (!l.length) return h + '<div class="empty">' + esc(T('no_activity')) + '</div>';
    var spent = 0;
    for (var hi = 0; hi < WALLET.hist.length; hi++) if (WALLET.hist[hi].amt < 0) spent -= WALLET.hist[hi].amt;
    h += '<div class="act-sum">' + esc(T('bal_now')) + ' <b>' + esc(money(WALLET.bal)) + '</b> &middot; ' + esc(T('act_total', l.length)) + ' &middot; ' + esc(T('act_spent')) + ' <b>' + esc(money(spent)) + '</b></div>';
    h += '<table class="act-table"><tr><th>' + esc(T('act_date')) + '</th><th>' + esc(T('act_item')) + '</th><th>' + esc(T('act_type')) + '</th><th>' + esc(T('act_amount')) + '</th></tr>';
    for (var i = 0; i < l.length; i++) {
      var fu = l[i].fund;
      if (fu) {
        if (fu.amt < 0) h += '<tr><td>' + esc(fmtDay(fu.t)) + '</td><td>' + esc(fu.label) + '</td><td>' +
          esc(T('act_buy')) + '</td><td>-' + esc(money(-fu.amt)) + '</td></tr>';
        else h += '<tr><td>' + esc(fmtDay(fu.t)) + '</td><td>' + esc(T('act_funds')) + (fu.label ? ' (' + esc(fu.label) + ')' : '') + '</td><td>' +
          esc(T('act_add')) + '</td><td>+' + esc(money(fu.amt)) + '</td></tr>';
        continue;
      }
      var it = byId[l[i].id];
      h += '<tr><td>' + esc(fmtDay(l[i].t)) + '</td><td>' +
        (it ? link('act-link', 'title', it.id, '<span class="act-ico' + iconShapeClass(it) + '">' + art(it, 'icon') + '</span>' + esc(it.name)) : esc(l[i].id)) +
        '</td><td>' + esc(T('act_acq')) + '</td><td>' + esc(money(0)) + '</td></tr>';
    }
    return h + '</table>';
  };

  // Full-screen screenshots: #shot/<id>|<n>, like the original eShop: the whole picture,
  // a Close tab (B) and left/right buttons that hide after 1 s and come back on any input.
  views.shot = function (arg) {
    var p = String(arg || '').split('|'), it = byId[p[0]], n = parseInt(p[1], 10) || 0;
    if (!it || !it.screens || !it.screens.length) return '<div class="empty">' + esc(T('loading')) + '</div>';
    var c = it.screens.length;
    n = (n % c + c) % c;
    var h = '<div id="viewer">' + '<div class="vw-img">' + pic(it.screens[n]) + '</div>';
    if (c > 1) {
      if (n > 0) h += link('vw-pager vw-prev', 'shotgo', it.id + '|' + (n - 1), '');
      if (n < c - 1) h += link('vw-pager vw-next', 'shotgo', it.id + '|' + (n + 1), '');
    }
    h += link('vw-close', 'back', null, '<span>' + esc(T('close')) + '</span>') + '</div>';
    return h;
  };
  // Diagnostics: tell the PC log whether the console can load a program's screenshots.
  var probed = {};
  function probeShots(view, arg) {
    var it = byId[String(arg || '').split('|')[0]];
    if (!it) return;
    var n = it.screens ? it.screens.length : 0;
    if (probed[it.id]) return;
    probed[it.id] = 1;
    report('shots:' + view + ':' + it.id + ':' + n + ':' + (it.screens && n ? it.screens[0] : '-'), true);
    if (!n) return;
    var im = new Image(), t0 = new Date().getTime();
    im.onload = function () { report('shot-ok:' + it.id + ':' + im.width + 'x' + im.height + ':' + (new Date().getTime() - t0) + 'ms', true); };
    im.onerror = function () { report('shot-err:' + it.id + ':' + (new Date().getTime() - t0) + 'ms', true); };
    im.src = it.screens[0];
  }
  var shotTimer = null, shotKeepHidden = false;
  function shotWake() {
    var v = $('viewer');
    if (!v) return;
    v.className = '';
    clearTimeout(shotTimer);
    shotTimer = setTimeout(function () { var w = $('viewer'); if (w) w.className = 'vw-hide'; }, 3000);
  }

  views.settings = function () {
    var h = crumb(T('settings_btn')), i;
    h += '<div class="group-title">' + esc(T('language')) + '</div><div class="lang-grid">';
    for (i = 0; i < LANGS.length; i++) h += link('lang-btn raised' + (i === LANG ? ' sel' : ''), 'lang', LANGS[i].id, esc(LANGS[i].name) + (i === LANG ? '<span class="tick ico-check"></span>' : ''));
    h += '</div>';
    h += '<div class="group-title">' + esc(T('appearance')) + '</div>';
    h += link('accent-btn dark-toggle' + (DARK_MODE ? ' sel' : ''), 'darkmode', null,
      '<span class="accent-swatch" style="background:' + (DARK_MODE ? '#252b38' : '#eef0f4') + '"></span>' +
      '<span class="accent-label">' + esc(T('dark_mode')) + '</span><span class="dark-state">' + esc(T(DARK_MODE ? 'on' : 'off')) + '</span>');
    h += '<div class="group-title">' + esc(T('accent_title')) + '</div><div class="accent-grid">';
    for (i = 0; i < ACCENTS.length; i++) {
      var ac = ACCENTS[i], selected = ac.id === ACCENT;
      h += link('accent-btn raised' + (selected ? ' sel' : ''), 'accent', ac.id,
        '<span class="accent-swatch" style="background:' + ACCENT_COLORS[ac.id].main + '"></span>' +
        '<span class="accent-label">' + esc(T(ac.label)) + '</span>' + (selected ? '<span class="tick ico-check"></span>' : ''));
    }
    h += '</div>';
    h += '<div class="group-title">' + esc(T('currency_title')) + '</div><div class="currency-control"><div class="selbox"><select id="currency-select" class="selbox-sel f" data-act="currency">';
    var currencyLabel = '';
    for (i = 0; i < CURRENCIES.length; i++) {
      var cu = CURRENCIES[i];
      if (cu.code === CURRENCY) currencyLabel = cu.code + ' — ' + cu.name;
      h += '<option value="' + cu.code + '"' + (cu.code === CURRENCY ? ' selected' : '') + '>' + esc(cu.code + ' — ' + cu.name) + '</option>';
    }
    h += '</select><span class="selbox-txt">' + esc(currencyLabel) + '</span><span class="selbox-btn"><span class="tri"></span></span></div></div>';
    if (CURRENCY !== 'USD' && currencyRate(CURRENCY))
      h += '<div class="note currency-rate">' + esc(T('currency_rate', formatCurrency(100, CURRENCY), (FX_CACHE && FX_CACHE.updated) || '')) + '</div>';
    if (CURRENCY === 'USD' && FX_CACHE && FX_CACHE.rates)
      h += '<div class="note currency-rate">' + esc(T('currency_rate', formatCurrency(100, 'EUR'), (FX_CACHE.updated || ''))) + '</div>';
    if (!currencyRate(CURRENCY))
      h += '<div class="note currency-rate">' + esc(T(FX_FAILED && !FX_LOADING ? 'currency_unavailable' : 'currency_wait')) + '</div>';
    h += '<div class="note currency-credit">' + esc(T('currency_source')) + '</div>';
    var cur = (PLUG && PLUG.bgm) || load('bgm', 'auto'), list = bgmList();
    h += '<div class="group-title">' + esc(T('music')) + '</div>';
    if (PLUG) h += '<div class="note">' + esc(T('season_now', seasonName(PLUG.season))) + ' ' +
      esc(PLUG.nmusic ? T('music_files', PLUG.nmusic) : T('music_hint')) + '</div>';
    for (i = 0; i < list.length; i++) h += menuRow('bgm', list[i].id, 'ico-music', list[i].name, list[i].sub, cur === list[i].id);
    h += '<div class="group-title">' + esc(T('dl_opt_title')) + '</div>';
    if (PLUG) {
      h += menuRow('askdest', null, 'ico-download', T('ask_dest'), T(PLUG.ask_dest ? 'on' : 'off'), !!PLUG.ask_dest);
      h += '<div class="note dest-explain"><b>' + esc(T('ask_dest_note1')) + '</b><br><b>' + esc(T('ask_dest_note2')) + '</b></div>';
      h += menuRow('askinstall', null, 'ico-download', T('ask_install'), T(PLUG.ask_install ? 'on' : 'off'), !!PLUG.ask_install);
      h += '<div class="note">' + esc(T('ask_install_note')) + '</div>';
    } else h += '<div class="note">' + esc(T('no_plugin')) + '</div>';
    h += pluginUpdateSection();
    h += '<div class="group-title">' + esc(T('info')) + '</div><div class="panel">' +
      '<b>The Wii U eShop</b> v' + VERSION + ' &middot; ' + (PLUG ? 'plugin v' + esc(PLUG.v) : 'plugin: -') + '</div>';
    // Credits & Acknowledgements: the very bottom of Settings.
    h += '<div class="group-title">' + esc(T('credits_title')) + '</div>' + creditsHtml();
    return h;
  };
  // Every reused project, library, asset source and service, with author, use, link and licence.
  function creditsHtml() {
    var h = '';
    function linkOrName(e) {
      return e.link ? '<a class="ext-link" href="' + esc(e.link) + '" target="_blank" rel="noopener">' + esc(e.name) + '</a>' : esc(e.name);
    }
    function group(titleKey, list) {
      var o = '<div class="cr-group"><div class="cr-group-title">' + esc(T(titleKey)) + '</div>';
      for (var i = 0; i < list.length; i++) {
        var e = list[i];
        o += '<div class="cr-item"><div class="cr-name">' + linkOrName(e) + '</div>' +
          (e.author ? '<div class="cr-author">' + esc(e.author) + '</div>' : '') +
          '<div class="cr-use">' + esc(e.use) + '</div>' +
          (e.lic ? '<div class="cr-lic">' + esc(e.lic) + '</div>' : '') + '</div>';
      }
      return o + '</div>';
    }
    h += group('credits_code', [
      { name: 'The Wii U eShop', author: 'Bob Bobbinson', use: 'This fork: NUS download and install backend, built-in store, account compatibility, catalogue, console pages and video relay.', link: '', lic: 'GPL-3.0' },
      { name: 'eShop-U', author: 'eithancrea-true (original project)', use: 'Base plugin, eShop applet redirect, store pages, reviews service and purchase screens of this fork. Renamed and extended as The Wii U eShop.', link: 'https://github.com/eithancrea-true/eshop-u', lic: 'GPL-3.0' },
      { name: 'LarpShop', author: 'Sudou64', use: 'Archived original eShop front page (home tiles), catalogue metadata, title details, Archived Videos browser and the Wii U video player flow (hidden HQ/LQ video elements, window.wiiu.videoplayer).', link: 'https://github.com/Sudou64/LarpShop', lic: 'No licence file in the repository (all rights reserved by its author); used with attribution' },
      { name: 'NUSspli (with the Download Management handoff, PR #500)', author: 'V10lator, Pokes303 and contributors (PR #500 by malik05051)', use: 'NUS download and install backend inside the plugin: title metadata, tickets, contents and the Download Management handoff.', link: 'https://github.com/V10lator/NUSspli', lic: 'GPL-3.0' },
      { name: 'Inkay', author: 'Pretendo Network', use: 'eShop applet access patching and URL/identity hooks that keep the eShop usable.', link: 'https://github.com/PretendoNetwork/Inkay', lic: 'GPL-3.0' },
      { name: 'Aroma / Wii U Plugin System (WUPS)', author: 'Maschell and the wiiu-env contributors', use: 'Plugin runtime, plugin menu and WUPS API.', link: 'https://github.com/wiiu-env/WiiUPluginSystem', lic: 'LGPL-3.0' },
      { name: 'libmocha', author: 'Maschell and the wiiu-env contributors', use: 'Kernel patch library linked into the plugin (-lmocha).', link: 'https://github.com/wiiu-env/libmocha', lic: 'LGPL-3.0' },
      { name: 'MochaPayload (Mocha)', author: 'Maschell and the wiiu-env contributors', use: 'Kernel patches loaded by Aroma, which the plugin runs under.', link: 'https://github.com/wiiu-env/MochaPayload', lic: 'GPL-2.0' },
      { name: 'NotificationModule', author: 'Maschell (wiiu-env)', use: 'On-screen notifications (-lnotifications).', link: 'https://github.com/wiiu-env/NotificationModule', lic: 'GPL-3.0' }
    ]);
    h += group('credits_libs', [
      { name: 'wut', author: 'devkitPro', use: 'Wii U runtime and libraries used to build the plugin (-lwut).', link: 'https://github.com/devkitPro/wut', lic: 'Zlib licence' },
      { name: 'devkitPPC / devkitPro toolchain', author: 'devkitPro', use: 'Cross-compiler and toolchain used to build wiiu-eshop.wps.', link: 'https://devkitpro.org', lic: 'GPL-3.0 (toolchain); runtime exception applies to built code' },
      { name: 'mbedTLS', author: 'ARM Limited and Mbed TLS contributors', use: 'Cryptography: SHA-256 hashing, signatures and TLS helpers (-lmbedtls, -lmbedx509, -lmbedcrypto).', link: 'https://github.com/Mbed-TLS/mbedtls', lic: 'Apache-2.0 (dual-licensed with GPL-2.0-or-later)' },
      { name: 'zlib', author: 'Jean-loup Gailly and Mark Adler', use: 'Decompression of compressed eShop pages and archived video data (-lz).', link: 'https://zlib.net', lic: 'zlib licence' },
      { name: 'libkernel', author: 'Maschell and the wiiu-env contributors', use: 'Kernel helper library used by the plugin (-lkernel).', link: 'https://github.com/wiiu-env/libkernel', lic: 'LGPL-3.0' },
      { name: 'jQuery 1.9.1', author: 'jQuery Foundation, Inc. and contributors', use: 'DOM and event helpers in the original eShop store page runtime (shop/ninja/store/js/minified/boot.js).', link: 'https://jquery.com/', lic: 'MIT' },
      { name: 'Backbone.js 1.0.0', author: 'Jeremy Ashkenas, DocumentCloud Inc.', use: 'Model, view and history routing of the original eShop store page runtime (bundled in boot.js).', link: 'https://backbonejs.org/', lic: 'MIT' },
      { name: 'Underscore.js 1.5.1', author: 'Jeremy Ashkenas, DocumentCloud Inc.', use: 'Utility helpers of the original eShop store page runtime (bundled in boot.js).', link: 'https://underscorejs.org/', lic: 'MIT' }
    ]);
    h += group('credits_assets', [
      { name: 'Wii U eShop artwork, icons, banners, screenshots, sound effects and music', author: 'Nintendo', use: 'Archived interface and store artwork for preservation, plus the applet sounds. Images are loaded from Nintendo public image servers or downloaded per console; they are not included in this repository.', link: 'https://www.nintendo.com/', lic: '© Nintendo. Trademarks and copyrighted works of Nintendo; non-commercial preservation use.' },
      { name: 'Archived eShop trailers (videos)', author: 'Nintendo (archived by the Internet Archive)', use: 'Trailer videos streamed from archive captures; poster thumbnails in shop/ninja/store/archive-thumbs/.', link: 'https://archive.org/', lic: '© Nintendo; archived by the Internet Archive' },
      { name: 'Payment card brand logos (Visa, MasterCard, American Express, Discover, JCB)', author: 'The respective card networks', use: 'Card type icons on the Add Funds screens (shop/ninja/img/geisha/cc_*.png).', link: 'https://commons.wikimedia.org/', lic: 'Trademarks of their owners; sourced from Wikimedia Commons' },
      { name: 'Mii pictures', author: "Nintendo / the user's own Mii", use: 'Side-bar avatar from the console Mii; reviewer pictures sent to the reviews service by their authors.', link: 'https://www.nintendo.com/', lic: "© Nintendo; each user's own Mii data" }
    ]);
    h += group('credits_services', [
      { name: 'Nintendo eShop / NUS and Nintendo CDN', author: 'Nintendo', use: 'Title metadata, prices, screenshots, artwork and title downloads (NUS) for Wii U titles.', link: 'https://www.nintendo.com/', lic: 'Nintendo services and content; no affiliation or endorsement' },
      { name: 'English Wikipedia (MediaWiki API)', author: 'Wikimedia Foundation and Wikipedia contributors', use: "Critics' reception text and review scores, built by tools/build_reviews_wiki.py into reviews.json.", link: 'https://www.wikipedia.org/', lic: 'CC BY-SA 4.0 (https://creativecommons.org/licenses/by-sa/4.0/)' },
      { name: 'floatrates.com', author: 'floatrates.com', use: 'Daily foreign exchange rates (base USD) for the currency setting; fetched by the plugin at /__plugin__/fx.', link: 'https://www.floatrates.com/', lic: 'Free public data; see the site terms' },
      { name: 'ExchangeRate-API (open.er-api.com)', author: 'ExchangeRate-API', use: 'Exchange-rate source for the browser (PC preview) when the plugin /fx endpoint is not available.', link: 'https://www.exchangerate-api.com/', lic: 'Free open access endpoint; see the site terms' },
      { name: 'Internet Archive (Wayback Machine)', author: 'Internet Archive', use: 'Archive of the original eShop pages and captured trailer videos.', link: 'https://archive.org/', lic: 'See archive.org terms' },
      { name: 'Cloudflare Workers', author: 'Cloudflare, Inc.', use: 'Relay for the reviews service and for archived video streams (workers/).', link: 'https://workers.cloudflare.com/', lic: 'Cloudflare terms of service' },
      { name: 'Surge (surge.sh)', author: 'Surge', use: 'Static hosting of the public web store and global content.', link: 'https://surge.sh/', lic: 'Surge terms of service' }
    ]);
    h += '<div class="panel credits"><b>The Wii U eShop</b> &middot; ' + esc(T('license_line')) + '<br>' +
      '<span class="credits-note">' + esc(T('credits_note')) + '</span></div>';
    return h;
  }
  views.settings.__credits = true;

  // News the user has not seen yet: the News button shows the glowing dot of the original
  // top bar until the list is opened; the "new" tag stays on those items while it is shown.
  function newsKey(n) { return String(n.title || '') + '|' + String(n.date || ''); }
  function newsUnread() {
    var read = load('news_read', {}), n = data.news || [], c = 0;
    for (var i = 0; i < n.length; i++) if (n[i] && !read[newsKey(n[i])]) c++;
    return c;
  }
  function newsBadge() {
    var b = $('news-dot');
    if (b) b.style.display = newsUnread() ? 'block' : 'none';
  }
  views.news = function () {
    var n = data.news || [], h = crumb(T('news'));
    if (!n.length) return h + '<div class="empty">' + esc(T('no_news')) + '</div>';
    var read = load('news_read', {}), now = {};
    for (var i = 0; i < n.length; i++) {
      var k = newsKey(n[i]);
      now[k] = 1;
      h += link('ncard' + (read[k] ? ' nread' : ''), 'newsopen', String(i),
        (read[k] ? '' : '<span class="ntag">' + esc(T('new_tag')) + '</span>') + '<span class="ntitle">' + esc(loc(n[i], 'title')) + '</span>');
    }
    save('news_read', now); // only the current ones, so the list does not grow forever
    return h;
  };

  views.code = function () {
    return crumb(T('code_title')) +
      '<div class="panel">' + esc(T('code_text')) + '</div>' +
      '<div class="panel">' + esc(T('code_nus')) + '</div>' +
      '<div class="field-wrap"><input class="field f" id="code-in" data-act="input" maxlength="20" placeholder="' + esc(T('code_ph')) + '" autocomplete="off"></div>' +
      '<div style="width:300px;margin:0 auto">' + link('btn-blue', 'redeem', null, esc(T('ok'))) + '</div>';
  };

  views.search = function (q) {
    // The results use the original eShop shelf row layout, so they need the same shelf container
    // as the catalogue lists (row width, column widths and float containment).
    return crumb(T('search')) +
      '<div class="field-wrap"><input class="field f" id="search-in" data-act="input" placeholder="' + esc(T('search_ph')) + '" value="' + esc(q || '') + '" autocomplete="off"></div>' +
      '<div id="search-shelf" class="store-page store-shelf store-search"><div id="results">' + searchResults(q || '') + '</div></div>';
  };

  function searchResults(q) {
    q = String(q).replace(/^\s+|\s+$/g, '');
    var h = '<ul class="shelf-list-item list-item store-result-list">';
    if (!q) {
      var top = sortList(listItems('top'), 'dl');
      if (!top.length) return '<div class="empty">' + esc(T('loading')) + '</div>';
      h += '<li class="store-result-head"><div class="tsec">' + esc(listTitle('top')) + '</div></li>';
      for (var j = 0; j < top.length && j < 20; j++) h += eRow(top[j], j + 1);
      if (top.length > 20) h += '<li class="store-result-foot"><div class="see-all">' + link('btn-white small', 'list', 'top', esc(T('view_all'))) + '</div></li>';
      return h + '</ul>';
    }
    var l = searchTitles(q);
    if (!l.length) return '<div class="empty">' + esc(T('no_results')) + '</div>';
    h += '<li class="store-result-head"><div class="lhead-n">' + esc(T('items_n', l.length)) + '</div></li>';
    for (var i = 0; i < l.length && i < 20; i++) h += eRow(l[i]);
    if (l.length > 20) h += '<li class="store-result-foot"><div class="see-all">' + link('btn-white small', 'list', 'q:' + q, esc(T('seeall', l.length))) + '</div></li>';
    return h + '</ul>';
  }

  // ------------------------------------------------------------------ routing (URL hash = native back works)
  function parseHash() {
    var h = (location.hash || '').replace(/^#/, '');
    if (!h) return { view: 'home' };
    var i = h.indexOf('/');
    if (i < 0) return { view: h };
    var arg = h.substr(i + 1);
    try { arg = decodeURIComponent(arg); } catch (e) {}
    return { view: h.substr(0, i), arg: arg };
  }
  function hashOf(v, a) { return '#' + v + (a != null && a !== '' ? '/' + encodeURIComponent(a) : ''); }
  function curKey() { return location.hash || '#home'; }
  var NAV_HISTORY = ['#home'], NAV_INDEX = 0, initialHash = curKey();
  if (initialHash !== '#home') { NAV_HISTORY.push(initialHash); NAV_INDEX = 1; }

  function rememberNavigation(h, replace) {
    if (replace) {
      NAV_HISTORY[NAV_INDEX] = h;
      if (NAV_INDEX > 0 && NAV_HISTORY[NAV_INDEX - 1] === h) {
        NAV_HISTORY.splice(NAV_INDEX, 1);
        NAV_INDEX--;
      }
      return;
    }
    if (NAV_HISTORY[NAV_INDEX] === h) return;
    NAV_HISTORY.length = NAV_INDEX + 1;
    NAV_HISTORY.push(h);
    NAV_INDEX++;
  }
  function replaceCurrentHash(h) {
    rememberNavigation(h, true);
    if (location.hash === h) route(); else location.replace(h);
  }
  function replaceCurrent(view, arg) { replaceCurrentHash(hashOf(view, arg)); }
  function syncNavigation() {
    var h = curKey(), i;
    if (NAV_HISTORY[NAV_INDEX] === h) return;
    for (i = NAV_INDEX - 1; i >= 0; i--) if (NAV_HISTORY[i] === h) { NAV_INDEX = i; return; }
    for (i = NAV_INDEX + 1; i < NAV_HISTORY.length; i++) if (NAV_HISTORY[i] === h) { NAV_INDEX = i; return; }
    NAV_HISTORY.length = NAV_INDEX + 1;
    NAV_HISTORY.push(h);
    NAV_INDEX++;
  }

  function go(view, arg) {
    scrollPos[curKey()] = window.pageYOffset;
    // The "return to purchase" link of the Add Funds pages only applies while adding funds.
    if (view !== 'funds' && view !== 'code' && view !== 'ccamt' && view !== 'ccpay' && view !== 'ccform' && view !== 'ccok' && view !== 'cards') FUNDS_RETURN = null;
    var h = hashOf(view, arg);
    if (location.hash === h) route(); else { rememberNavigation(h, false); location.hash = h; }
  }
  var lastShotHash = null, shotBArmed = false;
  function route() {
    if (dialogOpen) closeDialog();
    var r = parseHash();
    // Leaving the video page stops a running native or inline video (the player never outlives its page).
    if (LAST_VIEW === 'archive-video' && r.view !== 'archive-video') stopArchivePlayback();
    LAST_VIEW = r.view;
    // B (native back) in the screenshot viewer: the first press only shows the buttons, the second closes it
    // (only once: after B has shown them, the next B always closes, even if they hid again)
    if (lastShotHash && r.view !== 'shot' && !shotBArmed && $('viewer') && $('viewer').className === 'vw-hide') {
      var sh = lastShotHash;
      lastShotHash = null;
      shotBArmed = true;
      location.hash = sh.replace(/^#/, '');
      return;
    }
    if (r.view !== 'shot') shotBArmed = false;
    lastShotHash = r.view === 'shot' ? location.hash : null;
    render(r.view, r.arg);
    var y = scrollPos[curKey()];
    if (y) window.scrollTo(0, y);
  }
  window.onhashchange = function () { syncNavigation(); route(); };

  function back() {
    if (dialogOpen) { closeDialog(); return; }
    if (parseHash().view === 'home') { closeApp(); return; } // like the original: no confirmation (and no button shortcut)
    sound('back');
    if (NAV_INDEX > 0) {
      var target = NAV_HISTORY[NAV_INDEX - 1];
      NAV_INDEX--;
      NAV_HISTORY.length = NAV_INDEX + 1;
      replaceCurrentHash(target);
    } else replaceCurrent('home');
  }

  // Static labels of the side menu and the top bar.
  function applyLang() {
    var set = { 'lbl-home': esc(T('home')), 'lbl-mymenu': esc(T('mymenu')), 'lbl-balance': esc(T('balance')), 'lbl-search': esc(T('search')),
      'top-code': T('code'), 'top-charts': esc(T('all_titles')), 'top-news': esc(T('news')), 'top-search': esc(T('search')),
      'boot-txt': esc(T('loading')) };
    for (var k in set) { var el = $(k); if (el) el.innerHTML = set[k]; }
    try { document.documentElement.lang = LANGS[LANG].id; } catch (e) {}
  }

  // The side button of the section being shown stays highlighted (orange label and icon).
  var SIDE_OF = {     home: 'side-home', mymenu: 'side-mymenu', downloads: 'side-mymenu', queue: 'side-mymenu', dlp: 'side-mymenu',
    activity: 'side-mymenu', settings: 'side-mymenu', cards: 'side-mymenu', game: 'side-mymenu', dl: 'side-mymenu', dlc: 'side-mymenu',
    funds: 'side-balance', ccamt: 'side-balance', ccpay: 'side-balance', ccform: 'side-balance', ccok: 'side-balance', search: 'side-search' };
  function sideCur(view, arg) {
    var cur = SIDE_OF[view] || (view === 'list' && String(arg || '').indexOf('wish') === 0 ? 'side-mymenu' : '');
    var ids = ['side-home', 'side-mymenu', 'side-balance', 'side-search'];
    for (var i = 0; i < ids.length; i++) { var el = $(ids[i]); if (el) { if (ids[i] === cur) addClass(el, 'cur'); else delClass(el, 'cur'); } }
  }
  function render(view, arg) {
    if (GMAINTENANCE && !BANNED && !isMaintenanceOwner()) {
      document.body.className = (PC_WEB ? 'pc-web ' : '') + 'maintenance-page';
      $('side').style.display = 'none';
      $('topbar').style.display = 'none';
      $('main').innerHTML = maintenancePage();
      hideBoot();
      return;
    }
    if ((view === 'archive' || view === 'archive-category' || view === 'archive-filter' || view === 'archive-video') && !ARCHIVE_DATA) {
      $('side').style.display = '';
      $('topbar').style.display = '';
      document.body.className = (PC_WEB ? 'pc-web ' : '') + 'no-top v-archive';
      applyDarkMode();
      sideCur(view, arg);
      $('main').innerHTML = crumb(T('archived_videos')) + '<div class="empty">' + esc(T(ARCHIVE_ERROR ? 'archive_unavailable' : 'loading')) + '</div>' +
        (ARCHIVE_ERROR ? '<div class="tsec-btn">' + link('btn-white small', 'archive-retry', null, esc(T('archive_retry'))) + '</div>' : '');
      $('side-back').className = 'side-item side-bottom light f';
      $('back-ico').className = 'side-ico ico-back';
      $('back-label').innerHTML = esc(T('back'));
      hideBoot();
      if (!ARCHIVE_ERROR) loadArchiveData();
      bindInputs();
      artScan();
      return;
    }
    $('side').style.display = '';
    $('topbar').style.display = '';
    if (!views[view]) view = 'home';
    document.body.className = (PC_WEB ? 'pc-web ' : '') + (view === 'home' ? '' : (view === 'shot' ? 'no-top viewing' : 'no-top v-' + view));
    applyDarkMode();
    sideCur(view, arg);
    newsBadge();
    $('main').innerHTML = views[view](arg);
    paintDm();
    paintDlStrip();
    lazyReset();
    lazyScan();
    bootReadyCheck();
    artScan();
    if (view === 'archive-video') {
      var apl = $('archive-player'), ahq = $('archive-hq'), alq = $('archive-lq');
      if (apl) {
        apl.onplaying = function () { archivePlaybackStarted(); };
        apl.onwaiting = function () { archivePlaybackBuffering(); };
        apl.onstalled = function () { archivePlaybackBuffering(); };
        apl.onerror = function () { if (ARCHIVE_PLAYER_EL === apl) archiveVideoFailed(); };
        apl.onended = function () {
          archiveClearTimer();
          ARCHIVE_PLAYING = false;
          ARCHIVE_STATE = 'ended';
          ARCHIVE_PLAYER_VID = null;
          ARCHIVE_PLAYER_EL = null;
          archivePlayerStatus(T('archive_ended'));
        };
      }
      var hide = [ahq, alq];
      for (var hi = 0; hi < hide.length; hi++) {
        if (!hide[hi]) continue;
        hide[hi].addEventListener('wiiu_videoplayer_end', archiveVideoEnd, true);
        hide[hi].addEventListener('ended', archiveVideoEnd, false);
        hide[hi].addEventListener('error', archiveOnError, true);
        hide[hi].addEventListener('playing', archiveOnPlaying, false);
        hide[hi].addEventListener('timeupdate', archiveOnPlaying, false);
        hide[hi].addEventListener('waiting', archiveOnWaiting, false);
        hide[hi].addEventListener('stalled', archiveOnWaiting, false);
      }
    }
    var home = view === 'home';
    $('side-back').className = 'side-item side-bottom' + (home ? '' : ' light') + ' f';
    $('back-ico').className = 'side-ico ' + (home ? 'ico-close' : 'ico-back');
    $('back-label').innerHTML = esc(T(home ? 'close' : 'back'));
    bgmFor(view);
    window.scrollTo(0, 0);
    if (view === 'shot') {
      if (shotKeepHidden) { var vw = $('viewer'); if (vw) vw.className = 'vw-hide'; }
      else shotWake();
    }
    shotKeepHidden = false;
    if (view === 'title' || view === 'shot') probeShots(view, arg);
    bindInputs();
    var first = (view === 'archive-video' && $('archive-play-button')) || firstContentFocusable() || $('side-home');
    try { first.focus(); } catch (e) {}
    // the browser scrolls a focused button into view; new pages start at the top
    if (!scrollPos[curKey()]) window.scrollTo(0, 0);
  }

  function maintenancePage() {
    var until = GMAINTENANCE_UNTIL ? new Date(GMAINTENANCE_UNTIL * 1000).toLocaleString('en-US') : '';
    return '<div class="maintenance-stripe"></div><section class="maintenance-content">' +
      '<h1>The store is currently on maintenance</h1>' +
      '<img class="maintenance-banner" src="img/maintenance-banner.png" alt="The Wii U eShop">' +
      (until ? '<p>Please check again at</p><strong class="maintenance-time">' + esc(until) + '</strong>' : '') +
      '</section><div class="maintenance-stripe"></div>';
  }

  function isMaintenanceOwner() {
    // The Wii U owner is identified by /ping. The same owner may preview locally
    // through the dedicated portal while maintenance is enabled.
    if (PLUG && typeof PLUG.user === 'string' && PLUG.user.toLowerCase() === 'bob bobbinson') return true;
    try {
      return /(?:^|[?&])preview=1(?:&|$)/.test(window.location.search || '') &&
        window.top !== window && /^(?:\/|\/index\.html|\/preview\.html)$/.test(window.top.location.pathname || '');
    } catch (e) { return false; }
  }

  function visible(el) { return el.offsetWidth > 0 && el.offsetHeight > 0; }
  function firstContentFocusable() {
    var all = $('main').getElementsByTagName('*');
    for (var i = 0; i < all.length; i++) if (hasClass(all[i], 'f') && visible(all[i])) return all[i];
    return null;
  }

  // ------------------------------------------------------------------ balance (simulated)
  // Add Funds like the original eShop (money01_01 / money03_01 / set04_01), but nothing is charged:
  // the balance only lives in this console's storage. A card number is never saved or sent
  // anywhere (only the type and the last 4 digits), and numbers that look like a real card
  // (they pass the Luhn check every real card number passes) are refused.
  var WALLET = load('wallet', null) || {};
  if (typeof WALLET.bal !== 'number') WALLET.bal = 0;
  if (!WALLET.hist) WALLET.hist = [];
  if (!WALLET.used) WALLET.used = [];
  if (WALLET.card === undefined) WALLET.card = null;
  var MAX_BAL = 10000000; // $100,000.00 USD, simulated balance ceiling
  WALLET.bal = Math.max(0, Math.min(MAX_BAL, Math.round(WALLET.bal)));
  var CURRENCIES = [
    { code: 'USD', name: 'US Dollar', prefix: '$', decimals: 2 },
    { code: 'MXN', name: 'Mexican Peso', prefix: 'MX$ ', decimals: 2 },
    { code: 'COP', name: 'Colombian Peso', prefix: 'COP $ ', decimals: 2 },
    { code: 'EUR', name: 'Euro', prefix: '', suffix: ' €', decimals: 2 },
    { code: 'GBP', name: 'British Pound', prefix: '£', decimals: 2 },
    { code: 'CAD', name: 'Canadian Dollar', prefix: 'CA$ ', decimals: 2 },
    { code: 'BRL', name: 'Brazilian Real', prefix: 'R$ ', decimals: 2 },
    { code: 'JPY', name: 'Japanese Yen', prefix: '¥', decimals: 0 },
    { code: 'CNY', name: 'Chinese Yuan', prefix: 'CN¥ ', decimals: 2 },
    { code: 'KRW', name: 'South Korean Won', prefix: '₩', decimals: 0 },
    { code: 'INR', name: 'Indian Rupee', prefix: '₹', decimals: 2 },
    { code: 'AUD', name: 'Australian Dollar', prefix: 'A$ ', decimals: 2 },
    { code: 'CHF', name: 'Swiss Franc', prefix: 'CHF ', decimals: 2 },
    { code: 'RUB', name: 'Russian Ruble', prefix: '₽', decimals: 2 },
    { code: 'CLP', name: 'Chilean Peso', prefix: 'CLP$ ', decimals: 0 },
    { code: 'ARS', name: 'Argentine Peso', prefix: 'AR$ ', decimals: 2 },
    { code: 'PEN', name: 'Peruvian Sol', prefix: 'S/ ', decimals: 2 },
    { code: 'CRC', name: 'Costa Rican Colon', prefix: '₡', decimals: 2 },
    { code: 'SEK', name: 'Swedish Krona', prefix: '', suffix: ' kr', decimals: 2 },
    { code: 'NOK', name: 'Norwegian Krone', prefix: '', suffix: ' kr', decimals: 2 },
    { code: 'DKK', name: 'Danish Krone', prefix: '', suffix: ' kr', decimals: 2 },
    { code: 'PLN', name: 'Polish Zloty', prefix: '', suffix: ' zł', decimals: 2 },
    { code: 'TRY', name: 'Turkish Lira', prefix: '₺', decimals: 2 },
    { code: 'NZD', name: 'New Zealand Dollar', prefix: 'NZ$ ', decimals: 2 },
    { code: 'HKD', name: 'Hong Kong Dollar', prefix: 'HK$ ', decimals: 2 },
    { code: 'SGD', name: 'Singapore Dollar', prefix: 'S$ ', decimals: 2 },
    { code: 'TWD', name: 'New Taiwan Dollar', prefix: 'NT$ ', decimals: 2 },
    { code: 'IDR', name: 'Indonesian Rupiah', prefix: 'Rp ', decimals: 0 },
    { code: 'PHP', name: 'Philippine Peso', prefix: '₱', decimals: 2 },
    { code: 'THB', name: 'Thai Baht', prefix: '฿', decimals: 2 },
    { code: 'VND', name: 'Vietnamese Dong', prefix: '', suffix: ' ₫', decimals: 0 },
    { code: 'ZAR', name: 'South African Rand', prefix: 'R ', decimals: 2 },
    { code: 'AED', name: 'UAE Dirham', prefix: 'AED ', decimals: 2 },
    { code: 'SAR', name: 'Saudi Riyal', prefix: 'SAR ', decimals: 2 },
    { code: 'ILS', name: 'Israeli New Shekel', prefix: '₪', decimals: 2 },
    { code: 'CZK', name: 'Czech Koruna', prefix: '', suffix: ' Kč', decimals: 2 },
    { code: 'HUF', name: 'Hungarian Forint', prefix: '', suffix: ' Ft', decimals: 0 },
    { code: 'MYR', name: 'Malaysian Ringgit', prefix: 'RM ', decimals: 2 }
  ];
  // Regional separators and compact-number forms follow Unicode CLDR conventions.
  // Keep this table local because the Wii U browser cannot rely on Intl.NumberFormat.
  var NUMBER_FORMATS = {
    en: { group: ',', decimal: '.', primary: 3, secondary: 3, units: [[1e3,1e3,'K'],[1e6,1e6,'M'],[1e9,1e9,'B'],[1e12,1e12,'T']] },
    enGB: { group: ',', decimal: '.', primary: 3, secondary: 3, units: [[1e3,1e3,'k'],[1e6,1e6,'m'],[1e9,1e9,'bn'],[1e12,1e12,'tn']] },
    esMX: { group: ',', decimal: '.', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0k'],[1e6,1e6,'\u00a0M'],[1e9,1e6,'\u00a0M'],[1e10,1e9,'\u00a0mil\u00a0M'],[1e12,1e12,'\u00a0B']] },
    esLat: { group: '.', decimal: ',', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0K'],[1e6,1e6,'\u00a0M'],[1e9,1e6,'\u00a0M'],[1e10,1e9,'\u00a0mil\u00a0M'],[1e12,1e12,'\u00a0B']] },
    esPE: { group: ',', decimal: '.', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0K'],[1e6,1e6,'\u00a0M'],[1e9,1e6,'\u00a0M'],[1e10,1e9,'\u00a0mil\u00a0M'],[1e12,1e12,'\u00a0B']] },
    esCR: { group: '\u00a0', decimal: ',', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0K'],[1e6,1e6,'\u00a0M'],[1e9,1e6,'\u00a0M'],[1e10,1e9,'\u00a0mil\u00a0M'],[1e12,1e12,'\u00a0B']] },
    de: { group: '.', decimal: ',', primary: 3, secondary: 3, units: [[1e6,1e6,'\u00a0Mio.'],[1e9,1e9,'\u00a0Mrd.'],[1e12,1e12,'\u00a0Bio.']] },
    deCH: { group: "'", decimal: '.', primary: 3, secondary: 3, units: [[1e6,1e6,'\u00a0Mio.'],[1e9,1e9,'\u00a0Mrd.'],[1e12,1e12,'\u00a0Bio.']] },
    ptBR: { group: '.', decimal: ',', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0mil'],[1e6,1e6,'\u00a0mi'],[1e9,1e9,'\u00a0bi'],[1e12,1e12,'\u00a0tri']] },
    ja: { group: ',', decimal: '.', primary: 3, secondary: 3, units: [[1e4,1e4,'万'],[1e8,1e8,'億'],[1e12,1e12,'兆']] },
    zh: { group: ',', decimal: '.', primary: 3, secondary: 3, units: [[1e4,1e4,'万'],[1e8,1e8,'亿'],[1e12,1e12,'万亿']] },
    zhHant: { group: ',', decimal: '.', primary: 3, secondary: 3, units: [[1e4,1e4,'萬'],[1e8,1e8,'億'],[1e12,1e12,'兆']] },
    ko: { group: ',', decimal: '.', primary: 3, secondary: 3, units: [[1e3,1e3,'천'],[1e4,1e4,'만'],[1e8,1e8,'억'],[1e12,1e12,'조']] },
    hi: { group: ',', decimal: '.', primary: 3, secondary: 2, units: [[1e3,1e3,'\u00a0हज़ार'],[1e5,1e5,'\u00a0लाख'],[1e7,1e7,'\u00a0करोड़'],[1e9,1e9,'\u00a0अरब'],[1e11,1e11,'\u00a0खरब']] },
    ru: { group: '\u00a0', decimal: ',', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0тыс.'],[1e6,1e6,'\u00a0млн'],[1e9,1e9,'\u00a0млрд'],[1e12,1e12,'\u00a0трлн']] },
    sv: { group: '\u00a0', decimal: ',', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0tn'],[1e6,1e6,'\u00a0mn'],[1e9,1e9,'\u00a0md'],[1e12,1e12,'\u00a0bn']] },
    nb: { group: '\u00a0', decimal: ',', primary: 3, secondary: 3, units: [[1e3,1e3,'k'],[1e6,1e6,'\u00a0mill.'],[1e9,1e9,'\u00a0mrd.'],[1e12,1e12,'\u00a0bill.']] },
    da: { group: '.', decimal: ',', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0t'],[1e6,1e6,'\u00a0mio.'],[1e9,1e9,'\u00a0mia.'],[1e12,1e12,'\u00a0bio.']] },
    pl: { group: '\u00a0', decimal: ',', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0tys.'],[1e6,1e6,'\u00a0mln'],[1e9,1e9,'\u00a0mld'],[1e12,1e12,'\u00a0bln']] },
    tr: { group: '.', decimal: ',', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0B'],[1e6,1e6,'\u00a0Mn'],[1e9,1e9,'\u00a0Mr'],[1e12,1e12,'\u00a0Tn']] },
    id: { group: '.', decimal: ',', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0rb'],[1e6,1e6,'\u00a0jt'],[1e9,1e9,'\u00a0M'],[1e12,1e12,'\u00a0T']] },
    vi: { group: '.', decimal: ',', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0N'],[1e6,1e6,'\u00a0Tr'],[1e9,1e9,'\u00a0T'],[1e12,1e12,'\u00a0NT']] },
    ar: { group: ',', decimal: '.', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0ألف'],[1e6,1e6,'\u00a0مليون'],[1e9,1e9,'\u00a0مليار'],[1e12,1e12,'\u00a0ترليون']] },
    he: { group: ',', decimal: '.', primary: 3, secondary: 3, units: [[1e3,1e3,'K'],[1e6,1e6,'M'],[1e9,1e9,'B'],[1e12,1e12,'T']] },
    cs: { group: '\u00a0', decimal: ',', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0tis.'],[1e6,1e6,'\u00a0mil.'],[1e9,1e9,'\u00a0mld.'],[1e12,1e12,'\u00a0bil.']] },
    hu: { group: '\u00a0', decimal: ',', primary: 3, secondary: 3, units: [[1e3,1e3,'\u00a0E'],[1e6,1e6,'\u00a0M'],[1e9,1e9,'\u00a0Mrd'],[1e12,1e12,'\u00a0B']] },
    ms: { group: ',', decimal: '.', primary: 3, secondary: 3, units: [[1e3,1e3,'K'],[1e6,1e6,'J'],[1e9,1e9,'B'],[1e12,1e12,'T']] },
    enZA: { group: '\u00a0', decimal: ',', primary: 3, secondary: 3, units: [[1e3,1e3,'K'],[1e6,1e6,'M'],[1e9,1e9,'B'],[1e12,1e12,'T']] }
  };
  var CURRENCY_NUMBER_FORMAT = {
    USD:'en', MXN:'esMX', COP:'esLat', EUR:'de', GBP:'enGB', CAD:'en', BRL:'ptBR', JPY:'ja',
    CNY:'zh', KRW:'ko', INR:'hi', AUD:'en', CHF:'deCH', RUB:'ru', CLP:'esLat', ARS:'esLat',
    PEN:'esPE', CRC:'esCR', SEK:'sv', NOK:'nb', DKK:'da', PLN:'pl', TRY:'tr', NZD:'en',
    HKD:'en', SGD:'en', TWD:'zhHant', IDR:'id', PHP:'en', THB:'en', VND:'vi', ZAR:'enZA',
    AED:'ar', SAR:'ar', ILS:'he', CZK:'cs', HUF:'hu', MYR:'ms'
  };
  var CURRENCY = load('currency', 'USD');
  if (!CURRENCIES.some(function (c) { return c.code === CURRENCY; })) CURRENCY = 'USD';
  // Exchange rates: /__plugin__/fx (plugin fetch of floatrates.com daily USD rates) on the
  // console, https://open.er-api.com/v6/latest/USD directly on a PC. Cached for 12 hours in
  // localStorage ("wiiueshop.fx") and kept in FX_CACHE. Amounts stay in USD cents everywhere;
  // only the display converts, so switching currency never changes a price or the balance.
  var FX_CACHE = null, FX_LOADING = false, FX_FAILED = false, FX_RETRY_AT = 0;
  var FX_TTL = 12 * 3600000;
  function parseFxJson(j) {
    if (!j || typeof j !== 'object') return null;
    if (j.rates && typeof j.rates === 'object' && Number(j.rates.GBP) > 0) { // open.er-api / store server shape
      return { rates: j.rates, updated: String(j.time_last_update_utc || j.updated || '') };
    }
    var rates = { USD: 1 }, updated = '';
    for (var k in j) if (j.hasOwnProperty(k)) {
      var e = j[k]; // floatrates: { code:"GBP", rate:"0.78", date:"Mon, 28 Dec 2026 ..." }
      if (e && typeof e === 'object' && e.code && e.rate) {
        var r = Number(e.rate);
        if (r > 0 && isFinite(r)) { rates[String(e.code).toUpperCase()] = r; if (!updated && e.date) updated = String(e.date); }
      }
    }
    return Number(rates.GBP) > 0 ? { rates: rates, updated: updated } : null;
  }
  function fxStore(d) {
    if (!d || !d.rates || !(Number(d.rates.GBP) > 0)) return false;
    var upd = d.updated || '';
    if (upd.indexOf(',') > 0) upd = upd.split(/\s+/).slice(0, 4).join(' ').replace(',', '');
    FX_CACHE = { rates: d.rates, updated: upd };
    FX_FAILED = false;
    save('fx', { rates: d.rates, updated: upd, ts: new Date().getTime() });
    setBalance();
    return true;
  }
  function loadFx(force) {
    var cached = load('fx', null), now = new Date().getTime();
    if (!FX_CACHE && cached && cached.rates) FX_CACHE = { rates: cached.rates, updated: cached.updated || '' };
    if (!force && cached && cached.rates && now - (cached.ts || 0) < FX_TTL) { setBalance(); return; }
    if (FX_LOADING) return;
    if (!force && now < FX_RETRY_AT) return;
    FX_LOADING = true; FX_FAILED = false; FX_RETRY_AT = now + 60000;
    function done(j) {
      FX_LOADING = false;
      if (fxStore(parseFxJson(j))) FX_RETRY_AT = 0; else FX_FAILED = true;
      var ph = parseHash();
      if (ph.view === 'settings' && !dialogOpen) route(); else showRates();
    }
    if (PLUG) {
      api('/fx', done, 14000);
    } else if (PC_WEB || !(window.wiiu || window.wiiuBrowser)) {
      var x = new XMLHttpRequest();
      try { x.open('GET', 'https://open.er-api.com/v6/latest/USD', true); } catch (e) { FX_LOADING = false; FX_FAILED = true; return; }
      x.onreadystatechange = function () {
        if (x.readyState !== 4) return;
        var j = null;
        if (x.status === 200) { try { j = JSON.parse(x.responseText); } catch (e) {} }
        done(j);
      };
      try { x.send(null); } catch (e) { FX_LOADING = false; FX_FAILED = true; }
    } else {
      // Console before the plugin answered: lookForPlugin() asks again once PLUG is known.
      FX_LOADING = false; FX_FAILED = true;
    }
  }
  var CC_PENDING = null, CC_BUSY = false;
  var CC_TYPES = [['visa', 'Visa'], ['mc', 'MasterCard'], ['amex', 'American Express'], ['disc', 'Discover'], ['jcb', 'JCB']];
  function currencyOption(code) {
    for (var i = 0; i < CURRENCIES.length; i++) if (CURRENCIES[i].code === code) return CURRENCIES[i];
    return CURRENCIES[0];
  }
  function currencyRate(code) {
    if (code === 'USD') return 1;
    var n = FX_CACHE && FX_CACHE.rates ? Number(FX_CACHE.rates[code]) : 0;
    return n > 0 && isFinite(n) ? n : 0;
  }
  function groupInteger(digits, fmt) {
    var parts = [], size = fmt.primary || 3, next = fmt.secondary || size;
    while (digits.length > size) {
      parts.unshift(digits.substr(digits.length - size));
      digits = digits.substr(0, digits.length - size);
      size = next;
    }
    parts.unshift(digits);
    return parts.join(fmt.group);
  }
  function formatCurrency(cents, code) {
    var opt = currencyOption(code || CURRENCY), rate = currencyRate(opt.code);
    var fmt = NUMBER_FORMATS[CURRENCY_NUMBER_FORMAT[opt.code]] || NUMBER_FORMATS.en;
    if (!rate) return null;
    cents = Number(cents);
    if (!isFinite(cents)) return null;
    var value = Math.abs(cents / 100 * rate), digits = opt.decimals, unit = '', scale = 1, units = fmt.units || [];
    if (!isFinite(value) || value >= 1e21) return null;
    for (var ui = 0; ui < units.length; ui++) if (value >= units[ui][0]) {
      scale = units[ui][1]; unit = units[ui][2];
    }
    if (unit) {
      value /= scale;
      digits = value >= 100 ? 0 : (value >= 10 ? 1 : 2);
    }
    var fixed = value.toFixed(digits).split('.');
    if (unit) {
      if (fixed.length > 1) {
        fixed[1] = fixed[1].replace(/0+$/, '');
        if (!fixed[1]) fixed.pop();
      }
    } else fixed[0] = groupInteger(fixed[0], fmt);
    var number = fixed[0] + (fixed[1] ? fmt.decimal + fixed[1] : '') + unit;
    var prefix = opt.prefix || '';
    if (unit) prefix = prefix.replace(/\s+$/, '');
    return (cents < 0 ? '-' : '') + prefix + number + (opt.suffix || '');
  }
  function money(c) { return formatCurrency(c, CURRENCY) || formatCurrency(c, 'USD'); }
  function ccName(t) { for (var i = 0; i < CC_TYPES.length; i++) if (CC_TYPES[i][0] === t) return CC_TYPES[i][1]; return t; }
  function ccLabel(c) { return c ? ccName(c.type) + ' ****' + c.last4 : ''; }
  function setBalance() {
    data.balance = money(WALLET.bal);
    var b = $('balance'); if (b) b.innerHTML = esc(data.balance);
  }
  function saveWallet() { save('wallet', WALLET); setBalance(); }
  function luhn(num) {
    var sum = 0, dbl = false;
    for (var i = num.length - 1; i >= 0; i--) {
      var d = num.charCodeAt(i) - 48;
      if (dbl) { d *= 2; if (d > 9) d -= 9; }
      sum += d; dbl = !dbl;
    }
    return sum % 10 === 0;
  }
  function addFunds(amt, how, label) {
    WALLET.bal += amt;
    WALLET.hist.unshift({ t: new Date().getTime(), amt: amt, how: how, label: label || '' });
    if (WALLET.hist.length > 50) WALLET.hist.length = 50;
    saveWallet();
  }
  // Price in cents: catalog "price_cents", or the number in "price" ("$4.99", "4,99 EUR"). 0 = free.
  function priceCents(it) {
    if (!it) return 0;
    if (typeof it.price_cents === 'number') return Math.max(0, Math.round(it.price_cents));
    var m = String(it.price || '').replace(',', '.').match(/(\d+(\.\d{1,2})?)/);
    return m ? Math.round(parseFloat(m[1]) * 100) : 0;
  }
  function acquiredDialog(id) {
    sound('ok');
    dialog(T('acq_done', '<b>' + esc(byId[id].name) + '</b>'), [
      { label: T('dl_later'), fn: function () { back(); } },
      { label: T('dl_now'), primary: true, fn: function () { if (PC_WEB) pcDownload(id); else startDownload(id); } }]);
  }
  // Legacy store items (not NUS titles): the old in-store download confirmation.
  function legacyBuy(id) {
    var it = byId[id], p = priceCents(it);
    if (!it || isOwned(id)) return;
    if (WALLET.bal < p) {
      dialog(esc(T('buy_short', money(p), money(WALLET.bal))), [
        { label: T('cancel') }, { label: T('act_add'), primary: true, fn: function () { FUNDS_RETURN = id; sound('decide'); go('funds'); } }]);
      return;
    }
    dialog(T('buy_q', '<b>' + esc(it.name) + '</b>', esc(money(p))) + '<br>' + esc(T('bal_after_buy')) + ' ' + esc(money(WALLET.bal - p)), [
      { label: T('cancel') },
      { label: T('buy_btn'), primary: true, fn: function () {
        if (PAY_BUSY || isOwned(id)) return;
        PAY_BUSY = true;
        WALLET.bal -= p;
        WALLET.hist.unshift({ t: new Date().getTime(), amt: -p, how: 'buy', label: it.name });
        if (WALLET.hist.length > 50) WALLET.hist.length = 50;
        saveWallet();
        setBalance();
        acquire(id);
        report('buy:' + id + ':' + p);
        PAY_BUSY = false;
        setTimeout(function () { acquiredDialog(id); }, 50);
      } }]);
  }
  // The store's original simulated purchase: a confirmation dialog over the product
  // page, the simulated wallet, the fake payment card pages and the ownership list (ACQ).
  // Nothing is charged or acquired twice; an owned title only opens its page (download/retry).
  function buy(id) {
    var it = byId[id];
    if (!it) return;
    if (isOwned(id)) { go('title', id); return; }
    if (!it.download || it.download.dest !== 'nus') { legacyBuy(id); return; }
    var p = hasPrice(it) ? priceCents(it) : 0;
    if (p > 0 && WALLET.bal < p) {
      dialog(esc(T('buy_short', money(p), money(WALLET.bal))), [
        { label: T('cancel') }, { label: T('act_add'), primary: true, fn: function () { FUNDS_RETURN = id; sound('decide'); go('funds'); } }]);
      return;
    }
    var msg = p > 0
      ? T('buy_q', '<b>' + esc(it.name) + '</b>', esc(money(p))) + '<br>' + esc(T('bal_after_buy')) + ' ' + esc(money(WALLET.bal - p))
      : '<b>' + esc(it.name) + '</b><br>' + esc(T('price_na_note'));
    dialog(msg + '<br><span class="dlg-small">' + esc(T('pay_sim_note')) + '</span>', [
      { label: T('cancel') },
      { label: T(p > 0 ? 'buy_btn' : 'download'), primary: true, fn: function () { completePurchase(id); } }]);
  }

  // ------------------------------------------------------------------ Simulated purchase + Download Management
  // A purchase and a download are separate operations with separate, persistent states:
  //   purchase: PURCH[id] (recorded once, never refunded or reverted) + ACQ (owned list)
  //   download: DL[id] = { state, to, t, got, total, err, msg, code }
  //   install:  INST[id] (the plugin's installed title list)
  // The existing NUS -> Download Management handoff stays the only download path for NUS titles.
  var DM_OWN = {}, DM_GOING = {}, DM_TASKERR = {}, DM_POLLING = false, PAY_BUSY = false, FUNDS_RETURN = null;

  // ------------------------------------------------------------------ HOME button lock (Download Management handoff)
  // While the eShop adds a title to Download Management ("Adding to Download Management...",
  // DL[id].state === 'starting') the HOME button must not send the applet to the background:
  // the handoff job then stops and the title never arrives in Download Management. The plugin
  // locks the button for its handoff job too (src/nus/nus_job.cpp). This side locks it with the
  // click and releases it as soon as the handoff job has ended (done, error or cancelled), or
  // after HANDOFF_MAX_MS. At every other time (queued, downloading, installing, idle) HOME works.
  var HOME_LOCKED = null;     // last value passed to wiiuBrowser.lockHomeButtonMenu (null = not synced yet)
  var HANDOFF = null;         // { id, tid, t } while a title is being added to Download Management
  var HANDOFF_MAX_MS = 75000; // the plugin reports the NUS_SYSTEM timeout after 60 s; never hold longer
  function homeLock(on) {
    on = !!on;
    if (HOME_LOCKED === on) return;
    HOME_LOCKED = on;
    try { if (B && typeof B.lockHomeButtonMenu === 'function') B.lockHomeButtonMenu(on); } catch (e) {}
    report('home-lock:' + (on ? '1' : '0'));
  }
  // Releases HOME only when this id (or any id) owns the handoff lock; never touches an active one.
  function handoffRelease(id) {
    if (HANDOFF && id != null && HANDOFF.id !== id) return;
    var had = !!HANDOFF || HOME_LOCKED === true;
    HANDOFF = null;
    if (had) homeLock(false);
  }
  function handoffResolve(h, st) {
    if (HANDOFF !== h) return;
    var d = DL[h.id];
    if (!st) {
      // No terminal answer within HANDOFF_MAX_MS: leave "Adding…" and release HOME together.
      if (d && d.state === 'starting') { dmSetFail(h.id, 'sys-timeout', '', 0); return; }
      handoffRelease(h.id);
      paintDm(); dmRefreshViews();
      return;
    }
    var same = String(st.tid || '').toLowerCase() === h.tid;
    if (d && d.state === 'starting' && same) {
      if (st.state === 'done') {
        // The title is in Download Management now; /nus/task reports its real state next.
        d.state = 'queued'; d.err = ''; d.msg = ''; d.code = 0; d.t = d.t || new Date().getTime();
        dmSave();
      } else if (st.state === 'error' || st.state === 'cancelled') {
        dmSetFail(h.id, st.err || (st.state === 'cancelled' ? 'cancelled' : 'sys-refused'), st.msg || '', 0);
        return; // dmSetFail clears the handoff and releases HOME
      }
    }
    handoffRelease(h.id);
    paintDm(); dmRefreshViews();
  }
  function watchHandoff(h) {
    if (HANDOFF !== h) return;
    if (new Date().getTime() - h.t > HANDOFF_MAX_MS) { handoffResolve(h, null); return; }
    api('/nus/status', function (st) {
      if (HANDOFF !== h) return;
      if (new Date().getTime() - h.t > HANDOFF_MAX_MS) { handoffResolve(h, null); return; }
      if (!st) { setTimeout(function () { watchHandoff(h); }, 1000); return; } // plugin busy or missing: check again
      var same = String(st.tid || '').toLowerCase() === h.tid;
      if (st.system && nusActiveState(st)) { setTimeout(function () { watchHandoff(h); }, 600); return; }
      if (!same && DM_GOING[h.id]) { setTimeout(function () { watchHandoff(h); }, 300); return; } // request still on its way
      handoffResolve(h, st);
    }, 5000);
  }
  function handoffBegin(id, tid) {
    if (HANDOFF) return;
    HANDOFF = { id: id, tid: String(tid || '').toLowerCase(), t: new Date().getTime() };
    homeLock(true);
    watchHandoff(HANDOFF);
  }

  function hasPrice(it) { return !!(it && typeof it.price_cents === 'number' && it.price_cents > 0); }
  function priceLabel(it) {
    if (!it) return '';
    return hasPrice(it) ? money(priceCents(it)) : '';
  }
  function isOwned(id) { return !!(PURCH[id] || ACQ[id] || INST[id]); }
  function destChoice() { return load('dest', 'usb') === 'mlc' ? 'mlc' : 'usb'; }
  // Where the console can actually install: USB when a USB drive is connected, else system memory.
  function autoDest() {
    if (SPACE && !SPACE.fail) {
      if (typeof SPACE.usb === 'number' && SPACE.usb > 0) return 'usb';
      if (typeof SPACE.mlc === 'number' && SPACE.mlc > 0) return 'mlc';
    }
    return destChoice();
  }
  function destName(to) { return T(to === 'mlc' ? 'dest_mlc' : 'dest_usb'); }
  function dmSave() { save('dl', DL); }
  function dmStateOf(id) {
    if (INST[id]) return 'completed';
    return DL[id] ? (DL[id].state || '') : '';
  }
  function dmActive(id) {
    if (INST[id] || !DL[id]) return false;
    var s = DL[id].state;
    return s === 'starting' || s === 'queued' || s === 'downloading' || s === 'installing';
  }
  function dmActiveIds() {
    var out = [];
    for (var id in DL) if (DL.hasOwnProperty(id) && dmActive(id)) out.push(id);
    return out;
  }
  function dmHasStarting() {
    for (var id in DL) if (DL.hasOwnProperty(id) && DL[id] && DL[id].state === 'starting') return true;
    return false;
  }
  function dmPctV(d) {
    if (!d) return 0;
    if (d.total) return Math.max(0, Math.min(100, Math.floor((Number(d.got) || 0) * 100 / d.total)));
    return d.state === 'installing' || d.state === 'completed' ? 100 : 0;
  }
  function dmStateText(id) {
    var s = dmStateOf(id);
    if (s === 'completed') return T('installed');
    if (s === 'starting') return T('nus_sys_sending');
    if (s === 'queued') return T('dl_queued');
    if (s === 'downloading') return T('dl_downloading');
    if (s === 'installing') return T('nus_installing');
    if (s === 'failed') return T('dl_failed');
    return T('dl_not_started');
  }
  function dmErrText(id) {
    var d = DL[id];
    if (!d) return '';
    var t;
    if (d.err === 'sys-gone') t = T('dl_task_gone');
    else if (d.err === 'no-plugin') t = T('no_plugin');
    else if (d.err === 'sys-busy') t = T('wup_busy');
    else if (!d.err || d.err === 'dm-fail') t = T('dl_failed');
    else t = nusErrText(d.err);
    if (d.code) t += ' (' + T('dl_failed_reason', String(d.code)) + ')';
    if (d.msg) t += ' - ' + d.msg;
    return t;
  }
  function dmKey(id) {
    var d = DL[id];
    if (!d && !INST[id]) return '';
    return dmStateOf(id) + '|' + dmPctV(d) + '|' + ((d && d.to) || '') + '|' + ((d && d.err) || '') + '|' + ((d && d.code) || 0) + '|' + ((d && d.msg) || '') + '|' + ((d && d.got) || 0) + '|' + ((d && d.total) || 0);
  }
  function dmBoxHtml(id, noAct) {
    var d = DL[id], s = dmStateOf(id);
    if (!d && !s) return '';
    var pct = dmPctV(d), failed = s === 'failed', ind = s === 'starting' || s === 'queued';
    var h = '<div class="store-dm-head"><span class="store-dm-state">' + esc(dmStateText(id)) +
      '</span><span class="store-dm-pct">' + (s === 'downloading' || s === 'installing' || s === 'completed' ? pct + '%' : '') + '</span></div>' +
      '<div class="bar"><div class="bar-fill' + (ind ? ' ind' : '') + '" style="width:' + (ind ? 100 : pct) + '%"></div></div>';
    if (s === 'downloading' && d.total) h += '<div class="store-dm-to">' + esc(mb(d.got || 0) + ' ' + T('of') + ' ' + mb(d.total) + ' (' + pct + '%)') + '</div>';
    if (failed) h += '<div class="store-dm-err">' + esc(dmErrText(id)) + '</div>';
    else if (s !== 'completed' && d && d.to) h += '<div class="store-dm-to">' + esc(T('dest_label')) + ': ' + esc(destName(d.to)) + '</div>';
    if (!noAct) h += '<div class="store-dm-actions">' + (failed ? link('btn-blue', 'dlretry', id, esc(T('dl_retry'))) : '') + '</div>';
    return h;
  }
  // Live boxes (.dm-live with data-id) are repainted in place, so the cursor is not reset.
  function paintDm() {
    var main = $('main');
    if (!main) return;
    var all = main.getElementsByTagName('*');
    for (var i = 0; i < all.length; i++) {
      var el = all[i];
      if (!hasClass(el, 'dm-live')) continue;
      var id = el.getAttribute('data-id');
      if (!id) continue;
      if (!DL[id] && !INST[id]) { el.style.display = 'none'; continue; }
      el.style.display = '';
      var key = dmKey(id), noAct = el.getAttribute('data-noact') === '1';
      if (el.getAttribute('data-key') === key) continue;
      el.setAttribute('data-key', key);
      el.innerHTML = dmBoxHtml(id, noAct);
    }
  }
  function dmBoxVisible(id) {
    var main = $('main');
    if (!main) return false;
    var all = main.getElementsByTagName('*');
    for (var i = 0; i < all.length; i++) if (hasClass(all[i], 'dm-live') && all[i].getAttribute('data-id') === id) return true;
    return false;
  }
  function dmRefreshViews() { refreshIf(['title', 'queue', 'downloads']); }
  function dmHist(id, ok, err) {
    HIST.unshift({ id: id, name: (byId[id] && byId[id].name) || id, ok: ok, err: err || '', t: new Date().getTime() });
    if (HIST.length > 30) HIST.length = 30;
    save('hist', HIST);
  }
  function dmSetFail(id, err, msg, code) {
    handoffRelease(id); // the handoff of this title failed or ended: HOME works again
    var d = DL[id] || { to: destChoice() };
    d.state = 'failed'; d.err = err || 'dm-fail'; d.msg = msg || ''; d.code = Number(code) || 0; d.t = new Date().getTime();
    DL[id] = d; dmSave();
    sound('error');
    dmHist(id, false, d.err);
    paintDm(); dmRefreshViews();
    if (!dmBoxVisible(id) && !dialogOpen) dialog(esc(T('dl_failed')) + '<br>' + esc(dmErrText(id)), [{ label: T('ok'), primary: true }]);
  }
  function dmComplete(id, ver, dev) {
    handoffRelease(id);
    var d = DL[id] || {};
    d.state = 'completed'; d.got = d.total || d.got || 0; d.err = ''; d.msg = ''; d.code = 0; d.t = d.t || new Date().getTime();
    DL[id] = d;
    if (!INST[id]) INST[id] = { how: 'nus', ver: String(ver || '') };
    if (!NUSINST[id] || !NUSINST[id].ver) NUSINST[id] = { ver: String(ver || (INST[id] && INST[id].ver) || ''), dev: dev || '' };
    rememberDownload(id);
    dmSave();
    sound('ok');
    dmHist(id, true, '');
    paintDm(); dmRefreshViews();
  }
  function dmApplyTask(id, j) {
    var d = DL[id];
    if (!d || !dmActive(id)) return;
    if (!j) return;
    if (j.busy) {
      if (d.state === 'starting' && new Date().getTime() - (d.t || 0) > 110000) dmSetFail(id, 'sys-timeout', '', 0);
      return;
    }
    if (!j.ok) {
      // One failed poll can be a transient NIM error: fail only after three in a row.
      DM_TASKERR[id] = (DM_TASKERR[id] || 0) + 1;
      if (DM_TASKERR[id] < 3) return;
      dmSetFail(id, j.err || 'sys-nim', j.msg || '', 0);
      return;
    }
    DM_TASKERR[id] = 0;
    if (j.found) {
      handoffRelease(id); // the title exists in Download Management: the handoff is over
      var st = Number(j.state) || 0, prev = d.state, ns;
      d.got = Number(j.done) || 0; d.total = Number(j.total) || 0;
      if (st === 5) { dmComplete(id, j.ver, ''); return; }
      if (st === 6 || st === 7) { dmSetFail(id, 'dm-fail', '', j.code); return; }
      if (st === 1) ns = 'downloading';
      else if (st === 2 || st === 4) ns = 'installing';
      else ns = 'queued';
      if (ns !== prev) {
        d.state = ns; d.err = ''; d.msg = ''; d.code = 0;
        dmSave();
        if (ns === 'downloading') sound('decide');
        paintDm(); dmRefreshViews();
      } else { dmSave(); paintDm(); }
      return;
    }
    // No task of this title in the Download Management list.
    if (d.state === 'starting') {
      if (new Date().getTime() - (d.t || 0) > 60000) dmSetFail(id, 'sys-gone', '', 0);
      return;
    }
    var it = byId[id];
    if (!it || !nusOk(it)) { dmSetFail(id, 'sys-gone', '', 0); return; }
    api('/nus/installed?tid=' + nusTid(it), function (r) {
      var cur = DL[id];
      if (!cur || !dmActive(id) || !r || !r.ok) return;
      if (r.installed) dmComplete(id, r.ver, r.dev);
      else dmSetFail(id, 'sys-gone', '', 0);
    }, 8000);
  }
  function dmTick() {
    if (!PLUG) return;
    var ids = dmActiveIds();
    for (var i = 0; i < ids.length; i++) (function (id) {
      if (DM_GOING[id] || !DL[id]) return;
      var it = byId[id];
      if (!it || !nusOk(it)) { dmSetFail(id, 'sys-gone', '', 0); return; }
      if (DL[id].state === 'starting' && new Date().getTime() - (DL[id].t || 0) > 115000) { dmSetFail(id, 'sys-timeout', '', 0); return; }
      api('/nus/task?tid=' + nusTid(it), function (j) { dmApplyTask(id, j); }, 8000);
    })(ids[i]);
  }
  function dmKick() {
    if (DM_POLLING || !PLUG) return;
    DM_POLLING = true;
    (function tick() {
      if (!PLUG) { DM_POLLING = false; return; }
      dmTick();
      setTimeout(tick, 1500);
    })();
  }
  // After a restart: recover the real Download Management state of every title that was
  // downloading when the application closed. Never assume failure; never start a second task.
  function dmBootRecover() {
    if (!PLUG) return;
    for (var id in DL) if (DL.hasOwnProperty(id) && DL[id] && byId[id] && nusOk(byId[id]) && !INST[id]) {
      (function (id) {
        var d = DL[id], tid = nusTid(byId[id]), s = d.state;
        if (s === 'completed') {
          // installed in an earlier session: ask the console once so INST is complete again
          if (INST[id]) return;
          api('/nus/installed?tid=' + tid, function (r) {
            if (!r || !r.ok || !DL[id] || INST[id]) return;
            if (r.installed) {
              INST[id] = { how: 'nus', ver: String(r.ver || '') };
              NUSINST[id] = { ver: String(r.ver || ''), dev: r.dev || '' };
              paintDm(); dmRefreshViews();
            }
          }, 8000);
          return;
        }
        if (s !== 'starting' && s !== 'queued' && s !== 'downloading' && s !== 'installing') return;
        api('/nus/task?tid=' + tid, function (j) {
          var cur = DL[id];
          if (!cur || INST[id] || !j) return;
          if (j.ok && j.busy) { dmKick(); return; } // handoff job of this boot still running
          if (j.ok && j.found) { dmApplyTask(id, j); dmKick(); return; }
          if (j.ok && !j.found) {
            api('/nus/installed?tid=' + tid, function (r) {
              if (!r || !r.ok || !DL[id] || INST[id]) return;
              if (r.installed) dmComplete(id, r.ver, r.dev);
              else dmSetFail(id, 'sys-gone', '', 0);
            }, 8000);
          }
        }, 8000);
      })(id);
    }
  }
  // Purchase confirmed (The Wii U eShop's buy_btn dialog): charge the simulated wallet once, record
  // the purchase and ownership, then start the existing download workflow automatically.
  // A failed download never touches this state; the title stays owned and can be retried.
  function completePurchase(id) {
    var it = byId[id];
    if (!it || PAY_BUSY) return false;
    if (isOwned(id)) { if (!DL[id] && !INST[id]) go('title', id); return false; }
    var p = hasPrice(it) ? priceCents(it) : 0;
    if (p > 0 && WALLET.bal < p) {
      dialog(esc(T('buy_short', money(p), money(WALLET.bal))), [
        { label: T('cancel') }, { label: T('act_add'), primary: true, fn: function () { FUNDS_RETURN = id; sound('decide'); go('funds'); } }]);
      return false;
    }
    PAY_BUSY = true;
    var now = new Date().getTime();
    if (p > 0) {
      WALLET.bal -= p;
      WALLET.hist.unshift({ t: now, amt: -p, how: 'buy', label: it.name });
      if (WALLET.hist.length > 50) WALLET.hist.length = 50;
      saveWallet();
      PURCH[id] = { t: now, price: p, cur: CURRENCY, tran: 'SIM-' + now.toString(36).toUpperCase(), name: it.name };
      save('purch', PURCH);
    }
    acquire(id);
    report('buy:' + id + ':' + p);
    PAY_BUSY = false;
    if (it.download && it.download.dest === 'nus') {
      sound('ok');
      var cur = parseHash();
      if (cur.view !== 'title' || cur.arg !== id) {
        go('title', id);
        setTimeout(function () {
          if (isOwned(id) && parseHash().view === 'title' && parseHash().arg === id && !dialogOpen) requestInstall(id);
        }, 220);
      } else requestInstall(id);
    } else {
      acquiredDialog(id);
    }
    return true;
  }
  // Starts the existing NUS -> Download Management handoff for an owned title (no charge).
  function startOwnedDownload(id, to) {
    var it = byId[id];
    if (!it || !nusOk(it)) { sound('error'); dialog(esc(T('nus_no_id')), [{ label: T('ok'), primary: true }]); return; }
    if (!isOwned(id)) { buy(id); return; }
    if (dmActive(id) || DM_GOING[id] || HANDOFF) { sound('decide'); return; } // duplicate request guard
    to = to === 'mlc' ? 'mlc' : 'usb';
    save('dest', to);
    DM_GOING[id] = 1;
    DM_OWN[nusTid(it)] = 1;
    DL[id] = { state: 'starting', to: to, t: new Date().getTime(), got: 0, total: 0, err: '', msg: '', code: 0 };
    dmSave();
    // "Adding to Download Management...": lock HOME from this moment until the handoff job ends.
    handoffBegin(id, nusTid(it));
    report('dm-start:' + id + ':' + to);
    paintDm(); dmRefreshViews();
    if (!PLUG) {
      delete DM_GOING[id];
      dmSetFail(id, 'no-plugin', T('no_plugin') + ' (' + (lastApiError || '-') + ')', 0);
      return;
    }
    if (nusBusy() || busy()) {
      delete DM_GOING[id];
      dmSetFail(id, 'sys-busy', '', 0);
      return;
    }
    var d = it.download, tid = nusTid(it);
    var needB = Math.round(needBytes(it) || 0);
    var q = '/nus/system?tid=' + tid + '&to=' + to + (needB > 0 ? '&need=' + needB : '') +
      (d.key ? '&key=' + encodeURIComponent(d.key) : '') +
      (d.ver ? '&ver=' + encodeURIComponent(d.ver) : '');
    api(q, function (j) {
      delete DM_GOING[id];
      if (j && j.ok) {
        // Job accepted: /nus/task shows the real Download Management task state and progress.
        dmKick();
        setTimeout(dmTick, 700);
        return;
      }
      var err = j && j.err ? j.err : 'sys-timeout';
      if (err === 'net') err = 'sys-timeout';
      dmSetFail(id, err, j && j.msg ? j.msg : (j ? '' : (lastApiError || '')), 0);
      if (j && (j.err === 'space' || j.err === 'sys-nodev')) {
        sound('error');
        dialog(esc(nusErrText(j.err)) + (j.msg ? '<br><span class="note">' + esc(j.msg) + '</span>' : ''), [{ label: T('ok'), primary: true }]);
      }
    }, 70000);
  }
  // Add Funds pages show a way back to the purchase that needed funds.
  function fundsBackLink() {
    if (!FUNDS_RETURN || !byId[FUNDS_RETURN] || isOwned(FUNDS_RETURN)) return '';
    return '<div class="see-all">' + link('btn-white small', 'buyreturn', FUNDS_RETURN, esc(T('back_to_purchase'))) + '</div>';
  }
  // Return to the product page and show the purchase dialog again (after Add Funds or
  // Back to Purchase). The dialog must sit over the product page, never over the funds page.
  function reopenBuy(id) {
    if (!id || !byId[id] || isOwned(id)) return;
    go('title', id);
    setTimeout(function () {
      if (!isOwned(id) && parseHash().view === 'title' && parseHash().arg === id) buy(id);
    }, 180);
  }
  // After Add Funds: return to the product page and show the purchase confirmation again.
  function afterFunds() {
    var id = FUNDS_RETURN;
    FUNDS_RETURN = null;
    if (id && byId[id] && !isOwned(id)) { reopenBuy(id); return; }
    var v = parseHash().view;
    if (v === 'funds' || v === 'code') route(); else replaceCurrent('funds');
  }
  function simNote() { return '<div class="sim-note">' + esc(T('sim_note')) + '</div>'; }
  function balRow(label, val, cls) { return '<tr' + (cls ? ' class="' + cls + '"' : '') + '><td class="k">' + esc(label) + '</td><td>' + esc(val) + '</td></tr>'; }
  // <select> for forms: the console opens its native list; the text beside it follows the choice.
  function formSel(id, opts, cur) {
    var h = '<div class="selbox"><select class="selbox-sel f" id="' + id + '">', lbl = opts[0][1];
    for (var i = 0; i < opts.length; i++) {
      var on = opts[i][0] === cur;
      if (on) lbl = opts[i][1];
      h += '<option value="' + esc(opts[i][0]) + '"' + (on ? ' selected' : '') + '>' + esc(opts[i][1]) + '</option>';
    }
    return h + '</select><span class="selbox-txt">' + esc(lbl) + '</span><span class="selbox-btn"><span class="tri"></span></span></div>';
  }

  views.funds = function () {
    if (PC_WEB) {
      var guest = crumb(T('add_funds')) + '<div class="fund-head"><span class="fund-lbl">' + esc(T('bal_now')) + '</span> <b>' + esc(money(WALLET.bal)) + '</b></div>' +
        '<div class="fund-h2">' + esc(T('pc_guest_title')) + '</div><div class="amt-list">';
      var guestAmounts = [1000, 2000, 5000, 10000];
      for (var gi = 0; gi < guestAmounts.length; gi++) {
        var ga = guestAmounts[gi], full = WALLET.bal + ga > MAX_BAL;
        guest += link('amt-btn raised' + (full ? ' off' : ''), full ? 'none' : 'guestfund', String(ga),
          '<span class="amt-v">' + esc(money(ga)) + '</span><span class="amt-after">' + esc(full ? T('funds_max', money(MAX_BAL)) : T('bal_after') + ' ' + money(WALLET.bal + ga)) + '</span>');
      }
      return guest + '</div>' + fundsBackLink() + simNote();
    }
    var h = crumb(T('add_funds')) +
      '<div class="fund-head"><span class="fund-lbl">' + esc(T('bal_now')) + '</span> <b>' + esc(money(WALLET.bal)) + '</b></div>' +
      '<div class="fund-h2">' + esc(T('funds_need')) + '</div>' +
      '<div class="fund-sel">' +
        link('fund-btn raised', 'prepaid', null, '<span class="fund-ico fi-prepaid"></span><span class="fund-txt">' + esc(T('pay_prepaid')) + '</span>') +
        '<div class="fund-cc">' +
          link('fund-btn raised', 'ccard', null, '<span class="fund-ico fi-credit"></span><span class="fund-txt">' + esc(T('pay_credit')) + '</span>') +
          (WALLET.card ? link('btn-white small fund-info', 'cards', null, esc(T('cc_info'))) : '') +
        '</div>' +
      '</div>' + fundsBackLink() + simNote();
    return h;
  };

  views.ccamt = function () {
    var h = crumb(T('pay_credit')) + '<div class="fund-h2">' + esc(T('cc_amount')) + '</div>' +
      '<table class="fund-table">' + balRow(T('bal_now'), money(WALLET.bal)) + '</table><div class="amt-list">';
    var amts = [1000, 2000, 5000, 10000];
    for (var i = 0; i < amts.length; i++) {
      var over = WALLET.bal + amts[i] > MAX_BAL;
      h += link('amt-btn raised' + (over ? ' off' : ''), over ? 'none' : 'ccamtgo', String(amts[i]),
        '<span class="amt-v">' + esc(money(amts[i])) + '</span><span class="amt-after">' +
        esc(over ? T('funds_max', money(MAX_BAL)) : T('bal_after') + ' ' + money(WALLET.bal + amts[i])) + '</span>');
    }
    return h + '</div>' + simNote();
  };

  views.ccpay = function (amt) {
    if (!WALLET.card) return views.ccform(amt);
    return crumb(T('pay_credit')) + '<div class="fund-h2">' + esc(T('cc_use_q')) + '</div>' +
      '<div class="amt-list">' +
        link('amt-btn raised', 'ccsaved', amt, '<span class="amt-v">' + ccLogo(WALLET.card.type, 'cc-logo-inline') + esc(ccLabel(WALLET.card)) + '</span><span class="amt-after">' +
          esc(T('cc_exp') + ' ' + WALLET.card.exp) + '</span>') +
        link('amt-btn raised', 'ccnew', amt, '<span class="amt-v">' + esc(T('cc_other')) + '</span>') +
      '</div>' + simNote();
  };

  views.ccform = function (amt) {
    CC_SAVE = false;
    var months = [], years = [], y0 = new Date().getFullYear(), i;
    for (i = 1; i <= 12; i++) { var m = (i < 10 ? '0' : '') + i; months.push([m, m]); }
    for (i = 0; i < 15; i++) years.push([String(y0 + i), String(y0 + i)]);
    return crumb(T('cc_title')) + simNote() +
      '<table class="cc-form">' +
        '<tr><td class="k">' + esc(T('cc_type')) + '</td><td><input type="hidden" id="cc-type" value="visa"><div class="cc-logos">' + ccLogoBtns('visa') + '</div></td></tr>' +
        '<tr><td class="k">' + esc(T('cc_num')) + '</td><td><input class="field f" id="cc-num" type="number" pattern="[0-9]*" data-act="input" data-digits="16" autocomplete="off" placeholder="0000000000000000"></td></tr>' +
        '<tr><td class="k">' + esc(T('cc_exp')) + '</td><td><span class="cc-exp">' + formSel('cc-mm', months, '01') + '<span class="cc-slash">/</span>' + formSel('cc-yy', years, String(y0 + 3)) + '</span></td></tr>' +
        '<tr><td class="k">' + esc(T('cc_cvv')) + '</td><td><input class="field f cc-cvv" id="cc-cvv" type="number" pattern="[0-9]*" data-act="input" data-digits="3" autocomplete="off" placeholder="000"></td></tr>' +
      '</table>' +
      '<div class="cc-save-wrap">' + link('btn-white cc-save', 'ccsave', null, wishInnerTxt(false, T('cc_save'))) + '</div>' +
      '<div class="cc-next">' + link('btn-blue', 'ccnext', amt, esc(T('next'))) + '</div>';
  };
  // Digits per card type: number and security code (American Express: 15 and 4).
  function ccDigits(t) { return t === 'amex' ? [15, 4] : [16, 3]; }
  function ccLogo(t, cls) { return '<span class="cc-logo ' + (cls || '') + '" style="background-image:url(img/geisha/cc_' + esc(t) + '.png?v=3)"></span>'; }
  function ccLogoBtns(cur) {
    var h = '';
    for (var i = 0; i < CC_TYPES.length; i++) {
      var t = CC_TYPES[i][0];
      h += link('cc-tbtn' + (t === cur ? ' sel' : ''), 'cctype', t, ccLogo(t) + '<span class="cc-tname">' + esc(CC_TYPES[i][1]) + '</span>');
    }
    return h;
  }
  function ccSetType(t) {
    $('cc-type').value = t;
    var a = document.getElementsByTagName('a');
    for (var i = 0; i < a.length; i++) if (a[i].getAttribute('data-act') === 'cctype') {
      if (a[i].getAttribute('data-arg') === t) addClass(a[i], 'sel'); else delClass(a[i], 'sel');
    }
    var d = ccDigits(t), n = $('cc-num'), c = $('cc-cvv');
    n.setAttribute('data-digits', d[0]);
    c.setAttribute('data-digits', d[1]);
    n.placeholder = new Array(d[0] + 1).join('0');
    c.placeholder = new Array(d[1] + 1).join('0');
    digitsOnly(n);
    digitsOnly(c);
  }
  // Fields with data-digits: only numbers, never more than that many.
  function digitsOnly(el) {
    var max = +el.getAttribute('data-digits') || 99, v = String(el.value || '').replace(/[^0-9]/g, '');
    if (v.length > max) v = v.substr(0, max);
    if (el.value !== v) el.value = v;
  }
  function wishInnerTxt(on, txt) { return '<span class="chk ico-check"></span>' + esc(txt); }

  views.ccok = function (arg) {
    var p = String(arg || '').split('|'), amt = parseInt(p[0], 10) || 0;
    var card = p[1] === 'saved' ? WALLET.card : CC_PENDING;
    if (!card || !amt) return crumb(T('add_funds')) + '<div class="empty">' + esc(T('cc_again')) + '</div>';
    return crumb(T('cc_confirm')) + '<div class="fund-h2">' + esc(T('cc_confirm_q')) + '</div>' +
      '<table class="fund-table">' +
        balRow(T('cc_card'), ccLabel(card)) +
        balRow(T('funds_add'), money(amt), 'hl') +
        balRow(T('bal_now'), money(WALLET.bal)) +
        balRow(T('bal_after'), money(WALLET.bal + amt), 'hl') +
      '</table>' +
      '<div class="cc-next">' + link('btn-blue', 'ccdo', arg, esc(T('add_funds'))) + '</div>' + simNote();
  };

  views.cards = function () {
    var c = WALLET.card, h = crumb(T('cc_info'));
    if (!c) return h + '<div class="empty">' + esc(T('cc_none')) + '</div>';
    return h + '<div class="cc-saved">' + ccLogo(c.type, 'cc-logo-big') + '</div><table class="fund-table">' + balRow(T('cc_type'), ccName(c.type)) + balRow(T('cc_num'), '**** **** **** ' + c.last4) +
      balRow(T('cc_exp'), c.exp) + '</table>' +
      '<div class="cc-next">' + link('btn-white', 'ccdel', null, esc(T('cc_delete'))) + '</div>';
  };

  function ccNext(amt) {
    var tEl = $('cc-type'), nEl = $('cc-num'), cEl = $('cc-cvv');
    var num = (nEl && nEl.value || '').replace(/[\s-]/g, ''), cvv = (cEl && cEl.value || '').replace(/\s/g, '');
    var type = tEl ? tEl.value : 'visa', mm = $('cc-mm').value, yy = $('cc-yy').value;
    function fail(k, clear) {
      if (clear) { if (nEl) nEl.value = ''; if (cEl) cEl.value = ''; }
      sound('error');
      dialog(esc(T(k)), [{ label: T('ok'), primary: true }]);
    }
    var dg = ccDigits(type);
    if (num.length !== dg[0] || !/^[0-9]+$/.test(num)) return fail('cc_bad_num');
    if (luhn(num)) { report('cc-refused-luhn', true); return fail('cc_real', true); }
    if (cvv.length !== dg[1] || !/^[0-9]+$/.test(cvv)) return fail('cc_bad_cvv');
    var now = new Date();
    if (+yy < now.getFullYear() || (+yy === now.getFullYear() && +mm < now.getMonth() + 1)) return fail('cc_expired');
    CC_PENDING = { type: type, last4: num.substr(num.length - 4), exp: mm + '/' + yy.substr(2), save: CC_SAVE };
    // forget the number and code right away
    nEl.value = ''; cEl.value = ''; num = cvv = '';
    sound('decide');
    go('ccok', amt + '|new');
  }
  var CC_SAVE = false;

  function ccDo(arg) {
    if (CC_BUSY) return;
    var p = String(arg || '').split('|'), amt = parseInt(p[0], 10) || 0;
    var card = p[1] === 'saved' ? WALLET.card : CC_PENDING;
    if (!card || !amt) return;
    if (WALLET.bal + amt > MAX_BAL) { sound('error'); dialog(esc(T('funds_max', money(MAX_BAL))), [{ label: T('ok'), primary: true }]); return; }
    CC_BUSY = true;
    $('loading').style.display = 'block';
    setTimeout(function () {
      $('loading').style.display = 'none';
      CC_BUSY = false;
      if (p[1] !== 'saved' && card.save) WALLET.card = { type: card.type, last4: card.last4, exp: card.exp };
      addFunds(amt, 'card', ccLabel(card));
      CC_PENDING = null;
      sound('ok');
      dialog(esc(T('funds_done', money(amt))) + '<br>' + esc(T('bal_now')) + ' <b>' + esc(money(WALLET.bal)) + '</b>',
        [{ label: T('ok'), primary: true, fn: function () { afterFunds(); } }]);
    }, 1500);
  }

  // Nintendo eShop Card codes (simulated): any 16-digit code that is not a download code of this
  // store gives a fixed amount once. Only a hash of the code is kept, to refuse it a second time.
  function prepaidCode(v) {
    if (!/^[0-9]{16}$/.test(v)) return false;
    var h = 5381;
    for (var i = 0; i < v.length; i++) h = ((h * 33) ^ v.charCodeAt(i)) >>> 0;
    var key = 'c' + h.toString(36), amt = [1000, 2000, 3500, 5000][h % 4];
    for (i = 0; i < WALLET.used.length; i++) if (WALLET.used[i] === key) {
      sound('error'); dialog(esc(T('code_used')), [{ label: T('ok'), primary: true }]); return true;
    }
    if (WALLET.bal + amt > MAX_BAL) { sound('error'); dialog(esc(T('funds_max', money(MAX_BAL))), [{ label: T('ok'), primary: true }]); return true; }
    sound('ok');
    dialog(esc(T('prepaid_q', money(amt))) + '<br><span class="dlg-small">' + esc(T('sim_note')) + '</span>', [
      { label: T('cancel') },
      { label: T('add_funds'), primary: true, fn: function () {
        WALLET.used.push(key);
        addFunds(amt, 'prepaid', T('pay_prepaid'));
        var ci = $('code-in'); if (ci) ci.value = '';
        dialog(esc(T('funds_done', money(amt))) + '<br>' + esc(T('bal_now')) + ' <b>' + esc(money(WALLET.bal)) + '</b>',
          [{ label: T('ok'), primary: true, fn: function () { afterFunds(); } }]);
      } }]);
    return true;
  }

  // ------------------------------------------------------------------ ratings and reviews
  // Stars 1-5, the two questions of the original eShop ("who is it for", "how do you play it") and a
  // short comment, shown with the writer's Mii. Titles from the default catalogue get global
  // reviews, shared by every console (the plugin forwards them to The Wii U eShop reviews server).
  //  - A store on someone's own server: its own programs' reviews stay on that server.
  var GLOBAL_SITE = 'eshop-u.surge.sh';
  var REVIEWS_API = 'https://eshop-u-reviews.mirnuvikiara.workers.dev';
  var REV = {};          // item id -> server answer { me, reviews }
  var RVF = null;        // review form state
  function ident() { return '&pid=' + (PID || '') + '&user=' + encodeURIComponent((PLUG && PLUG.user) || ''); }
  function revGlobal(id) {
    var it = byId[id];
    return data.site === GLOBAL_SITE || !!(it && it.global);
  }
  function revApi(what, q, done, global) {
    var x = new XMLHttpRequest(), url;
    if (PC_WEB && what !== 'reviews' && what !== 'ratings') { done(null); return; }
    if (global) {
      if (PC_WEB) url = REVIEWS_API + '/' + what + '?' + q + '&t=' + new Date().getTime();
      else {
        if (!PLUG || !LOCAL) { done(null); return; } // the console reaches the global reviews through its plugin
        url = LOCAL + '/grev/' + what + '?' + q + '&t=' + new Date().getTime();
      }
    } else {
      url = '/__wiiueshop__/' + what + '?' + q + ident() + '&t=' + new Date().getTime();
    }
    try { x.open('GET', url, true); } catch (e) { done(null); return; }
    x.onreadystatechange = function () {
      if (x.readyState !== 4) return;
      var r = null;
      try { r = JSON.parse(x.responseText); } catch (e) {}
      done(r);
    };
    try { x.send(null); } catch (e) { done(null); }
  }
  // ---- Critics' reception: real data built from English Wikipedia (CC BY-SA 4.0) into
  // /reviews.json (SD: store/data/reviews.json, generated by tools/build_reviews_wiki.py).
  var REVIEWS_DATA = null, REVIEWS_LOADING = false, REVIEWS_ERROR = false;
  function reviewKey(s) {
    return String(s || '').toLowerCase()
      .replace(/[\u2122\u00ae\u00a9]/g, '')
      .replace(/[\u2018\u2019]/g, "'")
      .replace(/[\u2013\u2014]/g, '-')
      .replace(/[^a-z0-9]+/g, ' ').replace(/^\s+|\s+$/g, '');
  }
  function loadReception() {
    if (REVIEWS_DATA || REVIEWS_LOADING) return;
    REVIEWS_LOADING = true;
    REVIEWS_ERROR = false;
    var x = new XMLHttpRequest();
    x.onreadystatechange = function () {
      if (x.readyState !== 4) return;
      REVIEWS_LOADING = false;
      try { if (x.status === 200) REVIEWS_DATA = JSON.parse(x.responseText); else REVIEWS_ERROR = true; }
      catch (e) { REVIEWS_ERROR = true; }
      var box = $('rv-box'), ph = parseHash();
      if (box && ph.view === 'title') box.innerHTML = reviewsHtml(ph.arg);
    };
    try { x.open('GET', '/reviews.json', true); x.send(null); }
    catch (e) { REVIEWS_LOADING = false; REVIEWS_ERROR = true; }
  }
  function receptionHtml(it) {
    var h = '<div class="tsec">' + esc(T('rv_critics')) + '</div>';
    if (!REVIEWS_DATA) return h + '<div class="ur-msg">' + esc(T(REVIEWS_ERROR ? 'rv_unavail' : 'loading')) + '</div>';
    var rec = REVIEWS_DATA.items ? REVIEWS_DATA.items[reviewKey(it && it.name)] : null;
    if (!rec || (!rec.text && !(rec.scores && rec.scores.length))) return h + '<div class="ur-msg">' + esc(T('rv_unavail')) + '</div>';
    var i, o = h + '<div class="rc-box">';
    if (rec.scores && rec.scores.length) {
      o += '<div class="rc-scores-title">' + esc(T('rv_scores')) + '</div><table class="rc-scores"><tbody>';
      for (i = 0; i < rec.scores.length; i++) o += '<tr><td class="k">' + esc(rec.scores[i][0]) + '</td><td>' + esc(rec.scores[i][1]) + '</td></tr>';
      o += '</tbody></table>';
    }
    if (rec.text) o += '<p class="rc-text">' + esc(rec.text) + '</p>';
    o += '<div class="rc-src">' + esc(T('rv_source')) + ' · <a class="ext-link" href="' + esc(rec.url) + '" target="_blank" rel="noopener">' + esc(rec.title || 'Wikipedia') + '</a> · CC BY-SA 4.0</div></div>';
    return o;
  }
  function loadReviews(id) {
    revApi('reviews', 'id=' + encodeURIComponent(id), function (r) {
      REV[id] = r && r.ok ? r : { reviews: [], err: 1 };
      var box = $('rv-box'), ph = parseHash();
      if (box && ph.view === 'title' && ph.arg === id) box.innerHTML = reviewsHtml(id);
    }, revGlobal(id));
  }
  function starsHtml(size, v) {
    var w = Math.max(0, Math.min(100, Math.round(v * 2) / 2 / 5 * 100));
    return '<span class="stars stars-' + size + '"><span class="stars-on" style="width:' + w + '%"></span></span>';
  }
  // Other people's Mii pictures: from the global reviews server, or a store's own server (copied from its consoles).
  function miiSrc(r, global) {
    if (r.mine && MII) return MII;
    if (!r.pid) return '';
    if (global && PC_WEB) return REVIEWS_API + '/mii/' + r.pid + '.png';
    return global ? (LOCAL && LOCAL !== '/__plugin__' ? LOCAL : '') + '/__rev__/mii/' + r.pid + '.png' : '/mii/' + r.pid + '.png'; // global: uploaded by each console
  }
  function pct(a, b) { return a + b ? Math.round(a * 100 / (a + b)) : 50; }
  function barHtml(l, r, lt, rt) {
    var p = pct(l, r);
    return '<dd><div class="ur-bar-lbl"><span class="ur-l">' + esc(lt) + '</span><span class="ur-r">' + esc(rt) + '</span></div>' +
      '<div class="ur-bar-row"><span class="ur-pct ur-l">' + (l + r ? p + '%' : '-') + '</span>' +
      '<div class="ur-bar"><span class="ur-bar-on" style="width:' + p + '%"></span></div>' +
      '<span class="ur-pct ur-r">' + (l + r ? (100 - p) + '%' : '-') + '</span></div></dd>';
  }
  function reviewsHtml(id) {
    var r = REV[id], it = byId[id];
    var h = '<div class="tsec">' + esc(T('rv_sec')) + '</div>';
    if (!r) return h + '<div class="ur-msg">' + esc(T('loading')) + '</div>' + receptionHtml(it);
    var l = r.reviews || [], n = l.length, sum = 0, c = [0, 0, 0, 0, 0, 0], who = [0, 0], sty = [0, 0], mine = null, i;
    for (i = 0; i < n; i++) {
      sum += l[i].stars; c[l[i].stars]++;
      if (l[i].who === 'everyone') who[0]++; else if (l[i].who === 'gamers') who[1]++;
      if (l[i].style === 'casual') sty[0]++; else if (l[i].style === 'intense') sty[1]++;
      if (l[i].mine) mine = l[i];
    }
    h += '<div class="ur-cover"><div class="ur-sum">' + starsHtml('l', n ? sum / n : 0) + '<span class="ur-total">(' + n + ')</span></div>' +
      '<div class="ur-detail"><ul>';
    for (i = 5; i >= 1; i--) h += '<li><img src="img/geisha/eval_b' + i + (DARK_MODE ? '_dark' : '') + '.png?v=134" width="159" height="26" alt=""> <span>(' + c[i] + ')</span></li>';
    h += '</ul></div></div>';
    h += '<dl class="ur-inq"><dt>' + esc(T('rv_who_q')) + '</dt>' + barHtml(who[0], who[1], T('rv_everyone'), T('rv_gamers')) +
      '<dt>' + esc(T('rv_style_q')) + '</dt>' + barHtml(sty[0], sty[1], T('rv_casual'), T('rv_intense')) + '</dl>';
    h += PC_WEB ? '<div class="ur-msg rv-readonly">' + esc(T('rv_readonly')) + '</div>' :
      '<div class="ur-write">' + link('btn-white rv-wbtn', 'rvwrite', id, esc(T(mine ? 'rv_edit' : 'rv_write'))) + '</div>';
    h += '<div class="tsec">' + esc(T('rv_list', n)) + '</div>';
    if (r.err) h += '<div class="ur-msg">' + esc(T('rv_offline')) + '</div>';
    else if (!n) h += '<div class="ur-msg">' + esc(T('rv_none')) + '</div>';
    for (i = 0; i < n; i++) {
      var v = l[i], tags = [];
      if (v.who) tags.push(T(v.who === 'everyone' ? 'rv_everyone' : 'rv_gamers'));
      if (v.style) tags.push(T(v.style === 'casual' ? 'rv_casual' : 'rv_intense'));
      h += '<div class="ur-item' + (v.mine ? ' mine' : '') + '">' +
        miiImg('ur-mii', miiSrc(v, revGlobal(id))) +
        '<div class="ur-body"><div class="ur-top"><span class="ur-name">' + esc(v.name) + '</span>' + starsHtml('s', v.stars) +
        '<span class="ur-date">' + esc(fmtDay(v.time * 1000)) + '</span></div>' +
        (v.text ? '<div class="ur-text">' + nl2br(v.text) + '</div>' : '') +
        (tags.length ? '<div class="ur-tags">' + esc(tags.join(' · ')) + '</div>' : '') +
        '</div></div>';
    }
    return h + receptionHtml(it);
  }
  // Stars + number of votes for every title (lists and title header), like the original eShop.
  var RATES = {}, GRATES = {};   // this store's / global: item id -> [sum of stars, votes]
  function rateHtml(id) {
    var global = revGlobal(id), rates = global ? GRATES : RATES, r = rates[id], n;
    // Global apps were previously exposed without the "g:" prefix. Keep their existing
    // ratings visible after they are imported into another store with that prefix.
    if (!r && global && id.indexOf('g:') === 0) r = rates[id.substr(2)];
    n = r ? r[1] : 0;
    if (!(n > 0)) {
      // No community rating yet: fall back to the archived original eShop rating (real data).
      var lm = window.StoreMeta && StoreMeta.meta ? StoreMeta.meta(id) : null;
      if (lm && lm.v > 0 && lm.s > 0) return starsHtml('s', lm.s) + '<span class="rate-n">(' + lm.v + ')</span>';
    }
    return starsHtml('s', n ? r[0] / n : 0) + '<span class="rate-n">(' + n + ')</span>';
  }
  function rateLine(id) { return '<span class="rate-line" data-rate="' + esc(id) + '">' + rateHtml(id) + '</span>'; }
  function showRates() {
    // Snapshot the matches first: replacing innerHTML adds spans and mutates a live
    // getElementsByTagName collection, which can make later ratings get skipped.
    var all = document.getElementsByTagName('span'), lines = [], i, id;
    for (i = 0; i < all.length; i++) if (all[i].getAttribute('data-rate')) lines.push(all[i]);
    for (i = 0; i < lines.length; i++) {
      id = lines[i].getAttribute('data-rate');
      lines[i].innerHTML = rateHtml(id);
    }
  }
  function loadRates() {
    if (data.site !== GLOBAL_SITE) revApi('ratings', 'x=1', function (r) { if (r && r.ok) { RATES = r.r || {}; showRates(); } });
    // This request needs the plugin bridge; boot() runs before findPlugin() completes.
    revApi('ratings', 'x=1', function (r) { if (r && r.ok) { GRATES = r.r || {}; showRates(); } }, true);
  }
  function canRate(id) { return !!(ACQ[id] || INST[id]); }

  views.rvform = function (id) {
    if (PC_WEB) return crumb(T('rv_write_t')) + '<div class="ur-msg rv-readonly">' + esc(T('rv_readonly')) + '</div>';
    var it = byId[id];
    if (!it) return '<div class="empty">' + esc(T('loading')) + '</div>';
    var r = REV[id], mine = null, i;
    if (r && r.reviews) for (i = 0; i < r.reviews.length; i++) if (r.reviews[i].mine) mine = r.reviews[i];
    if (!RVF || RVF.id !== id) RVF = { id: id, stars: mine ? mine.stars : 0, who: mine ? mine.who : '', style: mine ? mine.style : '' };
    var name = (r && r.me && r.me.name) || userName();
    var h = crumb(T('rv_write_t')) +
      '<div class="rvf-head"><span class="rvf-icon">' + art(it, 'icon') + '</span><span class="rvf-name">' + esc(it.name) + '</span></div>' +
      '<div class="rvf-me">' + miiImg('ur-mii', MII) + '<span class="ur-name">' + esc(name) + '</span></div>' +
      '<div class="rvf-q">' + esc(T('rv_stars_q')) + '</div><div class="rvf-stars" id="rvf-stars">';
    for (i = 1; i <= 5; i++) h += link('rvstar' + (i <= RVF.stars ? ' on' : ''), 'rvstar', String(i), '<span class="rvstar-i" style="background-position:-' + ((i - 1) * 60) + 'px 0"></span>');
    h += '</div>' +
      '<div class="rvf-q">' + esc(T('rv_who_q')) + '</div><div class="rvf-opts">' +
        link('rvopt' + (RVF.who === 'everyone' ? ' sel' : ''), 'rvopt', 'who|everyone', esc(T('rv_everyone'))) +
        link('rvopt' + (RVF.who === 'gamers' ? ' sel' : ''), 'rvopt', 'who|gamers', esc(T('rv_gamers'))) + '</div>' +
      '<div class="rvf-q">' + esc(T('rv_style_q')) + '</div><div class="rvf-opts">' +
        link('rvopt' + (RVF.style === 'casual' ? ' sel' : ''), 'rvopt', 'style|casual', esc(T('rv_casual'))) +
        link('rvopt' + (RVF.style === 'intense' ? ' sel' : ''), 'rvopt', 'style|intense', esc(T('rv_intense'))) + '</div>' +
      '<div class="rvf-q">' + esc(T('rv_text_q')) + '</div>' +
      '<textarea class="field f rvf-text" id="ur-text" data-act="input" maxlength="200">' + esc(mine ? mine.text : '') + '</textarea>' +
      '<div class="rvf-btns">' + (mine ? link('btn-white', 'rvdel', id, esc(T('rv_delete'))) : '') + link('btn-blue', 'rvsend', id, esc(T('rv_send'))) + '</div>';
    return h;
  };

  views.rate = function () {
    if (PC_WEB) return crumb(T('rate_btn')) + '<div class="ur-msg rv-readonly">' + esc(T('rv_readonly')) + '</div>';
    var h = crumb(T('rate_btn')), any = false;
    for (var i = 0; i < data.items.length; i++) {
      var it = data.items[i];
      if (!canRate(it.id)) continue;
      h += listRow(it).replace('data-act="title"', 'data-act="rvwrite"');
      any = true;
    }
    if (!any) h += '<div class="empty">' + esc(T('rate_none')) + '</div>';
    return h;
  };

  function rvSend(id, del) {
    if (PC_WEB) return;
    var ta = $('ur-text'), text = ta ? ta.value : '';
    if (!del && !RVF.stars) { sound('error'); dialog(esc(T('rv_need_stars')), [{ label: T('ok'), primary: true }]); return; }
    if (text.length > 200) text = text.substr(0, 200);
    $('loading').style.display = 'block';
    var q = 'id=' + encodeURIComponent(id) + (del ? '' : '&stars=' + RVF.stars + '&who=' + RVF.who + '&style=' + RVF.style +
      '&text=' + encodeURIComponent(text));
    revApi(del ? 'review_del' : 'review', q, function (r) {
      $('loading').style.display = 'none';
      if (!r || !r.ok) {
        sound('error');
        dialog(esc(T(r && r.err === 'user' ? 'rv_no_user' : 'rv_offline')), [{ label: T('ok'), primary: true }]);
        return;
      }
      REV[id] = r;
      RVF = null;
      loadRates();
      sound('ok');
      dialog(esc(T(del ? 'rv_deleted' : 'rv_thanks')), [{ label: T('ok'), primary: true, fn: function () { back(); } }]);
    }, revGlobal(id));
  }

  // ------------------------------------------------------------------ actions
  function pressAnim(el, fn) {
    addClass(el, 'pressed');
    setTimeout(function () { delClass(el, 'pressed'); fn(); }, 110);
  }

  function activate(el) {
    if (!el) return;
    if (el.getAttribute('data-btn') !== null) { pressDialogButton(parseInt(el.getAttribute('data-btn'), 10)); return; }
    var act = el.getAttribute('data-act'), arg = el.getAttribute('data-arg');
    if (act === 'input') { try { el.focus(); } catch (e) {} return; }
    if (act === 'none') return;
    // Keep the trusted click/A gesture for HTML5 media play().
    if (act === 'archive-play') { run(act, arg, el); return; }
    pressAnim(el, function () { run(act, arg, el); });
  }

  function run(act, arg, el) {
    if (PC_WEB && (act === 'rvwrite' || act === 'rvstar' || act === 'rvopt' || act === 'rvsend' || act === 'rvdel')) return;
    switch (act) {
      case 'home': sound('top'); go('home'); break;
      case 'back': back(); break;
      case 'mymenu': case 'downloads': case 'activity': case 'settings': case 'news': case 'code':
        sound('decide'); go(act); break;

      case 'search': sound('decide'); go('search', ''); break;
      case 'title': sound('banner'); go('title', arg); break;
      case 'archive': sound('decide'); go('archive'); break;
      case 'archive-category': sound('banner'); go('archive-category', arg); break;
      case 'archive-filter': sound('banner'); go('archive-filter', arg); break;
      case 'archive-video': sound('banner'); go('archive-video', arg); break;
      case 'archive-search-page': ARCHIVE_SEARCH_PAGE = Math.max(1, parseInt(arg, 10) || 1); route(); break;
      case 'archive-play':
        playArchiveVideo(arg);
        break;
      case 'archive-retry':
        sound('decide'); ARCHIVE_ERROR = false; ARCHIVE_LOADING = false; route();
        break;
      case 'store-retry':
        sound('decide');
        if (window.StoreMeta && StoreMeta.resetIndex) StoreMeta.resetIndex();
        for (var srk in STORE_MISS) if (STORE_MISS.hasOwnProperty(srk)) delete STORE_MISS[srk];
        route();
        break;
      case 'archive-quality':
        var aq = String(arg || '').split('|');
        if (aq.length === 2 && archiveFind(aq[0])) {
          var q2 = aq[1] === 'lq' ? 'lq' : 'hq', qPrev = ARCHIVE_QUALITY[aq[0]] === 'lq' ? 'lq' : 'hq';
          ARCHIVE_QUALITY[aq[0]] = q2;
          if (qPrev !== q2) {
            // Changing quality reloads the page with the new stream URL (the native player is closed first).
            if (isWiiUVideo()) stopArchivePlayback();
            route();
          }
        }
        break;
      case 'cat': sound('decide'); go('list', 'cat:' + arg); break;
      case 'list':
        sound(parseHash().view === 'list' ? 'tab' : 'decide');
        if (parseHash().view === 'list') replaceCurrent('list', arg); else go('list', arg);
        break;
      case 'newsopen':
        var nw = (data.news || [])[parseInt(arg, 10)];
        if (nw) dialog('<b>' + esc(loc(nw, 'title')) + '</b><br><br>' + esc(loc(nw, 'body')) + (nw.date ? '<br><br><span style="color:#888">' + esc(nw.date) + '</span>' : ''), [{ label: T('ok'), primary: true }]);
        break;
      case 'expand':
        var td = $('tdesc');
        if (td) { var cl = hasClass(td, 'clamp'); if (cl) delClass(td, 'clamp'); else addClass(td, 'clamp');
          el.innerHTML = '<span class="chev' + (cl ? ' up' : '') + '"></span>' + esc(T(cl ? 'view_less' : 'view_all')); }
        sound('decide');
        break;
      case 'game': sound('banner'); go('game', arg); break;
      case 'tab': sound('tab'); replaceCurrent('downloads', arg); break;
      case 'balance': case 'funds': sound('decide'); go('funds'); break;
      case 'buy': sound('decide'); buy(arg); break;
      case 'buyreturn':
        if (FUNDS_RETURN && byId[FUNDS_RETURN] && !isOwned(FUNDS_RETURN)) { sound('decide'); reopenBuy(FUNDS_RETURN); }
        break;
      case 'dlretry':
        sound('decide');
        if (!byId[arg]) break;
        if (!isOwned(arg)) { buy(arg); break; }
        requestInstall(arg); break;
      case 'guestfund':
        var guestAmount = Math.max(0, parseInt(arg, 10) || 0);
        if (guestAmount && WALLET.bal + guestAmount <= MAX_BAL) {
          addFunds(guestAmount, 'guest', 'PC Guest');
          report('guest-credit:' + guestAmount);
          sound('ok');
          afterFunds();
        }
        break;
      case 'prepaid': sound('decide'); go('code'); break;
      case 'ccard': sound('decide'); go('ccamt'); break;
      case 'cards': sound('decide'); go('cards'); break;
      case 'ccamtgo': sound('decide'); go('ccpay', arg); break;
      case 'ccsaved': sound('decide'); go('ccok', arg + '|saved'); break;
      case 'ccnew': sound('decide'); go('ccform', arg); break;
      case 'ccsave':
        CC_SAVE = !CC_SAVE;
        sound(CC_SAVE ? 'check' : 'uncheck');
        if (CC_SAVE) addClass(el, 'on'); else delClass(el, 'on');
        break;
      case 'ccnext': ccNext(arg); break;
      case 'ccdo': ccDo(arg); break;
      case 'ccdel':
        dialog(esc(T('cc_del_q')), [{ label: T('cancel') }, { label: T('cc_delete'), primary: true, fn: function () {
          WALLET.card = null; saveWallet(); replaceCurrent('funds'); } }]);
        break;
      case 'rvwrite':
        if (!canRate(arg)) { sound('error'); dialog(esc(T('rv_need_dl')), [{ label: T('ok'), primary: true }]); break; }
        sound('decide');
        RVF = null;
        if (!REV[arg]) revApi('reviews', 'id=' + encodeURIComponent(arg), function (r) { if (r && r.ok) REV[arg] = r; go('rvform', arg); }, revGlobal(arg));
        else go('rvform', arg);
        break;
      case 'rvstar':
        if (!RVF) break;
        RVF.stars = parseInt(arg, 10) || 0;
        sound('radio');
        var rs = $('rvf-stars') ? $('rvf-stars').getElementsByTagName('a') : [];
        for (var ri = 0; ri < rs.length; ri++) { if (ri < RVF.stars) addClass(rs[ri], 'on'); else delClass(rs[ri], 'on'); }
        break;
      case 'rvopt':
        if (!RVF) break;
        var ro = String(arg).split('|');
        RVF[ro[0]] = RVF[ro[0]] === ro[1] ? '' : ro[1];
        sound('radio');
        var ra = $('main').getElementsByTagName('a');
        for (var rj = 0; rj < ra.length; rj++) {
          var rg = ra[rj].getAttribute('data-arg') || '';
          if (ra[rj].getAttribute('data-act') === 'rvopt' && rg.indexOf(ro[0] + '|') === 0) {
            if (rg === ro[0] + '|' + RVF[ro[0]]) addClass(ra[rj], 'sel'); else delClass(ra[rj], 'sel');
          }
        }
        break;
      case 'rvsend': rvSend(arg); break;
      case 'rvdel':
        dialog(esc(T('rv_del_q')), [{ label: T('cancel') }, { label: T('rv_delete'), primary: true, fn: function () { rvSend(arg, true); } }]);
        break;
      case 'wish': toggleWish(arg, el); break;
      case 'download':
        sound('decide');
        // NUS titles have nothing to buy and nothing to copy to the SD card: go straight to
        // the Download Management handoff, whichever screen the button was on.
        if (byId[arg] && byId[arg].download && byId[arg].download.dest === 'nus') startDownload(arg);
        else go('dl', arg);
        break;
      case 'pcdownload': sound('decide'); pcDownload(arg); break;
      case 'dlnext': sound('decide'); go('dlc', arg); break;
      case 'dsel': sound('decide'); go('downloads', arg); break;
      case 'native-redownload-help':
        dialog(esc(T('native_redownload_step1')) + '<br><br>' + esc(T('native_redownload_step2')) +
          '<br><br>' + esc(T('native_redownload_step3')), [{ label: T('ok'), primary: true }]);
        break;
      case 'offers': dialog(esc(T('no_offers')) + '<br>' + esc(T('all_free')), [{ label: T('ok'), primary: true }]); break;
      case 'rate': sound('decide'); go('rate'); break;
      case 'askdest':
        if (!PLUG) break;
        sound('radio');
        var destNext = PLUG.ask_dest ? 0 : 1;
        api('/askdest?on=' + destNext, function (j) {
          if (j && j.ok) { PLUG.ask_dest = destNext; report('ask_dest:' + destNext, true); }
          else sound('error');
          route();
        });
        break;
      case 'askinstall':
        if (!PLUG) break;
        sound('radio');
        var askNext = PLUG.ask_install ? 0 : 1;
        api('/askinstall?on=' + askNext, function (j) {
          if (j && j.ok) PLUG.ask_install = askNext;
          else sound('error');
          route();
        });
        break;
      case 'cctype': sound('radio'); ccSetType(arg); break;
      case 'pluginupdatecheck':
        sound('cursor');
        PLUGIN_UPDATE.checkedAt = 0;
        checkPluginUpdate(true);
        route();
        break;
      case 'pluginupdate':
        sound('decide');
        startPluginUpdate();
        break;
      case 'dlgo':
        if (!ACQ[arg] && byId[arg]) {
          if (priceCents(byId[arg]) > 0) { buy(arg); break; }
          acquire(arg);
          acquiredDialog(arg);
        } else startDownload(arg);
        break;
      case 'dlnow': if (PC_WEB) pcDownload(arg); else startDownload(arg); break;
      case 'shot': sound('banner'); go('shot', arg); break;
      case 'shotgo': sound('cursor'); replaceCurrent('shot', arg); break;
      case 'dlremove': removeDownload(arg); break;
      case 'queue': sound('decide'); go('queue'); break;
      case 'cancel-current': cancelCurrentDownload(); break;
      case 'nussys': sound('decide'); startDownload(arg); break;
      case 'nussd': sound('decide'); nusSdOnly(arg); break;
      case 'nuscancel':
        api('/nus/cancel', function (j) {
          if (j && j.ok) { if (NUS_CUR) NUS_CUR.state = 'canceling'; }
          else sound('error');
          route();
        }, 8000);
        break;
      case 'unqueue':
        for (var qi = 0; qi < QUEUE.length; qi++) if (QUEUE[qi] === arg) { QUEUE.splice(qi, 1); break; }
        sound('back'); route(); break;
      case 'clearhist': HIST = []; save('hist', HIST); sound('back'); route(); break;
      case 'redeem': redeem(); break;
      case 'lang':
        sound('radio');
        setLang(arg);
        save('lang', arg);
        save('plug_lang', arg);
        if (PLUG) api('/lang?id=' + encodeURIComponent(arg), function () {});
        applyLang();
        route();
        break;
      case 'accent':
        if (ACCENT_COLORS[arg]) { sound('radio'); ACCENT = arg; save('accent', ACCENT); applyAccent(); route(); }
        break;
      case 'darkmode':
        sound('radio'); DARK_MODE = !DARK_MODE; save('dark_mode', DARK_MODE); applyDarkMode(); route();
        break;
      case 'bgm':
        sound('radio');
        $('loading').style.display = 'block';
        saveBgm(arg, function (ok) {
          $('loading').style.display = 'none';
          if (ok) {
            save('bgm', arg);
            if (PLUG) PLUG.bgm = arg;
            markSelected(el);
            dialog(esc(T('music_saved')), [{ label: T('ok'), primary: true }]);
          } else {
            sound('error');
            dialog(esc(T('music_fail')), [{ label: T('ok'), primary: true }]);
          }
        });
        break;
      default: break;
    }
  }

  function markSelected(el) {
    var act = el.getAttribute('data-act'), all = $('main').getElementsByTagName('a');
    for (var i = 0; i < all.length; i++) if (all[i].getAttribute('data-act') === act) delClass(all[i], 'sel');
    addClass(el, 'sel');
  }

  function toggleWish(id, el) {
    wish[id] = !wish[id];
    if (!wish[id]) delete wish[id];
    save('wish', wish);
    var on = !!wish[id];
    sound(on ? 'check' : 'uncheck');
    if (on) addClass(el, 'on'); else delClass(el, 'on');
    el.innerHTML = wishInner(on);
  }

  // A 16-digit title ID is enough to install from the NUS, like adding a title in NUSspli. The
  // detail page then asks the NUS for the real version, size and install state.
  function nusItemById(tid) {
    var id = 'nus-' + tid.substr(8).toLowerCase();
    if (byId[id]) return id;
    var it = {
      id: id, name: 'Wii U ' + tid.substr(0, 8) + '-' + tid.substr(8), category: 'wiiu',
      color: '#2f6fb5', download: { dest: 'nus', title_id: tid }
    };
    byId[id] = it;
    data.items.push(it);
    return id;
  }

  function redeem() {
    var v = ($('code-in') && $('code-in').value || '').replace(/[\s-]/g, '').toUpperCase();
    for (var i = 0; i < data.items.length; i++) {
      var c = String(data.items[i].code || '').replace(/[\s-]/g, '').toUpperCase();
      if (c && c === v) { sound('ok'); go('title', data.items[i].id); return; }
    }
    if (/^[0-9A-F]{16}$/.test(v)) { sound('ok'); go('title', nusItemById(v)); return; }
    if (prepaidCode(v)) return;
    sound('error');
    dialog(esc(T('code_bad')), [{ label: T('ok'), primary: true }]);
  }

  function bindInputs() {
    var ins = document.getElementsByTagName('input');
    for (var ii = 0; ii < ins.length; ii++) {
      if (!ins[ii].getAttribute('data-digits')) continue;
      ins[ii].oninput = ins[ii].onkeyup = ins[ii].onchange = ins[ii].onblur = function () { digitsOnly(this); };
    }
    var sels = document.getElementsByTagName('select');
    for (var si = 0; si < sels.length; si++) {
      sels[si].onchange = function () {
        if (this.getAttribute('data-act') === 'currency') {
          var code = this.value;
          CURRENCY = code;
          save('currency', CURRENCY);
          setBalance();
          loadFx(false);
          sound('decide');
          route();
          return;
        }
        var v = this.getAttribute('data-view');
        if (!v) {
          var tx = this.parentNode && this.parentNode.getElementsByTagName('span')[0];
          if (tx && this.selectedIndex >= 0) tx.innerHTML = esc(this.options[this.selectedIndex].text);
          sound('decide');
          return;
        }
        sound('decide');
        replaceCurrent(v, this.value);
      };
    }
    var archiveSearch = $('archive-search');
    if (archiveSearch) {
      var archiveTimer = null, archiveLast = archiveSearch.value;
      function updateArchiveInput() {
        clearTimeout(archiveTimer);
        archiveTimer = setTimeout(function () {
          if (archiveSearch.value === archiveLast) return;
          archiveLast = archiveSearch.value;
          ARCHIVE_QUERY = archiveLast;
          ARCHIVE_SEARCH_PAGE = 1;
          updateArchiveSearch();
        }, 200);
      }
      archiveSearch.oninput = archiveSearch.onkeyup = archiveSearch.onchange = archiveSearch.onblur = updateArchiveInput;
    }
    var s = $('search-in');
    if (!s) return;
    var t = null;
    var last = s.value;
    function upd() {
      clearTimeout(t);
      t = setTimeout(function () {
        if (s.value === last) return;
        last = s.value;
        var r = $('results');
        if (r) { r.innerHTML = searchResults(s.value); artKick(); }
      }, 250);
    }
    // the console's keyboard only fills the field when it closes: listen to change/blur too
    s.oninput = s.onkeyup = s.onchange = s.onblur = upd;
  }

  // ------------------------------------------------------------------ dialog
  function dialog(html, buttons) {
    dialogButtons = buttons || [{ label: T('ok'), primary: true }];
    // The NUS poll only refreshes its own progress dialog; it must not overwrite another one.
    $('dlg').setAttribute('data-nus', '0');
    $('dlg-text').innerHTML = html;
    var h = '';
    for (var i = 0; i < dialogButtons.length; i++) {
      h += '<a href="#" class="dbtn f' + (dialogButtons[i].primary ? ' primary' : '') + '" data-btn="' + i + '">' + esc(dialogButtons[i].label) + '</a>';
    }
    $('dlg-btns').innerHTML = h;
    $('dlg-back').style.display = 'block';
    $('dlg').style.display = 'block';
    dialogOpen = true;
    dialog.prevFocus = document.activeElement;
    var btns = $('dlg-btns').getElementsByTagName('a'), last = btns[btns.length - 1];
    try { last.focus(); } catch (e) {}
    sound('dialog');
  }
  var BANNED = false;
  function closeDialog() {
    if (BANNED) return;
    $('dlg-back').style.display = 'none';
    $('dlg').style.display = 'none';
    dialogOpen = false;
    var p = dialog.prevFocus;
    if (p && p.focus && visible(p)) { try { p.focus(); } catch (e) {} }
  }
  function pressDialogButton(n) {
    var b = dialogButtons[n];
    closeDialog();
    sound(b && b.primary ? 'decide' : 'back');
    if (b && b.fn) b.fn();
  }

  // ------------------------------------------------------------------ input
  document.onclick = function (e) {
    e = e || window.event;
    var el = e.target || e.srcElement;
    while (el && el !== document.body && !(el.className && hasClass(el, 'f'))) el = el.parentNode;
    if (!el || el === document.body) return true;
    if (el.tagName === 'INPUT' || el.tagName === 'SELECT') return true;
    if (dialogOpen && !isInDialog(el)) return false;
    activate(el);
    return false;
  };
  function isInDialog(el) { while (el) { if (el.id === 'dlg') return true; el = el.parentNode; } return false; }
  function inInput(e) {
    var t = e.target || e.srcElement;
    return t && (t.tagName === 'INPUT' || t.tagName === 'TEXTAREA' || t.tagName === 'SELECT');
  }

  // Controller shortcuts, like the original eShop: X = eShop Home, Y = My Menu, + = Balance, - = Search.
  function shortcut(name) {
    if (dialogOpen) return false;
    var id = { x: 'side-home', y: 'side-mymenu', plus: 'side-balance', minus: 'side-search' }[name];
    var el = id && $(id);
    if (!el) return false;
    report('shortcut:' + name, true);
    activate(el);
    return true;
  }
  // Key codes the console's browser may send for the GamePad buttons (and a PC keyboard for testing).
  var KEYS = { 88: 'x', 89: 'y', 80: 'plus', 77: 'minus', 187: 'plus', 107: 'plus', 189: 'minus', 109: 'minus', 171: 'plus', 173: 'minus' };
  var NAV_KEYS = { 13: 1, 37: 1, 38: 1, 39: 1, 40: 1, 8: 1, 27: 1, 9: 1, 16: 1, 17: 1, 18: 1 };
  document.onmousemove = document.ontouchstart = function () { if (parseHash().view === 'shot') shotWake(); };
  document.onkeydown = function (e) {
    e = e || window.event;
    var k = e.keyCode;
    if (inInput(e)) {
      if (k === 13 && (e.target || e.srcElement).tagName === 'SELECT') return true;
      if (k === 13) { (e.target || e.srcElement).blur(); if (parseHash().view === 'code') redeem(); return false; }
      return true;
    }
    if (parseHash().view === 'shot') {
      var hidden = $('viewer') && $('viewer').className === 'vw-hide';
      // D-pad left/right: with the buttons hidden it changes the picture (and they stay hidden);
      // with them shown it only moves the cursor, so you press the arrow buttons with A.
      if ((k === 37 || k === 39) && hidden) {
        var sp = String(parseHash().arg || '').split('|'), sn = (parseInt(sp[1], 10) || 0) + (k === 39 ? 1 : -1), si = byId[sp[0]];
        if (!si || !si.screens || sn < 0 || sn >= si.screens.length) return false;
        shotKeepHidden = true;
        replaceCurrent('shot', sp[0] + '|' + sn);
        sound('cursor');
        return false;
      }
      // Buttons shown: move between them ourselves (the applet's cursor does not jump the
      // whole screen width from the left arrow to the right one).
      if (k >= 37 && k <= 40) {
        shotWake();
        var vp = document.querySelector('#viewer .vw-prev'), vn = document.querySelector('#viewer .vw-next'),
            vc = document.querySelector('#viewer .vw-close'), cur = document.activeElement, to = null;
        if (cur === vp) to = k === 39 ? vn : k === 40 ? vc : null;
        else if (cur === vn) to = k === 37 ? (vp || vc) : k === 40 ? vc : null;
        else if (cur === vc) to = k === 39 ? (vn || vp) : k === 38 ? (vp || vn) : null;
        else to = vc || vp || vn;
        if (to) { try { to.focus(); } catch (e2) {} sound('cursor'); }
        return false;
      }
      if (k !== 8 && k !== 27) shotWake();
      if (k === 8 || k === 27) {
        shotWake(); // B: the first press (buttons hidden) shows them, the next one closes
        if (hidden && !shotBArmed) { shotBArmed = true; return false; }
        shotBArmed = true;
        sound('back');
        back();
        return false;
      }
      return true; // A and the rest keep working (Close, arrows)
    }
    if (KEYS[k] && shortcut(KEYS[k])) return false;
    // B (27) with nothing selected: press the side menu's Back button (not Close: closing has no shortcut)
    if (k === 27 && !dialogOpen && parseHash().view !== 'home') {
      var ae = document.activeElement;
      if (!ae || ae === document.body || !visible(ae)) {
        var sb = $('side-back');
        pressAnim(sb, back);
        return false;
      }
    }
    if (!NAV_KEYS[k]) report('key:' + k, true); // discover the console's codes
    return true;
  };
  // Internet Browser style GamePad object (window.wiiu.gamepad), if the applet has it.
  (function () {
    var gp = null;
    try { gp = window.wiiu && window.wiiu.gamepad; } catch (e) {}
    if (!gp || typeof gp.update !== 'function') return;
    report('gamepad-api', true);
    var BITS = { x: 0x2000, y: 0x1000, plus: 0x08, minus: 0x04 }, prev = 0;
    setInterval(function () {
      try {
        gp.update();
        var h = gp.hold || 0;
        var sx = gp.lStickX || 0, sy = gp.lStickY || 0, rx = gp.rStickX || 0, ry = gp.rStickY || 0;
        if ((sx * sx + sy * sy > 0.09 || rx * rx + ry * ry > 0.09) && parseHash().view === 'shot') shotWake();
        for (var n in BITS) if ((h & BITS[n]) && !(prev & BITS[n])) shortcut(n);
        prev = h;
      } catch (e) {}
    }, 80);
  })();

  // ------------------------------------------------------------------ boot
  function fit() {
    var w = window.innerWidth || 1280;
    if (w < 1270) document.documentElement.style.zoom = (w / 1280).toFixed(4);
  }

  // Original eShop-style loading screen: stays only until the page styles are ready (or
  // 900 ms at most), so the console never shows a blank white page while data loads.
  var BOOT_HIDDEN = false, BOOT_TIMER = null, BOOT_DEADLINE = 0;
  function hideBoot() {
    if (BOOT_HIDDEN) return;
    BOOT_HIDDEN = true;
    if (BOOT_TIMER) { clearTimeout(BOOT_TIMER); BOOT_TIMER = null; }
    var b = $('boot');
    if (b && b.parentNode) b.parentNode.removeChild(b);
    report('boot-hidden', true);
  }
  function forceCss() {
    var l = document.getElementsByTagName('link');
    for (var i = 0; i < l.length; i++) if (l[i].media === 'print') l[i].media = 'all';
    hideBoot();
  }
  function bootReadyCheck() {
    if (BOOT_HIDDEN) return;
    if (BOOT_TIMER) { clearTimeout(BOOT_TIMER); BOOT_TIMER = null; }
    var left = window.__cssLeft;
    if (left == null || left <= 0) { hideBoot(); return; }
    var now = new Date().getTime();
    if (!BOOT_DEADLINE) BOOT_DEADLINE = now + 900;
    var wait = BOOT_DEADLINE - now;
    if (wait <= 0) { forceCss(); return; }
    BOOT_TIMER = setTimeout(bootReadyCheck, Math.min(100, wait));
  }

  // ------------------------------------------------------------------ lazy images (home tiles, screenshots)
  // Only images near the viewport get their source; the others wait for the scroll listener,
  // so the home page does not fetch every banner at once.
  var LAZY_Q = [], LAZY_PEND = null, LAZY_TIMER = null, LAZY_LAST = 0;
  function lazyReset() {
    LAZY_Q = [];
    LAZY_PEND = null;
    if (LAZY_TIMER) { clearTimeout(LAZY_TIMER); LAZY_TIMER = null; }
  }
  // Each image without a source is kept in LAZY_PEND and measured only while it waits for the
  // load window; loaded images leave the list, so a scroll event does not walk the whole dom.
  function lazyScan() {
    if (!document.getElementsByClassName) return;
    if (!LAZY_PEND) {
      LAZY_PEND = [];
      var imgs = document.getElementsByClassName('lazy-img');
      for (var i = 0; i < imgs.length; i++) if (imgs[i].getAttribute('data-lazy') !== '1') LAZY_PEND.push(imgs[i]);
    }
    if (!LAZY_PEND.length) return;
    var left = [];
    for (var j = 0; j < LAZY_PEND.length; j++) {
      var el = LAZY_PEND[j];
      if (el.getAttribute('data-lazy') === '1') continue;
      var r = el.getBoundingClientRect ? el.getBoundingClientRect() : null;
      var measured = r && typeof r.width === 'number' && typeof r.height === 'number' &&
                     isFinite(r.width) && isFinite(r.height) && r.width + r.height > 0 &&
                     typeof r.top === 'number' && isFinite(r.top);
      // Old WebKit can report an empty rect for an image with no source yet; load it at once
      // instead of leaving a blank/broken image on the page.
      if (!measured || (r.top < 920 && r.bottom > -200)) {
        el.setAttribute('data-lazy', '1');
        LAZY_Q.push(el);
      } else left.push(el);
    }
    LAZY_PEND = left;
    lazyPump();
  }
  function lazyPump() {
    if (LAZY_TIMER) return;
    var n = 0;
    while (n < 3 && LAZY_Q.length) {
      var el = LAZY_Q.shift(), src = el.getAttribute('data-src');
      if (src) {
        if (el.tagName && el.tagName.toLowerCase() === 'img') el.src = src;
        else el.style.backgroundImage = "url('" + src.replace(/'/g, '%27') + "')";
        var artPath = artBasePath(src);
        if (artPath) { el.setAttribute('data-art-path', artPath); artKick(); }
      }
      n++;
    }
    if (LAZY_Q.length) LAZY_TIMER = setTimeout(function () { LAZY_TIMER = null; lazyPump(); }, 200);
  }
  if (window.addEventListener) window.addEventListener('scroll', function () {
    if (!LAZY_PEND || !LAZY_PEND.length) return;
    var now = new Date().getTime();
    if (now - LAZY_LAST < 120) return;
    LAZY_LAST = now;
    lazyScan();
  }, false);

  // ------------------------------------------------------------------ late artwork
  // While the artwork pack is still downloading, the server answers with the built-in
  // placeholder and serves real images from the already-verified part of the download as
  // chunks arrive. This watcher checks which artwork images on the screen are available now
  // (one small batched request) and reloads only those, so placeholders turn into the real
  // pictures without a page refresh. Once the full pack is ready every image is reloaded once.
  var ART_BUSY = false, ART_TIMER = null, ART_FULL = false, ART_DONE = false;
  var ART_CURSOR = 0, ART_SEQ = 0, ART_DELAY = 2000, ART_RESCAN = false;
  var ART_READY = {}, ART_OBSERVER = null, ART_EPOCH = null;
  var ART_SELECTOR = '[data-art-path], [data-src], img[src], video[poster], .pic[style], .pt-art[style], #title-header[style], [style*="archive-thumbs"], [style*="/ninja/art/"], [style*="/title-art/"]';
  function artBasePath(u) {
    u = String(u || '');
    if (u.indexOf('//') === 0) {
      var sl0 = u.indexOf('/', 2);
      u = sl0 < 0 ? '' : u.substring(sl0);
    } else if (u.indexOf('://') > 0) {
      var slash = u.indexOf('/', u.indexOf('://') + 3);
      if (slash < 0) return '';
      u = u.substring(slash);
    }
    var q = u.indexOf('?'); if (q >= 0) u = u.substring(0, q);
    var h = u.indexOf('#'); if (h >= 0) u = u.substring(0, h);
    if (u.indexOf('/ninja/art/') === 0) return /^\/ninja\/art\/[0-9a-fA-F]{16}\.jpg$/.test(u) ? u.toLowerCase() : '';
    if (u.indexOf('/archive-thumbs/') === 0) return /^\/archive-thumbs\/[0-9a-fA-F]{64}\.jpg$/.test(u) ? u.toLowerCase() : '';
    if (u.indexOf('/title-art/') === 0) return /^\/title-art\/[0-9a-fA-F]{64}\.(?:jpg|png)$/.test(u) ? u.toLowerCase() : '';
    return '';
  }
  function artBgUrl(bg) {
    if (!bg) return '';
    var m = /url\(['"]?([^'")]+)['"]?\)/i.exec(bg);
    return m ? m[1] : '';
  }
  function artElBase(el) {
    var tag = el.tagName ? el.tagName.toUpperCase() : '';
    var p = el.getAttribute ? el.getAttribute('data-art-path') : '';
    if (p) return artBasePath(p);
    if (tag === 'IMG') {
      var b = el.getAttribute ? artBasePath(el.getAttribute('src') || '') : '';
      if (b) return b;
    } else if (tag === 'VIDEO') {
      var bp = el.getAttribute ? artBasePath(el.getAttribute('poster') || '') : '';
      if (bp) return bp;
    }
    if (el.getAttribute) {
      var ds = el.getAttribute('data-src') || '';
      var bd = artBasePath(ds);
      if (bd) return bd;
    }
    var bg = el.style ? el.style.backgroundImage : '';
    return artBasePath(artBgUrl(bg));
  }
  function artSetEl(el, base) {
    var tag = el.tagName ? el.tagName.toUpperCase() : '';
    var src = base + '?a=' + (++ART_SEQ);
    if (tag === 'IMG') {
      if (el.getAttribute('data-src') != null) el.setAttribute('data-src', src); // the lazy loader must keep this URL
      el.setAttribute('src', src);
    } else if (tag === 'VIDEO') {
      el.setAttribute('poster', src);
    } else {
      if (el.getAttribute('data-src') != null) el.setAttribute('data-src', src);
      el.style.backgroundImage = "url('" + src.replace(/'/g, '%27') + "')";
    }
    if (!el.getAttribute('data-art-path')) el.setAttribute('data-art-path', base);
    el.setAttribute('data-art-ok', '1');
    el.removeAttribute('data-art-pending');
  }
  function artHasPending() {
    if (!document.querySelector) return true;
    try { return !!document.querySelector('[data-art-pending]'); } catch (e) { return true; }
  }
  function artSchedule(ms) {
    if (ART_DONE || ART_TIMER || PC_WEB || !PLUG) return;
    ART_TIMER = setTimeout(function () {
      ART_TIMER = null;
      if (ART_BUSY) { ART_RESCAN = true; return; }
      artScan();
    }, ms == null ? ART_DELAY : ms);
  }
  // New content (navigation, search results, video rows, MutationObserver) asks for a fresh
  // check soon instead of waiting for the backoff of an existing poll.
  function artTitlePending() {
    if (!document.querySelectorAll) return false;
    var els = document.querySelectorAll(ART_SELECTOR);
    for (var i = 0; i < els.length; i++) {
      if (els[i].getAttribute('data-art-ok') === '1') continue;
      var b = artElBase(els[i]);
      if (b && b.indexOf('/title-art/') === 0) return true;
    }
    return false;
  }
  function artKick(ms) {
    if (PC_WEB || !PLUG) return;
    if (ART_DONE) {
      // Title-page artwork is fetched on demand, also after the artwork pack was complete.
      if (!artTitlePending()) return;
      ART_DONE = false;
    }
    if (ART_BUSY) { ART_RESCAN = true; return; }
    if (ART_TIMER) { clearTimeout(ART_TIMER); ART_TIMER = null; }
    artSchedule(ms == null ? 50 : ms);
  }
  // Only DOM changes that add a pack-artwork element wake the watcher. Text updates such as
  // download percentages and queue counters must not cancel the retry backoff.
  function artHasArtNode(node) {
    if (!node || node.nodeType !== 1) return false;
    try {
      if (artElBase(node)) return true;
      if (node.querySelectorAll) {
        var list = node.querySelectorAll(ART_SELECTOR);
        for (var i = 0; i < list.length; i++) if (artElBase(list[i])) return true;
      }
    } catch (e) { return true; }
    return false;
  }
  function artObserve() {
    if (ART_OBSERVER) return;
    var MO = window.MutationObserver || window.WebKitMutationObserver;
    if (!MO || !document.body) return;
    try {
      ART_OBSERVER = new MO(function (mutations) {
        if (!mutations || !mutations.length) return;
        for (var i = 0; i < mutations.length; i++) {
          var added = mutations[i].addedNodes;
          if (!added) continue;
          for (var j = 0; j < added.length; j++) {
            var node = added.item ? added.item(j) : added[j];
            if (artHasArtNode(node)) { artKick(); return; }
          }
        }
      });
      ART_OBSERVER.observe(document.body, { childList: true, subtree: true });
    } catch (e) { ART_OBSERVER = null; }
  }
  function artScan() {
    if (PC_WEB || !PLUG) return;
    if (ART_DONE) {
      // render() calls artScan() directly; title-page artwork must wake the watcher on old
      // WebKit where no MutationObserver exists.
      if (!artTitlePending()) return;
      ART_DONE = false;
    }
    if (!document.querySelectorAll) return;
    if (ART_BUSY) { ART_RESCAN = true; return; }
    if (ART_TIMER) { clearTimeout(ART_TIMER); ART_TIMER = null; }
    var els = document.querySelectorAll(ART_SELECTOR);
    var map = {}, paths = [], i;
    for (i = 0; i < els.length; i++) {
      var el = els[i];
      if (el.getAttribute('data-art-ok') === '1') continue;
      var tag = el.tagName ? el.tagName.toUpperCase() : '';
      if (tag === 'IMG' && !el.getAttribute('src') && !el.getAttribute('data-src')) continue;
      // Lazy images join the watcher only after the lazy loader has selected their source.
      if (el.className && (' ' + el.className + ' ').indexOf(' lazy-img ') >= 0 && el.getAttribute('data-lazy') !== '1') continue;
      var base = artElBase(el);
      if (!base) continue;
      if (!el.getAttribute('data-art-path')) el.setAttribute('data-art-path', base);
      el.setAttribute('data-art-pending', '1');
      if (!map[base]) { map[base] = []; paths.push(base); }
      map[base].push(el);
    }
    if (!paths.length) {
      if (ART_FULL) ART_DONE = true;
      else if (!ART_OBSERVER) artSchedule(8000); // very old browser with no MutationObserver
      return;
    }
    var start = paths.length > 16 ? ART_CURSOR % paths.length : 0;
    var limit = paths.length < 16 ? paths.length : 16;
    var batch = [], k;
    for (k = 0; k < limit; k++) batch.push(paths[(start + k) % paths.length]);
    if (paths.length > 16) ART_CURSOR = (start + limit) % paths.length;
    var q = '/__wiiueshop__/art-ready?p=' + batch.join(',');
    var x = new XMLHttpRequest(), done = false;
    ART_BUSY = true;
    function finish(refreshed) {
      ART_BUSY = false;
      ART_DELAY = (ART_FULL || refreshed) ? 2000 : Math.min(ART_DELAY + 2000, 8000);
      if (ART_RESCAN) {
        ART_RESCAN = false;
        artSchedule(40);
        return;
      }
      if (ART_FULL) {
        if (!artHasPending()) { ART_DONE = true; return; }
        artSchedule(artTitlePending() ? 2000 : 80);
        return;
      }
      if (artHasPending()) { artSchedule(); return; }
      // Nothing is waiting for artwork on this page: stop polling. New artwork calls artKick()
      // through the MutationObserver or the view updates above.
      if (!ART_OBSERVER) artSchedule(8000);
    }
    var t = setTimeout(function () {
      if (done) return;
      done = true;
      finish(false);
    }, 4000);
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
        if (ART_EPOCH !== null && ART_EPOCH !== ep) {
          // The partial download restarted or was truncated: previously ready paths must be
          // checked again instead of being trusted by the page cache.
          ART_READY = {};
          epochChanged = true;
        }
        ART_EPOCH = ep;
      }
      var r = String(j.r || ''), refreshed = false;
      for (k = 0; k < batch.length; k++) {
        if (r.charAt(k) !== '1') {
          delete ART_READY[batch[k]];
          var failed = r.charAt(k) === '2';
          var isTitle = batch[k].indexOf('/title-art/') === 0;
          if (failed || (ART_FULL && !isTitle)) {
            // A permanently failed title image, or a path missing from the full pack: keep
            // the placeholder and stop polling it (a new scan would only queue it again).
            // Title-page images still downloading stay pending even when the pack is ready.
            var miss = map[batch[k]];
            if (miss) for (var z = 0; z < miss.length; z++) {
              if (miss[z].removeAttribute) miss[z].removeAttribute('data-art-pending');
              miss[z].setAttribute('data-art-ok', '1');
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
            // Verified in this download epoch before this element was created: its first
            // request already got the real image, so only mark it ready.
            list[m].setAttribute('data-art-ok', '1');
            list[m].removeAttribute('data-art-pending');
          } else {
            artSetEl(list[m], batch[k]);
          }
        }
      }
      finish(refreshed);
    };
    try { x.open('GET', q + '&t=' + new Date().getTime(), true); x.send(null); }
    catch (e) { clearTimeout(t); finish(false); }
  }
  function artWatch() {
    if (PC_WEB || !PLUG) return;
    // Run even when /ping says the full pack is ready: an image requested just before the
    // pack became ready may still hold a placeholder, and the one batched /art-ready answer
    // refreshes it once. After that the watcher stops (ART_DONE).
    artObserve();
    artScan();
  }

  // Opened for one program (Wara Wara Plaza / Miiverse "Nintendo eShop" button, or a game's
  // eShop link): ?scene=detail&dst_title_id=0005000010xxxx00. Like the original StartPageDispatcher:
  // demos map to the full game, system titles just open the top page.
  var JUMP = (function () {
    var q = {}, m = (location.search || '').replace(/^\?/, '').split('&');
    for (var i = 0; i < m.length; i++) {
      var k = m[i].indexOf('=');
      if (k > 0) q[m[i].substr(0, k)] = decodeURIComponent(m[i].substr(k + 1));
    }
    if (q.scene !== 'detail' || !q.dst_title_id) return null;
    var t = String(q.dst_title_id).toLowerCase();
    if (t.indexOf('00050002') === 0) t = '000500001' + t.substring(9, 14) + '00';
    return /^00050000[0-9a-f]{8}$/.test(t) ? t : null;
  })();
  var jumpGiveUp = null;
  function jumpTitle() {
    if (!JUMP) return;
    var id = JUMP, t = TITLES ? titleById[id] : null, i, it;
    if (!t && TITLES === null && !jumpGiveUp) return; // console titles not known yet
    JUMP = null;
    if (t) {
      // a catalogue title with the same name: open its store page (reviews, screenshots...)
      var nm = String(t.name || '').toLowerCase();
      for (i = 0; i < data.items.length; i++) {
        it = data.items[i];
        if (nm && String(it.name || '').toLowerCase() === nm) { go('title', it.id); return; }
      }
      go('game', id);
      return;
    }
    go('home');
    // after the hash change has re-drawn the page (that closes open dialogs)
    setTimeout(function () { dialog(esc(T('jump_none')), [{ label: T('ok'), primary: true }]); }, 300);
  }

  // Global The Wii U eShop content (apps, news and a notice for everyone, whatever store they use), read
  // through the plugin at /__global__/. Skipped when this store is the global site itself.
  function gpath(u) { return typeof u === 'string' && u.charAt(0) === '/' && u.indexOf('/__') !== 0 ? '/__global__' + u : u; }
  var GREV = '', GNOTICE = '', GNOTICE_COLOR = '#e05a00', GNOTICE_LOGO = false, GMAINTENANCE = false, GMAINTENANCE_UNTIL = 0;

  // Ticker of the global notice: the text crosses the bar from left to right in steps
  // (not a smooth scroll), forever.
  var tickX = null, tickTimer = null;
  function ticker() {
    if (tickTimer) return;
    tickTimer = setInterval(function () {
      var t = $('ticker-txt');
      if (!t) { tickX = null; return; }
      var w = t.offsetWidth, box = t.parentNode.offsetWidth;
      if (tickX === null || tickX > box) tickX = -w;
      t.style.left = tickX + 'px';
      tickX += 24;
    }, 220);
  }
  function newsSeen() {
    if (PLUG && GREV) api('/newsseen?rev=' + encodeURIComponent(GREV), function () {});
  }
  function loadGlobal() {
    var x = new XMLHttpRequest();
    try { x.open('GET', '/__global__/global.json?t=' + new Date().getTime(), true); } catch (e) { return; }
    x.onreadystatechange = function () {
      if (x.readyState !== 4) return;
      var g = null;
      if (x.status === 200) { try { g = JSON.parse(x.responseText); } catch (e) {} }
      report('global:' + (g ? 'ok' : 'http-' + x.status), true);
      if (g && g.news_rev) { GREV = g.news_rev; newsSeen(); }
      if (g) {
        if (g.exchange_rates && g.exchange_rates.base_code === 'USD' &&
            g.exchange_rates.rates && typeof g.exchange_rates.rates === 'object') {
          if (!FX_CACHE) { FX_CACHE = { rates: g.exchange_rates.rates, updated: String(g.exchange_rates.updated || '') }; setBalance(); }
        }
        GNOTICE_COLOR = /^#[0-9a-f]{6}$/i.test(g.notice_color || '') ? g.notice_color : '#e05a00';
        GNOTICE_LOGO = !!g.notice_logo_scroll;
        GMAINTENANCE = !!g.maintenance;
        GMAINTENANCE_UNTIL = Number(g.maintenance_until) || 0;
        route();
      }
      if (g && g.notice && !BANNED) {
        GNOTICE = String(g.notice).replace(/\s*\n\s*/g, '   \u00b7   ');
        if (parseHash().view === 'home') route();
      }
      if (!g || (g.site && data.site === g.site)) return;
      var i, n = 0, items = g.items || [];
      for (i = 0; i < items.length; i++) {
        var src = items[i];
        if (!src || !src.id || byId['g:' + src.id] || byId[src.id]) continue; // the store already has it
        var it = {}, k;
        for (k in src) if (src.hasOwnProperty(k)) it[k] = src[k];
        it.id = 'g:' + src.id;
        it.global = true;
        it.icon = gpath(it.icon); it.banner = gpath(it.banner); it.tile = gpath(it.tile);
        if (it.screens) { var sc = []; for (k = 0; k < it.screens.length; k++) sc.push(gpath(it.screens[k])); it.screens = sc; }
        if (it.download) {
          var d = {};
          for (k in it.download) if (it.download.hasOwnProperty(k)) d[k] = it.download[k];
          d.url = gpath(d.url);
          if (d.base) d.base = gpath(d.base);
          it.download = d;
        }
        data.items.push(it);
        byId[it.id] = it;
        n++;
      }
      var gf = g.featured || [];
      data.featured = data.featured || [];
      for (i = gf.length - 1; i >= 0; i--) if (byId['g:' + gf[i]]) data.featured.unshift('g:' + gf[i]);
      var gn = g.news || [];
      data.news = data.news || [];
      var seenNews = {};
      for (i = 0; i < data.news.length; i++) if (data.news[i]) seenNews[data.news[i].title + '|' + data.news[i].date] = 1;
      for (i = gn.length - 1; i >= 0; i--) { if (gn[i] && !seenNews[gn[i].title + '|' + gn[i].date]) { gn[i].global = true; data.news.unshift(gn[i]); } }
      var v = parseHash().view;
      if ((n || gn.length) && (v === 'home' || v === 'news' || v === 'title' || v === 'list')) route();
    };
    x.send(null);
  }

  function boot(json) {
    data = json || data;
    data.items = data.items || [];
    SEARCH_NORM = {};
    for (var i = 0; i < data.items.length; i++) {
      var it = data.items[i];
      if (!it.id) it.id = 'item' + i;
      byId[it.id] = it;
    }
    // Archived catalogue metadata (publisher, genre, release date, reliable prices).
    // Loaded in parallel with catalog.json; the pages refresh when it arrives.
    if (window.StoreMeta) StoreMeta.enrich(data.items);
    loadStoreMetaData();
    if (data.title) document.title = data.title;
    loadFx(false);
    setBalance();
    loadRates();
    applyLang();
    route();
    report('render-ok:' + data.items.length);
    loadGlobal();
    var helloSent = false;
    function hello() {
      if (helloSent) return;
      helloSent = true;
      var x = new XMLHttpRequest();
      try { x.open('GET', '/__wiiueshop__/hello?v=' + VERSION + '&lang=' + LANGS[LANG].id + ident() + '&t=' + new Date().getTime(), true); } catch (e) { return; }
      x.onreadystatechange = function () {
        if (x.readyState !== 4 || x.status !== 200) return;
        var j = null;
        try { j = JSON.parse(x.responseText); } catch (e) { return; }
        if (!j) return;
        if (j.banned) {
          BANNED = true;
          dialog('<b>' + esc(T('banned_title')) + '</b><br>' + esc(j.reason ? T('banned_reason', j.reason) : T('banned_text')), []);
          return;
        }
        if (j.notice && load('notice_seen', '') !== j.notice && !dialogOpen) {
          save('notice_seen', j.notice);
          dialog('<b>' + esc(T('notice_title')) + '</b><br>' + esc(j.notice).replace(/\n/g, '<br>'));
        }
      };
      x.send(null);
    }
    var tries = 0;
    function lookForPlugin() {
      tries++;
      findPlugin(function (j) {
        PLUG = j && j.v ? j : null;
        // Re-check the maintenance exception once the console account is known. The home page
        // is not re-rendered here (it would reset the lazy-loaded tiles and the scroll position).
        if (PLUG) { artWatch(); watchNus(); dmBootRecover(); dmKick(); if (parseHash().view !== 'home' || GMAINTENANCE) route(); }
        var langSynced = false;
        if (PLUG && PLUG.lang && hasLang(PLUG.lang)) {
          var prevPlugLang = load('plug_lang', '');
          if (langMigVer !== LANG_MIGRATION_VER || prevPlugLang !== PLUG.lang) {
            langMigVer = LANG_MIGRATION_VER;
            save('plug_lang', PLUG.lang);
            if (LANGS[LANG].id !== PLUG.lang) {
              setLang(PLUG.lang);
              save('lang', PLUG.lang);
              applyLang();
              langSynced = true;
            }
          }
        }
        if (PLUG) newsSeen();
        if (PLUG) loadRates();
        if (PLUG && (!FX_CACHE || !currencyRate(CURRENCY))) { FX_RETRY_AT = 0; loadFx(false); }
        if (PLUG || tries === 1) report('plugin:' + (PLUG ? JSON.stringify(PLUG) : 'none') + ':try' + tries);
        if (tries === 1 || PLUG) loadMii();
        if (PLUG || tries >= 3) hello();
        findPlugin.quiet = true;
        if (!PLUG) {
          if (tries < 40) setTimeout(lookForPlugin, 3000);
          return;
        }
        TITLES = null;
        if (JUMP) loadTitles();
        // a download that was already running (page reloaded)
        api('/status', function (st) {
          if (st && (st.state === 'connect' || st.state === 'download' || st.state === 'verify' || st.state === 'extract')) {
            var id = '';
            for (var k = 0; k < data.items.length; k++) { var dd = data.items[k].download; if (dd && (dd.pkg === st.file || dd.file === st.file)) id = data.items[k].id; }
            CUR = { id: id, state: st.state, got: st.got, total: st.total };
            monitor();
          }
        });
        var v = parseHash().view;
        // Scanning the SD can take several seconds and is only needed by pages
        // that display installed titles or storage/download state.
        if (v === 'downloads' || v === 'dl' || v === 'dlc' || v === 'game' || v === 'mymenu' || v === 'queue' || v === 'dlp') {
          scanSd(function () { refreshIf(['downloads', 'title', 'dlc']); });
        }
        if (langSynced || v === 'settings' || v === 'downloads' || v === 'dl' || v === 'dlc' || v === 'game' || v === 'mymenu' || v === 'queue' || v === 'dlp') route();
      });
    }
    lookForPlugin();
    // no plugin answering after 8 s: the program can't be checked, show the top page + notice
    if (JUMP) setTimeout(function () { if (JUMP && !PLUG) { jumpGiveUp = 1; jumpTitle(); } }, 8000);
  }

  // ------------------------------------------------------------------ store integration bridge
  // The archived metadata and styles are rendered directly by this page (no iframe).
  // window.WIIUESHOP_STORE stays as a small bridge for the catalogue, wish list, wallet,
  // navigation, and the existing NUS -> Download Management workflow.
  function storeNsForItem(id) {
    var m = window.StoreMeta && StoreMeta.meta(id);
    return m && m.ns ? Number(m.ns) : null;
  }
  function storeNormName(s) {
    return String(s == null ? '' : s).toLowerCase()
      .replace(/[\u2122\u00ae\u00a9]/g, '')
      .replace(/[\u2018\u2019\u02bc]/g, "'")
      .replace(/[\u2013\u2014]/g, '-')
      .replace(/\s+/g, ' ').replace(/^\s+|\s+$/g, '');
  }
  // Home tile -> item id of THIS store's catalogue (the regional catalogue /catalog.json).
  // The home tiles carry NSU ids that can differ between USA, EUR and JPN
  // (for example Mario Kart 8 is nus-1010ec00 in USA and nus-1010ed00 in EUR). Resolving
  // against the loaded catalogue keeps every tile opening an existing product page.
  function storeTileTarget(e) {
    if (!e) return null;
    // Original home tiles for the video archive open the Archived Videos browser.
    if (String(e.id) === '9813' || String(e.id) === '9600' || /^(archived\s+)?videos?$/i.test(String(e.name || '').replace(/\s+/g, ' ').replace(/^\s+|\s+$/g, ''))) {
      return { act: 'archive', arg: '' };
    }
    if (e.item && byId[e.item]) return e.item;
    if (e.ns) { var id = storeItemForNs(e.ns); if (id) return id; }
    var nm = storeNormName(e.name);
    if (nm) {
      for (var i = 0; i < data.items.length; i++) {
        if (storeNormName(data.items[i].name) === nm) return data.items[i].id;
      }
    }
    return null;
  }
  function storeItemForNs(ns) {
    ns = String(ns);
    if (window.StoreMeta && StoreMeta.itemForNsuid) {
      var id = StoreMeta.itemForNsuid(ns);
      if (id && byId[id]) return id;
    }
    for (var i = 0; i < data.items.length; i++) {
      if (String(storeNsForItem(data.items[i].id)) === ns) return data.items[i].id;
    }
    return null;
  }
  window.WIIUESHOP_STORE = {
    esc: function (s) { return esc(String(s == null ? '' : s)); },
    catalog: function () { return data.items; },
    meta: function (itemId) { return (window.StoreMeta && StoreMeta.meta(itemId)) || null; },
    label: function (k) { return T(k); },
    askInstall: function () { return !!(PLUG && PLUG.ask_install); },
    pid: function () { return PID; },
    user: function () { return (PLUG && PLUG.user) || ''; },
    mii: function () { return MII || null; },
    balance: function () {
      return { amount: money(WALLET.bal), currency: CURRENCY, raw_value: (WALLET.bal / 100).toFixed(2) };
    },
    wishlistNsuids: function () {
      var out = [];
      for (var i = 0; i < data.items.length; i++) if (wish[data.items[i].id]) {
        var ns = storeNsForItem(data.items[i].id);
        if (ns) out.push(ns);
      }
      return out;
    },
    setWishlistNsuids: function (ids) {
      var want = {};
      for (var j = 0; j < ids.length; j++) want[String(ids[j])] = 1;
      for (var i = 0; i < data.items.length; i++) {
        var id = data.items[i].id, ns = storeNsForItem(id);
        if (!ns) continue;
        if (want[String(ns)]) wish[id] = 1; else delete wish[id];
      }
      save('wish', wish);
      return true;
    },
    ownedNsuids: function () {
      var out = [];
      for (var i = 0; i < data.items.length; i++) {
        var id = data.items[i].id;
        if (!INST[id] && !ACQ[id] && !mine[id]) continue;
        var ns = storeNsForItem(id);
        if (ns) out.push(ns);
      }
      return out;
    },
    icon: function (ns) {
      var id = storeItemForNs(ns);
      return id && byId[id] && byId[id].icon ? byId[id].icon : '';
    },
    download: function (ns) {
      var id = storeItemForNs(ns);
      if (!id) {
        sound('error');
        dialog(esc(T('not_exist')), [{ label: T('ok'), primary: true }]);
        return;
      }
      sound('banner');
      startDownload(id); // NUS default: the existing Download Management handoff
    },
    sdOnly: function (ns) {
      var id = storeItemForNs(ns);
      if (id) nusSdOnly(id); // only shown when the ask_install setting is on
    },
    navigate: function (view, arg) {
      sound('decide');
      go(view, arg);
    },
    close: function () {
      if (parseHash().view === 'home') closeApp(); else back();
    }
  };

  applyLang();
  fit();
  $('loading').style.display = 'block';
  bootReadyCheck();
  loadStoreMetaData();
  loadCatalog(0);
  function loadCatalog(attempt) {
    var xhr = new XMLHttpRequest(), settled = false, timer;
    function finish(json, error) {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      if (!json && attempt < 2) {
        setTimeout(function () { loadCatalog(attempt + 1); }, 700 * (attempt + 1));
        return;
      }
      $('loading').style.display = 'none';
      boot(json);
      if (!json) dialog(esc(T('catalog_fail')), [{ label: T('ok'), primary: true }]);
    }
    timer = setTimeout(function () {
      if (settled) return;
      report('catalog-timeout:try' + (attempt + 1));
      finish(null, 'timeout');
      try { xhr.abort(); } catch (e) {}
    }, 12000);
    xhr.onreadystatechange = function () {
      if (xhr.readyState !== 4 || settled) return;
      if (xhr.status !== 200) {
        report('catalog-http:' + xhr.status + ':try' + (attempt + 1));
        finish(null, 'http');
        return;
      }
      var json = null;
      try { json = JSON.parse(xhr.responseText); } catch (e) { report('catalog-invalid:' + e.message); }
      finish(json, json ? '' : 'invalid');
    };
    try { xhr.open('GET', '/catalog.json?t=' + new Date().getTime(), true); xhr.send(null); }
    catch (e) { report('catalog-request:' + e); finish(null, 'request'); }
  }

  // Archived catalogue metadata and reliable prices (/catalog-store.json, embedded in the plugin).
  // One async request in parallel with catalog.json; no synchronous XHR.
  var STORE_SENT = false, STORE_ERROR = false;
  function loadStoreMetaData() {
    if (!window.StoreMeta || STORE_SENT) return;
    STORE_SENT = true;
    var x = new XMLHttpRequest();
    x.onreadystatechange = function () {
      if (x.readyState !== 4) return;
      var j = null;
      if (x.status === 200) { try { j = JSON.parse(x.responseText); } catch (e) { j = null; } }
      report('store-catalog:' + (j ? 'ok' : 'http-' + x.status), true);
      if (!j) { STORE_ERROR = true; refreshIf(['title', 'list']); return; }
      StoreMeta.setCatalog(j);
      StoreMeta.enrich(data.items);
      // The home page is only re-rendered when its home tiles are not there yet.
      if (parseHash().view === 'home' && !$('top01_01')) refreshIf(['home']);
      refreshIf(['title', 'list', 'search']);
    };
    try { x.open('GET', '/catalog-store.json?v=1', true); x.send(null); }
    catch (e) { STORE_ERROR = true; }
  }
})();
