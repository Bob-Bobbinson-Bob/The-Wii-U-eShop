# IOSU NIM reverse engineering notes (105-0229 / EC_CONNECT)

Status: work in progress (2026-12-27, after console run 17). The blocker is inside IOSU NIM
(IOS-NIM-BOSS, ARM) in `fw.img`, not in `nn_nim.rpl` (that is only the client for `/dev/nim`).
This file keeps the working addresses and facts so the NIM image work can continue.

## Firmware image and offsets

- `wiiudumps/fw.img` header 0x200 (ancast), AES-128-CBC, key `otp.bin[0x90:0xA0]`, IV zero.
  Decrypted body: `/tmp/fw_body_dec.bin` (0xdfd000 bytes). `otp.bin` is console-private: never
  commit, upload or print it.
- The NIM ELF starts at body offset 0x604. `p_offset` in the program headers is ELF-relative, so
  **true body offset = 0x604 + p_offset**. All older notes with "old" addresses were shifted by
  0x604; **true VA = old VA - 0x604**. The corrected standalone ELF is `/tmp/iosu_nim_fixed.elf`
  and the Ghidra project `/tmp/ghidra_iosu_nim_fixed/nimproj`;
  `/tmp/ghidra_iosu_nim` and `/tmp/iosu_nim.elf` are the wrong (shifted) ones.
- Segments used here: text 0xE2000000 (p_offset 0x95c3d0, 0x2651e0), rodata 0xE2280000
  (p_offset 0xbc15b0, 0x48934), data 0xE22C9000 / 0xE22CA000, bss 0xE22CB000 (size 0x3fd9f0).
- Read a VA: `body[0x604 + p_offset + (VA - p_vaddr)]` (scripts in `/tmp/ghidra_scripts/`,
  outputs in `/tmp/nim_out/`).
- NIM global state base is the fixed bss address 0xE22F7000 (the ARM static base, `sb`).

## NIM IPC dispatch and the register call

- `nn_nim` client: `RegisterTitlePackageTask` (`nn_nim.rpl` 0x2011d44) builds a 0x18-byte
  `TitlePackageTaskConfig`, an 8-byte value and a 0x200-byte buffer and sends them in one
  `IOS_Ioctlv` request (client uses no other IOS call; its single `IOS_Ioctlv` import is called
  with command 0). It copies 8 result bytes back and returns the raw result; it does not map
  0xC0500000 errors.
- IOSU handler table at NIM base + 0x90b8 = 0xE23000B8 (32 slots of {cmd, handler}, registered by
  `FUN_e2206ed8`, lookup loop at 0xE2206E8C). `FUN_e2000138` registers (outer command ->
  handler): 1 e2007f98, 2 e2007ae0, 3 e20065b4, 4 e200b76c, 5 e200b748, 6 e2003138,
  **7 e2009074**, 8 e2008cb8, 9 e200886c, 10 e2008690, 0xb e2008530, 0xc e20030d8, 0xd e20081b0,
  0xe e2003074, 0xf e20073e0, 0x10 e2009e18, 0x11 e20072cc, 0x12 e2007194.
- `FUN_e2009074(param_1, param_2, vecdesc)` is the sub-command dispatcher (outer command 7).
  `vecdesc[0]=in ptr, [1]=in len, [2]=out ptr, [3]=out len`. The source of `param_2` (how the
  outer framework turns the client request into a sub-command 0..0x13) is still open.
  - Sub-command 2: `(*DAT_e2009d78)()` (0xE200134C) then `FUN_e2048e18(&local, *0xE230D024)` with
    `*0xE230D024 = 0xE2308644` (the EC manager global). Chain:
    `e2048e18 -> e202d0bc -> e204726c -> e21d68e0 -> e21d68d8`, which returns **-4069** when
    `*(char*)(ECobj + 0x3ea) == 0` (`ECobj = *(u32*)0xE23086A4` via `FUN_e21d4da4`). Wrapper
    `FUN_e203dfe0` does the same through `FUN_e21d68d8`. Then `FUN_e204fa20(-4069)` gives
    `0xC0507280`.
  - Sub-command 9 (presumed register handler: its input layout is the 0x18 config + 8 bytes +
    0x200 buffer that the client sends; how the outer framework derives `param_2` is still open):
    `(*DAT_e2009de4)(param_3)` = `FUN_e2008eac`: checks in len >= 0x20 and out len >= 8, copies
    the 0x18 config from in[0..0x17] and 8 bytes from in+0x18 (not used later), parses the 0x200
    buffer, then calls `FUN_e20155d8(out, *0xE230D030 = ctx, cfg, buf)`.
- `FUN_e20155d8` (corrected; old e2015bdc) flow:
  1. `FUN_e20128c0(ctx)` -> slot count; `> 0x3f` -> `0xA050E100`.
  2. `FUN_e20123e4(ctx, tid)` -> duplicate task -> `0xC0512380` (105-0583).
  3. `FUN_e2018eec(view, config, ctx[0x24])`; `FUN_e2019c3c(view, 0)`:
     - `FUN_e2018ef4`: calls `obj->vtable[0x0c](obj, &flag, config+0x0f, tid)` (the "device"
       byte), returns its negative result; for config byte +0x0e == 1/2 it also calls
       `vtable[0x14](obj, &version, ...)`; type 0 requires `flag == 0`.
       Error constants here: `0xC0504680` (105-0141), `0xC0512D80`, `0xC0512C80` (105-0601),
       `0xC0512D00`, `0xC0512E00`.
     - `FUN_e201904c`: config+0x0c == 2 or arg 0 -> ok else `0xC0512E80`.
     - `FUN_e2019074`: returns `0xA050E300` when param >= 0x801.
     - `FUN_e2019088`: for titleType 2 and config+0x0e in 1..2 calls `vtable[0x1c]`; flag != 0
       -> `0xC0512F00`.
  4. `FUN_e201c214(ctx + 0x144, pair)`: `*(ctx+0x144)` is an object pointer (run 13: 0xE230CC1C,
     vtable 0xE2280F0C); methods +0x0c = 0xE20134E8 (get pair) and +0x08 = 0xE2013504 (set pair)
     are plain get/set of the 8-byte pair at `ctx+0x134`; the only error is `0xC0504A80`
     (count limit 0x3ff). `ctx+0x13c` also holds the vtable address 0xE2280F0C (inline object).
  5. `FUN_e2028520(ctx[0x5a], ...)` -> allocates a 0x78-byte task helper; `0xA050D080` on OOM.
  6. Builds the 0x478-byte task object (vtable 0xE22814b0, TitlePackageTask), `FUN_e201deec(...)`,
     `FUN_e200f0e8` (always 0), `FUN_e201c540`, `FUN_e201c534`, `FUN_e2012850` (64 slots at
     `ctx+0x28`, full -> `0xA050E100`), then `FUN_e2013158(ctx, 0)`:
     `FUN_e2023ab4(ctx+0x128, 0)` -> `vtable[0x28]` = `FUN_e20240a0` ->
     `FUN_e203fa38` (calls `FUN_e21f6474(*0xE2384D18, ...)`, maps with `FUN_e220722c`), XML build
     and `FUN_e21fc910`; then `FUN_e2013138` -> `FUN_e2040940(*0xE2384D18, DAT_e2013154)` ->
     `FUN_e21faea4` -> mapper `FUN_e204fc88`.
  - All fixed error constants in this path were checked: none is `0xC0507280`. The mapper
    tables (`e20573ec`, `e2053064`, `e2052aa4`, `e204ff68`, `e204fc88`, `e220722c`,
    `e207651c`) contain no `0xC0507280` either. The direct-call graph from `e20155d8`
    (275 direct-call functions; 342 when literal function-pointer edges are included) contains no
    FA20 wrapper and no EC library function.
- `FUN_e2009074` is reached only from the outer table (handler 7); `FUN_e2048e18` is called only
  from its sub-command 2; `FUN_e204726c` only from `e202d0bc`; `FUN_e21d68e0` only from
  `e204726c`.
- Result writer: `FUN_e20778a0` (8-byte `nn::Result`). It maps class-4 inputs through
  `FUN_e207651c` (outputs 0xE056xxxx only); other values are written raw.

## Error mapping (EC library -> NIM)

- EC error mapper: `FUN_e204fa20`. **`-4069` (`0xFFFFF01B`) -> `0xC0507280`** through the
  literal at `0xE204FC6C` (rodata in text); `DAT_e204fc00 = -4019` and
  `DAT_e204fc00 - 0x32 = -4069`. `0xC0507280` has no other occurrence in the image.
  The older note "-4054 (0xFFFFF03A) -> 0xC0507280" was wrong: -4054 is `0xFFFFF02A`;
  `0xFFFFF03A` is -4038. -4069 is `0xFFFFF01B`.
- `FUN_e204fa20(0)` returns `0x500000`, not 0. Writing 0 at `0xE204FC6C` makes
  `FUN_e204fa20(-4069)` return 0; the EC wrappers then take their success branch
  (`FUN_e20778a0` overwrites both words, so the result written is `{0, 0}`), so the EC library
  error becomes a success result everywhere. This also masks any other NIM EC operation that
  returns -4069 until reboot.
- A second mapper `FUN_e204fc88` maps 0xFFFCFFDD..0xFFFCFFFD -> 0xE055Exxx (default 0xE055EE00).
- EC wrappers (map the EC library result): 0xE203D8E4..0xE20482F4 (32 functions, called from
  0xE202B398..0xE202D748). They call the EC library (0xE21D0000..0xE21EFFFF; strings: "ec is not
  initialized", "nup is not initialized", "nup.Connect ignoring %d %d ...", "GetAccountStatus",
  "DownloadExpressETicket", "EcsURL", "IasURL", ...) and then `FUN_e204fa20` (= true 0xE204FA20)
  as `r = FA20(err); if (r < 0) error else result {r, 0}` (0 = success).
- EC library `-4069` sites (true): e21d68d8/e21d68e0 (flag `*(char*)(ECobj+0x3ea) == 0`) and the
  other commands with the same flag; the EC object is stored at `*(u32*)0xE23086A4` and lives
  under the EC manager global `0xE2308644` (initialised by `FUN_e2049128` from NIM start).
- `nup` interface (NIM side): 18-stub table 0xE22801E8 (stubs 0xE2000cdc..0xE2000948 ->
  level-B 0xE202bbf0..0xE202b464 -> EC wrappers). The NnNup object is at
  `0xE22F7000 + 0x11578`; it is built inline by the start routine 0xE2005c68 at
  0xE2005ef8..0xE2005f5c (ec context at +0x58, nup context at +0x18). While it is set up, 0xE22801E8
  is stored, then the final vtable 0xE2280268 (18 entries that are all `e2260100`, i.e. `b .`
  pure-virtual traps). `FUN_e2004aa0` / `FUN_e2004b10` are the constructor and the destructor
  pair of this class (same base/derived vtable pair). The dispatcher commands 4 / 5 / 0x10 call
  its methods.

