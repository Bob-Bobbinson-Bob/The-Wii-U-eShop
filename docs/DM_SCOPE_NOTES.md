# Download Management scope notes (Phase 1)

**Status:** 2026-12-20. Phase 1 static analysis is done. This is the deliverable of Phase 1 in
[DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md](DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md). It stops at the end
of Phase 1; no console test was done.

**Target:** European Download Management applet, title `000500301001820A`, version `0x0060` (96).
**Source file:** `wiiudumps/Dumpling/System Applications/Download Management/code/scope.rpx`
(515,264 bytes, SHA-256 `752057d8…ff9fe7`, see `wiiudumps/INFO.md`).
**Analyzed copy:** `wiiudumps/phase1/scope.elf`, SHA-256
`4d0fd911e55483ad93848331d85e3644e9ec69bf85f59de5f73c9278e1932dd7`.
**Tools:** `tools/rpx2elf.py` conversion, REA 7.2.0 (MCP) with Ghidra 12.2,
`PowerPC:BE:32:default`. Layout and message files from the same EUR dump were also read.

**Labels used below:**

- **[fact]** = read directly from the code, data, layout or message file. Addresses and offsets
  are from `scope.elf`.
- **[inference]** = a reading of the code that is not proven by a console test. Treat it as a
  lead, not as a fact.

Addresses are virtual addresses in `scope.elf` (image base `0x2000000`). Ghidra names such as
`FUN_0201d10` are shown where useful; other names are working names from these notes. All of the
code facts below are for this applet version only.

---

## 1. Binary layout and import trampolines

[fact] `scope.elf` is a 32-bit big-endian `ET_EXEC` ELF.

| Section | Virtual address | File offset | Size | Use |
|---|---|---|---|---|
| `.text` | `0x2000020` | `0x3c0` | `0xcd7ec` | code; entry point `0x2033978` |
| `.rodata` | `0x10000000` | `0xcdbc0` | `0x141d4` | strings, tables, vtables |
| `.data` | `0x100141e0` | `0xe1da0` | `0x1120` | globals |
| `.module_id` | `0x10015300` | `0xe2ec0` | `0x1c` | module ID |
| `.bss` | `0x10015400` | `0xe2f00` | `0x5e0b8` | zero-initial data |
| `.tramp` | `0x20d0000` | `0x119160` | `0x13e0` | import trampolines added by `rpx2elf.py` |

[fact] Import sections in the converted copy:

- `.fimport_nn_nim` at `0xc0008a00`
- `.fimport_nn_ndm` at `0xc0008900`
- `.fimport_coreinit` at `0xc0003680` (`coreinit_IM_*` and other coreinit calls)
- `.fimport_sysapp` at `0xc0006bc0` (`sysapp_SYSSwitchToMainApp`)
- other sections: `.fimport_nn_boss` (`0xc0007f40`), `.fimport_nn_act` (`0xc00075c0`),
  `.fimport_nn_acp` (`0xc0007b40`), `.fimport_nn_ac` (`0xc0006ec0`), `.fimport_nn_save`
  (`0xc0008f00`), `.fimport_proc_ui`, `.fimport_padscore`, `.fimport_snd_core/user`,
  `.fimport_gx2`, `.fimport_vpad`, `.fimport_zlib125`

[fact] `tools/rpx2elf.py` inflates the zlib sections, applies the RPX relocations and adds
`.tramp`, so each `nn_nim_*` / `nn_ndm_*` call goes to a named trampoline at `0x20d0010` …
`0x20d0210`. The trampoline names used in these notes:

| Trampoline | Import | Main callers |
|---|---|---|
| `0x20d0040` | `nn_nim_GetTitlePackageOccupiedSizes` | `0x20038d0` |
| `0x20d0050` | `nn_nim_ResultError_GetErrorCode` | manager error paths (see §3.4) |
| `0x20d0060` | `nn_nim_UnregisterTitlePackageTask` | `0x2003c74` |
| `0x20d0070` | `nn_ndm_Initialize` | `0x2001ebc` |
| `0x20d0080` | `nn_nim_Initialize` | `0x2001ec0` |
| `0x20d0090` | `nn_nim_QuerySchedulerStatus` | `0x2001ee4` |
| `0x20d00a0` | `nn_nim_Finalize` | `0x20021b8` |
| `0x20d00b0` | `nn_ndm_Finalize` | `0x20021bc` |
| `0x20d00c0` | `nn_nim_GetIconDatabaseEntries` | `0x2002354`, `0x2002654` |
| `0x20d00d0` | `nn_nim_GetUpdatePackageProgress` | `0x2002400`, `0x20024a8` |
| `0x20d00e0` | `nn_nim_GetTitlePackageInfos` | `0x2002410`, `0x2002584`, `0x20025c4`, `0x20056ec` |
| `0x20d00f0` | `nn_ndm_GetDaemonStatus` | `0x2002448` |
| `0x20d0100` | `nn_nim_util_NeedsNotifyToUsers` | `0x20024d4`, `0x2002f0c` |
| `0x20d0110` | `nn_nim_GetNumTitlePackages` | `0x2002560`, `0x20025a0`, `0x2005670` |
| `0x20d0120` | `nn_nim_ListTitlePackagesStatically` | `0x2002574`, `0x20025b4`, `0x20056a0` |
| `0x20d0130` | `nn_nim_CheckStorageStatus` | `0x20025e4`, `0x20026e8` |
| `0x20d0150` | `nn_nim_util_NeedsNotifyToUsers_2` | `0x2003234` |
| `0x20d0160` | `nn_nim_ResumeUserTaskScheduling` | `0x2003694` |
| `0x20d0170` | `nn_nim_SuspendUserTaskScheduling` | `0x20036b4` |
| `0x20d0180` | `nn_nim_GetNumAutoUpdates` | `0x2003b1c` |
| `0x20d0190` | `nn_nim_ListAutoUpdates` | `0x2003b58` |
| `0x20d01a0` | `nn_nim_UnregisterAutoUpdate` | `0x2003bf4` |
| `0x20d01b0`–`0x20d0200` | `nn_nim_TitlePackageTask_ctor/Open/Lead/Close/dtor/NeedsCleanup` | `0x2003d24`–`0x2003df8` |
| `0x20d0210` | `nn_nim_RequestReschedule` | `0x2003e34` |
| `0x20d0630` | `sysapp_SYSSwitchToMainApp` | app close path `0x202e4ec` |
| `0x20d0640`–`0x20d0670` | `coreinit_IM_Open/GetHomeButtonParams/Close/SetRuntimeParameter` | `0x2015758`–`0x2015920` |

[fact] DM makes **no** call to `RegisterTitlePackageTask` or
`MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy`. Its only task control calls are the NIM
calls above: it reads tasks, asks for occupied sizes, unregisters tasks, suspends/resumes user
task scheduling, requests a reschedule and reads update progress.

[fact] Messages are read by name from the `scope.msbt` message archive (EU English copy read from
`content/message/EU_English/scope.msbt.zlb`). Label text is in §7. The code also writes small
integer constants to button objects (for example `0x100000c`, `0x100000d`); these are **not**
msbt label IDs and are not called "message IDs" here.

---

## 2. Module map (main areas)

[fact] Main code areas in `scope.elf`:

| Area | Addresses | What it does |
|---|---|---|
| App entry / startup | `0x2033978`, `0x2032e78` (args), `0x2032e6c` (offline flag), `0x20331e4` (layout init), `0x202e994` (app object setup), `0x202e4ec` (close) | Parses `-mainapp`, `-offline`, `-debug`, `-language`; creates the global helpers and the manager; starts the transition engine |
| Transition engine | `0x20b39a0` (`FUN_020b39a0`), `0x20b3990` (`FUN_020b3990`), `0x20b3adc`, `0x20b3c50`, `0x20b3fc4`, engine object `DAT_1004ae3c` | Stores a mode in `DAT_1004ae34`, sets the request flag `DAT_1004ae38`, swaps screens |
| DM manager | class vtable `0x10000bf8`, instance `DAT_1001970c`, code `0x20003e54`–`0x2003e54` | Talks to `nn_nim` and `nn_ndm`, holds the task list, item models and UI text buffers |
| Item object | ctor `0x20015c88`, helpers `0x20015920`–`0x20015c88` | One row per task: IDs, icon, title strings, state, progress, error code |
| Display and sync | `0x20022b8`, `0x20023d0`, `0x200247c`, `0x2002e50`, `0x2002d34`, `0x2002db8` | Loads the list, fills icons/titles, maps NIM states to UI states |
| Screen controller | `0x201ba24`, `0x201c5d0`, `0x201c8e8`, `0x201d504`, `0x201db6c`, `0x201dfa4`, `0x201e588` | Destroys and creates screens; reads the screen result state and starts the next screen |
| DLList (task list) | ctor `0x2020bb8`, controller flow `0x201c5d0`, handler `0x2021e04`, tick `0x20221f5c`, timer `0x20221744` | Layout `DLlist_00`; item rows; bottom and corner buttons |
| DLDetail (task detail) | ctor `0x2019074`, handler `0x201acc4`, tick `0x201b198`, cleanup tick `0x201b208`, result getter `0x2019f9c`, controller `0x201db6c` | Layouts `BtnDLDetail`, `DLDetail`, `InstallDetail`, `AfterDLDetail` |
| Delete dialogs | confirm `0x201a498` / `0x201a97c` callbacks `0x201a5f8`, `0x201a44c`, `0x201a7d0`; progress ctor `0x2017f60`, timer `0x20182d4`, callback `0x201835c` | Delete confirm, cleanup wait, delete progress/error |
| NimError (empty list) | ctor `0x2022884`, controller `0x201c8e8`, result getter `0x2023044` | Layout `NimError` with part `NimAllState_00`; bottom text and buttons |
| AllState / settings | AllState object ctor `0x20223bdc` (0x394 bytes), handler table at `0x10002e48` (17 entries), settings ctor `0x20284c4`, handler `0x2029314`, tick `0x2029134` | Settings screen `AllStateSetting_00` (activate/deactivate downloads); also hosts check-update/support-code screens |
| Boss / SpotPass | class `0x200041e0` / `0x2000437c`, BossList ctor `0x2030984`, tick `0x2030c44`, handler table `0x10003960` | SpotPass list (not traced in depth; see §5.6) |
| Top screen | `0x200a158` | Layout `NimTitle_00`, title and internet state |
| Home button / ProcUI | `0x2015758`, `0x2015838`, `0x2015920`, `0x20b3584`, `0x20b367c` | `IM_*` calls and the main loop |
| Other helpers | `0x2004d90`, `0x2005258`, `0x2007650`, `0x20c048c` | ACP/MCP title info, auto-title delivery thread, title-version thread, system settings |

