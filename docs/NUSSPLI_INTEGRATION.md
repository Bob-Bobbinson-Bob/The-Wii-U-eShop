# NUSspli backend in The Wii U Eshop

This document is the technical report for the integration of
[NUSspli](https://github.com/V10lator/NUSspli) into this The Wii U Eshop fork: how each project works,
which NUSspli components were reused, how they were adapted to the plugin/Applet environment, what
was measured, and what could not be tested here.

Short version: **The Wii U Eshop stays the frontend; NUSspli's download and installation core runs inside
The Wii U Eshop plugin**, driven by the store's own JavaScript over the plugin's existing local HTTP
server. No separate application, no IPC to a second process, no simulated progress.

---

## 1. The two projects

### The Wii U Eshop (the fork base, GPLv3)

A **WUPS plugin** loaded by Aroma into the *Wii U eShop applet* process:

| Piece | File(s) | What it does |
| --- | --- | --- |
| Plugin entry | `src/main.cpp` | WUPS `WUPS_PLUGIN_NAME`, hooks installed right after `initial.oma` opens (so Inkay has already patched the applet's TLS), `wiiu-eshop.ini` on the SD card |
| Hooks | `src/main.cpp` | `FSOpenFile`/`FSOpenFileAsync`/`FSOpenFileEx`, `connect`, `socket_lib_init` and `socket_lib_finish` — when the applet opens its store URL, the plugin rewrites it in memory to `http://127.0.0.1:<port>/ninja/wood_index.html?…` |
| Local HTTP server | `src/local_server.cpp` | Serves the store's own HTML/JS/CSS out of `shop/` and implements a JSON API (`/nus/*`, `/status`, `/titles`, `/icon`, `/space`, …) that the store's JavaScript calls |
| Store frontend | `shop/ninja/js/eshop.js`, `i18n.js` | The whole The Wii U Eshop UI (~3,900 lines of ES5, 8 languages) |
| SD access | `src/sdfs.cpp` | Inside the eShop process wut's `fs:/` devoptab is **not** usable, so everything goes through `FSClient`/`FSCmdBlock` sessions (`SdSession`) |

Two consequences shaped the integration:

1. Every backend call is a **request on the local HTTP server**, because that is the only channel the
   store's JavaScript has.
2. The plugin lives inside a 32-bit console process with a limited heap and no filesystem
   devoptab; a backend must be **in-process, static-buffer based**, and use the FS API directly.

### NUSspli (the backend, GPLv3)

A standalone Aroma **application** (`wut`, GX2 + SDL menus) with:

| Piece | File(s) | What it does |
| --- | --- | --- |
| NUS protocol | `src/downloader.c`, `include/downloader.h` | `DOWNLOAD_URL "http://ccs.cdn.wup.shop.nintendo.net/ccs/download/"`, streaming GET with progress and cancel |
| Metadata | `src/file.c` `verifyTmd()`, `include/tmd.h` | Title ID / version / content table validation, H3 size (`getH3size`), certificate chain handling |
| Tickets | `src/ticket.c` | `generateTik()` (title key, fake ticket), `generateCert()` (certificate chain from the TMD/`cetk`) |
| Crypto | `src/crypto.c`, `src/util.c` | `Mocha_ReadOTP` → common key, MD5+PBKDF2-HMAC-SHA1 title-key derivation, AES-128-CBC |
| Installation | `src/installer.c` | `MCP_InstallTitleAsync`, MLC/USB target, error classification |
| Kernel patches | `src/cfw.c` | IOSU patches (only needed on consoles without signature patches) |
| Menus/UI | `src/menu/*`, `src/state.c` | Its own SDL application — **not** reused |

The parts that matter for a store are all UI-independent: everything except `cfw.c`, `menu/` and the
SDL glue is plain protocol/installation code.

---

## 2. Architecture of the fork

```
┌─────────────────────────── eShop applet process (Aroma plugin) ───────────────────────────┐
│                                                                                            │
│  shop/ninja/js/eshop.js  ──fetch──▶  local HTTP server (src/local_server.cpp)              │
│    "Destacar/Descargar"                 │  /nus/*  ─────▶  src/nus/nus_api.cpp             │
│    progress dialog, queue view          │                      │                           │
│    detail-page NUS block                │  /nus/* /status…      │  nus_job_start()          │
│                                         │  (already existed)   ▼                           │
│                                         │              src/nus/nus_job.cpp  (1 job thread) │
│                                         │                tmd → tik → cert → .app/.h3      │
│                                         │                      │                           │
│                                         │                      ├─ nus_net.cpp  (wut POSIX)│
│                                         │                      ├─ nus_tmd.cpp   (NUSspli  │
│                                         │                      │                  verifyTmd)│
│                                         │                      ├─ nus_ticket.cpp (generateTik│
│                                         │                      │                  /Cert)   │
│                                         │                      ├─ nus_crypto.cpp (OTP, key)│
│                                         │                      └─ nus_install.cpp (MCP)   │
│                                         │                                                    │
│                                        SD: install/nus-<tid>-v<ver>/  →  MCP  →  MLC / USB   │
└────────────────────────────────────────────────────────────────────────────────────────────┘
                                       │ plain HTTP (port 80)
                                       ▼
                       ccs.cdn.wup.shop.nintendo.net/ccs/download/<tid>/
```

* **In-process, no IPC.** An Aroma plugin and an Aroma application cannot share a process, and
  spawning NUSspli from the plugin would break the eShop applet's lifecycle (and would be "launching
  NUSspli", which the brief forbids). NUSspli's core is therefore **compiled into the plugin**.
* **One job at a time**, on its own thread with a 64 KB static stack, mirroring NUSspli's single
  downloader state machine. The store already serializes downloads (`/dl` works the same way).
* **Plain HTTP is correct here.** The NUS CDN is plain HTTP; NUSspli does not use TLS for it either,
  so the backend needs no certificate handling and does not depend on Inkay.
* **Signature patches are assumed.** The Wii U Eshop already requires Aroma/Mocha, so NUSspli's `cfw.c`
  IOSU patches are not included; installation uses `MCP_InstallTitleAsync`, the same MCP path the
  plugin already used for its own WUP packages.

---

## 3. Reuse map (what came from NUSspli, and where it lives)

| NUSspli | The Wii U Eshop fork | Notes |
| --- | --- | --- |
| `include/tmd.h` | `src/nus/nus_types.h` (`NusTmdHeader`, `NusTmdContent`, `NusTmdContentInfo`) | Same layout and offsets, `static_assert`ed; **big-endian accessors added** (§5) |
| `file.c: verifyTmd()` | `src/nus/nus_tmd.cpp: nus_tmd_parse()` | Same checks: content-count mirror, exact size (± `0x700` certs), TMD hash, content-table hash, per-content index/type/size; Teconmoon (all-zero hash) workaround kept |
| `titles.h: getH3size()` | `src/nus/nus_tmd.cpp: nus_h3_size()` | `ceil(size / 0x1000000D) * 0x14` |
| `titles.h: TID_HIGH_*` | `src/nus/nus_types.h: NUS_TID_HIGH_*`, `nus_tid_installable()` | Same classification; only games, demos, updates and DLC may be installed |
| `downloader.c` | `src/nus/nus_net.cpp` | Same URL scheme and streaming model; a streaming GET on wut's POSIX sockets instead of `curl`, `Range:` resume, 45 s idle timeout, `NUS_NET_HTTP404` so the caller can fall back to a generated ticket |
| `ticket.c: generateTik()` | `src/nus/nus_ticket.cpp: nus_ticket_generate_tik()` | Same ticket layout (incl. the DLC section at `0x98`), same NUS header in the signature field. `nus_ticket_build()` is the in-memory form; the ticket ID is fixed for a title instead of random |
| `ticket.c: generateCert()` | `src/nus/nus_ticket.cpp: nus_ticket_generate_cert()` | `cetk` path, the OS title's default XS certificate at `0x350`, and the random-chain fallback |
| `crypto.c`, `util.c` | `src/nus/nus_crypto.cpp` | `Mocha_ReadOTP` common key, title-key derivation (MD5 salt + PBKDF2-HMAC-SHA1, 20 iterations), AES-128-CBC wrapping via mbedtls |
| `installer.c` | `src/nus/nus_install.cpp` | `MCP_InstallTitleAsync`, MLC/USB, uninstall-before-reinstall, MCP progress, same error classes |
| `state.c` job state | `src/nus/nus_job.cpp` | Single job, phases, cancel, resume, cleanup |
| `gtitles.c` (title-key DB) | `src/nus/nus_gtitles.cpp` | The generated table, ported as a sorted 188-entry array (142 titles with an alternative password, 46 that NUSspli lists without a usable key). Titles not in the table use the keygen default `mypass`, exactly like NUSspli's `unkEnt` |
| `src/cfw.c` | **not included** | See above: signature patches are already assumed by The Wii U Eshop |
| `src/menu/*`, SDL UI | **not included** | The Wii U Eshop's UI replaces it |

Nothing in NUSspli's *protocol* was reimplemented from scratch: the TMD validator, the H3 math, the
ticket/certificate builders, the key derivation and the MCP install sequence are ports of the
original code with the UI calls removed.

---

## 4. Backend interface

All endpoints live on the plugin's existing local server (same origin as the store) and return JSON.

### `GET /nus/info?tid=<16 hex>`

Fetches and validates `title.tmd` for the title and reports what the NUS offers.

```json
{"ok":1,"tid":"0005000010101c00","ver":16,"type":256,"contents":18,
 "app":1816199168,"h3":280,"size":1816199448,"tmd":5476,
 "avail":1,"installed":0,"inst_ver":0,"dev":"","installable":1}
```

`ok:0` carries `err` (`not-available`, `tmd`, `net`) and a `why` hint.

### `GET /nus/download?tid=…&to=usb|mlc&install=1&keep=0&key=<key>&ver=<n>`

Starts the job and returns immediately (`{"ok":1}` or `{"ok":0,"err":"busy"}`). `key` accepts a
NUSspli key name (`mypass`, `nintendo`, `test`, `1234567890`, `Lucy131211`, `fbf10`, `5678`,
`1234`, `none`) or a raw 32-hex title key.

### `GET /nus/system?tid=…&to=usb|mlc&key=<key>&ver=<n>`

**Current behaviour (2026-12-28, run 29 build):** the handoff described below is wired and
works through the Download Management: **Send to Download Management** is the main title-page
button of every NUS title (every Download / Update button of a NUS title also runs it) and
`/nus/system` runs `job_system()` -> `nus_system_handoff()`. The **Remove from Download
Management** and **Download and install** buttons are removed. The **Download to SD only**
option (`/nus/download?...&install=0`, files to `sd:/install`, nothing installed) shows on a NUS
title page only when **Settings -> Downloads -> Download to SD option** (`ask_install=1` in
`wiiu-eshop.ini`) is on. Route: before
`RegisterTitlePackageTask` the handoff removes a task of the same title from the list (105-0583
guard), reads both EC objects (the primary one at `*(0xE23086A4)` and the one the nup wrappers
take from `*(0xE23085D0)` = nupObj + 0x58), sets the connected flag (+0x3ea = 1, +0x3eb = 0)
through Mocha and writes Nintendo's real service URLs into the EC object's URL buffers
(+0x990 ECS, +0xa90 IAS, +0xb90 CAS, +0xc90 NUS, +0xe90 / +0x1090 content prefixes) and points
the eight URL fields (+0x970..+0x98c) at them: `https://ecs.wup.shop.nintendo.net/ecs/services/ECommerceSOAP`,
`https://ias.wup.shop.nintendo.net/ias/services/IdentityAuthenticationSOAP`,
`https://cas.wup.shop.nintendo.net/cas/services/CatalogingSOAP`,
`https://nus.wup.shop.nintendo.net/nus/services/NetUpdateSOAP` and the content prefix
`http://ccs.cdn.wup.shop.nintendo.net/ccs/download` (plain HTTP). The register call then builds
`<prefix>/<tid>/tmd.<version>?deviceId=..&accountId=..` from +0x984 and NIM's worker builds
`<prefix>/<tid>/<cid>` and `<cid>.h3` from +0x980, so NIM fetches the TMD, the contents and the
hash files from Nintendo NUS for every title and installs the task (console run 27: Mutant
Mudds Super Challenge downloaded and installed from the Download Management). No result masks
and stock NIM error codes: the debug server on the PC (`tools/fake_ecs_server.py`, runs 24-27)
and the diagnostic -4069 / -4004 error-code labels of runs 25-26 are not used any more. On a failed
register the tasks are listed again before `Finalize`; after a good register the task state is
followed for 45 s. `ec_probe()` logs the EC object and the URL pointers before and after the
register call. See `docs/IOSU_NIM_NOTES.md` ("Run 22 build" to "Run 28 build"). `105-0955`
(`sys-gone`) now only means Nintendo NUS really has no such file. `GET /nus/system?tid=…&remove=1`
still calls `nn::nim` (remove).

Hands the title to the Wii U Download Management (NUSspli PR #500, `src/nus/nus_system.cpp`). The
job fetches `title.tmd`, takes the public ticket from `cetk` when there is one and otherwise builds
a ticket with `nus_ticket_build()`, mounts the SLC ticket store (`/dev/slc01` -> `/vol/slc` with
Mocha/FSA), appends the ticket to the console's bucket only when the title has none (makes the
bucket folder `apps/<4 hex>/` when it is missing, mode 0x660; backup on SD in
`wiiu/wiiu-eshop/tickets`, verify with the bucket walk, restore on failure), then calls
`nn::nim::Initialize`, `RegisterTitlePackageTask(config, NULL, 0)` and `Finalize` with the config
NUSspli PR #500 found on a 5.5.5E console. Before that, `nim_icon_host_fix()` and
`nim_shop_host_fix()` read the nim-boss URL strings Inkay patches with `Mocha_IOSUKernelRead32`
and write Nintendo's hosts back wherever Inkay put a dead Pretendo host; other text is left
alone. Icon hosts (IOSU `0xE22AB2D8`, `0xE22AB318`, `0xE22AB358`, `0xE22AB398`, 105-1017):
`idbe-wup.cdn.nintendo.net` / `idbe-ctr.cdn.nintendo.net`. Shop hosts (13 slots, 105-0229
`EC_CONNECT`): the eight `*.wup.shop.nintendo.net` hosts (`0xE2282DB4`, `0xE22830A0` ECS,
`0xE22830E0` NUS, `0xE2281964`, `0xE22819B4` tagaya, `0xE2282550`, `0xE2282584`, `0xE22825B8`
pushmo/pushmore) and the five `*.c.shop` SOAP slots (`0xE22B3EF8` ECS base, `0xE22B3F30` ECS,
`0xE22B3F70` IAS, `0xE22B3FBC` CAS, `0xE22B3FFC` NUS). Each `*.c.shop` slot names two Nintendo
candidates: the 3DS-style `*.c.shop.nintendowifi.net` URL and the Wii U
`*.wup.shop.nintendo.net` URL of the same service. The repair checks the bytes behind Inkay's
NUL before it writes and writes the candidate whose tail matches (for the `*.c.shop` strings
`SOAP\0` / `.net\0` of the 3DS-style URL or `AP\0` / `et\0` of the wup URL; for the other
slots the rest of the Nintendo URL, e.g. `/latest_version\0` at `0xE2281964` and `u\0` at the
two pushmo slots `0xE2282584` / `0xE22825B8`, whose originals use `https://`). A slot with
other bytes is left alone, logging `nus-system: url slot <address> tail|cur <hex>`; its address
and bytes (`<addr4>:tail <hex>`, `<addr4>:cur <hex>`, `:read`, `:write`) go in the diag log (an
older build put them in the error note, run 5: `105-0229 shop server unreachable (shop host 10
repaired, 0 already, 3 unknown [...])`). Inkay can stay on for a Pretendo account (the icon
repair and all 13 shop repairs are console-tested: runs 4 and 5 repaired 10 of the 13 slots,
the run 5 diag log gave the true originals of the three unknown `*.wup.shop` slots, and run 6
reported `13 repaired, 0 already, 0 unknown`), and the repair lasts until the next boot. It does
not make the handoff work with a Pretendo account: see the `105-0229` note below.
Build `3b3ab7…` (run 7) called the extra `nn_nim` exports `GetAccountId`,
`IsECommerceInfrastructureStandbyMode` and `UnregisterECommerceAccount` after a `105-0229`
failure and registered again; the console froze (state `system`; no SD note, no new diag file).
Those calls are removed again and run 8 (`92a511…`) did not freeze: the handoff makes only the
NUSspli PR #500 calls (`Initialize`, `ResultError`, `RegisterTitlePackageTask`, `Finalize`), so
the freeze came from the removed calls, not from the SD writes or the probe. Run 8 showed the
`105-0229` dialog again, 22 s after `Initialize`, and all five probes connected (`net ecs.wup+
ias.wup+ ecs.c+ ias.c+ account+`). On `105-0229`, `shop_probe()` checks DNS
and TCP port 443 from the eShop process to `ecs.wup.shop.nintendo.net`,
`ias.wup.shop.nintendo.net`, `ecs.c.shop.nintendowifi.net`, `ias.c.shop.nintendowifi.net` and
`account.pretendo.cc` (`nus_net_tcp_probe()`, 2 s each) and the note has `net ecs.wup+ …` (`+`
connected, `d` no DNS, `-` connect failed or timed out); the shop host counts follow. At every
job failure and at the end of the handoff the job writes the whole note to
`wiiu/wiiu-eshop/wiiu-eshop-note.txt` (`tid:`, `ver:`, `time:`, `err:`, `msg:` lines; the `msg` line is the
text the error dialog shows) and copies the diag text to `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` through its
open SD session (`diag_snapshot()` in `src/sdfs.cpp`, called by `save_note_diag()`), before the
store gets the result; `set_err()` also logs each failure as `nus-job: fail <err>: <msg>`.
Inside the handoff, `diag_flush()` calls `diag_snapshot()` at marks (before and after
`Initialize`, the register call and `Finalize`, and before each probe host), so a freeze shows
the last step on the card. The build after run 8 added a URL capture for the register call (13
shop slots pointed at the plugin's own HTTP server); run 9 (`5e8c3f6d…`) showed that the
plugin's self-test POST arrived but NIM's EC client sent no request to these slots during the
register call, and `105-0229` stayed. The capture is removed again. The build after run 9
(`10c6560d…`) repaired the icon and shop hosts when the eShop opens `initial.oma`; run 10
showed the handoff then saw `0 repaired, 13 already Nintendo`, but `105-0229` stayed, and a
second press failed with `SLC mount failed: MOCHA_RESULT_ALREADY_EXISTS (-4)`. The build after
run 10 (`27da84ff…`) repairs the hosts at Wii U Menu start (`ON_APPLICATION_START`), at the
eShop's first `socket_lib_init`, at `initial.oma` open and in the handoff
(`nus_system_early_host_fix()` logs `nus-system: <when> icon host: …` / `<when> shop host: …`;
`nus-system: before eShop: …` repeats the results of the calls before the eShop open after the
`diag_reset()`), keeps the SLC store mounted for the eShop process
(`MOCHA_RESULT_ALREADY_EXISTS` = already up; the `/dev/mocha` handle is still closed on every
exit), and on a `105-0229` failure scanned the strings/data/heap part of IOS-NIM-BOSS memory
for `pretendo.cc` copies. Run 11 showed that the first `Mocha_IOSUMemoryRead()` call never
returned on this console (the job thread stayed in `system`; the page said "Adding to Download
Management…" forever), so the scan is removed; the plugin does not use `Mocha_IOSUMemoryRead()`
any more. The Menu-start repair worked (run 11: `before eShop: menu start: icon 4 repaired, 0
already, 0 unknown; shop 13 repaired, 0 already, 0 unknown`, then `0 repaired, 4/13 already`),
the ticket was present, `nn_nim Initialize` succeeded and `RegisterTitlePackageTask` still
answered `105-0229` (11 s). The build after run 11 (`bd9f4fad04c517c65e43ba6d53202ce1`,
7,246,680 bytes) gives an error after 60 s in the `system` state (`nus_job_status()` reports
`state: "error"`, `err: "sys-timeout"`, store text `nus_err_sys_timeout`; `handle_system_remove()`
refuses while the job thread exists) and, with `iosu_syslog=1` in the ini (off by default),
starts Mocha's TCP syslog server at Wii U Menu start and in the handoff
(`nus_system_syslog_start()`, `Mocha_StartTCPSyslogLogging(false, 0)`; log `IOSU syslog over
TCP: start 0`, diag `nus-system: IOSU syslog over TCP -> 0`): a PC sends the UDP beacon `WIIU_TCP_SYSLOG_BEACON_V1`
to console port 4445, listens on TCP 7965 and gets the IOSU syslog (NIM, EC, NSEC), sending a
`0x00` byte about every second. Not yet console-tested (run 12). The Wii U Menu also writes `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` when it gets the
screen back (`save_eshop_files()`). The handoff left the download and install to the system; the plugin
downloaded nothing. (The `system` state and `"system": 1` of `/nus/status` are part of the
handoff again.)
Errors: `sys-slc`, `sys-ticket`, `sys-plant`, `sys-nim`, `sys-registered` (105-0583),
`sys-timeout` (no answer from the Download Management after 60 s),
`sys-installed` (105-0601), `sys-gone` (105-0955), `sys-icon` (105-1017, icon server not
reachable; `msg` carries the repair counts `N repaired, N already, N unknown [detail]`),
`sys-shop` (105-0229, NIM's eShop connection failed: all shop servers answer; most likely NIM
needs the console's Nintendo Network ID eShop account and a Pretendo account has none; `msg` says
so, and the shop repair counts, unknown slot bytes and probe results are in the diag log),
`sys-refused` (other 105-xxxx, with the code in `msg`) and `sys-nodev` (a USB target with no
USB storage: refused in `job_system()` before the ticket fetch and nn::nim; run 20).

Note on `105-0229` (`EC_CONNECT`, strong evidence, not proven): runs 10-12 showed that the 13
shop slots hold Nintendo's hosts from Wii U Menu start, that all five probes connect and that NIM
sends no HTTP request to the 13 slots before the error. NUSspli PR #500 worked with a Nintendo
Network ID user and Inkay off; on this console a Pretendo account (PNID) is the only account, so
the handoff most likely fails at this step. The direct NUS install does not use NIM's eShop connection and works with Inkay on. See
`docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md` §5 run 12.

`GET /nus/system?tid=…&remove=1` removes the title's task from the Download Management again
(`GetNumTitlePackages`, `ListTitlePackagesStatically`, `GetTitlePackageInfos`,
`UnregisterTitlePackageTask(packageId)`; the package ID is found by the title ID at the start of
its 0x50 byte info block). It answers `{"ok":1}` or `{"ok":0,"err":…,"msg":…}` with `sys-nim`,
`sys-not-in` (105-0259 / no task) or `sys-refused`. Run 29 removed the store's **Remove from
Download Management** button; the endpoint remains.

### `GET /nus/status`

```json
{"state":"download","phase":"app","tid":"0005000010101c00","ver":16,
 "got":1048576,"total":1816199448,"contents":21,"current":4,
 "igot":0,"itotal":0,"usb":1,"file":"00000010.app","err":"","msg":""}
```

`state` is `idle`, `info`, `download`, `install`, `canceling`, `cancelled`, `done` or `error`;
`phase` is `tmd`, `tik`, `cert`, `app`, `h3`, `install` or `cleanup`. `igot`/`itotal` are MCP's
install progress (0‑1000 based, scaled from `MCP_InstallGetProgress`).

### `GET /nus/cancel`

Cancels while the job is in `info`/`download`; the worker stops at the next chunk and reports
`cancelled`. Not cancellable during `install` (MCP cannot be interrupted safely), which returns
`{"ok":0,"err":"not-cancellable"}`.

### `GET /nus/installed?tid=<16 hex>`

`{"ok":1,"installed":1,"ver":16,"dev":"usb"}` — straight from MCP's title list.

### `GET /nus/version`

`{"ok":1,"backend":"nusspli","v":"1.5.11","host":"ccs.cdn.wup.shop.nintendo.net","port":80,"otp":1}`
— `otp` reports whether the console's OTP (common key) could be read, which is what ticket
generation needs. The plugin's server is loopback-only (`127.0.0.1:8571` on the console), so this
endpoint is reachable from the console's own store page, not from a PC.

`/ping` was extended with `"nus":1,"nushost":"…"` so the store can tell whether the plugin has the
backend at all (a plugin built from the upstream project does not).

---

## 5. What had to change, and why

1. **Byte order.** NUS structures are big-endian and NUSspli reads them natively on the
   big-endian console. The port converts explicitly (`nus_rd16/32/64`, `nus_wr16/32/64` in
   `src/nus/nus_types.h`) so the identical code is correct on the console *and* in the host test
   harness. Without this, the parser silently read `num_contents` as `0x4A00` in the host build —
   exactly the bug the harness caught.
2. **Transport.** NUSspli downloads with `curl` (`curl_easy_*`, write callbacks, `CURLOPT_RANGE`).
   The plugin cannot link its curl build, so `nus_net.cpp` is a small streaming GET on wut's
   POSIX socket layer (`<sys/socket.h>`, `select`, `close`, `getaddrinfo` — The Wii U Eshop's own hooks
   pass these through, and the backend thread is registered so the hooks ignore it). Same
   semantics: byte-range resume, exact-length verification, idle timeout, cancellation, and
   bounded `3xx` following (`CURLOPT_FOLLOWLOCATION` there, 4 hops here) with the `Range` header
   re-sent to the new target.
3. **Filesystem.** NUSspli uses `coreinit` file handles through its `openFile()` helpers and its own
   `/vol/app_sd` mount. Inside the eShop applet the `fs:/` devoptab is not available, so everything
   goes through The Wii U Eshop's `SdSession`/`sd_*` API (`src/sdfs.h`). `sd_write_small()` is limited to
   `0x2000` bytes, hence the chunked `write_whole()` for `title.tmd`.
4. **No UI.** NUSspli's `debugPrintf`, menus and message boxes became `set_err()` codes and a
   `msg` string, which the store renders in its own dialogs and in the download queue page.
5. **Staging folder.** NUSspli names it `"<name> [<tid>] v<ver>"`; the frontend has no folder name to
   hand over, so the backend uses `install/nus-<tid>-v<ver>/` under the same `install/` root that
   The Wii U Eshop's WUP installer already uses.
6. **Title keys.** NUSspli ships a generated table (`gtitles.c`) that says *which* keygen password
   each title uses, so the user never types a key; titles it does not list fall back to `mypass`.
   That table is compiled in here (`src/nus/nus_gtitles.cpp`, 188 entries, recovered from a NUSspli
   fork that commits the generated file because the generator host does not answer from this
   network). A catalogue entry can still override it with `download.key` (a password name or a
   raw 32-hex title key). The 46 titles NUSspli marks as having no derivable key are kept as
   `NUS_KEY_UNKNOWN` and fail with an explicit `err:"key"` instead of writing a wrong ticket.
7. **On a `cetk` 404** the backend does what NUSspli does: builds the ticket itself and then the
   certificate chain from the TMD's certificates. A generated ticket has no `cert3` at offset
   `0x350`, so it borrows the XS certificate from the OS title's cetk
   (`000500101000400a/cetk`, 0x300 bytes at 0x350) exactly like NUSspli's `getDefaultCert()`;
   only when that fetch fails does it fall back to a random chain. MCP needs `title.tik` +
   `title.cert` next to the contents.

---

## 6. Obstacles found (and how they were resolved)

| Obstacle | Resolution |
| --- | --- |
| A plugin cannot link an application's `main()`/SDL loop | Only the protocol/installation modules are compiled into `src/nus/`; no NUSspli UI code is linked |
| `curl` is NUSspli's transport | Replaced with a streaming client on wut's POSIX sockets, same protocol behaviour |
| `fs:/` devoptab unusable in the applet | All file I/O via `SdSession`/`sd_*` |
| NUS data is big-endian | Explicit accessors, verified on real TMDs (§7) |
| The key database generator (`napi.v10lator.de`) does not answer from this network | The generated `src/gtitles.c` was taken from a NUSspli fork that commits it, compiled into the plugin, and is diffed back against that file by `tools/nus_probe/keys_check.sh` |
| `MCP_InstallTitleAsync` needs `title.tmd`, `title.tik`, `title.cert` + `.app`s in one folder | Job writes all of them into `install/nus-<tid>-v<ver>/` before installing; The Wii U Eshop's existing Mocha `wiueshop_nus` mount fallback is reused when `/vol/external01` is not mapped. The contents are requested from the CDN as `…/<tid>/<content id>` (no extension) and stored locally as `<content id>.app`, the name MCP looks for. |
| A `.app` suffix on the request | The CDN answers `401 Unauthorized` to `…/<tid>/<content id>.app`, which surfaced as "the NUS refused the download" for every title. Only `.h3` keeps its suffix (`…/<tid>/<content id>.h3`). Confirmed against the live CDN: `00000000` → 200, `00000000.app` → 401, `00000003.h3` → 200. `tools/nus_probe/net_test.sh` now asserts this. |
| Console-space check before a 20 GB game | `nus_free_space()` (FS free-space query for `/vol/storage_mlc01` / `/vol/storage_usb01`) and a refusal with `err:"space"` |

---

## 7. What was verified here, and how

There is **no Wii U attached to this machine**, so nothing was run on a console. The machine also
started without devkitPPC; the cross-build in §7e was done later in Docker. Everything below was
measured on the host, against the **live NUS CDN**, with the real backend source:

**a. Type/syntax check of the whole backend** — `tools/nus_syntax/check.sh`
Every `src/nus/*.cpp` compiles (`-fsyntax-only`, `-Wall -Wextra`) against stub declarations of the
console APIs (`coreinit`, `mocha`, `mbedtls`; the transport uses the host's socket headers). This is a syntax/type check, not a link
against the real SDK, but it did catch two real defects (a wrong function name and a `bool`/`uint8_t`
mismatch) plus the byte-order bug below.

**b. Live protocol test** — `tools/nus_probe/run.sh` (uses `src/nus/nus_tmd.cpp` + `src/sha256.cpp`
as-is):

```
$ tools/nus_probe/run.sh 000500101000400a --content 0
title 000500101000400a  installable=0
  tmd  HTTP 200, 8164 bytes
  parsed ok: tid=000500101000400a ver=15848 type=256 contents=74 app=23567057 h3=0 total=23567057 tmd=8164
  cetk HTTP 200, 2640 bytes
  content 0 cid=00001322 size=4400 hashed=0 …
  content[0] HTTP 200: 4400 bytes (tmd says 4400) SIZE MATCH
```

* Four real titles parsed correctly (eShop applet `000500101000400a`, a retail game
  `0005000010101c00`, its update `0005000e10101c00`, and `0005000010112900` with 44 contents /
  19.8 GB): title ID, version, content count, per-content id/type/size, total sizes.
* `nus_tid_installable()` classifies them as expected (system applet `0`, games/updates `1`).
* **H3 size math verified against the server**: for every hashed content the downloaded `.h3`
  length equals `nus_h3_size(size)` across 1, 2, 3, 4 and 5 blocks (20/40/80/100 bytes), and the
  `.h3` is only requested when the content's `HASHED` flag is set (unhashed contents 404, as in
  NUSspli).
* A **whole content was downloaded** (4400 bytes) and its length matched the TMD's size field
  exactly. The probe uses its own small HTTP client; the production `src/nus/nus_net.cpp` is
  exercised separately by `tools/nus_probe/net_test.sh`:
* **Production transport** — `tools/nus_probe/net_test.sh` builds the real `src/nus/nus_net.cpp`
  for the host and hits the live CDN. Measured: 200 with 2640 bytes matching `Content-Length`;
  404 reported as `NUS_NET_HTTP404`; `Range: bytes=1000-` answered 206 with 1640 bytes matching
  the tail of the full body; cancel reported `NUS_NET_CANCELLED` before the body. It also fetches a
  real content (`…/00050000101B9B00/00000000`, 32768 bytes, byte length checked against the TMD),
  asserts that the `.app` form of the same URL is a `401`, and that a hashed content's `.h3` is
  `…/00000003.h3` (20 bytes). It also starts a local 302 server (`tools/nus_probe/redirect_server.py`)
  that forwards to the real CDN: the transport follows the redirect and gets the 32768-byte body,
  and a self-redirecting `/loop` gives up with `NUS_NET_HTTP` instead of spinning. This exercises
  the parse, resume, redirect and cancellation paths the store uses (host POSIX sockets, not wut's
  on the console). All **11 contents and 7 `.h3` files** of
  `00050000101B9B00` were then downloaded with the job's URL scheme and matched the TMD's sizes
  (50,167,808 bytes), and `0005000010162D00` (107 contents, 3,044,474,880 bytes) answers `206` to a
  range request on every content the job asks for.
* `cetk` behaves as NUSspli expects: present for some titles (2640 bytes), `404` for others, which
  is the case that triggers ticket/certificate generation.

**c. Title-key table** — `tools/nus_probe/keys_check.sh`
The compiled table is emitted in order, checked sorted, every entry is found again by the binary
search, a title that is not listed falls back to `mypass`, and a `diff` against NUSspli's generated
`src/gtitles.c` is **empty** (188 entries: 142 alternative passwords, 46 "no usable key").

The derivation itself was checked against the CDN on the two retail titles used for the URL test
(both have **no `cetk`**, so they are exactly the generated-ticket case). Recomputing
`nus_crypto.cpp`'s keygen (MD5 of the keygen secret + title id bytes 1..7, then PBKDF2-HMAC-SHA1,
20 iterations) and decrypting a content with it (AES-128-CBC, IV 0, as IOSU does): with `mypass`
`00050000101B9B00` content 3 is 95% zero padding and `0005000010162D00` content 0 is 29% zeros,
while `test` and `nintendo` give uniformly random bytes (0.4% zeros). So the fallback password is
the right one for both titles and a ticket generated for them carries the real title key.

**d. Frontend** — `node --check shop/ninja/js/eshop.js` and `i18n.js` both pass (ES5 syntax, so the
applet's JavaScript engine is not given anything it cannot parse).

**e. Console cross-build** — `make` against devkitPPC 16.1.0 (a devkitPro Docker toolchain, WUPS
0.9.1, WUMS 0.3.6, libmocha 1.0.0, libnotifications 1.0.0, libkernel 1.1.0) links the real
`wiiu-eshop.elf` and writes `wiiu-eshop.wps` (about 727 KB). `powerpc-eabi-nm` finds `nus_net_get`,
`nus_job_start`, `nus_install_title` and `NUSrng`; the ELF's strings include `/nus/` and
`nus_host`. This proves the backend compiles and links against the real Wii U SDK and libraries;
it is still not a hardware test.

---

## 8. Not verified (and why)

| Item | Status |
| --- | --- |
| Building `wiiu-eshop.wps` | **Done.** Cross-built with devkitPPC 16.1.0 in Docker (§7e). The upstream v1.4.5 release binary does not contain this backend; use a build from this tree. |
| Applet redirection, store navigation, animations | Unchanged code paths; not re-tested on hardware here |
| A real download + MCP installation on a console | **Not tested.** The protocol side is verified (§7), the console side (MCP, OTP, SD, mount) is not |
| Cancel/resume of a partially downloaded multi-GB content | `nus_net.cpp` resume and cancel pass against the live CDN on the host (§7b); a multi-GB content on the console is not exercised |
| Production transport on the console's socket library | Host POSIX sockets pass (§7b); wut's socket layer in the applet is not exercised |
| USB installation, out-of-space behaviour | Not exercised |
| Deriving a real title key on a console | The keygen port matches NUSspli's `keygen.c` and WiiUDownloader's Go implementation line for line, and the password table is verified against NUSspli's database, but no key was derived and used on a Wii U here |
| Store self-updater | **Disabled in this fork.** It offers the upstream release of the original project, which has no `/nus/*` endpoints; a staged upstream WPS is ignored. Update by rebuilding this tree |

Nothing in this document claims the console side works. To finish the verification on hardware:
install the built plugin (§9), add a NUS entry to the store catalogue (`docs/NUS_CATALOGUE.md`),
open the title, press **Download**, and watch `/nus/status` in the plugin's log while it downloads
and installs.

---

## 9. Building

Unchanged from the upstream project except that `src/nus/` is part of the build:

```bash
export DEVKITPRO=/opt/devkitpro
export DEVKITPPC=$DEVKITPRO/devkitPPC
make                 # → wiiu-eshop.wps
```

`Makefile` changes: `SOURCES := src \ src/nus`, `INCLUDES := src \ src/nus`. The cross-build used
devkitPPC 16.1.0 with `wiiu-dev`, `wiiu-portlibs`, WUPS 0.9.1, WUMS 0.3.6, libmocha 1.0.0,
libnotifications 1.0.0 and libkernel 1.1.0. mbedTLS comes from `wiiu-portlibs`; the cross-build
image's mbedTLS is patched to call the application's `NUSrng()` (NUSspli's entropy hook), which
`src/nus/nus_crypto.cpp` exports as a wrapper around `nus_rng()`.

Host-side checks that need no Nintendo SDK:

```bash
tools/nus_syntax/check.sh          # type-check src/nus/*.cpp against stub headers
tools/nus_probe/run.sh <title id>  # live CDN protocol test (+ --content N for a full content)
tools/nus_probe/net_test.sh        # the production transport: 200, 404, resume, cancel
```

---

## 10. Licensing

* The Wii U Eshop is distributed under the **GNU GPLv3** (`LICENSE` in the repository root).
* NUSspli is **GPLv3** as well.
* `src/nus/` is a derivative of NUSspli's GPLv3 sources. Both projects use the same licence, so the
  combined plugin stays under the GPLv3 with no additional terms. The files derived from NUSspli
  carry a notice naming the original project and its copyright.

---

## 11. Phase status

| Phase | State |
| --- | --- |
| 0 — Investigation | Done (this document) |
| 1 — Backend integration | Done: `/nus/*` in-process backend, real results verified against the CDN |
| 2 — Catalogue integration | Done: `download.dest = "nus"` adapter, server settings unchanged |
| 3 — Frontend integration | Done: detail-page block, download button, progress/cancel dialogs, queue page |
| 4 — Installation integration | Done in code: MCP install after download, status/errors surfaced in the store |
| 5 — Testing | Done on the host (protocol, parser, JS, title keys, production transport 200/404/resume/cancel); **no on-device test yet** (§8) |
| 6 — Final build | Done: `wiiu-eshop.wps` cross-built with devkitPPC 16.1.0 (§7e, §9); hardware install not tested |

### Background handoff (2026-12-25)

`/nus/system` and `src/nus/nus_system.cpp` add the NUSspli PR #500 route (ticket plant + `nn::nim`
task) and a **Send to Download Management** button on the title page (the main NUS button since
run 29). It builds
(`wiiu-eshop.wps`) and passes `tools/nus_syntax/check.sh` and `node --check`. Console runs of
2026-12-25 proved the SLC mount, the ticket plant, the icon host repair and `nn::nim Initialize`
from the eShop applet; `RegisterTitlePackageTask` still answers `105-0229` (`EC_CONNECT`). The
shop repair covers 13 nim-boss slots (8 `*.wup.shop`, 5 `*.c.shop`); runs 4 and 5 repaired 10
and left three `*.wup.shop` slots (tagaya `0xE2281964`, pushmo `0xE2282584`/`0xE22825B8`)
unknown, and the run 5 diag log showed their true Nintendo originals. Run 6 wrote all 13 slots
(`13 repaired, 0 already, 0 unknown`) and `105-0229` stayed. Run 7 (`3b3ab7…`) added an EC
account reset, a retry and the network probe to the `105-0229` path, plus the SD note and diag
copy; the console froze (state `system`) and the SD card showed no note. The build after run 7
(`92a511…`) removes the EC account reset and the retry again, keeps the probe, writes the note
and the diag text to `wiiu/wiiu-eshop/wiiu-eshop-note.txt` / `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` at every job failure, at
the handoff end and at trace marks inside the handoff. Run 8 (`92a511…`, 2026-12-26) did not
freeze: the error dialog came back (`105-0229`, 22 s after `Initialize`) and the SD card had the
new note and diag copy; all five probes connected (`+`). Run 9 (`5e8c3f6d…`) ran the URL
capture: the self-test POST arrived, but NIM's EC client sent no request to the 13 shop slots
during the register call and `105-0229` stayed. The build after run 9 (`10c6560d…`, 7,244,615
bytes) removes the capture and repairs the icon and shop hosts when the eShop opens (not yet run
on the console). A line by line
check against NUSspli PR #500 found no difference that needs a change. See
`docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md` §5.

**2026-12-27:** runs 13-21 ended the handoff work: with the four result masks the register call
succeeded and the task showed in the Download Management, but the worker's install step always
failed with `105-3699` (`MCP_ES_ERROR_EXT_NO_EXISTS`) because nothing was downloaded, and the
account connect behind it (`105-0229`) cannot succeed on a PNID console. The button and
`/nus/system` now run the local NUS job; see §10 of the research plan.
