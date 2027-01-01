# Phase 0 — dump checklist

**Goal:** copy the four Phase 0 files from the console to this Mac, read-only, and record their
hashes. This is step 1 of [the research plan](DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md).

**Dump folder:** `wiiudumps/` at the repo root. It is in `.gitignore`; never commit its files.

**Status (2026-12-20): Phase 0 files are in place and valid.** This console is EUR. All four
required files are in `wiiudumps/` and pass `python3 tools/check_dump.py wiiudumps --manifest`
(`All required files are valid.`): DM `scope.rpx`, eShop `wave.rpx`, `nn_nim.rpl` and
`nn_ndm.rpl`. The SLC RPLs are in the dump root (`wiiudumps/nn_nim.rpl`, `wiiudumps/nn_ndm.rpl`).
`wiiudumps/SHA256SUMS.txt` lists every original dump file (not `phase1/` or `decomp*/`), and `wiiudumps/INFO.md` holds the hashes,
sizes and versions. The record in `wiiudumps/INFO.md` is complete: latest firmware, EUR console,
SLC RPLs copied with FileZilla, copy-only confirmed. §6 is fully ticked.

## 1. What to copy

| Item | Title ID | Console path | File to keep |
|---|---|---|---|
| Download Management (DM) | `00050030-1001810A` | `storage_mlc/sys/title/00050030/1001810A/` | `code/scope.rpx` (copy the whole title folder) |
| eShop applet | `00050030-1001410A` | `storage_mlc/sys/title/00050030/1001410A/` | main `.rpx` in `code/` (copy the whole title folder) |
| NIM library | OS title `00050010-1000400A` | `storage_slc/sys/title/00050010/1000400a/code/` | `nn_nim.rpl` |
| NDM library | OS title `00050010-1000400A` | `storage_slc/sys/title/00050010/1000400a/code/` | `nn_ndm.rpl` |

The table shows the USA IDs. Use the row for your console's region: DM `00050030-1001820A` (EUR),
`00050030-1001800A` (JPN); eShop applet `00050030-1001420A` (EUR), `00050030-1001400A` (JPN).
This console is EUR: the dumped folders are DM `00050030-1001820A` (version `0x0060` = 96) and
eShop applet `00050030-1001420A` (version `0x0083` = 131). The store catalogue lists all three
applet IDs (`NUS_CATALOGUE.md`). If a folder is missing, check the region first. Optional extra:
`nn_ec.rpl` from the same SLC `code/` folder.

**Safety:** copy only. Do not upload, delete, rename or move anything on the console. Do not edit
`storage_slc` or `storage_mlc`. Put the files under `wiiudumps/`; `wiiudumps/` and `dumps/` are in
`.gitignore`, so the files never enter git.

## 2. Route A — Dumpling (DM and eShop)

Dumpling writes title folders (`code/`, `content/`, `meta/`) to SD or USB. Its system app list
includes both DM and eShop (`MCP_APP_TYPE_DOWNLOAD_MANAGEMENT` and `MCP_APP_TYPE_ESHOP` in
`titles.cpp`).

