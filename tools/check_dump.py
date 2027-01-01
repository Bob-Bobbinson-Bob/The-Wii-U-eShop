#!/usr/bin/env python3
"""Check the Phase 0 console dump and record SHA-256 hashes.

Reads only. Checks the four required files:
- Download Management: scope.rpx (under the Dumpling backup or dm/)
- Nintendo eShop: the applet RPX (wave.rpx under the Dumpling backup or eshop/)
- SLC libraries: nn_nim.rpl and nn_ndm.rpl (under slc/, the dump root, or anywhere)

Each file must start with the Cafe OS ELF magic (7f 45 4c 46 01 02 01 ca fe,
e_type 0xFE01), must not be zero-filled, and must convert to a plain ELF with
tools/rpx2elf.py (this inflates every zlib section, so truncated files fail).

With --manifest, write <dump>/SHA256SUMS.txt for the original dump files. It
skips the converted copies in phase1/ and analysis folders decomp*/ at the dump
root. The manifest is written only when all four required files pass; invalid
copies are left out. The input files are never changed.

Usage: python3 tools/check_dump.py [dump_root] [--manifest]
"""
import argparse
import hashlib
import os
import re
import sys
import tempfile
from pathlib import Path

try:
    import rpx2elf
except ImportError:  # allow running from another directory
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import rpx2elf

MAGIC = b'\x7fELF\x01\x02\x01\xca\xfe'
SLC_REF_SIZE = {'nn_nim.rpl': 40128, 'nn_ndm.rpl': 7808}  # Cemu wiki (5.5.x)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def check_binary(path):
    """Return (error, size, sha256). error is None when the file is valid."""
    try:
        size = path.stat().st_size
        with open(path, 'rb') as f:
            head = f.read(64)
            f.seek(0)
            all_zero = not any(f.read(1 << 20))
        digest = sha256_file(path)
    except OSError as exc:
        return 'cannot read: %s' % exc, 0, None
    if size == 0:
        return 'file is empty', size, digest
    if all_zero:
        return 'all bytes are zero (failed or bad copy)', size, digest
    if head[:len(MAGIC)] != MAGIC:
        return 'bad header %s (expected %s)' % (head[:10].hex(), MAGIC.hex()), size, digest
    try:
        with tempfile.TemporaryDirectory(prefix='check_dump_') as td:
            rpx2elf.convert(str(path), os.path.join(td, 'out.elf'))
    except (OSError, ValueError) as exc:
        return 'rpx2elf failed: %s' % exc, size, digest
    return None, size, digest


def find_first(root, patterns):
    for pattern in patterns:
        hits = sorted(p for p in root.glob(pattern) if p.is_file())
        if hits:
            return hits[0]
    return None


def app_info(rpx_path):
    """Read title_id and title_version from the app.xml next to the RPX."""
    xml = rpx_path.parent / 'app.xml'
    try:
        text = xml.read_text(encoding='utf-8-sig', errors='replace')
    except OSError:
        return ''
    tid = re.search(r'<title_id[^>]*>\s*([0-9A-Fa-f]+)\s*</title_id>', text)
    ver = re.search(r'<title_version[^>]*>\s*([0-9A-Fa-f]+)\s*</title_version>', text)
    parts = []
    if tid:
        parts.append('title %s' % tid.group(1).upper())
    if ver:
        raw = ver.group(1)
        parts.append('version 0x%s (%d)' % (raw.upper(), int(raw, 16)))
    return ' / '.join(parts)


def slc_candidates(root, name):
    ordered = []
    for rel in ('slc/' + name, name):
        path = root / rel
        if path.is_file():
            ordered.append(path)
    for path in sorted(root.rglob(name)):
        if path.is_file() and path not in ordered:
            ordered.append(path)
    return ordered


