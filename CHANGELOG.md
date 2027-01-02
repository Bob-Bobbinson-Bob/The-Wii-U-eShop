# Release notes

## Unreleased — Indexed core and artwork packs

- **Cache-proof page URL, pack image/diagnostic fixes and earlier relaunch setup:** the eShop URL now uses a versioned entry path (`/ninja/b202/wood_index.html?`, mapped back to `/ninja/` by the server) and the page script/style versions are raised again, so a Wii U browser that still holds the old cached page/scripts (the old home code emitted `<img>` tags without `src`, which WebKit shows as `?` marks) must load the current page. Home banner URLs get `?v=202`, and images from the core and artwork packs are served `no-store`; earlier home banners and art could stay cached from an old response. Pack-file serving now records the first 24 page/art requests, the first 16 served files and any lookup/chunk/send failure in the diag text (`http:`, `store-pack: served …`, `store-pack: send failed …`), so a console test shows exactly whether image requests arrive and complete. The launch setup is now one retryable function called from `initial.oma` (sync, async, Ex and ExAsync opens), `socket_lib_init`, `connect` and the eShop `ACPGetNetworkTime` hook once the original URL is back in memory; this covers a relaunch that never opens `initial.oma` through the old hooks and retries when the URL string is not loaded yet. The Menu close hook also clears `g_scanning` and stale launch flags, `/art-ready` checks that each artwork path exists in the final pack before marking it ready, and stale FX-job flags are reset. Built with the Docker toolchain (1,171,123 bytes, SHA-256 `d01fbca7…6f445`). Not yet console-tested.

- **Home banners, second eShop launch and artwork refresh fixes:** home banners now use a direct `src` instead of a lazy `data-src` placeholder (the Wii U browser showed its broken-image mark for `<img>` elements without a source), and a lazy image whose layout rect is zero/NaN on old WebKit loads at once. Embedded page assets (scripts, styles, metadata, catalogue) are served with `Cache-Control: no-store` and the `wood_index.html` `?v=` numbers are bumped, so a plugin update can no longer keep an old `eshop.js`/`store.js` cached for a day. The artwork watcher no longer stops when `/ping` reports `artpack:1`; it checks pending artwork once against `/__wiiueshop__/art-ready` and then stops, so placeholders left by an early request are refreshed after the pack is ready. For the stuck second eShop open, the launch setup (`after_open`) now also runs from the asynchronous and extended `FSOpenFile` hooks (a relaunch can open its start files asynchronously), the URL-spot reads/rewrites check that the remembered address is mapped, the 3-second duplicate-open guard is limited to the same eShop instance, and the local server starts on any loopback store-port connection even if the browser restored the saved local URL before `initial.oma` was opened. `tools/art_probe/check.js` and `tools/web_probe/check.sh` cover the full-pack watcher, zero-size lazy images and direct-src home banners; built with the Docker toolchain (1,169,498 bytes, SHA-256 `cd56c9d9…08f6`). Not yet console-tested.

- **Progressive artwork refresh for every artwork pack type:** catalogue icons (`/ninja/art/`), archived-video filter/genre tiles (`.pt-art` CSS backgrounds), archived-video list rows (`.archive-thumb img`), archive video posters (native `.archive-poster` images and `<video poster>`) and any pack-backed CSS background, lazy image or title header now register with the artwork-ready watcher. The server already served both `art/` and `archive-thumbs/` from the verified `.part` file; the page watcher only knew icons and a few selectors, ignored `<video poster>`, lazy sources and generic `.pic[style]` backgrounds, and polled forever even with nothing pending. Elements now carry explicit `data-art-path` attributes, the watcher checks `[data-art-path]`, `[data-src]`, `img[src]`, `video[poster]` and pack-path styles, updates the right attribute for each element type, and uses a filtered `MutationObserver` plus immediate kicks after search, archive-search and title-video updates so dynamically inserted artwork refreshes without navigation while unrelated progress-text DOM updates do not cancel the retry backoff. Paths already verified by `/__wiiueshop__/art-ready` are rechecked in one batched request and confirmed elements are marked ready without an extra image reload; the answer now carries a partial-download epoch (`e`) and a changed epoch clears the cache so a restarted/truncated `.part` download cannot leave new elements on stale placeholders. Polling stops when no element is pending and backs off from 2 s to 8 s only while waiting. The legacy `/ninja/store/index.html` page gets the same console-only refresh watcher in `store-integration.js`. External kanzashi title banners/screenshots are not in `store-art.pack` and keep their existing direct-CDN behaviour; home banners are in the core pack, which is ready before the store opens. `tools/art_probe/check.js` (run by `tools/web_probe/check.sh`) covers all pack artwork types, lazy images, dynamic insertion, batching, full-pack completion, missing/invalid fallback, epoch changes, observer/backoff behaviour and no repeated reloads; `tools/pack_probe/check.cpp` also verifies archived covers and catalogue icons through partial-pack prefixes.
- **Two indexed store packs, no extraction:** the old single extracted store pack is replaced by `store-pack/wiiu-eshop-core.pack` (289 files, 10,895,918 bytes, SHA-256 `47d9ee67…52b77`) and `store-pack/wiiu-eshop-art.pack` (6,934 files, 63,606,626 bytes, SHA-256 `92f75479…920d`). Both use format `WUEPK002`: 64-byte header, a SHA-256 manifest for each 1 MiB payload chunk, sorted 136-byte path records, a uint16 FNV-1a hash table and contiguous data. The core pack has page files, CSS, JS, metadata, messages, banners, icons and the two placeholder PNGs; the artwork pack has `art/` and `archive-thumbs/`. The plugin serves files directly from the packs on the SD card (one index record read per asset, 8 KiB streaming chunks inside the existing FSA session and mutex), so nothing is extracted and there are no per-file SD writes. The server keeps only the pack hash tables in RAM (core 2 KiB, artwork 32 KiB) and validates the header, index and hash table before serving. The core pack is ready and the eShop opens after its download, SHA-256 check and index validation; the artwork pack downloads in the background on the Wii U Menu and, when the eShop is open, in a low-priority thread in the eShop process (the Menu thread pauses while an applet has the screen). Artwork URLs answer with the core pack's placeholder PNGs (`Cache-Control: no-store`) until the artwork pack is ready, then the same URLs serve the real images. While the artwork pack is still downloading in the eShop, the server validates the header, index and hash table of the `.part` file once those bytes arrive (they are all in the first ~1 MiB) and serves any artwork whose manifest chunks are present and match their SHA-256 checks, so real images appear before the full download ends; the downloader flushes about every 1 MiB so a read handle can see newly written bytes. The page polls one batched `/__wiiueshop__/art-ready?p=...` request every 2 s (backing off to 8 s while nothing changes) and reloads only images that became available, with no page refresh. Background writes yield briefly while store requests are recent (5 ms per 64 KiB instead of 15 ms per 8 KiB). The Menu setup thread stays alive after both packs are ready, so pause/resume and the idle loop repair any pack the eShop invalidated even while the artwork thread is running. The product name is now consistently “The Wii U eShop” in the plugin, store pages, docs and logs. `/ping` adds `artpack`, and the setup page now shows two steps (download core, check core). Pause/resume and the ready/paused notifications are kept, with new live artwork progress notifications. A partial download keeps the highest 1 MiB chunk boundary that still matches the manifest (the last four complete chunks are checked; the stale tail is truncated on resume). Before each response the server checks the SHA-256 of the asset's 1 MiB manifest chunk lazily (a small in-RAM bitmap remembers checked chunks); a damaged pack has its ready marker removed, serves placeholders or setup while the eShop is open, and is repaired on the Wii U Menu after the eShop closes. Validation and resume scans stop cleanly on pause and keep partial downloads. Artwork failures after the core pack is ready keep the partial file, retry with backoff and show a retry notification. `tools/pack_store.py` builds and validates both packs and `src/store_pack_data.h`; the Makefile checks the committed packs first and regenerates them from `shop/ninja/store/` only when they are missing or out of date, so a normal build does not rewrite the 74 MB of pack files. The old extracted `sd:/wiiu/wiiu-eshop/store/` folder is no longer used and can be deleted. Host checks: `tools/pack_probe/check.sh` verifies all 7,223 files byte-for-byte through both packs, missing/invalid paths, cross-pack isolation, corrupted headers/index/hash, a flipped data byte that passes index validation but fails its chunk check (including the final short artwork chunk), truncated packs, partial-pack prefixes whose index/hash validate and whose downloaded chunks pass or fail correctly, and resume offsets; measured on the host (not a Wii U): SHA-256 core 360.9 MB/s, artwork 363.4 MB/s; validation core 0.05 ms, artwork 1.02 ms; lookup average 0.0020 ms, 1.36 index reads and 184.6 bytes read per asset (max 136 bytes). `tools/pack_probe/bench.py` host replay of 8 KiB writes: old extraction 12,783 writes / 7,223 file creates / 28 mkdirs in 0.850 s vs new packs 9,098 data writes / 2 files in 0.064 s (13.3× on the host, host timings vary); host asset-read replay 0.171 s vs 0.026 s (6.6×). Bytes before the store opens drop from 73,952,282 to 10,895,918 (85.3% less); written pack bytes are +0.74% (two packs total 74,502,544 vs old 73,952,282). These are host measurements and operation counts, not Wii U SD-card timings; the console path (FSA reads, background download, placeholders, notifications) is built and host-checked only, not yet run on a Wii U.

## 1.0.0 — Logging setting, log folder, region review, HOME Menu runtime nn_acp patch

- **Setup progress and time left:** while the store pack downloads, the Wii U Menu shows a live notification with the download percent and the estimated minutes left (from the average speed since the download or resume started). After that it shows the checksum check percent and then the unpacking percent with the file count and an estimated time left (superseded by the indexed core/artwork packs above; the single-extract flow is no longer used). The eShop setup page showed the same three steps (1: download with MB and time left, 2: checking the downloaded file, 3: unpacking files with the file count and time left), each with its own progress bar. When the eShop or another app takes the screen, a notification that stays until shown explains that setup pauses, including the current step, and asks the user to return to the Wii U Menu; it resumes automatically, also after a reboot. The ready notification is unchanged.
- **One-file install with first-run store pack:** users copy only `wiiu-eshop.wps`. The plugin embeds its own page code and data (`store.js`, `store.css`, `store-adapter.js`, `store-integration.js`, `reviews.json`, `title_videos.json` and the catalogues) and downloads the other original store files once from the store pack `store-pack/wiiu-eshop-store.pack` in the repository (7,223 files, 73,952,282 bytes, SHA-256 pinned) at `https://raw.githubusercontent.com/Bob-Bobbinson-Bob/The-Wii-U-eShop/main/store-pack/wiiu-eshop-store.pack`. The streaming HTTPS client supports redirects and `Range` resume after a pause or reboot, verifies size and SHA-256, validates every path, extracts to `sd:/wiiu/wiiu-eshop/store/`, writes `.pack-ready` and deletes the pack. Download and extraction pause while another applet has the foreground and resume on the Wii U Menu; failures retry with backoff. Unpacking saves its place in two small checkpoint files in `sd:/wiiu/wiiu-eshop/` (written in turn and checked against the pack SHA-256), so a pause, app switch, crash or reboot continues from the last finished file instead of starting the unpack again; the checkpoints are removed when setup is ready. If the pack is not ready the eShop shows a setup page (with troubleshooting text after a failed attempt), and `/ping` reports `storepack`. `tools/pack_store.py` builds the pack and `src/store_pack_data.h`. Only `wiiu-eshop.wps` is uploaded to GitHub releases; commit `store-pack/wiiu-eshop-store.pack` in the repository. Built and host-checked; not yet tried on a console because the repository has not been published with the pack yet.
- **Logging setting:** new `logging=1` key in `wiiu-eshop.ini` and **Enable logging (wiiu/wiiu-eshop)** toggle in the Aroma menu. When `logging=0`, all project logging stops: `wiiu-eshop.log`, `wiiu-eshop-trace.txt`, `wiiu-eshop-note.txt`, `wiiu-eshop-home.log`, `wiiu-eshop-diag.txt` and `wiiu-eshop-diag-job.txt` are not created or written. The HOME Menu direct log reads `logging=` from the ini first (HOME Menu has no WUPS configuration callback), and legacy log migration does not run while logging is off.
- **Log folder:** all six log files moved from `wiiu/` to `sd:/wiiu/wiiu-eshop/`. The plugin creates `wiiu/wiiu-eshop/` before each write. Old `wiiu/wiiu-eshop*.log/txt` and `wiiu/eshop-u-*` logs are moved or appended into an existing new log (never overwritten) only when logging is on.
- **Region review:** the launch metadata fallback now applies the account/network gate inside the eShop launch window when the Menu layout is unknown (USA/JPN Menu versions differ from the EUR 10040200 image). Catalogue and live region detection now cover both eShop applets and system menu title IDs. The account-compatibility core was physically tested on EUR with the earlier pre-release build; the final 1.0.0 build is host-checked only. The USA and JPN catalogues pass the host preview checks. USA/JPN console or emulator launch remains unverified.
- **Project version 1.0.0:** plugin metadata, config footer, local server status, README and log strings report v1.0.0. Earlier development builds used 1.8.x numbers.
- **HOME Menu runtime `nn_acp` patch:** v1.8.6 proved that `VPADRead` and `GX2SwapScanBuffers` hooks run in HOME Menu (UPID 5), while its `ProcUIProcessMessages` and `nn_acp` hooks do not. HOME Menu uses its own `nn_acp.rpl` copy. On the first HOME Menu frame, `VPADRead` and `GX2SwapScanBuffers` now resolve `nn_acp.rpl` with `OSDynLoad_Acquire`/`OSDynLoad_FindExport` and patch the entry of the nine HOME Menu eShop exports (`ACPCheckTitleLaunchByTitleListTypeEx`, `ACPCheckTitleLaunchEx`, `ACPCheckTitleNotReferAccountLaunch`, `ACPCheckTitleNotReferAccountLaunchAndDRC`, `ACPGetLaunchMetaData`, `ACPGetLaunchMetaXml`, `ACPGetTitleMetaXmlByDevice`, `ACPGetTitleMetaXml`, `ACPGetTitleSaveMetaXml`) to jump to the existing HOME wrappers. A small plugin stub runs the saved prologue and continues in the real function. The patch writes code with `KernelCopyData` and verifies the readback. A loaded module is patched in one pass, so a partial failure cannot damage a live stub; only a failed `OSDynLoad_Acquire` is retried, at most three times. If an export is missing, already patched or cannot be written, it logs the target/pre-patched/failure bitmasks and the write-restore failure bits. No result changes outside eShop calls.
- **Direct log trigger:** the v1.8.6 direct SD write was triggered only by `ProcUIProcessMessages`, which does not run in HOME Menu. `GX2SwapScanBuffers` now also triggers `wiiu/wiiu-eshop/wiiu-eshop-home.log` after a probe event, so the trace and the runtime patch result are written from HOME Menu. The pure-memory ring and Wii U Menu `HOME[...]` flush remain as fallback.
- **Confirmed working on a real console with the earlier pre-release build (2026-12-30):** the eShop opens from the HOME Button Menu while a game is suspended, with an unlinked local user in the Pretendo setup (configuration B; the test logs show `pretendo_urls=1`). On the test console, the HOME log shows the runtime patch (`HOME[1] nn_acp runtime patch ... flags=0x000`) and `HOME[3] ACPCheckTitleLaunchByTitleListTypeEx ... raw=-1006 -> 0`; the Menu log shows `eShop opened` after the HOME Menu launch. These logs used the old `wiiu/` paths. The final 1.0.0 build is built and host-checked, but not yet re-run on a console.

## Unreleased — HOME Menu direct log, probes and pending eShop metadata override (v1.8.6)

- **Direct HOME Menu log:** the v1.8.5 HOME Menu hooks left no trace in the suspend-menu test (zero `HOME[...]` lines after returning to the Wii U Menu). HOME Menu now tries to write `wiiu/wiiu-eshop/wiiu-eshop-home.log` directly from its own hooks with its own raw FS client and Mocha unlock. When any HOME Menu hook runs (a probe or an ACP hook), the file starts with a header (UPID, title ID, `enabled`, `account_compat`, `active`, SD attempt count, probe mask) and the last trace events. The pure-memory ring and Wii U Menu `HOME[...]` flush remain as fallback. If no HOME hook runs at all, no file is written.
- **HOME Menu probes:** logging-only process ID 5 hooks on `ProcUIProcessMessages`, `VPADRead` and `GX2SwapScanBuffers` record the first call per boot (plus `nn::act::IsNetworkAccountEx` results). They prove whether plugin code runs in HOME Menu and do not change any result.
- **Pending eShop metadata override:** an eShop launch check with result 0 or `-1006` now sets an 8-second pending eShop flag. `ACPGetLaunchMetaData` and `ACPGetLaunchMetaXml` use it when a raw `-1006` arrives and the output buffer does not hold a different known title ID (the launch metadata struct is not a title ID). The flag is cleared by any non-eShop launch check or `_SYSSwitchToEShopFromHBM`, and logged as flag `256`. `-1005`, `-1007`, region, PIN, DRC and other results stay unchanged.
- **Version 1.8.6:** plugin metadata, config footer, local server status, README and log strings report v1.8.6.
- **Console result:** this build did not open the eShop from the HOME Menu. Its HOME `nn_acp` hooks did not run in the overlay, and no `wiiu/wiiu-eshop/wiiu-eshop-home.log` file appeared. The next build fixed this (see above).

## Unreleased — HOME Menu eShop launch compatibility and trace ring (v1.8.5)