## State object (ctx = 0xE22F7000 + 0x15ae0 = 0xE230CAE0)

- Constructed by `FUN_e2015b74`: initializes +0x04..+0x18c, sets up property objects at
  +0x13c (vtable 0xE2280f0c) / +0x150 (vtable 0xE2280edc) / +0x158 (vtable 0xE2280ebc)
  and task-list object at +0x128 (`FUN_e2024594`), zeroes the 64-slot task array at +0x28.
- Known fields used by the register path: [5]+0x14, [6]+0x18, [7]+0x1c, [8]+0x20, [9]+0x24,
  [0x4a]+0x128, [0x51]+0x144, [0x56]+0x158, [0x5a]+0x168, [0x5b]+0x16c, [0x62]+0x188.
- `ctx[0x24]` is a runtime object (run 13: 0xE230CFA0, vtable 0xE2280C6C), not written by the
  constructor. Its methods +0x0c (flag for device/title) and +0x14 (version) are called by
  `FUN_e2018ef4`, +0x1c by `FUN_e2019088`.

## Console run 13 probe result (build `6fc1bd0b9b319ff13fd0da2281c6ee63`)

Diag lines (`wiiu/wiiu-eshop/wiiu-eshop-diag.txt`, 22:07:13): `nn_nim Initialize -> 0`, config logged,
`RegisterTitlePackageTask -> 0xc0507280 code=1050229` 12 s after config, Finalize done, probes
all `+`.

- `ctx = 0xE230CAE0`; fields: [0]=0xE2308578 (NnNup interface), +0x14=0xE2308234,
  +0x18=0xE2308284, +0x1c=0xE230CCD8, +0x20=0xE230CFAC, +0x24=0xE230CFA0, +0x128=vtable
  0xE2281AE8 (inline object), +0x13c=vtable 0xE2280F0C (inline object), +0x140=0xE230CC14,
  +0x144=0xE230CC1C, +0x148=0x67414141, +0x150=0xE2280EDC (vtable), +0x158=0xE2280EBC
  (vtable), +0x168=0xE22CF020, +0x16c=0xE22CF060, +0x188=0.
- `ctx[0x24]` object at 0xE230CFA0, vtable 0xE2280C6C:
  +0 e2011bf0, +4 e2011f68, +8 e2011d28, +0xc **e2011fcc**, +0x10 e2011e08, +0x14 e2011e94,
  +0x18 e2011d98, +0x1c e2012244. For title type 0 `FUN_e2018ef4` calls e2011fcc; it goes
  `e2011fcc -> e2011c70 -> e2044aa0` (`FUN_e224ea2c` + mapper `FUN_e20573ec`, only 0xE05xxxx).
- Object behind `ctx+0x144` (0xE230CC1C), vtable 0xE2280F0C: +0 e2012594, +4 e20139bc,
  +8 e2013504, +0xc e20134e8, +0x10 00000000, +0x14 00000000, +0x18 e2012574, +0x1c e2012564.
- NnNup object at 0xE2308578 (0xE22F7000+0x11578), vtable 0xE22801E8: +0 e2004aa0, +4 e2004b10,
  +8 e2000cdc, +0xc e2000c94, +0x10 e2000c68, +0x14 e2000c3c, +0x18 e2000c10, +0x1c e2000be4.

So the static register path does not reach `FUN_e204fa20`; the returned `0xC0507280` must come
from another route (an indirect call, or the request reaches another sub-command such as
sub-command 2, which does lead to FA20(-4069)). Run 14 tests this dynamically.

## Run 14 plan (build after run 13)

Before `api.reg`, `src/nus/nus_system.cpp` writes 0 over the single literal at 0xE204FC6C
(read back and log `nus-system: ec map patch at e204fc6c: old=... new=... ok=...`). If
`FA20(-4069)` is the source of the error, the register result changes (risk: the patch is
global until reboot, so every NIM EC operation that returns -4069 reports success, which may
hide a real EC failure in later download or install steps):
- 0 / success: the EC_CONNECT error was the last gate; the task should be added to the Download
  Management (watch the next NIM errors: 105-0955, 105-3683, 105-1017, 105-0583);
- another negative code: the register call got further and stopped at a different check;
- the same 0xC0507280: the value does not come from this literal; look at the indirect call
  sites (`/tmp/nim_out/ind.txt`, `ind2.txt`) and the outer sub-command source.

## Console run 14 result (build `e5718801d5f4165d402093bfc39ceb84`)

The note (`wiiu/wiiu-eshop/wiiu-eshop-note.txt`, `time: 01:07:00`) says `err: sys-refused`,
`msg: Download Management refused it: 105-3543`. The EC patch worked: the `105-0229` answer is
gone and the call got past the EC gate. The diag copy was lost: `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` is the
next boot's menu-start file (01:08:13, two lines), written by `save_eshop_files()` before the
card was read. So the `ec map patch ...` and `RegisterTitlePackageTask ...` lines were not
captured; the raw value `0xE056EB80` is inferred from the 105-3543 code (its one source in NIM
is below). Fixed in run 15.

- `105-3543` = `BOSS_TASK_INVALID_TASKRECORD_VALUE`. `nn_nim::GetErrorCode` (0x020090D4) maps
  raw `0xE056EB80` to `1050000 + ((raw & 0xFFFFF) >> 7)` when `(raw & 0x1FF00000) == 0x500000`.
  Names in image rodata: `0xE22BE7D8 BOSS_TASK_TR_UNKNOWN`, `0xE22BE7F0 BOSS_TASK_TR_SUCCESS`,
  `0xE22BE808 BOSS_TASK_INVALID_TASKRECORD_VALUE`, `0xE22BE82C BOSS_TASK_TR_LIBRARY_NOT_INITIALIZE`.
- Raw `0xE056EB80` has one source in the NIM image: the result-word table entry at `0xE20529F8`
  (table `0xE20529EC` default `0xE0570180`; case k -> `0xE20529F0 + 4k`: case 0 `0xE056EA80`,
  case 1 `0xE056EB00`, case 2 `0xE056EB80`). `FUN_e20527bc(k)` is that switch.
- Caller chain of the table: `FUN_e20527bc` <- `FUN_e2037554` <- `FUN_e2037584` <- `FUN_e20375b4`
  <- `FUN_e2035f50` and `FUN_e2066324` (no data-pointer refs). In `FUN_e2035f50` /
  `FUN_e2066324`: `FUN_e20f0844(&res, handle, 0)`; high16 == 1 success, high16 == 9 error
  constant, else `FUN_e20375b4(&out, &res)` -> `FUN_e20778a0(out, mapped, sub)`; callers treat
  `< 0` as failure. `FUN_e2037584(*p)`: `p[0] == 10` -> `FUN_e2037574`, `p[0] == 0xb` ->
  `FUN_e2037564`, else `FUN_e2037554` -> `FUN_e20527bc(p[0])`.
- The BOSS chain is not in the direct-call reach from the register handler `FUN_e20155d8`
  (342 functions); the register path reaches BOSS through virtual calls (not yet traced). Which
  BOSS operation produced status 2, and why the task record is invalid, is not proven.

## Run 15 build (2026-12-27, build `1e1ee796eadb5c70159c0665f57d7f4f`, 7,247,961 bytes; not console-tested yet)

Before `api.reg`, the handoff also writes 0 over the table entry at `0xE20529F8` (helper
`iosu_patch_word_zero()`: read, check old == `0xE056EB80`, write 0, read back; diag line
`nus-system: boss record map patch at e20529f8: old=... new=... ok=...`). A second handoff in
the same boot finds 0 and logs `ok=1` (already patched). The EC patch uses the same helper. BOSS
status 2 then maps to 0 (success) in `FUN_e20375b4` and its async callers. Risks and outcome:
- another negative code: the BOSS refusal was the next gate after EC; the new code names the
  next check;
- success: the task is added to the Download Management (watch the next NIM errors: 105-0955,
  105-3683, 105-1017, 105-0583);
- the patch is global until reboot, like the EC patch: every BOSS status-2 mapping then reports
  success, which may hide a real task-record failure in later download or install steps.
Also fixed: `save_eshop_files()` in `src/main.cpp` now returns when `g_runs == 0` (no eShop
session in this boot), so the Menu-start diag text no longer overwrites the diag file of the
last session. New 105-3543 note text (`sys-refused`: `105-3543 the Download Management task
record check failed`).

## Console run 15 result (build `1e1ee796eadb5c70159c0665f57d7f4f`)

Diag (`wiiu/wiiu-eshop/wiiu-eshop-diag.txt`, 3305 bytes, kept this time: `save_eshop_files()` no longer
overwrites it at Menu start):
- `nus-system: ec map patch at e204fc6c: old=c0507280 new=00000000 ok=1`
- `nus-system: boss record map patch at e20529f8: old=e056eb80 new=00000000 ok=1`
- `nus-system: RegisterTitlePackageTask -> 0xe0573980 code=1053699` (11:14:42 -> 11:15:16,
  34 s).
Note: `err: sys-refused`, `msg: Download Management refused it: 105-3699`. Both patches worked;
the register call got past the EC gate and the BOSS task-record check.

- `105-3699` = `MCP_ES_ERROR_EXT_NO_EXISTS`. The name table in NIM (text literal pools, groups
  `{u32 low_code = n << 7; u32 name_ptr[]}`; e.g. 105-1017 `0x1FC80` -> `IDBE_FAILED_TO_DOWNLOAD`,
  105-3543 `0x6EB80` -> `BOSS_TASK_INVALID_TASKRECORD_VALUE`) has the group `0x00073980` at
  `0xE221B7D8`: `MCP_ES_ERROR_EXT_NO_EXISTS`, `MCP_ES_ERROR_EXT_FAIL`, `MCP_ES_ERROR_EXT_EXISTS`,
  `MCP_ES_ERROR_INIT` (105-3699..3702). `0xE0573980` -> `1050000 + ((0xE0573980 & 0xFFFFF) >> 7)`
  = 105-3699.
- Raw `0xE0573980` has one source in the NIM image: the result pool word at `0xE2053018`. It is
  loaded by the stub at `0xE2052EF0` (`ldr r0, [pc, #...]`) of the switch mapper `FUN_e2052AA4`:
  `add r0, r0, #0xC7; cmp r0, #0xC6; ldrls pc, [pc, r0, lsl #2]; b 0xE2052F08`, jump table
  0xC7 entries at `0xE2052AB4`. Case index `0x61` (arg `-102` = `0xFFFFFF9A`) jumps to that stub.
  The stubs `0xE2052DD0..0xE2052F80` load the pool `0xE2052F88..0xE2053060` (55 words, all
  `0xE057xxxx`, `0xE0573080..0xE0579700`; one per case).
