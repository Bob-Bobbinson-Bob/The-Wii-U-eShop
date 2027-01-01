#!/usr/bin/env python3
"""Fetch the OSv10 SLC RPL files from FTPiiU (read-only on the console).

FTPiiU Plugin must run on the Wii U with "Allow access to system files" set to
true. No FTP user name or password is needed: FTPiiU accepts empty credentials.
This script only lists folders and uses RETR (download); it never uploads,
deletes, moves or changes anything on the console.

It walks from /storage_slc one folder at a time through
sys/title/00050010/1000400a/code, matches every name against the real folder
listing without regard to case, prints each level and any server error, and
probes /storage_mlc for the same OS title folder if needed. It downloads
nn_nim.rpl and nn_ndm.rpl from the first code folder that lists them, checks
each file with tools/check_dump.py (Cafe OS ELF magic 7f 45 4c 46 01 02 01 ca fe,
not zero-filled, full rpx2elf.py conversion), and saves valid files under
wiiudumps/slc/. A failed or invalid download is never kept. When no code folder
can be listed, the probe log is saved to wiiudumps/slc/probe.txt. When a
required RPL is not in the folder listing, the listing is saved to
wiiudumps/slc/code-listing.txt.

Usage: python3 tools/fetch_slc_rpl.py <console-ip> [port] [--out wiiudumps/slc] [--extra]
"""
import argparse
import ftplib
import os
import posixpath
import sys
import tempfile
from pathlib import Path

try:
    from check_dump import check_binary
except ImportError:  # allow running from another directory
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from check_dump import check_binary

SLC_ROOT = '/storage_slc'
MLC_ROOT = '/storage_mlc'
TITLE_CHAIN = ('title', '00050010', '1000400a', 'code')
REQUIRED = ('nn_nim.rpl', 'nn_ndm.rpl')
OPTIONAL = ('nn_ec.rpl',)
NET_ERRORS = (OSError, ftplib.Error, EOFError)


def connect(host, port):
    ftp = ftplib.FTP()
    ftp.connect(host, port, timeout=30)
    try:
        ftp.login('', '')
    except ftplib.error_perm:
        ftp.login('anonymous', 'anonymous@')
    ftp.set_pasv(True)
    ftp.voidcmd('TYPE I')
    return ftp


def entry_name(entry):
    return posixpath.basename(entry.rstrip('/'))


def list_dir(ftp, path):
    """Return (sorted names, None) on success, or (None, error text). Tries NLST, then LIST."""
    errors = []
    try:
        entries = ftp.nlst(path)
        names = sorted({n for n in (entry_name(e) for e in entries if e) if n not in ('.', '..')})
        return names, None
    except NET_ERRORS as exc:
        errors.append('NLST: %s' % exc)
    try:
        lines = []
        ftp.retrlines('LIST ' + path, lines.append)
    except NET_ERRORS as exc:
        errors.append('LIST: %s' % exc)
        return None, '; '.join(errors)
    names = set()
    for line in lines:
        parts = line.split()
        if parts:
            name = entry_name(parts[-1])
            if name not in ('.', '..'):
                names.add(name)
    return sorted(names), None


def find_ci(names, wanted):
    """Return the real entry name that matches wanted, ignoring case, or None."""
    if wanted in names:
        return wanted
    low = wanted.lower()
    for name in names:
        if name.lower() == low:
            return name
    return None


def short_list(names, limit=16):
    if not names:
        return '(empty)'
    text = ', '.join(names[:limit])
    if len(names) > limit:
        text += ', ... (+%d more)' % (len(names) - limit)
    return text


