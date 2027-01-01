#!/usr/bin/env python3
"""Host benchmark: old extract-to-SD workload vs new two-pack workload.

No Wii U is used. It replays the same file operations the plugin does (8 KiB chunks like the
old extractor and the eShop FSA sink) on the host filesystem, and counts them. Host timings are
NOT Wii U SD-card timings; the operation counts and byte counts are exact for the real packs.
"""
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import pack_store

STORE = ROOT / "shop" / "ninja" / "store"
CHUNK = 8192
CORE = ROOT / "store-pack" / "wiiu-eshop-core.pack"
ART = ROOT / "store-pack" / "wiiu-eshop-art.pack"
OLD_PACK_SIZE = 73952282  # store-pack/wiiu-eshop-store.pack in commit 7fa6230


def chunked_write(f, data, chunk=CHUNK):
    writes = 0
    for i in range(0, len(data), chunk):
        f.write(data[i:i + chunk])
        writes += 1
    return writes


def main():
    core, art = pack_store.collect()
    files = [(rel, path, size) for rel, path, size in core + art]
    total_bytes = sum(size for _, _, size in files)
    dirs = sorted({str(Path(rel).parent) for rel, _, _ in files if str(Path(rel).parent) != "."})
    old_extract_writes = sum(max(1, (size + CHUNK - 1) // CHUNK) if size else 1 for _, _, size in files)

    print("pack split (from actual packs):")
    print("  core %d files, %d bytes" % (len(core), sum(s for _, _, s in core)))
    print("  art  %d files, %d bytes" % (len(art), sum(s for _, _, s in art)))
    print("  total %d files, %d bytes; directories under store/: %d" % (len(files), total_bytes, len(dirs)))
    print("  old pack in HEAD: %d bytes; new packs total: %d bytes (+%d, %.2f%%)"
          % (OLD_PACK_SIZE, CORE.stat().st_size + ART.stat().st_size,
             CORE.stat().st_size + ART.stat().st_size - OLD_PACK_SIZE,
             100.0 * (CORE.stat().st_size + ART.stat().st_size - OLD_PACK_SIZE) / OLD_PACK_SIZE))
    print("  bytes before the store can open: old %d, new core %d (%.1f%% less)"
          % (OLD_PACK_SIZE, CORE.stat().st_size, 100.0 * (1 - CORE.stat().st_size / OLD_PACK_SIZE)))

    dl_core_writes = (CORE.stat().st_size + CHUNK - 1) // CHUNK
    dl_art_writes = (ART.stat().st_size + CHUNK - 1) // CHUNK
    print("SD write calls (8 KiB chunks):")
    print("  old: download %d + extract %d = %d data writes, plus %d file creates/opens + %d mkdirs"
          % ((OLD_PACK_SIZE + CHUNK - 1) // CHUNK, old_extract_writes,
             (OLD_PACK_SIZE + CHUNK - 1) // CHUNK + old_extract_writes, len(files), len(dirs) + 2))
    print("  new: download %d + %d + 2 marker writes = %d data writes, 2 file creates/opens (no mkdirs)"
          % (dl_core_writes, dl_art_writes, dl_core_writes + dl_art_writes + 2))

    with tempfile.TemporaryDirectory(prefix="wiiu-eshop-bench-") as tmp:
        tmp = Path(tmp)
        # Old: write every extracted file in 8 KiB chunks (the old extractor loop).
        old_dir = tmp / "old"
        old_dir.mkdir()
        for d in dirs:
            (old_dir / d).mkdir(parents=True, exist_ok=True)
        t0 = time.perf_counter()
        writes = 0
        for rel, path, size in files:
            data = path.read_bytes()
            with open(old_dir / rel, "wb") as f:
                writes += chunked_write(f, data) if data else 1
        t1 = time.perf_counter()
        old_time = t1 - t0
        old_expected = old_extract_writes

        # New: write the two packs in 8 KiB chunks (same chunks as the eShop FSA sink).
        new_dir = tmp / "new"
        new_dir.mkdir()
        t0 = time.perf_counter()
        new_writes = 0
        for pack in (CORE, ART):
            with open(new_dir / pack.name, "wb") as f:
                with open(pack, "rb") as src:
                    while True:
                        chunk = src.read(CHUNK)
                        if not chunk:
                            break
                        f.write(chunk)
                        new_writes += 1
        t1 = time.perf_counter()
        new_time = t1 - t0
        assert writes == old_expected, (writes, old_expected)
        print("host replay (8 KiB writes to a temporary folder, not a Wii U SD card):")
        print("  old extract: %.3f s, %d files, %d write calls" % (old_time, len(files), writes))
        print("  new packs:   %.3f s, 2 files, %d write calls" % (new_time, new_writes))
        if new_time > 0:
            print("  host replay ratio old/new: %.1fx" % (old_time / new_time))

        # Old-style asset reads: open each extracted file and read it in 8 KiB chunks.
        t0 = time.perf_counter()
        for rel, path, size in files:
            with open(old_dir / rel, "rb") as f:
                while f.read(CHUNK):
                    pass
        t1 = time.perf_counter()
        old_read = t1 - t0
        # New-style read: open the pack once and read the file's data at its offset in 8 KiB chunks.
        # Use the packed layout offsets without a lookup to measure the data read cost alone;
        # the lookup itself is timed by tools/pack_probe/check.sh.
        t0 = time.perf_counter()
        with open(CORE, "rb") as cf, open(ART, "rb") as af:
            import struct
            def header(f):
                f.seek(0)
                raw = f.read(64)
                fmt = "<8s14I"
                return struct.unpack(fmt, raw)[1:]
            # Read each asset like the server: one 136-byte index record read (lookup), then
            # seek to the data offset and stream it in 8 KiB chunks.
            for pack_file in (cf, af):
                f = pack_file
                total, nfiles, recsize, csize, ccount, moff, msize, ioff, isize, hoff, hsize, hb, doff, dsize = header(f)
                for i in range(nfiles):
                    f.seek(ioff + i * recsize)
                    rec = f.read(recsize)
                    off, size = struct.unpack("<II", rec[128:136])
                    f.seek(off)
                    done = 0
                    while done < size:
                        b = f.read(min(CHUNK, size - done))
                        if not b:
                            break
                        done += len(b)
        t1 = time.perf_counter()
        new_read = t1 - t0
        print("host asset-read replay (all %d files, no HTTP):" % len(files))
        print("  old extracted files: %.3f s (open + 8 KiB reads per file)" % old_read)
        print("  new packs:           %.3f s (open pack, seek/read each asset in 8 KiB chunks)" % new_read)
        if new_read > 0:
            print("  host replay ratio old/new: %.1fx" % (old_read / new_read))


if __name__ == "__main__":
    main()