---

## 3. DM manager class

### 3.1 Object and initialization

[fact] Class vtable: `0x10000bf8`. Global instance pointer: `DAT_1001970c`.
Real constructor: `0x2001d10`. Object size: `0x36f20` bytes. A small dummy object
`0x200004c4` is used in offline mode.

[fact] Constructor `0x2001d10`:

1. Zeroes the object and sets the item stride to `0x1e8`, the info stride to `0x50`, the item
   count to 0, `active` (`+0x36f10`) to 0 (then reads scheduler status), `+0x36f11` to 1,
   `+0x36f12` / `+0x36f13` / `+0x36f15` to 0.
2. Calls `nn_ndm_Initialize` (`0x2001ebc`) and `nn_nim_Initialize` (`0x2001ec0`).
3. Builds a `nn_nim_ResultError` (`0x2001dbc`, `0x2001edc`), calls
   `nn_nim_QuerySchedulerStatus(&uStack_98)` at `0x2001ee4`.
4. Sets the active byte `manager+0x36f10 = byte[1] ^ 1` [fact]. So scheduler status byte 1 == 1
   gives active = 0 [fact; matches Cemu notes that byte 1 == 1 means paused].
5. Starts the worker thread `0x20003e54`, with a queue or timer object at `manager+0x36eb8`.

[fact] Destructor `0x2002164` (vtable `+0x0c`) calls `nn_ndm_Finalize` and `nn_nim_Finalize` and
frees the object.

### 3.2 Manager vtable methods

[fact] Slots used by the screens and the worker:

| Slot | Address | Name (working) | What it does |
|---|---|---|---|
| `+0x0c` | `0x2002164` | finalize | `nn_ndm_Finalize`, `nn_nim_Finalize`, free |
| `+0x14` | `0x200247c` | load list | One-time list load; see §3.3 |
| `+0x1c` | `0x2002880` | remove item | Removes an item from the internal list after helper `0x200027d8` |
| `+0x24` | `0x2002e50` | sync | Copies NIM info/update progress into the item display states and progress; see §3.4 |
| `+0x2c` | `0x2003550` | force refresh | Calls helper `0x200027d8`, clears `+0x36f15`, runs loop `0x20023d0` until it is set (info read, icon/title fill, daemon status), calls `+0x24` (sync), then `0x20002860` |
| `+0x34` | `0x20035d0` | is active | Calls `+0x44`; returns 0 if the NDM daemon is busy, else the byte at `+0x36f10` |
| `+0x3c` | `0x2003628` | set schedule | Stores the byte at `+0x36f10`. If 0, calls `nn_nim_SuspendUserTaskScheduling` (`0x20d0170`). If 1, clears all item text buffers (`+0x6408`, stride `0x1e8`) and calls `nn_nim_ResumeUserTaskScheduling` (`0x20d0160`) |
| `+0x44` | `0x20036d4` | daemon busy | Returns byte `manager+0x36f11` |
| `+0x4c` | `0x2003704` | occupied size task | Queues task `0x2000389c` (`GetTitlePackageOccupiedSizes`); see §3.5 |
| `+0x54` | `0x2003968` | unregister task | Queues task `0x20003c3c` (`UnregisterTitlePackageTask` + auto-update); see §3.5 |
| `+0x5c` | `0x2003ac4` | queue idle | Tail check `FUN_020b52d8(&manager+0x36eb8)`: returns 0 when the queue is idle |
| `+0x64` | `0x2003ad0` | last error | Returns byte `manager+0x36f18` (error flag) and writes `manager+0x36f0c` to `*out` |
| `+0x6c` | `0x2003cf0` | title package task | `nn_nim_TitlePackageTask_ctor/Open/Lead/Close/dtor` (`0x20d01b0`–`0x20d01f0`) |
| `+0x74` | `0x2003d8c` | needs cleanup | `nn_nim_TitlePackageTask_ctor/Open/NeedsCleanup/dtor` (`0x20d01b0`, `0x20d01c0`, `0x20d0200`, `0x20d01f0`) |
| `+0x7c` | `0x2003e14` | request reschedule | Sends `nn_nim_RequestReschedule` (`0x20d0210`) once; sets `+0x36f13` |

[fact] `0x20036e0` is a small helper: returns 1 when `item+0xec` is 4 or 5.

### 3.3 Worker loop and list load

[fact] Worker loop `0x20023d0` (100 ms):

- If `manager+0x36c88 != 0` (pseudo item for a software-update package exists), calls
  `nn_nim_GetUpdatePackageProgress(&manager+0x36c68)`.
- Calls `nn_nim_GetTitlePackageInfos(manager+0x808, manager+0x08, manager+0x36f08)`.
- On success, calls `0x20022b8` (icon and title fill), sets `+0x36f15 = 1`, calls
  `nn_ndm_GetDaemonStatus(&local)` and sets `+0x36f11 = (status > 1)`. So daemon status 0 or 1
  means "not busy"; status 2 or higher means "busy" [fact].

[fact] List load `0x200247c` (vtable `+0x14`) runs once (`+0x36f12` guard):

1. Calls `nn_nim_GetUpdatePackageProgress(&manager+0x36c68)`.
2. If the update package has a valid progress record and `NeedsNotifyToUsers == 0`, creates a
   synthetic item with title text `"updater"` (`0x200a964c`), kind 4, or kind 5 if the helper
   object `DAT_10019708` vtable `+0x1c` returns nonzero. Its `+0x10` / `+0x14` come from the
   update progress record, and its pointer is stored at `manager+0x36c88`. Otherwise
   `manager+0x36c88 = 0`.
3. Calls `nn_nim_GetNumTitlePackages()`, stores the count at `manager+0x36f08`, calls
   `nn_nim_ListTitlePackagesStatically(manager+0x08, 0x100)`, then
   `nn_nim_GetTitlePackageInfos(manager+0x808, manager+0x08, count)`.
4. For each package `i` (0 … count-1):
   - Calls `nn_nim_CheckStorageStatus(&id[i], 1)` and saves the 8-byte result at
     `manager+0x5808 + i*8`.
   - Allocates item `0x118` and calls `0x20015c88`.
   - Copies `info[i]+0x00..+0x07` to `item+0x00` / `item+0x04`.
   - Copies package ID `id[i]` (8 bytes from `manager+0x08 + i*8`) to `item+0x08` / `item+0x0c`.
   - Calls `nn_nim_GetIconDatabaseEntries(manager+0x24c08, &id[i], 1)`. On success:
     - `0x20008478` → title string → `item+0xcc` (text-object pointer at `item+0xd0`)
     - `0x20008480` → publisher string → `item+0xdc` (text-object pointer at `item+0xe0`)
     - `0x20008540` → secondary title string → `item+0xd0`-side text object (used by the title
       helper `0x20015920`)
     - `0x20008608` → 0x80×0x80 RGBA icon into the `item+0x18` texture object
     - sets `item+0x114 = 1` [fact]
   - Reads kind from `info[i]+0x0c` byte. If kind is 0: if `info[i]+0x0e == 1`, sets
     `item+0x110 = 1` and kind = 1; if `(word at info[i]+0x00 & 7) == 2`, sets kind = 3.
     Stores kind at `item+0xec`. If kind == 1, sets `item+0x110 = 1`.
   - Reads `nn_nim_CheckStorageStatus` again into `local_34`. If the result has the error bit
     (top bit set): sets `item+0x112 = 0`, `item+0xf0 = 5` (Error), and
     `item+0x108 = ResultError_GetErrorCode(local_34)`.
   - Sets `item+0xf4 = info[i]+0x0f byte - 1` (device index 0 or 1).
   - Sets `item+0x10f = info[i]+0x0d byte`.
   - If `info[i]+0x14 byte != 0`, sets `item+0x111 = 1`.
   - Adds the item to the list registry `0x100195bc`; stores the item pointer at
     `manager+0x6008 + i*4` and initializes the text buffer at `manager+0x6408 + i*0x1e8`.
