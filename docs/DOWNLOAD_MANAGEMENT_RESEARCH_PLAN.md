# Wii U Download Management — research plan (restart)

**Status: 2026-12-09, research update 2026-12-20, plan update 2026-12-26.** The Download Management
feature from 1.5.7–1.5.16 is **removed** in 1.6.0. This file replaces `DOWNLOAD_MANAGEMENT.md` and
`DOWNLOAD_MANAGEMENT_BACKGROUND.md`.

The direct NUS install (the NUSspli backend) stays. It is the install path the store uses now.

**The test console was on Pretendo** (Inkay on, a PNID signed in) for every test in §1. Read the
`105-4069` result as a ticket refusal under Pretendo, not as a missing Pretendo setup.

**Research update (2026-12-20).** The old "no proof / very high" rating for the NIM and DM routes
was wrong. Download Management is a **front end for NIM's task list**. A public NUSspli pull request
(#500, open, October 2026) now registers real tasks through the private `nn_nim` calls. The console
downloads and installs them in the background and in standby, and Download Management shows them.
Nobody has publicly decompiled Download Management, but the symbol lists, the tools and the Cemu
notes exist. §3 F and G and the new §5 give the route and the reverse-engineering plan.

**Plan update (2026-12-26, after run 12).** Run 12 leaves one blocker: `RegisterTitlePackageTask`
returns `105-0229` (`EC_CONNECT`) inside IOS-NIM-BOSS (IOSU, ARM). `nn_nim.rpl` is only a client for
`/dev/nim`, and Download Management has no registration code. **§6 is the new plan:** read NIM from
the console's `fw.img` and bypass or satisfy the EC check.

---

## 0. Short answer

- **Yes, Download Management can be reverse engineered.** It runs no download logic of its own. It
  reads the task list from NIM (IOSU) through `nn::nim` and draws it. Its executable is `scope.rpx`.
- **You may not need to reverse DM to use it.** NUSspli PR #500 calls `nn::nim::Initialize`,
  `RegisterTitlePackageTask`, `GetTitlePackageInfos`, `UnregisterTitlePackageTask` and `Finalize`
  directly. The system does the rest: games, demos, updates and DLC, to internal memory or USB, in
  the background and in standby. This worked on one 5.5.5E console (open AI-written PR, one tester).
- **The ticket and icon steps are handled; the blocker is NIM's e-commerce connect.** NIM installs
  only with a ticket in the SLC bucket. PR #500 plants one (Nintendo's public ticket or a fake one);
  this store now does the same from the eShop applet with its own SLC store mount (§5). **Inkay
  breaks task registration**: it points the icon host at `idbe-wup.cdn.pretendo.cc`, which does not
  resolve (`105-1017`; Pretendo closed the report as intended behavior), and it puts dead Pretendo
  names in NIM's shop hosts. The port repairs the 4 icon and 13 shop host slots in IOSU memory
  (tested, §5 runs 2–12). Registration then stops at NIM's e-commerce connect, `105-0229`
  (`EC_CONNECT`); §6 is the plan for that.
- **DM is mapped, and it is not the blocker.** `DM_SCOPE_NOTES.md` covers the DM applet; it reads
  tasks through `nn::nim` and has no registration call. A few task config bytes (`0x10–0x14`, `0x17`)
  are still unknown; they were zero in the PR's working tests, so they are a parity question.

---

## 1. What was tried, and why it failed

| Attempt | Result on the test console |
|---|---|
| Read the ticket bucket in the eShop applet (`/vol/slc/sys/rights/ticket/apps`) | `FS_STATUS_NOT_FOUND` (-6) on both known paths |
| Write a NUSspli-style fake ticket + a `title.list` entry, then send the task | The task was refused: `0x10221B` = NIM `105-7307` |
| Ask for Grove's RetroArch ticket (`ticketDownloadSync`) | `0x101575` = NIM `105-4069` (the ticket download failed) |
| Nintendont's demo ticket | Same two failures |
| Grove page: sync, wait 2 s, task | The sync fails first, so the task never gets a ticket |

**These tests ran on a console that was already on Pretendo** (Inkay on, a PNID signed in) for
every row above. So `105-4069` is **not** a missing-Pretendo error: the ticket service refused the
ticket while the console used Pretendo's servers. That moves the question from setup to the context
of the call. See §3 B and Phase 0.1.

Three facts explain it:

1. **The eShop applet could not reach the ticket bucket in our tests.** The bucket open returned
   `-6` on both known paths. NUSspli can read and write the bucket because it runs as its own app,
   outside the eShop applet. The 1.5.9 log showed a write succeed once, so this may depend on the
   session or on Mocha's state. Either way, the store cannot rely on the write.
2. **A ticket cannot be made by a patch.** Sigpatches skip signature checks when a title is
   installed. They do not create a ticket. The download task asks the console's ticket service
   for a ticket, and that service only answers for a ticket it has.
3. **The store page is not Pretendo's page.** Grove's buttons run from Pretendo's own eShop page,
   which signs the applet in to Pretendo before it asks for a ticket. The store replaces that page
   with its own local page. **Hypothesis, unproven:** the ECS ticket request needs that sign-in
   context, and without it the ticket service has no account to issue the ticket for.

The task was refused even after the store wrote a ticket. The later `-6` means the write may not
have reached the bucket, so the exact cause stays open.

---

## 2. Ground truth (with sources)

| Fact | Status | Source |
|---|---|---|
| Download Management is the applet **00050030-1001800A** (JPN), **-1001810A** (USA), **-1001820A** (EUR) | Proven | [wiiubrew Title database](https://wiiubrew.org/wiki/Title_database) |
| DM's executable is **`scope.rpx`**, a native overlay applet. It is a UI front end for NIM's title-package tasks, not a downloader | Proven by Cemu RE notes; no public decompilation | [Cemu nn_nim.cpp](https://github.com/cemu-project/Cemu/blob/main/src/Cafe/OS/libs/nn_nim/nn_nim.cpp), [rpxrecomp titles](https://github.com/sunryze-git/rpxrecomp/blob/main/docs/titles.md) |
| DM calls `nn::nim::QuerySchedulerStatus` and `GetNumTitlePackages`, reads the `nn::ndm` daemon status (must be 0 or 1, or it shows downloads as disabled) and `IM_GetHomeButtonParams`. DM also shows the package list and icons; Cemu implements `ListTitlePackagesStatically`, `GetTitlePackageInfos` and `GetIconDatabaseEntries` for the eShop/general HLE, so DM's use of them is likely but not proven | Proven by Cemu comments for the first calls; likely for the list/icon calls (Phase 1) | [Cemu nn_nim.cpp](https://github.com/cemu-project/Cemu/blob/main/src/Cafe/OS/libs/nn_nim/nn_nim.cpp), [iosu_nim.cpp](https://github.com/cemu-project/Cemu/blob/main/src/Cafe/IOSU/legacy/iosu_nim.cpp), [nn_ndm.cpp](https://github.com/cemu-project/Cemu/blob/main/src/Cafe/OS/libs/nn_ndm/nn_ndm.cpp), [coreinit_IM.cpp](https://github.com/cemu-project/Cemu/blob/main/src/Cafe/OS/libs/coreinit/coreinit_IM.cpp) |
| **NIM is not a PPC title.** It is **IOS-NIM-BOSS**, an IOSU resource manager with `/dev/nim` and `/dev/boss`; PPC code uses the private `nn_nim.rpl` | Proven | [wiiubrew IOS](https://www.wiiubrew.org/wiki/IOS), [IOS-NIM-BOSS](http://www.wiiubrew.org/wiki/IOS-NIM-BOSS) |
| **`nn_nim.rpl` is only a client for `/dev/nim`.** Its ELF imports only `coreinit`, `nn_acp` and `nn_spm`; `RegisterTitlePackageTask`, `GetECommerceCredential`, `GetAccountId` and `SendIVS` are IPC wrappers. The EC state and the `105-0229` answer are in IOSU NIM | Proven by static analysis, 2026-12-26 | `wiiudumps/phase1/nn_nim.elf` (REA: ELF sections and these functions), §6 |
| **The NIM code is in the console's `fw.img`**, `storage_slc/sys/title/00050010/1000400a/code/fw.img` (about 14.7 MB; a boot image). Its decrypted body is the IOSU ELF image with the ARM processes, NIM included. The key is the Starbuck boot image key in `otp.bin` (offset 0x090) | Proven by docs and logs; file not dumped yet | [rpxrecomp](https://github.com/sunryze-git/rpxrecomp/blob/main/docs/getting-started.md), [Boot1](https://wiiubrew.org/wiki/Boot1), [OTP](https://wiiubrew.org/wiki/Hardware/OTP), §6 |
| **The live task list is in IOSU NIM, not in DM.** DM holds a display copy. A registered task continues in the background and in standby, and a second registration returns `105-0583` | Proven on one 5.5.5E console | [NUSspli PR #500](https://github.com/V10lator/NUSspli/pull/500) |
| **PR #500 caveats:** open, not merged into upstream NUSspli; code written by Claude Opus 5.5 per the PR disclosure; the branch was never compiled against upstream v1.159 (equivalent code builds green in CI on a fork); tested by one person on one 5.5.5E console | Proven from the PR page | [PR #500](https://github.com/V10lator/NUSspli/pull/500) |
| `RegisterTitlePackageTask(config, NULL, 0)` makes the system fetch the TMD, ticket and contents itself. The config is **0x18 bytes**: +0x00 title ID (u64), +0x08 title version (u32), +0x0C title type (**0 = game/demo, 1 = update, 2 = DLC**), +0x0D and +0x0F install device (**1 = internal, 2 = USB**), +0x15 = 1 (unknown), +0x16 post-download action (**1 = install now**, 2 = install on next start). Bytes +0x10–0x14 and +0x17 are unknown | Proven on 5.5.5E by PR tests; bytes 0x10–0x14/0x17 unknown | [PR #500 nim.h](https://github.com/malik05051/NUSspli/blob/upstream-system-download/include/nim.h), [nim.c](https://github.com/malik05051/NUSspli/blob/upstream-system-download/src/nim.c) |
| Package list: `GetNumTitlePackages()` → `ListTitlePackagesStatically(ids, max)` → `GetTitlePackageInfos(infos, ids, count)`. `TitlePackageInfo` is **0x50 bytes**: its first 0x18 bytes repeat the task config; +0x40 is a two-word `ResultError`; +0x48 is a state (0–7). `UnregisterTitlePackageTask` takes the **package ID**, not the title ID (it was 0x1F for one title) | Proven from Cemu layout + PR tests | [iosu_nim.h](https://github.com/cemu-project/Cemu/blob/main/src/Cafe/IOSU/legacy/iosu_nim.h), PR #500 `nim.c` |
| A **planted ticket** in the SLC bucket is enough. PR #500 installed titles never bought with a ticket its `plantTicket()` wrote (Nintendo's public `cetk` where there is one, else a fake ticket), and no sigpatches at install. The PR does not say which tests used the fake branch. It does not change `title.list`. Without a ticket the task downloads and then fails to install with `105-3683` | Strong on one 5.5.5E console; fake-ticket branch inferred | PR #500 |
| Ticket bucket writer: `/vol/slc/sys/rights/ticket/apps` (SHA-1 of title ID picks the file; append only). NUSspli writes it from its own app. The eShop applet got `-6` on the bucket paths (§1) | Proven path; applet access observed `-6` (one write once in 1.5.9) | PR #500 `ticket.c`, CHANGELOG 1.5.16 |
| **Inkay breaks task registration with `105-1017`**: its `iosu_url_patches.h` sends `idbe-wup.cdn.nintendo.net` to `idbe-wup.cdn.pretendo.cc`, which is NXDOMAIN. NIM fetches the icon before it accepts the task. Pretendo closed the report as intended (it does not support title installation) | Proven | [Inkay iosu_url_patches.h](https://github.com/PretendoNetwork/Inkay/blob/main/src/iosu_url_patches.h), [Inkay issue #90](https://github.com/PretendoNetwork/Inkay/issues/90) |
| Error codes seen: `105-0583` already registered, `105-0601` already installed, `105-0955` 404 (wrong title version; the system asks for `tmd.<version>`), `105-1017` icon fetch failed, `105-3683` no ticket at install, `105-0259` package ID not found, `105-4069` ticket download failed, `105-7307` from the old eShop bridge attempt (the eShop's own `nn_nim` call; `0x10221B`, most likely the same eShop account/EC failure as `105-0229`) | Proven names on one console; `105-7307` cause not proven | PR #500, CHANGELOG 1.5.10–1.5.12, §5 run 12 |
| WUT has **no `nn_nim` header** (`include/nn/nim.h` is 404, 2026-12-20), but [`cafe/nn_nim.def`](https://raw.githubusercontent.com/devkitPro/wut/master/cafe/nn_nim.def) lists every export and wut links them. A WUT header PR was closed; NUSspli keeps its own `nim.h` | Proven | [nn_nim.def](https://raw.githubusercontent.com/devkitPro/wut/master/cafe/nn_nim.def), PR #500 comments |
| WUPS can replace `nn_nim` exports (`WUPS_LOADER_LIBRARY_NN_NIM`) and targets the eShop (`FP_TARGET_PROCESS_ESHOP = 10`) and Download Management (`FP_TARGET_PROCESS_DOWNLOAD_MANAGER = 12`). Function patcher also supports replacement by executable name/address for internal functions | Proven (API) | [function_patching.h](https://raw.githubusercontent.com/wiiu-env/WiiUPluginSystem/main/include/wups/function_patching.h), [fpatching_defines.h](https://raw.githubusercontent.com/wiiu-env/libfunctionpatcher/main/include/function_patcher/fpatching_defines.h) |
| `MCP_RegisterTitleDownloadTask` is not in any public MCP table. The name in this project came from the eShop's JS bridge (`wiiuEC.registerTitleDownloadTask`), not from an MCP ioctl. What the bridge calls is undocumented | Unproven / undocumented | [/dev/mcp](https://wiiubrew.org/wiki//dev/mcp), [wut mcp.h](https://wut.devkitpro.org/group__coreinit__mcp.html) |
| `wiiuEC` JS bridge is documented by Wood-API: `registerTitleDownloadTask(TitleID, Version)`, `ticketDownloadSync(TicketID)`, `getDownloadTaskState`, `getDownloadTaskStateForDebug`, and more. Grove adds `registerAocDownloadTask` and `registerPatchTitleDownloadTask`. **Proven by RE (2026-12-26, `wiiudumps/phase1/wave.elf`):** the handler at `0x20dc1b4` calls `nn::nim::util::MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy(cfg, tidLo, tidHi, type, 0)` and `RegisterTitlePackageTask(cfg, 0, 0)`, the same call the plugin makes; its errors are NIM codes (`GetErrorCode ^ 0x80000000`, e.g. `0x10221B` = 105-7307) | API and native mapping proven | [Wood-API](https://pretendonetwork.github.io/Wood-API/index.html), [Grove grove.js](https://raw.githubusercontent.com/PretendoNetwork/Grove/master/public/js/grove.js), `wave.elf` RE (`docs` §5 run 12) |
| **`105-0229` (`EC_CONNECT`) is most likely NIM's eShop account connect, not a shop URL or a network fault.** Runs 10-12: the 13 shop slots hold Nintendo's hosts from Menu start, all five probes connect and NIM sends no HTTP request to the 13 slots before the error (run 9 capture). Most likely NIM's EC connect needs the console's Nintendo eShop account state (Nintendo Network ID user); a Pretendo account (PNID) has none. NUSspli PR #500 worked with a Nintendo Network ID user and Inkay off. The plugin cannot repair this. Inkay's eShop applet patches (`src/patches/eshop_applet.cpp`) only replace the eShop page URL (`ninja.wup.shop.nintendo.net` → `samurai.wup.shop.pretendo.cc`), its allowlist entry and the applet's root CA; NIM's shop hosts are in IOSU memory, and Inkay's 105-1017 icon patch stays | Strong evidence, not proven (runs 10-12, PR #500 comments) | §5 run 12, [Inkay eshop_applet.cpp](https://github.com/PretendoNetwork/Inkay/blob/main/src/patches/eshop_applet.cpp), [PR #500](https://github.com/V10lator/NUSspli/pull/500) |
| MCP has `0x81 MCP_InstallTitleAsync`, `0xF2 InstallSetupContextThenInstallTitleAsync`, `0x86 MCP_InstallTicket` (**Debug only**), `0xD9 MCP_ListOwnedTitles`, `0xDD ListTicketSyncInfosByBucket` | Proven (numbers) | [/dev/mcp](https://wiiubrew.org/wiki//dev/mcp) |
| Ticket bucket: `/vol/slc/sys/rights/ticket/apps/<4 hex>/<12 hex>`; one file can hold several tickets | Proven | [NUSspli ticket.c](https://github.com/V10lator/NUSspli/blob/master/src/ticket.c) |
| `title.list` at `storage_slc/sys/rights/sys/title.list` is the owned-title list. The old notes say a title needs a ticket **and** a list entry. PR #500 took a NIM task to install with a planted ticket and no `title.list` change, so the list is not needed for a DM task | Format undocumented; ticket rule proven on one console | [kiosk notes](https://github.com/pumpk-bit/RetailWiiUKioskMenu/blob/main/docs/HUMAN/ADDINGGAMES.MD), PR #500 |
| The only demonstrated non-purchase route into DM was a custom SOAP/NUS/ECS server. Unknown title IDs appear with a "?" icon and "Could not get title information"; homebrew must use a legitimate title ID for the IDBE lookup | Proven | [Pretendo SOAP](https://github.com/PretendoNetwork/SOAP), [Grove](https://github.com/PretendoNetwork/Grove), [GBAtemp thread](https://gbatemp.net/threads/wip-fully-functioning-custom-eshop.553862) |
| Dumping from your own console: DM is on MLC at `storage_mlc/sys/title/00050030/1001810A/code/` (`scope.rpx`; USA ID, EUR/JPN in the checklist). `nn_nim.rpl` (~40 KB) and `nn_ndm.rpl` are in the OS title `storage_slc/sys/title/00050010/1000400a/code/`. Tools: Dumpling (system apps), FTPiiU, nanddumper. The eShop applet IDs are `00050030-1001410A` (USA), `00050030-1001420A` (EUR) and `00050030-1001400A` (JPN); the store picks the catalogue from the console's region (`NUS_CATALOGUE.md`) | Proven paths/tools; file name from Cemu/rpxrecomp | [Cemu wiki System RPL Files](https://wiki.cemu.info/wiki/System_RPL_Files), [Dumpling](https://github.com/dumpling-app/dumpling), [rpxrecomp](https://github.com/sunryze-git/rpxrecomp) |
| Analysis tools: **REA 7.2.0 (MCP) + Ghidra 12.2** on this Mac (`PowerPC:BE:32:default`) opens standard ELF32 big-endian `ET_EXEC` files (tested on `wiiu-eshop.elf`: 2,391 functions, pseudocode works). REA rejects Cafe OS RPX/RPL containers (`e_type` `0xFE01`; tested on `wiiu-eshop.wps`), so `tools/rpx2elf.py` converts a Mac copy to a plain `ET_EXEC` ELF (tested on `wiiu-eshop.wps`: 2,392 functions, pseudocode works) and REA opens the copy. Fallbacks: Ghidra + Maschell/GhidraRPXLoader (v0.9.2 is built for Ghidra 12.0; rebuild for 12.2 if needed), CXXAnalyzer for classes/vtables, `rpxrecomp` (`--slot overlay`, NIM is HLE/stubbed); Cemu HLEs part of `nn_nim` | Tested on `wiiu-eshop.elf` and `wiiu-eshop.wps` on this Mac; real RPX/RPL dumps still to test; fallbacks documented | [GhidraRPXLoader](https://github.com/Maschell/GhidraRPXLoader), [CXXAnalyzer](https://github.com/Luminyx1/CXXAnalyzer), [rpxrecomp system notes](https://github.com/sunryze-git/rpxrecomp/blob/main/docs/system.md) |
| Homebrew on Menu injects `.rpx`/`.wuhb` entries into the Wii U Menu | Proven, shipping | [homebrew_on_menu_plugin](https://github.com/wiiu-env/homebrew_on_menu_plugin) |
| NUSspli installs: download → fake ticket → `MCP_InstallGetInfo` / `MCP_InstallTitleAsync`. It does **not** use `MCP_InstallTicket` | Proven | [NUSspli installer.c](https://github.com/V10lator/NUSspli/blob/master/src/installer.c) |

---

## 3. All known routes

### A. Stock Download Management with a real owned ticket
Buy the title on the real eShop, keep it uninstalled, then send the task
from the eShop. This is the only route the stock system supports without any patch. **Proven.**
The eShop is closed for new purchases, so this only works for titles already owned.

### B. Pretendo SOAP / NUS / ECS (the demonstrated non-purchase route)
A custom SOAP server answers NUS and **ECS** (ticket) requests. Pretendo's Grove demo does this
for RetroArch and Nintendont. It needs **Pretendo's servers** (Inkay/DNS and a PNID), and the test
console already used them. The ticket is issued by the server for a **TIV** the server knows.
**Proven infrastructure; not yet proven from this store's page** (§1, fact 3).
Limit: the server needs a ticket file for the title; the demo has two. General titles need a
ticket source. Homebrew titles need a legitimate title ID for the IDBE lookup.
**New:** while Inkay is on, the task step itself fails with `105-1017` (icon host NXDOMAIN, §2).
So hold the Grove control test to the ticket result first; the task cannot pass with Inkay on.

### C. Fake ticket + MCP install (not Download Management)
NUSspli's method: build a ticket, write `title.tik`/`title.cert` next to `title.tmd`, then
`MCP_InstallTitleAsync`. Works for installs with sigpatches. **Proven.** It does not create a DM
task. This is what the store already does through its NUS backend.

### D. Edit the SLC bucket and `title.list`
Write a ticket and a list entry, then let the system see the title. **Unproven and unsafe.**
The list format is undocumented, the service may cache state, and a bad write causes
105-xxxx errors. In our tests the eShop applet could not reach the paths. A separate app could, but the
risk stays. **New:** PR #500 shows a ticket alone is enough for a NIM task, so `title.list` is the
wrong lever.

### E. `MCP_InstallTicket` (ioctl 0x86)
Documented as **Debug only**. No public code calls it. The input structure is unknown. A blind
ioctl can crash or corrupt the ticket service. **Not a retail route.**

### F. Register a NIM title-package task (`nn::nim`) — **proven mechanism**
NUSspli PR #500 (open, 8 commits, tested on 5.5.5E): `Initialize` →
`RegisterTitlePackageTask(config, NULL, 0)` → `Finalize`. The system fetches TMD, ticket and
contents, downloads and installs, in the background and in standby, and DM lists the task.
Games, demos, updates and DLC worked; internal memory and USB worked.
What it needs:
- a **ticket** in the SLC bucket (PR #500 plants a public `cetk` or a fake one from its own app);
- the **title on NUS** (TMD and contents), with the right version (`105-0955` was a wrong version);
- a working **icon fetch** from Nintendo's IDBE host.
Limits: one tester on one console; PR is open, AI-written per its disclosure, and its branch was
never compiled against upstream v1.159 (equivalent code builds in CI on a fork); earlier wrong
title-type bytes left DM blank (fixed in the PR by 0/1/2); the caller must have SLC bucket write
access (the eShop applet got `-6`; the Wii U Menu process is untested); **Inkay blocks it with
`105-1017`**; the title lives in NIM, not in the store's own queue.

### G. WUPS plugin that hooks Download Management (target 12) — **feasible, main RE path**
Cemu's comments show the calls DM makes; `cafe/nn_nim.def` and `nn_ndm.def` name every import;
WUPS can replace system functions per target process and link system exports. No public
decompilation exists, so Phase 1/2 below is needed for internal addresses. **Memory only, low
risk; no ticket or icon work is solved by this route.** It is the path to a custom DM list or
extra rows, and the best diagnostic tool for the eShop's `wiiuEC` call.

### H. Replace the Download Management applet
Install a homebrew title over `00050030-10018x0A`. Applets are ordinary titles, so this is
mechanically possible. **No public project does it.** Risk: the Wii U Menu can soft-lock when the
applet fails, and a system update can revert it. **High risk.** No need for it: route G is
memory-only, and route F covers the task handoff without replacing a system applet (F still writes
a ticket to SLC).

### I. Background NUS installer in the Wii U Menu process (recommended safe product)
Run the existing NUS backend in the Wii U Menu process, fed by a queue file on the SD card. The
store keeps its page and only writes queue entries. An optional Menu channel (with
`homebrew_on_menu_plugin`) shows the queue. NUSspli proves every piece except the background run.
**No DM, no system applet changes, and no change to the eShop page.** It bypasses the entitlement
only if it is fed non-purchased content. This gives the user's real goal: downloads that continue
after the eShop closes. Build plan: [Background install](BACKGROUND_INSTALL_PLAN.md).

### J. Local ECS with certificate work
Point the eShop at a local ECS. The applet uses HTTPS with certificate checks; this needs
Inkay-style SSL patches or a trusted certificate. **Unproven for this use**, and it serves
tickets only for titles the server has.

---

## 4. Decision table

| Route | Works today | Effort | Risk | Entitlement bypass |
|---|---|---|---|---|
| A. Owned ticket | Yes, if owned | None | None | No |
| B. Pretendo ECS | Refused from this store (`105-4069`) with Pretendo **already on**; task step blocked by Inkay `105-1017` | Low (control test) | Low | Yes |
| C. Fake ticket + MCP install | Yes (install only) | Done | Low | Yes |
| D. SLC/`title.list` edit | No proof; ticket alone is enough per PR #500 | Medium | **High** | Yes |
| E. `MCP_InstallTicket` | No proof | High | **High** | Yes |
| F. Register NIM tasks (`nn::nim`) | Proven on one 5.5.5E console (PR #500, open); needs ticket + icon; blocked by Inkay on a Pretendo console | Low–Medium | Low (ticket write; no DM change) | Yes, with a fake ticket |
| G. WUPS hook DM | Mechanism proven; requires Phase 1/2 RE | Medium–High | Low (memory only) | No |
| H. Replace DM applet | No proof | High | **High** | No |
| I. Menu-process background installer | Parts proven | Medium | Low | Depends on source |
| J. Local ECS | No proof | High | Medium | Yes |

---

## 5. Reverse-engineering plan

**Two questions to answer.**

- **Q1: can we add our own task to DM and let the system download and install it?** Likely yes
  without touching DM code (route F). The open items are the caller (who can write the ticket
  bucket and call `nn_nim`), the Inkay/icon block, and config parity (the unknown bytes were zero
  in the PR's working tests, so this is a "nice to know", not a blocker).
- **Q2: can we change what DM shows and does?** Needs reverse engineering of `scope.rpx`
  (Phases 0–2).

### Phase 0 — get the binaries (half a day, no code change)

**Exact steps, paths and the hash record: [PHASE0_DUMP_CHECKLIST.md](PHASE0_DUMP_CHECKLIST.md).**

1. Region: use the title IDs for your console's region from the table in the checklist (USA eShop
   applet `000500301001410A`, DM `00050030-1001810A`; EUR/JPN IDs are in the same table).
2. Copy from the console to the PC (read-only), into `wiiudumps/` (in `.gitignore`). Current state
   (2026-12-20): all four files are copied and valid. The Dumpling backup of DM and the eShop
   (EUR) is in `wiiudumps/Dumpling/`; the two SLC RPLs are `wiiudumps/nn_nim.rpl` and
   `wiiudumps/nn_ndm.rpl` (the checklist §7 has sizes and hashes):
   - `storage_mlc/sys/title/00050030/1001810A/` — DM code (`scope.rpx`), meta and content.
     Dumpling (`Dump Wii U applications`) lists DM and eShop in its system app list; FTPiiU works too.
   - `storage_mlc/sys/title/00050030/1001410A/` — the eShop applet with the `wiiuEC` bridge.
   - `storage_slc/sys/title/00050010/1000400a/code/` — `nn_nim.rpl`, `nn_ndm.rpl` (and `nn_ec.rpl`
     if present). FTPiiU Plugin only; Dumpling does not dump the SLC OS title.
3. Record SHA-256 and size of the original files, the title versions (`code/app.xml`) and the
   console firmware. Hashes and sizes are in `wiiudumps/INFO.md`; see that file for the fields
   still to fill in. Convert Mac copies with `python3 tools/rpx2elf.py` (or decompress with
   `wiiurpxtool -d`) only on the Mac, never the console files; keep the converted hashes as a second
   record.
4. No NAND or SLC writes; never upload, delete or move files from the FTP client. Files already on
   the console are copied as they are; keys are only needed for NUS `.app` dumps.
5. All reverse engineering uses `rea`; open the dumps there after the hashes are recorded.

### Phase 0.1 — Grove control test (open, no build)

Run this separately from the RE phases. With The Wii U Eshop off, the stock eShop on Pretendo shows only the
error page that asks for the original NNID; it has no Grove buttons. Open Grove's test page instead
(the Grove server page, or the Grove (Pretendo) page in the old The Wii U Eshop v1.5.16 store) and press
its RetroArch and Nintendont buttons.

- Count only the ticket result. With Inkay on, the task step fails with `105-1017` (§2).
- If the ticket succeeds, Pretendo's ECS works on this console. Then repeat from the store page and
  compare the logs. If it fails, the ticket service or account is the problem.

### Phase 1 — static analysis of `scope.rpx` (2–4 days)

1. Toolchain: REA 7.2.0 MCP (`rea`) + Ghidra 12.2 (`PowerPC:BE:32:default`), tested on
   `wiiu-eshop.elf`. REA's PowerPC lane accepts `ET_EXEC` only, and raw `scope.rpx`, `nn_nim.rpl`
   and `nn_ndm.rpl` (`e_type` `0xFE01`) are rejected. Convert Mac copies with
   `python3 tools/rpx2elf.py <copy> wiiudumps/phase1/<name>.elf` (inflates the zlib sections,
   applies the RPX relocations, adds `.tramp` import trampolines and `PT_LOAD` segments;
   originals stay untouched), then `open_binary` the `.elf` with
   `provider_id: "ghidra"`. Apply names from `cafe/nn_nim.def` and `cafe/nn_ndm.def` to the
   import sections with `set_address_name` / `annotate_native_function`. Fallback: Ghidra GUI or
   headless with `Maschell/GhidraRPXLoader` (0.9.2 is built for Ghidra 12.0; rebuild for 12.2 if
   needed) and CXXAnalyzer for classes and vtables.
2. Find every xref to these imports: `QuerySchedulerStatus`, `GetNumTitlePackages`,
   `nn::ndm::GetDaemonStatus`, `IM_GetHomeButtonParams` (tied to DM by Cemu's notes); then
   `ListTitlePackagesStatically`, `GetTitlePackageInfos`, `GetIconDatabaseEntries` (confirm DM
   calls them), `Initialize`, `Finalize`, and any MCP call. Each xref marks a function: list
   load, item build, icon path, state checks, buttons.
3. Check the code against Cemu's notes: `QuerySchedulerStatus` byte 1 == 1 means paused (DM shows
   inactive); daemon 1 status must be 0 or 1; the package count is expected not to change after
   the first call; `TitlePackageInfo` is 0x50 bytes; an IDBE entry is 0x12060 bytes.
4. Deliverable: `docs/DM_SCOPE_NOTES.md` — function map, the info fields DM reads, each button and
   the call it makes, with addresses for the applet version. Stop here if Q2 is not needed.
   Status (2026-12-20): `docs/DM_SCOPE_NOTES.md` is written for DM EUR v96.
5. Optional: `rpxrecomp` (`--slot overlay`) turns `scope.rpx` into native code. NIM is stubbed, so
   it only helps to watch UI logic with fake package data.

### Phase 2 — trace it on the console (3–5 days; the highest-value step)

Status (2026-12-25): tracer plugin v1.1 is built at `tools/dm_tracer/` (`dm-tracer.wps`), with a log analyzer (`tools/dm_tracer/analyze_logs.py`). First console run (v1.0, 2026-12-25): the Menu booted with the plugin, the eShop ran, Grove's ticket request failed again (`105-4069`), but only `dm-tracer-other.log` (Health and Safety) was written. Cause: WUPS lifecycle hooks only run in the Menu and game/H&S processes, and plugin memory is shared, so the one-time init in H&S stopped the Menu init and the eShop/DM processes never got hooks or probes. v1.1 keeps the lines of each process in a shared-memory slot and writes all logs from the Menu process only. Test guide: `docs/DM_PHASE2_TRACE.md`.

Status (2026-12-25, v1.1 console run; logs in `wiiudumps/phase2_logs/run-2026-12-25b/`, `python3 tools/dm_tracer/analyze_logs.py`):

- `FSOpenDir(/vol/slc/sys/rights/ticket/apps)` returned `-6` in the Menu, eShop and DM processes: SLC is not mounted at `/vol/slc` for a plain FSClient there. (NUSspli mounts `/dev/slc01` itself with FSA + Mocha; see the PR #500 result below.)
- `OSDynLoad_Acquire(nn_nim.rpl)` and `FindExport(Initialize__Q2_2nn3nimFv)` succeeded in all three processes.
- The `nn_nim` hooks added from the Menu did not fire in the eShop or DM: each process maps `nn_nim` at a different address and WUPS FunctionPatcher only patches the Menu/game processes. No eShop task chain or config was captured.
- In the DM process `FunctionPatcher_InitLibrary()` returned `-2` (`FUNCTION_PATCHER_RESULT_MODULE_MISSING_EXPORT`), so the DM internal hooks were never added (0 of 3).
- `dm-tracer-other.log` shows the banner `title=1004E2008157A400 ()` with an empty tag: a v1.1 display bug in the other slot, not a tracer failure.

1. Build a small diagnostic WUPS plugin (or a build flag in this plugin, off by default). Use
   target process 10 (eShop) and 12 (Download Management).
2. Replace these `nn_nim` exports in both processes and log the arguments and results to SD:
   - `RegisterTitlePackageTask` — dump the 0x18 config bytes.
   - `MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy` — log the inputs and the filled config.
     (PR #500 saw this call fail on 5.5.5E; log that too.)
   - `GetTitlePackageInfos`, `ListTitlePackagesStatically` — dump the 0x50 info block.
   - `QuerySchedulerStatus`, `GetIconDatabaseEntries`, `UnregisterTitlePackageTask`.
   - Also `nn::ndm::GetDaemonStatus`.
   `WUPS_MUST_REPLACE(..., WUPS_LOADER_LIBRARY_NN_NIM, ...)` reaches the imported exports. Internal
   DM functions found in Phase 1 need an address replacement for the DM process.
3. Capture one **real** registration from the eShop's own bridge (`wiiuEC.registerTitleDownloadTask`
   on a title you own or an update check, or a Groves test; the stock eShop page on Pretendo only
   shows its error page, and v1.6.0 removed the Grove page, so this needs the old v1.5.16 store
   build or another real download action) and diff its config with PR #500's config byte for byte. This answers bytes `0x10–0x14` and `0x17`, the exact title-type, device
   and post-download values, and whether the eShop calls the `MakeTitlePackageTaskConfig...` helper.
4. Repeat the store's old call with the tracer on. The log shows whether it reaches `nn_nim` at all,
   which call returns `105-7307`, and whether the ticket was in the bucket. This settles the
   1.5.10 result.
5. Hook two or three DM functions from Phase 1 (wrapper logs, then calls the original) to see when
   DM rebuilds the list and which call each button makes.
6. Probe the two permissions that decide the caller: try to open
   `/vol/slc/sys/rights/ticket/apps` and to acquire `nn_nim.rpl` (`OSDynLoad_Acquire`) from the
   eShop process and from the Wii U Menu process (where route I's runner lives). Log both results.
   This says whether the handoff needs a separate homebrew title or can live in this plugin.
7. Exit rule: the config bytes and the call chain are known, and you can choose route F (native DM
   tasks) or G (DM UI hook).

### Phase 3 — IOSU NIM (now the main route; see §6 A)

- Dump IOS-NIM-BOSS: copy `fw.img` from SLC and `otp.bin` with `nanddumper`, decrypt the boot image
  and load the IOSU ELF image (Ghidra ARM, or the rpxrecomp source as a guide). The steps are in
  §6 A.
- Find the `/dev/nim` ioctls behind the `nn_nim` calls. Cemu's `iosu_nim.cpp` shows only its own HLE
  request codes (`0xEE` + subcodes), not the real ioctl table. Look for the task store (Cemu hints
  at `usr/save/system/nim` on MLC, unverified), ticket handling, scheduler, the IDBE URL and the
  EC/IVS state behind `105-0229`.

### Phase 4 — what to build with the answer

- **F-path (tasks in the real DM):** a caller that (a) writes a ticket to the bucket and (b) calls
  `nn::nim::Initialize`, `RegisterTitlePackageTask`, `Finalize`. About 150–300 lines. Ticket write
  rules (from PR #500, mandatory because it touches `/vol/slc`): never touch an existing ticket;
  prefer Nintendo's public `cetk`; back up the bucket file to the SD card; append only; verify the
  ticket is found and restore the backup on failure.
  - Who can be the caller? **(1) A small homebrew app or `.wuhb` channel** (like NUSspli, full FS
    access) is proven. **(2) The eShop process**: it cannot open the bucket (`-6` seen); its
    `nn_nim` import is unknown. **(3) The Wii U Menu process**, where route I's runner lives:
    bucket access and `nn_nim` import are unknown. Phase 2 probes (2) and (3); the answer decides
    whether a separate title is needed.
  - Open items: Inkay must be off during registration (or the icon host must resolve to real
    icons), and a Pretendo account without Inkay lost Menu icons in the PR test. Test that.
- **G-path (change DM):** with Phase 1 + 2, a WUPS plugin targeted at process 12 can add rows,
  change the list or replace button actions. All in RAM, no NAND write, per-version addresses.
  This is the only route to a custom DM UI without replacing the applet.
- **Route I** stays the safe product path if F stalls on tickets or icons.

**Schedule.** Phase 0 half a day; Phase 1 2–4 days; Phase 2 3–5 days; about two weeks to fully
answer DM. Direct task registration is 1–2 days of code (PR #500 exists) if tickets and Inkay are
handled.

### Result: NUSspli PR #500, and the port into this plugin

NUSspli PR #500 (`V10lator/NUSspli#500`, branch `malik05051:upstream-system-download`, open,
AI-written, tested on one 5.5.5E console with Inkay off) showed that an app process can hand a
title to the system Download Management:

- **Ticket store** (`src/ticket.c`, `src/filesystem.c`): NUSspli mounts SLC in its own process with
  an unlocked FSA client: `FSAInit`, `FSAAddClient(NULL)`, `Mocha_UnlockFSClientEx(handle)`,
  `FSAMount(handle, "/dev/slc01", "/vol/slc", FSA_MOUNT_FLAG_LOCAL_MOUNT, NULL, 0)`. `plantTicket()`:
  if `hasTicket()` finds the title in any file under `/vol/slc/sys/rights/ticket/apps`, it touches
  nothing. Otherwise it uses the public `cetk` (`isPublicTicket`: sig type `0x00010004`, issuer
  `Root-CA00000003-XS0000000c`, title ID match, device and account 0), else `generateTik()` (the
  fake ticket NUSspli makes for its own installs). The bucket file is
  `.../ticket/apps/<hash[2]&0x0F>/<hash[3]&0x1F>.tik` from SHA-1 of the title ID; an existing file
  is copied to the SD card (`NUSspli-tickets/`), the ticket is only appended, `hasTicket()`
  verifies it, and the backup is restored (or a new file removed) on failure. No `title.list`
  write.
- **Task** (`src/nim.c`): calls the C++ exports of `nn_nim.rpl` directly: `Initialize`,
  `RegisterTitlePackageTask(config, NULL, 0)`, `Finalize`; `ResultError::Construct/GetErrorCode`
  turns a result into `105-xxxx`; `ListTitlePackagesStatically` / `GetTitlePackageInfos` /
  `UnregisterTitlePackageTask(packageId)` list and remove tasks. NUSspli fills the 0x18 config
  itself (`MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy` crashed a 5.5.5E console in their
  test): title ID at `0x00`, version at `0x08`, `titleType` at `0x0C` (0 app/demo, 1 update,
  2 DLC), device at `0x0D` and `0x0F` (1 internal, 2 USB), `0x15` = 1, `0x16` = 1 (install now),
  contents NULL / 0 (a TMD content list was refused `0xC0512E80`).
- **Errors seen**: `105-0583` already in Download Management, `105-0601` already installed,
  `105-0955` file not on the servers, `105-1017` icon download failed, `105-3683` no ticket at
  install. With Inkay on, every handoff failed `105-1017` (Inkay patches the nim-boss IDBE host to
  `idbe-wup.cdn.pretendo.cc`, which does not resolve); the PR asks the user to turn Inkay off (a
  Pretendo account then had a Wii U Menu without icons; an NNID account was fine). While a task
  that was registered is held, the Download Management applet opens blank until it is removed.
- **Port in wiiu-eshop** (2026-12-25): `src/nus/nus_system.cpp` does the same steps from the plugin.
  `Mocha_MountFSEx("wiueshop_slc", "/dev/slc01", "/vol/slc", FSA_MOUNT_FLAG_LOCAL_MOUNT, ...)` does
  the FSA/Mocha mount and adds a devoptab; `has_ticket` / ticket planting use the same bucket
  walk, SHA-1 path, SD backup (`wiiu/wiiu-eshop/tickets`), append and verify/restore; then
  `nn_nim.rpl` is resolved with `OSDynLoad_Acquire` / `FindExport` and called with the same
  config. `GET /nus/system?tid=&to=&key=&ver=` runs it in the NUS job thread; a title page has
  **Send to Download Management** and **Remove from Download Management** in its NUS section.
  Removal (`GET /nus/system?tid=&remove=1`) resolves `GetNumTitlePackages`,
  `ListTitlePackagesStatically`, `GetTitlePackageInfos` and `UnregisterTitlePackageTask`, finds
  the package ID by the title ID in the task info block and removes the task (the way out of
  `105-0583` and of a stuck task). Diagnostic lines start with `nus-system:` in
  `wiiu/wiiu-eshop/wiiu-eshop-diag.txt`.
- **Console run 1 (2026-12-25 19:27, first build with the JS fix).** The request reached the
  plugin: `nus-system: 00050000101ca800 v0 type=0 usb=0 ticket=fake len=696`, then
  `ticket bucket ok, ticket absent`. So from the eShop applet the Mocha SLC mount works and the
  bucket walk works (the tracer's `-6` was its plain `FSOpenDir`, without a mount). The append
  then failed (`append failed; restore FAILED`) and the store showed `sys-plant`. Most likely cause (the new diag lines confirm it next run): the
  ticket folder `apps/<hash[2]&0x0F>/` (for this title `apps/0008/`) was missing. NUSspli
  PR #500 never makes that folder (its test console had it), and `fopen(..., "ab")` on a
  missing folder fails. The "restore FAILED" text was wrong too: a file that was never made
  needs no restore. Fix: `slc_ensure_parent()` makes the folder with the devoptab `mkdir` (mode
  0x660, the FSAMakeDir mode NUSspli uses) when the title has no bucket file; a failed write
  removes the new folder again; the restore check treats an absent file as restored and reports
  "no ticket file left" (and only `ENOENT` means absent: any other `stat` error stops the
  handoff with `sys-slc` before any write); `slc_write()` logs the failing stage and `errno`; a
  new line
  `nus-system: ticket file <path> present|absent` names the bucket file. Console run 2 (below)
  confirmed the ticket write, the new bucket folder, the icon host write and `nn_nim` `Initialize`
  from the eShop applet; `RegisterTitlePackageTask` then answered `105-0229`.
- **Console run 2 (2026-12-25 19:53, build with `slc_ensure_parent()`).** Diag lines:
  `00050000101ca800 v0 type=0 usb=0 ticket=fake len=696`, `ticket bucket ok, ticket absent`,
  `ticket file wiueshop_slc:/sys/rights/ticket/apps/0008/00000018.tik absent`, then
  `fake ticket planted` (the missing folder `0008` was made, the file appended and read back),
  `icon host: 4 repaired, 0 already Nintendo, 0 unknown`, `nn_nim Initialize -> 0000000000`,
  `config tid=00050000101ca800 ver=0 type=0 dev=1/1` (the TMD of this title is version 0, so
  `tmd.0` exists), then `RegisterTitlePackageTask -> 0xc0507280 code=1050229` after 8 seconds.
  `105-0229` is `EC_CONNECT` in the NIM error list (WiiUBrew). Most likely cause: NIM's
  e-commerce (EC) client could not connect to the shop server (ECS). Inkay also patches the nim-boss shop URLs
  (`0xE2282DB4` and `0xE22830A0` ECS, `0xE22830E0` NUS, `0xE2281964`/`0xE22819B4` tagaya, plus
  pushmo/pushmore) to `*.wup.shop.pretendo.cc`, and no such DNS record exists (checked: NXDOMAIN
  for all of them). The icon repair fixed 105-1017 as designed; this was the next Inkay host.
  Fix: `nim_shop_host_fix()` writes the eight Nintendo `*.wup.shop.nintendo.net` strings back the
  same way as the icon hosts (exact Pretendo text only, read-back check; the Nintendo string
  with its NUL ends before the next patched slot, smallest gap 0x34, checked in the host test);
  diag line `nus-system: shop host: N repaired, N already Nintendo, N unknown`. New error token
  `sys-shop` (105-0229) whose `msg` carries the shop repair counts; the store text is "The
  Download Management could not reach Nintendo's shop server (105-0229)." Inkay's
  `*.c.shop.pretendo.cc` strings were left alone in that build. After a reboot Inkay patches
  the hosts again; a task that is already registered stays in NIM's list (the content download
  uses the unpatched ccs CDN host).
- **Console run 3 (2026-12-25 20:29, build with the eight `*.wup.shop` repairs).** The owner
  reported the same `105-0229` with `shop host: 8 repaired, 0 already Nintendo, 0 unknown` (the
  SD card copy of the log has no lines from this run: the log stays in memory until the Wii U
  Menu gets the screen back, so the card was probably moved before that). So the `*.wup.shop`
  hosts are probably not the ones NIM's EC connect fails on. The five `*.c.shop` slots are the
  other shop group in nim-boss: `0xE22B3EF8` ECS base, `0xE22B3F30` ECS, `0xE22B3F70` IAS,
  `0xE22B3FBC` CAS, `0xE22B3FFC` NUS. Most likely their Nintendo originals are the 3DS-style
  `*.c.shop.nintendowifi.net` hosts, not `*.c.shop.nintendo.net` (no DNS record): they resolve,
  and port 443 answers with a Nintendo CA - G3 certificate and asks for the Nintendo client
  certificate (a bare client fails the handshake without one, as on `ecs.wup.shop.nintendo.net`;
  2026-12-25: ecs 198.62.122.162, ias .163, cas .160, nus .164). Facts that fit: the `ias`
  string is 76 bytes = the distance to the next slot (`0xE22B3FBC`), the `cas` string is 64
  bytes = it, `nus` is 63 bytes (next slot assumed 0x40 after `cas`), and the ECS base 36 bytes;
  Inkay writes `strlen+1` bytes only, so the bytes behind its shorter Pretendo string must
  still be the Nintendo tail: `SOAP\0` at the four full URLs, `.net\0` at the base.   Fix:
  `SHOP_HOSTS` has 13 entries now (8 `*.wup.shop`, 5 `*.c.shop`); `repair_url_slots()` checks
  that tail before a write and leaves a slot with other bytes alone, logging `nus-system: url
  slot <address> tail <hex>` (checked in the host test: `all tests passed`).
- **Console run 4 (2026-12-25 21:03, build with the 13 shop slots).** The owner reported the same
  `105-0229` with `shop host: 10 repaired, 0 already, 3 unknown` (again only the dialog text;
  the SD card diag copy stayed at 19:53). So (with the eight `*.wup.shop` slots as in run 3)
  ten slots matched their tail and three did not. The guess then was that two `*.c.shop` slots
  matched and three did not and that those three hold the Wii U
  `*.wup.shop.nintendo.net` URL of the same service behind Inkay's NUL (`et\0` / `AP\0`
  instead of `.net\0` / `SOAP\0`). Run 5 showed that guess was wrong (see below): all five
  `*.c.shop` slots matched, and the three unknown slots were `*.wup.shop` slots. Fix in this
  build: each `*.c.shop` entry of `SHOP_HOSTS`
  names two Nintendo candidates, the 3DS-style URL and the Wii U `*.wup.shop.nintendo.net` URL
  of the same service (`nintendoAlt`); `repair_url_slots()` writes the candidate whose tail is
  behind Inkay's NUL (the eight `*.wup.shop` and four icon slots have one candidate). A slot
  that matches no tail is left alone. Its address and bytes (`<addr4>:tail <hex>`,
  `<addr4>:cur <hex>`, `:read`, `:write`) go in the store error note (`105-0229 shop server
  unreachable (shop host 10 repaired, 0 already, 3 unknown [1964:tail 2f6c61746573,
  2584:tail 750068747470, 25b8:tail 750000000000])`) and the diag log, so the next result shows
  the real bytes even without the diag file. **Still unproven until the next console run:**
  whether these repairs remove `105-0229`, and the steps after a successful registration
  (download, ticket at install, icon in Download Management).
- **Console run 5 (2026-12-25 21:32, build with the two-candidate `*.c.shop` table and the
  `url slot … tail|cur` diag).** The owner reported the same
  `105-0229` (`RegisterTitlePackageTask` 16 s after `Initialize`, against 8 s in run 2). This
  time the SD diag log had the run 5 lines, with the bytes behind Inkay's NUL of the three
  unknown slots:
  `url slot e2281964 tail 2f6c61746573745f76657273696f6e00` (`/latest_version\0`),
  `url slot e2282584 tail 7500687474703a2f2f707573686d6f2e` (`u\0http://pushmo.`),
  `url slot e22825b8 tail 75000000000000000000e2031fcce203` (`u\0` and zeros),
  then `shop host: 10 repaired, 0 already Nintendo, 3 unknown`. So the three unknown slots were
  the `*.wup.shop` tagaya and pushmo slots, not `*.c.shop`: the five `*.c.shop` slots matched
  the 3DS-style tail in both runs 4 and 5. The tails give the true originals (checked with
  Python: they fill the slot gap and their tails match the diag bytes):
  - `0xE2281964`: `https://tagaya.wup.shop.nintendo.net/tagaya/versionlist/%s/%s/%s/latest_version`
    (79 chars + NUL = 80 bytes = the 0x50 gap to `0xE22819B4`);
  - `0xE2282584`: `https://pushmo.wup.shop.nintendo.net/pushmo/d/%s/%u` (51 chars + NUL = 52
    bytes = the 0x34 gap, `https://`, not `http://`);
  - `0xE22825B8`: `https://pushmo.wup.shop.nintendo.net/pushmo/c/%u/%u` (51 chars + NUL = 52
    bytes).
  The other five `*.wup.shop` slots (ECS x2, NUS, tagaya latest, pushmore) matched in runs 3-5.
  `SHOP_HOSTS` has the three corrected strings now, and the host test reproduces the run 5
  memory (Inkay's 13 strings, the three tails, repair -> 13 repaired, 0 unknown, memory equals
  the table). `pushmo.wup.shop.nintendo.net` (CNAME `pushmo.wup.eshop.nintendo.net`, no A
  record) and `pushmore.wup.shop.nintendo.net` (NXDOMAIN) are dead on Nintendo's DNS too, so a
  console with Inkay off (PR #500) has the same dead hosts. `tagaya.wup.shop.nintendo.net`
  resolves (`tagaya.wup.eshop.nintendo.net`, 54.187.25.111). The next run (`13 repaired, 0
  unknown`) tells whether the tagaya/pushmo slot was the last dead host, or whether `105-0229`
  has another cause.
- **Other possible causes checked (2026-12-25, before the run 6 build).** No console test yet;
  these are facts from the source and from DNS. The other Inkay IOSU patches do not point at
  dead hosts: `account.pretendo.cc`, `nppl.app.pretendo.cc`, `n.app.pretendo.cc`,
  `npns-dev.c.app`, `npvk.app` and `npts.app` resolve (Inkay's account host is needed for the
  PNID sign-in). `https://pls.wup.shop.nintendo.net/pls/upload` has no DNS record on Nintendo's
  side either, so that slot is left alone. Cemu's emulation of the eShop's PPC EC library
  (`napi_ec.cpp`) and `refs/SOAP` `wup/routes/ecs.js` show the protocol this way (no nim-boss
  dump exists, so this is not proof of what IOSU does): ECS `GetAccountStatus` is sent with the
  device ID, region and country only (no account token); the console then signs an IAS
  challenge with its device key and cert chain, and IAS returns the device token. So the EC
  device login does not use an NNID; the Pretendo PNID should not block it. Our task config
  matches the final PR #500 values (`unknown15 = 1`, `postDownloadAction = 1` = install now).
  PR #500 does not say whether its fake-ticket branch was tested (`TICKET_PLANT_OK_FAKE`); it
  links a missing ticket only to the install-time `105-3683`, and there is no evidence that a
  planted ticket affects registration. The content host (`ccs`) is not patched by Inkay. Two things stay unproven with Inkay on: the NoSSL patch (`0xE1019F78` = `mov r0,#1`)
  and a possible copy of a shop URL inside NIM from before the repair. Run 6 (below) gave
  `shop host: 13 repaired, 0 already Nintendo, 0 unknown` and `105-0229` stayed, so the build
  after run 6 added the probe from the eShop process (DNS and TCP connect to the shop hosts) and
  the EC account reset; run 7 froze with the reset, which is removed again (below).
- **Console run 6 (2026-12-25, build `6b91a0e1…`; result from the dialog).** The owner reported
  `105-0229 shop server unreachable (shop host 13 repaired, 0 already, 0 unknown)`: the repair
  wrote all 13 shop slots and the error stayed. The SD copy of the diag log was still the run 5
  one, so there are no `nus-system:` lines of run 6. So `105-0229` is not a remaining bad shop URL
  in the Inkay table; the EC connect fails for another reason with Inkay on.
- **PR #500 fidelity check (2026-12-25, after run 6).** PR #500's `src/nim.c`, `src/ticket.c`
  (`plantTicket`, `isPublicTicket`, `hasTicket`, `ticketRecordSize`, `ticketPath`, `generateTik`)
  and `pdSystemDownload()` in `src/menu/predownloadMenu.c` were read again against
  `src/nus/nus_system.cpp` and `src/nus/nus_ticket.cpp`. They match in:
  - the call order: ticket check and plant, `Initialize`, config, `RegisterTitlePackageTask(cfg,
    NULL, 0)`, error code, `Finalize`;
  - the 0x18 config: titleVersion 0x08, titleType 0x0C (0 game/demo, 1 update, 2 DLC), devices
    0x0D and 0x0F (1 internal, 2 USB), unknown15 0x15 = 1, postDownload 0x16 = 1;
  - the error code: `ResultError::Construct` and `GetErrorCode` between `Initialize` and
    `Finalize`;
  - the removal path: package ID found by the title ID in the first 8 bytes of the 0x50 info
    block, `UnregisterTitlePackageTask(packageId)`;
  - the ticket bucket walk: folders of 4 characters, files of 12, records stepped by
    `total_hdr_size`;
  - the public-ticket test: sig type 0x00010004, issuer `Root-CA00000003-XS0000000c`, title ID,
    device ID 0, account ID 0;
  - append only, verify with the bucket walk, restore the old file on failure.
  Kept on purpose: a fixed ticket ID for a generated ticket (`0x0005…` | low 48 bits of the title
  ID; PR: random low 48 bits) and the `The Wii U Eshop` app tag in the header inside the signature
  field. This check changed no code.
- **Build after run 6: EC account reset, retry and network probe (run 7 froze).**
  `nim_resolve()` in `src/nus/nus_system.cpp` also took the optional exports `GetAccountId`,
  `IsECommerceInfrastructureStandbyMode` and `UnregisterECommerceAccount`. When
  `RegisterTitlePackageTask` failed with `105-0229` and `s_inkay_seen` was set (Inkay's Pretendo
  text was found in IOSU memory in this process), the handoff logged the EC account state, called
  `UnregisterECommerceAccount()` and registered again. Reason: the EC account (NIM's device token
  for the shop servers) may have been made while the dead Pretendo shop hosts were in place. If
  `105-0229` stayed, `shop_probe()` (`nus_net_tcp_probe()` in `src/nus/nus_net.cpp`: DNS and TCP
  port 443, 2 s per host, no data sent) checks `ecs.wup.shop.nintendo.net`,
  `ias.wup.shop.nintendo.net`, `ecs.c.shop.nintendowifi.net`, `ias.c.shop.nintendowifi.net` and
  `account.pretendo.cc`.
- **Run 7 (build `3b3ab7a5ee986468cc088da46c6a683c`, 7,244,958 bytes): console freeze.**
  The store showed "Adding to Download Management…" (plugin state `system`); after a few
  seconds the console froze with a looping sound and the console owner had to power it off.
  The SD card had no `wiiu/wiiu-eshop/wiiu-eshop-note.txt`, and `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` was unchanged from
  run 5 (21:34). The job keeps state `system` during `nus_system_handoff()` and during the SD
  note write after it (`save_note_diag()` runs before `set_err()`/`NUS_DONE`), so the freeze
  came in one of those two. Candidates: (1) the handoff steps new in this build, reached after
  the `105-0229` register result: `GetAccountId`, `IsECommerceInfrastructureStandbyMode`,
  `UnregisterECommerceAccount` and a second `RegisterTitlePackageTask`; (2) the new SD writes
  from the eShop process (`sd_mkdirs()` / `sd_write_small()` of the note and the diag copy;
  the job had not written to the SD card during the handoff of runs 5 and 6, where the ticket
  was planted without a backup); (3) a hang inside the first `RegisterTitlePackageTask` call
  (8 s in run 2, 16 s in run 5; the owner's "a few seconds" fits it too). Runs 5 and 6
  returned the normal 105-0229 error. A hard freeze leaves no log, so the cause is not proven.
- **Build after the run 7 freeze: PR #500 calls only, fewer SD marks (not yet console-tested).**
  `src/nus/nus_system.cpp`: `GetAccountId`, `IsECommerceInfrastructureStandbyMode`,
  `UnregisterECommerceAccount`, the second `RegisterTitlePackageTask`, the optional export
  lookup and `s_inkay_seen` are removed. The handoff calls only `Initialize`, `ResultError`,
  `RegisterTitlePackageTask` and `Finalize` (NUSspli PR #500). `shop_probe()` is unchanged and
  runs after `Finalize`, on 105-0229 only. `diag_flush(sd)` calls `diag_snapshot()` (`src/sdfs.cpp`:
  one owner for the diag copy, it creates the `wiiu` folder first, checks the 0x1800 text
  against the 0x2000 session buffer and writes with `sd_write_small()`) at marks: before and
  after `Initialize`, before and after the register call, around `Finalize`, and before each
  probe host. One write per probe host (5), so a failing handoff makes 10 SD writes instead of
  16; the cost: a freeze inside a probe host ends the card copy at `probe <host> ...`, and the
  result of the host before is in that copy. Diag lines: `nus-system: probe <host> ...` (before
  the check), `nus-system: probe <host> -> <result> (<letter>)` (after it), `nus-system: nn_nim
  Finalize ...` and `nus-system: nn_nim Finalize done`. The 105-0229 note is now `105-0229 shop
  server unreachable (net ecs.wup+ ias.wup+ ecs.c+ ias.c+ account+; shop host 13 repaired, 0
  already, 0 unknown)`: `+` = connected, `d` = no DNS answer, `-` = connect failed or timed out
  (2 s each). The net probe part comes first in `out.msg`, so a long unknown-slot detail can cut
  only its own tail. The host test (`/tmp/nustest/test.cpp`) covers the note layout (with the
  worst-case detail), the probe letters and the SD flushes (5 for five hosts, 0 with a closed
  session). Build `92a511869bd21ff4d07c3371180bc639` (7,244,026 bytes) was run on the console as
  run 8 (below); the old builds were kept as temp copies in `/tmp` (removed by the system
  later).
- **Console run 8 (2026-12-26 11:54, build `92a511…`): no freeze, `105-0229` again, all probes
  `+`.** The console did not freeze. The store showed the `105-0229` error dialog, and the SD
  card had a new `wiiu/wiiu-eshop/wiiu-eshop-note.txt` (`tid: 00050000101ca800`, `ver: 0`, `time: 11:54:13`,
  `err: sys-shop`, `msg: 105-0229 shop server unreachable (net ecs.wup+ ias.wup+ ecs.c+ ias.c+
  account+; shop host 13 repaired, 0 already, 0 unknown)`) and a new `wiiu/wiiu-eshop/wiiu-eshop-diag.txt`
  (2,696 bytes). So the run 7 freeze came from the removed extra `nn_nim` calls (`GetAccountId`,
  `IsECommerceInfrastructureStandbyMode`, `UnregisterECommerceAccount` or the second
  `RegisterTitlePackageTask`), not from the SD writes and not from the probe. Diag lines:
  `nn_nim Initialize -> 0000000000` at 11:53:50, `config tid=00050000101ca800 ver=0 type=0
  dev=1/1`, `RegisterTitlePackageTask -> 0xc0507280 code=1050229` at 11:54:12 (22 s after
  `Initialize`; 8 s in run 2, 16 s in run 5), `nn_nim Finalize ...` / `nn_nim Finalize done`,
  then the five probes in the same second (`ecs.wup.shop.nintendo.net -> 0 (+)`,
  `ias.wup.shop.nintendo.net -> 0 (+)`, `ecs.c.shop.nintendowifi.net -> 0 (+)`,
  `ias.c.shop.nintendowifi.net -> 0 (+)`, `account.pretendo.cc -> 0 (+)`), `nus-job: fail
  sys-shop: …` at 11:54:13 and `nus-system: note written to wiiu/wiiu-eshop/wiiu-eshop-note.txt: yes`. So DNS
  and TCP port 443 from the eShop process reach the repaired shop hosts, the icon fetch (the
  icon slots stayed Nintendo's) did not fail, and the `105-0229` comes from inside NIM's EC
  client (IOSU), not from a dead shop host on the PPC side.
- **Console run 9 (2026-12-26 13:07, build `5e8c3f6d2090d378fdd12274716107d5`): capture, NIM sent
  no request.** No freeze; the store showed the `105-0229` dialog again; new note (`tid:
  00050000101ca800`, `ver: 0`, `time: 13:07:34`, `err: sys-shop`, `msg: 105-0229 shop server
  unreachable (net ecs.wup+ ias.wup+ ecs.c+ ias.c+ account+; shop host 13 repaired, 0 already,
  0 unknown)`) and new diag copy (2,897 bytes). Diag: eShop opened 13:06:54; handoff 13:07:20
  (`ticket present`, `icon host: 4 repaired`, `shop host: 13 repaired`); `nn_nim Initialize ->
  0000000000` 13:07:21; config line; `ec-capture: POST /ps0 soap="self-test"` 13:07:21;
  `nus-system: url capture: 13 shop slots -> 127.0.0.1:80, self-test sent`;
  `RegisterTitlePackageTask -> 0xc0507280 code=1050229` 13:07:33 (12 s after Initialize);
  `url capture restored: 13 shop slots back to Nintendo`; `nn_nim Finalize done`; five probes all
  `+`; `nus-job: fail sys-shop`; note written yes. Result: the self-test POST reached the local
  listener, so the eShop process can reach 127.0.0.1:80; no other `ec-capture:` line came, so
  NIM's EC client sent no request to the 13 shop slots while they held the capture URLs during
  the register call. The URL repair right before the register call is too late for NIM's EC
  client: it took its shop URLs before the handoff (the eShop applet uses NIM at startup; its
  code has an `ec_ticket_thread`), or NIM does not accept a captured URL without `https://`.
  The capture code (helpers, local server branch, `nus_net_local_post()`) is removed again.
- **Build after run 9: early host repair when the eShop opens (not yet console-tested).**
  `nus_system_early_host_fix()` (`src/nus/nus_system.cpp`) runs from `after_open()` in
  `src/main.cpp` (the `FSOpenFile` hook for `initial.oma`; skipped when the plugin is disabled),
  right after the diag reset at eShop open and 27 s before the handoff in run 9. WUPS lifecycle
  hooks (`INITIALIZE_PLUGIN`, `ON_APPLICATION_START`) do not run in the eShop process: the WUPS
  backend (`WiiUPluginLoaderBackend`, `WUMS_APPLICATION_STARTS`) runs them only when
  `OSGetUPID()` is 2 or 15 (Wii U Menu, game), so the function patches (`FSOpenFile`) are the
  plugin's only entry in the eShop process; the plugin globals are shared with the Menu process
  (the diag line `config read in menu: yes` in the eShop diag shows that). It does the same Mocha
  IOSU kernel repair as the handoff (4 icon slots, 13 shop slots), so NIM's first use after the
  eShop opens sees Nintendo's hosts, and logs `nus-system: early icon host: N repaired, N
  already Nintendo, N unknown` and `nus-system: early shop host: ...` (or `nus-system: early
  host fix: Mocha unavailable`). The handoff repair stays and reports `0 repaired, N already
  Nintendo` when the early repair did the work. The register call runs with Nintendo's URLs and
  no capture. Build `10c6560da5f630832541f81623c93637` (7,244,615 bytes). Checked with
  `tools/nus_syntax/check.sh` and the Docker build; not yet run on the console. Plan: run 10
  (below).
- **Console run 10 (2026-12-26 14:00, build `10c6560da5f630832541f81623c93637`): early repair
  ran, `105-0229` stayed; second press failed in the plugin.** No freeze; the store showed the
  `105-0229` dialog again; new note (`time: 14:01:10`, `err: sys-shop`) and new diag copy. Diag:
  eShop opened 13:59:44 (`early icon host: 4 repaired, 0 already, 0 unknown`, `early shop host:
  13 repaired, 0 already, 0 unknown`); handoff 14:00:18 (`ticket bucket ok, ticket present`,
  `icon host: 0 repaired, 4 already Nintendo, 0 unknown`, `shop host: 0 repaired, 13 already
  Nintendo, 0 unknown`, `nn_nim Initialize -> 0000000000`); `RegisterTitlePackageTask ->
  0xc0507280 code=1050229` at 14:00:35 (17 s after Initialize); `nn_nim Finalize done`; five
  probes all `+`; `nus-job: fail sys-shop`. The 13 shop slots held Nintendo's hosts for the
  whole handoff, yet the register call still failed: NIM's EC client does not read the shop
  hosts from these slots at the register call, it took them earlier (before 13:59:44), while
  Inkay's dead Pretendo hosts were in them (NIM's EC client runs in IOS-NIM-BOSS; the eShop
  applet uses NIM when it starts, and the Wii U Menu uses NIM too). A second press at 14:01:10
  failed in the plugin before NIM: `nus-job: fail sys-slc: SLC mount failed:
  MOCHA_RESULT_ALREADY_EXISTS (-4)` (libmocha's `Mocha_UnmountFS()` does not free `/vol/slc`:
  `FSAMount` of the same path answers `0xFFFCFFEA` again; `Mocha_MountFSEx()` maps that to -4
  and frees only its new entry).
- **Build after run 10: host repair at Menu start and at the eShop's first sockets; SLC mount
  fix; nim-boss URL scan (not yet console-tested).** (1) `nus_system_early_host_fix(when)`
  now runs at Wii U Menu start (`ON_APPLICATION_START` in `src/main.cpp`, after Inkay's
  `INITIALIZE_PLUGIN` patched the hosts and before the Menu's own NIM work), at the eShop's
  first `socket_lib_init` (function patch in the eShop process, once per eShop instance), at
  `initial.oma` open (`after_open()`) and in the handoff. Diag lines carry the call site:
  `nus-system: menu start icon host: …`, `menu start shop host: …`, `first sockets …`, `eShop
  open …`. `diag_reset()` at eShop open clears the earlier lines; their results are kept in
  shared memory (`s_beforeOpen`) and written after the reset as `nus-system: before eShop:
  menu start: icon 4 repaired, 0 already, 0 unknown; shop 13 repaired, 0 already, 0 unknown`
  (plus `| first sockets: …` when the eShop initialized sockets before `initial.oma`)
  (`nus_system_early_report()`). A repair at Menu start is in place before the eShop starts,
  so the host is Nintendo's before NIM's EC client does its first network work, whenever
  that is. (2) The handoff keeps the SLC store mounted for the whole eShop process: the
  `SlcGuard` (unmount + deinit) and the `Mocha_UnmountFS()` at the start are removed, and
  `MOCHA_RESULT_ALREADY_EXISTS` (-4) from `Mocha_MountFSEx()` counts as mounted (the first
  mount's devoptab and FSA client stay; libmocha frees only the new entry). The `/dev/mocha`
  handle is still closed on every exit (`MochaHold`): libmocha keeps its state (`mochaInitDone`,
  `iosuhaxHandle`) in the plugin's shared memory, so the Menu and the next eShop session must
  find it closed; closing the handle does not touch the mount. The second press logs
  `nus-system: SLC store already mounted, using it` and goes on to NIM. (3) On a `105-0229`
  failure the handoff runs `nim_boss_url_scan()`: a read-only scan of IOS-NIM-BOSS memory
  (`0xE2280000-0xE26D0000`, 4.3 MB, from the first known URL slot `0xE2281964` to the region
  end, physical `0x13140000`; wiiubrew CAFE-IOS memory map: the module region is
  `0xE2000000-0xE26D0000` / physical `0x12EC0000`; the strings, data, bss and heap are
  scanned, the code before `0xE2280000` is not) with `Mocha_IOSUMemoryRead()` (probed on slot
  `0xE2282DB4`, virtual first, physical second) for `pretendo.cc`; 8 KiB chunks with a
  128-byte overlap, stops at a read error, never writes. Each hit goes to the diag text as
  `nus-system: scan <addr> <string>`, then `nus-system: scan (virtual): N hits (N shown), N
  reads, N ms` (at most 14 strings). Pretendo's own services stay (nppl, npns, npvk, npts,
  n.app, pls); a hit with a shop host name (ecs, nus, tagaya, pushmo, pushmore, ias, cas) is a
  copy NIM made for itself. Build `27da84ff5346c53193c47d91ad9a6951` (7,246,823 bytes). Checked
  with `tools/nus_syntax/check.sh` and the Docker build; not yet run on the console (run 11).
- **Console run 11 (2026-12-26 15:12, build `27da84ff5346c53193c47d91ad9a6951`): the Menu-start
  repair ran, `105-0229` stayed, the page said "Adding to Download Management…" forever.**
  Diag: `before eShop: menu start: icon 4 repaired, 0 already, 0 unknown; shop 13 repaired, 0
  already, 0 unknown`; `eShop open` and `first sockets`: `0 repaired, 4/13 already`; handoff:
  ticket present, hosts already Nintendo, `nn_nim Initialize -> 0000000000`,
  `RegisterTitlePackageTask -> 0xc0507280 code=1050229` (11 s), `nn_nim Finalize done`, then
  nothing: no `scan` line, no new note (note file still run 10's, 14:01:10, `err: sys-slc`). No
  crash, no freeze, no dialog. The first `Mocha_IOSUMemoryRead()` call of `nim_boss_url_scan()`
  never returned on this console (MochaPayload IOCTL 0x01 is a plain `memcpy` on the MCP), so
  the job thread blocked in the register step for good. The 13 shop slots were Nintendo's from
  Menu start and the register call still failed: `105-0229` is not a leftover Pretendo URL in
  those slots. The scan is removed; the plugin never calls `Mocha_IOSUMemoryRead()` again.
- **Build after run 11: memory scan removed; 60 s handoff timeout; IOSU syslog over TCP to a PC
  (not yet console-tested).** (1) `nim_boss_url_scan()` and its `Mocha_IOSUMemoryRead()` call
  are gone; the 105-0229 path keeps `diag_flush()` and `shop_probe()`. (2) `nus_job_status()`
  in `src/nus/nus_job.cpp`: `s_sysAtMs` is set when `NUS_SYSTEM` starts (cleared at job start
  and in `nus_job_forget()`); after `NUS_SYSTEM_LIMIT_MS` (60 s) a sticky flag `s_sysTimedOut`
  makes the status `state: "error"`, `err: "sys-timeout"`, `msg: "no answer from the Download
  Management after 60 s; the task may still be added"`, so `/nus/status`, the store watcher
  and `nus_api_summary()` all see the same state and the page shows an error dialog, not
  "Adding to Download Management…" forever. `handle_system_remove()` refuses while
  `nus_job_busy()` (the stuck job thread may still be inside nn::nim). New store text
  `nus_err_sys_timeout` (8 languages, `shop/ninja/js/i18n.js`, `NUS_ERRS` in `eshop.js`). (3)
  Diagnostic, off by default (ini `iosu_syslog=1`, `g_cfg.iosu_syslog`, `0` in
  `DEFAULT_INI`): `nus_system_syslog_start()` (`src/nus/nus_system.cpp`) calls
  `Mocha_StartTCPSyslogLogging(false, 0)` and runs at Wii U Menu start (`src/main.cpp`, log
  line `IOSU syslog over TCP: start 0`); the handoff calls `Mocha_StartTCPSyslogLogging(false,
  0)` again while it holds Mocha (diag line `nus-system: IOSU syslog over TCP -> 0`; a second
  start with the same settings keeps the server). The MCP waits for the UDP beacon
  `WIIU_TCP_SYSLOG_BEACON_V1` on port 4445, then connects to the beacon sender on TCP 7965 and
  streams the IOSU syslog (NIM, EC, NSEC; history buffer first); the PC sends a `0x00` byte
  about every second. The server stays on until power-off. Build
  `bd9f4fad04c517c65e43ba6d53202ce1` (7,246,680 bytes). Checked with `tools/nus_syntax/check.sh`
  and the Docker build; not yet run on the console (run 12).
- **Run 12 result (2026-12-26, build `bd9f4fad04c517c65e43ba6d53202ce1`): `105-0229` again, no freeze, all probes `+`; PR #500 triple-check and `wiiuEC` RE (2026-12-26).** Run 12: ticket present, icon and shop hosts "already Nintendo", `nn_nim Initialize -> 0`, `RegisterTitlePackageTask -> 0xc0507280 code=1050229` after 12 s, `nn_nim Finalize done`, probes `ecs.wup+ ias.wup+ ecs.c+ ias.c+ account+`, note `err: sys-shop`, no freeze (the 60 s timeout was not exercised: no `sys-timeout` line in the diag). The IOSU syslog over TCP gave only the old history replay, no live NIM lines (do not use it again).
  - **PR #500 port is correct.** Compared again with the PR diff and comments: 0x18-byte config (`tid` u64, `version` u32, `type` 0 game/demo / 1 update / 2 DLC, `device1`/`device2` 1 internal / 2 USB, `unknown15 = 1`, `postDownload = 1`), `Initialize` → `RegisterTitlePackageTask(cfg, NULL, 0)` → `Finalize`, errors through `nn::nim::ResultError`, `UnregisterTitlePackageTask(packageId)`. The PR author tested games, demos, updates and DLC on internal memory and USB, **with Inkay off and a user that has a Nintendo Network ID**; the PR text itself says to turn Inkay off for the icon server and to use a Nintendo Network ID user. Nothing in the port explains `105-0229`.
  - **Config and title version are fine.** Test title `00050000101ca800`: NUS `tmd` and `tmd.0` answer 200 (5140 bytes, version 0, 11 contents); `tmd.16`/`tmd.32` are 404. So the version in the config (0) matches.
  - **The eShop bridge is the same NIM call.** `wiiuEC.registerTitleDownloadTask` handler `0x20dc1b4` in `wave.elf`: local checks first (`FUN_020dbef0`, `FUN_0215e798` with `ACPGetApplicationBox`), then `MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy(cfg, tidLo, tidHi, type, 0)` + `RegisterTitlePackageTask(cfg, 0, 0)`; error code = `GetErrorCode ^ 0x80000000` (the old `0x10221B` = 105-7307). Three callers of `RegisterTitlePackageTask` exist in the applet. The stock eShop's EC library (`nn_ec`) talks to Nintendo's EC servers; Inkay does not patch those URLs for the applet. So the bridge from store JS would most likely fail the same way on a PNID console; it was **not** added.
  - **Inkay's eShop applet patches are page patches only** (`src/patches/eshop_applet.cpp`): at `initial.oma` open it replaces `https://ninja.wup.shop.nintendo.net/ninja/wood_index.html?` with `http://samurai.wup.shop.pretendo.cc/ninja/wood_index.html?`, adds `samurai.wup.shop.pretendo.cc` to the applet's URL allowlist and replaces the applet's root CA. It does not touch NIM's shop hosts (those are the IOSU URL patches the plugin repairs). Pretendo serves only a stub eShop page.
  - **Conclusion (strong evidence, not proven):** most likely NIM's EC connect (`105-0229`) needs the console's Nintendo eShop account state at Nintendo's servers. A Pretendo account (PNID) does not exist at Nintendo, so the connect fails before any shop request. The plugin cannot create that state. The PR author's working setup was a user with a **Nintendo Network ID** and **Inkay off** (not yet tried with this plugin). With only a PNID, use the direct NUS install, which works with Inkay on.
  - Change after run 12: the `105-0229` dialog text and note now say this in short (`sys-shop` message in `src/nus/nus_system.cpp`, `nus_err_sys_shop` in `shop/ninja/js/i18n.js`); the five probes stay in the diag log only.
- **Run 14 result (2026-12-27, build `e5718801d5f4165d402093bfc39ceb84`): `105-3543`, the EC patch worked.** Note (`wiiu/wiiu-eshop/wiiu-eshop-note.txt`, `time: 01:07:00`): `err: sys-refused`, `msg: Download Management refused it: 105-3543`; run 14 got past the EC gate. The diag copy was lost (the next boot's Menu-start save overwrote `wiiu/wiiu-eshop/wiiu-eshop-diag.txt`; fixed in run 15), so the patch and register diag lines were not captured. `105-3543` = `BOSS_TASK_INVALID_TASKRECORD_VALUE`; raw `0xE056EB80` has one source in NIM, the result table entry at `0xE20529F8` (case 2 of `FUN_e20527bc`), used by `FUN_e20375b4` <- `FUN_e2035f50` / `FUN_e2066324`. Details: `docs/IOSU_NIM_NOTES.md`.
- **Run 15 build (2026-12-27, build `1e1ee796eadb5c70159c0665f57d7f4f`, 7,247,961 bytes; not console-tested yet): BOSS task-record result patch and diag overwrite fix.** Before `api.reg` the handoff now also writes 0 over `0xE20529F8` through the shared helper `iosu_patch_word_zero()` (check old == `0xE056EB80`, read back; diag line `nus-system: boss record map patch at e20529f8: old=... new=... ok=...`; a second handoff in the same boot logs `ok=1`), so BOSS status 2 maps to 0 (success) in `FUN_e20375b4` and its callers; the EC patch uses the same helper. The patch is global until reboot and masks the BOSS check, not its cause. `save_eshop_files()` in `src/main.cpp` returns when `g_runs == 0` (no eShop session in this boot), so the   Menu-start diag text no longer overwrites the last session's diag file. New `105-3543` note text (`sys-refused`). Checked with `tools/nus_syntax/check.sh` and the Docker build.
- **Run 15 result (2026-12-27, build `1e1ee796eadb5c70159c0665f57d7f4f`): both patches worked; `105-3699`.** Diag kept this time (3305 bytes): `nus-system: ec map patch at e204fc6c: old=c0507280 new=00000000 ok=1`, `nus-system: boss record map patch at e20529f8: old=e056eb80 new=00000000 ok=1`, then `RegisterTitlePackageTask -> 0xe0573980 code=1053699` after 34 s; note `err: sys-refused`, `msg: Download Management refused it: 105-3699`. `105-3699` = `MCP_ES_ERROR_EXT_NO_EXISTS` (name table group `0x00073980` at `0xE221B7D8`). Raw `0xE0573980` has one source in NIM: the result pool word at `0xE2053018`, case `-102` of the mapper `FUN_e2052AA4`, called from the result normalizer `FUN_e20573EC`. Details: `docs/IOSU_NIM_NOTES.md`.
- **Run 16 build (2026-12-27, build `e0c4fd28779d18829a4b4e2106122c87`, 7,247,851 bytes; not console-tested yet): MCP ES result patch.** Before `api.reg` the handoff also writes 0 over `0xE2053018` (the three result masks are now one table, `RESULT_MASKS`, through `iosu_patch_word_zero()`; check old == `0xE0573980`, read back; diag line `nus-system: mcp es map patch at e2053018: old=... new=... ok=...`), so the mapper's case `-102` returns 0 (success); the EC and BOSS patches stay. The patch is global until reboot and masks the MCP ES result, not its cause. Checked with `tools/nus_syntax/check.sh` and the Docker build.
- **Run 16 result (2026-12-27, build `e0c4fd28779d18829a4b4e2106122c87`): all three patches worked; `105-3012`.** Diag kept (3391 bytes): the three `map patch ... ok=1` lines, then `nus-system: RegisterTitlePackageTask -> 0xe055e200 code=1053012` after 24 s; note `err: sys-refused`, `msg: Download Management refused it: 105-3012`. Raw `0xE055E200` = 105-3012 (two name table groups share header `0x5E200`; the name is not proven). The register path `FUN_e20155d8` -> `FUN_e2013158` -> `FUN_e2013138` -> `FUN_e2040940` -> `FUN_e21faea4` returns `0xFFFCFFE9`, which the FS-status mapper `FUN_e204fc88` (literal `0xE204FF04`, pool input `0xFFFCFFE9` at `0xE204FF00`) maps to `0xE055E200`. Details: `docs/IOSU_NIM_NOTES.md`.
- **Run 17 build (2026-12-27, build `a6c980aeb415d60ed6df39a2e683be4e`, 7,247,901 bytes; not console-tested yet): FS-status mapper result patch.** Before `api.reg` the handoff also writes 0 over `0xE204FF04` (fourth row of `RESULT_MASKS`, through `iosu_patch_word_zero()`; check old == `0xE055E200`, read back; diag line `nus-system: fs map patch at e204ff04: old=... new=... ok=...`), so `FUN_e204fc88(0xFFFCFFE9)` returns 0 (success) in all callers and `FUN_e2040940` returns 0; the EC, BOSS and MCP ES patches stay. The patch is global until reboot and masks the FS-status result, not its cause. Checked with `tools/nus_syntax/check.sh` and the Docker build.
- **Run 17 result (2026-12-27, build `a6c980aeb415d60ed6df39a2e683be4e`): the register call succeeded; the title showed in the Download Management; nothing was downloaded or installed.** Note (`time: 12:15:00`): `err: (none)`, `msg: added to the Download Management (existing ticket)`. The diag text of the session is lost (the next session at 12:15:56 reset it and replaced `wiiu/wiiu-eshop/wiiu-eshop-diag.txt`, 1353 bytes). That diag shows a remove attempt at 12:16:14 that stopped after `nus-system: nn_nim Initialize -> 0000000000`: the eShop closed at 12:16:30 (most likely the store's remove request, 15 s JS timeout, gave up), so the remove blocked inside `GetNumTitlePackages` / `ListTitlePackagesStatically` / `GetTitlePackageInfos`. Details: `docs/IOSU_NIM_NOTES.md`.
- **Run 18 build (2026-12-27, build `2ec78b948823b0d4651ff0409aa7a020`, 7,249,192 bytes; not console-tested yet): task-state diagnostics.** Masks unchanged. After a successful handoff (after the note write, store already at "done") `job_system()` calls `nus_system_task_report()`: nn::nim init, `GetNumTitlePackages` / `ListTitlePackagesStatically` / `GetTitlePackageInfos`, one diag line per 0x50-byte info block (`nus-system: task N pkg=... tid=... state=... err=... code=... total=... done=...`), a `task report: <call> ...` mark before each call; the report and the remove path share `nim_list_infos()` (step marks, `nim_diag_info()` per task), the remove path also marks `UnregisterTitlePackageTask`; `code=` is 0 when both `err=` words are 0; `save_note_diag()` also writes `wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt`; `nus_api_forget()` clears `s_sysRemoveBusy`. If the report blocks (no `task report: done` line), Send and Remove answer `busy` until the eShop is closed once. Checked with `tools/nus_syntax/check.sh` and the Docker build.
- **Run 18 result (2026-12-27, build `2ec78b948823b0d4651ff0409aa7a020`): register OK; the Download Management showed "Installed" within seconds; nothing was downloaded or installed.** Super Mario 3D World `0005000010145d00` v0 (fake ticket, USB, about 1.6 GB). Note: `err: (none)`, `msg: added to the Download Management (fake ticket)`. Diag (`wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt`, 3879 bytes): all four patches `old=00000000 new=00000000 ok=1`, `RegisterTitlePackageTask -> 0000000000 code=0` at 13:02:00 (9 s after the config line), task report in the same second: `task 0 pkg=0000000000000023 tid=0005000010145d00 ver=0 type=0 d1=2 b0e=0 d2=2 b14=0 state=4 err=00000000/00000000 code=0 total=16298894773168436964 done=0`, `task report: done`. The Download Management applet opened at 13:02:31 and showed Installed (state 5). State 4 is set only by NIM's install step (`FUN_e201d6d8` / `FUN_e203bb00` -> `FUN_e205713c` -> state 5), called from the task workflow functions, not from the register handler; so the NIM worker thread ran the task while the four masks were still in place. Details: `docs/IOSU_NIM_NOTES.md`.
- **Run 19 build (2026-12-27, build `9b8515603e118331ede44fbfc0755c01`, 7,251,545 bytes; not console-tested yet): masks restored after the register call, MLC title-folder probe, task state follow.** `iosu_restore_word()` puts the original result words back right after `api.reg()` returns (diag `nus-system: <name> map restore at <addr>: old=... new=... ok=...`), so the NIM worker gets the real results instead of masked successes as early as the plugin can (the register handler adds the task to the NIM list before it returns, so the worker may still run steps while the masks are in place). `nus_system_task_report()` first probes `/vol/storage_mlc01/usr/save/system/nim/title` with the job's SD session client unlocked by Mocha (`sd_unlock()`; `nus-system: mlc probe: unlock=...`, `nus-system: mlc stat <name> -> <status> size=...`, `nus-system: mlc title dir (<n>): ...`), then follows the task state for up to 15 s (`GetTitlePackageInfos` every 500 ms; `nus-system: follow t=<ms> <idx> st=<state> e=<err0>/<err1> c=<code> done=<bytes>`: first sample always, later lines on state or error changes and at most four progress lines; `nus-system: follow: end at t=<ms>`; the task line and every follow line go to both SD copies). Checked with `tools/nus_syntax/check.sh` and the Docker build.
- **Run 19 result (2026-12-27, build `9b8515603e118331ede44fbfc0755c01`): masks restored; the worker reports `105-3699` in its install step.** Mutant Mudds Super Challenge `00050000101ca800` v0, existing ticket, target USB (`dev=2/2`). Note: `err: (none)`, `msg: added to the Download Management (existing ticket)`. Diag (`wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt` = `wiiu/wiiu-eshop/wiiu-eshop-diag.txt`, 4993 bytes): four `map restore ... old=00000000 new=<val> ok=1` at 13:51:16 right after `RegisterTitlePackageTask -> 0000000000 code=0`; MLC probe `mlc probe: unlock=1`, stats `-> 0`, `mlc title dir (3): download_bitmap/,idbe/,title_package_context.exi` (folder exists); task `state=4 ... done=0`; follow `t=501ms st=4` then `t=4532ms st=7 e=e0573980/00000000 c=1053699 done=0`; no `follow: end` line (card copy stops at 13:51:21). Download Management showed Error 105-3699; owner deleted the task. The install step `FUN_e201d6d8` -> `FUN_e205713c` sets MCP target device (ioctl 0x8D), starts `InstallSetupContextThenInstallTitleAsync` (0xF2) and polls `InstallGetLastResult` (0xF5); `105-3699` = `MCP_ES_ERROR_EXT_NO_EXISTS`. Run 19 read this as a USB target with no USB drive attached (the store dialog focuses `usb` first); run 20 disproved that (see below). State 4 was set inside the register window: the worker steps before the install step ran under the masks. Details: `docs/IOSU_NIM_NOTES.md`.
- **Run 20 build (2026-12-27, build `937615608a85a26e074598ec8cd29cc2`, 7,252,548 bytes; not console-tested yet): USB refusal, target storage probe, store assets regenerated.** `job_system()` queries `nus_free_space(true, ...)` for a `to_usb` send before the cetk fetch, the ticket and nn::nim (`nus-system: target storage: usb query=<0/1> free=<n>`); with no USB storage it answers `sys-nodev` (`no USB storage is connected; choose System memory or connect a USB drive`); store text `nus_err_sys_nodev` in 8 languages. `nus_system_handoff()` logs both storages (`nus-system: target storage: mlc query=<0/1> free=<n>, usb query=<0/1> free=<n>`). `python3 tools/gen_web_assets.py` regenerated `src/web_assets.cpp` (dated Dec 25 while the store JS was newer; the earlier builds carried older store files); the build now embeds the current `eshop.js` and `i18n.js`. Masks and 15 s follow unchanged. Checked with `tools/nus_syntax/check.sh`, `node --check`, the decompressed asset check and the Docker build.
- **Run 20 result (2026-12-27, build `937615608a85a26e074598ec8cd29cc2`): same `105-3699` with the NAND target and the USB drive attached.** Mutant Mudds Super Challenge `00050000101ca800` v0, ticket present, target System memory (`config ... dev=1/1`). Note: `err: (none)`, `msg: added to the Download Management (existing ticket)`. Diag: `target storage: mlc query=1 free=144056320, usb query=1 free=123598725120` (USB drive present), four `map patch ... ok=1` at 14:41:45, four `map restore ... ok=1` at 14:41:53 after `RegisterTitlePackageTask -> 0000000000 code=0`, task `state=4 ... done=0`, follow `t=501ms st=4` then `t=3529ms st=7 e=e0573980/00000000 c=1053699 done=0`, no `follow: end` line. The target storage is not the cause of `105-3699`; the run 19 reading (USB target with no drive) is wrong. Owner decision: no more NAND tests, USB target only. Details: `docs/IOSU_NIM_NOTES.md`.
- **Run 21 build (2026-12-27, build `d3f92c3755b2754dcca0ddf1be57e2ce`, 7,253,279 bytes; not console-tested yet): task-object probe (install path).** `nim_task_probe()` in `src/nus/nus_system.cpp` runs in `nus_system_task_report()` after `nim_mlc_probe()`: through Mocha IOSU reads it reads `ctx = *(0xE230D030)`, the 64 task pointers at `ctx+0x28`, and for up to 4 tasks `task+0xa1` (device byte), `task+0x70` and `task+0x474` (pointer to the install path string NIM keeps there, set by `FUN_e2015a78` / `FUN_e201c540` from the register request and passed to MCP ES ioctl 0xF2): `nus-system: task probe <n>: slot=<i> task=<ptr> dev=<1/2> p70=<ptr> pathp=<ptr> path="<text>"` plus `nus-system: task probe: ctx=<ptr> tasks=<n> shown=<n>`. The `sys-nodev` message and its 8 store translations now say "no USB storage is connected; connect a USB drive" (no System memory hint); `python3 tools/gen_web_assets.py` regenerated `src/web_assets.cpp`. Checked with `tools/nus_syntax/check.sh`, `node --check` and the Docker build (`wiiueshop-build:nus`); `wiiu-eshop.wps` copied to the SD card, MD5 matched.
- **Note and diag on the SD card at the end of a job.** `src/nus/nus_job.cpp`:
  `save_note_diag(err, msg)` writes `wiiu/wiiu-eshop/wiiu-eshop-note.txt` (`tid:`, `ver:`, `time:`, `err:`,
  `msg:` lines; the `msg` line is the whole text the error dialog shows under its title; the
  `time:` line is `hh:mm:ss` so an old note is easy to spot) and copies the diag text to
  `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` with `diag_snapshot()` (`sd_write_small()`: one `FSWriteFile`; the
  session buffer is 0x2000 bytes, the note at most 512, the diag text at most 0x1800).
  `set_err()` logs every job failure as `nus-job: fail <err>: <msg>`, calls `save_note_diag()`
  when the SD session is open, and sets the error state after that, so the dialog never shows
  the result before the files are on the card. `job_system()` opens the SD session before the
  ticket fetch (so a failure at any handoff step writes the note); on success it logs
  `nus-system: job done: …`, saves the note (`err: (none)`) and the diag copy, then sets
  `NUS_DONE`. The diag text gets `nus-system: note written to wiiu/wiiu-eshop/wiiu-eshop-note.txt: yes|no`.
  `WIIUESHOP_NOTE_SD_REL` / `WIIUESHOP_DIAG_SD_REL` in `src/sdfs.h` name both files; the Wii U Menu
  writes the same diag file from `save_eshop_files()`. Reason: the note was only in the dialog
  and in the memory log that the Wii U Menu writes when it gets the screen back; runs 3, 4 and
  6 ended before that and had no new diag file. Run 7 froze with an earlier form of this code
  (see above). A failure before the job opens the SD card (a direct download failing on the
  title.tmd) leaves the note of an older run; its `time:` line shows that. After the next run
  the SD card alone shows the result: `wiiu/wiiu-eshop/wiiu-eshop-note.txt` first (time, err and msg),
  `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` for all `nus-system:` lines.
- **Pretendo account test (2026-12-25, console owner) and Inkay icon host repair.** Turning Inkay
  off on a Pretendo account did not work: the console asks for the PNID password again, then asks
  for an NNID, so the store cannot be reached that way. The plugin now repairs Inkay's icon-host
  patch instead and Inkay stays on. `nim_icon_host_fix()` in `src/nus/nus_system.cpp` reads the
  four nim-boss strings Inkay patches (IOSU addresses `0xE22AB2D8`, `0xE22AB318`, `0xE22AB358`,
  `0xE22AB398` on 5.5.5, from Inkay `src/iosu_url_patches.h`) with `Mocha_IOSUKernelRead32`.
  Where the text is the dead Pretendo host (`idbe-wup.cdn.pretendo.cc` / `idbe-ctr.cdn.pretendo.cc`),
  it writes Nintendo's host back (`idbe-wup.cdn.nintendo.net` / `idbe-ctr.cdn.nintendo.net`),
  checks it, and leaves any other text alone. Inkay stays on, so the Pretendo account and the store
  work as before; the changed hosts last until the next boot. Diagnostic line:
  `nus-system: icon host: N repaired, N already Nintendo, N unknown` (console run 2: `4 repaired,
  0 already Nintendo, 0 unknown`). If Mocha is unavailable in the eShop process, the handoff fails earlier with `sys-slc`;
  if the four texts are not found, `sys-icon` (105-1017) stays the result, as before, and its
  `msg` carries the repair counts so the store dialog shows them.
- **Other Inkay patches during the task.** Console runs 2 and 3 narrowed that down: after the
  icon repair the answer was `105-0229`, and repairing the eight `*.wup.shop` hosts (ECS, NUS,
  tagaya, pushmo/pushmore) did not change it; the five `*.c.shop` SOAP hosts are the remaining
  dead shop hosts Inkay writes. `pls.wup.shop.pretendo.cc` is dead too, but Nintendo's
  `pls.wup.shop.nintendo.net` has no DNS record either and it is not one of the SOAP services.
  `account.pretendo.cc` stays Pretendo (the PNID sign-in needs it) and PR #500's flow does not
  use it. PR #500 tested with Inkay off, so the repaired-host path is new on this console. If
  another `105-xxxx` appears after `shop host: N repaired, N already Nintendo, N unknown`, its
  code names the next thing to check.

---

## 6. What to do next (plan after run 12, 2026-12-26)

**The blocker is inside IOSU NIM, not Download Management.** The facts from run 12 and the static
checks of 2026-12-26:

- The plugin makes the PR #500 calls correctly from the eShop applet: it plants the ticket,
  repairs the 4 icon and 13 shop host slots, and `nn::nim::Initialize` returns 0.
  `RegisterTitlePackageTask` returns `105-0229` = `EC_CONNECT`, NIM's e-commerce connect (§5 run
  12).
- `nn_nim.rpl` is only a client. It imports only `coreinit`, `nn_acp` and `nn_spm`; its task and EC
  exports (`RegisterTitlePackageTask`, `GetECommerceCredential`, `GetAccountId`, `SendIVS`, ...) are
  IPC wrappers for `/dev/nim` (proven: `wiiudumps/phase1/nn_nim.elf`, REA on 2026-12-26). The EC
  state and the `105-0229` answer live in IOS-NIM-BOSS (IOSU, ARM).
- Download Management (`scope.rpx`) has no registration code (see `DM_SCOPE_NOTES.md`). It can show
  or remove tasks, but it cannot make NIM accept one.

So more Download Management reverse engineering does not remove `105-0229`. The next target is
**IOS-NIM-BOSS**, in the console's IOSU image `fw.img`.

**Update (2026-12-26, NIM image work, after run 13):** `fw.img` is decrypted and IOS-NIM-BOSS is
mapped with corrected addresses (true VA = old VA - 0x604); see `docs/IOSU_NIM_NOTES.md`.
Outer handler `FUN_e2009074` (command 7) sub-command 9 (`FUN_e2008eac` -> `FUN_e20155d8`) matches
the register handler layout (presumed; how the outer framework derives `param_2` is still open);
sub-command 2 (`FUN_e2048e18` -> `e202d0bc` -> `e204726c` -> `e21d68e0`) leads to
`FUN_e204fa20(-4069)` = `0xC0507280` when the EC connected flag is 0. The only `0xC0507280` in
the image is the literal at `0xE204FC6C` used by `FUN_e204fa20` for input -4069. The run 13
probe build (`6fc1bd0b9b319ff13fd0da2281c6ee63`, diag read 2026-12-26) logged `ctx`, the
`ctx+0x24` / `ctx+0x144` objects and the NnNup vtable; the mapped methods do not reach FA20 in
the direct register path. Step 4 is done. Run 14 (step 5) writes 0 over `0xE204FC6C` with Mocha
before `api.reg`, so `FUN_e204fa20(-4069)` returns 0 (EC success result). The patch is global
until reboot: every NIM EC operation that returns -4069 then reports success, which may mask a
real EC failure in later download or install steps. Run 14 (console, 2026-12-27) showed the EC
patch works: the answer changed to `105-3543` (`BOSS_TASK_INVALID_TASKRECORD_VALUE`). Run 15
(console, 2026-12-27) showed the BOSS patch works too: both patches logged `ok=1`, the diag
file was kept, and the answer changed to `105-3699` (`MCP_ES_ERROR_EXT_NO_EXISTS`, raw
`0xE0573980`). Run 16 writes 0 over the single source of that value, the result pool word at
`0xE2053018` (case `-102` of mapper `FUN_e2052AA4`). Run 16 (console, 2026-12-27) showed the
MCP ES patch works too: all three patches logged `ok=1`, the diag file was kept, and the answer
changed to `105-3012` (raw `0xE055E200`). Run 17 writes 0 over the mapper literal `0xE204FF04`
(`FUN_e204fc88(0xFFFCFFE9)` -> 0), the value the register path `FUN_e2013158` -> `FUN_e2013138`
-> `FUN_e2040940` -> `FUN_e21faea4` produced. Run 17 (console, 2026-12-27) showed that the
register call succeeds with that mask: the note says `err: (none)` and the title showed in the
Download Management, but nothing was downloaded or installed, and a remove attempt blocked in
nn::nim. Run 18 keeps the masks and adds task-state diagnostics (state byte, error code, sizes
right after the register; step marks in the remove path; `wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt` keeps the
job diag). Run 18 (console, 2026-12-27) showed the state 4 (Installing) in the same second the
register call returned, and the Download Management showed the title as Installed (state 5)
within seconds while nothing was downloaded: NIM's worker thread ran the task steps while the
four global masks were still in place. Run 19 puts the original result words back right after
the register call (`iosu_restore_word()`), probes NIM's title folder on the internal memory
(`/usr/save/system/nim/title`, the path of the register step that answered 105-3012:
FSA_STATUS_NOT_FOUND) and follows the task state for up to 15 s. Run 19 (console, 2026-12-27)
showed the MLC title folder exists and the worker, with the masks restored, failed its install
step with `105-3699` (`MCP_ES_ERROR_EXT_NO_EXISTS`) at 4.5 s (run 19 read this as a USB target
with no USB drive attached; run 20 disproved that, see below). Run 20 asks the filesystem about
the target storage first and refuses a
USB send without USB storage (`sys-nodev`). Run 20 (console, 2026-12-27) showed the same
`105-3699` with the NAND target and with the USB drive attached (`usb query=1 free=123598725120`):
the target storage is not the cause. Run 21 adds `nim_task_probe()` (the install path and the
device NIM hands to MCP ES in the install step). No more NAND tests: USB target only.

### The plan (ranked)

| # | Method | Answer it gives | Effort | Start |
|---|---|---|---|---|
| A | Read IOS-NIM-BOSS from `fw.img` (IOSU) | The `EC_CONNECT` branch and what it checks | Low–medium | **Now** |
| B | Log NIM's network during Send (DNS or proxy) | Is the EC connect a network call? Which host? | Low | Optional (after A) |
| C | Bypass or satisfy the check | Working registration | Medium–high | After A |
| D | Standalone handoff test (PNID/NNID, Inkay on/off) | Account cause or another Inkay patch? | Medium | Only if A/B do not settle it |
| E | Background installer + DM-style list (route I + G) | Background downloads without NIM tasks | High | Fallback |

### A. Read IOS-NIM-BOSS (start now)

1. Copy `fw.img` from the console to the Mac, read-only: with FTPiiU, download
   `storage_slc/sys/title/00050010/1000400a/code/fw.img` (about 14.7 MB; the same folder as
   `nn_nim.rpl`). Save it as `wiiudumps/fw.img`. No NAND dump is needed for this file. If FTPiiU
   cannot read SLC, use Cafe-Xplorer on the console (Phase 0 checklist §3 step 8).
2. Dump OTP with `nanddumper`. It is already on the SD card (`sd:/wiiu/payloads/nanddumper`). Hold
   **B** while the console boots (or while launching the Health and Safety app that starts Aroma) to
   open the payload menu, select `nanddumper` and press A. In nanddumper, set **OTP: yes** and the
   other dumps (SLC, SLCCMPT, MLC, SEEPROM) to **no**, then press A. Copy `otp.bin` from the SD root
   to `wiiudumps/otp.bin`.
   **`otp.bin` holds the console's private keys.** `wiiudumps/` is in `.gitignore`; never commit,
   upload or post `otp.bin` or the decrypted `fw.img`.
3. On the Mac: decrypt the boot image. The header is 0x200 bytes; Boot1 decrypts the IOP image with
   AES-128-CBC and the Starbuck boot image key in `otp.bin` at offset 0x090. The IV is not stated as
   zero in the Boot1 notes (community tools use zero); confirm it and check for the ELF magic. The
   decrypted body is the IOSU ELF image with the ARM processes, NIM included.
4. Find the handler for the `nn::nim::RegisterTitlePackageTask` request and the code path that
   produces 105-0229. Name the condition it tests: an account/IVS state, a URL, a flag or a failed
   call. Write `docs/IOSU_NIM_NOTES.md` with the addresses (EUR 5.5.5E), the call chain and the
   branch.

### B. Optional network check

For one handoff, set the console's proxy (or DNS) to the Mac and log what NIM resolves and connects
to. A connection to a host outside the 13 repaired shop slots names another URL to fix. A
connection that opens but fails TLS names a host to check in A. No connection at all means the EC
check fails before network I/O, which points at A. A small logger is not written yet; do A first
and use B only when the code leaves a network question open.

### C. Fix after A: bypass or satisfy the check

- **Bypass (likely):** patch the branch or call that produces `105-0229` in NIM's IOSU memory. Use
  `Mocha_IOSUKernelWrite32`, which the plugin already uses for the URL slots (Inkay patches IOSU
  code the same way). A memory patch lasts until reboot. Keep it small and test that normal NIM
  work (updates, eShop) still works. After a good registration, the next steps are the download and
  the install. Watch the known PR #500 errors: `105-0955` (wrong version), `105-3683` (no ticket at
  install), `105-1017` (icon host came back), `105-0583` (the task is already in the list). The
  plugin already repairs the icon hosts and plants a ticket.
- **Satisfy (if cheap):** if A shows that NIM only needs a URL, an EC/IVS setup call, a country or
  an account value, provide that instead of a code patch. Do not blind-call NIM EC exports: the
  extra `UnregisterECommerceAccount`/`GetAccountId` calls in run 7 froze the eShop.
- **Other registration exports** (`RegisterTitlePackageTaskWithTitleTag`,
  `RegisterTitlePackageTaskAsSpecificTaskVersion`): test only after A shows whether they share the
  EC path. A blind call can freeze the console.

### D. Control tests (only if A and B do not explain EC_CONNECT)

The working PR #500 setup has an NNID user and Inkay off; this console has a PNID and Inkay on. A
small standalone handoff app (outside the eShop applet) can run the same `nn_nim` call and write a
log for each combination. It must carry the same 4 icon + 13 shop host repairs as the plugin, or
else log the error code: with Inkay on and no repair, the call fails at the icon (`105-1017`) before
it reaches EC. Count only `105-0229` as the EC result.

| Active user | Inkay | Result tells |
|---|---|---|
| NNID | off | Known working baseline (PR #500). |
| NNID | on | `105-0229`: the PNID is the likely cause. No `105-0229` (with hosts repaired): an Inkay patch breaks NIM. |
| PNID | off | `105-0229`: the PNID is the likely cause. Other result: Inkay on is the likely cause. |

This needs an NNID-linked user. Do not remove the PNID user; use two profiles. This is a larger
build; do it only if A does not give a patch target.

### E. Fallback: route I and a DM-style list

If the NIM EC check cannot be bypassed safely, run the NUS installer in the Wii U Menu process
(route I, [Background install](BACKGROUND_INSTALL_PLAN.md)) and show its queue through a small UI or
a WUPS hook into Download Management (route G). That gives downloads that continue after the eShop
closes, but no NIM task and no standby. Treat it as the fallback, not the goal.

### What to do now

1. Copy `fw.img` to `wiiudumps/fw.img` (FTPiiU, read-only).
2. Dump **OTP only** with nanddumper (hold **B** at boot to open the payload menu; set OTP: yes and
   the other dumps: no), then copy `otp.bin` to `wiiudumps/otp.bin`. Keep it private.
3. Say "done". No plugin build or console test is needed for this step.

## 7. What to redo

- **Research:** after run 12, dump `fw.img` (IOSU) and map IOS-NIM-BOSS for the `105-0229` EC
  check (§6 A); optionally log NIM's network (§6 B). `scope.rpx`, `nn_nim.rpl` and the eShop RPX
  are already mapped (`DM_SCOPE_NOTES.md`, §5 run 12); the config bytes `0x10–0x14` and `0x17` stay
  open for a real eShop registration capture.
- **Design:** route F (NIM task registration) is still the goal; the next design choice is how to
  handle the `105-0229` EC check (§6 C), or to fall back to G/I if it cannot be bypassed. Do not add
  another blind ticket/list write: PR #500 shows the ticket is the only file DM needs, and the
  store already plants it (§5).
- **Code:** the 1.5.7–1.5.16 DM code is removed. Reuse only:
  - the NUS backend (`src/nus/*`) for downloads and installs;
  - the eShop bridge logging idea, as a **diagnostic** plugin, not a feature.
- **Docs:** this file is the plan. Add `docs/DM_SCOPE_NOTES.md` from Phase 1. Keep test results
  current.

---

## 8. Open questions

1. Do Grove's two buttons work from **Pretendo's own page** on this console (Phase 0.1)? Take the
   ticket result only; `105-1017` is expected at the task step while Inkay is on.
2. What does `wiiuEC.registerTitleDownloadTask` call inside the eShop applet? **Answered (run 12 RE):**
   handler `0x20dc1b4`: `MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy` +
   `RegisterTitlePackageTask`, the same `nn_nim` call the plugin makes (§5).
3. Where does NIM keep the task list on disk? The live list is in NIM. Cemu's `usr/save/system/nim`
   is a hint, not proof. (Phase 3.)
4. Can a WUPS plugin loaded into DM (or the eShop) call `nn_nim`? **Answered (run 12):** yes, this
   plugin does it from the eShop applet process (`OSDynLoad_Acquire("nn_nim.rpl")`, §5).
5. Is `title.list` needed? PR #500 did not touch it and tasks installed, so probably not when the
   ticket is in the bucket.
6. Does DM show a task for a title with a **fake** ticket if the ticket is in the bucket before the
   task? Probably: PR #500 installed never-bought titles with its planted ticket and no sigpatches,
   but it does not say which tests used the fake branch.
7. Can `MCP_InstallTicket` (0x86) run on retail with Mocha? (Debug-only; no public code.) Untouched.
8. Which bytes are `0x10–0x14` and `0x17` in the task config? (Phase 2 diff with a real eShop
   registration.)
9. Why did the old eShop path return `105-7307` (`0x10221B`) after a ticket write? **Partly answered:**
   the bridge makes the same `nn_nim` call with the applet's account; most likely the same eShop
   account/EC failure as `105-0229` (not proven).
10. How can a Pretendo console with Inkay on pass the icon fetch? **Mostly answered (runs 2–12):**
    the plugin writes Nintendo's host back into the 4 icon URL slots in IOSU memory, and NIM moves
    past the icon step to `105-0229`. The icon is not the current blocker.
11. Can the Wii U Menu process open the ticket bucket and import `nn_nim`? (Phase 2 item 6.)
12. What does NIM's `105-0229` (`EC_CONNECT`) test inside IOS-NIM-BOSS? Needs `fw.img` (§6 A).
13. Does NIM's EC connect make a network call, and to which host? Needs a network log (§6 B).
14. Does an NNID user with Inkay on, or a PNID user with Inkay off, pass task registration? Needs a
    standalone handoff test (§6 D).
15. Do `RegisterTitlePackageTaskWithTitleTag` or `RegisterTitlePackageTaskAsSpecificTaskVersion`
    share the EC connect path? Test only after the code is read (§6 C).

---

## 9. Sources

- WiiUBrew: [Title database](https://wiiubrew.org/wiki/Title_database), [/dev/mcp](https://wiiubrew.org/wiki//dev/mcp), [IOS-NIM-BOSS](http://www.wiiubrew.org/wiki/IOS-NIM-BOSS), [Ticket](https://wiiubrew.org/wiki/Ticket), [Title metadata](https://wiiubrew.org/wiki/Title_metadata)
- wut: [MCP API](https://wut.devkitpro.org/group__coreinit__mcp.html), [nn_nim.def](https://raw.githubusercontent.com/devkitPro/wut/master/cafe/nn_nim.def), [nn_ndm.def](https://raw.githubusercontent.com/devkitPro/wut/master/cafe/nn_ndm.def)
- Cemu: [nn_nim.cpp](https://github.com/cemu-project/Cemu/blob/main/src/Cafe/OS/libs/nn_nim/nn_nim.cpp), [iosu_nim.cpp](https://github.com/cemu-project/Cemu/blob/main/src/Cafe/IOSU/legacy/iosu_nim.cpp), [iosu_nim.h](https://github.com/cemu-project/Cemu/blob/main/src/Cafe/IOSU/legacy/iosu_nim.h), [nn_ndm.cpp](https://github.com/cemu-project/Cemu/blob/main/src/Cafe/OS/libs/nn_ndm/nn_ndm.cpp), [Download Management wiki](https://wiki.cemu.info/wiki/Download_Management), [System RPL Files](https://wiki.cemu.info/wiki/System_RPL_Files)
- NUSspli: [PR #500 — Wii U Download Management implementation](https://github.com/V10lator/NUSspli/pull/500), [nim.c](https://github.com/malik05051/NUSspli/blob/upstream-system-download/src/nim.c), [nim.h](https://github.com/malik05051/NUSspli/blob/upstream-system-download/include/nim.h), [issue #177](https://github.com/V10lator/NUSspli/issues/177), [ticket.c](https://github.com/V10lator/NUSspli/blob/master/src/ticket.c), [installer.c](https://github.com/V10lator/NUSspli/blob/master/src/installer.c)
- Pretendo: [Grove](https://github.com/PretendoNetwork/Grove), [grove.js](https://raw.githubusercontent.com/PretendoNetwork/Grove/master/public/js/grove.js), [Wood-API](https://github.com/PretendoNetwork/Wood-API), [SOAP](https://github.com/PretendoNetwork/SOAP), [SOAP docs](https://nintendo-wiki.pretendo.network/docs/soap), [Inkay iosu_url_patches.h](https://github.com/PretendoNetwork/Inkay/blob/main/src/iosu_url_patches.h), [Inkay issue #90](https://github.com/PretendoNetwork/Inkay/issues/90), [wiiu-ec-types](https://www.npmjs.com/package/@pretendonetwork/wiiu-ec-types), [forum: eShop](https://forum.pretendo.network/t/why-cant-pretendo-make-a-eshop/25036)
- RE tools: [Maschell/GhidraRPXLoader](https://github.com/Maschell/GhidraRPXLoader), [CXXAnalyzer](https://github.com/Luminyx1/CXXAnalyzer), [rpxrecomp](https://github.com/sunryze-git/rpxrecomp), [rpxrecomp system notes](https://github.com/sunryze-git/rpxrecomp/blob/main/docs/system.md), [wiiurpxtool](https://github.com/0CBH0/wiiurpxtool), [Dumpling](https://github.com/dumpling-app/dumpling), [fneu keys.txt](https://fneu.fr/pnp/wiiu/keys.txt)
- WUPS/WUMS: [function_patching.h](https://raw.githubusercontent.com/wiiu-env/WiiUPluginSystem/main/include/wups/function_patching.h), [fpatching_defines.h](https://raw.githubusercontent.com/wiiu-env/libfunctionpatcher/main/include/function_patcher/fpatching_defines.h), [WiiUPluginSystem](https://github.com/wiiu-env/WiiUPluginSystem), [function replacing docs](https://wiiu-env.github.io/WiiUPluginSystem/dev_function_replacing.html), [using system functions](https://wiiu-env.github.io/WiiUPluginSystem/dev_using_system_functions.html), [homebrew_on_menu_plugin](https://github.com/wiiu-env/homebrew_on_menu_plugin)
- Related: [Wii U Hacks Guide: Making a NAND Backup](https://wiiu.hacks.guide/aroma/nand-backup.html), [wiiubrew Error Codes](https://wiiubrew.org/wiki/Error_Codes), [wiiubrew Boot image](https://wiiubrew.org/wiki/Boot_image)
- Others: [WUP Installer GX2](https://github.com/Fangal-Airbag/wup-installer-gx2), [WiiUDownloader](https://github.com/Xpl0itU/WiiUDownloader), [Cemu MCP](https://github.com/cemu-project/Cemu/blob/main/src/Cafe/OS/libs/coreinit/coreinit_MCP.cpp), [GBAtemp custom eShop thread](https://gbatemp.net/threads/wip-fully-functioning-custom-eshop.553862)

---

## 10. Route forward (2026-12-27, run 22): the handoff is back, the EC connect is forced

- The "give up" change of the previous turn was reverted: the title page has **Send to Download
  Management** again, `/nus/system` without `remove=1` runs the handoff (`job_system()` ->
  `nus_system_handoff()`), the IOSU host repair (`nus_system_early_host_fix()`) is back in
  `src/main.cpp`, and `nus_system_task_report()` follows the task again.
- New route instead of the four result masks: the EC library reverse engineering (EC object at
  `*(u32*)0xE23086A4`, connected flag +0x3ea, command error -4069 -> 105-0229, `nup.Connect`
  forcing the flag when the service URLs +0x97c/+0x988/+0x98c are set) shows the gate is the
  "connected" flag of NIM's EC object. Run 22 sets that flag through Mocha before
  `RegisterTitlePackageTask` (and clears +0x3eb), with no masks; the register call and the NIM
  worker then run with the real results and the forced EC state.
- Diagnostics: `ec_probe()` before and after the register call logs the EC object's error,
  flags, state character, account ID, tokens and service URL strings to the diag text/SD card;
  the task report/follow stay.
- Build `ea34ddd141484e2a4389a98f850a713c` (7,249,946 bytes): the restore + the EC force. Checked
  with `tools/nus_syntax/check.sh`, `node --check`, the inflated asset check and the Docker build
  (`wiiueshop-build:nus`); `wiiu-eshop.wps` copied to the SD card, MD5 matched. **Not yet run on the
  console.**
- Run 22 console result: `ec force` wrote connected 0->1, `RegisterTitlePackageTask` still
  returned 0xC0507280 (105-0229) after 5 s, `ec after` showed connected=1, tokens=0, URLs=0.
- Run 23 (same DM route, no masks): `ec_fill_urls()` writes the eight EC service URL pointers
  (+0x970 ECS, +0x974 IAS, +0x978 CAS, +0x97c NUS, +0x980/+0x984/+0x988/+0x98c content
  prefixes) with the default URL strings of the NIM image when they are 0; the other -4069
  return sites of the EC library check these URL fields. `ec_probe("after")` logs one compact
  line with the 8 URL pointers. Checked with `tools/nus_syntax/check.sh`, the Docker build
  (`wiiueshop-build:nus`), build `43ac2fe9b66794b22a3590d9b4fb0e99` (7,250,426 bytes);
  `wiiu-eshop.wps` copied to the SD card, MD5 matched. **Not yet run on the console.**
- Run 23 console result (`wiiu/wiiu-eshop/wiiu-eshop-diag.txt`, 3832 bytes): `ec before` all eight URLs
  0; `ec url0..7 ... ok=1` (all eight writes); `RegisterTitlePackageTask -> 0xc0507280
  code=1050229` 5 s later; `ec after` still `connected=1 ... tok=0`, `ec after urls
  e2282db4,e22b3f70,e22b3fbc,e22830e0,e22b404c,e22b404c,e22b404c,e22b404c`. So the URL zero
  checks were not the block either; the EC command that the register call runs still fails
  with -4069.
- Run 24 (same DM route, no masks): `ec_point_urls_to_pc()` writes plain-HTTP URL strings
  (`http://192.168.0.158:18080/...` ECS, IAS, CAS, NUS, CCS) into the EC object's own URL
  buffers (+0x990, +0xa90, +0xb90, +0xc90, +0xe90, +0x1090; the buffers the image helper
  `optionalAdjustUrlsForTest` fills) and points the eight URL fields (+0x970..+0x98c) at them.
  A small Python server in `tools/fake_ecs_server.py` (start with
  `python3 tools/fake_ecs_server.py` before the console run; port 18080 because Docker holds
  8080) logs every request to `/tmp/fake_ecs.log` and answers 200 with an empty SOAP envelope.
  This shows which EC command the register path really runs and what it sends; the request
  body and SOAPAction name the operation, and the next step answers it with a real SOAP
  response (fake ECS). `ec_probe` now also logs +0x3f0/+0x3f4 and +0x4b8/+0x4bc/+0x4c0
  (`f0=`, `b8=`), and the diag has an `ec pc host ...` line. Checked with
  `tools/nus_syntax/check.sh`, the Docker build (`wiiueshop-build:nus`), build
  `fcd39fb0ecec3cac6e03787800aa4d12` (7,251,357 bytes); server tested from the Mac (`curl`
  POST -> 200 and logged). **Not yet run on the console.**
- Run 24 console result: no request reached the PC server (`/tmp/fake_ecs.log` only has the
  curl test and a Chrome visit); `ec pc buf0..5 ... ok=1`, `ec pc ptrs ... ok=1`, `ec pc host
  http://192.168.0.158:18080`; `RegisterTitlePackageTask -> 0xc0507280 code=1050229` after 7 s;
  `ec before/after` show `f0=00050010/10040300 b8=e23d53d8/e23d53e8/00000000`, tok=0, state=?.
  So the failing EC command does no HTTP and stops at a local guard returning -4069.
- Run 25 (same DM route, no masks): `ec_label_4069()` writes a different known EC error code
  into each of the 21 literal-pool words that hold -4069 (`0xFFFFF01B`, one per return site),
  so the call still fails but the raw register result word names the site that fired (the
  mapper FUN_e204fa20 was emulated to pick 21 codes with distinct known results; table in
  `docs/IOSU_NIM_NOTES.md` "Run 25 build"). Checked with `tools/nus_syntax/check.sh`, the
  Docker build (`wiiueshop-build:nus`), build `13532c221259de072ddf7358c9c56b11` (7,251,710 bytes);
  `wiiu-eshop.wps` copied to the SD card, MD5 matched. Console result:
- Run 25 console result: `ec label: 21 patched, 0 kept, 0 failed of 21 -4069 sites`, then
  `RegisterTitlePackageTask -> 0xc0507000 code=1050224` after 6 s (105-0224); no request
  reached the PC server. 0xC0507000 is the mapped result of -4004: either the site 0 label
  (guard `[ec+0x984] == 0` in FUN_e21d0444) or a natural -4004 from other EC code (real EC
  error code, 30 other pool words in the NIM text).
- Run 26 (same DM route, no masks): (a) the 30 other pool words that hold -4004 are moved to
  -4077 (0xE052DA00) so a natural -4004 no longer looks like site 0; (b) static RE showed the
  nup EC wrappers take the EC object from `*(nupObj + 0x58)` = `*(0xE23085D0)` (nupObj =
  0xE2308578), not from `*(0xE23086A4)` (another slot in the same block, nupObj + 0x12C)
  which runs 22-25 filled; so probe, connected force and the PC URLs now go to both objects
  when they differ and the nup one passes the `ec_sane()` gate (`ec ... nup:`, `ec force
  nup`, `ec pcn` diag lines). Checked with `tools/nus_syntax/check.sh`, the Docker
  build (`wiiueshop-build:nus`), build `f83a11721183ef528c0f16e568c344d3` (7,253,390 bytes);
  `wiiu-eshop.wps` copied to the SD card, MD5 matched. **Console result and the analysis that
  follows: section 11 below.**

## 11. Run 26 result and deep analysis (2026-12-27): the nup EC path works and reaches the
   content server. Plan, no new build yet

### Run 26 console result (SD diag 5379 bytes; `/tmp/fake_ecs.log`)

- `ec before nup: [e23085d0]=e23d5fc0 read=1 usable=e23d5fc0 sane=1 same=0`: the nup EC object
  is **different** from `*(0xE23086A4)=e23d4d60` that runs 22-25 filled. Nup object before:
  `err=fffff01b connected=0 standby=1 state=? acct=000000054419f45e tok=e23d66c8e23d68c9
  b8=e23d6638/e23d6648/e23d6658 f0=00050010/10040300`, URLs all 0. After: `err=0 connected=1`,
  URLs e23d6950..e23d7050 (both objects keep their fills).
- `ec label: 21 patched`, `ec label 4004: 30 patched`; `RegisterTitlePackageTask ->
  0xe0573880 code=1053697` after 10 s.
- PC server log: `GET /ccs/download/00050000101CA800/tmd.0?deviceId=22617388126&accountId=85768119`
  from 192.168.0.155, `User-Agent: WiiU/PBOS-4.0/5.5.5E`, `Accept: */*`, no body. The server
  answered 200 with the empty SOAP envelope (not a TMD). No other request.

### What the result means (static analysis of the Wii U files, this turn)

- `0xE0573880` = 105-3697 = **MCP_ES_ERROR_EXT_FAIL**. Name table in IOS-ACP/NIM rodata
  (name string `MCP_ES_ERROR_EXT_FAIL` at 0xE22BF82C; table header value 0x73980 at
  0xE221B7D8 = 105-3699 = EXT_NO_EXISTS, the 4 EXT names follow it; WiiUBrew Error Codes
  lists 105-3696..3699 as INIT, EXT_FAIL, EXT_EXISTS, EXT_NO_EXISTS; same table as 105-3699
  from the masked runs). Raw word comes from the MCP ES code switch `FUN_e2052AA4` (case
  0x63, table 0xE2052AB4, entry 0xE2052C40, thunk 0xE2052F00, pool 0xE2053020, the only copy
  of 0xE0573880 in the image); the normalizer `FUN_e20573EC` calls it (re-checked: BL at
  0xE2057478 and 0xE20574B0; 40 BL callers of the normalizer): a raw **MCP ES error -100**
  was returned by an ES RPC and only converted by NIM. So the failure is an MCP ES error,
  not a NIM guard.
- **Hypothesis (not proven):** the trigger of -100 is the reply to the `tmd.0` request (200 +
  empty SOAP envelope = not a TMD; before the nup fill the same ES step gave -102 EXT_NO_EXISTS).
  The exact ES RPC that returned -100 is **not identified yet** (static RE: the register
  handler has no direct ES call; the worker/task path is where it is expected - this part is
  an inference and was not re-derived in the double-check). Open question if 105-3697 comes
  back with a real TMD: which MCP ES RPC returned -100.
- Nup slot +0x24 (stub e2000b64 -> level-B e202c8a0 -> wrapper e203dce0 -> EC FUN_e21d0444 ->
  FUN_e21e5d68) is a **URL builder only** (no network): it formats
  `%s/%016llX/tmd.%u` from `[ec+0x984]`, appends `?deviceId=%llu` from `[ec+0x6c8]/[ec+0x6cc]`
  (22617388126 = 0x54419F45E) when that is not 0, and `&accountId=%s` from the string pointer
  `[ec+0x3ec]` ("85768119") when that is not 0; total > 0xff gives -4018. The HTTP GET is done
  by the NIM caller through its libcurl layer (UA `WiiU/PBOS-4.0/5.5.5E`). The request in the
  log matches the format strings and the diag fields (acct=0x54419F45E); re-checked in
  FUN_e21e5d68: `ldr r4,[sl,#0x6c8]`, `ldr r5,[sl,#0x6cc]` at e21e5dd0/e21e5dd4 (if either is
  not 0 -> "?deviceId=%llu" at e21e5e1c), `ldr ip,[sl,#0x3ec]` at e21e5de4 (if not 0 ->
  "%caccountId=%s", `%c` = '&' from e21e5e60 after a deviceId or '?' from e21e5ddc when it
  is 0), length > 0xff -> out[0xff]=0 and -4018 (pool
  fffff04e at e21e5e50, `strb r3,[r7,#0xff]`). This proves the nup EC object e23d5fc0 is the
  one the register path uses.
- Related builders: slot +0x28 = content path `%s/%016llX/%08X` from `[ec+0x980]`; slot +0x2c =
  `.../%08X.h3` from `[ec+0x980]`; separate +0x988/+0x98c variants (one dead per static RE).
  Our PC fill sets all 8 pointers +0x970..+0x98c: +0x980, +0x984, +0x988 and +0x98c all point
  at the same PC string `http://192.168.0.158:18080/ccs/download`, so every content/TMD prefix
  variant the flow may use goes to the PC.
- Register handler (cmd 7 sub-command 9, FUN_e2008eac -> FUN_e20155d8) gates before the task
  work: task count > 0x3f (0xA050E100), config check e20123e4 (0xC0512380), config parse
  e2018eec/e2019c3c, ctx slot e201c214, e2028520, task alloc 0x478, init e201deec, enqueue
  e200f0e8, list add e2012850, FS title dir check e2013158 (/vol/storage_mlc01/usr/save/system/nim/title).
  (List from static RE, not re-derived in the double-check.) The run 26 diag shows no error
  before the MCP ES result.

### Real data the PC server can serve (tested from the Mac, plain HTTP only)

- Nintendo NUS answers on **http://ccs.cdn.wup.shop.nintendo.net** (port 80). HTTPS from this
  Mac fails TLS (`no alternative certificate subject name matches`).
- `GET /ccs/download/00050000101CA800/tmd` and `/tmd.0` -> 200, **5140 bytes**, identical,
  sha256 `1ea7b0fb447e22e579cc899fad8bc1139c3dfbf75b9890ab9af994516803f54f` (saved
  `/tmp/nus_tmd.bin`, `/tmp/nus_tmd.0.bin`; the live download gives the same sha256). Title
  "Mutant Mudds Super Challenge" (.cache/nus-info/titles/00050000101ca800-gb.json). TMD
  fields (offsets from `src/nus/nus_types.h`): title id 0x18C = 00050000101ca800, type 0x194
  = 0x00000100, group 0x198, title_version 0x1DC = 0, num_contents 0x1DE = 11, content
  table at 0xB04 (11 x 0x30), 0xB04 + 0x210 + 0x700 certs = 5140; the 11 sizes equal the NUS
  sizes below and sum to 50,167,808. `tmd.1` -> 404; `cetk` -> 404 (no public ticket for
  this title; the job builds the fake 696-byte ticket).
- Contents: NUS path is `/ccs/download/<tid>/<cid>` **without extension** (`<cid>.app` -> 401
  even on Nintendo's server; the same note is in `src/nus/nus_job.cpp`). All 11 cids of this
  title answer 200 from the Mac: `00000000` 32768, `00000001` 32768, `00000002` 32768,
  `00000003` 196608, `00000004` 11730944, `00000005` 1114112, `00000006` 1114112,
  `00000007` 18153472, `00000008` 2162688, `00000009` 524288, `0000000a` 15073280.
  `<cid>.h3` answers 200 (20 bytes) for the hashed contents (`00000003.h3`, `00000004.h3`),
  404 for unhashed (`00000000.h3`). The sizes add up to the TMD total.
- The fake server `tools/fake_ecs_server.py` currently answers every GET/POST with the 200
  empty SOAP envelope, so the `tmd.0` request got XML instead of the TMD.

### Plan (no new console build for the next test)

1. **Step A (PC only, no console build): real file server in `tools/fake_ecs_server.py`.**
   - Keep the TMD in the repo (`tools/fake_nus/00050000101CA800/tmd`, the 5140 bytes above,
     sha256 checked at start) and answer `GET /ccs/download/<tid>/tmd.0` and `/tmd` of that
     title with it (`Content-Type: application/octet-stream`, `Content-Length`, `Accept-Ranges: bytes`,
     real 206 for `Range`), other `tmd.N` -> 404.
   - Proxy `/ccs/download/<tid>/<cid>`, `/<cid>.h3` (with or without `.app` suffix), `cetk`
     (404) to `http://ccs.cdn.wup.shop.nintendo.net`, cache every file under
     `/tmp/fake_ecs_cache/` and **pre-download all 11 contents + h3 + tmd (50 MB) before the
     console test** so the test does not depend on NUS speed/availability.
   - Log one line per request: time, method, full path, Range, response code, bytes served,
     cache hit. Keep the existing header/body log for POST.
   - All other paths (SOAP POST `/ecs/...`, `/ias/...`, `/cas/...`, `/nus/...`) keep the empty
     SOAP envelope reply and the full log, so the next EC SOAP call is visible.
   - Test with curl on the Mac: tmd.0 bytes = saved TMD sha256; each cid size = TMD size; h3 20
     bytes; cetk 404; Range gives 206; a POST is logged.
2. **Step B (console, same run 26 build + new server): one run.** eShop -> Send to Download
   Management -> "done". Then read the diag and the full server log: the tmd.0 reply is now a
   real TMD. The log shows the next requests (contents, h3, SOAP) and `RegisterTitlePackageTask`
   shows the next result (or success, then the task report/follow lines).
3. **Step C (only for the gaps the Step B log shows) - one combined plugin build, not before:**
   - after every handoff (also when register fails) list the NIM tasks and log state/error, and
     unregister a leftover task of the same title before/after a failed register (retry otherwise
     gives 105-0583);
   - follow loop longer than 15 s and also covering the states after success;
   - log `QuerySchedulerStatus` / `nn_ndm_GetDaemonStatus` from the eShop to know the DM
     paused/busy state before DM is opened;
   - only the fills/checks the Step B log names.

### Areas where errors can still come, and the protection for each

| area | what can go wrong | watch for | protection / next action |
|---|---|---|---|
| PC reply for tmd.0 | not a TMD (today: SOAP XML) -> ES fails | 105-3697 EXT_FAIL, 105-3693 INCORRECT_TMD_VERSION, 105-3687 VERIFICATION | serve the saved real TMD (sha256 checked), log response bytes |
| TMD version | NIM asks tmd.0 now; a later ask tmd.N would 404 | log path | serve version 0 only, log version asks |
| URL length | e21e5d68 fails -4018 if URL > 0xff | 105-0229 after labels | PC prefix is 33 chars, URL ~90; keep host short |
| content URLs | path without extension; .h3 only for hashed | 105-0955 wrong/missing file | proxy both `<cid>` and `<cid>.h3`, plus `.app` suffix, log every path; pre-cache |
| NUS proxy | NUS slow/down/404 later; HTTPS broken on this Mac | proxy 5xx/404 | pre-download all 11 contents + h3 + tmd to cache before the test; plain HTTP port 80 only |
| ticket | fake 696-byte ticket in SLC bucket; NUS cetk 404. If ES verifies the signature | 105-3687 VERIFICATION, 3690 INCORRECT_SIG_TYPE, 3692 INCORRECT_TICKET_VERSION, 3688 DEVICE_ID_MISMATCH, 3689 ISSUER_NOT_FOUND, 3694 NO_RIGHT | decode the exact ES code with the table (IOSU_NIM_NOTES run 26); then: full ticket from nus_ticket_generate_cert (NUSspli style), or EC DownloadExpressETicket if the account owns it, or Aroma signature patches |
| ES install | EXT_FAIL 105-3697, EXT_EXISTS 105-3698, EXT_NO_EXISTS 105-3699 (meaning of "EXT" not proven; table above is verified) | result word | decode with the MCP ES table; if EXT_EXISTS -> unregister/remove old install, retry |
| staging space | NIM stages the downloaded contents (50 MB for this title) before ES install; location unknown, MLC free is only 137 MB | 105-3684 STORAGE, 105-3685 STORAGE_SIZE, FS errors 0xE055E2xx | read the requests/steps of Step B; keep target USB (123.6 GB free, dev=2); watch MLC free in diag |
| stale fake ticket | the 696-byte fake ticket was planted by an earlier run; job_system() does not rewrite an existing bucket ticket (`already_ticket`), so a different ticket would not reach the bucket | ticket bucket line in diag | if the ES code points at the ticket: delete/replace the bucket ticket in the job (next build), rebuild a full ticket (nus_ticket_generate_cert) or get the eticket via EC |
| leftover task | failed register may leave a task -> retry 105-0583 | task list | run 27 (section 12): lists the tasks before the register, unregisters a same-title task; lists again after a failed register |
| EC objects | primary e23d4d60 and nup e23d5fc0 both filled; do not touch +0x3ec accountId string and +0x6c8 deviceId; nup standby=1, state '?', tokens pointers | ERR -4034 -> 0xa0518180 (connect state machine), -4018 | keep filling both objects; watch for state/standby errors in the log |
| EC SOAP URLs | +0x970..+0x97c point at PC with empty SOAP reply; not called yet | POST /ecs /ias /cas /nus in server log | read the SOAP body in the log, then add the real reply |
| content prefix variant | if NIM fetches content via the +0x988/+0x98c builders instead of +0x980 | path in server log | all four prefixes are the PC ccs/download string today, so they also hit the PC; the log shows the exact path |
| DM after success | DM reads the task list once per launch; scheduler paused -> "Paused"; NDM busy | DM screen | close and reopen DM after register; resume from Wii U Menu; NIM downloads and installs itself (DM only shows rows) |
| icon / host slots | 105-1017 icon fetch | register/list | already passes (host slots repaired each run) |
| diagnostics | no task list when register fails; follow only 15 s | diag | run 27 (section 12, Step C): list on failure before Finalize; follow 45 s |

Main job now: Step A (server + cache + tests on the PC), then Step B with the run 26 build that
is already on the SD card. No console build until the Step B log names the next gate.
(Replaced by section 12: Step A and the Step C items are done in the run 27 build.)

## 12. Run 27 build (2026-12-27): Step A and the Step C items are in

The user asked to put these findings into a new build. Done and on the SD card:

- **PC server (Step A):** `tools/fake_ecs_server.py` serves the real TMD
  (`tools/fake_nus/00050000101CA800/tmd`, sha256 checked at start and with `--prefetch`) for
  `/ccs/download/00050000101CA800/tmd` and `/tmd.0`, with Range (206). `tmd.N` (N != 0) and
  `cetk` answer 404. `<cid>`, `<cid>.app` and `<cid>.h3` come from Nintendo NUS over plain HTTP
  and are cached in `/tmp/fake_ecs_cache/00050000101CA800/`; `--prefetch` loaded 11 contents +
  7 h3 files (50,167,948 bytes; sizes equal the TMD, hashed contents have 20-byte h3). Every
  request is logged with code, bytes and source (tmd / cache / nus / 404 / SOAP). The server
  was restarted from the repo script and is running on port 18080 with the cache filled.
- **Plugin (Step C, run 27):** (a) `nim_resolve(api, true, ...)` in the handoff, so the task
  list calls exist; (b) before the register call the tasks are listed (`pre: ...` lines) and a
  task with the same title ID is removed with UnregisterTitlePackageTask (guard against
  105-0583 from a leftover task); (c) after a failed register the list is logged (`after fail`)
  before Finalize; (d) the follow loop runs 45 s (90 steps) with up to 12 progress lines.
  The EC probe / force / PC URLs / label patches of run 26 are unchanged. No new mask.
- **Check:** `tools/nus_syntax/check.sh` ok, Docker build ok, `wiiu-eshop.wps` 7,254,021 bytes, MD5
  `157cef090f8e08b7558806e3b7ef8aef` (rebuild after the comment-only double-check edits;
  same code), copied to the SD card and matched. Server tested from the
  Mac with curl (all answers in the CHANGELOG entry). **Not yet run on the console.**
- **Next (Step B):** start the PC server, run the eShop, use "Send to Download Management" for
  Mutant Mudds Super Challenge (USB target). Then read `/tmp/fake_ecs.log` and
  `wiiu/wiiu-eshop/wiiu-eshop-diag.txt`: the log shows the TMD request and every content request NIM makes;
  the diag shows the register result, the task list and the 45 s follow lines (state, error
  code, done bytes).

## 13. Run 28 build (2026-12-28): every title from Nintendo NUS (PC server removed)

- **Run 27 console result: the Download Management works.** Mutant Mudds Super Challenge
  `00050000101CA800` was downloaded and installed by the Download Management through the PC
  server (`/tmp/fake_ecs.log`: 09:28:44 tmd.0, 09:28:58..09:29:15 all 11 contents + hashed
  `.h3` files, all from the cache; user confirmed the title installed).
- **Other titles failed with 105-0955.** Mario Party 10 `0005000010162E00` v16 and
  Super Mario 3D World `0005000010145D00` v0: the diag shows `RegisterTitlePackageTask ->
  0xa051dd80 code=1050955` (`sys-gone`), and the server log shows why: `GET
  /ccs/download/0005000010162E00/tmd.16?... -> 404 (other title)` and
  `.../0005000010145D00/tmd.0?... -> 404 (other title)`. The debug server on the PC served
  only `00050000101CA800`, so NIM's TMD request for any other title got 404. NIM maps that
  404 to 105-0955.
- **Fix (run 28, `src/nus/nus_system.cpp`):** `ec_point_urls_to_nintendo()` replaces
  `ec_point_urls_to_pc()`: the EC URL buffers and the 8 URL fields carry Nintendo's real
  service URLs; the four content prefixes are `http://ccs.cdn.wup.shop.nintendo.net/ccs/download`.
  So NIM fetches `<prefix>/<tid>/tmd.<version>?deviceId=..&accountId=..`, the contents and the
  `.h3` files from Nintendo NUS directly, for every title. The diagnostic label patches of
  runs 25/26 (`ec_label_4069()`, 21 + 30 pools) are removed (stock NIM error codes). Ticket,
  host repair, task list/remove, probe/force and 45 s follow stay. The PC server is not part
  of the route any more.
- **Checks:** NUS answers 200 for the exact URLs: MP10 `tmd.16` 9748 B (version 16, 107
  contents: 12 hashed; 3,167,256,936 B with h3), SM3DW `tmd.0` 5236 B (version 0, 13 contents:
  9 hashed; 1,784,643,824 B with h3), Mutant Mudds `tmd.0` 5140 B; same bytes with and without
  the query; contents `00000000` of the two new titles equal with and without query. All 119
  files of MP10 (107 contents + 12 `.h3`) and all 22 files of SM3DW (13 contents + 9 `.h3`)
  answer 206 on NUS (`Range: bytes=0-0`) with sizes equal to the TMD.
  `tools/nus_syntax/check.sh` ok; Docker build ok; `wiiu-eshop.wps` 7,253,251 B, MD5
  `e2ae395e915243e0d3ef834932a02e4b`, copied to the SD card (MD5 matched). **Not yet run on
  the console.**
- **Next console test (run 28):** eShop -> **Send to Download Management** for Super Mario 3D
  World and Mario Party 10 (USB target). Expected diag: `ec url ... ok=1`,
  `RegisterTitlePackageTask -> 0000000000 code=0`, task line `state=1` and follow `done=`
  growing (MP10 107 contents, SM3DW 13 contents). No PC server is needed.

## 14. Run 29 build (2026-12-28): Download Management is the default; SD-only option behind a setting

- **Run 28 console result.** The user confirmed Super Mario 3D World `0005000010145D00` v0
  installed and is playable. The 11:01 diag copy (`wiiu/wiiu-eshop/wiiu-eshop-diag.txt`) shows the same
  title: `RegisterTitlePackageTask -> 0000000000 code=0`, task `state=1 done=5236` (the TMD
  size; the copy ends there). The earlier 105-0955 errors are gone, with no PC server.
- **UI change (run 29, `shop/ninja/js/eshop.js`, `i18n.js`, `wood_index.html`):**
  - the main blue button of a NUS title page is **Send to Download Management** (`nussys` ->
    `nusSystemStart()`) instead of Download / Update / Redownload; the white buttons in the NUS
    section are gone;
  - **Remove from Download Management** (`nussysrm`, `nusSystemRemove()`, `nus_sys_remove_btn`,
    `nus_sys_removed`) and **Download and install** (`nusStart()`, `nusWhere()`, `nus_mode`,
    `nus_where`, `nus_install_btn`) are removed. The `/nus/system?tid=…&remove=1` endpoint
    stays;
  - `startDownload()` sends every NUS title to `nusSystemStart()` (search rows, Your Downloads,
    `download` / `dlgo` / `dlnow`), so Download Management is the default everywhere;
  - Settings -> Downloads: the existing `ask_install` toggle is now **Download to SD option**.
    On, a NUS title page shows **Download to SD only** (`nussd` -> `nusSdOnly()` ->
    `nusRun(it)` -> `/nus/download?tid=...&to=mlc&install=0&keep=1`, files in `sd:/install`,
    nothing installed). Off (default), only Download Management is offered;
  - the stale note of the Space section (`nus_stage_note`, "The download is saved to the SD
    card first...") is removed; the now unreachable direct-install branch of `nusFinished()`
    (`nus_done`) is removed with it;
  - script tags bumped: `i18n.js?v=151`, `eshop.js?v=184`; `src/web_assets.cpp` regenerated
    (`python3 tools/gen_web_assets.py --pages-only`). C++ change is comments only (`config.h`,
    `main.cpp` default ini text, `local_server.cpp`): the setting keeps the ini key
    `ask_install`, `/askinstall` and the `/ping` field `ask_install`, so the console's
    `ask_install=1` stays on.
- **Checks:** `node --check` on `eshop.js` and `i18n.js` ok; the embedded copies in
  `src/web_assets.cpp` decompress to the edited shop files; `tools/nus_syntax/check.sh` ok;
  Docker build ok (one pre-existing `main.cpp:466` warning); `wiiu-eshop.wps` 7,252,291 bytes,
  MD5 `c55818937e2262405f58911c54f361e6`, sha256
  `ea27f66aebf7d2fb4b61dc05640bb8c48327bd0f598332a9bece1d0a0cb8dc99`; copied to the SD card
  (MD5 matched). **Not yet run on the console.**
- **Next console test (run 29):** reboot, then in the eShop open a title page: the main button
  is **Send to Download Management**; press it -> NAND/USB -> the Download Management downloads
  and installs the title. There is no **Remove from Download Management** button. With
  **Settings -> Downloads -> Download to SD option** on (`ask_install=1`), the title page also
  shows **Download to SD only** (files in `sd:/install`, nothing installed); off, the SD button
  is hidden.