- **HOME Menu eShop launch fix:** opening the eShop from the HOME Menu while a game is suspended showed the `appStart_account_001` (Nintendo Network ID needed) dialog because the account hooks only targeted the Wii U Menu process (ID 2). HOME Menu (ID 5, `00050030-1001020A`) has its own AppStart launch-check framework. Added process-ID-5 hooks for the six ACP launch-check exports that HOME Menu imports, plus `ACPGetLaunchMetaData`, `ACPGetLaunchMetaXml`, `ACPGetTitleMetaXml`, `ACPGetTitleMetaXmlByDevice`, `ACPGetTitleSaveMetaXml` and `_SYSSwitchToEShopFromHBM`. For the three eShop title IDs only, raw `-1006` (the exact result that maps to `appStart_account_001`) becomes `0`, and eShop meta XML copies get `network_use`/`online_account_use` set to optional. `-1005` (network setting), `-1007` (account error), region, age rating, parental PIN, DRC and other results are unchanged. All other titles pass through.
- **Pure-memory HOME Menu hooks:** process ID 5 gets no WUPS lifecycle callbacks and cannot write the SD log. The HOME Menu hooks only touch plugin memory and caller buffers already passed to ACP, and append a 64-entry trace ring. The Wii U Menu logger writes the ring as `HOME[...]` lines to `wiiu/wiiu-eshop/wiiu-eshop.log` on its next start or foreground return **in the same boot**. A reboot clears the ring: after the suspend-menu test, close the game and return to the Wii U Menu (or open and close the HOME Menu from the Wii U Menu) without rebooting. No FS, IOSU, `nn::act` or Menu launch-state reads happen in HOME Menu.
- **Version 1.8.5:** plugin metadata, config footer, local server status, README and log strings report v1.8.5.
- **Console result:** the HOME Menu hooks did not fire in the overlay test; no `HOME[...]` trace lines appeared. v1.8.6 added probes and the direct log, and the later pre-release build made the launch work (see above).

## Unreleased — trace only eShop launches; game launch freeze fix (v1.8.4)

- **Game launch freeze fix:** v1.8.3 logged every ACP, launch metadata and meta XML call of every title from inside the Wii U Menu hooks. On the console, opening Yoshi's Woolly World (`0005000010184E00`) wrote the Menu's ACP calls for that title and then stopped before the launch. Logging now runs only for eShop calls or while an eShop launch window is active. Title-based checks for other games return straight to the system, and other games, the title grid and Menu account scans pass through with no log writes. `ACPGetLaunchMetaData` still reads the Menu launch state to detect a pending eShop launch.
- **Fewer Menu hooks:** removed the logging-only hooks that were not needed for eShop compatibility and could change other titles: `ACPGetApplicationBox`, `ACPGetSystemInformation`, `ACPGetConsoleStatusCode`, `ACPGetTitleCmpTitleId`; and the extra launch/switch hooks: `OSLaunchTitlel/v`, `_SYSLaunchTitleWithPackFromLauncher`, `_SYSLaunchVodFromLauncher`, `SYSSwitchToBrowser`, `SYSSwitchToBrowserForViewer`, `_SYSSwitchToHBMWithMode`, `SYSLaunchMenu`, `_SYSLaunchAccount*` and `_SYSLaunchNetAccount*`. Also removed: `ACPCheckApplicationDeviceEmulation` and the Menu FS meta read hooks (`FSOpenFile`, `FSReadFile`, `FSCloseFile`) with the `meta.xml` read-buffer patch. Kept for the eShop path: `ACPGetLaunchMetaData`, `SYSSwitchToEShop`, `SYSSwitchTo`, `_SYSLaunchTitleWithStdArgsInNoSplash`, `_SYSLaunchTitleByPathFromLauncher`, `MCP_RightCheckLaunchable`, the ACP launch-check and meta XML hooks, and the Menu `nn::act` hooks.
- **Later console result:** the pre-release development build confirmed the suspended-game eShop launch from the HOME Button Menu on a real console (see above).

## Unreleased — Wii U Menu launch metadata hook and relocated reads (v1.8.3)

- **`ACPGetLaunchMetaData` hook (Wii U Menu):** the Menu launch worker calls `ACPGetLaunchMetaData` after the ACP launch checks, and this export was not hooked in v1.8.2. It is now hooked for the Wii U Menu process. For the three eShop title IDs only, an account/network gate result (`-1005`, `-1006`, `-1007` and the raw ACP status forms) becomes `0`; every call is logged with the result, buffer title, caller LR, Menu launch state and relocated addresses. Other results and other titles pass through unchanged.
- **Relocated Wii U Menu reads:** Menu globals are read at the runtime address (`link + delta`). The delta is found from the Menu account-manager caller LR and checked against the caller's call instruction and the first instruction of the Menu launch worker; the known `0x0BD00000` delta is a validated fallback. This replaces the v1.8.2 reads of unrelocated addresses (`0x100F5BBC`, `0x100F5A20`).
- **`nn::act` override for pending eShop launch:** `IsNetworkAccount` and `IsNetworkAccountEx` answer "present" when the Menu's launch worker target is the eShop, in addition to the 8-second launch window. Account queries log the worker target title and delta.
- **Full Menu launch-path trace:** every call to the hooked Menu applet launch/switch exports (`SYSSwitchToEShop`, `SYSSwitchTo`, `SYSSwitchToBrowser`, `SYSSwitchToBrowserForViewer`, `_SYSSwitchToHBMWithMode`, `SYSLaunchMenu`, `_SYSLaunchTitleByPathFromLauncher`, `_SYSLaunchTitleWithPackFromLauncher`, `_SYSLaunchTitleWithStdArgsInNoSplash`, `_SYSLaunchVodFromLauncher`, `OSLaunchTitlel/v`, `_SYSLaunchAccount*`, `_SYSLaunchNetAccount*`), `MCP_RightCheckLaunchable`, every hooked ACP call (`ACPCheckTitleLaunch*`, `nn::acp::CheckTitleLaunch*`, `ACPCheckApplicationDeviceEmulation`, `ACPGetApplicationBox`, `ACPGetSystemInformation`, `ACPGetConsoleStatusCode`, `ACPGetTitleCmpTitleId`), `ACPGetLaunchMetaData` and every hooked meta XML call (`ACPGetLaunchMetaXml`, `nn::acp::GetMetaXml`, `ACPGetTitleMetaXml*`, `ACPGetTitleSaveMetaXml`) is logged for all titles. Each trace line shows the arguments/title, result, caller LR, Menu delta, launch state/error, worker target and window. Trace lines have a separate limit of 1024 per boot; account queries keep the 128-line limit. `MCP_RightCheckLaunchable` is hooked and traced, but the Menu 5.5.x EU v257 image has no import or reference for it, so it can only log if internal code or another Menu version calls it. Behavior still changes only for eShop title IDs.
- **Author renamed:** plugin metadata author and the store maintenance owner are now **Bob Bobbinson**. Upstream credits and repository links are unchanged.
- **Later console result:** the Wii U Menu launch with an unlinked user (v1.8.5 logs) and the HOME Button Menu launch with a suspended game (pre-release development build logs) are confirmed working on a real console in configuration B.

## Unreleased — eShop launch from Wii U Menu while a game is suspended (v1.8.2)

- **NNID prompt on suspended-game launch fixed:** opening the eShop from the Wii U Menu while another title is suspended showed the NNID registration prompt even though the HOME Menu launch worked. In that path the Menu's AppStart account-check task (`FUN_0204e46c`) calls `nn::act::IsNetworkAccountEx` before any ACP/meta launch hook runs, so the v1.8.1 8-second launch window was not armed yet. The Menu `nn::act` hook now also answers "present" when the caller is the AppStart account-check task (`0x0204E54C`) and the Menu's pending launch target is the eShop. The target is read from the Menu launch-check worker (`DAT_100f5bbc` -> `+0x20` holder -> `+0x0c` worker -> title at `+0x200/+0x204`). All reads are range-checked with the existing MEM2 check; other titles and unrelated Menu account queries still pass through unchanged. The diagnostic log now includes the caller LR, launch-check state/error and the worker target title. **Correction (v1.8.3):** this task/suspension diagnosis and the `0x0204E54C` caller identification were not proven; v1.8.3 hooks `ACPGetLaunchMetaData`, relocates the Menu reads and logs the launch path instead.
- **Plugin version 1.8.2:** version strings and the Aroma footer now report v1.8.2. Later builds confirmed the eShop launch with a game suspended from the HOME Button Menu on a real console (pre-release development build).

## Unreleased — correct user in My Menu after switching Wii U users

- **The eShop shows the user that opened it:** the Mii, Mii name, account ID and principal ID were copied only once, when the Wii U Menu started (`ON_APPLICATION_START`). Choosing a user at the boot user-select screen or switching user later did not update that copy, so My Menu, the side button, the review form and global reviews could show another user. The profile is now refreshed in the Menu at the eShop title launch checks in `src/account_compat.cpp` (the proven Menu path right before the eShop starts, once per launch) and when the Menu releases the foreground in `src/main.cpp`; the Menu-start copy stays as the boot fallback. `local_server_cache_mii()` reads one explicit slot (`nn::act::GetSlotNo()` with `GetMiiImageEx`, `GetAccountIdEx`, `GetMiiNameEx` and `GetPrincipalIdEx`), reads the identity before touching the Mii buffer, keeps the last copy when no account is selected or every query fails, and clears only the failed fields of a new account.
- **Mii name in My Menu:** `/ping` now returns the Mii name (`name`) and principal ID (`pid`) next to the sanitised account ID (`user`). The page shows the Mii name in My Menu and the review form, and falls back to `user` when an older plugin sends no `name`. The new `account: slot=...` diag line and the `Mii copied` / `Foreground released` / `Menu eShop launch: account refreshed` log lines show which slot was copied.
- **Separate feature, not part of the pre-release HOME Button Menu console test:** the plugin builds and the PC preview checks pass (My Menu shows `name`, falls back to `user`, and uses `/mii.bmp`); no console result for the user-switch flow is in this record.

## Unreleased — eShop launch without NNID: Menu account-status hook (v1.8.1)

- **Menu NNID dialog hook (v1.8.1):** v1.8.0 passed the Menu's ACP launch checks and patched the returned meta XML, but the Wii U Menu's `AppStartDialog` (`appStart_account_001`, "To use this software, you need to register a Nintendo Network ID") still appeared after the ACP checks when the local user had no network account. `src/account_compat.cpp` now hooks the Menu's `nn::act::IsNetworkAccount` / `IsNetworkAccountEx` and answers "present" only inside an 8-second window armed by the eShop launch calls. Outside that window (menu browsing, sign-in, other applications) real results pass through unchanged. `IsServerAccountActive*`, `HasNfsAccount`, `GetAccountId` and `GetAccountIdEx` are hooked as logging-only diagnostics and are never changed. `MCP_RightCheckLaunchable` and `_SYSLaunchTitleByPathFromLauncher` are hooked in the Menu to log the eShop launch path and arm the window earlier. Account queries and overrides are logged in `wiiu/wiiu-eshop/wiiu-eshop.log` (first 128 per boot).
- **Plugin version 1.8.1:** version strings and the Aroma footer now report v1.8.1. Later builds confirmed the unlinked-user eShop launch on a real console (Wii U Menu, v1.8.5 logs; HOME Button Menu, pre-release development build logs).

## Unreleased — HOME button locked while adding a title to Download Management

- **HOME is blocked while the store adds a title to Download Management:** after **Download** on a NUS title, the store shows "Adding to Download Management…" while the plugin registers the title with nn::nim. HOME must not send the eShop applet to the background during that handoff, because the handoff then stops and the title never arrives in Download Management. The page locks the button (`wiiuBrowser.lockHomeButtonMenu(true)`) when the request starts, and the plugin disables it natively (`OSEnableHomeButtonMenu(FALSE)` in `src/nus/nus_job.cpp`) when the `/nus/system` job starts. The duplicate-request guards and the handoff watcher use the new `HANDOFF` state, so one handoff runs at a time.
- **HOME works again as soon as the handoff ends:** the page releases the lock when `/nus/status` shows the job done, failed or cancelled (an error or cancel sets the title to Failed; done moves it to Queued so it leaves "Adding…"); the plugin re-enables HOME on `NUS_DONE` (before the ~8 s task report), in `set_err()` on `NUS_ERROR`, on cancel, at job-thread exit, in `nus_job_forget()`, and on the 60 s `NUS_SYSTEM` timeout. A 75 s `NUS_HOME_LIMIT_MS` cap and a new `nus_job_watchdog()` (called from the local server loop every ~0.5 s) release the lock if a job hangs before `NUS_SYSTEM` or no page polls; the page then marks the title Failed with `sys-timeout`, so the lock and the "Adding…" text end together. Queued, downloading and installing titles in Download Management, and every other page, leave HOME enabled.
- **HOME state across page reloads:** the startup `wiiuBrowser.lockHomeButtonMenu(false)` call is gone. `watchNus` now syncs the lock with `/nus/status`: a running `system` job locks HOME (after a reload or when the job was started elsewhere), the first idle answer unlocks as before, and a later answer unlocks only a lock that this page or the plugin holds. The PC preview check suite (temporary harness in `/tmp`, not committed) covers lock on click, unlock on done/fail/request-fail, `/nus/task` busy/downloading still unlocked, a reload during the handoff, and the 75 s cap.
- **Separate feature, not part of the pre-release HOME Button Menu launch test:** the plugin builds and the page flow passes the PC preview tests with a fake `wiiuBrowser.lockHomeButtonMenu`; no console result for the native `OSEnableHomeButtonMenu` call or the HOME button lock is in this record.

## Unreleased — Account compatibility merged: eShop starts without NNID/PNID (v1.8.0)

- **Merged `eshop-account-compat` into `wiiu-eshop.wps` (v1.8.0):** the separate plugin is no longer needed; `migrate_legacy_sd()` removes an old `sd:/wiiu/environments/aroma/plugins/eshop-account-compat.wps` on the next Wii U Menu start when `wiiu-eshop.wps` exists (it can also be deleted by hand). New `src/account_compat.cpp` and `src/account_compat.h` register all hooks in the plugin; the standalone WUPS storage, own Aroma menu, own log writer and its `override_nintendo=1` INI rewrite are dropped. The `enabled` toggle and the new `account_compat` toggle gate all of it. Nothing is written to NAND, IOSU, ACT, tickets, certificates or TLS.
- **Plain eShop launch from the Wii U Menu without an NNID/PNID:** for the three eShop title IDs only, the Menu's account/network launch gate result (`-1005`, `-1006`, `-1007`, `0x0111`-`0x0113`, `0x1111`-`0x1113`, or the raw `nn::Result` ACP status range) becomes `0` (allowed). Region, rating, parental PIN, DRC and other failures still pass through unchanged. The returned in-memory meta XML copy gets `network_use` and `online_account_use` changed from `2` to `1`; the file on NAND is never written.
- **More Menu paths cover the NNID message:** hooks for `ACPGetTitleMetaXml`, `ACPGetTitleMetaXmlByTitleListType`, `ACPGetTitleMetaXmlByPath`, `ACPGetLaunchMetaXml`, `nn::acp::GetMetaXml`, and all Menu launch-check exports (`ACPCheckTitleLaunch`, `ACPCheckTitleLaunchEx`, `ACPCheckTitleLaunchByTitleListType`, `ACPCheckTitleLaunchByTitleListTypeEx`, `ACPCheckTitleNotReferAccountLaunch*`, `nn::acp::CheckTitleLaunch*`). If the Menu reads the eShop `meta/meta.xml` directly, the Menu `FSOpenFile`/`FSReadFile`/`FSCloseFile` hooks patch the same two values from `2` to `1` in the read buffer only.
- **Nintendo page override always on:** the `override_nintendo` setting, its Aroma toggle and `STR_CFG_OVERRIDE` are removed. The Nintendo URL and allowlist patterns are always rewritten, including when a PNID/NNID account exists. An old `override_nintendo=` line in `wiiu-eshop.ini` is ignored.
- **New setting `account_compat`:** default `1`, in `DEFAULT_INI`, `parse_config_text`, the Aroma menu (**Allow eShop launch without NNID/PNID**, eight languages) and the `cfg_close` write chain. `account_compat=0` passes every hook result through unchanged.
- **Logs and diagnostics:** Menu lines are prefixed `[eshop-account-compat]` in `sd:/wiiu/wiiu-eshop/wiiu-eshop.log`; eShop lines go to `OSReport` and `sd:/wiiu/wiiu-eshop/wiiu-eshop-diag.txt`. The config log line now prints `account_compat=%d`.
- **Later console result:** the merged plugin launches the eShop with an unlinked local user on a real console from the Wii U Menu (v1.8.5 logs) and from the HOME Button Menu with a suspended game (pre-release development build logs, configuration B). A plugin delete or `enabled=0` restores stock behaviour.

## Unreleased — Console category pages, popularity search, forgiving search, archived video relay and console banners