1. Install Dumpling (Homebrew App Store, or unzip the latest release from
   <https://github.com/dumpling-app/dumpling/releases> to the SD root). Start it on the Wii U.
2. Main menu: `Dump Wii U applications (e.g. Friend List, eShop etc.)`.
3. Move to `Download Management` and press **A** (the box changes `□` → `■`). Move to the eShop
   entry (`Nintendo eShop` or `eShop`) and press **A**. Press **+** (Start Dumping). If one title
   is missing from the list, use Route B for it.
4. Options: set `Dump Destination` to the SD card (or USB), then select `[Confirm]` and press **A**.
5. Wait for `Dumping successfully finished`. Exit Dumpling, power off, and put the SD card in the Mac.
6. The dump is in `Dumpling/System Applications/<app name>/` with `code/`, `content/`, `meta/`.
   Copy the whole `Dumpling` folder to `wiiudumps/` (done for this console):

   ```sh
   cp -R "/Volumes/<SD>/Dumpling" wiiudumps/
   ```

   The folder with `code/scope.rpx` is DM (`Download Management`); the folder with `code/wave.rpx`
   is the eShop applet (`Nintendo eShop`).
7. Dumpling does not dump the SLC OS title. Do Route B for `nn_nim.rpl` and `nn_ndm.rpl`.

## 3. Route B — FTPiiU Plugin (SLC files; can also do DM and eShop)

1. Install (skip if already installed): download the latest FTPiiU Plugin release from
   <https://github.com/wiiu-env/ftpiiu_plugin/releases> (`v0.4.5` at the time of writing) and copy
   `ftpiiu.wps` to `sd:/wiiu/environments/aroma/plugins/`. It needs WiiUPluginLoaderBackend in
   `sd:/wiiu/environments/aroma/modules/` (Aroma installs it). Reboot.
2. On the GamePad press **L + D-pad Down + Minus**. Open `FTPiiU`.
3. Set `Enable FTPiiU` = `true` and `Allow access to system files` = `true`. It is off by default;
   while it is off, only the SD card and the current app are visible. Note the IP and port shown.
   Close the menu to apply the changes.
4. Connect from the Mac with an FTP client (FileZilla or Cyberduck: host = IP, port = port, user
   and password empty, passive mode, binary transfer) or with the repo helper:

   ```sh
   python3 tools/fetch_slc_rpl.py <IP> <PORT>   # default port 21; saves to wiiudumps/slc/
   ```

   Do not use Finder's `ftp://` mount for these files: it fails with error -36 and can leave a
   zero-filled file. The helper uses only listing and download commands (read-only on the console)
   and absolute FTP paths from `/` (so it works with any FTPiiU default folder). It walks from
   `/storage_slc` one folder at a time, matches each name against the real listing (ignoring case),
   prints every level and every server error, and probes `/storage_mlc` for the same OS title
   folder as an alternate source. It checks the ELF header, zero data and a full `rpx2elf`
   conversion, and writes only valid files. If no `code/` folder can be listed, it saves the probe
   log to `wiiudumps/slc/probe.txt`. If a required RPL is not in the listing, it saves the listing
   to `wiiudumps/slc/code-listing.txt`.
5. Copy, read-only. The DM and eShop folders are already in `wiiudumps/Dumpling/`; for the SLC
   libraries:
   - `storage_slc/sys/title/00050010/1000400a/code/nn_nim.rpl` → `wiiudumps/slc/`
   - `storage_slc/sys/title/00050010/1000400a/code/nn_ndm.rpl` → `wiiudumps/slc/`
   - optional: `storage_slc/sys/title/00050010/1000400a/code/nn_ec.rpl` → `wiiudumps/slc/`

   The console folder is lowercase `1000400a` (Cemu wiki and console boot logs). Some guides write
   `1000400A`. The helper reads the real folder name from the listing, so it works with either
   spelling.

   For the title folders if Route B is used for them, copy the **contents** (`code/`, `content/`,
   `meta/`), not the folder itself:
   - contents of `storage_mlc/sys/title/00050030/1001820A/` (EUR) → `wiiudumps/dm/`
   - contents of `storage_mlc/sys/title/00050030/1001420A/` (EUR) → `wiiudumps/eshop/`

   With system file access on, the FTP root shows `storage_mlc`, `storage_slc`, `storage_usb` and
   `fs` (the SD card is under `fs/vol/external01/`). `nn_nim.rpl` is a normal part of that folder
   (about 40,128 bytes on 5.5.x): DM's `scope.rpx` and the eShop's `wave.rpx` both import `nn_nim`,
   and OSv10 provides it. If you do not see it, you are probably in the Dumpling backup (it does not
   contain SLC files) or your FTP listing was cut off. The helper prints the folder listing and saves
   it to `wiiudumps/slc/code-listing.txt` when an expected RPL is not listed; keep that file.
6. When done, turn `Allow access to system files` off (or `Enable FTPiiU` off) and close the menu.
7. If an RPL is not in that `code/` folder, list the folder and keep the listing; do not change
   anything on the SLC. Fallback: OSv10 (title ID `00050010-1000400A`; `v15848` is 5.5.5, `v15702`
   is 5.5.0-5.5.4) can be downloaded from NUS with JNUSTool and the console's common key:
   `java -jar JNUSTool.jar 000500101000400A -file '.*'`. The decrypted `code/` folder contains
   `nn_nim.rpl` and `nn_ndm.rpl`.
8. If the helper stops with `553 No such file or directory` (or `550` on a folder listing):
   FTPiiU sends 553 when its check on the parent folder fails. The helper's level lines show the
   first folder that failed and the entries it found in the folder above. Check these in order:
   - **No FTP user account is needed.** FTPiiU has no accounts and always accepts an empty user
     name and password. Do not create a user.
   - **`storage_slc` is not in the FTP root:** system file access is off, or the plugin is older
     than v0.4.2 (old default folder is not `/`). Set `Allow access to system files` = true, close
     the menu, and run the helper again. The helper uses absolute paths.
   - **`storage_slc` is in the FTP root, but `/storage_slc` cannot be listed or is empty:** the
     FTPiiU Plugin's SLC mount is not readable in this setup. FTPiiU shows an empty folder when
     its SLC mount cannot be read. FTPiiU Plugin has known bugs with system
     files from some clients: issue #62 (I/O error with curlftpfs; the `LIST -a` part is fixed in
     v0.4.4) and issue #73 (wrong file type and permissions on SLC files; still open). Do not
     change SLC files. Try, in order:
     1. Reboot the Wii U. Update Aroma and FTPiiU Plugin to the latest version (v0.4.5,
        2026-04-19), set `Allow access to system files` = true again, and run the helper.
     2. Café-Xplorer, on the console (Aroma app). Download `Cafe-Xplorer.wuhb` from
        <https://github.com/Sudachi-E/Cafe-Xplorer/releases> (V3.0, 2026-12-11) and copy it to
        `sd:/wiiu/apps/`. Start it on the Wii U, press **Y**, enable `Full Wii U Filesystem
        Access`, and close the menu. Open `storage_slc/sys/title/00050010/1000400a/code`, copy
        `nn_nim.rpl` and `nn_ndm.rpl` to the SD card, then copy them from the SD card on the Mac
        to `wiiudumps/slc/`. Copy only; never move, rename or delete SLC files.
     3. Tiramisu with FTPiiU Everywhere from the Homebrew Launcher, then run the helper again.
        Users in issues #62 and #73 report that FTPiiU Everywhere works where the Aroma plugin
        fails.
     4. NUS fallback (step 7): OSv10 from NUS with JNUSTool and the console's common key. Record
        the title version; it can be newer than the console firmware. Use it only when the
        console routes do not work, and note the source in `wiiudumps/INFO.md`.
   - **`/storage_slc` lists real folders, but a deeper level has no expected entry:** the console
     layout differs from `sys/title/00050010/1000400a/code`. Keep `wiiudumps/slc/probe.txt` (or
     `code-listing.txt`) and tell me. The helper prints the entries it found.