- The mapper is called only from the result normalizer `FUN_e20573EC` (`push {r4, lr}; mov r4,
  r0; bl 0xE2053064; ...`): first it calls the other mapper `FUN_e2053064` (range `-0x7E0..-0x7D0`,
  default `0xE0574480` for -102), then the range gate `0x7447F < r <= 0x744FF` passes (literals
  at `0xE205752C` and `0xE2057530`), then it calls `FUN_e2052AA4(-102)` (BL at `0xE2057478`).
  With the word 0 it falls to `0xE20574AC` and calls `FUN_e2052AA4(-102)` again (BL at
  `0xE20574B0`), which now returns 0, so the normalizer returns 0 (success). The normalizer is
  called from 40 places: `0xE2044244..0xE2045980` (wrappers that call a library function and
  normalize a non-zero result) and `0xE2056FD0`. The internal `-102` is not a literal in the
  image (no `0xFFFFFF9A`, no `mvn #0x65`); which inner call returned it is not proven.

## Run 16 build (2026-12-27, build `e0c4fd28779d18829a4b4e2106122c87`, 7,247,851 bytes; not console-tested yet)

Before `api.reg`, the handoff now also writes 0 over `0xE2053018` (helper
`iosu_patch_word_zero()`; old must be `0xE0573980`; diag line
`nus-system: mcp es map patch at e2053018: old=... new=... ok=...`), so the mapper's case
`-102` returns 0 (success). The EC and BOSS patches stay. Risks and outcome:
- another result code: the next check names the next gate (look the code up in the name table
  as above);
- success: the task is added to the Download Management; watch the DM list and the next NIM
  errors;
- the patch is global until reboot (like the other two) and masks the MCP ES result, not its
  cause. `MCP_ES_ERROR_EXT_NO_EXISTS` may mean that an earlier masked step (EC/BOSS) skipped
  some state that MCP ES expects; if so, the register call can keep failing with new codes.

## Console run 16 result (build `e0c4fd28779d18829a4b4e2106122c87`)

Diag (`wiiu/wiiu-eshop/wiiu-eshop-diag.txt`, 3391 bytes, kept):
- `nus-system: ec map patch at e204fc6c: old=c0507280 new=00000000 ok=1`
- `nus-system: boss record map patch at e20529f8: old=e056eb80 new=00000000 ok=1`
- `nus-system: mcp es map patch at e2053018: old=e0573980 new=00000000 ok=1`
- `nus-system: RegisterTitlePackageTask -> 0xe055e200 code=1053012` (11:41:47 -> 11:42:11,
  24 s).
Note: `err: sys-refused`, `msg: Download Management refused it: 105-3012`. All three patches
worked; the register call got past the EC, BOSS task-record and MCP ES checks.

- `105-3012` = raw `0xE055E200`. Two name table groups share the header `0x5E200`
  (`(1053012 - 1050000) << 7`): `0xE220F610` -> `FS_STATUS_PERMISSION_ERROR`, `FS_STATUS_END`
  (105-3012, 105-3013) and `0xE22110D4` -> `ACP_INITIALIZE_ERROR`, `ACT_INITIALIZE_ERROR`,
  `DDL_INVALID_SIGNATURE`, `CORE_INVALID_LOCK_STATE`, `CORE_UNDEFINED`. Which group belongs to
  this raw class, and so the name, is not proven.
- Raw `0xE055E200` has three hits in the NIM image, all in text:
  - `0xE2013398`: literal of `FUN_e2013258`. That function reads a stored result
    (`FUN_e201f7b4(&tmp)`); when the stored value has `(raw & 0x1FF00000) == 0x500000` and its
    low 20 bits are in `(0x5E1FF, 0x5E27F]`, it maps its argument through
    `FUN_e21f6474(*(0xE2384D18), arg, sp)` + `FUN_e220722c`; when that mapped result has
    `(raw & 0x1FF00000) == 0x400000` and low bits in `[0x3900, 0x3980)` it returns `0xE055E200`
    (literal `0xE2013398`), else the mapped (or stored) result. Its only caller is
    `FUN_e201339C` (BL at `0xE20133B0`, `0xE2013440`), called only from `0xE20164E0`.
  - `0xE203B5CC`: literal compared in `FUN_e203B3BC` (`== 0xE055E200` -> continue, `< 0` ->
    error): a consumer, not a source.
  - `0xE204FF04`: literal of the FSA/FS status mapper `FUN_e204fc88`, loaded at `0xE204FD80`
    (`ldreq r0, [pc, #0x17c]`) when the input equals the literal at `0xE204FF00`
    (`0xFFFCFFE9`): `FUN_e204fc88(0xFFFCFFE9) = 0xE055E200` (default `0xE204FEF8` =
    `0xE055EE00`). The mapper turns `0xFFFCFFxx` status codes into `0xE055Exxx` results (pool
    outputs: 105-3001..105-3036).
- Register path: `FUN_e20155d8` calls `FUN_e2013158` at `0xE2015AF4`; a negative result is passed
  to `FUN_e20778a0(sl, result, r8)` and becomes the register answer (the success path stores -1
  and goes on to the next step). `FUN_e2013158` calls `FUN_e201bfc4(sp)`, then
  `FUN_e2023ab4(ctx+0x128, 0)`; when that is non-negative and its second argument is 0 it calls
  `FUN_e2013138` (`FUN_e201c000(sp)` runs before every return). `FUN_e2013138` calls
  `FUN_e20401d8()` (returns `*(0xE2384D18)`) and `FUN_e2040940(obj, 0xE2280860)` where
  `0xE2280860` = `"/vol/storage_mlc01/usr/save/system/nim/title"`; a non-negative result becomes
  0, else the result is returned.
- `FUN_e2040940` locks a mutex, calls `FUN_e21faea4(obj[0], path)` at `0xE2040974`; if the
  result is negative it maps it through `FUN_e204fc88` at `0xE2040A0C` and returns that.
  `FUN_e21faea4` builds a request in a heap buffer (path copied at `buf+4`; bytes
  `buf+0x7e3..0x7ea` = `00 00 00 1e` and the 4 bytes of the first argument), calls the syscall
  stub at `0xE226059C` (`udf #0x380`) and passes its result to `FUN_e21f6094`. That function
  sees a negative result of class 3 with code -23 (`r2 = 0xFFFFFFE9`) and returns
  `r2 - 0x30000 = 0xFFFCFFE9`. So `FUN_e204fc88(0xFFFCFFE9) = 0xE055E200` is the register
  answer. Which inner operation returns that result, and why, is not proven.

## Run 17 build (2026-12-27, build `a6c980aeb415d60ed6df39a2e683be4e`, 7,247,901 bytes; not console-tested yet)

Before `api.reg`, the handoff now also writes 0 over `0xE204FF04` (helper
`iosu_patch_word_zero()`; old must be `0xE055E200`; diag line
`nus-system: fs map patch at e204ff04: old=... new=... ok=...`), so `FUN_e204fc88(0xFFFCFFE9)`
returns 0 (success) at every call site, and `FUN_e2040940` returns 0. The EC, BOSS and MCP ES
patches stay. Risks and outcome:
- another result code: the next check names the next gate;
- success: the task is added to the Download Management; watch the DM list and the next NIM
  errors;
- the patch is global until reboot (like the other three) and masks the FS-status result, not
  its cause. `0xE2013398` (the `FUN_e2013258` literal) stays unchanged: that path is not in the
  register call traced so far. If `105-3012` stays in run 17, the value came from another
  source; the next thing to check is that canonicalizer.

## Console run 17 result (build `a6c980aeb415d60ed6df39a2e683be4e`)

The register call succeeded: the note (`wiiu/wiiu-eshop/wiiu-eshop-note.txt`, `time: 12:15:00`) says
`err: (none)`, `msg: added to the Download Management (existing ticket)`. The title showed up in
the Download Management list. Nothing was downloaded or installed.

- The diag text of this session is lost: the next eShop session (12:15:56, instance 3) reset
  the diag text (`diag_reset()`), and its lines then replaced `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` (1353
  bytes). So the four `map patch ... ok=1` lines and the register line of run 17 are not
  captured; the success note is the proof that the register call answered 0.
- The diag now on the card shows a remove attempt: `nus-system: remove 00050000101ca800 from
  the Download Management` (12:16:14), `nus-system: nn_nim Initialize -> 0000000000`, then
  nothing. The store's remove request (`/nus/system?tid=...&remove=1`) has a 15 s timeout in
  the JS (`nusSystemRemove` in `shop/ninja/js/eshop.js`) and the eShop closed at 12:16:30
  (log: `Wii U Menu regained focus: applet closed (instance 3 -> 4)`): most likely the remove
  timed out. The `nus-system: N packages, list=... infos=...` line was never written, so the
  remove blocked inside `GetNumTitlePackages`, `ListTitlePackagesStatically` or
  `GetTitlePackageInfos` (or crashed there).
- Log timeline: 12:15:00 success note; 12:15:23 eShop closed (instance 1 -> 2); 12:15:45 an
  applet closed (instance 2 -> 3; most likely the Download Management applet, where the title
  was seen); 12:15:56 eShop opened (instance 3); 12:16:14 remove; 12:16:30 eShop closed (3 ->
  4); 12:17:05 the console / Wii U Menu started again (the same startup lines as 12:13:55; no
  eShop session followed). The trace file has one line: `[12:16:21.069] A
  /vol/save/8000000d/psv.bin srv=0 inst=3`.
- The Download Management applet loads its list with `GetNumTitlePackages` /
  `ListTitlePackagesStatically` / `GetTitlePackageInfos` and calls `GetTitlePackageInfos` every
  100 ms (`docs/DM_SCOPE_NOTES.md` 3.3). The title was seen in that list, so NIM most likely
  answered these calls then. Whether NIM still answers later, and the task state NIM has
  (TitlePackageInfo +0x48: 0 Pending, 1 Downloading, 2 Download complete, 3 Pending,
  4 Installing, 5 Installed, 6/7 Error; +0x40 ResultError), is not known: run 18 logs it.
- The nn_nim client functions build the request and wait for the reply inside `IOS_Ioctlv`
  (helper `0x201688C`, trampoline `0x2020150`); the client path has no timeout of its own, so a
  NIM that does not answer blocks the calling thread. `nn::nim::Initialize` / `Finalize` take a
  lock at client address `0x100121A0` and change a refcount at `0x10001C4C`; Initialize runs
  setup `0x200810C` when the count is 0, Finalize runs `0x200819C` when it reaches 0.

## Run 18 build (2026-12-27, build `2ec78b948823b0d4651ff0409aa7a020`, 7,249,192 bytes; not console-tested yet)