def walk_code(ftp, root, log):
    """Walk from root to the OS title code folder. Appends lines to log.

    Returns (code_path, code_names) or None. Every folder is listed and matched
    by its real name, so a capitalization or layout difference shows up in log.
    """
    names, err = list_dir(ftp, root)
    if names is None:
        log.append('%s: cannot list (%s)' % (root, err))
        return None
    log.append('%s: %s' % (root, short_list(names)))
    if find_ci(names, 'sys') is not None:
        chain = ('sys',) + TITLE_CHAIN
    elif find_ci(names, 'title') is not None:
        chain = TITLE_CHAIN
    else:
        log.append('%s: no sys or title folder%s' % (root, ' (folder is empty)' if not names else ''))
        return None
    path = root
    for part in chain:
        match = find_ci(names, part)
        if match is None:
            log.append('%s: no "%s" entry (has: %s)' % (path, part, short_list(names, 40)))
            return None
        path = path + '/' + match
        names, err = list_dir(ftp, path)
        if names is None:
            log.append('%s: cannot list (%s)' % (path, err))
            return None
        if part == 'code':
            log.append('%s has %d entries: %s' % (path, len(names), short_list(names, 100)))
        else:
            log.append('  %s: %s' % (path, short_list(names, 12)))
    return path, names


def fetch_file(ftp, remote, name, out_dir):
    """Download one file, validate it, and keep it only when valid. Returns True on ok/skip."""
    required = name in REQUIRED
    dest = out_dir / name
    tmp_fd, tmp_name = tempfile.mkstemp(prefix=name + '.', suffix='.part', dir=str(out_dir))
    tmp = Path(tmp_name)
    print('\nFetching %s ...' % remote)
    try:
        with os.fdopen(tmp_fd, 'wb') as f:
            ftp.retrbinary('RETR ' + remote, f.write, blocksize=65536)
        err, size, digest = check_binary(tmp)
        if err:
            print('%s  %s: %s (download discarded)' % ('FAIL' if required else 'skip', name, err))
            tmp.unlink()
            return not required
        os.replace(tmp, dest)
        print('OK    %s: %d bytes  sha256 %s' % (dest, size, digest))
        return True
    except ftplib.error_perm as exc:
        if tmp.exists():
            tmp.unlink()
        if required:
            print('FAIL  %s: %s' % (name, exc))
            print('      The server could not open that path; see the level lines above.')
            return False
        print('skip  %s: %s (optional)' % (name, exc))
        return True
    except NET_ERRORS as exc:
        if tmp.exists():
            tmp.unlink()
        print('%s  %s: %s (download discarded)' % ('FAIL' if required else 'skip', name, exc))
        return not required