## 4. Expected layout

```text
wiiudumps/
  Dumpling/System Applications/Download Management/code/scope.rpx
  Dumpling/System Applications/Download Management/code/app.xml
  Dumpling/System Applications/Download Management/meta/meta.xml
  Dumpling/System Applications/Nintendo eShop/code/wave.rpx
  Dumpling/System Applications/Nintendo eShop/code/app.xml
  Dumpling/System Applications/Nintendo eShop/meta/meta.xml
  nn_nim.rpl
  nn_ndm.rpl
  nn_ec.rpl            (optional)
  SHA256SUMS.txt
  INFO.md
```

This dump has the two SLC RPLs in the dump root (as shown). `tools/check_dump.py` also accepts
them in `slc/` (the helper's default output folder) and accepts the flat `dm/` + `eshop/` layout.
Diagnostic files (`slc/probe.txt`, `slc/code-listing.txt`) are only needed when a copy fails.

## 5. Hashes and versions to record

Record SHA-256 of the **original console files**. A hash of a decompressed copy is a separate
record; the console files stay untouched.

**Required hashes (SHA-256):**

| File | Why |
|---|---|
| DM `scope.rpx` | Pins the DM applet that Phase 1 notes refer to |
| eShop applet `.rpx` (`wave.rpx`) | Pins the eShop applet |
| `nn_nim.rpl` | Pins the NIM library that DM and the eShop call |
| `nn_ndm.rpl` | Pins the NDM library |

**Also record:**

- `nn_ec.rpl` SHA-256, if present (not present in this dump).
- SHA-256 and size of every other file in the DM folder and the eShop folder (the manifest
  covers all dump files).
- Size in bytes of each of the four required files.
- From the DM and eShop `code/app.xml` files (if present): `title_id` and `title_version`
  (the raw 2-byte hex string).
- Console firmware version (System Settings, bottom corner), Aroma version, Inkay version, dump
  date, and dump tool/version (Dumpling V2.7.2 or FTPiiU v0.4.5).

Run this from the repo root after the files are copied:

```sh
python3 tools/check_dump.py wiiudumps --manifest
```

The script checks the four required files (ELF magic `7f 45 4c 46 01 02 01 ca fe`, not zero-filled,
and a full `rpx2elf.py` conversion that inflates every zlib section), prints size and SHA-256 for
each, and writes `wiiudumps/SHA256SUMS.txt` for the original dump files (it skips `phase1/` and
`decomp*/` at the dump root). It writes the manifest only
when all four required files pass. Manual equivalent:

```sh
cd wiiudumps
find . -type f ! -path './phase1/*' ! -path './decomp*/*' ! -name .DS_Store ! -name SHA256SUMS.txt | LC_ALL=C sort | while IFS= read -r f; do shasum -a 256 "$f"; done > SHA256SUMS.txt
cat SHA256SUMS.txt
shasum -a 256 "Dumpling/System Applications/Download Management/code/scope.rpx" \
  "Dumpling/System Applications/Nintendo eShop/code/wave.rpx" nn_nim.rpl nn_ndm.rpl
grep -E 'title_id|title_version' \
  "Dumpling/System Applications/Download Management/code/app.xml" \
  "Dumpling/System Applications/Nintendo eShop/code/app.xml"
```

Write the version facts into `wiiudumps/INFO.md`. The four required hashes are the lines for
`scope.rpx`, the eShop `.rpx`, `nn_nim.rpl` and `nn_ndm.rpl` in `SHA256SUMS.txt`:

```md
| Field | Value |
|---|---|
| Date | |
| Console firmware | e.g. 5.5.5 E |
| Aroma / Inkay version | |
| Dump tool | Dumpling V2.7.2 / FTPiiU v0.4.5 |
| DM title ID / version | from DM `code/app.xml` |
| eShop applet title ID / version | from eShop `code/app.xml` |
```

## 6. Done when

- [x] `wiiudumps/Dumpling/System Applications/Download Management/code/scope.rpx` exists
- [x] `wiiudumps/Dumpling/System Applications/Nintendo eShop/code/wave.rpx` exists
- [x] `wiiudumps/nn_nim.rpl` and `wiiudumps/nn_ndm.rpl` exist and
      `python3 tools/check_dump.py wiiudumps` passes
- [x] `SHA256SUMS.txt` and `INFO.md` exist in `wiiudumps/`
- [x] Nothing on the console was changed (copy-only, confirmed by the console owner)

The record fields in `wiiudumps/INFO.md` are filled and the checklist is complete. After any edit
to `INFO.md`, rerun `python3 tools/check_dump.py wiiudumps --manifest` from the repo root so
`SHA256SUMS.txt` records the new `INFO.md` hash.

Phase 1 uses converted copies in `wiiudumps/phase1/`, made with `python3 tools/rpx2elf.py`
(it decompresses the zlib sections, applies relocations, adds `.tramp` import trampolines and
writes a plain ELF for `rea`; never the originals). REA rejects raw `.rpx`/`.rpl` files (`e_type`
`0xFE01`), so the converter is required. Phase 1 notes are in `docs/DM_SCOPE_NOTES.md`.

## 7. Current status (2026-12-20)

Phase 0 files are in `wiiudumps/`, and `python3 tools/check_dump.py wiiudumps --manifest` prints
`All required files are valid.` Sizes, SHA-256 and versions are recorded in `wiiudumps/INFO.md`;
hashes for every original dump file are in `wiiudumps/SHA256SUMS.txt`. State of the four files:

- DM `scope.rpx` (`wiiudumps/Dumpling/System Applications/Download Management/code/scope.rpx`):
  515,264 bytes, title `000500301001820A`, version `0x0060` (96). OK.
- eShop `wave.rpx` (`wiiudumps/Dumpling/System Applications/Nintendo eShop/code/wave.rpx`):
  1,385,600 bytes, title `000500301001420A`, version `0x0083` (131). OK.
- `nn_nim.rpl` (`wiiudumps/nn_nim.rpl`): 40,128 bytes, from the OS title folder
  `storage_slc/sys/title/00050010/1000400a/code/`. OK.
- `nn_ndm.rpl` (`wiiudumps/nn_ndm.rpl`): 7,808 bytes, same console folder. It replaced the earlier
  all-zero copy. OK.

The checker's "OK" means the file has the Cafe OS ELF magic `7f 45 4c 46 01 02 01 ca fe`, is not
zero-filled, and completes a full `rpx2elf.py` conversion. The two SLC RPLs sit in the dump root;
`tools/check_dump.py` accepts that or `wiiudumps/slc/`.

**Earlier problems, now closed:** FTPiiU showed `storage_slc` in the root but returned `550`/`553`
for `/storage_slc/sys/title/00050010/1000400A/code`, and Finder gave error -36 and left a zero-filled
`nn_ndm.rpl` (7,808 bytes). The valid copies are in place now. If this happens again on another
console, the FTP troubleshooting in §3 step 8 and the step-by-step helper still apply.

**Phase 1 status (2026-12-20):** static analysis is done. Converted copies are in
`wiiudumps/phase1/` (`scope.elf`, `wave.elf`, `nn_nim.elf`, `nn_ndm.elf`), made with
`python3 tools/rpx2elf.py` from the validation copies; originals are unchanged. The function map,
info fields and button call map are in `docs/DM_SCOPE_NOTES.md`. Phase 2 (console trace) has not
started.