5. Runs the worker loop until `+0x36f15` is set, calls `+0x24` (sync), sets `+0x36f12 = 1`.

[fact] Icon/title fill `0x20022b8` is also called each worker tick. For each item with
`*(short *)(item+0xd0) == 0` (no title yet): calls
`nn_nim_GetIconDatabaseEntries(manager+0x24c08, &item+0x08, 1)`, then the same four helpers to
fill title, publisher, secondary title and icon, and sets `item+0x114 = 1`.

[fact] Title text helper `0x20015920(item)`: if kind > 3, returns label `Nim__Title_00`; else if
the secondary title is empty, returns `Boss_text_02`; else returns the secondary title. Helper
`0x200159a8` does the same for the publisher text.

### 3.4 Sync: NIM state → display state

[fact] `0x2002e50` (vtable `+0x24`) does nothing until `+0x36f15` is set. It has two parts.

**Part A: update-package pseudo item (`manager+0x36c68`, if present).**

- Calls `nn_nim_util_NeedsNotifyToUsers(&+0x36c68)`; if nonzero, sets the current item display
  state to 5 (Error) and stores an error code.
- Otherwise reads the update state byte `manager+0x36c78`:
  - state 0: analyses `manager+0x36c80` `ResultError`. An error with module `0x500000` and low
    code in `0x30000..0x31fff` is treated as paused (state 6); other errors → state 5 plus error
    code. No error → state 0.
  - states 1 / 2: display state 1 (Downloading); stores total/downloaded sizes at item
    `+0x10` / `+0x14`; computes block counts `0x20015bb4` / `0x20015c3c` and percent through
    `0x200028dc` (via `0x2002d34`).
  - states 3 / 4: display state 2 (Download complete), percent 100.
  - state 5: display state 5 (Error) plus error code.
  - state 6: display state 5 (Error) plus error code (the exact branch shares the error label).
  - state 7 or other: no change.

**Part B: title package items (`item+0x112 != 0` loops).**

- Calls `nn_nim_util_NeedsNotifyToUsers_2(&info[i], &storageResult[i])`; if nonzero → display
  state 5 plus error code.
- Reads state byte at `info[i]+0x48`:

| `info+0x48` | Display state `item+0xf0` | Extra work |
|---|---|---|
| 0 | 0 (Pending); if `info+0x40` `ResultError` has the error bit, state 5 + error code, except module `0x500000` with low code `0x30000..0x31fff` → state 0 | — |
| 1 | 1 (Downloading) | If the item display state is not already 1, clears its text buffer (`0x2000e9f4`) and sets `item+0xf0 = 1`. Sets `item+0x10` / `+0x14` from `info+0x18`/`+0x1c` (total) and `+0x20`/`+0x24` (done). Percent = done×100/total (`0x200028dc`). Total blocks 0x400 (`0x20015bb4`), block count `0x20015c3c`. Also calls `0x20002d34` (sets install-progress copy and time). `FUN_02015a64(item)` then returns 6 (Paused) in the UI when the manager is inactive |
| 2 | 2 (Download complete), percent 100 (`0x20015aec`) | — |
| 3 | 0 (Pending); same error check as state 0 | Updates install progress through `0x20002bbc` |
| 4 | 3 (Installing) if current `FUN_02015a64(item) != 3`; if already 3, stays 3 | Calls `0x20002db8`, which sets `item+0xfc` install progress: 50% × `(info+0x30/+0x34)/(info+0x28/+0x2c)` + 50% × `(info+0x3c)/(info+0x38)` (the high word of the second pair is read as 0). The setter `0x20015af4` keeps `item+0xfc`; if it is 100% or more it does nothing; if under 100%, it demotes display state 2→1 and 4→3 |
| 5 | 4 (Installed), percent 100 | — |
| 6, 7 | 5 (Error), error code from `info+0x40` (`ResultError_GetErrorCode`) | — |

- Sets `item+0x113 = 1` when `info+0x0e` is 1 or 2 **and** `info+0x48` is 3 or 4; otherwise
  clears `item+0x113` to 0 [fact]. This flag selects the "delete while installing" warning text
  (§5.4).

[fact] **`FUN_02015a64(item)`** returns the display state with one rule: if `item+0xf0` is in
`{0, 1, 3}`, the manager is active (`manager vtable +0x34`) returns 0, and kind is not 4 or 5,
it returns 6 (Paused). Otherwise it returns `item+0xf0`.

[fact] **Display state → message label** (`FUN_0200a0dc`, table at `0x1000144c`):

| Display state | Label | English text |
|---|---|---|
| 0 | `Nim_State_04` | Pending |
| 1 | `Nim_State_02` | Downloading |
| 2 | `Nim_State_01` | Download complete |
| 3 | `Nim_State_06` | Installing |
| 4 | `Nim_State_07` | Installed |
| 5 | `Nim_State_03` | Error |
| 6 | `Nim_State_05` | Paused |

[fact] The right-side status text uses the table at `0x10002c70` (DLList) / `0x10002dd8`
(NimError), indexed by `manager +0x34` (active flag). Entry 0 is `Nim_text_04` ("Current status: "
with a dynamic placeholder) and entry 1 is `Nim_text_03` ("Current status: Downloads Active").
See §7 for the text.

### 3.5 Tasks: occupied size, unregister, auto-update

[fact] **Occupied-size task** (`+0x4c`, `0x2003704` → task `0x2000389c`):

- Runs only when `item+0xec` (kind) is not 4 or 5 and `item+0x112 != 0`.
- Starts `nn_nim_GetTitlePackageOccupiedSizes` (`0x20d0040`) with the package ID
  `item+0x08`/`+0x0c`.
- On success, writes the 64-bit occupied size to `item+0x10` / `+0x14` and sets
  `item+0x112 = 1`.
- On failure, sets `item+0xf0 = 5` (Error), `item+0x108 = ResultError_GetErrorCode`, and
  `item+0x112 = 0`.
- Uses `nn_nim_ResultError_Construct` (`0x20d0010`) and
  `nn_nim_ResultError_GetErrorCode` (`0x20d0050`) (calls at `0x20038ec`, `0x200394c`).

[fact] **Unregister task** (`+0x54`, `0x2003968` → task `0x20003c3c`):

- Runs only when `FUN_020036e0()` returns 0 (kind is not 4 or 5). Resets the manager queue
  object `+0x36eb8`, stores the current item pointer at `manager+0x36e78`, calls helper
  `0x200027d8`, and queues the task object (`0x200b50b4` with priority `0x12`, `0x10000`,
  `0x8000`).
- The task body runs `nn_nim_TitlePackageTask_ctor/Open/Lead/Close/dtor`
  (`0x20d01b0`–`0x20d01f0`) and `nn_nim_UnregisterTitlePackageTask` (`0x20d0060`, call at
  `0x2003c74`).
- Then calls helper `0x2003ae4` to unregister matching auto-update entries:
  `nn_nim_GetNumAutoUpdates` (`0x20d0180`), `nn_nim_ListAutoUpdates` (`0x20d0190`),
  `nn_nim_UnregisterAutoUpdate` (`0x20d01a0`). Special title IDs:
  - high word `& 0xffffc000 == 0x50000` and low 16 bits `0x000c` → returns 1 (success, no
    auto-update call);
  - high word `& 0xffffc000 == 0x50000` and low 16 bits `0x000e` → replaces high word with
    `0x50000` and sets bit `0x10000000` in the second word.
  - Otherwise compares the tuple `(item title ID, item+0x10f)` with each auto-update entry
    (stride `0x10`, byte at `+0x09`) and calls `nn_nim_UnregisterAutoUpdate` on a match.
- The task updates `manager+0x36f0c` (last error), `manager+0x36f18` (error-present byte read
  by vtable `+0x64`) and `manager+0x36f12` (list loaded flag); the delete-progress dialog
  callback `0x201835c` treats a nonzero vtable `+0x64` result as an error. [inference]
  `+0x36f18 = 1` means error and 0 means success; the task body was not decompiled line by line
  in this phase.

[fact] **Request reschedule** (`+0x7c`, `0x2003e14`) calls `nn_nim_RequestReschedule` once and
sets `manager+0x36f13 = 1`.

[fact] Helper `0x200027d8` is called at the start of list load, remove item, force refresh and
unregister. [inference] It waits for the worker and clears the current item list; its body was
not traced line by line.

