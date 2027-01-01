# Phase 2 — Download Management tracer (console test)

This guide runs the Phase 2 tracer plugin from
[`DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md`](DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md) §5 on the Wii U.
The plugin is `tools/dm_tracer/` (standalone, not part of `wiiu-eshop.wps`). It logs selected
`nn_nim` and `nn_ndm` calls, three Download Management functions, and a permission probe to the
SD card. It does not change NAND, SLC or MLC files and does not send network requests. It also
does not change any screen: Download Management and the eShop look and work the same as before.
The eShop and Download Management applets never write to the SD card: each process keeps its lines
in shared plugin memory. Only the Wii U Menu process writes the log files: its own lines from a
background thread a few seconds after the Menu is up, and the eShop / Download Management lines
after you close the applet and the Menu is visible again.

## 1. Build and install

Use any devkitPPC environment with wut, WUPS and libfunctionpatcher installed, or the local
`wiiueshop-build:local` Docker image used here (it is `devkitpro/devkitppc:latest` plus the
`ghcr.io/wiiu-env/wiiupluginsystem:20260418` and `ghcr.io/wiiu-env/libfunctionpatcher:latest`
packages copied into `/opt/devkitpro`). Build inside the container:

```sh
docker run --rm -v "$PWD/tools/dm_tracer":/project -w /project \
  -e DEVKITPRO=/opt/devkitpro -e DEVKITPPC=/opt/devkitpro/devkitPPC \
  -e PATH=/opt/devkitpro/devkitPPC/bin:/opt/devkitpro/tools/bin:/usr/bin:/bin \
  wiiueshop-build:local make
```

Output: `tools/dm_tracer/dm-tracer.wps`.

1. Copy `dm-tracer.wps` to `sd:/wiiu/environments/aroma/plugins/` (same folder as
   `wiiu-eshop.wps`).
2. Delete old `sd:/wiiu/dm-tracer-*.log` files, if any. The plugin appends to its logs.
3. Leave `enabled` in `sd:/wiiu/wiiu-eshop.ini` as it is for steps A–C. Read §3D before the eShop
   step: on Pretendo, the stock eShop page (`enabled=0`) shows only an error page and does not call
   the task bridge. The task-call capture needs the older The Wii U Eshop v1.5.16 store with `enabled=1`.
4. Restart the console and stay on the Wii U Menu for about 20 seconds. The Menu writer thread
   writes `dm-tracer-menu.log` about 4 seconds after the Menu is up; the Menu probe runs about
   6 seconds after the Menu is up, so the file has its probe lines before you continue. If the
   console stays on the Menu loading screen, delete `dm-tracer.wps` from the SD card and restart
   (see §6).

Log files (plain text, one line per event, local Wii U time):

| File | Process |
|---|---|
| `sd:/wiiu/dm-tracer-menu.log` | Wii U Menu (`title 00050010-10040200`) |
| `sd:/wiiu/dm-tracer-eshop.log` | eShop (`00050030-1001400x`) |
| `sd:/wiiu/dm-tracer-dm.log` | Download Management (`00050030-1001800x`) |
| `sd:/wiiu/dm-tracer-other.log` | any other title that loads the plugin (for example Health and Safety Information, title `000500101004E200`; not needed) |

Each log starts with `==== dm-tracer v1.1 loaded: title=... (proc) ====`.
Only the Wii U Menu process writes these files, through the normal `fs:/` path:
`dm-tracer-menu.log` and `dm-tracer-other.log` from a background thread, and `dm-tracer-eshop.log`
/ `dm-tracer-dm.log` when the Menu gets the screen back after an applet closes. The applets keep
their lines in plugin memory and never touch the SD card (a write cut by the end of an applet can
freeze the next Menu boot). So the eShop and Download Management logs appear only after you close
the applet and the Menu is visible again. Each applet launch gets a new banner and an empty buffer.

## 2. What the tracer logs

### nn_nim / nn_ndm hooks (by export, per process)

| Process | Function | Log content |
|---|---|---|
| eShop | `nn::nim::util::MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy` | inputs (`titleId`, arg2, arg3) and all 0x18 config bytes |
| eShop | `nn::nim::RegisterTitlePackageTask` | 0x18 config bytes, content list (first 12 u16), result |
| eShop | `GetTitlePackageInfos` | count, IDs, each 0x50 info block (fields + 80-byte hex) |
| eShop | `UnregisterTitlePackageTask` | package ID and result |
| eShop | `GetNumTitlePackages`, `ListTitlePackages` | count and returned IDs |
| DM | `GetTitlePackageInfos` (rate-limited) | same as above, only when the result changes |
| DM | `ListTitlePackagesStatically`, `UnregisterTitlePackageTask` | IDs / package ID and result |
| DM | `QuerySchedulerStatus` | first 4 bytes (byte 1 == 1 means paused) |
| DM | `GetIconDatabaseEntries` (rate-limited) | count, first ID, first 0x40 bytes per entry |
| DM | `nn::ndm::GetDaemonStatus` (rate-limited) | daemon name, result, status word (must be 0 or 1) |
| DM | `GetNumTitlePackages` | count |