- **Console category pages fixed:** the three catalogues are rebuilt from the regional nus-info Wii U dumps (`complete-wup-us/gb/jp.json`) instead of `titles.json` product-code suffixes. USA now has 1054 titles, Europe 864 and Japan 791 (was 993/795/756); European Nintendo 64 has all 21 titles (was 5). Every catalogue item has a `platform` id, and the console tiles map to it: NES `9100`=163, Super Nintendo `9101`=164, Nintendo 64 `9102`=170, Game Boy Advance `9103`=168, Nintendo DS `9104`=169, TurboGrafx-16 `9105`=166, Wii `9004`=171, and the wide Wii U banner `9001` = platforms 124/125/30 (all 548 European Wii U titles, not only the 206 the archived collection mapped to; its list header reads "Wii U"). Archived collection entries are added to the platform list, with Japanese collection ids mapped through their shared NSUID. Opening a console shows every game of that console, returns to home cleanly, and works for every console. `views.list` re-renders when a collection request settles, so loading, error, Try again and empty states always replace the loading text; `getJsonAsync` has a 12-second timeout and an abort guard, and a failed `index.json` no longer leaves a page loading forever (console lists still work because they do not need `index.json`).
- **Search and list order use real popularity, not A-Z:** default sort is now popularity. Order is a numeric download count where one actually exists, then the archived eShop best-seller chart rank (charts 2 and 1, unfiltered lists; 258 ranked titles in `data/store_catalog.json`), then archived star-rating vote count, then title name. No download count is invented or displayed as a number. The search menu opens in that order, and the see-all search list keeps relevance order for its default sort. `homeHtml` console tiles now pass `|dl|1`, so console pages also start in popularity order.
- **Forgiving search:** new ES5 normaliser removes `™`/`®`/`©`/`℠`, apostrophes and quotes (all apostrophe forms), punctuation and extra/missing spaces, lowercases, strips accents (NFD + fold map fallback) and caches the result per title. Search ranks exact normalised/compact matches first, then whole-title typo matches (1 edit up to 15 characters, 2 up to 23, 3 longer; digits in the query must match exactly, so `Mario Party 10` does not match `Mario Party 2`), then substring/prefix matches, then per-word fuzzy matches with bounded token distance, then publisher/genre/description matches. Unrelated titles are no longer returned: `zzzzqqq` shows "No software was found." Queries such as `Mario Party 10` (finds `Mario Party™ 10`), `mario part 10`, `mario prty 10`, `zelda breath of the wild`, `pokemon` and `assassins creed` all work; a fuzzy search takes about 350 ms including the 250 ms input debounce.
- **Archived videos play again:** the dead `eshop-u-archive-stream` Cloudflare Worker is removed. The plugin's local server now relays the original MP4 directly from `web.archive.org` (`/__archive__/<timestamp>/<sha256>.mp4`): plain HTTP on port 80 first, HTTPS through mbedTLS as fallback, the browser's `Range` forwarded, up to two same-host redirects, retries for 429/5xx/connection failures (three attempts; sends wait for socket writability, receives for readability), HTTP/1.0 `206`/`200` responses with `Content-Type: video/mp4`, `Content-Length`, `Content-Range` and `Accept-Ranges: bytes`, and `502`/`503`/`504` instead of a silent close when the relay fails. The PC preview server streams the same captures at `/ninja/wayback/<sha256>.mp4`. The page shows Loading, Buffering and Playback failed messages, off-screen 1×1 native `<video>` elements stay rendered (not `display:none`), a 30-second startup/stall watchdog stops endless loading, and Play / retry reloads the stream after an error. The old worker URL is gone from `src/config.h` (`ARCHIVE_HOST` is now `web.archive.org`).
- **Console banner images on the home page:** the console tiles (and the wide Wii U and collection banners) had no artwork. Nintendo's original banner JPEGs were added to `shop/ninja/store/banners/` (`console_nes.jpg`, `console_snes.jpg`, `console_n64.jpg`, `console_tg16.jpg`, `console_gba.jpg`, `console_ds.jpg`, `console_wii.jpg`, `home_wiiu_banner.jpg`, `home_collection_9503.jpg`, `home_collection_9504.jpg`) and referenced from `shop/ninja/store/meta/home.json`. They load from the SD card like the other store tiles; the Video on Demand tile (0 items) still has no image.
- **Plugin and assets:** `WEB_BUF_SIZE` is now `0x50000` (327,680 bytes) because `eshop.js` grew to 280,721 bytes; `tools/web_probe/check.cpp` uses `WEB_BUF_SIZE` instead of its own 0x40000 limit. `wiiu-eshop.wps` is 953,899 bytes. The catalogue/art build now ships 2,687 icons (8.7 MB).

## 1.7.0 — The Wii U eShop identity, working videos, reviews, currency and install destination

- **Renamed the whole project to The Wii U eShop:** binary `wiiu-eshop.wps`, SD root `sd:/wiiu/wiiu-eshop/`, store files in `store/` (was `larp`), settings in `wiiu/wiiu-eshop.ini`, logs `wiiu-eshop-*.txt`, internal identifiers, comments, docs and UI. A one-time startup migration (`migrate_legacy_sd`) moves the old ini, logs, data folders and `larp` folder to the new layout, deletes the empty old folder and removes the old plugin once the new one exists. Browser storage keys migrate from `eshopu.*` to `wiiueshop.*`. External hosts (`eshop-u.surge.sh` and the two `eshop-u-*.workers.dev` services), the deployed worker name, upstream repository links and creator attributions are kept unchanged.
- **Video playback rebuilt on LarpShop's flow:** hidden 1×1 `#archive-hq` / `#archive-lq` video elements on the console, `window.wiiu.videoplayer.viewMode` set to false during playback, `wiiu_videoplayer_end` handled with `.end()` and a return to the previous page, user-tap start, High/Low quality switch, Try again on failure and stop when leaving the page. The inline `<video>` player stays for PC browsers. The store now serves the video catalog (`/archived-videos.json`), title map (`/title-videos.json`), reception data (`/reviews.json`) and cover thumbnails (`/archive-thumbs/`) from the SD card. The home page has the Videos and Video on Demand tiles routing to the Archived Videos browser, and every title page lists its own videos.
- **Old home sections removed:** the custom `StoreMeta.homeHtml` was replaced by the original tile grid only (Featured, "Games installed with this", recently added, category grid etc. from the old page are gone). Home now renders 46 tiles plus the original category entries.
- **Availability labels removed:** the `Available` / `Not available` row is gone from title pages and the NUS box; stock, price and download checks are unchanged. Titles without a reliable price no longer show a "Not available" price row.
- **Critics' reception added:** real scores and review text generated from English Wikipedia (CC BY-SA 4.0) by `tools/build_reviews_wiki.py` into `data/reviews.json`. Matching is strict (exact game title or a verified regional alias only); scores come only from known outlet codes of Wikipedia's review template, only Wii U values of multi-platform cells and only plain numeric scores. The product page shows a scores table (e.g. Metacritic 88/100), review paragraphs, the article link and licence; titles without data show "reviews are unavailable". Loading and error states are included, and results are cached in memory. Archived eShop star ratings fill the rating row when no community rating exists.
- **Currency conversion fixed:** `/fx` on the plugin fetches floatrates.com daily USD rates (ExchangeRate-API open endpoint shape on the PC), cached 12 hours in `wiiueshop.fx`. All 38 Settings currencies convert prices, balances, purchase dialogs and history with correct symbols and rounding, using USD cents as the unchanged accounting base. Unavailable rates fall back to USD with a notice; the rate and source show in Settings.
- **Ask where to install titles:** new Settings option (`ask_dest` in the ini, `/askdest?on=`, reported by `/ping`). When on, the destination dialog lists System Memory and USB with connected state and free space; only connected destinations can be chosen. A fresh `/space?fresh=1` (the plugin measures again, even inside one eShop session) and `/nus/info` check compares the needed size with free space; if the chosen destination is too small the other one is offered with a confirmation dialog, never switched silently. If neither fits, an error shows required and free space and nothing starts. `/nus/system?…&need=<bytes>` repeats the check on the server and returns `err:"space"` with sizes when full. The two required explanation lines (No USB connected / USB connected and configured) are shown in Settings.
- **My Menu polish:** header and menu buttons share one width (620 px) and height (76 px) and one centre line, profile buttons line up to the card edge, Show-detail rows use a single icon, the coupon button matches, floats removed.
- **Credits & Acknowledgements:** new section at the very bottom of Settings with 27 entries in four groups (reused code, libraries, assets, services), each with author, use, link and licence (including jQuery 1.9.1, Backbone.js 1.0.0, Underscore.js 1.5.1, libkernel, libmocha and MochaPayload with their own licences).
- **Plugin load fix ("Failed to load plugin"):** the 2,544 catalogue icons were compiled into the plugin as an 8.8 MB blob (`nus_art_blob` in `.rodata`), which made its loaded data about 11.7 MiB (12.3 MB); Aroma's plugin memory could not hold it and showed **Failed to load plugin**. The icons now ship on the SD card in `sd:/wiiu/wiiu-eshop/store/art/` (`shop/ninja/store/art/`, filled by `tools/gen_web_assets.py` from `data/nus_art/`) and the plugin answers `/ninja/art/<title id>.jpg` from there. `src/nus_art.cpp`, `src/nus_art_data.s` and `data/nus_art.bin` are removed and the Makefile no longer needs the blob. `wiiu-eshop.wps` is now 923,319 bytes (was 7,349,470); loaded `.text` is 0.61 MiB and loaded data (`.rodata`, `.eh_frame`, `.data`, `.bss`, `.wups.*`) is 3.17 MiB (was about 11.7 MiB).
- **Version 1.7.0** in the plugin, ping, logs, diagnostics, updater route, page assets (`?v=`) and README.

## Unreleased — The Wii U eShop purchase flow in the LarpShop store, home/search fixes, startup and scrolling

- **Purchase front end replaced with the store's own simulated flow:** the custom LarpShop purchase
  views (`buy`, `buyOwned`, `buyfinal`, `buydone`, `buyItemCard`, `payNote`, `commitPurchase`,
  `buy.css` and the `store-buy` CSS) are removed. **Proceed to Purchase Screen** now opens The Wii U eShop's
  dialogs and pages: `buy_short` (insufficient funds, **Add funds** → `funds`, **Back to Purchase**
  returns to the title page and reopens the dialog), `buy_q` with the balance after purchase, and
  the original funds flow (Nintendo eShop Card, fake credit card `ccpay`/`cck`/`ccok`/`ccdo`,
  simulated wallet `wallet`, history `hist`, purchase record `purch`, ownership `ACQ`). Unpriced
  titles show the original note and download without a charge. **Purchase** is guarded against
  double clicks; it saves the purchase first, then hands the title to Download Management once
  (`/nus/system`) on the default destination (USB when present, otherwise System Memory). The
  download is tracked separately through `/nus/task`; a failure keeps ownership and offers
  **Retry Download** with no new charge. **Back to Purchase** on the funds pages returns to the
  product page and shows the dialog again; USB is chosen only when it has free space, otherwise
  System Memory. The LarpShop front end (Home, Catalogue, Search, product pages, artwork,
  navigation) stays in place.
- **Home menu title lookup fixed:** `store.js` mapped home tiles to a single USA-first NSUID list,
  so on the user's EUR console most tiles pointed at ids that do not exist in the EUR catalogue
  ("Title couldn't be found" / "This software does not exist."). `StoreMeta.homeHtml(resolve)` now takes
  a resolver from `eshop.js` (`storeTileTarget`): it resolves the tile in the loaded catalogue
  (`byId`), then by NSUID (`storeItemForNs`), then by normalised name (`storeNormName` strips
  ™/®/©, normalises apostrophes and dashes), and falls back to a catalogue search when the tile is
  not a title. Verified for EUR: all 14 title tiles open product pages and 32 list tiles open
  search lists.
- **Search and catalogue rows fixed:** the LarpShop stylesheets were loaded after the page CSS
  again in the wrong order, and search/result rows were not inside the LarpShop shelf container.
  The original order (LarpShop first, then `eshop.css`, then `store.css`) is restored, results use
  the shelf container, and `store.css` restores the shelf row box model (the global
  `box-sizing: border-box` and the generic `.platform/.publisher/.price` rules from
  `always02_01.css`, `wish01_01.css` and `data03_01.css` wrapped the action column under the
  title). Shelf star ratings are drawn with text because The Wii U eShop star sprite files are not in
  the package. Empty `store:` lists now say "No software was found." instead of the "acquired"
  message.
- **Startup and scrolling:** the page shows the eShop loading screen (`#boot`) from the first
  byte instead of a white screen. Only `eshop.css` and `store.css` block the first paint; the seven
  LarpShop stylesheets load asynchronously. `/catalog.json` and `/catalog-store.json` load in
  parallel and the home page appears as soon as the catalogue arrives. Home images use `data-src`
  and a lazy loader (3 images per 200 ms, top margin 920 px / bottom margin 200 px, scroll
  handling throttled to 120 ms, skipped when nothing is pending), and background refresh no
  longer re-renders the grid. Download polling while idle is 6 s instead of 2 s.
- **Audit follow-up:** Back to Purchase now goes to the product page and shows the purchase
  dialog again; USB storage is chosen only when it reports free space; `nusSystemStart()` keeps
  routing every NUS title to Download Management (or to the purchase first); the non-NUS purchase
  path has the same double-click and ownership guards; `/nus/system` and `/nus/task` share one
  `nn::nim` busy check.
- **Download Management:** the new `/nus/task?tid=` endpoint reports the real Download Management
  task state, size and progress from `nn::nim`; the title page, Download Status page and bottom
  strip read it. The old busy-state `/nus/system` poll path (`nusSystemRun`/`nusPoll`,
  `nusFinished`) is not used for purchases. `purch`, `dl` and `inst` stay separate.
- **Files:** `shop/ninja/js/eshop.js`, `shop/ninja/store/store.js`, `shop/ninja/store/store.css`,
  `shop/ninja/wood_index.html`, `shop/ninja/js/i18n.js`, `shop/ninja/css/eshop.css` (boot loading
  screen styles), `shop/ninja/store/css/buy.css` (deleted), `src/nus/nus_api.cpp`,
  `src/nus/nus_system.{h,cpp}`, `src/web_assets.cpp`, `data/store_catalog.json`,
  `tools/gen_web_assets.py`, `tools/web_probe/check.cpp`. `wood_index.html` loads `eshop.js?v=192`, `store.css?v=7`,
  `store.js?v=5`, `i18n.js?v=153`. `store.js` and `store.css` stay embedded; the rest of
  `shop/ninja/store/` is served from `sd:/wiiu/wiiu-eshop/store/`.
- **Checks:** `node --check` on `eshop.js`, `store.js` and `i18n.js`; `tools/nus_syntax/check.sh` (all
  9 files ok); `tools/web_probe/check.sh` (largest inflated page file 233,896 bytes < 262,144); host
  build `wiiu-eshop.wps` 7,325,434 bytes (MD5 `d16e7ed379190bf8065d2ce62b3f4587`); headless Chrome
  preview on the EUR catalogue with a mock plugin passed 29/29 checks: home tiles (EUR lookup,
  old bug reproduced), search and catalogue row layout, search navigation, product page,
  insufficient-funds dialog, funds page, Back to Purchase and Cancel, fake card $10, purchase
  dialog, single charge, failed download handed to DM once, retry without a new charge, live
  progress on title page and strip, no duplicate handoff while polling, Download Status card,
  reload persistence, Account Activity spent total. **Not tested on a real Wii U with this build.**

## Unreleased — LarpShop (original eShop) front-end in the store build; LarpShop files on SD; console asset fixes

- **"Failed to load plugin" toast at boot (likely fixed — needs a console boot):** the first LarpShop build embedded all 282
  LarpShop files (`shop/ninja/store/`) in `wiiu-eshop.wps` and was 11,815,634 bytes: `.rodata`
  13.90 MB + `.bss` 3.08 MB + `.text` 0.63 MB = about 17.6 MB of loader pools, plus an 11.8 MB
  file buffer. That is about 9.5 MB more than the working 7.25 MB build (12.6 MB pools + 7.25 MB
  buffer). The boot log showed The Wii U eShop itself loaded (`[16:12:57] ==== The Wii U eShop v1.5.16 ...
  loaded ====`), so the toast was most likely another plugin that no longer got memory after
  The Wii U eShop was loaded. The toast text includes the plugin's file path; if it repeats, that path
  names the plugin.
- **Fix:** the LarpShop page files are no longer embedded. `tools/gen_web_assets.py` keeps only
  `store.js` and `store.css` in `FILES` (143 page files + 3 catalogues, 252,947 bytes compressed,
  largest inflated 206,944 bytes <= `WEB_BUF_SIZE` 262,144; `WEB_BUF_SIZE` is back to 0x40000).
  `src/local_server.cpp` serves every other `/ninja/store/...` request from
  `sd:/wiiu/wiiu-eshop/store/<path>` in `web_send_sd()`: path check `store_rel_ok()` (only
  `[A-Za-z0-9._/-]`, no empty or hidden segment so no `..`, max 120 chars), then the dedicated
  FSA session `s_storeSd` (`sd_begin()` / `sd_open_read()` / `sd_read_seq()` in `src/sdfs.cpp`)
  under the new `s_storeMutex`, one request at a time. Inside the eShop the wut `fs:/` devoptab
  does not work (`src/sdfs.h`), so `fopen("fs:/...")` must not be used there: all SD access goes
  through FSA. `Content-Length` comes from the FSA file size; data is sent in chunks of the 8 KB
  session buffer, so files bigger than the shared inflate buffer (e.g. `meta/index.json`, 571 KB)
  stream fine. `Cache-Control: public, max-age=86400`, no-store for `index.html`. If
  `sd:/wiiu/wiiu-eshop/store/index.html` is missing (or the SD mount fails), it answers 200 with a
  "Store files are missing on the SD card" page and the diag gets one line `store:
  wiiu/wiiu-eshop/store/index.html is missing on the SD card`.
- **SD card data (new requirement):** `sd:/wiiu/wiiu-eshop/store/` must contain a copy of
  `shop/ninja/store/` (282 files, no `._*` files). It is copied (`diff -rq` clean) for this run.
- **Housekeeping:** `tools/web_probe/check.sh` now accepts `/ninja/store/...` links that exist in
  `shop/ninja/store/` and fails if any other `/ninja/store/` file is embedded; `README.md` install
  steps name the `sd:/wiiu/wiiu-eshop/store/` folder; `wood_index.html` loads `store.css?v=2` and
  `store.js?v=2` (the old `?v=1` copies could stay cached for a day on the console).
- **New build:** `wiiu-eshop.wps` 7,261,917 bytes, MD5 `63ebd786b3bfa57338e522e13f153d95`, `.rodata`
  0x8e6648, `.bss` 0x2938f4 (old working build 0x28f674; +0x4280 for the extra SD session),
  `.text` 0x9b290. Copied to `sd:/wiiu/environments/aroma/plugins/wiiu-eshop.wps` (MD5 matched);
  stale macOS `._wiiu-eshop.wps` removed. The 11.8 MB build did load and run on the console (log
  16:12:57); the smaller build is not yet run on the console.
- **Front-end:** the Home page runs the original LarpShop Nintendo eShop SPA
  (`/ninja/store/index.html`, vendored with `tools/import_store_meta.py`) in an iframe under the
  existing top bar. `shop/ninja/store/js/store-adapter.js` answers the SPA from The Wii U eShop
  catalogue and bridge (titles, metadata, search, prices, wish list, `ask_install`);
  `shop/ninja/store/js/store-integration.js` changes the title and shelf buttons to **Send to
  Download Management** (plus **Download to SD only** when `ask_install=1`), routes My Menu /
  Balance / Enter Download Code / Charts to The Wii U eShop pages, and falls back on missing CDN
  images. The Wii U eShop title page, shelves, search and My Menu (funds, cards, offers, wish list,
  ratings, downloads, status, activity, archived videos, settings) keep their existing backend.