def main(argv=None):
    ap = argparse.ArgumentParser(description='Fetch nn_nim.rpl and nn_ndm.rpl from FTPiiU.')
    ap.add_argument('host', help='Wii U IP address shown in the FTPiiU menu')
    ap.add_argument('port', nargs='?', type=int, default=21, help='FTP port (default: 21)')
    ap.add_argument('--out', default='wiiudumps/slc', help='output folder (default: wiiudumps/slc)')
    ap.add_argument('--extra', action='store_true', help='also fetch nn_ec.rpl if it exists')
    args = ap.parse_args(argv)

    out_dir = Path(args.out)

    try:
        ftp = connect(args.host, args.port)
    except NET_ERRORS as exc:
        print('error: cannot connect to %s:%d: %s' % (args.host, args.port, exc), file=sys.stderr)
        print('Check the IP and port in the FTPiiU menu (L + D-pad Down + Minus) and that '
              '"Enable FTPiiU" is true.', file=sys.stderr)
        return 1

    out_dir.mkdir(parents=True, exist_ok=True)
    names = list(REQUIRED) + (list(OPTIONAL) if args.extra else [])
    ok = True
    probe_lines = []
    try:
        try:
            ftp.cwd('/')
        except NET_ERRORS:
            pass
        print('Logged in to %s:%d with empty user name and password (normal for FTPiiU).'
              % (args.host, args.port))
        root_names, root_err = list_dir(ftp, '/')
        if root_names is not None:
            root_line = 'FTP root (%d entries): %s' % (len(root_names), ', '.join(root_names))
            print(root_line)
            probe_lines.append(root_line)
            if 'storage_slc' not in root_names:
                print('NOTE  storage_slc is not visible in the FTP root.')
                print('      In the FTPiiU menu (L + D-pad Down + Minus), set "Enable FTPiiU" and')
                print('      "Allow access to system files" to true, close the menu, then run this again.')
        else:
            print('warning: could not list the FTP root (%s)' % root_err)

        # Walk /storage_slc first, then /storage_mlc as an alternate copy of the OS title.
        chosen = None
        candidates = []
        for root in (SLC_ROOT, MLC_ROOT):
            header = 'Looking for the OS title under %s (sys/title/00050010/1000400a/code):' % root
            print('\n' + header)
            probe_lines.append('')
            probe_lines.append(header)
            log = []
            res = walk_code(ftp, root, log)
            for line in log:
                print(line)
                probe_lines.append(line)
            if res is None:
                continue
            code_path, code_names = res
            candidates.append((code_path, code_names))
            have = [n for n in REQUIRED if find_ci(code_names, n) is not None]
            if len(have) == len(REQUIRED):
                chosen = (code_path, code_names)
                break
            if root == SLC_ROOT:
                print('NOTE  %s does not list both required RPLs; checking %s as an alternate.'
                      % (code_path, MLC_ROOT))
        if chosen is None and candidates:
            chosen = candidates[0]

        if chosen is None:
            print('\nFAIL  No OS title code folder could be listed under %s or %s.'
                  % (SLC_ROOT, MLC_ROOT))
            print('      Read the level lines above: they show the first folder or listing that failed.')
            print('      storage_slc in the FTP root means the login and system-file setting are OK.')
            print('      No FTP user account is needed; FTPiiU always uses empty credentials.')
            print('      If %s cannot be listed or is empty, the FTPiiU Aroma plugin cannot read '
                  'the SLC mount.' % SLC_ROOT)
            print('      Next steps are in docs/PHASE0_DUMP_CHECKLIST.md (section 3, 553 troubleshooting):')
            print('      reboot and retry, or use Cafe-Xplorer or Tiramisu + FTPiiU Everywhere.')
            probe_file = out_dir / 'probe.txt'
            probe_file.write_text('\n'.join(probe_lines) + '\n', encoding='utf-8')
            print('Probe log saved to %s' % probe_file)
            for name in names:
                print('FAIL  %s: OS title folder not reachable' % name)
            ok = False
        else:
            code_path, code_names = chosen
            print('\nUsing %s (%d entries):' % (code_path, len(code_names)))
            matches = {name: find_ci(code_names, name) for name in names}
            for name in names:
                match = matches[name]
                if match is not None:
                    state = 'listed as %s' % match if match != name else 'listed'
                elif name in REQUIRED:
                    state = 'NOT in listing'
                else:
                    state = 'not present (optional)'
                print('  %-14s %s' % (name, state))
            if any(matches[name] is None for name in REQUIRED):
                listing_file = out_dir / 'code-listing.txt'
                listing_file.write_text('\n'.join(code_names) + '\n', encoding='utf-8')
                print('Full folder listing saved to %s' % listing_file)
            for name in names:
                match = matches[name]
                if match is None:
                    if name in REQUIRED:
                        print('FAIL  %s: not in the folder listing (see above)' % name)
                        ok = False
                    else:
                        print('skip  %s: not in the folder listing (optional)' % name)
                    continue
                remote = posixpath.join(code_path, match)
                if not fetch_file(ftp, remote, name, out_dir):
                    ok = False
    finally:
        try:
            ftp.quit()
        except NET_ERRORS:
            pass

    if ok:
        print('\nBoth required OS title libraries are saved and valid.')
        if chosen and chosen[0].startswith(MLC_ROOT + '/'):
            print('Note: files came from %s, not storage_slc.' % chosen[0])
        print('Next: python3 tools/check_dump.py wiiudumps --manifest')
        return 0
    print('\nOne or more required files failed. Nothing invalid was kept.', file=sys.stderr)
    return 1


if __name__ == '__main__':
    sys.exit(main())