DM calls `GetTitlePackageInfos`, `GetDaemonStatus` and `GetIconDatabaseEntries` every 100 ms;
`GetTitlePackageInfos` is also rate-limited in the eShop log. The tracer writes the first line of
each new signature (result + output bytes) and counts identical repeats. The count is printed
before the next change, and for the last change when the applet closes
(`... identical call(s) since the last change`).
`UnregisterTitlePackageTask`, `QuerySchedulerStatus`, `ListTitlePackages*`, `GetNumTitlePackages`,
`RegisterTitlePackageTask` and `MakeTitlePackageTask...` are never rate-limited.

The eShop and DM processes import different functions: the eShop imports `Register` and
`MakeConfig`, DM does not; DM imports `QuerySchedulerStatus`, `ListTitlePackagesStatically`,
`GetIconDatabaseEntries` and `GetDaemonStatus`. Hooks exist only for the matching process.

### DM internal hooks (scope.rpx, by address)

The plugin hooks three Download Management manager functions from Phase 1 (see
[`DM_SCOPE_NOTES.md`](DM_SCOPE_NOTES.md)):

| Address | Log tag | Meaning |
|---|---|---|
| `0x0200247c` | `DM load_list(0x200247c)` | list load; after the call logs `loaded`, `count`, `infoReady` |
| `0x02003628` | `DM setSched(0x2003628)` | setSched; logs the flag and `active` after the call |
| `0x02003cf0` | `DM pkgTask(0x2003cf0, vtable+0x6c)` | the `+0x6c` call that the "Download First" code path makes |

The patch offsets are the function addresses minus the RPX text base `0x02000000` (`.syscall` is
at `0x02000000`, `.text` at `0x02000020`); FunctionPatcher adds the loaded `scope.rpx` text
address. The plugin verifies the first two code words of each function at runtime against DM EUR v96
(`load_list`: `9421ffc0 bee1001c`; `setSched` and `pkgTask`: `7c0802a6 9421ffe8`). On a mismatch
it writes `SKIP (code does not match DM EUR v96)` and adds no patch. The hook data targets all
three DM regions with title version 96..96, so on another version the patch does nothing.
The patches are added from inside the Download Management process (from its first `FSOpenFile` or
`nn_nim` hook), because FunctionPatcher only applies these by-address patches when the current
process is Download Management. `dm-tracer-dm.log` shows the result: `DM RPL list`, `DM RPL`,
`DM hooks: FunctionPatcher_InitLibrary`, and one line per hook.

### Permission probe

Once per process, in the Menu, eShop and DM logs (about 6 seconds after the Menu is up, about
1 second after the first eShop / DM hook call):

- `FSOpenDir(/vol/slc/sys/rights/ticket/apps)`
- `FSGetStat(/vol/slc/sys/rights/ticket/apps)`
- `OSDynLoad_Acquire(nn_nim.rpl)` and `OSDynLoad_FindExport(nn_nim Initialize)`
- `OSDynLoad_Acquire(nn_ndm.rpl)`

The eShop and DM probes release the two libraries again. The Menu probe keeps `nn_nim.rpl` and
`nn_ndm.rpl` loaded (it does not release them) and writes a probe note that says so. WUPS only
patches a system library when the Menu or a game process has it loaded: keeping both libraries
loaded in the Menu is what makes FunctionPatcher apply the `nn_nim` and `nn_ndm` hooks that the
eShop and Download Management processes call. The extra memory use ends at the next reboot.

A return value of `0` (`FS_STATUS_OK` or `OS_DYNLOAD_OK`) means the process can do that step.
In DM, the log also lists the `scope.rpx` RPL entry (`textAddr`, `textSize`, `dataAddr`, ...) and
the FunctionPatcher init status.

## 3. Test sequence

### A. Boot to the Wii U Menu (route F caller check)

1. Restart the console with the plugin installed. Wait until the Menu is visible, then wait about
   20 seconds (until `dm-tracer-menu.log` has its probe lines).
2. Open `dm-tracer-menu.log` on the SD card (or copy it to the Mac).
3. Record the banner and the probe lines: `FSAddClient`, `FSOpenDir`, `FSGetStat`,
   `OSDynLoad_Acquire(nn_nim.rpl)`, `OSDynLoad_FindExport(nn_nim Initialize)` and
   `OSDynLoad_Acquire(nn_ndm.rpl)`.