- **Console-only fixes:** `tools/gen_web_assets.py` now embeds the store front-end's `message/messages-*.xml`
  files (`.xml` was not in the MIME list, so the console had no UI texts); `web_serve()` in
  `src/local_server.cpp` never caches `/ninja/store/index.html`; the embedded adapter, shim,
  integration, environment and CSS carry `?v=2`; the My Menu selectors in
  `shop/ninja/store/store.css` now match the parent markup (`#main .store-page#main-menu`), so the
  profile buttons and lists fit inside the page.
- **Checked:** `tools/nus_syntax/check.sh` ok; `tools/web_probe/check.sh` ok (all page links are
  embedded, from `assets.cpp` or in `shop/ninja/store/`; only `store.js` and `store.css` embedded
  under `/ninja/store/`); Docker build (`wiiueshop-build:nus`) ok, only the pre-existing
  `-Wunused-function` / `-Wformat-truncation` warnings in `nus_install.cpp` and `main.cpp`;
  generated assets 143 page files + 3 catalogues (largest inflated 206,944 bytes <= 262,144);
  `wiiu-eshop.wps` 7,261,917 bytes, MD5 `63ebd786b3bfa57338e522e13f153d95`, copied to the SD card
  (MD5 matched). SD folder `wiiu/wiiu-eshop/store/` has 282 files, same as `shop/ninja/store/`
  (`diff -rq` clean). Preview with the same split as the console (embedded list only, plus
  `/ninja/store/**` read from `shop/ninja/store/`, `/ninja/art/**` from `data/nus_art/`): home 43
  tiles, shelf (`#shelf?directory=9001`, 448 items, "Send to Download Management" buttons), title
  page Mario Kart 8 (text and art, button "Send to Download Management" -> parent download call,
  PC shows the expected "no plugin" dialog); no LarpShop request failed (only
  `/ninja/img/native/bg.png` and preview-only stubs 404). Earlier preview checks with only the
  embedded asset list: search ("zelda", 12 results), My Menu (not clipped); `import_store_meta.py`
  re-run gives identical assets. **Not verified on the console:** the new build (toast gone), the
  FSA SD streaming of the LarpShop files (the C++ serving code cannot run on the PC; the preview
  used a Python server with the same paths and headers), the missing-folder page,
  gamepad/touch/focus input, real Mii and icon loading, and the NUS -> Download Management
  handoff on the Wii U.

## Unreleased — Download Management is the default action; SD-only option behind a setting (run 29)

- **Run 28 result (console):** Download Management downloads and installs from Nintendo NUS for
  other titles too. The user confirmed Super Mario 3D World `0005000010145D00` v0 installed and
  is playable. The 11:01 diag copy shows the same title: `RegisterTitlePackageTask ->
  0000000000 code=0`, task `state=1 done=5236` (the TMD size; the copy ends there).
- **Title page (run 29):** for every NUS title the main blue button is now **Send to Download
  Management** (`nussys` -> `nusSystemStart()` -> `/nus/system`) instead of Download / Update /
  Redownload. Every other Download / Update button of a NUS title (search rows, Your Downloads,
  `download` / `dlgo` / `dlnow`) also runs the Download Management handoff (`startDownload()` ->
  `nusSystemStart()`).
- **Removed buttons:** **Remove from Download Management** (`nussysrm`, `nusSystemRemove()`,
  texts `nus_sys_remove_btn`, `nus_sys_removed`) and **Download and install** (`nusStart()`,
  `nusWhere()`, texts `nus_mode`, `nus_where`, `nus_install_btn`) are gone. The
  `/nus/system?tid=…&remove=1` endpoint stays in the plugin.
- **Settings -> Downloads -> Download to SD option** (existing toggle and ini key
  `ask_install`): off (default) = Download Management only; on = a NUS title page also shows a
  white **Download to SD only** button (`nussd` -> `nusSdOnly()` ->
  `/nus/download?...&install=0`, files stay in `sd:/install`, nothing is installed). The
  console's `ask_install=1` keeps its value. C++ changes are comments only; the ini key,
  `/askinstall` and the `/ping` field keep the name `ask_install`. The stale Space-section
  note (`nus_stage_note`, "The download is saved to the SD card first...") and the now
  unreachable direct-install branch of `nusFinished()` (`nus_done`) are removed.
- **Build:** `node --check` on `eshop.js` and `i18n.js` ok, the embedded page in
  `src/web_assets.cpp` matches the shop files; `tools/nus_syntax/check.sh` ok; Docker build ok
  (one pre-existing `main.cpp:466` warning); `wiiu-eshop.wps` 7,252,291 bytes, MD5
  `c55818937e2262405f58911c54f361e6`, sha256
  `ea27f66aebf7d2fb4b61dc05640bb8c48327bd0f598332a9bece1d0a0cb8dc99`; copied to the SD card
  (MD5 matched). **Not yet run on the console.**

## Unreleased — Download Management works for every title: EC URLs point at Nintendo NUS (run 28)

- **Run 27 result (console):** the Download Management download works. Mutant Mudds Super
  Challenge `00050000101CA800` downloaded and installed through the Download Management with
  the PC server (`/tmp/fake_ecs.log`: `tmd.0` 09:28:44, all 11 contents + hashed `.h3` files
  09:28:58..09:29:15). The user then tried Mario Party 10 `0005000010162E00` v16 and
  Super Mario 3D World `0005000010145D00` v0: both failed with `105-0955` (`sys-gone`). Cause: the
  debug server on the PC served one title only and answered `404 (other title)` for their
  TMDs (`tmd.16` 09:31:45, `tmd.0` 09:32:09), which NIM reports as 105-0955.
- **Fix (run 28):** the eight EC service URL fields no longer point at the PC server.
  `ec_point_urls_to_nintendo()` writes Nintendo's real URLs into the EC object's URL buffers:
  ECS `https://ecs.wup.shop.nintendo.net/ecs/services/ECommerceSOAP`, IAS
  `https://ias.wup.shop.nintendo.net/ias/services/IdentityAuthenticationSOAP`, CAS
  `https://cas.wup.shop.nintendo.net/cas/services/CatalogingSOAP`, NUS
  `https://nus.wup.shop.nintendo.net/nus/services/NetUpdateSOAP`, and the content prefix
  `http://ccs.cdn.wup.shop.nintendo.net/ccs/download` for +0x980..+0x98c. NIM now fetches
  `tmd.<version>`, the contents and the `.h3` files from Nintendo NUS itself for every title.
  The diagnostic -4069 / -4004 error-code label patches of runs 25/26 (`ec_label_4069()`) are
  removed: stock NIM error codes, no pool writes. Ticket, host repair, task list/remove,
  EC probe/force and the 45 s follow stay. The PC server (`tools/fake_ecs_server.py`) is not
  needed any more.
- **Checked:** NUS plain HTTP with UA `WiiU/PBOS-4.0/5.5.5E` and the `deviceId`/`accountId`
  query: MP10 `tmd.16` 200 9748 B (version 16, 107 contents: 12 hashed; 3,167,256,936 B with
  h3), SM3DW `tmd.0` 200 5236 B (version 0, 13 contents: 9 hashed; 1,784,643,824 B with h3),
  Mutant Mudds `tmd.0` 200 5140 B (same sha256 as before: 11 contents, 50,167,948 B with h3);
  same bytes with and without the query; content `00000000` of both titles equal with and
  without the query; Range -> 206. All 119 files of MP10 (107 contents + 12 `.h3`) and all
  22 files of SM3DW (13 contents + 9 `.h3`) answer 206 on NUS (`Range: bytes=0-0`) with sizes
  equal to the TMD (`Content-Range`). `tools/nus_syntax/check.sh` ok, Docker build ok (one
  pre-existing `main.cpp:466` warning), `wiiu-eshop.wps` 7,253,251 bytes, MD5
  `e2ae395e915243e0d3ef834932a02e4b`, sha256 `f959cad8…ee47`; copied to the SD card, MD5
  matched. **Not yet run on the console.**

## Unreleased — Download Management: run 27 build (real TMD server, old task cleanup, 45 s follow)

- **PC server (plan Step A):** `tools/fake_ecs_server.py` now serves the real TMD (saved as
  `tools/fake_nus/00050000101CA800/tmd`, sha256 `1ea7b0fb...f54f` checked) for `tmd` and
  `tmd.0` (with Range -> 206), answers `tmd.N` and `cetk` with 404, and serves `<cid>`, `<cid>.app`
  and `<cid>.h3` from Nintendo NUS over plain HTTP (cached in `/tmp/fake_ecs_cache/`;
  `--prefetch` fills it: 11 contents + 7 h3 files = 50,167,948 bytes, all sizes equal the TMD).
  Other paths keep the empty SOAP envelope. Every request gets one log line with the answer.
  curl tests from the Mac: tmd/tmd.0 200 5140 (same sha256), tmd.1/cetk/unknown/h3-missing 404,
  content 200, Range 206 with Content-Range, `.app` path same bytes, POST -> 200 SOAP.
- **Plugin (run 27, plan Step C):** the handoff resolves the nn_nim task list calls too and
  lists the tasks before the register call; a same-title task is removed first (105-0583
  guard). After a failed register the task list is logged before Finalize. The follow loop now
  runs 45 s with up to 12 progress lines (was 15 s / 4). The EC fill, URL and label code is the
  same as run 26; no new mask.
- Checked with `tools/nus_syntax/check.sh`, the Docker build (`wiiueshop-build:nus`), build
  `157cef090f8e08b7558806e3b7ef8aef` (7,254,021 bytes, rebuild after the comment-only
  double-check edits); `wiiu-eshop.wps` copied to the SD card,
  MD5 matched. The PC server is running on port 18080 with the cache filled. **Not yet run on
  the console.**

## Unreleased — Download Management: run 26 result and deep analysis plan (no new build)

- **Run 26 result:** the nup EC object `*(0xE23085D0)=e23d5fc0` is a different object from
  `*(0xE23086A4)`; with both forced connected and filled with the PC URLs, the register call
  sent `GET http://192.168.0.158:18080/ccs/download/00050000101CA800/tmd.0?deviceId=...&accountId=...`
  (UA WiiU/PBOS-4.0/5.5.5E) to the PC and ended with `0xE0573880 code=1053697` = 105-3697 =
  MCP_ES_ERROR_EXT_FAIL (raw MCP ES -100). The PC server answered the TMD request with the
  empty SOAP envelope, not a TMD. Hypothesis (not proven): that bad reply caused -100;
  open question if it comes back with a real TMD: which ES RPC returned -100.
- **Deep analysis (no build):** documented in `docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md`
  section 11: what built the URL (nup slot +0x24 is a URL builder only), the MCP ES error
  table, the real TMD and all 11 contents + h3 that Nintendo NUS still serves over plain HTTP
  to the PC (so the PC server can serve them), the step plan (PC server first, then one run
  with the same run 26 build) and a table of every remaining blocker with its guard.
- **Double-check pass (no build):** every number and table was re-derived from the IOSU image,
  the diag/log and NUS: the MCP ES raw->result table (18 entries), the URL builder fields and
  formats, the slot stubs, the TMD fields and the NUS answers. No correction was needed; the
  next action stays Step A of the plan (PC server), then one console run with the run 26 build.

## Unreleased — Download Management: label result and nup EC object (run 26)

- **Run 25 result:** `ec label: 21 patched, 0 kept, 0 failed`, then
  `RegisterTitlePackageTask -> 0xc0507000 code=1050224` (105-0224) after 6 s; no request to the
  PC server. 0xC0507000 = mapped -4004: the site 0 label (`[ec+0x984] == 0` in FUN_e21d0444)
  or a natural -4004 from other EC code.
- **Run 26 change:** (a) the 30 other literal-pool words that hold -4004 are moved to -4077
  (0xE052DA00), so a natural -4004 no longer matches the site 0 label; (b) the nup EC wrappers
  take the EC object from `*(0xE23085D0)` (nupObj + 0x58), not from `*(0xE23086A4)`; the
  probe, the connected force and the PC URLs now go to both objects when they differ.
- Details: `docs/IOSU_NIM_NOTES.md` ("Run 26 build") and
  `docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md` section 10.

## Unreleased — Download Management: -4069 sites labelled (run 25)

- **Run 24 result:** no EC request reached the PC test server, and `RegisterTitlePackageTask`
  still returned 105-0229 (`0xC0507280`) after 7 s. So the failing EC command does no HTTP to
  these URLs and stops at a local guard that returns -4069. New probes: `f0=00050010/10040300`,
  `b8=e23d53d8/e23d53e8/00000000`, tokens 0, state `?`.
- **Run 25 change:** `ec_label_4069()` gives each of the 21 literal-pool words that hold -4069
  (`0xFFFFF01B`) a different known EC error code (chosen with an emulation of the result mapper
  `FUN_e204fa20`). The call still fails (no mask), but the raw `RegisterTitlePackageTask ->
  0x...` result word names the EC return site that fired; the table is in
  `docs/IOSU_NIM_NOTES.md` ("Run 25 build").
- Details: `docs/IOSU_NIM_NOTES.md` ("Run 25 build") and
  `docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md` section 10.

## Unreleased — Download Management: EC service URLs point at a PC test server (run 24)

- **Run 23 result:** all eight EC service URL pointers were written (`ec url0..7 ... ok=1`),
  and `RegisterTitlePackageTask` still returned 105-0229 (`0xC0507280`) after 5 s with the
  URLs in place. So the URL zero checks were not the block either.
- **Run 24 change:** `ec_point_urls_to_pc()` writes plain-HTTP URL strings
  (`http://192.168.0.158:18080/...`, test server on the PC) into the EC object's URL buffers
  (+0x990, +0xa90, +0xb90, +0xc90, +0xe90, +0x1090) and points the eight URL fields
  (+0x970..+0x98c) at them. The server logs every request, so the EC request of the register
  path names the EC operation and what it sends (plain HTTP, no TLS). The PC server is
  `tools/fake_ecs_server.py` (start it before the console run; log `/tmp/fake_ecs.log`).
  `ec_probe()` now also logs the remaining EC fields +0x3f0/+0x3f4 and +0x4b8/+0x4bc/+0x4c0.
  Still no masks.
- Details: `docs/IOSU_NIM_NOTES.md` ("Run 24 build") and
  `docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md` section 10.

## Unreleased — Download Management: EC service URLs filled (run 23)

- **Run 22 result:** the forced EC connected flag (+0x3ea = 1) did not change the register
  result: `RegisterTitlePackageTask` still returned 105-0229 (`0xC0507280`) after 5 s, with
  `connected=1 err=0 tok=0` and no service URLs in the EC object.
- **Run 23 change:** `ec_fill_urls()` writes the eight EC service URL string pointers
  (+0x970 ECS, +0x974 IAS, +0x978 CAS, +0x97c NUS, +0x980/+0x984/+0x988/+0x98c content
  prefixes) with the default URL strings that are in the NIM image when a field is 0; the
  remaining -4069 (105-0229) return sites of the EC library check these URL fields. `ec_probe()`
  logs the URLs before and after the register call. Still no masks; the register call and the
  NIM worker run for real.
- Details: `docs/IOSU_NIM_NOTES.md` ("Run 23 build") and
  `docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md` section 10.

## Unreleased — Download Management handoff restored: forced eShop account connect (run 22)

- **Send to Download Management is back** on the title page (the button asks for the storage and
  hands the title to the Download Management again); `GET /nus/system?tid=…` (without `remove=1`)
  runs the handoff again and `/nus/status` has the `system` state and field again. The previous
  "Download and install" reroute is reverted, the result masks (EC, BOSS, MCP ES, FS) are gone.
- **New route:** the eShop account (EC) library in IOSU NIM is now understood: the EC object at
  `*(u32*)0xE23086A4` keeps the connected flag at +0x3ea, and EC commands return -4069
  (105-0229) while it is 0. Before `RegisterTitlePackageTask` the plugin sets +0x3ea = 1 and
  clears +0x3eb through Mocha, so the register call and the NIM worker thread run with the real
  results and the forced EC state. `ec_probe()` logs the EC object (error, flags, state,
  account ID, tokens, service URL strings) before and after the register call. The superseded
  diagnostic probes of runs 13, 19 and 21 are removed so the diag text keeps the run 22 lines.
- Details: `docs/IOSU_NIM_NOTES.md` ("Run 22 build") and
  `docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md` section 10.

## Unreleased — 105-3699 fix: the NUS button downloads and installs again (reverted by the run 22 entry above)

- **Send to Download Management is now Download and install.** Console runs 15-21 showed that a
  NIM download task cannot work on a console that has only a Pretendo account (PNID): NIM's
  register call needs the console's eShop account connect (it answers `105-0229`, hidden during
  the runs by four result-table masks), and the worker's install step then fails with
  **105-3699** (`MCP_ES_ERROR_EXT_NO_EXISTS`) because nothing was downloaded. The title page's
  NUS button (and `GET /nus/system?tid=…` for old callers) now asks where to install and starts
  the plugin's own NUS download and MCP install, the job that works with Inkay on and was
  already used by the normal download. **Remove from Download Management** stays, to clear an
  old task left in the Download Management.