---

## 4. Data that DM reads

### 4.1 `TitlePackageInfo` (0x50 bytes per package, at `manager+0x808`)

[fact] The manager fills `manager+0x808 + i*0x50` with `nn_nim_GetTitlePackageInfos`. Fields DM
reads:

| Offset | Size | Read by | DM use |
|---|---|---|---|
| `+0x00` | 8 bytes (two words) | list load `0x200247c` | First 8 bytes copied to `item+0x00` / `item+0x04`. Low 3 bits of the first word `& 7 == 2` forces kind 3 when `info+0x0c == 0` [fact]. [inference] These bytes are the start of the 0x18-byte task config (title ID / version / type block from the plan) |
| `+0x0c` | byte | list load | Kind value 0–3 (raw). In DLDetail, kind 0 gets no type text (empty literal `DAT_10002370`), kinds 1–3 use `Nim_Type_01..03`; see §5.3. [inference] The message texts suggest 1 = update, 2 = add-on content, 3 = demo version |
| `+0x0d` | byte | list load | Copied to `item+0x10f`; used in the auto-update comparison `(title ID, item+0x10f)` (`0x2003ae4`) |
| `+0x0e` | byte | list load, sync | If == 1, item kind 0 becomes 1 and sets `item+0x110`; if in {1,2} and state in {3,4}, sets `item+0x113` |
| `+0x0f` | byte | list load | Device byte (1 = internal, 2 = USB); `item+0xf4 = byte - 1` (0 = internal, 1 = USB) |
| `+0x14` | byte | list load | If nonzero, sets `item+0x111 = 1` |
| `+0x18` / `+0x1c` | 64-bit total (two words) | sync state 1 | Stored at `item+0x10` / `+0x14`; denominator for download percent; total size display |
| `+0x20` / `+0x24` | 64-bit downloaded (two words) | sync state 1 | Numerator for download percent (`done×100/total`); block count via `0x20015c3c` (total 0x400 blocks) |
| `+0x28` / `+0x2c` | 64-bit total 1 | sync state 4 | First denominator for install progress (50%) |
| `+0x30` / `+0x34` | 64-bit done 1 | sync state 4 | First numerator for install progress (50%) |
| `+0x38` | 32-bit total 2 | sync state 4 | Second denominator for install progress (50%); high word passed as 0 in `0x20002db8` |
| `+0x3c` | 32-bit done 2 | sync state 4 | Second numerator for install progress (50%); high word passed as 0 |
| `+0x40` | 8 bytes `ResultError` | sync states 0/3/6/7; update path | Error state check and error code through `nn_nim_ResultError_GetErrorCode` (`0x20d0050`) |
| `+0x48` | byte | sync | NIM task state 0–7; mapped in §3.4 |

[fact] `info+0x48` values 0–7 are all handled. The exact table is in §3.4.

### 4.2 Item object (`0x118` bytes, ctor `0x20015c88`)

[fact] Fields as used by the UI and the manager:

| Offset | Size | Meaning / origin |
|---|---|---|
| `+0x00` / `+0x04` | 8 bytes | Copied from `info+0x00`; title-ID-like values shown/stored for the task |
| `+0x08` / `+0x0c` | 8 bytes | Package ID from `manager+0x08` (`ListTitlePackagesStatically`), used for `GetIconDatabaseEntries`, `CheckStorageStatus`, `GetTitlePackageOccupiedSizes`, `TitlePackageTask_*`, `UnregisterTitlePackageTask` and auto-update comparison |
| `+0x10` / `+0x14` | 8 bytes | Occupied size (from GetTitlePackageOccupiedSizes) or update progress value for the synthetic updater item; also set from `info+0x18`/`+0x1c` in sync state 1 |
| `+0x18` | texture object | 0x80×0x80 RGBA icon; filled by `0x20008608`; `item+0x114 = 1` when ready |
| `+0xcc` / `+0xd0` | text objects | Title string (title object at `+0xcc`, buffer pointer at `+0xd0`); helper `0x20015920` chooses system-update / fallback text |
| `+0xdc` / `+0xe0` | text objects | Publisher string |
| `+0xec` | int | Kind: 0–3 copied from `info+0x0c` (0 becomes 1 if `info+0x0e == 1`; 0 becomes 3 if `(first word & 7) == 2`); 4 or 5 only for the synthetic updater item (4 if `DAT_10019708` vtable `+0x1c` returns 0, else 5). The meaning of 4 vs 5 and of that helper method was not traced |
| `+0xf0` | int | Display state 0–6 (see §3.4); set by manager sync and `0x20015a64` override |
| `+0xf4` | int | Device: 0 = internal (System memory), 1 = USB (from `info+0x0f - 1`) |
| `+0xf8` | int | Progress percent (setter `0x20015aec`) |
| `+0xfc` | int | Secondary/install progress percent (setters `0x20015af4`, `0x20015c3c`; copied from `0x20015c20`) |
| `+0x100` | int | Total size in 0x400-byte blocks set by `0x20015bb4` |
| `+0x104` | int | Current block count from `0x20015c3c` |
| `+0x108` | int | `ResultError_GetErrorCode` for the error state |
| `+0x10c` | int | Stored time value (set by `0x200029b8`) |
| `+0x10f` | byte | Copied from `info+0x0d` |
| `+0x110` | byte | Set when kind == 1 or `info+0x0e == 1`; selects one of two delete/damaged-data texts (§5.4) |
| `+0x111` | byte | Set when `info+0x14 != 0` |
| `+0x112` | byte | Size/storage state: 1 by default; cleared to 0 when `CheckStorageStatus` fails or occupied-size task fails; gates the occupied-size task |
| `+0x113` | byte | Set when `info+0x0e` in {1,2} and `info+0x48` in {3,4}; selects `NimDlgcom_text_10` (delete while installing) after a delete confirms |
| `+0x114` | byte | Icon ready flag |

[fact] `0x20015920(item)` (title text) and `0x200159a8(item)` (publisher text) pick fallback
labels (`Nim__Title_00` "System Update" when kind > 3; `Boss_text_02` when the title string is
empty).

---

## 5. Screens and buttons

### 5.1 App start, close and screen transitions

[fact] App entry `0x2033978` calls argument parser `0x2032e78` (`-mainapp`, `-offline`, `-debug`,
`-language`). Offline flag getter `0x2032e6c`.

[fact] Layout init `0x20331e4` loads the 13 layout arcs (BossList, Common, DLDetail, DLList,
Dialog, NimAuto, NimError, NimTitle, SelectFrame, Setting, etc.), calls
`OSEnableHomeButtonMenu(1)`, then `FUN_020b39a0(0); FUN_020b3990()`.

[fact] App object setup `0x202e994` creates:

- `DAT_10019708` — helper object `0x20004d90` (ACP/MCP title info)
- `DAT_1001970c` — DM manager `0x2001d10`
- `DAT_10019710` — helper `0x4c` class (vtable `0x100010c0`)
- `DAT_10019714` — 600-byte helper `0x20005258` (auto-title delivery)
- `DAT_10019718` — SpotPass helper `0x200041e0` (`nn_act` + `nn_boss`)

Then it calls `FUN_020b39a0(1); FUN_020b3990()` to enter the main screen [fact].

[fact] App close `0x202e4ec`: if the `-mainapp` flag is set, calls `SYSSwitchToMainApp`
(`0x20d0630`). Otherwise destroys `DAT_10019718/14/10/0c/08` through vtable `+0x0c` with
argument 3, then calls `FUN_020b39a0(0); FUN_020b3990()`.

[fact] Transition helpers: `FUN_020b39a0(mode)` stores `DAT_1004ae34 = mode`;
`FUN_020b3990()` sets `DAT_1004ae38 = 1` (request). The engine (`0x20b3adc`, `0x20b3c50`,
`0x20b3fc4`) reads the request and uses object `DAT_1004ae3c` (vtable `0x1000eb58`, `+0x0c` →
`0x20c1c2c`).

[fact] Modes passed in this applet: 1 at startup (`0x202ea08`), 0 at close (`0x2033394`), 3 at
DLList state 1 (`0x201c5d0` → handler for `L_BtnInfLB`), 2 at DLList state 4 (`0x201c5d0` →
`L_BtnCornerBoss_00`), 3 at NimError state 1, 2 at NimError state 3.

[inference] Mode 3 is "leave/close" (B-button icon `BtnKeyB_s` on the button that sends it), mode
2 is "open SpotPass list" (Plus-key button `BtnCornerBoss_00`; BossList exists in the applet).
The exact engine mapping of modes 2 and 3 was not traced. Do not rely on this mapping until it
is checked on the console.

[fact] Main screen decision `0x201ba24`: destroys old screens; if the package list is empty it
creates NimError (`0x2022884`), else DLList (`0x2020bb8`).

### 5.2 DLList (Download Management list screen)

[fact] Constructor `0x2020bb8`, size `0x680`, layout `DLlist_00`, list registry `0x100195bc`,
builder `0x20202b4`. It registers with the item registry, calls manager `+0x24` (sync), and
creates two corner buttons:

- `BtnInfLB` at object `+0x48c` (factory `0x20007edc`, layout part `BtnInfLB.bflyt`; contains
  `BtnKeyB_s` = B-key image, no text pane). Callback set to `0x2021e04`.
- `BtnCornerBoss_00` at object `+0x558` (factory `0x20008104`, layout part
  `BtnCornerBoss_00.bflyt`; contains `BtnKeyPlus_s` = Plus-key image and `T_Text_00`). Callback
  also `0x2021e04`.

[fact] Handler `0x2021e04(screen, button, event)`:

- On touch (`event == 0`):
  - `BtnInfLB` → sets screen state `+0x678 = 1`; runs `0x20221808` (resets selection, hides
    state panes, plays sound `0x200e8b0`/`0x200e8c8` for state 1, calls UI helper `0x200083a4`).
  - `BtnCornerBoss_00` → sets `+0x678 = 4`; runs `0x20221808`.
- Hover/press events (`event == 1/2`) go through `0x202213f0`.

[fact] Row selection handler `0x2021a10` sets the selected item pointer at `+0x67c` and screen
state `+0x678 = 3`; `0x20221808` runs the same close animation.

[fact] Timer `0x20221744` (started by `0x2022159c` every 2000 ms) calls manager `+0x7c`
(`RequestReschedule`) and restarts the timer.

[fact] Tick `0x20221f5c` calls manager `+0x24` (sync), updates each row (`0x20020010`), reads
manager `+0x34` (active), and sets the status text pane at `+0x480` from the `Nim_text_04` table
indexed by the active flag. Row state text comes from `FUN_0200a0dc`; row type text from the
`Nim_Type_*` / `Nim__Title_00` labels.

[fact] Controller `0x201c5d0` reads DLList result state via getter `0x20213c0`:

| State | Action |
|---|---|
| 1 (`BtnInfLB`) | Clears `DAT_100195d0`, calls `FUN_020b39a0(3); FUN_020b3990()` |
| 2 | Copies `0x20213dc` float to `DAT_100195d0`; sets callback `0x201cae4` (destroys screens, creates AllState object `0x20223bdc`) |
| 3 (row) | Reads selected item via `0x20213e4`; sets callback `0x201d504` (destroys DLList, creates DLDetail `0x2019074` with item) |
| 4 (`BtnCornerBoss_00`) | Copies float, calls `FUN_020b39a0(2); FUN_020b3990()` |

[fact] Button summary:

| Button | On-screen identity | Handler | Calls / next screen |
|---|---|---|---|
| `L_BtnInfLB` (`+0x48c`) | B-key icon; no text pane | `0x2021e04` → state 1 → `0x201c5d0` | `FUN_020b39a0(3); FUN_020b3990()` (leave screen; mode meaning unverified) |
| `L_BtnCornerBoss_00` (`+0x558`) | Plus-key icon plus `T_Text_00` | `0x2021e04` → state 4 → `0x201c5d0` | `FUN_020b39a0(2); FUN_020b3990()` (SpotPass list, unverified mode) |
| Task row | List row built in code (`DLlist_00` has no text panes itself) | `0x2021a10` → state 3 | Callback `0x201d504` → DLDetail ctor `0x2019074` |
| (internal state 2 path) | No direct button found yet | `0x201c5d0` | Callback `0x201cae4` → AllState object (settings flow); the item that triggers state 2 was not identified |

### 5.3 DLDetail (task detail screen)

[fact] Constructor `0x2019074`, size `0x6b4`. It stores the item pointer at `*param_1`.
Layout selection: table `0x100023a4` (`PTR_s_BtnDLDetail_100023a4`, 7 entries) indexed by
`FUN_02015a64(item)` (display state 0–6):

| Display state | Layout |
|---|---|
| 0 | `BtnDLDetail` |
| 1 | `DLDetail` |
| 2 | `AfterDLDetail` |
| 3 | `InstallDetail` |
| 4 | `AfterDLDetail` |
| 5 | `BtnDLDetail` |
| 6 | `InstallDetail` |

Layout contents read from the same dump:

| Layout | Panes present |
|---|---|
| `BtnDLDetail` | `T_State_00`, `T_Text_00` (default `Nim_Detail_Btn_02`), `L_BtnDelete_00`, `L_BtnBasicText_00` |
| `DLDetail` | `L_PlyContent` with `T_State_00`, `T_Type_00`, `T_Media_01`, `T_Size_01`, `T_Title_00`, plus `T_Percent_00`, `T_Time_00`, `T_Time_01`, `T_Volume_00`, `T_Volume_01`, `L_ProgBar` |
| `InstallDetail` | `T_State_00`, `T_Percent_00`, `T_Time_00`, `T_Time_01`, `L_BtnDelete_00`, `L_ProgBar` |
| `AfterDLDetail` | `T_State_00`, `T_Install_00`, `L_BtnDelete_00` |

[fact] Texts set in the constructor:

- `T_State_00` = `FUN_0200a0dc(item display state)` (state label).
- `T_Type_00`: kind 0 uses the empty literal `DAT_10002370` (no type text); kinds 1–3 use
  table `0x10002374` entries 1–3 (`Nim_Type_01..03`). Table entry 0 at `0x10002374` is the
  empty string `0x100024b0`.