def main(argv=None):
    ap = argparse.ArgumentParser(description='Check the Phase 0 Wii U dump.')
    ap.add_argument('dump_root', nargs='?', default='wiiudumps', help='dump folder (default: wiiudumps)')
    ap.add_argument('--manifest', action='store_true', help='write SHA256SUMS.txt when all checks pass')
    args = ap.parse_args(argv)

    root = Path(args.dump_root)
    if not root.is_dir():
        print('error: dump folder not found: %s' % root, file=sys.stderr)
        return 2
    print('Dump root: %s' % root)

    ok_all = True
    invalid_paths = set()

    # Download Management and eShop applet (from the Dumpling backup or manual layout).
    apps = [
        ('Download Management scope.rpx', [
            'Dumpling/System Applications/Download Management/code/scope.rpx',
            '**/Download Management/code/scope.rpx', 'dm/code/scope.rpx', '**/scope.rpx']),
        ('Nintendo eShop applet RPX', [
            'Dumpling/System Applications/Nintendo eShop/code/wave.rpx',
            '**/Nintendo eShop/code/*.rpx', 'eshop/code/*.rpx', '**/eshop/code/*.rpx']),
    ]
    for label, patterns in apps:
        path = find_first(root, patterns)
        if path is None:
            ok_all = False
            print('FAIL  %-28s missing' % label)
            continue
        err, size, digest = check_binary(path)
        info = app_info(path)
        if err:
            ok_all = False
            invalid_paths.add(path.resolve())
            print('FAIL  %-28s %s  %s  sha256 %s' % (label, path, err, digest))
        else:
            print('OK    %-28s %s  %d bytes  sha256 %s%s'
                  % (label, path, size, digest, ('  ' + info) if info else ''))

    # SLC libraries. Check every copy; prefer slc/<name>, then the dump root.
    for name in ('nn_nim.rpl', 'nn_ndm.rpl'):
        candidates = slc_candidates(root, name)
        if not candidates:
            ok_all = False
            print('FAIL  %-28s missing (console: storage_slc/sys/title/00050010/1000400a/code/%s)'
                  % (name, name))
            continue
        valid = None
        errors = []
        for path in candidates:
            err, size, digest = check_binary(path)
            if err is None:
                if valid is None:
                    valid = (path, size, digest)
            else:
                errors.append((path, err, size, digest))
                invalid_paths.add(path.resolve())
        if valid is None:
            ok_all = False
            for path, err, size, digest in errors:
                print('FAIL  %-28s %s  %s%s' % (name, path, err,
                                                ('  sha256 %s' % digest) if digest else ''))
            print('      Re-copy %s from the console (see docs/PHASE0_DUMP_CHECKLIST.md).' % name)
            continue
        path, size, digest = valid
        note = ''
        ref = SLC_REF_SIZE.get(name)
        if ref and size != ref:
            note = '  note: reference size for 5.5.x is %d bytes' % ref
        print('OK    %-28s %s  %d bytes  sha256 %s%s' % (name, path, size, digest, note))
        for bad_path, err, _, _ in errors:
            print('      warning: invalid copy excluded from the manifest (delete it): %s (%s)'
                  % (bad_path, err))

    # Optional extra.
    for path in slc_candidates(root, 'nn_ec.rpl')[:1]:
        err, size, digest = check_binary(path)
        print('INFO  %-28s %s  %s' % ('nn_ec.rpl (optional)', path,
                                       ('%d bytes  sha256 %s' % (size, digest)) if err is None else err))

    if args.manifest:
        if not ok_all:
            print('\nSHA256SUMS.txt not written: fix the failed items first.')
        else:
            manifest = root / 'SHA256SUMS.txt'
            entries = []
            for path in sorted(p for p in root.rglob('*') if p.is_file()):
                if path.name in ('.DS_Store', 'SHA256SUMS.txt') or path.name.endswith('.part'):
                    continue
                rel_parts = path.relative_to(root).parts
                if rel_parts[0] == 'phase1' or rel_parts[0].startswith('decomp'):
                    continue
                if path.resolve() in invalid_paths:
                    continue
                entries.append('%s  %s' % (sha256_file(path), path.relative_to(root).as_posix()))
            manifest.write_text('\n'.join(entries) + '\n', encoding='utf-8')
            print('\nWrote %s (%d files).' % (manifest, len(entries)))

    if ok_all:
        print('\nAll required files are valid.')
        return 0
    print('\nSome required files are missing or invalid. See docs/PHASE0_DUMP_CHECKLIST.md.')
    return 1


if __name__ == '__main__':
    sys.exit(main())