- Removed with the handoff: `job_system()` and the handoff call in the job, the `system` job
  state and the `system` field of `/nus/status`, and the IOSU host patch that ran at Wii U Menu
  start and eShop open (`nus_system_early_host_fix()`; Inkay's hosts stay as Inkay sets them).
  `src/nus/nus_system.cpp` now holds only the Download Management remove call
  (`nus_system_remove()`) and the optional IOSU syslog start; the handoff research record is in
  `docs/IOSU_NIM_NOTES.md` and `docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md`.
- Store texts: button label `nus_sys_btn` = "Download and install" in 8 languages, new
  `nus_sys_rm_fail` ("Could not remove it from Download Management.") for a failed remove, and
  the unused handoff texts (`nus_sys_where`, `nus_sys_sending`, `nus_sys_wait`, `nus_sys_done`,
  `nus_sys_done_note`, `nus_sys_fail`, ten `nus_err_sys_*`) are gone; the `system` state
  handling in `eshop.js` is gone.

## Unreleased — Background downloads through the Download Management (NUSspli PR #500; superseded by the 105-3699 fix in between, wired again by the run 22 entry above)

- **Send to Download Management** in the NUS section of a title page (and `GET /nus/system?tid=…`)
  hands the title to the Wii U Download Management, after NUSspli PR #500. The plugin takes the
  public ticket from the `cetk` (or makes one with `nus_ticket_build()`), mounts the SLC ticket
  store with Mocha/FSA (`/dev/slc01` → `/vol/slc`), appends the ticket to the console's bucket only
  when the title has none (SD backup in `wiiu/wiiu-eshop/tickets`, verify, restore on failure), then
  calls `nn::nim::Initialize`, `RegisterTitlePackageTask(config, NULL, 0)` and `Finalize` with the
  0x18 config PR #500 found on a 5.5.5E console. The system downloads and installs the title in the
  background and in standby, and Download Management lists it.
- **Remove from Download Management** (`GET /nus/system?tid=…&remove=1`) removes the task again: it
  lists the tasks with `GetNumTitlePackages` / `ListTitlePackagesStatically` / `GetTitlePackageInfos`,
  finds the package ID by the title ID in the info block and calls `UnregisterTitlePackageTask`.
  Also offered in the `105-0583` error dialog.
- **Inkay and the Pretendo account stay on.** Before the handoff the plugin writes Nintendo's
  hosts back in the IOSU memory where Inkay points them at dead Pretendo hosts: the four icon
  hosts (`idbe-wup` / `idbe-ctr.cdn.pretendo.cc`) and the thirteen shop slots (eight
  `*.wup.shop` hosts: `ecs`, `nus`, `tagaya`, `pushmo`, `pushmore`; five `*.c.shop` SOAP slots:
  `ecs` base, `ecs`, `ias`, `cas`, `nus`). The repair makes the hosts Nintendo's with Inkay on,
  but it does not make the handoff work on a console with only a Pretendo account: run 12 showed
  that `105-0229` stays with all hosts Nintendo's (see below). Inkay off on a Pretendo account
  also breaks its sign-in (it asks for the PNID password and then for an NNID). The repair lasts
  until the next boot.
- Fix: the **Send to Download Management** button always answered "This content has no valid NUS
  title ID." It passed the item id where the title data was expected; it now looks up the title by
  id, like **Remove from Download Management**.
- Fix: ticket planting on a title with no ticket yet. The first console run showed the SLC mount
  and bucket read work, but the append failed. Most likely the bucket folder `apps/<4 hex>/` of
  that title was missing (NUSspli PR #500 never makes it); the new diag lines name the ticket
  file and the errno of a failed call, so the next run confirms it. The plugin now makes that
  folder (mode 0x660) when it is missing and removes it again on a failed write; it says "no
  ticket file left" when no file was made, and stops with an error when the ticket file cannot be
  checked, so it never removes a file it could not read. `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` now logs the errno of
  a failed stat, mkdir, open, write, close or remove of the ticket file.
- Fix: `105-0229` from the Download Management (second console run, 19:53; third run, 20:29;
  fourth run, 21:03; fifth run, 21:32). The ticket was planted, the icon host repair worked and
  `nn_nim Initialize` succeeded, then `RegisterTitlePackageTask` answered `105-0229`
  (`EC_CONNECT`, 8 s after `Initialize` in run 2, 16 s in run 5). Cause: Inkay points NIM's shop
  hosts at `*.pretendo.cc` hosts with no DNS record, so NIM's e-commerce (EC) client cannot
  reach the shop servers. The plugin puts Nintendo's strings back before the handoff
  (`nus-system: shop host: N repaired, N already Nintendo, N unknown`): 13 nim-boss slots, the
  eight `*.wup.shop` slots (`ecs` x2, `nus`, `tagaya` x2, `pushmo` x2, `pushmore`) and the five
  `*.c.shop` SOAP slots (`ecs` base, `ecs`, `ias`, `cas`, `nus`). Run 3 wrote all eight
  `*.wup.shop` strings and `105-0229` stayed. Runs 4 and 5 repaired 10 of the 13 slots: all
  five `*.c.shop` slots matched the 3DS-style `*.c.shop.nintendowifi.net` tail, and three
  `*.wup.shop` slots did not match the strings in the table. The run 5 diag log captured the
  bytes behind Inkay's NUL of those three:
  - `0xE2281964` (tagaya): tail `/latest_version\0`; the original is
    `https://tagaya.wup.shop.nintendo.net/tagaya/versionlist/%s/%s/%s/latest_version`
    (79 chars + NUL = the full 0x50-byte slot).
  - `0xE2282584` and `0xE22825B8` (pushmo d / c): tail `u\0`; the originals use `https://`, not
    `http://` (`.../pushmo/d/%s/%u`, `.../pushmo/c/%u/%u`, 51 chars + NUL = the 0x34-byte slot).
  `SHOP_HOSTS` has those originals now, so all 13 slots should match (`13 repaired`). Each of
  the five `*.c.shop` slots still names both Nintendo candidates, and a slot that matches neither
  stays as it is; its address and bytes go to the error dialog note (`... 3 unknown
  [1964:tail 2f6c61746573, ...]`; for other text, the bytes behind `https://`) and to the diag
  log (`nus-system: url slot <address> tail|cur <hex>`). See
  `docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md` §5. Still not console-tested: the three corrected
  strings and what the system does after a successful registration.
- **Run 6 and the build after it (2026-12-25).** Run 6 (`6b91a0e1…`) reported `105-0229 shop
  server unreachable (shop host 13 repaired, 0 already, 0 unknown)`: every shop slot holds
  Nintendo's string now and the error stays. The build after run 6 added two steps to the
  `105-0229` path, both only when Inkay's Pretendo text was found. First it logged NIM's EC
  account state (`GetAccountId`, `IsECommerceInfrastructureStandbyMode`), called
  `UnregisterECommerceAccount()` and asked `RegisterTitlePackageTask` again: the EC account
  (NIM's device token for the shop servers) may have been made while the dead Pretendo shop
  hosts were in place. Run 7 froze there, so this first step is removed again (see below).
  Second, when `105-0229` stays, it checks DNS and TCP port 443 from the eShop process to
  `ecs.wup.shop.nintendo.net`, `ias.wup.shop.nintendo.net`, `ecs.c.shop.nintendowifi.net`,
  `ias.c.shop.nintendowifi.net` and `account.pretendo.cc` (2 s each), and the note has `net
  ecs.wup+ ias.wup+ …` (`+` connected, `d` no DNS answer, `-` connect failed), then the shop
  host counts. This second step (the probe) stays in the current build.
- **PR #500 fidelity check (2026-12-25).** `nus_system.cpp` and `nus_ticket.cpp` were compared
  again line by line with NUSspli PR #500 (`src/nim.c`, `src/ticket.c`, `pdSystemDownload()`):
  call order, config fields and offsets, `ResultError` use, package lookup and removal, ticket
  bucket walk, public-ticket test and append/verify/restore all match. Kept on purpose: a fixed
  ticket ID and the `The Wii U eShop` header tag in generated tickets. No code change came from the
  check.
- **Run 7 froze the console; the extra `nn_nim` calls are out again.** Build
  `3b3ab7a5ee986468cc088da46c6a683c` ran on the console on 2026-12-25. The store showed "Adding
  to Download Management…" (plugin state `system`). After a few seconds the console froze with
  a looping sound and the owner had to power it off. The SD card had no `wiiu/wiiu-eshop/wiiu-eshop-note.txt`,
  and `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` was still the run 5 copy (21:34). The job keeps state `system`
  during `nus_system_handoff()` and during the new SD note write after it (`save_note_diag()`
  runs before `set_err()`/`NUS_DONE`), so the freeze came in one of those two.
  Candidates: (1) the new `nn_nim` calls after the 105-0229 register result (`GetAccountId`,
  `IsECommerceInfrastructureStandbyMode`, `UnregisterECommerceAccount`, a second
  `RegisterTitlePackageTask`), (2) the new SD writes from the eShop process (`sd_mkdirs()` /
  `sd_write_small()` of the note and the diag copy; the job had not written to the SD card
  during the handoff of runs 5 and 6), (3) a hang inside the first `RegisterTitlePackageTask`
  call (8 s in run 2, 16 s in run 5; "a few seconds" fits it too). Runs 5 and 6 returned the
  normal 105-0229 error. A hard freeze leaves no log, so the cause is not proven.
  The build after run 7:
  - removes `GetAccountId`, `IsECommerceInfrastructureStandbyMode`, `UnregisterECommerceAccount`
    and the retry: the handoff makes only the NUSspli PR #500 `nn_nim` calls (`Initialize`,
    `ResultError`, `RegisterTitlePackageTask`, `Finalize`);
  - keeps the probe (after `Finalize`, 105-0229 only) and copies the diag text to
    `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` through one helper `diag_snapshot()` (`src/sdfs.cpp`; it creates the
    `wiiu` folder first) at marks: before and after `Initialize`, before and after the register
    call, around `Finalize`, and before each probe host (one write per host; 10 writes in a
    failing handoff instead of 16);
  - adds a `time:` line (`hh:mm:ss`) to `wiiu/wiiu-eshop/wiiu-eshop-note.txt`, so an old note is easy to spot.
  The 105-0229 note is now `105-0229 shop server unreachable (net ecs.wup+ …; shop host 13
  repaired, 0 already, 0 unknown)` (`+` reachable, `d` no DNS answer, `-` connect failed).
  Build `92a511869bd21ff4d07c3371180bc639` (7,244,026 bytes); console run 8 is below. If the
  console froze after `UnregisterECommerceAccount()` had done its work, the account state may
  have changed: on the next boot check that the console still has the Pretendo account and that
  the eShop does not ask to sign in again.
- **Console run 8 (2026-12-26 11:54, build `92a511…`): no freeze, `105-0229` again.** The console
  did not freeze. The handoff made only the PR #500 `nn_nim` calls, ran the five network probes
  and wrote a new `wiiu/wiiu-eshop/wiiu-eshop-note.txt` (`time: 11:54:13`, `err: sys-shop`) and a new
  `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` (2,696 bytes); the store showed the `105-0229` dialog again. So the
  run 7 freeze came from the removed extra `nn_nim` calls, not from the SD writes or the probe.
  Diag: `RegisterTitlePackageTask -> 0xc0507280 code=1050229` 22 s after `Initialize` (8 s in run
  2, 16 s in run 5), then `nn_nim Finalize done` and the five probes, all `+`:
  `net ecs.wup+ ias.wup+ ecs.c+ ias.c+ account+`. DNS and TCP port 443 from the eShop process
  reach the repaired shop hosts, so NIM's EC client (in IOSU) fails for another reason.
- **Console run 9 (2026-12-26 13:07, build `5e8c3f6d2090d378fdd12274716107d5`): capture, NIM
  sent no request.** The console did not freeze and showed the `105-0229` dialog again; the SD
  card had a new note (`time: 13:07:34`, `err: sys-shop`) and a new diag copy (2,897 bytes).
  Diag: `shop host: 13 repaired`, `nn_nim Initialize -> 0000000000`, `ec-capture: POST /ps0
  soap="self-test"`, `nus-system: url capture: 13 shop slots -> 127.0.0.1:80, self-test sent`,
  then `RegisterTitlePackageTask -> 0xc0507280 code=1050229` 12 s later, `url capture restored:
  13 shop slots back to Nintendo`, `nn_nim Finalize done`, five probes all `+`, `nus-job: fail
  sys-shop`. So the eShop process can reach the plugin's listener on 127.0.0.1:80 (the self-test
  arrived), but NIM's EC client sent no request to the 13 shop slots while they held the capture
  URLs during the register call. The repair right before the register call is too late for NIM's
  EC client: it took its shop URLs before the handoff (the eShop applet uses NIM at startup; its
  code has an `ec_ticket_thread`). A URL without `https://` is also not proven to be accepted by
  NIM. The capture code is removed again.
- **Build after run 9: early host repair when the eShop opens.** `nus_system_early_host_fix()`
  in `src/nus/nus_system.cpp` runs from `after_open()` in `src/main.cpp` (the `FSOpenFile` hook
  for `initial.oma`; skipped when the plugin is disabled), right after the diag reset at eShop
  open and 27 s before the handoff in run 9. WUPS lifecycle hooks (`INITIALIZE_PLUGIN`,
  `ON_APPLICATION_START`) do not run in the eShop process: the WUPS backend
  (`WiiUPluginLoaderBackend`, `WUMS_APPLICATION_STARTS`) runs them only when `OSGetUPID()` is 2
  or 15 (Wii U Menu, game), so function patches such as `FSOpenFile` are the plugin's only entry
  there; the plugin globals are shared with the Menu process (the diag line `config read in
  menu: yes` in the eShop diag shows that). The repair writes Nintendo's icon (4) and shop (13)
  hosts back right away (same Mocha IOSU kernel repair as the handoff) and logs `nus-system:
  early icon host: N repaired, N already Nintendo, N unknown` and `nus-system: early shop host:
  ...` (or `nus-system: early host fix: Mocha unavailable`). The handoff repair stays and
  reports `0 repaired, N already Nintendo` when the early repair did the work. The register
  call runs with Nintendo's URLs and no capture. Build `10c6560da5f630832541f81623c93637`
  (7,244,615 bytes); not yet console-tested (run 10 is below).
- **Console run 10 (2026-12-26 14:00, build `10c6560da5f630832541f81623c93637`): the early
  repair ran, `105-0229` stayed; a second press failed in the plugin.** The console did not
  freeze and the store showed the `105-0229` dialog again; the SD card had a new note (`time:
  14:01:10`, `err: sys-shop`) and a new diag copy. Diag: eShop opened 13:59:44 (`early icon
  host: 4 repaired, 0 already, 0 unknown`, `early shop host: 13 repaired, 0 already, 0
  unknown`); handoff 14:00:18: `ticket bucket ok, ticket present`, `icon host: 0 repaired, 4
  already Nintendo, 0 unknown`, `shop host: 0 repaired, 13 already Nintendo, 0 unknown`, `nn_nim
  Initialize -> 0000000000`; `RegisterTitlePackageTask -> 0xc0507280 code=1050229` at 14:00:35
  (17 s after Initialize); `nn_nim Finalize done`; five probes all `+`; `nus-job: fail
  sys-shop`. So the 13 shop slots held Nintendo's hosts for the whole handoff and the register
  call still failed: NIM's EC client does not read the shop hosts from these slots at the
  register call; it took them earlier (before 13:59:44), while Inkay's dead Pretendo hosts were
  there. A second press of Send to Download Management at 14:01:10 ended in the plugin before
  NIM: `nus-job: fail sys-slc: SLC mount failed: MOCHA_RESULT_ALREADY_EXISTS (-4)`.
- **Build after run 10: host repair at Wii U Menu start and at the eShop's first sockets; SLC
  mount fix; nim-boss URL scan.** (1) `nus_system_early_host_fix()` now runs at four points,
  all in the same boot: Wii U Menu start (`ON_APPLICATION_START` in `src/main.cpp`, after
  Inkay's `INITIALIZE_PLUGIN` has patched the hosts and before the Menu's own NIM work), the
  eShop's first `socket_lib_init` (function patch in the eShop process), `initial.oma` open
  (`after_open()`), and the handoff. The diag lines carry the call site: `menu start`, `first
  sockets`, `eShop open`. `diag_reset()` at eShop open clears the lines written before it, so
  the results of the pre-open calls are kept in shared memory (`s_beforeOpen`) and written to
  the new session's diag text as one line: `nus-system: before eShop: menu start: icon 4
  repaired, 0 already, 0 unknown; shop 13 repaired, 0 already, 0 unknown` (plus `| first
  sockets: …` when the eShop initialized sockets before `initial.oma`). Reason: run 10 showed that the repair at `initial.oma` open is too
  late for NIM's EC client (it runs in IOS-NIM-BOSS and already had its shop hosts). A repair
  at Menu start is in place before the eShop starts, so the eShop-start path is covered too.
  (2) The handoff keeps the SLC ticket store mounted for the whole eShop process: no
  `Mocha_UnmountFS()` and no unmount at the end, and `MOCHA_RESULT_ALREADY_EXISTS` (-4) from
  `Mocha_MountFSEx()` counts as "store is up" (libmocha frees only its new entry; the first
  mount's devoptab and FSA client stay). The `/dev/mocha` handle is still closed on every
  exit of the handoff (`MochaHold`): libmocha keeps its state in this plugin's shared memory,
  so the Menu and the next eShop session must find it closed; closing the handle does not
  touch the mount. Reason: run 10's second press failed with `SLC mount failed:
  MOCHA_RESULT_ALREADY_EXISTS (-4)`, because Mocha's unmount does not free `/vol/slc`
  (FSAMount of the same path answers 0xFFFCFFEA again). (3) On a `105-0229` failure the handoff
  runs a read-only scan of IOS-NIM-BOSS memory (`0xE2280000-0xE26D0000`, 4.3 MB: from the
  first known URL slot `0xE2281964` to the region end, physical `0x13140000`; the strings,
  data, bss and heap of the module, not the code before it) with `Mocha_IOSUMemoryRead()` for
  `pretendo.cc` and writes each hit (address and string) to
  the diag text: `nus-system: scan <addr> <string>`, then `nus-system: scan (virtual): N hits
  (N shown), N reads, N ms`. Pretendo's own services stay (nppl, npns, npvk, npts, n.app, pls);
  a hit with a shop host name (ecs, nus, tagaya, pushmo, pushmore, ias, cas) is a copy NIM made
  for itself. Build `27da84ff5346c53193c47d91ad9a6951` (7,246,823 bytes). Checked with
  `tools/nus_syntax/check.sh` and the Docker build; not yet console-tested (run 11).
- **Console run 11 (2026-12-26 15:12, build `27da84ff5346c53193c47d91ad9a6951`): the Menu-start
  repair ran, `105-0229` stayed, and the page stayed on "Adding to Download Management…".** At
  boot the Menu repaired 4 icon slots and 13 shop slots (`before eShop: menu start: icon 4
  repaired, 0 already, 0 unknown; shop 13 repaired, 0 already, 0 unknown`); the eShop and the
  handoff then found them Nintendo's already (`0 repaired, 4/13 already`). The ticket was
  present, `nn_nim Initialize` succeeded, `RegisterTitlePackageTask` answered `0xc0507280
  code=1050229` 11 s later and `nn_nim Finalize done` was logged. Then the diag text stopped:
  no `scan` line and no new note (the note file was still run 10's, 14:01:10, `err: sys-slc`).
  There was no crash, no freeze and no error dialog; the page stayed in the `system` state
  forever. Cause: the first `Mocha_IOSUMemoryRead()` call of `nim_boss_url_scan()` never
  returned on this console (MochaPayload IOCTL 0x01 is a plain `memcpy` on the MCP), so the job
  thread stayed in that call. So `105-0229` is not caused by a leftover Pretendo URL in the 13
  shop slots or by a late repair (the slots were Nintendo's from Menu start): NIM's EC client
  fails for another reason (TLS or client certificate, account or IVS state, or an endpoint
  outside the 13 slots). The Menu-start repair is confirmed.
- **Build after run 11: the memory scan is removed; the handoff gives an error after 60 s; the
  IOSU syslog goes to a PC over TCP (diagnostic).** (1) `nim_boss_url_scan()` and its
  `Mocha_IOSUMemoryRead()` call are removed; the plugin does not call `Mocha_IOSUMemoryRead()`
  again (the kernel read/write calls `Mocha_IOSUKernelRead32/Write32` work and stay). (2)
  `nus_job_status()` in `src/nus/nus_job.cpp`: when the job is in the `system` state for more
  than 60 s (`NUS_SYSTEM_LIMIT_MS`), the status becomes `state: "error"`, `err: "sys-timeout"`,
  `msg: "no answer from the Download Management after 60 s; the task may still be added"` (a
  sticky flag, so `/nus/status`, the store watcher and the summary all see it), and the store
  shows an error dialog instead of "Adding to Download Management…" forever. The job thread
  keeps its call; closing the eShop frees the job (`nus_job_forget()`), and
  `handle_system_remove()` refuses while `nus_job_busy()` (the stuck thread may still be
  inside nn::nim). New store text `nus_err_sys_timeout` (8 languages). (3) Diagnostic for the
  next run, off by default (ini `iosu_syslog=1`): the plugin starts Mocha's TCP syslog server in
  the MCP (`Mocha_StartTCPSyslogLogging(false, 0)`): `nus_system_syslog_start()` at Wii U Menu
  start (log line `IOSU syslog over TCP: start 0`) and the same call in the handoff (diag line
  `nus-system: IOSU syslog over TCP -> 0`). A PC on the local network listens on TCP 7965 and
  sends the text `WIIU_TCP_SYSLOG_BEACON_V1` to UDP port 4445 of the console; the console then
  connects to the PC and sends its IOSU syslog (NIM, EC, NSEC; the history buffer first); the
  PC sends a `0x00` byte about once a second to keep the connection. The log should show why
  NIM's EC client answers `EC_CONNECT`. The server stays on until power-off
  (`Mocha_StopTCPSyslogLogging()` ends it). Build `bd9f4fad04c517c65e43ba6d53202ce1`
  (7,246,680 bytes). Checked with `tools/nus_syntax/check.sh` and the Docker build; not yet
  console-tested (run 12).
- **The dialog note now goes to the SD card.** At every job failure and at the end of the
  Download Management handoff the job writes `wiiu/wiiu-eshop/wiiu-eshop-note.txt` with the whole note (`tid:`,
  `ver:`, `time:`, `err:`, `msg:` lines; the `msg` line is the text the error dialog shows under
  its title) and copies the full diag text to `wiiu/wiiu-eshop/wiiu-eshop-diag.txt`, through the job's own open
  SD session (`diag_snapshot()` in `src/sdfs.cpp`), before the store gets the result. Every job
  failure is logged as `nus-job: fail <err>: <msg>`, and the diag text gets
  `nus-system: note written to wiiu/wiiu-eshop/wiiu-eshop-note.txt: yes|no`. Before, the note existed only in
  the dialog and in the memory log that the Wii U Menu writes when it gets the screen back; runs
  3, 4 and 6 ended before that, so the note was lost. Run 7 (`3b3ab7…`) had an earlier form of
  this code; the freeze may have been in it (see above). A failure before the job opens the SD
  card leaves the note of an older run; its `time:` line shows that.
- Own messages for `105-0583` (already in Download Management), `105-0601` (already installed),
  `105-0955` (file gone), `105-1017` (icon download failed), `105-0229` (eShop connection
  failed; see the run 12 entry) and other `105-xxxx` codes.
  Diagnostic lines `nus-system: …` appear in `wiiu/wiiu-eshop/wiiu-eshop-diag.txt`.
- **Console run 12 (2026-12-26, build `bd9f4fad04c517c65e43ba6d53202ce1`): `105-0229` again,
  no freeze; PR #500 triple-check and `wiiuEC` reverse engineering.** The ticket was present, the
  icon and shop hosts were "already Nintendo", `nn_nim Initialize` succeeded,
  `RegisterTitlePackageTask` answered `0xc0507280 code=1050229` after 12 s, `nn_nim Finalize done`
  and the five probes were all `+`. The store showed the error dialog and wrote the note
  (`err: sys-shop`); the IOSU syslog over TCP gave only the old history replay, no live NIM
  lines.
  - **The NUSspli PR #500 port is correct.** Compared again with the PR diff and comments: the
    0x18-byte config (`tid` u64, `version` u32, `type` 0 game/demo / 1 update / 2 DLC, `device1`
    and `device2` 1 internal / 2 USB, `unknown15 = 1`, `postDownload = 1`), `Initialize` ->
    `RegisterTitlePackageTask(cfg, NULL, 0)` -> `Finalize`, errors through
    `nn::nim::ResultError`, `UnregisterTitlePackageTask(packageId)`. The PR author tested games,
    demos, updates and DLC on internal memory and USB, with Inkay off and a user that has a
    Nintendo Network ID. The test title's `tmd` and `tmd.0` answer 200 (version 0), so the config
    version is right.
  - **The `wiiuEC` bridge is the same NIM call.** In the eShop applet (`wave.elf`) the
    `wiiuEC.registerTitleDownloadTask` handler calls
    `nn::nim::util::MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy` and
    `RegisterTitlePackageTask`, like the plugin. Inkay's eShop applet patch (`eshop_applet.cpp`)
    only changes the eShop page URL, its allowlist entry and the applet's root CA; the applet's
    EC library still uses Nintendo's servers. So a bridge fallback would fail the same way on a
    Pretendo account and was not added.
  - **Why `105-0229` stays (strong evidence, not proven):** most likely NIM's eShop (EC)
    connection needs the console's Nintendo eShop account state (a Nintendo Network ID user at
    Nintendo's servers). A Pretendo account (PNID) does not exist at Nintendo. Runs 9-12 show
    that the shop hosts, the network and the registration config are fine: NIM sends no request
    to the 13 repaired shop slots before the error. The plugin cannot repair this. With only a
    PNID, use the direct NUS install, which works with Inkay on. For Download Management, use a
    user with a Nintendo Network ID and turn Inkay off for that session (the setup the PR author
    tested; not yet tried with this plugin).
  - New `105-0229` texts: the dialog title is now "Download Management could not open the
    console's Nintendo eShop connection (105-0229)." (8 languages, `nus_err_sys_shop` in
    `shop/ninja/js/i18n.js`) and the note says that all shop servers answer, that most likely NIM
    needs a Nintendo Network ID eShop account and that a Pretendo account has none. The five
    probes and the shop repair counts are in the diag log only. Build
    `df2d4f7a3fb670f00113393c96594122` (7,246,477 bytes); checked with `tools/nus_syntax/check.sh` and the Docker
    build; the new texts are not console-tested yet. Also fixed in this build:
    `handle_system_remove()` in `src/nus/nus_api.cpp` left its `msg[288]` buffer uninitialised
    before `json_str()`, so a failed `GET /nus/system?remove=1` could carry stack bytes in the
    JSON reply even when the message was empty.
- **Run 13 probe build (2026-12-26, build `6fc1bd0b9b319ff13fd0da2281c6ee63`, not console-tested yet): IOSU NIM reverse engineering and `nimprobe` diag lines.** The decrypted IOSU image was analysed with corrected ELF offsets (true VA = old VA - 0x604); notes and addresses are in `docs/IOSU_NIM_NOTES.md`. The register path (`FUN_e20155d8` -> `FUN_e2019c3c`) calls a vtable method on the object behind `ctx+0x24` (`ctx = *0xE230D030`); this is the only call that can return `0xC0507280`. Before `RegisterTitlePackageTask` the handoff now logs about five `nus-system: nimprobe ...` lines: the state pointer with its register-path fields, then for the objects behind `ctx+0x24`, `ctx+0x144` and the NnNup object at `0xE22F7000+0x11578` its pointer, vtable pointer (checked to be in rodata) and first eight vtable entries. Diagnostic only.
- **Run 14 build (2026-12-26, build `e5718801d5f4165d402093bfc39ceb84`, 7,247,650 bytes; not console-tested yet): EC_CONNECT error literal patch.** The run 13 probe diag showed `RegisterTitlePackageTask -> 0xc0507280 code=1050229` with `ctx = 0xE230CAE0`; the objects behind `ctx+0x24` (0xE230CFA0, vtable 0xE2280C6C), `ctx+0x13c` (vtable 0xE2280F0C) and `ctx[0]` (NnNup, 0xE2308578, vtable 0xE22801E8) were logged and mapped. In IOSU NIM the only source of `0xC0507280` is `FUN_e204fa20(-4069)` through one literal word at `0xE204FC6C`; the EC library returns -4069 when its connected flag (`*(char*)(ECobj+0x3ea)`) is 0 (`FUN_e21d68e0`/`e21d68d8`, EC wrappers 0xE203D8E4..0xE20482F4). Before `api.reg` the handoff now writes 0 over that literal with `Mocha_IOSUKernelWrite32` (read back; diag line `nus-system: ec map patch at e204fc6c: old=... new=... ok=...`), so `FUN_e204fa20(-4069)` returns 0 and the EC wrappers take their success branch (result `{0, 0}`). The patch lasts until reboot and is global: every NIM EC operation that returns -4069 then reports success, which may mask a real EC failure in later download or install steps. Notes and addresses: `docs/IOSU_NIM_NOTES.md`.
- **Console run 14 (2026-12-27, build `e5718801d5f4165d402093bfc39ceb84`): `105-3543`
  (`BOSS_TASK_INVALID_TASKRECORD_VALUE`); the EC patch worked.** The note
  (`wiiu/wiiu-eshop/wiiu-eshop-note.txt`, `time: 01:07:00`) says `err: sys-refused`,
  `msg: Download Management refused it: 105-3543`: the register call got past the EC gate. The
  diag copy was lost (the next boot's Menu-start save overwrote `wiiu/wiiu-eshop/wiiu-eshop-diag.txt`), so the
  patch and register diag lines were not captured. `105-3543` means NIM's BOSS task-record check
  refused the task. Raw `0xE056EB80` has
  one source in the NIM image: the result table entry at `0xE20529F8` (case 2 of
  `FUN_e20527bc`), used by `FUN_e20375b4` <- `FUN_e2035f50` / `FUN_e2066324`. The diag file on
  the SD card was overwritten by the next boot's Menu-start save (fixed in run 15). Notes:
  `docs/IOSU_NIM_NOTES.md`.
- **Run 15 build (2026-12-27, build `1e1ee796eadb5c70159c0665f57d7f4f`, 7,247,961 bytes; not
  console-tested yet): BOSS task-record result patch; diag overwrite fix.** Before `api.reg` the
  handoff also writes 0 over `0xE20529F8`, so BOSS status 2 maps to 0 (success) in
  `FUN_e20375b4` and its callers (`iosu_patch_word_zero()`: read, check old == `0xE056EB80`,
  write 0, read back; diag line `nus-system: boss record map patch at e20529f8: old=... new=...
  ok=...`; a second handoff in the same boot finds 0 and logs `ok=1`). The EC patch uses the same
  helper. The patch is global until reboot, like the EC patch, and masks the BOSS check, not its
  cause. New `105-3543` note text (`sys-refused`: `105-3543 the Download Management task record
  check failed`). `save_eshop_files()` in `src/main.cpp` now returns when `g_runs == 0`, so the
  Menu-start diag text no longer overwrites `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` of the last eShop session.
  Checked with `tools/nus_syntax/check.sh` and the Docker build (`wiiueshop-build:nus`).
- **Console run 15 (2026-12-27, build `1e1ee796eadb5c70159c0665f57d7f4f`): both patches
  worked; `105-3699` (`MCP_ES_ERROR_EXT_NO_EXISTS`); the diag file is kept now.** Diag:
  `nus-system: ec map patch at e204fc6c: old=c0507280 new=00000000 ok=1`,
  `nus-system: boss record map patch at e20529f8: old=e056eb80 new=00000000 ok=1`, then
  `nus-system: RegisterTitlePackageTask -> 0xe0573980 code=1053699` after 34 s; note
  `err: sys-refused`, `msg: Download Management refused it: 105-3699`. The register call got
  past the EC gate and the BOSS task-record check. `105-3699` is
  `MCP_ES_ERROR_EXT_NO_EXISTS` (name table group `0x00073980` at `0xE221B7D8`). Raw
  `0xE0573980` has one source in NIM: the result pool word at `0xE2053018`, case `-102` of the
  mapper `FUN_e2052AA4`, called from the result normalizer `FUN_e20573EC`. Notes:
  `docs/IOSU_NIM_NOTES.md`.
- **Run 16 build (2026-12-27, build `e0c4fd28779d18829a4b4e2106122c87`, 7,247,851 bytes; not
  console-tested yet): MCP ES result patch.** Before `api.reg` the handoff also writes 0 over
  `0xE2053018` (the three result masks are now one table, `RESULT_MASKS`, through
  `iosu_patch_word_zero()`; check old == `0xE0573980`, read back; diag line
  `nus-system: mcp es map patch at e2053018: old=... new=... ok=...`), so the mapper's case
  `-102` returns 0 (success). The EC and BOSS patches stay. The patch is global until reboot
  and masks the MCP ES result, not its cause. Checked with `tools/nus_syntax/check.sh` and the
  Docker build (`wiiueshop-build:nus`).
- **Console run 16 (2026-12-27, build `e0c4fd28779d18829a4b4e2106122c87`): all three patches
  worked; `105-3012` (raw `0xE055E200`).** Diag (`wiiu/wiiu-eshop/wiiu-eshop-diag.txt`, 3391 bytes, kept):
  `nus-system: ec map patch at e204fc6c: old=c0507280 new=00000000 ok=1`,
  `nus-system: boss record map patch at e20529f8: old=e056eb80 new=00000000 ok=1`,
  `nus-system: mcp es map patch at e2053018: old=e0573980 new=00000000 ok=1`, then
  `nus-system: RegisterTitlePackageTask -> 0xe055e200 code=1053012` after 24 s; note
  `err: sys-refused`, `msg: Download Management refused it: 105-3012`. The register call got
  past the EC, BOSS task-record and MCP ES checks. `105-3012` has two name table groups at
  header `0x5E200` (`0xE220F610`: `FS_STATUS_PERMISSION_ERROR`, `FS_STATUS_END`; `0xE22110D4`:
  `ACP_INITIALIZE_ERROR` ...), so the name is not proven. Raw `0xE055E200` has three hits in
  NIM: the canonicalizer literal `0xE2013398` (`FUN_e2013258`), the compare constant
  `0xE203B5CC` (a consumer) and the mapper literal `0xE204FF04` in `FUN_e204fc88` for input
  `0xFFFCFFE9`. Register path: `FUN_e20155d8` -> `FUN_e2013158` -> `FUN_e2013138` ->
  `FUN_e2040940` -> `FUN_e21faea4(obj[0], "/vol/storage_mlc01/usr/save/system/nim/title")`;
  `FUN_e21faea4` returns `0xFFFCFFE9`, mapped by `FUN_e204fc88` to `0xE055E200`. Notes:
  `docs/IOSU_NIM_NOTES.md`.
- **Run 17 build (2026-12-27, build `a6c980aeb415d60ed6df39a2e683be4e`, 7,247,901 bytes; not
  console-tested yet): FS-status mapper result patch.** Before `api.reg` the handoff also writes
  0 over `0xE204FF04` (fourth row of `RESULT_MASKS`; check old == `0xE055E200`, read back;
  diag line `nus-system: fs map patch at e204ff04: old=... new=... ok=...`), so
  `FUN_e204fc88(0xFFFCFFE9)` returns 0 (success) and `FUN_e2040940` returns 0. The EC, BOSS and
  MCP ES patches stay. The patch is global until reboot and masks the FS-status result, not its
  cause. Checked with `tools/nus_syntax/check.sh` and the Docker build (`wiiueshop-build:nus`).
- **Console run 17 (2026-12-27, build `a6c980aeb415d60ed6df39a2e683be4e`): the register call
  succeeded; the title showed in the Download Management; nothing was downloaded or installed.**
  Note (`wiiu/wiiu-eshop/wiiu-eshop-note.txt`, `time: 12:15:00`): `err: (none)`, `msg: added to the Download
  Management (existing ticket)`. The diag text of this session is lost: the next eShop session
  (12:15:56) reset the diag text and its lines replaced `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` (1353 bytes).
  That diag shows a remove attempt: `nus-system: remove 00050000101ca800 from the Download
  Management`, `nus-system: nn_nim Initialize -> 0000000000` (12:16:14), then nothing; most
  likely the store's remove request timed out (15 s JS timeout) and the eShop closed at
  12:16:30. So the remove
  blocked (or crashed) inside `GetNumTitlePackages` / `ListTitlePackagesStatically` /
  `GetTitlePackageInfos`; the remove of a real task was not tried before. The title was seen
  in the Download Management list, so NIM most likely answered the list calls then.
  Run 18 adds the diagnostics. Notes: `docs/IOSU_NIM_NOTES.md`.
- **Run 18 build (2026-12-27, build `2ec78b948823b0d4651ff0409aa7a020`, 7,249,192 bytes; not
  console-tested yet): task-state diagnostics.** The four result masks are unchanged. After a
  successful handoff (after the note is saved and the store can see "done") `job_system()` calls
  `nus_system_task_report()`: it opens nn::nim, reads `GetNumTitlePackages` /
  `ListTitlePackagesStatically` / `GetTitlePackageInfos` and writes one diag line per 0x50-byte
  info block (`nus-system: task N pkg=... tid=... state=... err=... code=... total=... done=...`,
  state 0 Pending, 1 Downloading, 2 Download complete, 3 Pending, 4 Installing, 5 Installed,
  6/7 Error), with a `task report: <call> ...` mark before each call. The report and the remove
  path share one list routine (`nim_list_infos()`), with step marks before
  `GetNumTitlePackages`, `ListTitlePackagesStatically` and `GetTitlePackageInfos` and
  `nim_diag_info()` for each task; the remove path also marks `UnregisterTitlePackageTask`.
  `code=` is 0 when both `err=` words are 0. `save_note_diag()` also writes
  `wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt` (`diag_snapshot_to()`), so a later eShop session cannot overwrite
  the diag text of the last job. `nus_api_forget()` clears `s_sysRemoveBusy` (the blocked remove
  of run 17 left it set for the next session). If the report blocks (no `task report: done`
  line), Send and Remove answer `busy` until the eShop is closed once. Checked with
  `tools/nus_syntax/check.sh` and the Docker build (`wiiueshop-build:nus`).
- **Console run 18 (2026-12-27, build `2ec78b948823b0d4651ff0409aa7a020`): register OK, the
  Download Management showed "Installed" within seconds, nothing was downloaded or installed.**
  Super Mario 3D World `0005000010145d00` v0, fake ticket, USB. Note: `err: (none)`, `msg:
  added to the Download Management (fake ticket)`. Diag: `RegisterTitlePackageTask ->
  0000000000 code=0` at 13:02:00 and the task report in the same second: `task 0
  pkg=0000000000000023 tid=0005000010145d00 ... state=4 err=00000000/00000000 code=0` (state
  4 = Installing). The Download Management applet opened at 13:02:31 and showed Installed
  (state 5). The state 4 was set by NIM's worker thread while the four global masks were still
  in place. Run 19 restores the masks after the register call and follows the task state.
  Notes: `docs/IOSU_NIM_NOTES.md`.
- **Run 19 build (2026-12-27, build `9b8515603e118331ede44fbfc0755c01`, 7,251,545 bytes; not
  console-tested yet): masks only during the register call; MLC title-folder probe; task state
  follow.** `iosu_restore_word()` writes the original words back right after `api.reg()`
  returns (`nus-system: <name> map restore at ...: old=... new=... ok=...`), so the NIM worker
  gets the real results instead of masked successes as early as the plugin can (the register
  handler adds the task to the NIM list before it returns, so the worker may still run steps
  while the masks are in place). `nus_system_task_report()` first probes NIM's title folder on
  the internal memory (`nus-system: mlc probe: unlock=...`, `nus-system: mlc stat <name> ->
  <status> size=...`, `nus-system: mlc title dir (<n>): ...`), the path of the register step
  that answered 105-3012 in runs 16/17, then follows the task state for up to 15 s
  (`nus-system: follow t=<ms> <idx> st=<state> e=<err0>/<err1> c=<code> done=<bytes>`: first
  sample always, later lines on every state or error change and at most four progress lines;
  the task line and every follow line go to both SD copies, `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` and
  `wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt`).
  Checked with `tools/nus_syntax/check.sh` and the Docker build (`wiiueshop-build:nus`).
- **Console run 19 (2026-12-27, build `9b8515603e118331ede44fbfc0755c01`): masks restored; the
  worker reports `105-3699` in the install step.** Mutant Mudds Super Challenge
  `00050000101ca800`, target USB, ticket present; note `msg: added to the Download Management
  (existing ticket)`. Diag (4993 bytes): four `map restore ... ok=1` at 13:51:16 right after
  `RegisterTitlePackageTask -> 0000000000 code=0`; the MLC title folder exists
  (`download_bitmap/,idbe/,title_package_context.exi`); task at state 4; follow `st=4` ->
  `st=7 e=e0573980 c=1053699` at 4.5 s. The Download Management showed Error 105-3699 and the
  owner deleted the task. The target was USB (run 19 read the error as a missing USB drive;
  run 20 disproved that); `105-3699` = `MCP_ES_ERROR_EXT_NO_EXISTS`. Notes:
  `docs/IOSU_NIM_NOTES.md`.
- **Run 20 build (2026-12-27, build `937615608a85a26e074598ec8cd29cc2`, 7,252,548 bytes; not
  console-tested yet): USB refusal and target storage probe; store assets regenerated.**
  `job_system()` (`src/nus/nus_job.cpp`) asks `nus_free_space(true, ...)` for a `to_usb` send
  before the cetk fetch, the ticket and nn::nim (`nus-system: target storage: usb query=...
  free=...`); with no USB storage it answers `sys-nodev` (store text `nus_err_sys_nodev`, 8
  languages). `nus_system_handoff()` logs both storages (`nus-system: target storage: mlc
  query=... free=..., usb query=... free=...`). `python3 tools/gen_web_assets.py` regenerated
  `src/web_assets.cpp` (it was from Dec 25 while the store JS was newer, so the earlier
  builds carried older store files); the build now embeds the current `eshop.js` and
  `i18n.js`. Masks and follow unchanged from run 19. Checked with `tools/nus_syntax/check.sh`,
  `node --check`, the decompressed asset check and the Docker build.
- **Console run 20 (2026-12-27, build `937615608a85a26e074598ec8cd29cc2`): same `105-3699` with the NAND target and the USB drive attached.** Mutant Mudds Super Challenge `00050000101ca800` v0, ticket present, target System memory (`dev=1/1`). Diag: `target storage: mlc query=1 free=144056320, usb query=1 free=123598725120` (USB drive present), four `map restore ... ok=1`, task `state=4`, follow `t=501ms st=4` then `t=3529ms st=7 e=e0573980 c=1053699 done=0`. The target storage is not the cause; the run 19 reading (USB target with no drive) is wrong. No more NAND tests: USB target only.
- **Run 21 build (2026-12-27, build `d3f92c3755b2754dcca0ddf1be57e2ce`, 7,253,279 bytes; not console-tested yet): task-object probe (install path).** `nim_task_probe()` in `src/nus/nus_system.cpp` runs after `nim_mlc_probe()` in `nus_system_task_report()`: it reads the NIM task list through Mocha IOSU reads (`ctx = *(0xE230D030)`, 64 task pointers at `ctx+0x28`) and logs, for up to 4 tasks, `task+0xa1` (device), `task+0x70` and `task+0x474` (install path pointer and text, the string handed to MCP ES ioctl 0xF2): `nus-system: task probe <n>: slot=<i> task=<ptr> dev=<1/2> p70=<ptr> pathp=<ptr> path="<text>"`. The `sys-nodev` text and its 8 store translations now say "no USB storage is connected; connect a USB drive" (no System memory hint); `python3 tools/gen_web_assets.py` regenerated `src/web_assets.cpp`. Checked with `tools/nus_syntax/check.sh`, `node --check` and the Docker build (`wiiueshop-build:nus`); `wiiu-eshop.wps` copied to the SD card, MD5 matched.
- **Not yet proven end to end on a console.** The ticket plant in a new bucket folder, the icon
  host repair, the shop slot repair (13 of 13 slots in run 6), `nn_nim Initialize`, the network
  probe, the URL capture (run 9), the `wiiu/wiiu-eshop/wiiu-eshop-note.txt` note and the `wiiu/wiiu-eshop/wiiu-eshop-diag.txt`
  copy from the eShop applet work (console runs 1-9 of 2026-12-25/26); `RegisterTitlePackageTask`
  failed with `105-0229` (run 12), then `105-3543` after the EC patch (run 14), then `105-3699`
  after the BOSS patch (run 15), then `105-3012` after the MCP ES patch (run 16); in run 17 the
  register call succeeded and the title showed in the Download Management, but the task was not
  downloaded or installed and a remove blocked in nn::nim; run 18 showed the task at state 4
  (Installing) right after the register and "Installed" in the Download Management while
  nothing was downloaded; run 19 restored the masks right after the register and the worker then failed its install step with 105-3699; run 20 refuses a USB send without USB storage and gave the same 105-3699 with the NAND target and the USB drive attached (the target storage is not the cause); no NAND tests are planned (USB target only); run 21 logs the install path NIM hands to MCP ES. What makes NIM download the task is still untested. The early host repair at `initial.oma` open (run 10), the Menu-start and
  first-sockets repairs and the SLC mount fix (run 11) work; the 60 s timeout was not exercised
  in run 12 (no `sys-timeout` line in the diag); the IOSU syslog over TCP gave no live NIM lines
  (run 12); the new `105-0229` texts (build after run 12) are not console-tested yet. The direct NUS download (MCP) is unchanged.
- Build fix for the current WUT: `OSThreadEntryPointFn` now takes `void *`; the thread entry casts
  in `assets.cpp`, `local_server.cpp`, `news_watch.cpp` and `nus_job.cpp` are updated.
- Docs: PR #500 result and the v1.1 tracer run are recorded in
  `docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md`.

## 1.6.0 — Download Management work removed; research plan restarts

- Removed the Download Management feature: the title-page ticket row, the DM buttons and dialogs, the `wiiuEC` calls, the Grove page, the ticket probe/write/list endpoints, the SLC bucket code (`src/dm_ticket.*`), the `dm_experimental` setting, the `dm_*`/`grove_*` strings, and the old DM docs and probe.
- The direct NUS install (NUSspli backend) is unchanged. This is the install path the store uses now.
- New plan: [docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md](docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md). It records the research, the proven and unproven routes, the risks, and the next steps.
- Version strings are **1.6.0**.

## 1.5.16 — Grove support, done the way Grove does it

- Settings → Downloads → **Grove (Pretendo)** opens a Grove page with **RetroArch** and **Nintendont**. Each row calls `wiiuEC.ticketDownloadSync` and, 2 s later, `wiiuEC.registerTitleDownloadTask`, exactly like `refs/Grove/public/js/grove.js`. **No file is written.**
- A refused ticket **stops the flow** with one message: the console's ticket server refused it, and Grove needs Pretendo (Inkay and a PNID). It does not send a doomed task.
- The ticket scan answered `-6` (not found) on both bucket paths in one session, so the applet did not reach the ticket folder then; the 1.5.9 log showed a write succeed, so this may depend on the session or Mocha. The store does not rely on the write. NUSspli writes tickets from its own app, not inside the eShop applet.
- Grove does not write a ticket either: it asks the console's ticket service (ECS). With Pretendo on, that server returns the demo ticket; with Nintendo's server it cannot. Sigpatches skip signature checks but do not create a ticket.
- The two demo-ticket test rows are now the Grove page; the old Settings rows and their note are gone.
- Version strings are **1.5.16**.

## 1.5.15 — The scan reports the folder code and the list code separately

- 1.5.14 could report the missing `title.list` error (`-6`) as the ticket-folder error, which hid an access error (`-9`) on the folder. The two codes are now tracked and shown separately, in the dialog and the log (`folder st=… list st=…`).
- A ticket file that exists but cannot be read now makes the scan fail with its code, not report "no tickets".
- The `title.list` fallback marks when it has more than 48 entries.
- Version strings are **1.5.15**.

## 1.5.14 — The ticket scan reports its error, and title.list is the fallback

- The console returned **The ticket store is not readable**. That message covered two different things: no bucket opened, or the file-system call failed. The scan now returns the exact `FSStatus` code in the dialog and the log (`DM tickets: scan failed st=...`).
- If the ticket **folder** does not open, the scan reads `title.list` instead (one file, no folder). The dialog says the folder failed and lists the owned title IDs. `title.list` is the other half of the entitlement, so it still answers whether any title is owned.
- Version strings are **1.5.14**.

## 1.5.13 — Your eShop tickets

- Settings → Downloads → **Your eShop tickets** reads the console's ticket bucket and `title.list`, and shows every ticket: title ID, store name when known, whether it is a real eShop ticket or one this store wrote, and whether it is listed. **Ready** counts the real, listed tickets. It is read-only, caps at 48, and says when more exist.
- New endpoint `GET /dm/tickets`. The plugin log gets `DM tickets: N in the bucket`.
- The list shows whether Download Management can take **any** task on this console. If it is empty, no title is owned and the task will always be refused.
- Grove's demo ticket IDs look like placeholders: a real ticket ID is random per purchase, and the demo IDs are adjacent. The docs no longer call them real.
- Version strings are **1.5.13**.

## 1.5.12 — Download Management: the Nintendont test

- Settings → Downloads has a second test row: **Test Download Management (Nintendont)**. It uses Grove's other real ticket: `ticketDownloadSync('1504125632659492')` and `registerTitleDownloadTask('00050000101999ff', '0')`.
- The 1.5.11 RetroArch test on the console returned Ticket error `0x101575` (NIM 105-4069, the ticket download failed) and Task error `0x10221B` (NIM 105-7307). The console did not get a ticket, so the task was refused. The Nintendont test checks whether a different real ticket gets through.
- Version strings are **1.5.12**.

## 1.5.11 — Download Management: the real-ticket test

- **Settings → Downloads → Test Download Management (RetroArch).** It calls `ticketDownloadSync` with RetroArch's real ticket ID from Grove's demo (`1633213454495676`) and then `registerTitleDownloadTask('0005000010102172', '1')`. The dialog shows the result of both calls. It writes no files.
- If the task reports OK, open Download Management from the HOME menu. RetroArch should be listed. This shows whether the console takes a task with a real ticket.
- The plugin log gets `dm-test:sync:` and `dm-test:task:` lines.
- Version strings are **1.5.11**.

## 1.5.10 — Download Management: the console result

- **Console test:** with 1.5.9, the store wrote the ticket and the `title.list` entry, and the console refused the task with `0x10221B` (1057307, an error from the title installation service). The warning and the install button worked as designed.
- **The warning now says why:** "The console refused the download task (error …). It only takes titles that your account owns. Install the title directly instead." The **Download and install** button is the primary one. The code stays in the log as `dm-task-ret:`.
- This confirms the limit the docs already described: a ticket the store writes is not an eShop entitlement, and Download Management does not take it. The direct NUS install stays the supported path on a console with no owned titles.
- Version strings, `/ping`, `/nus/version`, the plugin log, Settings and the store footer are **1.5.10**.

## 1.5.9 — Download Management: show the console's error

- **The task result is checked now.** `wiiuEC.registerTitleDownloadTask` returns `{error?: {code}}` (Pretendo's wiiuEC type declarations). When the console reports an error, the store shows **The console did not accept the task (error …)** with the code and a **Download and install** button, instead of saying the task was sent. The sent list only gets the title when the call reports no error.
- After a success, the store calls the console's task-list method and logs its type and size (`dm-tasks:`). The output shape is not documented; the line is there for diagnosis when Download Management stays empty.
- The error that `ticketDownloadSync` returns is logged too.
- Version strings, `/ping`, `/nus/version`, the plugin log, Settings and the store footer are **1.5.9**.
- The ticket and title.list write from 1.5.8 is still not confirmed on a console.

## 1.5.8 — Download Management: the owned-title list

- **Change for the next console test: the owned-title list.** After 1.5.7 wrote a ticket, Download Management still showed "You have no current downloads". A ticket file in the bucket may not be enough: the system is expected to also read `/vol/slc/sys/rights/sys/title.list`, the console's owned-title list (the file Ticket Cleaner cleans: one big-endian 8-byte title ID per entry). The plugin now adds the title ID there when it writes a ticket, or when it finds a ticket whose title is missing from the list. It inserts the ID in the list's order (appends when the list is not sorted) and writes it with the same back-up and read-back as the ticket file. This is the next test, not a confirmed fix.
- The ticket writer now shares one safe write helper for both files: temporary file, the old file as a back-up, the swap, a read-back, and a restore on any failure.
- Version strings, `/ping`, `/nus/version`, the plugin log, Settings and the store footer are **1.5.8**.
- Still not verified on hardware: whether the system accepts a store ticket for a Download Management task. See [Download Management](docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md).

## 1.5.7 — Download Management without an owned title

- **The store can write the ticket itself.** When the console has no eShop ticket for a title, the title page offers **Write ticket and send**: the plugin builds the same fake ticket the direct NUS install writes (NUSspli `generateTik()`, real title key, fixed ticket ID), writes it into the SLC ticket bucket and returns the TIV. The store then calls `wiiuEC.registerTitleDownloadTask(titleId, version)`; `ticketDownloadSync` is skipped because ECS does not know this ticket.
- `GET /dm/ticket` now reports `gen` (the ticket was written by the store) and accepts `write=1&ver=N` to write a ticket. The write appends to the bucket file and uses a temporary file plus a rename, so a failed write does not damage the bucket.
- The title page shows **Store ticket (not from the eShop)** for a ticket the store wrote, and the confirmation warns that Download Management may refuse it. The direct NUS install stays one tap away.
- This is not an eShop entitlement: it needs the console's signature patches (Aroma and Mocha). A refused task is not a dead end.
- Version strings, `/ping`, `/nus/version`, the plugin log, Settings and the store footer are **1.5.7**.
- Not verified on hardware: the ticket write on a real SLC, and whether Download Management accepts a store ticket. See [Download Management](docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md).

## 1.5.6 — Download Management for owned titles

- **Download Management is now the path for a title the console owns.** The store reads the eShop ticket in the console's ticket bucket (`/vol/slc/sys/rights/ticket/apps`, the layout and stepping NUSspli's `deleteTicket()` uses), gets the ticket's TIV (the ticket ID at 0x1D0) and calls `wiiuEC.ticketDownloadSync(tiv)` before `wiiuEC.registerTitleDownloadTask(titleId, version)` — the order Pretendo's Grove uses. The system then downloads the title in the background and installs it, also after the eShop closes.
- New plugin endpoint `GET /dm/ticket?tid=<16 hex>`: `{"ok":1,"owned":1,"tiv":"<decimal>","tik":"<hex>"}` when the bucket has a ticket for the title, `{"ok":1,"owned":0}` when it does not, `{"ok":0,"err":"slc"}` when the bucket cannot be read. The parser is checked on the host by `tools/dm_probe/check.sh` (a plain ticket, a DLC ticket with a section header, a ticket after a DLC one, truncation, the decimal TIV).
- The title page shows **Download Management: eShop ticket found** or **No eShop ticket on this console** before the player presses anything, and the main **Download** button sends an owned title to Download Management. A title with no ticket gets a clear message and the direct NUS install instead of a task that never appears.
- The Download Management setting is **on by default** now and no longer says "experimental"; the ini key is still `dm_experimental`. The success dialog offers **Download and install** as the fallback, so a refused task is never a dead end.
- **Downloads** shows the titles sent to Download Management, with a note that the console downloads them in the background.
- Version strings, `/ping`, `/nus/version`, the plugin log, Settings and the store footer are **1.5.6**.
- Not verified on hardware: the ticket probe on a real SLC, `ticketDownloadSync` against Pretendo's ECS, and the system task itself. See [Download Management](docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md).

## 1.5.5 — Download bar, no server switch, Download Management fixes

- **Download Management:** the button now passes the title ID in the uppercase form Grove uses, checks the bridge by property instead of by `typeof`, and refuses an already installed title with a clear message. Download Management queues a download, so an installed disc backup (Nintendo Land was the test) never appears there; the button is also hidden once the store knows the title is installed. A disc backup has a disc ticket, not an eShop ticket, so it cannot work on this path.
- The Download Management test plan now starts with a title **bought on the eShop and not installed**. The guide also shows Grove's missing ticket step (`requestTicket(tiv)` before `installTitle`), which this plugin cannot perform without a TIV service. See [Download Management](docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md).
- Added [Background downloads in Download Management](docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md): the Wii U Menu plugin design, the EC library work, the ticket limit, the queue file, the phases, the risks and the two-to-four-week estimate. Nothing in it is built yet.
- **Live download bar:** a small bar at the bottom of every store page shows the running NUS title, percentage and state. A tap opens Download status. It also finds a job after a page reload, does not reopen the progress dialog and no longer overwrites another open dialog. The download dialog has a matching progress bar.
- **Removed the store-server feature:** Settings no longer has **Store server**, its saved-server list, the add-server fields or the connect/forget buttons, and the Aroma menu no longer has the server IP and port items. The `/server` endpoint is gone, and the plugin always serves its built-in catalogue; an old `builtin=0` in `wiiu-eshop.ini` is ignored. The server code in `server/` is no longer used by the console.
- Version strings, `/ping`, `/nus/version`, the plugin log, Settings and the store footer are **1.5.5**.

## 1.5.4 — Download Management opt-in

- The Download Management button is now **off by default**, because the call is not verified on a Wii U. **Settings → Downloads → Download Management (experimental)** turns it on. The choice is stored as `dm_experimental` in `wiiu-eshop.ini`; `/ping` reports it as `dm_exp`.
- The button is hidden until the setting is on and the applet bridge exists. Nothing changes for existing users until they turn it on.
- Added the short console test plan, the ticket limit and the background-download limits to [docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md](docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md). The direct NUS job keeps its staging folder, skips complete files and resumes a partial one, so starting the same title again should continue the download from the SD card.
- Version strings, `/ping`, `/nus/version`, the plugin log, Settings and the store footer are **1.5.4**.

## 1.5.3 — Download Management

- A NUS title page now has a **Use Download Management** button while the store runs inside the eShop applet. It calls the applet's own `wiiuEC.registerTitleDownloadTask(titleId, version)` — the API Pretendo's Grove uses — so it asks the console to queue a system download task; the system downloads it in the background and you install it from Download Management.
- The button checks that the applet bridge exists and is hidden on the PC store. It reads the title's NUS version from `/nus/info` before the call, shows a confirmation that names the ticket requirement, and shows the error if the call throws. The plugin keeps the log lines `dm-task:<title id>:v<version>` and `dm-task-fail:<title id>:<error>`.
- **Limit:** Download Management is expected to use the console's eShop ticket. The direct NUS path generates its own ticket and installs with MCP, and Download Management does not accept that ticket. The new button is for titles the account owns; the normal **Download** button remains the working path for the whole catalogue. See [docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md](docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md).
- Not verified on hardware: this build has no console to test whether the task is accepted and installed by the system. Version strings, `/ping`, `/nus/version`, the plugin log, Settings and the footer are **1.5.3**.

## 1.5.2 — artwork for every title

- Every title in the built-in catalogue now carries its original eShop icon. `tools/build_nus_art.py` reads the public nus-info database (and IDBE, Nintendo's icon CDN, for titles with no eShop page left), keeps one 128×128 JPEG per title (2,544 icons, 8.4 MB at 112×112) and writes `data/nus_art.bin`; `tools/gen_web_assets.py` embeds the blob and a sorted index, and the plugin answers `/ninja/art/<title id>.jpg` from memory with a one-day cache header. No built-in title shows generated initials any more.
- The home page's featured cards and the title page no longer stretch a square icon over a wide banner frame: both show the icon large on the title's own colour (`feat-sq`, `hero-sq`). Tiles, lists, portraits, download and review screens already used the square-icon layout.
- `tools/web_probe/check.sh` also checks the artwork now: `NUS_ART` sorted, every JPEG signature, every offset inside the blob, every icon byte-identical to `data/nus_art/<title id>.jpg`, and every catalogue entry's `icon`/`icon_shape`.
- The icons are Nintendo artwork and stay out of git (`.gitignore`). The Makefile stops with a clear message when `data/nus_art.bin` is missing; build it once with `python3 tools/build_nus_art.py` before `tools/gen_web_assets.py`.
- Version strings, `/ping`, `/nus/version`, the plugin log, Settings and the store footer are **1.5.2**.
- Added [docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md](docs/DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md): what an integration with the console's Download Management would need, and why this build does not do it.

## 1.5.1 — NUS content URLs fixed

- Version strings bumped to **1.5.1** (`/ping`, `/nus/version`, the plugin log, the store's Settings line and its footer). The build that failed and this one both said 1.5.0, so a console could not tell them apart: Settings now shows `plugin v1.5.1` and `All titles → Settings` footer shows `The Wii U eShop v1.5.1`. This build also carries the homebrew removal and the install-or-download-only setting described in the section below.
- Fixed a second alignment bug of the same class in `src/nus/nus_ticket.cpp`: the DLC header section (`NusDlcSection`, 0x116 bytes) was written to the SD card straight from a stack buffer, which the Wii U file system rejects — every DLC ticket would have failed with `could not write title.tik`. It now goes through a static 0x40-aligned buffer like the ticket itself.
- Fixed every NUS title still failing with `a file could not be downloaded ... the NUS refused the download`: the job asked the CDN for `<title id>/<content id>.app`, but the NUS serves a content at `<title id>/<content id>` with **no extension**, and answers the `.app` form with `401 Unauthorized`. `.app`/`.h3` are only the local file names MCP expects inside the staging folder. Verified against the live CDN for Mutant Mudds Super Challenge: `00000000` → 200, `00000000.app` → 401, `00000003.h3` → 200.
- When the CDN does refuse a request, the failure note now names the answer (`...: the NUS refused the download (HTTP 401)`) instead of only the generic text, so a future change on Nintendo's side is visible from the console.
- The download progress bar now measures the `.app`/`.h3` contents only (`total` = the TMD's content size) and no longer counts `title.tmd`/`title.tik`/`title.cert`, so a finished download reads exactly 100% instead of stopping short.
- `tools/nus_probe/net_test.sh` now also fetches a real content (32 KiB, byte length checked), asserts that the `.app` form is a 401, and checks a hashed content's `.h3` — the regression that would have caught this.
- The NUS client now follows a `3xx` answer to its `Location:` (up to 4 hops, `Range` re-sent), like the `CURLOPT_FOLLOWLOCATION` NUSspli uses with curl. A mirror host set through `nus_host` can no longer turn a working download into `the NUS refused the download (HTTP 302)`, and a redirect loop gives up instead of spinning. The transport test starts a local 302 server and checks both paths.

## Unreleased — homebrew removed, install or download only

- Removed the homebrew side of the store completely: the Homebrew App Store list, its category shelves and charts, the app detail/install/remove screens, the SD app detection and the homebrew WUP channel installer. The plugin no longer answers `/__hbas__/`, `/zip`-style package installs (`/dl?pkg=`), `/wup`, `/wupstatus` or `/rmfile`, and `src/zipinst.*`, `src/md5.*`, `fflate.min.js`, `tools/add_app.py` and the Homebrew App Store proxy are gone. The plugin also refuses to write app files anywhere: the app/plugin destinations and the SD app scan were removed (`/sdscan` answers an empty list), so the installed list comes only from the console's title list. The home page, top bar, categories, search and My Menu now only deal with the NUS catalogue.
- Successful downloads are now recorded as acquired, so Your Downloads and the store shelves update without a reload, and the title page refreshes after an install.
- Added **Settings → Downloads → Ask before installing**. Off (default) the store installs a title straight away as before. On, Download asks whether to **install** (then NAND or USB) or **only download** to the SD card: the files stay in `sd:/install/nus-<title id>-v<version>/` and nothing is installed. The choice is stored as `ask_install` in `wiiu-eshop.ini`, and `/nus/status` reports it so the store shows "downloaded" instead of "installed".
- The store's top bar now opens **All titles** (a paged list of the whole catalogue) instead of the homebrew charts, and My Menu's installed list shows what this store installed on the console. Lists default to name order, since the NUS catalogue has no download counts.
- Removed the Homebrew App Store credit, the app-store/legacy platform labels and their texts in all 8 languages; added the settings and download-choice texts in all 8 languages.

## 1.5.0 — built-in store, no server

- The store page and a Wii U catalogue now ship inside the plugin: `wood_index.html`, the stylesheet, both scripts, every SVG icon and three per-region catalogues (USA 993, Europe 795, Japan 756 titles) are compiled in and inflated on request by the local server. The eShop loads its own store from `127.0.0.1`, so no PC, no Python and no `shop_server.py` is involved anywhere.
- The catalogue is picked from the console's region (eShop applet id) or `region=auto|usa|eur|jpn` in `wiiu-eshop.ini`; `builtin=1` is the default and `builtin=0` restores loading the store from a server.
- Settings gained a **Built-in catalogue (no server)** entry, and switching to a server (or back) rewrites `builtin` and `server` in the ini.
- NUS titles open the install dialog (NAND/USB) straight from the title page instead of the SD-card app screens.
- The Archived Videos shelf only appears when a store actually serves `/archived-videos.json`; the sample app answered `/__wiiueshop__/hello`, `/event` and `/whoami` locally so a page load never waits on a dead host.
- Added `tools/build_nus_catalog.py`, `tools/gen_web_assets.py` and `tools/web_probe/check.sh` (142 page files verified to inflate byte-for-byte, table sorted, catalogues valid JSON). Plugin is 978 KB.
- Version strings, the `/ping` payload (`builtin`, `region`) and all 8 languages updated to 1.5.0.

## Unreleased — NUSspli backend

- Fixed every NUS content failing on the console with `00000000.app: download failed`: the downloader handed its `malloc()`'d network buffer straight to `FSWriteFile()`, and the Wii U file system needs a 0x40-aligned buffer (every other SD writer in the plugin already used one). The transfer buffer is now aligned, and the sink copies anything unaligned through an aligned bounce buffer instead of failing the download.
- A dropped or stalled NUS transfer is retried up to three times, resuming from the bytes already on the SD card, and the failure dialog now names the cause (`writing to the SD card failed (full or removed?)`, `the transfer stopped before the file was complete`, `could not create the file on the SD card`, …) instead of a bare `download failed`.
- The download checks free space on the SD card that holds the staging folder before it starts, so a full card is reported up front instead of failing in the middle of the first content.
- Blocked the default store's updater endpoint inside the plugin (both `/__wiiueshop__/plugin-update` and its trailing-slash form) and refused any `/dl` write of `wiiu-eshop.wps`, including other letter cases on FAT, so no store page can replace the NUS build.
- Added `tools/nus_probe/net_test.sh`, which runs the production `src/nus/nus_net.cpp` against the live NUS CDN: 200/404, a 206 Range resume with byte-for-byte tail matching, and cancellation.
- Set the WUPS metadata licence to GPL-3.0 and the plugin-menu/log version strings to 1.4.5; added the NUSspli GPLv3 copyright headers to the derived backend files.
- Corrected the NUS catalogue examples to the store's real image/text fields (`description`, `icon`, `banner`).

- Disabled the store's upstream self-updater in this fork: its releases have no `/nus/*` endpoints, so it would replace the NUS plugin. A staged upstream WPS is ignored; update by rebuilding this tree.
- Completed the cetk-404 ticket path: when a generated ticket has no certificate chain, the backend borrows the OS title's XS certificate (`000500101000400a/cetk`, 0x300 bytes at 0x350) like NUSspli's `getDefaultCert()`, before falling back to a random chain.
- `download.ver` now reaches `/nus/download`, pinning the NUS version before any content is fetched.
- Each NUS transfer has its own buffer, so `/nus/info` and a running download can fetch at the same time; closing the eShop now closes the active NUS socket before `socket_lib_finish`.
- Normalised NUSspli's "no usable key" table value (99) to `NUS_KEY_UNKNOWN`, so those titles fail early with `err:"key"` as documented.
- The download queue page updates the running NUS job's bar and text live, and dismissing its progress dialog keeps the download in the background instead of reopening it.
- Title-key derivation uses explicit big-endian title-id bytes (correct on the console and in the host build); a USB free-space query no longer falls back to internal storage.
- The plugin reports itself as 1.4.5 in `/ping`.

- Ported NUSspli's generated title-key database (`src/nus/nus_gtitles.cpp`, 188 entries): catalogue entries need no key, the keygen password is looked up per title and defaults to `mypass` like NUSspli; `download.key` still overrides it.
- Integrated NUSspli's download and installation core into the plugin (`src/nus/`): real `title.tmd` retrieval and validation, H3 sizes, ticket/certificate generation, key derivation, streaming download with resume/cancel, and MCP installation. No separate application and no simulated progress.
- Added the `/nus/info`, `/nus/download`, `/nus/status`, `/nus/cancel`, `/nus/installed` and `/nus/version` JSON endpoints to the plugin's local server; `/ping` now reports whether the backend is present.
- Catalogue entries with `"dest": "nus"` now download and install through the backend: detail-page NUS block (availability, version, files, exact size, installed state), download dialog with real bytes/percentage and Cancel, the job in the download queue page, completion and error dialogs, and installed detection. Strings added to all 8 languages.
- Added `nus_host`/`nus_port` to `wiiu-eshop.ini` to point the backend at a NUS mirror.
- Verified against the live NUS CDN with the real parser (`tools/nus_probe`): TMD parsing for four titles, H3 sizes for 1–5 blocks, and a byte-exact content download. Added `tools/nus_syntax` to type-check the backend without a Nintendo SDK.
- Cross-built `wiiu-eshop.wps` successfully with devkitPPC 16.1.0 (a devkitPro Docker toolchain plus WUPS, WUMS, libmocha, libnotifications and libkernel). Fixed the console-only build errors the host check could not see: the wut MCP uninstall call, the wutsocket `select`/`close` types, `FSWriteFile` constness, and the mbedTLS `NUSrng` entropy hook. On-device installation and a real download are **not** tested yet; see [the integration report](docs/NUSSPLI_INTEGRATION.md) for the remaining list.

## 1.4.5

- Added the Archived Videos shelf with search, Nintendo and Switch collections, genre pages, cover art, and high/low quality playback.
- Routed Wii U video byte-range requests through the local plugin so playback and seeking use the store's same-origin connection. Added retry guidance for error 11-2052: change quality, try Low first, and retry.
- Added the archived video catalog importer, same-origin cover thumbnails, local Python streaming support, and setup/playback notes in `docs/ARCHIVED_VIDEOS.md`.
- Added a ready-to-run `wiiu-eshop-server-v1.4.5.zip` release bundle with the PC server, storefront, admin portal, and documentation.
- Improved the PC portal's archived video paths, Nintendo interface sprites, review artwork, and top bar/category styling.
- Fixed an undefined QR banner reference that prevented all program detail pages from rendering.
- Disabled experimental QR scanning and PC-to-Wii U handoff.

## 1.4.4

- Moved currency-rate updates to the global publishing server; the Wii U reads rates from global store data without contacting a rate API.
- Removed the plugin's exchange-rate network endpoint and client requests.
- Abbreviated large converted amounts so currency values fit the Wii U balance and app layouts.

## 1.4.3

- Fixed currency selection on Wii U by fetching and caching daily exchange rates through the plugin; saved currency choices now apply to balances and program prices after reopening the store.
- Matched the currency picker to the category drop-down style and dark theme.
- Joined the Charts title, chart type, and category filter in a Wii U-style header that scrolls away with the page.
- Raised the simulated balance ceiling to $100,000 USD and return to Balance after deleting a saved card.
- Improved Back navigation across the store's pages.

## 1.4.2

- Added a plugin updater that checks the latest stable GitHub release, verifies the downloaded file, stages it safely, and asks for a console restart to load it.
- Added automatic console-language selection and eight storefront languages.
- Added dark mode and orange, blue, green, Pretendo purple, and Protarium red accent themes, with matching artwork and navigation icons.
- Fixed app ratings and review counts, wish-list artwork in dark mode, and icon sizing for square and wide artwork.
- Improved the storefront's category and featured-program layouts, paging controls, review graphics, and dark-mode readability.
- Added cancellation for downloads before installation begins.
- Fixed music selections not persisting after reopening the store and improved SD access during startup.
- Expanded the local admin portal's app editor with version, license, website, icon shape, and artwork guidance; translated the portal to English.
- Added support for global maintenance notices, return-time display, notice text color, and a moving The Wii U eShop logo.

The plugin binary for this release is `wiiu-eshop.wps`. Install it in `sd:/wiiu/environments/aroma/plugins/` and restart the console.