This answers the Phase 2 step 6 question for the Menu: can the process that runs route I open
the ticket bucket and load `nn_nim.rpl`?

### B. Open Download Management (hooks and steady state)

The tracer does not change the Download Management screen. Download Management looks the same as
before; its lines are only in `dm-tracer-dm.log`.

1. Open Download Management from the Menu. Wait about 10 seconds on the package list.
2. Close Download Management, wait 2 seconds on the Menu, then copy `dm-tracer-dm.log` and check:
   - banner, probe lines, and `DM RPL: name=...scope.rpx...`;
   - `DM hooks: FunctionPatcher_InitLibrary -> ...`;
   - three `DM hook ... AddFunctionPatch -> ...` lines (with code words matching, no `SKIP`);
   - `DM GetNumTitlePackages`, `DM ListTitlePackagesStatically` at start;
   - `DM GetTitlePackageInfos`, `DM GetDaemonStatus`, `DM GetIconDatabaseEntries` lines;
   - `DM load_list(0x200247c)` when the list is first built.

The DM process gets no WUPS lifecycle hooks, so the log has no `ON_APPLICATION_ENDS` line. If the
file is missing or has only the banner, the DM process hooks did not run; the probe lines show how
far it got. If the DM internal hooks do not match, the log says `SKIP`; the nn_nim hooks still work.

### C. DM button actions (step 5)

**No pending item is needed for steps A and B.** A pending item is a row in the Download Management
list that waits to download; it only comes from a real download started in the eShop. If Download
Management shows its empty screen ("You have no current downloads"), skip action 1 below. Action 2
can still be tried from the settings button on the empty screen; if you cannot find it, skip C.

Do each action once, close Download Management, wait 2 seconds on the Menu, then copy
`dm-tracer-dm.log` again (the file is appended, with a new banner for each launch):

1. Open the detail view of a pending item (display state 0, title kind not 4/5) and press
   **Download First** (the `DLDetail` result 4 path). A
   `DM pkgTask(0x2003cf0, vtable+0x6c)` line with the item's `tid` and `pkg` shows the call chain
   for that button.
2. Open the download settings and press OK. Expect `DM setSched(0x2003628) ... flag=1`.
   `GetDaemonStatus`/`GetTitlePackageInfos` lines come from the periodic refresh.
3. Delete a package (only if you are willing to remove it from the console): expect
   `DM UnregisterTitlePackageTask ... packageId=...` with the result. Do not delete anything you
   need.

Record which button caused which line.

### D. eShop registration (steps 3 and 4; real config bytes)

**The stock eShop does not open a store page on Pretendo.** With `enabled=0` in
`sd:/wiiu/wiiu-eshop.ini`, the eShop shows an error page that tells you to switch back to your
Nintendo Network ID. That page does not call the download task, so it cannot capture the config
or the `RegisterTitlePackageTask` call.

This repository at v1.6.0 also removed the Grove page and every `wiiuEC` call (see
`CHANGELOG.md`). The only build here that calls `wiiuEC.registerTitleDownloadTask` from a store
page is the older **v1.5.16** build (Settings → Downloads → Grove (Pretendo), with the
**RetroArch** and **Nintendont** rows).

The **RetroArch** and **Nintendont** rows are test entries (placeholders); no real download starts.
That is fine: pressing a row still sends the ticket request. When the ticket is accepted, the
page sends the task call 2 s later. The tracer captures the `wiiuEC` calls and the config bytes.

If you have the v1.5.16 `wiiu-eshop.wps`:

1. Install that build as `sd:/wiiu/environments/aroma/plugins/wiiu-eshop.wps`, set `enabled=1` in
   `sd:/wiiu/wiiu-eshop.ini`, and restart. Keep Inkay and the Pretendo account as they are.
2. Open the eShop, then Settings → Downloads → Grove (Pretendo). Press **RetroArch** or
   **Nintendont** once.
3. Close the eShop, wait 2 seconds on the Menu, then copy `dm-tracer-eshop.log` and check:
   - the banner and probe lines (`FSOpenDir`, `FSGetStat`, `OSDynLoad_Acquire(nn_nim.rpl)`);
   - `eShop MakeTitlePackageTaskConfig...: call tid=... arg2=... arg3=...` and the returned
     config: `tid`, `ver`, `type`, `dev1`, `b0e`, `dev2`, `u32_10`, `b14`, `b15`, `action`, `b17`
     and the raw 24 bytes;
   - `eShop RegisterTitlePackageTask: call` with the same config and `-> res=0x...`.

The eShop log is written when the eShop closes. If you power off inside the eShop, those lines are
lost.