The four result masks are unchanged. This build adds diagnostics for the time after a
successful register and fixes two small things from run 17:
- After a successful handoff (after `save_note_diag()` and after the store can see "done"),
  `job_system()` calls `nus_system_task_report(&s_sd)`: it opens nn::nim, calls
  `GetNumTitlePackages` / `ListTitlePackagesStatically` / `GetTitlePackageInfos`, writes one
  diag line per 0x50-byte info block (`nus-system: task N pkg=... tid=... state=... err=...
  code=... total=... done=...`) and copies the diag text to the SD card. `code=` is 0 when both
  `err=` words are 0 (an empty ResultError); otherwise it is the ResultError error code. Every
  step has a `nus-system: task report: <call> ...` line before the call, so a blocked call is
  visible on the card. A blocked report cannot take the success note away (it runs after the
  note write). If the report blocks (no `task report: done` line), the job thread stays inside
  it: Send and Remove answer `busy` for the rest of that eShop session, so close the eShop once
  first.
- The remove path and the report share one list routine (`nim_list_infos()`: marks
  `nus-system: remove: GetNumTitlePackages ...`, `... -> <n>`,
  `ListTitlePackagesStatically ...`, `GetTitlePackageInfos ...`, then `nim_diag_info()` for each
  task); the remove path also marks `remove: UnregisterTitlePackageTask(...) ...` before the
  unregister call.
- `wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt` keeps the diag text of the last job (success or failure):
  `save_note_diag()` writes it next to `wiiu/wiiu-eshop/wiiu-eshop-diag.txt` (`diag_snapshot_to()`), so a
  later eShop session cannot overwrite it.
- `nus_api_forget()` also clears `s_sysRemoveBusy`: the remove that blocked in run 17 left the
  flag set for the next eShop session.

## Console run 18 result (build `2ec78b948823b0d4651ff0409aa7a020`)

The register call succeeded again, and the title showed in the Download Management as
**Installed** within seconds; nothing was downloaded or installed (Super Mario 3D World
`0005000010145d00` v0, fake ticket, USB; the title is about 1.6 GB).

- Note (`wiiu/wiiu-eshop/wiiu-eshop-note.txt`): `tid: 0005000010145d00`, `ver: 0`, `time: 13:02:00`,
  `err: (none)`, `msg: added to the Download Management (fake ticket)`.
- Diag (`wiiu/wiiu-eshop/wiiu-eshop-diag.txt` = `wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt`, 3879 bytes, eShop instance 3
  opened 13:01:26): `0005000010145d00 v0 type=0 usb=1 ticket=fake len=696`, `ticket bucket ok,
  ticket absent`, `fake ticket planted`; all four patches logged `old=00000000 new=00000000
  ok=1` (the words were already zero from an earlier session in the same boot);
  `RegisterTitlePackageTask -> 0000000000 code=0` at 13:02:00 (9 s after the config line at
  13:01:51); `job done ... (fake ticket)`; `note written ... yes`; task report:
  `GetNumTitlePackages -> 1`, `ListTitlePackagesStatically(1) ... -> 0x00000001`,
  `GetTitlePackageInfos(1)`, `1 packages, list=0x00000001 infos=0000000000`, `task 0
  pkg=0000000000000023 tid=0005000010145d00 ver=0 type=0 d1=2 b0e=0 d2=2 b14=0 state=4
  err=00000000/00000000 code=0 total=16298894773168436964 done=0`, `task report: done`.
- Log: 12:59:37 plugin loaded, 13:01:04 eShop opened, 13:01:21 applet closed (2 -> 3), 13:02:15
  eShop opened -> URL not found, applet closed (3 -> 4), 13:02:25 applet closed (4 -> 5),
  13:02:31 `App: 0005001010047200` (Download Management applet opened; the user saw
  "Installed"), 13:03:54 The Wii U Eshop loaded again.
- NIM image facts (static analysis, this run's work; DM side in `docs/DM_SCOPE_NOTES.md` 3.4):
  - TitlePackageInfo +0x48 is the task state byte at state object +0x37c (getter
    `FUN_e201b60c`; setters `FUN_e201b4dc` / `FUN_e201b49c`); `GetTitlePackageInfos` fills it
    (`FUN_e2013a68`, task vtable +0x18 / +0x24). DM shows 4 as Installing and 5 as Installed.
  - State 4 is set only on the install step: `FUN_e201d6d8(task)` sets 4, calls
    `FUN_e205713c(task+0x42c, ...)` and on success sets 5; `FUN_e203bb00(task)` sets 4, calls
    `FUN_e203b14c` / `FUN_e203b5e4` and `FUN_e205713c(task+0x410, ...)`, then sets 5. Both are
    called only from the task workflow functions (`FUN_e201e618` through `FUN_e201ec28`,
    `FUN_e203d...`), not from the register handler `FUN_e2015dd4`. So the state 4 at 13:02:00
    (same second the register call returned) came from the NIM worker thread: the task steps
    ran before the report, while the four masks were in place (run 18 kept them on until
    reboot). The masks return 0 (success) for the FS status `FSA_STATUS_NOT_FOUND`, the EC
    result `0xC0507280` and the BOSS / MCP ES results at every call site; so worker steps that
    fail for real can report success. Not proven step by step; the register handler's own
    last step, the FS operation on `/vol/storage_mlc01/usr/save/system/nim/title`, answers
    `FSA_STATUS_NOT_FOUND` (`0xFFFCFFE9` = 105-3012) on this console.
  - `total=16298894773168436964` (= `0xe2314e70e22cf6e4`) is the 8 bytes at info+0x18 copied
    from the state object. DM reads the sizes only in state 1 (Downloading), so the value has
    no meaning in state 4.

## Run 19 build (2026-12-27, build `9b8515603e118331ede44fbfc0755c01`, 7,251,545 bytes; not console-tested yet)

Run 19 keeps the four masks for the register call only and adds two diagnostics after it:
- **Masks restored after the register call.** `iosu_restore_word(sd, addr, expected, name)`
  writes the original value back right after `api.reg()` returns (before `Finalize`), with
  read-back and diag line `nus-system: <name> map restore at <addr>: old=<old> new=<new>
  ok=<0/1>`. `old == expected` = nothing to do; an unexpected non-zero value is left alone.
  The NIM worker gets the real results back as early as the plugin can do it. Race that stays:
  the register handler puts the task into the NIM list before it returns (`FUN_e2012850`), and
  run 18 showed the worker can reach state 4 in the same second the register call returns; so
  the worker can still run steps while the masks are in place. If run 19 shows the same
  "Installed" as run 18, the restore came too late (or the masks are not the cause). Risk: a
  worker step that the masks made "succeed" in run 18 now fails with its real error code (DM
  shows Error + code) or the task stays Pending / Installing.
- **MLC title folder probe** (`nim_mlc_probe()` at the start of `nus_system_task_report()`):
  unlocks the job's SD session FSA client with Mocha (`sd_unlock()`, outside the handoff's
  Mocha hold) and logs `nus-system: mlc probe: unlock=<0/1>`, `nus-system: mlc stat <name> ->
  <status> size=<n>` for `/usr/save/system/nim`, `/usr/save/system/nim/title` and
  `/usr/save/system/nim/title_tag`, then `nus-system: mlc title dir (<n>): <names>` (up to 12
  names and folders) or `nus-system: mlc title dir open -> <status>`. The register handler's FS
  call on this folder answered FSA_STATUS_NOT_FOUND (105-3012); the probe shows whether the
  folder exists and which files are in it.
- **Task follow** (`nim_follow_task()`): after the first task list, calls
  `GetTitlePackageInfos` every 500 ms for up to 15 s and writes `nus-system: follow t=<ms>
  <idx> st=<state> e=<err0>/<err1> c=<code> done=<bytes>`. The first sample always writes a
  line; later lines follow when the state or the error words change, or (state 1, Downloading,
  at most 4 lines, 3 s apart) when the done size changes; then `nus-system: follow: end at
  t=<ms>` or `nus-system: follow: GetTitlePackageInfos -> <result> at t=<ms>`. The task line
  and every follow line are copied to both SD files (`diag_flush_job()`: `wiiu/wiiu-eshop/wiiu-eshop-diag.txt`
  and `wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt`), so an early eShop close keeps what was seen. The job thread
  is busy for up to 15 s longer (Send and Remove answer `busy` for that time).
- Checked with `tools/nus_syntax/check.sh` and the Docker build (`wiiueshop-build:nus`).

## Console run 19 result (build `9b8515603e118331ede44fbfc0755c01`)

Mutant Mudds Super Challenge `00050000101ca800` v0, ticket already present, target USB (config
`dev=2/2`). Note (`wiiu/wiiu-eshop/wiiu-eshop-note.txt`, `time: 13:51:16`): `err: (none)`, `msg: added to
the Download Management (existing ticket)`. Diag kept (`wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt` =
`wiiu/wiiu-eshop/wiiu-eshop-diag.txt`, 4993 bytes):
- `ticket bucket ok, ticket present`; the four `map patch ... ok=1` lines at 13:51:08 and the
  four `map restore ... old=00000000 new=<val> ok=1` lines at 13:51:16, right after
  `RegisterTitlePackageTask -> 0000000000 code=0`; `job done`; `note written ... yes`.
- MLC probe: `mlc probe: unlock=1`, `mlc stat nim -> 0`, `mlc stat title -> 0`, `mlc stat
  title_tag -> 0`, `mlc title dir (3): download_bitmap/,idbe/,title_package_context.exi` (the
  folder exists).