- `T_Media_01`: table `0x10002368` (`Nim_Detail_05`) indexed by `item+0xf4` (device).
- `T_Install_00`: if display state 4, label `Nim_Detail_text_07` ("The software has been
  installed…"); if state 2, table `0x1000238c` (`Nim_Detail_text_05`) indexed by kind.
- Additional time/size texts via `0x2000a06c`, `0x20018ca0`, `0x200189a4`, `0x20018adc`.

[fact] Buttons created by the constructor and the handler `0x201acc4`:

| Button | Object / pane | Created when | Handler action |
|---|---|---|---|
| Back-like button `+0x23` (`+0x8c`) | Not a layout pane; created by `FUN_020079a4` | Always (`FUN_020079a4(param_1+0x23, callback)`) | `0x201acc4` sees `+0x23`: sets detail state `+0x6a8 = 1`, calls `0x201a2a0` (close animation); controller state 1 calls `0x201ba24` (rebuilds list or NimError). [inference] This is a cancel/back control; it has no visible text pane binding in the constructor |
| `L_BtnDelete_00` at `+0x56` (`+0x158`) | Layout pane `L_BtnDelete_00` (`BtnDelete_00`, default text `Nim_Detail_Btn_04` "Delete") | Kinds 1 and 2: all states; kinds 0 and 3: state != 4; kinds 4 and 5: never. When the pane is not used (kinds 4/5, or state 4 of kinds 0/3), the layout pane object at `+0x71` is set to `NonDisplay` and no delete button is created | `0x201acc4`: calls `FUN_0201a498` → delete confirm dialog (§5.4) |
| `L_BtnBasicText_00` at `+0x77` (`+0x1dc`) | Layout pane `L_BtnBasicText_00` (`T_Text_00`, default `Nim_Detail_Btn_02` "View Error Details") | Only when display state is 0 or 5 | `0x201acc4`: if `FUN_02015a64(item) != 5` (i.e. state 0): sets detail state `+0x6a8 = 4`, calls `0x201a2a0` → controller state 4 calls `0x201e588` (destroys detail, calls manager `+0x6c` `TitlePackageTask_*` with the item, `FUN_020b558c`, `FUN_020b5610`, binds controller `0x201e8c0`). If state == 5: calls `0x201a7d0` → `FUN_020b9818(&DAT_1004d0a0, item+0x108, 2, 0)` and binds `0x201a97c` (§5.4) |
| Hover/press events (`event == 1/2`) | — | — | `0x2019fb8` focus/press update. On `event == 1` over `+0x56`, clears byte `+0x6b0` |

[fact] In state 0, when `L_BtnBasicText_00` is created, the constructor replaces its
`T_Text_00` text with `Nim_Detail_Btn_05` ("Download First", `0x202199d4` block, calls
`0x200ac178(..., "Nim_Detail_Btn_05", 0)`). In state 5 the layout default
`Nim_Detail_Btn_02` ("View Error Details") remains.

[fact] In state 5, the error code passed to `FUN_020b9818` is `item+0x108`. `0x201a97c` then
checks `FUN_020b99ac(&DAT_1004d0a0)` and manager `+0x74` (`NeedsCleanup(item)`):
- If `FUN_020b99ac` returns nonzero and `NeedsCleanup` returns nonzero: creates a confirm dialog
  with text `(&PTR_s_NimDlgcom_text_12_100025a4)[item+0x110]` (`NimDlgcom_text_12` or
  `NimDlgcom_text_11`, see §5.4) and buttons `Dlgcommon_Btn_02` (Cancel) / `Dlgcommon_Btn_01`
  (Delete); callback `0x201a5f8`.
- If `FUN_020b99ac` returns 0: returns without creating a dialog.
- If `FUN_020b99ac` is nonzero and `NeedsCleanup` returns 0: binds `0x201a44c` (wait for item
  state change). `0x201a44c` compares `FUN_02015a64(item)` with the state saved at detail
  creation (`+0x6ac`); if it changed, sets detail state 3 and runs `0x201a2a0` (refresh).

[fact] Ticks wired in the constructor:

- `0x201b198` (every 1 s): manager `+0x24` (sync), `0x2018ca0`, if `item+0x114` then
  `0x20188c4`, then `0x20189a4` and `0x2018adc` (refresh detail texts/progress).
- `0x201b208` (every 1 s): manager `+0x4c` (occupied-size task) with the item; if it returns 0,
  plays `0x200b439c(param_1+0x1a2)` (error sound helper).
- `0x201a0f8`: periodic UI animation/timer.

[fact] DLDetail controller `0x201db6c` reads the detail result from `FUN_02019f9c(detail)`:

| Result | Action |
|---|---|
| 0 | Nothing |
| 1 | Destroys detail, calls `0x201ba24` (rebuild list or NimError) |
| 2 | Destroys detail, creates delete-progress dialog `0x2017f60` with the item |
| 3 | Destroys detail, creates a new DLDetail via `0x201d504` (refresh) |
| 4 | Destroys detail, calls `0x201e588` (manager `+0x6c` with item, `FUN_020b558c`, `FUN_020b5610`, binds controller `0x201e8c0`) |

[fact] `0x201e588` also resets `DAT_100195d0 = 0` and calls manager `+0x6c(manager, item)`.
[inference] Result 4 is the "Download First" action; it leaves the detail screen and starts a
transition through `0x200b558c`. The destination of that transition was not traced.

### 5.4 Delete confirm, cleanup and delete-progress dialogs

[fact] **Delete confirm from DLDetail** (`0x201a498`): builds a text dialog with
`FUN_0200b274` using:

- text = `(&PTR_s_NimDlgcom_text_02_1000254c)[item+0x113]`:
  - `item+0x113 == 0` → `NimDlgcom_text_02` ("Really delete this download?")
  - `item+0x113 == 1` → `NimDlgcom_text_10` ("If you delete this download while it is
    installing… Really delete this download?")
- buttons: `Dlgcommon_Btn_02` (Cancel) and `Dlgcommon_Btn_01` (Delete)
- callback `0x201a5f8`.

[fact] Dialog callback `0x201a5f8(screen, result)`: if `result == 2` (Delete confirmed):
calls `0x2019fb8(screen, 1, 0, 0)`, sets byte `+0x664 = 1`. Then checks `screen+0x640`:
- If 0: binds cleanup wait callback `0x201a44c` (waits for `FUN_02015a64(item)` to differ from
  the saved state `+0x6ac`, then sets detail state 3 and refreshes).
- If nonzero: sets detail state `+0x6a8 = 2`, calls `0x201a2a0` (close animation).
Cancel returns without action.

[fact] **Cleanup/error dialog** (`0x201a97c`, reached from state 5 "View Error Details" path):
text = `(&PTR_s_NimDlgcom_text_12_100025a4)[item+0x110]`:

- `item+0x110 == 0` → `NimDlgcom_text_12` ("The data is corrupted. Please delete it…")
- `item+0x110 == 1` → `NimDlgcom_text_11` ("The update data is corrupted. Please delete it…")

Buttons: `Dlgcommon_Btn_02` (Cancel) / `Dlgcommon_Btn_01` (Delete); callback `0x201a5f8`.
Controller detail result 2 → delete-progress dialog (below).

[fact] **Delete-progress dialog** (ctor `0x2017f60`, size `0x388`, via `0x201dfa4` from detail
result 2):

- Stores item at `*param_1`; layout uses `NimDlgcom_text_08` ("Deleting…") through `0x2000b5d8`.
- Calls manager `+0x54(manager, *param_1)` in the constructor (queues unregister task).
- Timer `0x20182d4` every 2 s (2000 ms, `0x200b54c4`/`0x200c4470`) polls manager `+0x5c`
  (queue idle test). When it returns 0, hides the dialog (`0x2000b91c`) and clears byte `+0x368`.
- Callback `0x201835c`, when result `== 2`: calls manager `+0x64(manager, &error)` (last-error
  read). If the returned error-present byte is nonzero: sets `+0x380 = 1` and plays `0x200b439c`.
  Else calls `0x200b9818(&DAT_1004d0a0, errorCode, 2, 0)`.

[inference] The delete-progress dialog is the screen that actually asks NIM to unregister the
task (through manager `+0x54`). Its result 2 is the "task removed" path; `0x201ba24` later
rebuilds the list or NimError.

### 5.5 NimError, AllState flow and the settings (activate/deactivate) screen

[fact] **NimError screen** (ctor `0x2022884`): layout `NimError`, part `L_NimAllState_00`
(from `Parts/Common/NimAllState_00.bflyt`). It reads manager `+0x34` (active) and sets
`T_NimAllState_00` from table `0x10002dd8`, indexed by that flag: 0 → `Nim_text_04`, 1 →
`Nim_text_03` (see §7). It creates:

- `L_BtnAllState_00` at `+0x58` (part `BtnAllState_00.bflyt`; icon-only button, no text pane)
  with callbacks `0x2023920` / `0x2023928`, bound by `0x200bc72c`.
- `BtnInfLB` at `+0xd4` (factory `0x20007edc`).
- `BtnCornerBoss_00` at `+0x1a0` (factory `0x20008104`).
- Both extra buttons start hidden (`0x200080a0`, `0x200082c8`).

[fact] **NimError controller** `0x201c8e8` reads result via getter `0x20223044` (`+0x338` when
`+0x32c == 0`):

| State | Action |
|---|---|
| 1 | `FUN_020b39a0(3); FUN_020b3990()` (same as DLList `BtnInfLB`) |
| 2 | Callback `0x201cae4` (destroys screens, creates AllState object `0x20223bdc`) |
| 3 | `FUN_020b39a0(2); FUN_020b3990()` (same as DLList `BtnCornerBoss_00`) |

[inference] State 1 comes from `BtnInfLB`, state 2 from `L_BtnAllState_00`, state 3 from
`BtnCornerBoss_00`, by comparison with DLList. The individual closures (`0x2023920`,
`0x20237e8`, etc.) are object destructors/wrappers; the state write itself was not read line by
line.

[fact] **AllState object** (`0x20223bdc`, 0x394 bytes) uses handler table at `0x10002e48`
(17 entries). Handlers include `0x2023e30`, `0x20243a8`, `0x2026d00`, `0x2024a3c`, `0x2024fd0`,
`0x2025d80`, `0x2024e40`, `0x20252ec`, `0x2025618`, `0x2025a34`, `0x20258a4`, `0x2025bec`,
`0x202609c`, `0x202641c`, `0x2026838`, `0x20266a8`, `0x2026b6c`. The table is indexed by UI
action IDs; the names of those actions are not stored as strings in the code.

[fact] **Settings screen path**:

- Handler `0x20243a8` reads a sub-result through `FUN_0202a1b0(*param_1)`:
  - result 0: returns;
  - result 1: plays `0x200b439c(param_1 + 0xdd)` and returns;
  - result 2: calls manager vtable `+0x44` (daemon busy). If it returns nonzero, destroys the
    current sub-object and shows the `NimDlgcom_text_01` dialog ("You cannot activate downloads
    here at this time…") through `FUN_0200b158(param_1+0xc, ..., "NimDlgcom_text_01",
    "common_Btn_01", 0)`, then sets byte `+0xe4 = 0`. If it returns 0, binds callback
    `0x2024a3c`, which destroys the old screen and creates the Setting screen `0x20284c4`;
  - result 3: binds `0x2024fd0`; result 4: binds `0x2025d80`.
- Handler `0x2026838` checks `DAT_10019714` vtable `+0x2c`; if nonzero it shows the
  `NimDlgcom_text_09` dialog ("There is an error in the add-on content…", layout `DTitleTextBtn`
  with `Dlgcommon_Btn_02`), else starts a transition.
- Other handlers in the table open check-update/support-code screens (see §5.6).

[fact] **Setting screen** (ctor `0x20284c4`, size `0x28c`, layout `AllStateSetting_00`):

- `T_AllStateSetting_00`: if `DAT_10019708` vtable `+0x1c` returns nonzero, replaces the text
  with `Nim_text_05_02`; otherwise the layout default `Nim_text_05` stays (both are activate/
  deactivate download explanations; `Nim_text_05_02` says "restart the console", `Nim_text_05`
  says "Wii U Menu").
- Creates three controls:
  - `L_BtnBasicText_00` at `+0x58` (factory `0x200b583c`; layout text `common_Btn_01` = OK)
  - `L_BtnChk_00` at `+0xc4` (factory `0x20007bc8`; layout `BtnChk_00`, default text
    `Nim_OnOffBtn_01` = "Activate Downloads")
  - `L_BtnChk_01` at `+0x13c` (factory `0x20007bc8`; text set to `Nim_OnOffBtn_02` =
    "Deactivate Downloads")
- Initial selection from manager `+0x34` (active): if 0, selects `+0x13c` (Deactivate); else
  selects `+0xc4` (Activate), through `0x20007d88(button, 1)`.

[fact] **Setting handler** `0x2029314`:

| Control | Event | Action |
|---|---|---|
| `L_BtnBasicText_00` (OK, `+0x58`) | touch | Calls manager vtable `+0x3c` `setSched(manager, byte panel+0x138)`. `panel+0x138` is the selection byte of the first checkbox object (`L_BtnChk_00` at `+0xc4` + `0x74`): 1 if "Activate Downloads" is selected, 0 if "Deactivate Downloads" is selected. Then sets `panel+0x284 = 1` and calls `0x202917c` (close animation / `0x200083a4`) |
| `L_BtnChk_00` (Activate, `+0xc4`) | touch | Calls `0x20007d88` to switch the two checkbox visuals (Activate selected, Deactivate not); if byte `+0x288 != 0`, plays sound `0x200b6bf8` |
| `L_BtnChk_01` (Deactivate, `+0x13c`) | touch | Same visual switch the other way; same sound condition |

[fact] **Setting tick** `0x2029134` calls manager vtable `+0x2c` (`force refresh`) and restarts
its timer. Setting screen close `0x202917c` plays `0x200083a4` and starts the close animation.

[fact] **`setSched` effect** (`0x2003628`): stores `manager+0x36f10 = flag`. If flag is 0, calls
`nn_nim_SuspendUserTaskScheduling` (`0x20d0170`). If flag is 1, wipes the item text buffers
(`+0x6408`, stride `0x1e8`) and calls `nn_nim_ResumeUserTaskScheduling` (`0x20d0160`). This is
the only DM call that changes download scheduling.

### 5.6 Other screens (brief)

[fact] **Check-update / support-code screens**: constructors `0x202b1f8` (layout
`CheckUpdate_01`, uses `DAT_10019714` vtable `+0x3c/+0x4c/+0x1c/+0x24`; helper `0x202b338`,
`0x202b510`, `0x202b79c`) and `0x202cd4c` / `0x202d630` (layout `CheckUpdate_00`, uses
`DAT_10019710` vtable `+0x3c/+0x2c/+0x1c/+0x24/+0x34/+0x4c`). Labels seen in code:
`CheckUpdate_00`, `CheckUpdate_01`, `T_SupportCode_00`, `T_CheckUpdate_01`, `Nim_text_08`,
`Nim_text_09`, `Nim_text_10`, `Nim_text_15`, `Nim_text_16`, `common_Btn_01`. They call
`0x200083b8(&DAT_10016794)` and the transition helper. They are **not** part of the DM manager
and do not call `nn_nim` directly.

[fact] **Top screen**: `0x200a158`, layout `NimTitle_00`, labels `title_00` and
`common_InternetState_01/02`; reads `DAT_10019708+0x14` at `0x200a424` for the internet state.
(`title_01` = "SpotPass List" exists in `scope.msbt`; see §7.)

[fact] **BossList / SpotPass**: constructors and handlers exist (`0x2030984` BossList ctor,
`0x2030c44` tick, handler table `0x10003960`, callback `0x2030ccc`, `BossList_00` layout with
`Boss_text_01`, `Boss_text_02`; dialog layout `DTitleText2Btn` with `BossDlgcom_text_01`,
`BossDlgcom_text_02`, buttons `Dlgcommon_Btn_01`, `common_Btn_02`). The SpotPass helper
`0x200041e0` / `0x2000437c` uses `nn_boss_*` and `nn_act_*`. Tick `0x2030c44` polls manager
`+0x5c` (queue idle) every 2 s and hides. **Not traced in depth** in this phase; do not rely on
its button map yet.

[fact] **NimAuto screen** (`NimAuto.bflyt`) and `Nim_OnOffBtn_01/02` etc. exist in layouts.
The "Power Down After Completing Downloads" option (`Nim_Auto_Btn_00`) is in the layout and
message file; the code path that uses it was not traced in this phase. [inference] It is likely
handled in the AllState or settings flow; treat as open.

[fact] **eShop helper classes inside `scope.rpx`**: `0x2004d90` (ACP/MCP title info),
`0x2005258` (auto-title delivery thread `0x2005b18`), `0x2007650` (title version list thread),
`0x20c048c` (`SCIGetSystemSettings`). They support the eShop/update helpers, not the DM manager.

**Button map coverage (Phase 1):**

| Screen / group | Button coverage in these notes |
|---|---|
| DLList | Map complete for the corner buttons and task rows (§5.2); state 2 trigger open |
| DLDetail | Map complete for `L_BtnDelete_00`, `L_BtnBasicText_00` and back control `+0x23` (§5.3) |
| Delete confirm / cleanup / progress dialogs | Texts, buttons and callbacks mapped (§5.4) |
| NimError | All three buttons mapped by state; per-button state write is [inference] (§5.5) |
| Setting | Map complete for OK, Activate and Deactivate (§5.5) |
| Check-update / support-code screens | Layout labels found; button handlers and calls not traced |
| BossList / SpotPass | Constructors, layouts and dialog labels found; item/dialog button handlers and `nn_boss` calls not traced |
| NimAuto | `NimAuto.bflyt` has no button pane (only loading icon and text panes); the `Nim_Auto_Btn_00` label path was not traced |

---

## 6. Function map (quick index)

[fact] Key addresses, grouped by role:

- **Imports / trampolines:** `0x20d0010`–`0x20d0210` (`nn_nim`), `0x20d0630`–`0x20d0670`
  (`sysapp`, `coreinit_IM`).
- **Manager:** ctor `0x2001d10`; worker `0x20003e54`; loop `0x20023d0`; load list `0x200247c`;
  icon/title fill `0x20022b8`; remove item `0x2002880`; sync `0x2002e50`; occupied task
  `0x2003704` / `0x2000389c`; unregister `0x2003968` / `0x20003c3c`; auto-update helper
  `0x2003ae4`; reschedule `0x2003e14`; task helpers `0x2003cf0` / `0x2003d8c`; active flag
  helpers `0x20035d0` / `0x20036d4`; queue idle `0x2003ac4`; error read `0x2003ad0`; set schedule
  `0x2003628`.
- **Item:** ctor `0x20015c88`; display-state override `0x20015a64`; progress setters
  `0x20015aec`, `0x20015af4`, `0x20015bb4`, `0x20015c3c`; title/publisher helpers `0x20015920`,
  `0x200159a8`; text/state label helper `0x2000a0dc`; update-progress helpers `0x200029b8`,
  `0x20002bbc`, `0x20002d34`, `0x20002db8`, `0x200028dc`.
- **UI screens:** DLList `0x2020bb8` / `0x2021e04` / `0x20221f5c`; DLDetail `0x2019074` /
  `0x201acc4` / `0x201b198`; NimError `0x2022884`; Setting `0x20284c4` / `0x2029314`;
  AllState handlers `0x2023e30`–`0x2026b6c`; BossList `0x2030984`; top screen `0x200a158`.
- **Controllers:** `0x201ba24` (list/error chooser), `0x201c5d0` (DLList), `0x201c8e8`
  (NimError), `0x201d504` (DLDetail), `0x201db6c` (DLDetail result), `0x201dfa4` (progress
  dialog), `0x201e588` (detail result 4).
- **Dialogs:** confirm `0x201a498`, cleanup `0x201a97c`, callbacks `0x201a5f8`, `0x201a44c`,
  `0x201a7d0`; progress ctor `0x2017f60`, timer `0x20182d4`, callback `0x201835c`, result getter
  `0x20182b8`.
- **App:** entry `0x2033978`; arg parser `0x2032e78`; offline flag `0x2032e6c`; layout init
  `0x20331e4`; setup `0x202e994`; close `0x202e4ec`; transition helpers `0x20b39a0`, `0x20b3990`.

---

## 7. Messages read by DM (EU English `scope.msbt`)

[fact] Labels and text from the EU English archive (91 labels). Only labels used by the code
paths in these notes are listed; `\n` is a line break. Placeholders such as `\x0e` are dynamic
text fields inserted by the UI engine.

| Label | Text |
|---|---|
| `common_Btn_01` | OK |
| `common_Btn_02` | *empty* |
| `title_00` | Download Management |
| `title_01` | SpotPass List |
| `common_InternetState_01` | Connected to the internet |
| `common_InternetState_02` | Not connected to the internet |
| `Dlgcommon_Btn_01` | Delete |
| `Dlgcommon_Btn_02` | Cancel |
| `Dlgcommon_Btn_03` | Deactivate |
| `Dlgcommon_Btn_04` | Install |
| `Dlgcommon_Btn_05` | Cancel |
| `NimDlgcom_text_01` | You cannot activate downloads here at this time. Either the console is not connected to the internet, or the software you are currently using does not allow downloads while it is in use. |
| `NimDlgcom_text_02` | Really delete this download? |
| `NimDlgcom_text_08` | Deleting... This may take some time. Please do not turn off the power. |
| `NimDlgcom_text_09` | There is an error in the add-on content for this software. Please go to Data Management in System Settings and delete the add-on content, then download it again from Nintendo eShop or from within the software. |
| `NimDlgcom_text_10` | If you delete this download while it is installing, you will not be able to play this software until you reinstall it. Really delete this download? |
| `NimDlgcom_text_11` | The update data is corrupted. Please delete it. To update the software, return to the Wii U Menu, then start the software again. |
| `NimDlgcom_text_12` | The data is corrupted. Please delete it. Deleted add-on content and software data can be redownloaded from Nintendo eShop or from within the game. |
| `Nim_text_01` | You can check the download status of software and content here. Please do not disconnect or power off your USB storage device. |
| `Nim_text_03` | Current status: Downloads Active |
| `Nim_text_04` | Current status: `<dynamic placeholder>` |
| `Nim_text_05` | You can activate or deactivate downloads here. Downloads may be deactivated in some cases to ensure that games run smoothly. If downloads have been deactivated, they will be resumed when you return to the Wii U Menu. If you want to resume downloads immediately, please activate them from this screen. |
| `Nim_text_05_02` | Same text, but "when you restart the console" instead of "when you return to the Wii U Menu". |
| `Nim_text_06` | Activate downloads / Deactivate downloads |
| `Nim_text_07` | Check Software Update Environment |
| `Nim_text_08` | Checking update environment... Please wait. |
| `Nim_text_09` | The console is set up to receive software updates. If any software is out of date, start it to begin the update. |
| `Nim_text_10` | Support Code: `<placeholder>` |
| `Nim_text_12` | Software Update / Download Check |
| `Nim_text_14` | Check Download Environment |
| `Nim_text_15` | Checking download environment... Please wait. |
| `Nim_text_16` | Check complete. The download environment is up to date. |
| `Nim_OnOffBtn_01` | Activate Downloads |
| `Nim_OnOffBtn_02` | Deactivate Downloads |
| `Nim_State_01` | Download complete |
| `Nim_State_02` | Downloading |
| `Nim_State_03` | Error |
| `Nim_State_04` | Pending |
| `Nim_State_05` | Paused |
| `Nim_State_06` | Installing |
| `Nim_State_07` | Installed |
| `Nim__Title_00` | System Update |
| `Nim_Type_01` | (Update Data) |
| `Nim_Type_02` | (Add-on Content) |
| `Nim_Type_03` | (Demo Version) |
| `Nim_Per_01` | `<percent placeholder>` |
| `Nim_Time_01` | Time remaining: |
| `Nim_Time_02_01` | Estimating... |
| `Nim_Time_03` | Under 1 min. |
| `Nim_Detail_04` | USB storage device |
| `Nim_Detail_05` | System memory |
| `Nim_Detail_Btn_02` | View Error Details |
| `Nim_Detail_Btn_03` | Install |
| `Nim_Detail_Btn_04` | Delete |
| `Nim_Detail_Btn_05` | Download First |
| `Nim_Detail_text_01` | To finish installing this update, you must restart the console. |
| `Nim_Detail_text_02` | To finish installing this update, you must close the software and return to the Wii U Menu. |
| `Nim_Detail_text_05` | To finish installing this update, you must start the software to be updated from the Wii U Menu. |
| `Nim_Detail_text_07` | The software has been installed. You can start it from the Wii U Menu. |
| `Nim_Error_text_01` | You have no current downloads. |
| `Nim_Auto_Btn_00` | Power Down After Completing Downloads |
| `Boss_Btn_01` | SpotPass List |
| `Boss_text_01` | Here you can see which software titles have SpotPass activated, and deactivate SpotPass for individual titles. |
| `Boss_text_02` | Could not get title information |
| `Boss__Error_text_01` | SpotPass is not currently activated for any software. If you would like to use SpotPass for a certain software title, activate it from within that title. |
| `BossDlgcom_text_01` | This will deactivate SpotPass for this software. |
| `BossDlgcom_text_02` | Deactivating... This may take some time. Please do not turn off the power. |

[fact] Notes on labels:

- `title_01` exists in the message file. Code in DLList/DLDetail does not look up `title_01`;
  the top screen (`NimTitle_00`) uses `title_00`.
- Several labels are empty in the EU English file (`NimDlgcom_text_03`–`06`, `Nim_text_02`,
  `Nim_text_11`, `Nim_text_13`, `NimState_08`, `Nim_Detail_01`–`03`, `Nim_Detail_06`,
  `Nim_Detail_text_06`, `Nim_Error_text_02`, `Nim_Auto_text_01/02`, `Boss_text_03`). The code
  references some of them; the UI may insert text at runtime or leave them blank.
- `Nim_Detail_02_01`–`Nim_Detail_02_04`, `Nim_Detail_03`, `Nim_Detail_04`, `Nim_Time_02`, etc.
  are formatting fragments used by the UI helpers.

---

## 8. Open points and things not proven

These are the limits of Phase 1. They are marked so Phase 2 does not have to re-discover them.

1. **Transition modes 2 and 3** (`DAT_1004ae34`): modes 2 and 3 are sent from both DLList and
   NimError corner buttons; their engine destination (`0x20c1c2c` and `DAT_1004ae3c`) was not
   traced. [inference] 3 = leave/close, 2 = SpotPass list. Verify on console.
2. **DLList state 2 path**: `0x201c5d0` has a state 2 branch that installs callback `0x201cae4`
   (AllState object). No button in DLList was found that sets state 2; it may be set by the
   list's logic or by an input not yet traced. On NimError, `L_BtnAllState_00` is the expected
   trigger. Check this before hooking the settings flow.
3. **DLDetail button `+0x23`**: created by `FUN_020079a4` rather than a layout pane. It sets
   detail result 1 and rebuilds the list/error screen. Its visible name/hotkey is not proven.
   [inference] It is the back/cancel control.
4. **"Download First" result 4**: `0x201e588` calls manager `+0x6c` with the item and then
   `0x200b558c`/`0x200b5610`; the next screen/process was not traced. It may return to the
   parent app or start a different flow.
5. **Delete progress result handling** (`0x201835c`, `0x200b9818`, `0x200b99ac`): these UI
   engine helpers were not traced into their screen transitions. The NIM part is clear
   (manager `+0x54` then polling `+0x5c` and reading `+0x64`).
6. **Item `+0x112` semantics**: it gates the occupied-size task and is cleared on
   `CheckStorageStatus` failure. The default is 1 (set in the item constructor). Whether it also
   means "size known" in every path is [inference].
7. **`info+0x00` vs `item+0x08`**: `info+0x00` (8 bytes) goes to `item+0x00`/`+0x04`, while
   `item+0x08`/`+0x0c` come from `ListTitlePackagesStatically`. Both are 8-byte title/package
   identifiers. The exact field names (title ID vs package ID) come from the plan/Cemu layout;
   DM itself only passes `item+0x08`/`+0x0c` to NIM unregister/size/IDBE calls. [fact: call
   sites; inference: names].
8. **`BossList` / SpotPass**: only constructors, table addresses and layout labels were read.
   Button map and `nn_boss` calls are open.
9. **`NimAuto` / "Power Down After Completing Downloads"**: layout and label exist; the code
   path that handles it was not traced.
10. **Check-update/support-code screens**: identified as screens outside the DM manager; exact
    button map and `DAT_10019710`/`DAT_10019714` methods were not fully traced.
11. **`0x200027d8`**: called before list load/remove/refresh/unregister; body not traced line
    by line.
12. **`0x201e588`/`0x201e8c0` controller flow**: the destination of the transition after
    result 4 was not traced.
13. **No console test**: none of the above was observed on the console. Phase 2 must verify
    the button call chains with hooks or logs.

---

## 9. What Phase 1 answered

[fact] For the plan's Q2 ("can we change what DM shows and does?"):

- DM is a **front end for the NIM task list**, with no download/install logic of its own.
- The task list comes from `GetNumTitlePackages` → `ListTitlePackagesStatically` →
  `GetTitlePackageInfos`; icons/titles come from `GetIconDatabaseEntries`; sizes come from
  `GetTitlePackageOccupiedSizes`/`CheckStorageStatus`; delete uses `UnregisterTitlePackageTask`
  (plus `UnregisterAutoUpdate`); scheduling uses
  `SuspendUserTaskScheduling`/`ResumeUserTaskScheduling`; reschedule uses
  `RequestReschedule`.
- The **Settings screen** is the only place that changes scheduling:
  `L_BtnBasicText_00` (OK) → `setSched(byte panel+0x138)` → `Resume`/`Suspend`.
- The **Delete** flow is the only place that unregisters a task: DLDetail
  `L_BtnDelete_00` → confirm dialog → delete-progress dialog (ctor `0x2017f60`) → manager
  `+0x54`.
- The **list** is rebuilt from NIM data; no local task creation exists in DM.

[fact] The Phase 1 deliverable is this file. Phase 2 (console trace) is the next step in the
plan; this work does not start it.