With Inkay on, the task step usually fails with `105-1017`; that is expected. The two calls and
the config bytes still prove how the eShop bridge fills the config. Compare the raw bytes with
PR #500's config, especially bytes `0x10`–`0x14` and `0x17`. If the ticket request fails first,
the v1.5.16 Grove page stops before the task call; the eShop probe lines are still useful.

If you do not have the v1.5.16 build, skip the task-call part of step D for now. You can still
open the eShop once (with either `enabled=0` or `enabled=1`) to get the eShop probe lines in
`dm-tracer-eshop.log`; those answer whether the eShop process can open the ticket folder and load
`nn_nim.rpl`. Mark step 4 as not run until the old build is available.

### E. Optional: active download

If a real download runs in DM (a title you own or a free demo), keep the tracer on and copy
`dm-tracer-dm.log` again. It records `GetTitlePackageInfos` changes (total/done bytes and state)
and `QuerySchedulerStatus` bytes without flooding the log.

## 4. Files to send back

Copy these files from the SD card (they contain no account secrets, but review them before
sharing):

- `sd:/wiiu/dm-tracer-menu.log`
- `sd:/wiiu/dm-tracer-eshop.log`
- `sd:/wiiu/dm-tracer-dm.log`
- `sd:/wiiu/dm-tracer-other.log` (if it exists)

## 5. Analyze the logs on the Mac

Copy the logs into one folder, for example `~/dm-logs/`, then run:

```sh
python3 tools/dm_tracer/analyze_logs.py ~/dm-logs
```

Add `--verbose` to print all calls and info blocks without the length caps, and any line the tool
does not know.
The script only reads the logs. It prints five sections:

1. **Logs**: files read, line counts, process tags and the start/exit markers.
2. **Permission probe**: the `FSAddClient`, `FSOpenDir`, `FSGetStat` and `OSDynLoad_Acquire` /
   `FindExport` results for the Menu, eShop and DM, with their names. The answers say whether each
   process can open the ticket bucket and load `nn_nim.rpl`.
3. **eShop task calls**: each unique 0x18 config decoded byte by byte (title ID, version, type,
   devices, action, and the unknown bytes `0x0E`, `0x10`–`0x14`, `0x17`), the
   `MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy` inputs, each `RegisterTitlePackageTask`
   call with its content list and result, `UnregisterTitlePackageTask`, the package list calls
   and the dedup counts.
4. **DM hooks and calls**: the `scope.rpx` RPL line, `FunctionPatcher` init and patch status for
   the three internal hooks (with a `MATCH` / `MISMATCH` / `SKIP` result), the load_list,
   setSched and pkgTask timeline, `UnregisterTitlePackageTask`, `GetDaemonStatus` and
   `QuerySchedulerStatus` values, icon entries, package snapshots and dedup counts. RPL and hook
   status come from the latest DM run; the call timeline lists all runs.
5. **Phase 2 answers**: the probe results, the config unknown-byte values, the number of active
   DM hooks and the DM button call counts. This is the short summary to read first.

If the eShop log has no config, the report says so. Remember that the stock eShop on Pretendo
shows only its error page, and the v1.6.0 store has no Grove page. The task-call capture needs the
old v1.5.16 build (see §3D). Without it, that answer stays open.

## 6. Remove the tracer

1. Delete `sd:/wiiu/environments/aroma/plugins/dm-tracer.wps` (or move it off the SD card).
2. Delete the `sd:/wiiu/dm-tracer-*.log` files when you no longer need them.
3. If you changed `sd:/wiiu/wiiu-eshop.ini`, set `enabled=1` again.
4. Restart the console.

## 7. Safety notes

- The plugin is read-only for console data: it writes only the four SD log files, and only from
  the Wii U Menu process. The eShop and Download Management processes write only to the plugin's
  memory buffers. It never calls NUS, NIM task functions other than the functions the system
  processes already call, or any file write API on NAND/SLC/MLC.
- The Menu probe keeps `nn_nim.rpl` and `nn_ndm.rpl` loaded in RAM (until the next reboot) so WUPS
  can patch their functions for the eShop and Download Management. It changes no file.
- The two `FSOpenFile` hooks (eShop and Download Management) only call the real function and start
  the probe on the first file open of the applet. They do not change any file, path or result.
- Hooks only observe and pass calls through to the real functions and return the real result. The
  8-byte result wrapper passes back both registers (`r3`, `r4`) as the real function left them, so
  code that stores both words sees the real values; for 4-byte results the second word is only the
  leftover `r4`.
- The DM internal hooks are limited to RAM patches in the DM process for EUR/USA/JPN DM version 96
  and only after the code-word check passes.