- Task: `task 0 pkg=0000000000000024 tid=00050000101ca800 ... state=4 ... done=0`: the worker
  had set state 4 (Installing) again while the masks were still in place (the restore at
  13:51:16 came after the worker's earlier steps).
- Follow: `t=501ms 0 st=4 e=00000000/00000000 c=0 done=0`, then `t=4532ms 0 st=7
  e=e0573980/00000000 c=1053699 done=0`. No `follow: end` line: the diag copy on the card stops
  at 13:51:21 (the report's last copy did not reach the card before the eShop closed at
  13:51:46, 30 s after the register returned).
- The Download Management showed Error **105-3699** with a delete option; the owner deleted the
  task there (no `remove` diag lines).

What this says:
- With the masks restored, NIM's own worker reports the real result: state 4 -> 7 with
  `0xE0573980` = `105-3699` `MCP_ES_ERROR_EXT_NO_EXISTS`. The failing call is the install step
  `FUN_e201d6d8` -> `FUN_e205713c` (MCP target device -> ioctl 0x8D `InstallSetTargetDevice`,
  ioctl 0xF2 `InstallSetupContextThenInstallTitleAsync`, poll ioctl 0xF5 `InstallGetLastResult`).
- The target was USB (`dev=2/2`): the store dialog focuses its last button (`usb`) first, so a
  plain A press sends `to=usb`. Run 19 read the error as a USB target with no USB drive
  attached; **run 20 disproved that** (the USB drive was attached and the NAND target gave the
  same `105-3699`): the target storage is not the cause.
- State 4 came inside the 8 s register window with `done=0` and nothing downloaded: the worker
  steps before the install step ran while the masks were in place and got masked "success"
  results, so the install step ran with nothing to install.
- `follow: end` and `task report: done` never reached the card, though the follow needs only
  15 s: the report thread most likely blocked in the last `nn_nim Finalize` or the next call
  after the error state. Left as is for now.

## Run 20 build (2026-12-27, build `937615608a85a26e074598ec8cd29cc2`, 7,252,548 bytes; not console-tested yet)

Run 20 tests the USB hypothesis and stops a USB send without USB storage before NIM:
- **USB refusal in `job_system()`** (`src/nus/nus_job.cpp`, right after the SD session opens,
  before the cetk fetch, the ticket and nn::nim): for a `to_usb` send `nus_free_space(true,
  &usbFree)` (FS get-free-space on `/vol/storage_usb01`); diag line `nus-system: target
  storage: usb query=<0/1> free=<n>`. With no USB storage the job answers `err: sys-nodev`
  (`msg: no USB storage is connected; choose System memory or connect a USB drive`) and does
  nothing else: no ticket fetch, no ticket plant, no register, no task. Store: `sys-nodev` ->
  `nus_err_sys_nodev` in all 8 languages.
- **Target storage probe** at the start of `nus_system_handoff()` (before the Mocha mount, the
  ticket store and nn::nim): `nus_free_space(false, ...)` and `nus_free_space(true, ...)`, diag
  line `nus-system: target storage: mlc query=<0/1> free=<n>, usb query=<0/1> free=<n>` (shows
  for a NAND send too whether the console has USB storage).
- **Store assets regenerated**: `python3 tools/gen_web_assets.py` (141 page files, 2544 game
  icons). `src/web_assets.cpp` was dated Dec 25 19:07 while the store JS files were newer, so
  the builds before run 20 carried the older store files (no `sys-timeout`, no new error
  texts); the rebuilt `src/web_assets.cpp` embeds the current `eshop.js` (199,188 bytes, with
  `sys-nodev`) and `i18n.js` (118,642 bytes, with `nus_err_sys_nodev`).
- Nothing else changed: the four masks and the 15 s follow stay as in run 19.
- Checked with `tools/nus_syntax/check.sh`, `node --check` on `eshop.js` and `i18n.js`, the
  decompressed asset check and the Docker build (`wiiueshop-build:nus`); `wiiu-eshop.wps` copied to
  the SD card, MD5 matched.

## Console run 20 result (build `937615608a85a26e074598ec8cd29cc2`)

Mutant Mudds Super Challenge `00050000101ca800` v0, ticket present, target **System memory
(NAND)** (`config ... dev=1/1`). Note: `err: (none)`, `msg: added to the Download Management
(existing ticket)`. Diag: `target storage: mlc query=1 free=144056320, usb query=1
free=123598725120` (the USB drive is attached), four `map patch ... ok=1` at 14:41:45, four
`map restore ... ok=1` at 14:41:53 after `RegisterTitlePackageTask -> 0000000000 code=0`, task
`state=4 ... done=0`, follow `t=501ms st=4` then `t=3529ms st=7 e=e0573980/00000000 c=1053699
done=0`. No `follow: end` line.

What this says:
- The same `105-3699` (`MCP_ES_ERROR_EXT_NO_EXISTS`) with the **NAND** target and with the USB
  drive attached: the target storage is not the cause. The run 19 reading ("external storage
  does not exist" = USB target with no drive) is wrong.
- The worker still reaches state 4 inside the masked register window with `done=0`, and the
  install step still fails with raw `-102` after the masks are restored.
- The `-102` comes from the install step: the install poll `0xF5` returns state 2 with raw
  result `-102`, or one of the `0x8D` / `0xF2` / `0xF5` wrappers returns it; the source inside
  MCP ES is not found yet.

## Run 21 build (2026-12-27, build `d3f92c3755b2754dcca0ddf1be57e2ce`, 7,253,279 bytes; not console-tested yet)

Run 21 adds one diagnostic (the handoff, masks and follow are unchanged) and shortens the
`sys-nodev` message: `nim_task_probe()` in
`nus_system_task_report()` (after `nim_mlc_probe()`, before the task list) reads the NIM task
objects through Mocha: `ctx = *(0xE230D030)`, the 64 task pointers at `ctx+0x28`, and for up to
4 tasks `task+0xa1` (device byte), `task+0x70` and `task+0x474` (pointer to the install path
string, 0x200 bytes, formatted by `FUN_e2015a78` and stored by `FUN_e201c540` from the
register request and handed to MCP ES ioctl 0xF2): `nus-system: task probe <n>: slot=<i>
task=<ptr> dev=<1/2> p70=<ptr> pathp=<ptr> path="<text>"` and `nus-system: task probe:
ctx=<ptr> tasks=<n> shown=<n>`.
The same build changes the `sys-nodev` text (and its 8 store translations) to "no USB storage
is connected; connect a USB drive" (it no longer points at System memory);
`python3 tools/gen_web_assets.py` regenerated `src/web_assets.cpp`.
Checked with `tools/nus_syntax/check.sh`, `node --check`, and the Docker build
(`wiiueshop-build:nus`); `wiiu-eshop.wps` copied to the SD card, MD5 matched.

## Console run 21 result (build `d3f92c3755b2754dcca0ddf1be57e2ce`)

Mutant Mudds Super Challenge `00050000101ca800` v0, existing ticket, target USB (`dev=2/2`). Note:
`err: (none)`, `msg: added to the Download Management (existing ticket)`. Diag
(`wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt`): four `map patch ... ok=1` at 19:51:56, `RegisterTitlePackageTask ->
0000000000 code=0` at 19:52:10 (14 s), the four `map restore ... ok=1` right after, `task probe 0:
slot=0 task=e22cf680 dev=2 p70=e22cf5e0 pathp=00000000 path="(none)"` (the install path was not
formatted at that point), task `state=4 ... done=0`, follow `t=501ms st=4 ... done=0` (the SD
copy stops there), and **105-3699** in the Download Management again.

## Run 22 build (2026-12-27, build `ea34ddd141484e2a4389a98f850a713c`, 7,249,946 bytes; not console-tested yet)

The Download Management handoff is back (`job_system()`, `nus_system_handoff()`,
`nus_system_task_report()`, the IOSU host repair and the "Send to Download Management" button)
and the four result masks are gone. New route, from the EC library reverse engineering of this
turn:

- EC library facts (IOSU NIM text 0xE21D0000..; strings at 0xE22B2000..):
  - EC object: `ECobj = *(u32*)0xE23086A4` (getter `FUN_e21d4da4`). Fields: +0x004 error,
    +0x3ea connected, +0x3eb connecting, +0x3f8 standby, +0x4a7 state character ('P'..'U'),
    +0x6c8/+0x6cc account ID, +0x6d4/+0x6d8 tokens, +0x970..+0x98c eight service URL string
    pointers (names in rodata: UncachedContentPrefixURL, EcsURL, IasURL, CasURL, NusURL,
    SystemContentPrefixURL, SystemUncachedContentPrefixURL, ...) filled from the
    GetAccountStatus SOAP response;
  - every EC command that needs the connection returns -4069 (0xFFFFF01B -> 0xC0507280 =
    105-0229 through `FUN_e204fa20`) while `[ECobj+0x3ea] == 0` (`FUN_e21d68d8`/`e21d68e0`);
  - `nup.Connect` (`FUN_e21d31a0`) forces +0x3ea = 1 and EC_ERROR_OK when the three URL fields
    +0x97c/+0x988/+0x98c are non-empty (`FUN_e21d0810`); the EC connect state machine step is
    `FUN_e21d2dd8` (states P..U, `FUN_e21d2940`);
  - the EC library carries its own libcurl + NSSL and SOAP XML (tags ServiceURLs, AccountStatus,
    AccountId, DeviceToken, EulaVersion, LatestEulaVersion, IVSSyncFlag, GetStandbyMode /
    ServiceStandbyMode, GetChallenge, Register, AccountGetETickets, DownloadExpressETicket,
    GetSystemCommonETicket, ...); GetAccountStatus fills the env; "Connect() returning
    EC_ERROR_OK instead of %d %d because standby mode".
- The superseded probes of runs 13, 19 and 21 (`nim_state_probe`, `nim_mlc_probe`,
  `nim_task_probe`, `shop_probe`) are removed from the handoff and the task report, so the diag
  text (0x1800 bytes, hard stop) keeps the run 22 lines (`ec before`, `ec force`,
  `RegisterTitlePackageTask ->`, `ec after`, task line, `follow`).
- Run 22 change in `src/nus/nus_system.cpp`: before `api.reg` the handoff reads the EC object
  (`ec_probe("before")`) and sets `[ECobj+0x3ea] = 1`, `[ECobj+0x3eb] = 0` through Mocha
  (`ec_force_connected()`); no result masks. After the register call it logs the EC object
  again (`ec_probe("after")`): connected flag, error, state character, account ID, tokens and
  any service URL strings. The flag stays set for the NIM worker.
- What the next run tells:
  - register returns 0 and the worker steps download with `done` > 0: the forced flag is enough
    for the register call and for the NUS downloads;
  - register returns another code: the EC command got past the flag check and failed later
    (the `ec after` line and the code name the next gate);
  - register returns 105-0229 again: a check outside +0x3ea refused (look at the `ec after`
    state and the NIM code path again).
- Next research if the flag alone is not enough: the GetAccountStatus response parser and the
  fake ECS plan (point a shop slot at a plain-HTTP local server, return a ServiceURLs response
  with Nintendo's CCS/NUS URLs, so the env is filled the normal way).

## Run 23 build (2026-12-27, build `43ac2fe9b66794b22a3590d9b4fb0e99`, 7,250,426 bytes; on the SD card, not console-tested yet; DM route only, no masks)

Run 22 console result (SD diag, 3068 bytes): `ec before` showed `connected=0 connecting=0
standby=0 state=? acct=000000054419f45e tok=0000000000000000` and no URL lines; `ec force`
wrote `connected 0->1 connecting 0->0 ok=1`; `RegisterTitlePackageTask -> 0xc0507280
code=1050229` came 5 s later; `ec after` showed `connected=1 err=0 ... tok=0`. So the forced
connected flag did not satisfy the EC command that the register call runs.

New reverse engineering this turn (IOSU NIM, capstone scripts in /tmp):

- The four errors of the masked runs 14-17 sit in the register handler call chain of
  `FUN_e2015dd4`: the handler calls the new task object's virtual method +0x98
  (`FUN_e201c5bc`) and, because `TitlePackageTaskConfig::unknown15` (+0x15) is 1, method +0x80
  (`FUN_e201d424`). +0x80 is the BOSS task record work (`FUN_e20375f8` -> `FUN_e203767c` ->
  `FUN_e20376d4` -> `FUN_e20527bc` mapper, 105-3543). So the register call itself runs BOSS,
  MCP ES and FS work; the EC command is a sub-step of that chain, reached through the NnNup
  interface (vtable 0xE22801E8, 18 methods; the concrete object is `ctx[0]` = 0xE2308578,
  `ctx = *(u32*)0xE230D030` = 0xE230CAE0). The image vtables match the run 13 runtime read
  (e.g. 0xE2280C6C = e2011bf0 e2011f68 e2011d28 e2011fcc ...).
- EC object URL fields (+0x970..+0x98c, 8 pointers) are filled from the GetAccountStatus
  response. `FUN_e21e6b74` (`optionalAdjustUrlsForTest`) maps them to the services:
  +0x970 ECS, +0x974 IAS, +0x978 CAS, +0x97c NUS, +0x984 and +0x98c CCS (content prefix);
  +0x980 and +0x988 are content prefix URLs too (`"%s/%016llX/%08X"` and `"%s/%016llX/%08X.h3"
  path builders at e21d0538/e21d060c and e21dbeac/e21dbd74). The image carries the default
  strings: `https://ecs.wup.shop.nintendo.net/ecs/services/ECommerceSOAP` (0xE2282DB4),
  `https://ias.c.shop.nintendowifi.net/ias/services/IdentityAuthenticationSOAP` (0xE22B3F70),
  `https://cas.c.shop.nintendowifi.net/cas/services/CatalogingSOAP` (0xE22B3FBC),
  `https://nus.wup.shop.nintendo.net/nus/services/NetUpdateSOAP` (0xE22830E0),
  `http://ccs.lab4.routefree.com:10081/ccs/download` (0xE22B404C). The ECS (0xE2282DB4) and
  NUS (0xE22830E0) strings are not from the optionalAdjustUrlsForTest table (that one uses
  0xE22B3F30/0xE22B3FFC); they are the default strings the EC wrapper code loads
  (pools e203ed54, e2047fa8, e2048218). Only +0x984 and +0x98c are tied to CCS by the helper;
  +0x980 and +0x988 are treated as the same content prefix (assumption, not proven).
- `-4069` (0xFFFFF01B) return sites in the EC library and their guards: +0x3ea connected
  (e21d684c, e21d70ec, e21d8914, e21d8b28), URL field 0 ([ec+0x984] at e21d04a0, [ec+0x97c] at
  e21d9ff0, e21dbdc0/e21dbef4/e21dbf6c guards on +0x988/+0x98c), URL prefix checks
  (+0xe225f5b8 strlen > 0xff), and others at e21d0704, e21d7e10, e21d9958, e21da9dc, e21db09c,
  e21db3a4, e21db630, e21db8ec, e21dbb30, e21ea750. With connected=1 the remaining -4069
  sources are the URL/field guards.
- The connect state machine `FUN_e21d2dd8` (called from `nup.Connect` e21d31a0 / e21d33a0):
  state char P -> e21d2fd0, Q/S -> e21d303c (error path, "Connect() returning EC_ERROR_OK
  instead of %d %d because standby mode"), R/T -> e21d305c, U -> e21d3074; the standby path
  (+0x3f8 != 0) needs acct +0x6c8/6cc, tokens +0x6d4/6d8, +0x4b8/4bc/4c0 and +0x3f0/3f4 all
  non-zero. With state '?' (0x3f) the machine takes the error path.

Run 23 change in `src/nus/nus_system.cpp`: `ec_fill_urls()` runs after `ec_force_connected()`
and before `api.reg`: for each of the 8 URL words that is 0 it writes the default URL string
pointer above (existing pointers are kept) and logs `ec urlN at <addr>: 00000000-><ptr> ok=1`.
`ec_probe("after")` prints one compact line with the 8 URL pointers (`ec after urls
<u0>,...,<u7>`), so the diag text keeps room for the register result. The pointers point into
image rodata, not heap: if the EC library frees or reallocs one of these fields there is a
crash risk (not seen; no GetAccountStatus response arrives on this console). Still no result
masks and no other change; the register call and the NIM worker run for real.
- What the next run tells:
  - register returns 0 and the worker downloads: the URL gates were the block;
  - register returns 105-0229 again: look for the remaining URL-less -4069 guards (e.g.
    +0xe225f5b8 prefix/length checks) or a non-URL field check;
  - register returns a different code: the EC command got past the URL guard and reached its
    next step (network/session); the code names it, then the fake ECS plan (local plain-HTTP
    server returning a GetAccountStatus ServiceURLs response) is the next DM-only step.

## Run 24 build (2026-12-27, build `fcd39fb0ecec3cac6e03787800aa4d12`, 7,251,357 bytes; on the SD card, not console-tested yet; DM route only, no masks)

Run 23 console result (SD diag, 3832 bytes): `ec before` all URLs 0, `ec url0..7 ... ok=1` for
all eight (`e23d56d0` +0x970 -> e2282db4, +0x974 -> e22b3f70, +0x978 -> e22b3fbc, +0x97c ->
e22830e0, +0x980..+0x98c -> e22b404c), `RegisterTitlePackageTask -> 0xc0507280 code=1050229`
5 s later, `ec after` `connected=1 ... state=? acct=000000054419f45e tok=0` with the eight
URLs in place. The URL-zero checks were not the block; the EC command the register call runs
still returns -4069.

Run 24: find out which EC command that is by making the EC library talk to the PC.

- `ec_point_urls_to_pc()` (called after `ec_force_connected()`, before `api.reg`) writes
  plain-HTTP URL strings into the EC object's own URL buffers and points the eight URL fields
  at them:
  - buffer +0x990 (ECS) <- `http://192.168.0.158:18080/ecs/services/ECommerceSOAP`,
  - +0xa90 (IAS) <- `.../ias/services/IdentityAuthenticationSOAP`,
  - +0xb90 (CAS) <- `.../cas/services/CatalogingSOAP`,
  - +0xc90 (NUS) <- `.../nus/services/NetUpdateSOAP`,
  - +0xe90 and +0x1090 (content prefixes) <- `.../ccs/download`;
  - pointers: +0x970 -> +0x990, +0x974 -> +0xa90, +0x978 -> +0xb90, +0x97c -> +0xc90,
    +0x980/+0x984 -> +0xe90, +0x988/+0x98c -> +0x1090. These are the buffers
    `FUN_e21e6b74` (`optionalAdjustUrlsForTest`) writes (env+0x990 ECS, +0xa90 IAS, +0xb90
    CAS, +0xc90 NUS, +0xe90 and +0x1090 CCS); pointers now point at EC heap memory, not rodata.
  - The function logs `ec pc buf0..5 at <addr> ok=1`, one `ec pc ptrs ...` line and one
    `ec pc host http://192.168.0.158:18080` line; `ec_probe("after")` shows the pointer
    values again. `ec_probe` now also logs +0x3f0/+0x3f4 (`f0=`) and +0x4b8/+0x4bc/+0x4c0
    (`b8=`), the remaining fields the EC connect state machine checks, so an empty PC log still
    gives the next data. The constant is `EC_PC_HOST` at the top of the run 24 block in
    `src/nus/nus_system.cpp` (change it if the Mac IP changes).
- PC side: `tools/fake_ecs_server.py` (Python `ThreadingTCPServer` on 0.0.0.0:18080; port
  8080 is taken by Docker on this Mac; start it with `python3 tools/fake_ecs_server.py`
  before the console run) logs method, path, headers and body of every request to
  `/tmp/fake_ecs.log` and answers 200 with an empty SOAP envelope. Tested from the Mac:
  `curl -X POST http://192.168.0.158:18080/nus/services/NetUpdateSOAP -d '<test>'` -> 200 and
  the log shows the request. (The earlier IOSU syslog over TCP test gave no live NIM lines, so
  the PC HTTP server is the channel this run uses.)
- What the next run tells:
  - `/tmp/fake_ecs.log` shows a request: its path, `SOAPAction` header and body name the EC
    operation and the fields it wants; the next build answers it with a real SOAP response
    (fake ECS) so the EC command returns success;
  - the log stays empty: the failing EC command does no HTTP (local checks left: tokens
    +0x6d4/+0x6d8, state character +0x4a7, +0x3f0/+0x3f4, +0x4b8/+0x4bc/+0x4c0), and the
    next step probes those before the register call.

## Run 25 build (2026-12-27, build `13532c221259de072ddf7358c9c56b11`, 7,251,710 bytes; on the SD card; console result in "Run 26 build"; DM route only, no masks)

Run 24 console result (SD diag, 3865 bytes; `/tmp/fake_ecs.log` has no request from the
console):

- `ec before: ... connected=0 ... tok=0000000000000000 f0=00050010/10040300
  b8=e23d53d8/e23d53e8/00000000`, `ec pc buf0..5 at e23d56f0/e23d57f0/e23d58f0/e23d59f0/
  e23d5bf0/e23d5df0 ok=1`, `ec pc ptrs e23d56f0,...,e23d5df0 ok=1`, `ec pc host
  http://192.168.0.158:18080`, then `RegisterTitlePackageTask -> 0xc0507280 code=1050229` 7 s
  later (5 s in run 23), `ec after` unchanged (connected=1, tok=0, state=?, same f0/b8). The
  PC server log shows only the curl test and a Chrome visit. So the EC command the register
  path runs makes no HTTP request to these URLs; it stops at a local guard that returns -4069.
- The 21 -4069 return sites (literal pool word 0xFFFFF01B in the IOSU NIM text, found by
  scanning the text for the word and the `ldr rX,[pc,#imm]` that loads it). Pool (loader):
  e21d04e4 (e21d04a0, [ec+0x984]==0), e21d05b8 (e21d05a0, [ec+0x980]==0), e21d068c (e21d0674,
  [ec+0x980]==0), e21d0774 (e21d0704), e21d68d4 (e21d684c, connected, e21d67f4), e21d7140
  (e21d70ec, connected), e21d7e60 (e21d7e10), e21d896c (e21d8914, connected, e21d88b8 = nup
  idx2), e21d8b78 (e21d8b28, connected), e21d996c (e21d9958), e21da044 (e21d9ff0, [ec+0x97c]==0
  and args, nup idx3), e21dac9c (e21da9dc), e21db0e8 (e21db09c), e21db560 (e21db3a4), e21db6a4
  (e21db630, connected), e21db9bc (e21db8ec), e21dbb70 (e21dbb30), e21dbdd8 (e21dbdc0),
  e21dbf0c (e21dbef4), e21dbfb0 (e21dbf6c, [ec+0x98c]==0), e21ea7b4 (e21ea750, connected,
  e21ea3c0 = nup idx4).
- `FUN_e204fa20` (the EC result mapper) was emulated in Python (ldr/cmp/cmn/sub/add/mov/mvn/
  bx/bcc). It matches the known cases (-4069 -> 0xC0507280, -4004 -> 0xC0507000, 0 ->
  0x500000, -4034 -> 0xA0518180) and maps 23 other error codes to distinct known results.
- Run 25 change: `ec_label_4069()` writes a different known EC error code into each of the 21
  pool words (after `ec_point_urls_to_pc()`) and logs `ec label: 21 patched, 0 kept, 0 failed`.
  This is not a mask: the EC call still fails, with a different error code, and the raw
  `RegisterTitlePackageTask -> 0x........` result names the site that fired:

  | raw result | site | loader / guard |
  |---|---|---|
  | c0507000 | 0 | e21d04a0, [ec+0x984] |
  | a050dc00 | 1 | e21d05a0, [ec+0x980] h3 path |
  | a0508500 | 2 | e21d0674, [ec+0x980] path |
  | e052da80 | 3 | e21d0704, e21d06xx |
  | c0507180 | 4 | e21d684c, connected, e21d67f4 |
  | e050dd00 | 5 | e21d70ec, connected |
  | a052d900 | 6 | e21d7e10, e21d7xxx |
  | a050dc80 | 7 | e21d8914, connected, e21d88b8 (idx2) |
  | a0518080 | 8 | e21d8b28, connected |
  | e050dd80 | 9 | e21d9958, e21d9xxx |
  | a0518200 | 10 | e21d9ff0, [ec+0x97c] + args (idx3) |
  | a0530080 | 11 | e21da9dc, e21da3xx |
  | c0507200 | 12 | e21db09c, e21dae.. |
  | a0519a80 | 13 | e21db3a4, e21db3xx |
  | c0507100 | 14 | e21db630, connected, IVS |
  | a0518100 | 15 | e21db8ec, e21db6xx/8xx |
  | a0514080 | 16 | e21dbb30, e21dba.. |
  | c0507300 | 17 | e21dbdc0, [ec+0x988]/+0x98c |
  | a0519080 | 18 | e21dbef4, e21dbexx |
  | a051a500 | 19 | e21dbf6c, [ec+0x98c] |
  | a0532100 | 20 | e21ea750, connected, e21ea3c0 (idx4) |

  Any other result (e.g. 0xE052D880 = unknown error code) means the error did not come from
  these 21 sites. Caveat (run 26 audit): the label codes of sites 1..20 are also real EC
  error codes used at other places in the image (for example -4005 at 23 other pools, -4006
  at 26, -4010 at 16, -4039 at 4); a natural return of one of those codes would read as that
  site. Runs 18-25 showed -4069 as the first EC error, so the table is read with that in mind;
  only -4004 (site 0) was cleaned of collisions, in run 26.
- What the next run tells: the raw result names the exact EC function and guard the register
  path calls; the next DM-only step fills or fixes that guard's field. The PC server can stay
  up: if the call goes on to HTTP after the labeled guard, the request shows in
  `/tmp/fake_ecs.log`.

## Run 26 build (2026-12-27, build `f83a11721183ef528c0f16e568c344d3`, 7,253,390 bytes; on the SD card; console result at the end of this section; DM route only, no masks)

Run 25 console result (SD diag; `/tmp/fake_ecs.log` has no request from the console):

- `ec label: 21 patched, 0 kept, 0 failed of 21 -4069 sites`.
- `RegisterTitlePackageTask -> 0xc0507000 code=1050224` 6 s later, `nus-job: fail sys-refused:
  Download Management refused it: 105-0224`, `ec after` unchanged (connected=1, tok=0, state=?,
  URLs e23d56f0..e23d5df0 still in place).
- `0xC0507000` is the mapped result of -4004. Two causes are possible: the site 0 label (pool
  e21d04e4 = -4004; loader e21d04a0, guard `[ec+0x984] == 0` in FUN_e21d0444), or a natural
  -4004 from other EC code (-4004 is also a real EC error code: the argument checks and the
  string copy helpers return it; 30 other pool words in the NIM text hold 0xFFFFF05C).
- Static RE for this run (IOSU NIM text):
  - The nup EC wrappers do not use `*(0xE23086A4)`. Stub e2000b64 adds 4 to r1, level-B
    e202c8a0 adds 0x50, wrapper e203dce0 adds 4 and calls FUN_e21d0444 with r0 = nupObj+0x58;
    FUN_e21d0444 loads the EC object with `ldr r0,[r0]`, so the EC object is
    `*(nupObj + 0x58)`. nupObj = 0xE22F7000 + 0x11578 = 0xE2308578 (built inline by
    FUN_e2005c68, see above), so the pointer is at 0xE23085D0. `*(0xE23086A4)` is another slot
    in the same 0xE22F7000 block (nupObj + 0x12C; the EC manager is at 0xE2308644 =
    nupObj + 0xCC, see above), not the nup EC slot. If the two pointers differ, the fills of
    runs 22-25 went to the other EC object, and the site 0 guard would fire for real.
  - FUN_e21d4da4 / FUN_e21d443c keep the EC object in use in the NIM global 0xE26B8E5C (in-use
    count 0xE26B8E60, static zero object 0xE26B8E64); the global is only set while an EC call
    runs (FUN_e21d4f20 restores it).
  - FUN_e21d0444: if `[ec+0x984]` is not 0 it calls FUN_e21e5d68(prefix, a2, a3, ...), the
    content request builder (it uses the string helpers FUN_e21e5ce0 / FUN_e21e5d4c whose
    overflow path sets -4004).
- Run 26 change:
  - `ec_label_4069()` also moves the 30 other pool words that hold -4004 (0xFFFFF05C; not the
    mapper's own compare word e204fc10, not site 0's word) to -4077 (0xFFFFF04F -> 0xE052DA00
    by FUN_e204fa20), log `ec label 4004: 30 patched, 0 kept, 0 failed of 30 natural -4004
    sites`. The 21 -4069 labels stay as in run 25.
  - `ec_probe()`, `ec_force_connected()` and `ec_point_urls_to_pc()` also read the nup EC
    pointer `*(0xE23085D0)`. A target other than `*(0xE23086A4)` is only read or written when
    `ec_sane()` accepts it (error word 0 or with the top bit set, connected/connecting bytes
    0/1, state byte 0 or printable, URL pointers 0 or 0xE0000000..0xE3000000); a stale or
    foreign slot is logged and skipped, never written. If the pointer is usable, sane and not
    equal to `*(0xE23086A4)`, both EC objects are probed (`ec before+nup:` / `ec after+nup:`),
    connected is forced in both (`ec force nup at ...`) and both get the PC URLs (`ec pcn
    buf0..5`, `ec pcn ptrs`, `ec pcn host`). Log `ec <tag> nup: [e23085d0]=........ read=1
    usable=........ sane=0/1 same=0/1` shows the pointer. If a target is usable but `sane=0`,
    nothing is written to it; the `usable=0` / `sane=0` cases mean the nup EC slot is not set up
    (nup.Connect / EC init never ran), and the next step is then to read the EC object in use
    from the NIM global 0xE26B8E5C during a call, or to locate the nup EC object by scanning the
    0xE2308578..0xE2308700 block.
- What the next run tells:

  | raw result | meaning |
  |---|---|
  | c0507000 | site 0 fired: -4004 from pool e21d04e4, guard `[ec+0x984] == 0` in FUN_e21d0444 |
  | e052da00 | a natural -4004 site fired (not one of the 21 -4069 sites; then bisect the 30) |
  | site code of the run 25 table | that -4069 site fired |

  The `ec ... nup:` lines show whether the EC object the nup wrappers use is the same object
  that runs 22-25 filled (`same=1`) or another one (`same=0`, then read its fields and URLs).

### Run 26 console result (SD diag 5379 bytes) and decoded facts

- `ec before nup: [e23085d0]=e23d5fc0 read=1 usable=e23d5fc0 sane=1 same=0` -> the nup EC
  object is **another object** e23d5fc0. Before: `err=fffff01b connected=0 connecting=0 standby=1
  state=? acct=000000054419f45e tok=e23d66c8e23d68c9 f0=00050010/10040300
  b8=e23d6638/e23d6648/e23d6658`, URLs all 0. Both objects were forced connected=1 and
  filled with the PC URLs (`ec force`, `ec force nup`, `ec pc ...`, `ec pcn ...` all ok=1).
- `ec label: 21 patched, 0 kept, 0 failed`, `ec label 4004: 30 patched, 0 kept, 0 failed`.
- `RegisterTitlePackageTask -> 0xe0573880 code=1053697` after 10 s. After: both objects
  `connected=1 err=0` (nup object still standby=1, state=?, tokens/URLs unchanged).
- PC server log: `GET /ccs/download/00050000101CA800/tmd.0?deviceId=22617388126&accountId=85768119`
  from 192.168.0.155, UA `WiiU/PBOS-4.0/5.5.5E`; the server answered 200 with the empty SOAP
  envelope. No other request.
- `0xE0573880` = 105-3697 = **MCP_ES_ERROR_EXT_FAIL** (name string at 0xE22BF82C; table
  header value 0x73980 at 0xE221B7D8 = EXT_NO_EXISTS group; WiiUBrew: 105-3697 EXT_FAIL,
  105-3698 EXT_EXISTS, 105-3699 EXT_NO_EXISTS). Source: switch FUN_e2052AA4 (table 0xE2052AB4,
  case 0x63 entry 0xE2052C40 -> thunk 0xE2052F00, pool 0xE2053020) inside the normalizer
  FUN_e20573EC (BL at 0xE2057478 and 0xE20574B0, re-checked) maps the raw MCP ES error -100 to it. The
  whole MCP ES table from the same switch: -1 FAIL 105-3682, -2 INVALID 3683, -3 STORAGE 3684,
  -4 STORAGE_SIZE 3685, -5 CRYPTO 3686, -6 VERIFICATION 3687, -7 DEVICE_ID_MISMATCH 3688, -8
  ISSUER_NOT_FOUND 3689, -9 INCORRECT_SIG_TYPE 3690, -10 INCORRECT_PUBKEY_TYPE 3691, -11
  INCORRECT_TICKET_VERSION 3692, -12 INCORRECT_TMD_VERSION 3693, -13 NO_RIGHT 3694, -14
  ALIGNMENT 3695, -15 INIT 3696, -100 EXT_FAIL 3697, -101 EXT_EXISTS 3698, -102 EXT_NO_EXISTS
  3699; other raw codes -> 0xE0573080 (105-3681 UNKNOWN). The register call fails with an MCP
  ES error (not a NIM guard). **Hypothesis (not proven):** the trigger is the empty SOAP reply
  to the tmd.0 request (not a TMD; before the nup fill the same ES step gave -102 EXT_NO_EXISTS).
  The exact ES RPC that returned -100 is not identified; open question if 105-3697 comes back
  with a real TMD.
- Nup slot +0x24 (stub e2000b64 -> level-B e202c8a0 -> wrapper e203dce0 -> FUN_e21d0444 ->
  FUN_e21e5d68) only formats the URL (no network): `%s/%016llX/tmd.%u` from `[ec+0x984]`,
  `?deviceId=%llu` from `[ec+0x6c8]/[ec+0x6cc]` = 0x54419F45E when not 0, `&accountId=%s`
  from the string pointer `[ec+0x3ec]` ("85768119") when not 0; > 0xff -> -4018. The caller
  does the HTTP GET (NIM libcurl, UA above). Slot +0x28 = content path `%s/%016llX/%08X`
  from `[ec+0x980]`; slot +0x2c = `.../%08X.h3` from `[ec+0x980]`.
- Re-checked after the plan (same results, no correction needed): the MCP ES raw->result table
  (all 18 entries from switch table 0xE2052AB4), e21e5d68 field offsets ([sl+0x6c8],
  [sl+0x6cc], [sl+0x3ec], -4018 pool fffff04e), slot stubs (idx9 e2000b64 -> e202c8a0, idx10
  e2000b10 -> e202c70c -> e21d05bc "%s/%016llX/%08X" from [ec+0x980], idx11 e2000abc ->
  e202c578 -> e21d04e8 "%s/%016llX/%08X.h3" from [ec+0x980]), TMD fields (type 0x194 = 0x100,
  title_version 0x1DC = 0, num_contents 0x1DE = 11, contents at 0xB04, sizes = NUS sizes, sum
  50,167,808), live NUS sha256 of tmd, tmd.1 404, cetk 404, https 000 on this Mac, and that
  job_system() keeps an existing bucket ticket (`if (have) already_ticket = true`).
- Real data for the PC server (tested from the Mac, plain HTTP only):
  `http://ccs.cdn.wup.shop.nintendo.net/ccs/download/00050000101CA800/tmd` and `/tmd.0` ->
  200, 5140 bytes (sha256 `1ea7b0fb447e22e579cc899fad8bc1139c3dfbf75b9890ab9af994516803f54f`,
  copies in /tmp/nus_tmd.bin); `tmd.1` 404; `cetk` 404. Contents use the path WITHOUT
  extension (`<cid>.app` -> 401 on Nintendo's server too): all 11 cids `00000000`..`0000000a`
  -> 200 (sizes 32768, 32768, 32768, 196608, 11730944, 1114112, 1114112, 18153472, 2162688,
  524288, 15073280; total 50,167,808); `<cid>.h3` -> 200 20 bytes for hashed contents
  (`00000003.h3`, `00000004.h3`), 404 for unhashed. See DOWNLOAD_MANAGEMENT_RESEARCH_PLAN
  section 11 for the plan and the blocker table.

## Run 27 build (2026-12-27): real TMD server and handoff cleanup

- `tools/fake_ecs_server.py` (restarted from the repo script, port 18080, cache filled by
  `--prefetch`): serves the repo TMD `tools/fake_nus/00050000101CA800/tmd` (sha256 checked
  at start) on `/tmd` and `/tmd.0` with Range -> 206; 404 on `tmd.N` (N != 0), `cetk` and
  unknown paths; proxies `<cid>`, `<cid>.app` (same bytes as `<cid>`) and `<cid>.h3` from
  `ccs.cdn.wup.shop.nintendo.net` into `/tmp/fake_ecs_cache/<tid>/`; keeps the empty SOAP
  envelope on all other paths; logs one line per request (time, method, path+query, Range,
  IP, code, bytes, source). Prefetch: 11 contents + 7 h3 files = 50,167,948 bytes, every
  content size equal to the TMD. Mac curl tests: tmd and tmd.0 -> 200 5140 bytes, sha256
  `1ea7b0fb...f54f`; `tmd.1`, `cetk`, `0000000b`, `00000000.h3` -> 404; `00000003` -> 200
  196608 (same as cache); `Range: bytes=0-99` on `00000004` -> 206 100 bytes, Content-Range
  bytes 0-99/11730944; `00000003.h3` -> 200 20; `00000000.app` -> 200 32768 (same bytes);
  POST -> 200 SOAP envelope.
- Plugin run 27 (build `157cef090f8e08b7558806e3b7ef8aef`, 7,254,021 bytes, on the SD card):
  the handoff calls `nim_resolve(api, true, ...)`; before `RegisterTitlePackageTask` it lists
  the tasks (`pre: ...` lines) and calls `UnregisterTitlePackageTask` for a task with the same
  title ID (105-0583 guard); after a failed register it lists the tasks (`after fail: ...`)
  before Finalize; the follow loop runs 45 s (90 steps, up to 12 progress lines). The EC
  probe, force, PC URLs and label patches are the same as run 26.

## Run 28 build (2026-12-28): every title from Nintendo NUS (the PC server is out of the route)

Run 27 console result (SD diag, `/tmp/fake_ecs.log`): **the Download Management works.** With
the PC server (`tools/fake_ecs_server.py`) serving the real TMD and the contents of Mutant
Mudds Super Challenge `00050000101CA800`, the register call succeeded, DM downloaded and
installed the title. Server log: 09:28:44 `GET /ccs/download/00050000101CA800/tmd.0?deviceId=
22617388126&accountId=85768119` from 192.168.0.155 -> 200 5140 B (tmd); 09:28:58..09:29:15 the
contents and `.h3` files (`00000000`..`0000000a`, sizes equal the TMD) -> 200 from the cache.

Next user test (same build, same server): Mario Party 10 `0005000010162E00` v16 and
Super Mario 3D World `0005000010145D00` v0 both failed with `105-0955` (`sys-gone`). Diag
(10:35:09..10:35:18): ticket planted / present, `pre: GetNumTitlePackages -> 0`, all EC URL
lines `ok=1`, `RegisterTitlePackageTask -> 0xa051dd80 code=1050955` after 8 s. Server log:
09:31:45 `GET /ccs/download/0005000010162E00/tmd.16?... -> 404 0 B (other title)`; 09:32:09
`GET /ccs/download/0005000010145D00/tmd.0?... -> 404 0 B (other title)`. **Cause:** the debug
server serves only `00050000101CA800`; NIM asked it for the TMD of the other titles, got 404
and answered 105-0955. The plugin side was right: the versions come from the live NUS TMD and
both exist (see the NUS checks below).

Run 28 change in `src/nus/nus_system.cpp`:

- `ec_point_urls_to_pc()` becomes `ec_point_urls_to_nintendo()`: the six URL buffers
  (+0x990, +0xa90, +0xb90, +0xc90, +0xe90, +0x1090) get Nintendo's real service URLs and the
  eight URL fields (+0x970..+0x98c) point at them, in both EC objects (primary and nup):
  - +0x970 ECS `https://ecs.wup.shop.nintendo.net/ecs/services/ECommerceSOAP`
  - +0x974 IAS `https://ias.wup.shop.nintendo.net/ias/services/IdentityAuthenticationSOAP`
  - +0x978 CAS `https://cas.wup.shop.nintendo.net/cas/services/CatalogingSOAP`
  - +0x97c NUS `https://nus.wup.shop.nintendo.net/nus/services/NetUpdateSOAP`
  - +0x980/+0x984 -> +0xe90 and +0x988/+0x98c -> +0x1090:
    `http://ccs.cdn.wup.shop.nintendo.net/ccs/download`
  - Diag: `nus-system: ec url buf0..5 at <addr> ok=1`, `ec url ptrs ... ok=1`, `ec url host
    http://ccs.cdn.wup.shop.nintendo.net/ccs/download` (same for `urln`, the nup object). No PC
    address is compiled in any more.
- The diagnostic label tables of runs 25/26 are removed (`s_ec_labels[21]`,
  `s_ec_natural_4004[30]`, `ec_label_4069()`): NIM runs with its stock error codes again (no
  pool writes; only the connected flag and the URL buffers/pointers are written). Runs 22-27
  used the labels to find the EC gate; with real URLs they are not needed.
- Unchanged: ticket plant, icon/shop host repair, task list + same-title remove before the
  register call, `ec_probe("before"/"after")`, `ec_force_connected()`, task list after a failed
  register, 45 s follow.

Checks on the Mac (plain HTTP, UA `WiiU/PBOS-4.0/5.5.5E`, the exact URLs the register call
builds):

| URL | answer | TMD facts |
|---|---|---|
| `http://ccs.cdn.wup.shop.nintendo.net/ccs/download/0005000010162E00/tmd.16?deviceId=22617388126&accountId=85768119` (Mario Party 10) | 200, 9748 B | type 0x100, version 16, 107 contents (12 hashed), 3,167,256,936 B with h3 |
| `http://ccs.cdn.wup.shop.nintendo.net/ccs/download/0005000010145D00/tmd.0?deviceId=22617388126&accountId=85768119` (Super Mario 3D World) | 200, 5236 B | type 0x100, version 0, 13 contents (9 hashed), 1,784,643,824 B with h3 |
| `http://ccs.cdn.wup.shop.nintendo.net/ccs/download/00050000101CA800/tmd.0?deviceId=22617388126&accountId=85768119` | 200, 5140 B | sha256 `1ea7b0fb...f54f` (same as the repo TMD) |

The same bytes come back with and without the `deviceId`/`accountId` query (sha256 equal for
the three TMDs and for the `00000000` contents of the two new titles); `tmd.16` also answers
206 to a `Range` request. Every file of both TMDs is on NUS: all 119 files of MP10 (107
contents + 12 `.h3`) and all 22 files of SM3DW (13 contents + 9 `.h3`) answer 206 to `Range:
bytes=0-0` with a `Content-Range` size equal to the TMD. The NUS gets no POST for these: the
register path only fetches files.

Build: `wiiu-eshop.wps` 7,253,251 bytes, MD5 `e2ae395e915243e0d3ef834932a02e4b`, sha256
`f959cad8...ee47`; on the SD card. **Not yet run on the console.**

Run 28 console result: **the Download Management downloads and installs from Nintendo NUS for
every title.** The user confirmed Super Mario 3D World `0005000010145D00` v0 installed and is
playable. The 11:01 diag copy shows `RegisterTitlePackageTask -> 0000000000 code=0` and task
`state=1 done=5236` (the TMD size; the copy ends there). Run 29 changes only the store UI
(Download Management is the main title-page button; see `CHANGELOG.md`), not the NIM route.
