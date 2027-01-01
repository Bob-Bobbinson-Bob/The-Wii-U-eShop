#!/usr/bin/env python3
"""Analyze the log files from the Phase 2 Download Management tracer.

Reads the dm-tracer-*.log files copied from sd:/wiiu/ and prints:
- the permission probe results for the Menu, eShop and DM processes;
- eShop MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy configs and
  RegisterTitlePackageTask calls, with all 0x18 config bytes decoded;
- DM internal hook status (scope.rpx address patches) and call timeline;
- DM daemon, scheduler, package list and icon database results;
- dedup counts and a checklist for the Phase 2 questions.

The script only reads files. It does not change the logs.

Usage: python3 tools/dm_tracer/analyze_logs.py [logs_dir_or_files ...] [--verbose]
"""
import argparse
import re
import sys
from pathlib import Path

HOOK_NAMES = ['load_list(0x200247c)', 'setSched(0x2003628)', 'pkgTask(0x2003cf0)']
DEDUP_NAMES = [
    'eShop GetTitlePackageInfos',
    'DM GetTitlePackageInfos',
    'DM GetIconDatabaseEntries',
    'DM GetDaemonStatus',
]

FS_STATUS_NAMES = {
    0: 'FS_STATUS_OK',
    -1: 'FS_STATUS_CANCELLED',
    -2: 'FS_STATUS_END',
    -3: 'FS_STATUS_MAX',
    -4: 'FS_STATUS_ALREADY_OPEN',
    -5: 'FS_STATUS_EXISTS',
    -6: 'FS_STATUS_NOT_FOUND',
    -7: 'FS_STATUS_NOT_FILE',
    -8: 'FS_STATUS_NOT_DIR',
    -9: 'FS_STATUS_ACCESS_ERROR',
    -10: 'FS_STATUS_PERMISSION_ERROR',
    -11: 'FS_STATUS_FILE_TOO_BIG',
    -12: 'FS_STATUS_STORAGE_FULL',
    -13: 'FS_STATUS_JOURNAL_FULL',
    -14: 'FS_STATUS_UNSUPPORTED_CMD',
    -15: 'FS_STATUS_MEDIA_NOT_READY',
    -17: 'FS_STATUS_MEDIA_ERROR',
    -18: 'FS_STATUS_CORRUPTED',
    -0x400: 'FS_STATUS_FATAL_ERROR',
}

DYNLOAD_STATUS_NAMES = {
    0: 'OS_DYNLOAD_OK',
    0xBAD10002: 'OS_DYNLOAD_OUT_OF_MEMORY',
    0xBAD1000E: 'OS_DYNLOAD_INVALID_NOTIFY_PTR',
    0xBAD1000F: 'OS_DYNLOAD_INVALID_MODULE_NAME_PTR',
    0xBAD10010: 'OS_DYNLOAD_INVALID_MODULE_NAME',
    0xBAD10011: 'OS_DYNLOAD_INVALID_ACQUIRE_PTR',
    0xBAD10012: 'OS_DYNLOAD_EMPTY_MODULE_NAME',
    0xBAD10017: 'OS_DYNLOAD_INVALID_ALLOCATOR_PTR',
    0xBAD1002F: 'OS_DYNLOAD_OUT_OF_SYSTEM_MEMORY',
    0xBAD10031: 'OS_DYNLOAD_TLS_ALLOCATOR_LOCKED',
    0xFFFFFFFA: 'OS_DYNLOAD_MODULE_NOT_FOUND',
}

FP_STATUS_NAMES = {
    0: 'FUNCTION_PATCHER_RESULT_SUCCESS',
    -1: 'FUNCTION_PATCHER_RESULT_MODULE_NOT_FOUND',
    -2: 'FUNCTION_PATCHER_RESULT_MODULE_MISSING_EXPORT',
    -3: 'FUNCTION_PATCHER_RESULT_UNSUPPORTED_VERSION',
    -0x10: 'FUNCTION_PATCHER_RESULT_INVALID_ARGUMENT',
    -0x11: 'FUNCTION_PATCHER_RESULT_PATCH_NOT_FOUND',
    -0x12: 'FUNCTION_PATCHER_RESULT_UNSUPPORTED_STRUCT_VERSION',
    -0x20: 'FUNCTION_PATCHER_RESULT_LIB_UNINITIALIZED',
    -0x21: 'FUNCTION_PATCHER_RESULT_UNSUPPORTED_COMMAND',
    -0x1000: 'FUNCTION_PATCHER_RESULT_UNKNOWN_ERROR',
}

TYPE_MEANING = {0: 'game/demo', 1: 'update', 2: 'DLC'}
DEVICE_MEANING = {0: 'auto/unknown', 1: 'internal (NAND)', 2: 'USB'}
ACTION_MEANING = {0: 'none (0)', 1: 'install now', 2: 'install on next start'}

PREFIX_RE = re.compile(r'^\[(?P<ts>\d{2}:\d{2}:\d{2}\.\d{3}) (?P<proc>[a-z]+)\] (?P<msg>.*)$')
BANNER_RE = re.compile(r'^==== dm-tracer (?P<ver>\S+) loaded: title=(?P<tid>[0-9A-Fa-f]+) \((?P<tag>[a-z]+)\) ====$')
LIFECYCLE_RE = re.compile(r'^dm-tracer: (?P<event>[A-Z_]+)$')
MAKE_CALL_RE = re.compile(
    r'^eShop MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy: call tid=(?P<tid>[0-9A-Fa-f]{16}) '
    r'arg2=(?P<arg2>-?\d+) \(0x(?P<arg2_hex>[0-9A-Fa-f]+)\) '
    r'arg3=(?P<arg3>-?\d+) \(0x(?P<arg3_hex>[0-9A-Fa-f]+)\)$')
CONFIG_LINE_RE = re.compile(
    r'^(?P<label>.+?): tid=(?P<tid>[0-9A-Fa-f]{16}) ver=(?P<ver>\d+) type=(?P<type>\d+) '
    r'dev1=(?P<dev1>\d+) b0e=(?P<b0e>\d+) dev2=(?P<dev2>\d+) u32_10=(?P<u32_10>\d+) '
    r'\(0x(?P<u32_10_hex>[0-9A-Fa-f]+)\) b14=(?P<b14>\d+) b15=(?P<b15>\d+) '
    r'action=(?P<action>\d+) b17=(?P<b17>\d+) raw=(?P<raw>[0-9a-fA-F]+)$')
REG_CONTENTS_RE = re.compile(
    r'^eShop RegisterTitlePackageTask: contents=(?P<ptr>\S+) numContents=(?P<num>\d+)'
    r'(?: first=\[(?P<first>[^\]]*)\])?')
REG_RESULT_RE = re.compile(
    r'^eShop RegisterTitlePackageTask: -> res=0x(?P<res>[0-9A-Fa-f]{8}) r4=0x(?P<r4>[0-9A-Fa-f]{8})$')
UNREG_RE = re.compile(
    r'^(?P<who>eShop|DM) UnregisterTitlePackageTask: (?P<kind>call packageId|packageId)=(?P<pkg>[0-9A-Fa-f]{16})'
    r'(?: -> res=0x(?P<res>[0-9A-Fa-f]{8}) r4=0x(?P<r4>[0-9A-Fa-f]{8}))?$')
GETNUM_RE = re.compile(r'^(?P<who>eShop|DM) GetNumTitlePackages: -> (?P<n>\d+)$')
LISTPKG_RE = re.compile(
    r'^(?P<who>eShop ListTitlePackages|DM ListTitlePackagesStatically)\(max=(?P<max>\d+)\): '
    r'-> res=0x(?P<res>[0-9A-Fa-f]{8}) r4=0x(?P<r4>[0-9A-Fa-f]{8}) ids=\[(?P<ids>[^\]]*)\](?P<more>.*)$')
INFOS_RE = re.compile(
    r'^(?P<who>(?:eShop|DM) GetTitlePackageInfos): res=0x(?P<res>[0-9A-Fa-f]{8}) '
    r'r4=0x(?P<r4>[0-9A-Fa-f]{8}) count=(?P<count>\d+) ids=\[(?P<ids>[^\]]*)\](?P<more>.*)$')
INFO_RE = re.compile(
    r'^  info\[(?P<i>\d+)\] tid=(?P<tid>[0-9A-Fa-f]{16}) ver=(?P<ver>\d+) type=(?P<type>\d+) '
    r'dev1=(?P<dev1>\d+) b0e=(?P<b0e>\d+) dev2=(?P<dev2>\d+) b14=(?P<b14>\d+) b15=(?P<b15>\d+) '
    r'act=(?P<act>\d+) b17=(?P<b17>\d+) total=(?P<total>[0-9A-Fa-f]{16}) done=(?P<done>[0-9A-Fa-f]{16}) '
    r'err=(?P<err0>[0-9A-Fa-f]{8})(?P<err1>[0-9A-Fa-f]{8}) state=(?P<state>\d+) raw=(?P<raw>[0-9a-fA-F]+)$')
DEDUP_RE = re.compile(
    r'^(?P<name>[^:]+): (?P<count>\d+) identical call\(s\) since the last '
    r'(?:logged change \(total calls (?P<total>\d+)\)|change)$')
DM_RPL_RE = re.compile(
    r'^DM RPL: name=(?P<name>.+?) textAddr=0x(?P<text>[0-9A-Fa-f]+) textOffset=0x(?P<offset>[0-9A-Fa-f]+) '
    r'textSize=0x(?P<size>[0-9A-Fa-f]+) dataAddr=0x(?P<daddr>[0-9A-Fa-f]+) dataSize=0x(?P<dsize>[0-9A-Fa-f]+)$')
FP_INIT_RE = re.compile(r'^DM hooks: FunctionPatcher_InitLibrary -> (?P<status>.+?) \((?P<code>-?\d+)\)$')
HOOK_CHECK_RE = re.compile(
    r'^DM hook (?P<name>.+?): scope text=0x(?P<text>[0-9A-Fa-f]+) offset=0x(?P<offset>[0-9A-Fa-f]+) '
    r'addr=0x(?P<addr>[0-9A-Fa-f]+) code=(?P<c0>[0-9A-Fa-f]{8}) (?P<c1>[0-9A-Fa-f]{8}) '
    r'\(expect (?P<e0>[0-9A-Fa-f]{8}) (?P<e1>[0-9A-Fa-f]{8})\)$')
HOOK_SKIP_RE = re.compile(r'^DM hook (?P<name>.+?): SKIP \((?P<reason>.*)\)$')
HOOK_PATCH_RE = re.compile(
    r'^DM hook (?P<name>.+?): AddFunctionPatch -> (?P<status>.+?) \((?P<code>-?\d+)\) '
    r'handle=(?P<handle>\d+) patchedNow=(?P<now>\d+)$')
DM_EVENT_RE = re.compile(
    r'^DM (?P<kind>load_list|setSched|pkgTask)\(0x[0-9A-Fa-f]+(?:, vtable\+0x6c)?\): '
    r'(?P<phase>call|done) (?P<rest>.*)$')
DM_SCHED_BYTES_RE = re.compile(
    r'^DM QuerySchedulerStatus: res=0x(?P<res>[0-9A-Fa-f]{8}) bytes=(?P<b0>[0-9A-Fa-f]{2}) '
    r'(?P<b1>[0-9A-Fa-f]{2}) (?P<b2>[0-9A-Fa-f]{2}) (?P<b3>[0-9A-Fa-f]{2}) '
    r'\((?P<v0>\d+),(?P<v1>\d+),(?P<v2>\d+),(?P<v3>\d+)\)$')
DM_SCHED_ERR_RE = re.compile(
    r'^DM QuerySchedulerStatus: res=0x(?P<res>[0-9A-Fa-f]{8}) r4=0x(?P<r4>[0-9A-Fa-f]{8})$')
DM_ICON_RE = re.compile(
    r'^DM GetIconDatabaseEntries: res=0x(?P<res>[0-9A-Fa-f]{8}) r4=0x(?P<r4>[0-9A-Fa-f]{8}) '
    r'count=(?P<count>\d+) id0=(?P<id0>[0-9A-Fa-f]{16})$')
DM_ICON_ENTRY_RE = re.compile(
    r'^  entry\[(?P<i>\d+)\] id=(?P<id>[0-9A-Fa-f]{16}) first40=(?P<hex>[0-9a-fA-F]+)$')
DM_DAEMON_OK_RE = re.compile(
    r'^DM GetDaemonStatus\(daemon=(?P<daemon>\d+)\): -> res=0x(?P<res>[0-9A-Fa-f]{8}) '
    r'status=(?P<status>\d+) \(0x(?P<status_hex>[0-9A-Fa-f]+)\)$')
DM_DAEMON_ERR_RE = re.compile(
    r'^DM GetDaemonStatus\(daemon=(?P<daemon>\d+)\): -> res=0x(?P<res>[0-9A-Fa-f]{8}) '
    r'r4=0x(?P<r4>[0-9A-Fa-f]{8}) \(status not read\)$')


def fmt_fs(code):
    if code is None:
        return 'not logged'
    if isinstance(code, str):
        return code
    name = FS_STATUS_NAMES.get(code)
    if name:
        return '%s (%d, 0x%08X)' % (name, code, code & 0xFFFFFFFF)
    return 'error %d (0x%08X)' % (code, code & 0xFFFFFFFF)


def fmt_dynload(code):
    if code is None:
        return 'not logged'
    u = code & 0xFFFFFFFF
    if u == 0:
        return 'OK (0)'
    name = DYNLOAD_STATUS_NAMES.get(u)
    if name:
        return '%s (%d, 0x%08X)' % (name, code, u)
    return 'error %d (0x%08X)' % (code, u)


def fmt_fp(code):
    name = FP_STATUS_NAMES.get(code)
    if name:
        return '%s (%d)' % (name, code)
    return 'status %d' % code


def fmt_res(value):
    if value == 0:
        return '0x00000000 (success)'
    if value & 0x80000000:
        return '0x%08X (failure)' % value
    return '0x%08X (success, non-zero)' % value


def fmt_title_id(value):
    return '%08X-%08X' % ((value >> 32) & 0xFFFFFFFF, value & 0xFFFFFFFF)


def parse_ids(text):
    return [x for x in text.split(',') if x]


def limit_items(items, verbose, cap):
    return items if verbose else items[:cap]


def fmt_ids(ids, more, verbose):
    shown = ids if verbose else ids[:12]
    return ','.join(shown) + (' ...' if len(ids) > len(shown) or more else '')


def fmt_counts(entries, verbose, cap):
    if not entries:
        return 'not logged'
    shown = [str(x['count']) for x in limit_items(entries, verbose, cap)]
    return ', '.join(shown) + (' ...' if len(entries) > len(shown) else '')


def decode_config(raw_hex):
    try:
        raw = bytes.fromhex(raw_hex)
    except ValueError:
        return {'raw_hex': raw_hex, 'invalid_hex': True}
    d = {'raw': raw, 'raw_hex': raw_hex.lower()}
    if len(raw) != 0x18:
        d['bad_len'] = len(raw)
        return d
    d['tid'] = int.from_bytes(raw[0:8], 'big')
    d['ver'] = int.from_bytes(raw[8:12], 'big')
    d['type'] = raw[0x0C]
    d['dev1'] = raw[0x0D]
    d['b0e'] = raw[0x0E]
    d['dev2'] = raw[0x0F]
    d['u32_10'] = int.from_bytes(raw[0x10:0x14], 'big')
    d['b14'] = raw[0x14]
    d['b15'] = raw[0x15]
    d['action'] = raw[0x16]
    d['b17'] = raw[0x17]
    return d


def print_config_block(out, title, raw_hex):
    d = decode_config(raw_hex)
    out.append('%s:' % title)
    out.append('    raw = %s' % raw_hex.lower())
    if d.get('invalid_hex'):
        out.append('    WARNING: config raw is not valid hex')
        return
    if 'bad_len' in d:
        out.append('    WARNING: config raw length is %d bytes, expected 24' % d['bad_len'])
        return
    out.append('    0x00-0x07  title ID         : %016X (%s)' % (d['tid'], fmt_title_id(d['tid'])))
    out.append('    0x08-0x0B  title version    : %d (0x%08X)' % (d['ver'], d['ver']))
    out.append('    0x0C       title type       : %d (%s)' % (d['type'], TYPE_MEANING.get(d['type'], 'unknown')))
    out.append('    0x0D       install device 1 : %d (%s)' % (d['dev1'], DEVICE_MEANING.get(d['dev1'], 'unknown')))
    out.append('    0x0E       byte 0x0E        : %d (unknown)' % d['b0e'])
    out.append('    0x0F       install device 2 : %d (%s)' % (d['dev2'], DEVICE_MEANING.get(d['dev2'], 'unknown')))
    out.append('    0x10-0x13  u32 at 0x10      : 0x%08X (unknown)' % d['u32_10'])
    out.append('    0x14       byte 0x14        : %d (unknown)' % d['b14'])
    b15_note = 'PR #500: 1' + ('' if d['b15'] == 1 else ', DIFFERS from PR #500')
    out.append('    0x15       byte 0x15        : %d (%s)' % (d['b15'], b15_note))
    out.append('    0x16       post-download    : %d (%s)' % (d['action'], ACTION_MEANING.get(d['action'], 'unknown')))
    out.append('    0x17       byte 0x17        : %d (unknown)' % d['b17'])
    out.append('    unknown bytes (diff with PR #500): 0x0E=%02X  0x10-0x14=%s  0x17=%02X' %
               (d['b0e'], d['raw'][0x10:0x15].hex().upper(), d['b17']))


def bucket_answer(probe):
    if not probe:
        return '? (no probe data)'
    if probe.get('alloc_failed'):
        return '? (not tested: FSClient allocation failed)'
    if 'fsadd' not in probe:
        return '? (no FSAddClient line)'
    if probe['fsadd'] != 0:
        return 'NO (FSAddClient failed: %s)' % fmt_fs(probe['fsadd'])
    opened = probe.get('opendir')
    if opened == 'skipped':
        return '? (skipped after FSAddClient failure)'
    if opened is None:
        return '? (no FSOpenDir line)'
    if opened == 0:
        return 'YES (FSOpenDir OK)'
    return 'NO (%s)' % fmt_fs(opened)


def nim_answer(probe):
    if not probe or 'acquire_nim' not in probe:
        return '? (no probe data)'
    if probe['acquire_nim'] != 0:
        return 'NO (OSDynLoad_Acquire failed: %s)' % fmt_dynload(probe['acquire_nim'])
    if probe.get('findexport') is None:
        return 'YES (acquire OK; FindExport line missing)'
    if probe['findexport'] == 0:
        return 'YES (acquire OK, Initialize export OK)'
    return 'NO (acquire OK, FindExport failed: %s)' % fmt_dynload(probe['findexport'])


def ndm_answer(probe):
    if not probe or 'acquire_ndm' not in probe:
        return '? (no probe data)'
    if probe['acquire_ndm'] != 0:
        return 'NO (OSDynLoad_Acquire failed: %s)' % fmt_dynload(probe['acquire_ndm'])
    return 'YES (acquire OK)'


class Parser:
    def __init__(self):
        self.banners = []
        self.lifecycle = []
        self.probe_runs = {}
        self.probes = {}
        self.probe_notes = []
        self.makeconfig_calls = []
        self.configs = []
        self.register_calls = []
        self.register_results_orphan = []
        self.unregister = {'eshop': [], 'dm': []}
        self._pending_unreg = {'eshop': None, 'dm': None}
        self.getnum = {'eshop': [], 'dm': []}
        self.listpkgs = {'eshop': [], 'dm': []}
        self.infos = {'eshop': [], 'dm': []}
        self.dm_session = 0
        self.dm_rpl_count = None
        self.dm_rpl_errors = []
        self.dm_rpl = []
        self.fp_init = []
        self.hook_checks = {}
        self.hook_patches = {}
        self.hook_skips = []
        self.dm_events = []
        self.dm_sched = []
        self.dm_icons = []
        self.dm_daemon = []
        self.dedup = {name: [] for name in DEDUP_NAMES}
        self.unmatched = []
        self._pending_make = None
        self._pending_reg = None

    def feed(self, entry):
        msg = entry['msg']
        ts = entry['ts']
        proc = entry['proc']

        m = re.match(r'^probe: (.*)$', msg)
        if m:
            self._probe(ts, proc, m.group(1))
            return True

        m = BANNER_RE.match(msg)
        if m:
            if proc == 'dm' or m.group('tag') == 'dm':
                self.dm_session += 1
            self.banners.append({'ts': ts, 'proc': proc, 'title': m.group('tid').upper(), 'tag': m.group('tag'),
                                 'version': m.group('ver')})
            return True

        m = LIFECYCLE_RE.match(msg)
        if m:
            self.lifecycle.append({'ts': ts, 'proc': proc, 'event': m.group('event')})
            return True

        m = MAKE_CALL_RE.match(msg)
        if m:
            call = {'ts': ts, 'tid': m.group('tid').upper(), 'arg2': int(m.group('arg2')),
                    'arg2_hex': m.group('arg2_hex').upper(), 'arg3': int(m.group('arg3')),
                    'arg3_hex': m.group('arg3_hex').upper(), 'config': None}
            self.makeconfig_calls.append(call)
            self._pending_make = call
            return True

        if msg == 'eShop RegisterTitlePackageTask: call: config=NULL':
            call = {'ts': ts, 'config': None, 'contents': None, 'result': None}
            self.register_calls.append(call)
            self._pending_reg = call
            return True

        m = CONFIG_LINE_RE.match(msg)
        if m:
            label = m.group('label')
            raw_hex = m.group('raw').lower()
            if label == 'eShop MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy: returned':
                cfg = {'ts': ts, 'raw_hex': raw_hex, 'source': 'MakeConfig returned'}
                self.configs.append(cfg)
                if self._pending_make is not None and self._pending_make.get('config') is None:
                    self._pending_make['config'] = cfg
                    self._pending_make = None
                return True
            if label == 'eShop RegisterTitlePackageTask: call':
                cfg = {'ts': ts, 'raw_hex': raw_hex, 'source': 'Register call'}
                self.configs.append(cfg)
                call = {'ts': ts, 'config': cfg, 'contents': None, 'result': None}
                self.register_calls.append(call)
                self._pending_reg = call
                return True
            return False

        m = REG_CONTENTS_RE.match(msg)
        if m:
            if self._pending_reg is not None:
                self._pending_reg['contents'] = {'ptr': m.group('ptr'), 'num': int(m.group('num')),
                                                 'first': m.group('first') or ''}
            return True

        m = REG_RESULT_RE.match(msg)
        if m:
            rec = {'ts': ts, 'res': int(m.group('res'), 16), 'r4': int(m.group('r4'), 16)}
            if self._pending_reg is not None and self._pending_reg.get('result') is None:
                self._pending_reg['result'] = rec
                self._pending_reg = None
            else:
                self.register_results_orphan.append(rec)
            return True

        m = UNREG_RE.match(msg)
        if m:
            key = 'eshop' if m.group('who') == 'eShop' else 'dm'
            pkg = m.group('pkg').upper()
            if m.group('res') is None:
                rec = {'ts': ts, 'pkg': pkg, 'res': None, 'r4': None, 'result_ts': None}
                self.unregister[key].append(rec)
                self._pending_unreg[key] = rec
            else:
                rec = {'ts': ts, 'pkg': pkg, 'res': int(m.group('res'), 16), 'r4': int(m.group('r4'), 16),
                       'result_ts': ts}
                pending = self._pending_unreg[key]
                if pending is not None and pending['pkg'] == pkg and pending['res'] is None:
                    pending['res'] = rec['res']
                    pending['r4'] = rec['r4']
                    pending['result_ts'] = ts
                    self._pending_unreg[key] = None
                else:
                    self.unregister[key].append(rec)
            return True

        m = GETNUM_RE.match(msg)
        if m:
            key = 'eshop' if m.group('who') == 'eShop' else 'dm'
            self.getnum[key].append({'ts': ts, 'count': int(m.group('n'))})
            return True

        m = LISTPKG_RE.match(msg)
        if m:
            key = 'eshop' if m.group('who').startswith('eShop') else 'dm'
            self.listpkgs[key].append({'ts': ts, 'max': int(m.group('max')), 'res': int(m.group('res'), 16),
                                       'r4': int(m.group('r4'), 16), 'ids': parse_ids(m.group('ids')),
                                       'more': bool(m.group('more').strip())})
            return True

        m = INFOS_RE.match(msg)
        if m:
            key = 'eshop' if m.group('who').startswith('eShop') else 'dm'
            snap = {'ts': ts, 'res': int(m.group('res'), 16), 'r4': int(m.group('r4'), 16),
                    'count': int(m.group('count')), 'ids': parse_ids(m.group('ids')), 'infos': [],
                    'not_read': False, 'more': bool(m.group('more').strip())}
            self.infos[key].append(snap)
            return True

        m = INFO_RE.match(msg)
        if m and proc in ('eshop', 'dm'):
            snaps = self.infos[proc]
            if snaps:
                snaps[-1]['infos'].append({
                    'i': int(m.group('i')), 'tid': m.group('tid').upper(), 'ver': int(m.group('ver')),
                    'type': int(m.group('type')), 'dev1': int(m.group('dev1')), 'b0e': int(m.group('b0e')),
                    'dev2': int(m.group('dev2')), 'b14': int(m.group('b14')), 'b15': int(m.group('b15')),
                    'act': int(m.group('act')), 'b17': int(m.group('b17')),
                    'total': m.group('total').upper(), 'done': m.group('done').upper(),
                    'err': (m.group('err0') + m.group('err1')).upper(), 'state': int(m.group('state')),
                    'raw': m.group('raw').lower()})
                return True

        if msg.startswith('  info blocks not read'):
            if proc in ('eshop', 'dm') and self.infos[proc]:
                self.infos[proc][-1]['not_read'] = True
                return True

        m = re.match(r'^  \.\.\. (\d+) more info blocks not shown$', msg)
        if m and proc in ('eshop', 'dm') and self.infos[proc]:
            self.infos[proc][-1]['hidden'] = int(m.group(1))
            return True

        m = DM_RPL_RE.match(msg)
        if m:
            self.dm_rpl.append({'ts': ts, 'session': self.dm_session, 'name': m.group('name'),
                                'text': int(m.group('text'), 16), 'offset': int(m.group('offset'), 16),
                                'size': int(m.group('size'), 16), 'daddr': int(m.group('daddr'), 16),
                                'dsize': int(m.group('dsize'), 16)})
            return True

        m = re.match(r'^DM RPL list: (\d+) entries$', msg)
        if m:
            self.dm_rpl_count = {'session': self.dm_session, 'count': int(m.group(1))}
            return True

        if msg == 'DM RPL list: OSDynLoad_GetRPLInfo failed':
            self.dm_rpl_errors.append(self.dm_session)
            return True

        m = FP_INIT_RE.match(msg)
        if m:
            self.fp_init.append({'ts': ts, 'session': self.dm_session, 'status': m.group('status'),
                                 'code': int(m.group('code'))})
            return True

        m = HOOK_CHECK_RE.match(msg)
        if m:
            rec = {'ts': ts, 'session': self.dm_session, 'text': int(m.group('text'), 16),
                   'offset': int(m.group('offset'), 16), 'addr': int(m.group('addr'), 16),
                   'c0': m.group('c0').upper(), 'c1': m.group('c1').upper(),
                   'e0': m.group('e0').upper(), 'e1': m.group('e1').upper()}
            rec['match'] = rec['c0'] == rec['e0'] and rec['c1'] == rec['e1']
            self.hook_checks[m.group('name')] = rec
            return True

        m = HOOK_SKIP_RE.match(msg)
        if m:
            self.hook_skips.append({'ts': ts, 'session': self.dm_session, 'name': m.group('name'),
                                    'reason': m.group('reason')})
            return True

        m = HOOK_PATCH_RE.match(msg)
        if m:
            self.hook_patches[m.group('name')] = {'ts': ts, 'session': self.dm_session, 'status': m.group('status'),
                                                  'code': int(m.group('code')), 'handle': int(m.group('handle')),
                                                  'now': int(m.group('now'))}
            return True

        m = DM_EVENT_RE.match(msg)
        if m:
            self.dm_events.append({'ts': ts, 'kind': m.group('kind'), 'phase': m.group('phase'),
                                   'rest': m.group('rest')})
            return True

        m = DM_SCHED_BYTES_RE.match(msg)
        if m:
            self.dm_sched.append({'ts': ts, 'res': int(m.group('res'), 16), 'ok': True,
                                  'bytes': [m.group('b0').upper(), m.group('b1').upper(), m.group('b2').upper(),
                                            m.group('b3').upper()],
                                  'values': [int(m.group('v%d' % i)) for i in range(4)]})
            return True

        m = DM_SCHED_ERR_RE.match(msg)
        if m:
            self.dm_sched.append({'ts': ts, 'res': int(m.group('res'), 16), 'r4': int(m.group('r4'), 16), 'ok': False})
            return True

        m = DM_ICON_RE.match(msg)
        if m:
            self.dm_icons.append({'ts': ts, 'res': int(m.group('res'), 16), 'r4': int(m.group('r4'), 16),
                                  'count': int(m.group('count')), 'id0': m.group('id0').upper(), 'entries': []})
            return True

        m = DM_ICON_ENTRY_RE.match(msg)
        if m and proc == 'dm' and self.dm_icons:
            self.dm_icons[-1]['entries'].append({'i': int(m.group('i')), 'id': m.group('id').upper(),
                                                 'hex': m.group('hex').lower()})
            return True

        m = DM_DAEMON_OK_RE.match(msg)
        if m:
            self.dm_daemon.append({'ts': ts, 'daemon': int(m.group('daemon')), 'res': int(m.group('res'), 16),
                                   'status': int(m.group('status')), 'ok': True})
            return True

        m = DM_DAEMON_ERR_RE.match(msg)
        if m:
            self.dm_daemon.append({'ts': ts, 'daemon': int(m.group('daemon')), 'res': int(m.group('res'), 16),
                                   'r4': int(m.group('r4'), 16), 'ok': False})
            return True

        m = DEDUP_RE.match(msg)
        if m and m.group('name') in self.dedup:
            self.dedup[m.group('name')].append({'ts': ts, 'count': int(m.group('count'))})
            return True

        return False

    def _probe(self, ts, proc, text):
        if text == 'FSClient/FSCmdBlock alloc failed':
            p = self.probes.setdefault(proc, {})
            self.probe_runs[proc] = self.probe_runs.get(proc, 0) + 1
            p.clear()
            p.update({'ts': ts, 'alloc_failed': True})
            return
        m = re.match(r'^FSAddClient -> (-?\d+) \(0x([0-9A-Fa-f]+)\)$', text)
        if m:
            p = self.probes.setdefault(proc, {})
            self.probe_runs[proc] = self.probe_runs.get(proc, 0) + 1
            p.clear()
            p.update({'ts': ts, 'fsadd': int(m.group(1))})
            return
        if text == 'FSOpenDir/FSGetStat skipped (FSAddClient failed)':
            p = self.probes.setdefault(proc, {})
            p['opendir'] = 'skipped'
            p['getstat'] = 'skipped'
            return
        m = re.match(r'^FSOpenDir\(/vol/slc/sys/rights/ticket/apps\) -> (-?\d+) \(0x([0-9A-Fa-f]+)\)$', text)
        if m:
            p = self.probes.setdefault(proc, {})
            p['opendir'] = int(m.group(1))
            return
        m = re.match(r'^FSGetStat\(/vol/slc/sys/rights/ticket/apps\) -> (-?\d+) \(0x([0-9A-Fa-f]+)\)$', text)
        if m:
            p = self.probes.setdefault(proc, {})
            p['getstat'] = int(m.group(1))
            return
        m = re.match(r'^OSDynLoad_Acquire\(nn_nim\.rpl\) -> (-?\d+) handle=(\S+)$', text)
        if m:
            p = self.probes.setdefault(proc, {})
            p['acquire_nim'] = int(m.group(1))
            p['nim_handle'] = m.group(2)
            return
        m = re.match(r'^OSDynLoad_FindExport\(nn_nim Initialize\) -> (-?\d+) addr=(\S+)$', text)
        if m:
            p = self.probes.setdefault(proc, {})
            p['findexport'] = int(m.group(1))
            p['findexport_addr'] = m.group(2)
            return
        m = re.match(r'^OSDynLoad_Acquire\(nn_ndm\.rpl\) -> (-?\d+) handle=(\S+)$', text)
        if m:
            p = self.probes.setdefault(proc, {})
            p['acquire_ndm'] = int(m.group(1))
            p['ndm_handle'] = m.group(2)
            return
        self.probe_notes.append({'ts': ts, 'proc': proc, 'text': text})


def dedup_stats(parser, name):
    events = parser.dedup[name]
    repeats = sum(e['count'] for e in events)
    last = events[-1] if events else None
    return {'events': len(events), 'repeats': repeats, 'last': last}


def print_infos(out, parser, key, verbose):
    snaps = parser.infos[key]
    label = 'eShop' if key == 'eshop' else 'DM'
    out.append('  %s GetTitlePackageInfos snapshots: %d' % (label, len(snaps)))
    if not snaps:
        return
    snap = snaps[-1]
    out.append('    latest at %s: count=%d res=%s r4=0x%08X' %
               (snap['ts'], snap['count'], fmt_res(snap['res']), snap['r4']))
    if snap['ids']:
        out.append('      ids=[%s]' % fmt_ids(snap['ids'], snap['more'], verbose))
    if snap['not_read']:
        out.append('      info blocks not read (result is not 0)')
    limit = len(snap['infos']) if verbose else min(len(snap['infos']), 8)
    for info in snap['infos'][:limit]:
        out.append('      info[%d] tid=%s ver=%d type=%d state=%d total=%s done=%s err=0x%s '
                   'dev1=%d dev2=%d action=%d b0e=%d b14=%d b15=%d b17=%d' %
                   (info['i'], fmt_title_id(int(info['tid'], 16)), info['ver'], info['type'], info['state'],
                    info['total'], info['done'], info['err'], info['dev1'], info['dev2'], info['act'],
                    info['b0e'], info['b14'], info['b15'], info['b17']))
    hidden = len(snap['infos']) - limit
    if hidden > 0:
        out.append('      ... %d more info block(s) not shown (use --verbose)' % hidden)
    if snap.get('hidden'):
        out.append('      ... %d more info block(s) were cut off by the tracer (only first 16 shown)' % snap['hidden'])


def build_report(parser, file_stats, verbose):
    out = []
    out.append('DM tracer log report')
    out.append('')

    # --- 1. logs ---------------------------------------------------------
    out.append('== 1. Logs ==')
    if not file_stats:
        out.append('  No dm-tracer log files found.')
    for st in file_stats:
        procs = ','.join(st['procs']) if st['procs'] else '-'
        out.append('  %s: %d line(s), procs=%s, first=%s, last=%s' %
                   (st['path'].name, st['lines'], procs, st['first_ts'] or '-', st['last_ts'] or '-'))
        if st['bad_lines']:
            out.append('    %d line(s) do not have the tracer prefix' % len(st['bad_lines']))
    exits = {}
    for ev in parser.lifecycle:
        if ev['event'] in ('ON_APPLICATION_ENDS', 'ON_APPLICATION_REQUESTS_EXIT', 'DEINITIALIZE_PLUGIN',
                           'ON_APPLICATION_START'):
            key = (ev['proc'], ev['event'])
            exits[key] = exits.get(key, 0) + 1
    if parser.banners:
        seen_b = {}
        for b in parser.banners:
            key = (b['proc'], b['title'])
            seen_b[key] = seen_b.get(key, 0) + 1
        out.append('  banners: ' + '; '.join('%s title=%s x%d' % (p, t, c) for (p, t), c in seen_b.items()))
    if exits:
        parts = ['%s %s x%d' % (proc, event, count) for (proc, event), count in sorted(exits.items())]
        out.append('  lifecycle: ' + '; '.join(parts))
    if parser.unmatched:
        out.append('  unmatched lines: %d (see --verbose)' % len(parser.unmatched))
    out.append('')

    # --- 2. probe --------------------------------------------------------
    out.append('== 2. Permission probe (Phase 2 step 6) ==')
    shown_procs = []
    for proc in ('menu', 'eshop', 'dm', 'other'):
        if proc in parser.probes or proc in parser.probe_runs:
            shown_procs.append(proc)
    if not shown_procs:
        out.append('  No probe lines found in the logs.')
    for proc in shown_procs:
        p = parser.probes.get(proc, {})
        runs = parser.probe_runs.get(proc, 0)
        out.append('  %s (%d run(s), latest at %s):' % (proc, runs, p.get('ts', '-')))
        if p.get('alloc_failed'):
            out.append('    FS checks                      : skipped (FSClient allocation failed)')
        else:
            out.append('    FSAddClient                    : %s' % fmt_fs(p.get('fsadd')))
            out.append('    FSOpenDir(ticket/apps)         : %s' % fmt_fs(p.get('opendir')))
            out.append('    FSGetStat(ticket/apps)         : %s' % fmt_fs(p.get('getstat')))
        acq = p.get('acquire_nim')
        out.append('    OSDynLoad_Acquire(nn_nim.rpl)  : %s handle=%s' %
                   (fmt_dynload(acq), p.get('nim_handle', '-')))
        if 'findexport' in p:
            out.append('    FindExport(nn_nim Initialize)  : %s addr=%s' %
                       (fmt_dynload(p.get('findexport')), p.get('findexport_addr', '-')))
        out.append('    OSDynLoad_Acquire(nn_ndm.rpl)  : %s handle=%s' %
                   (fmt_dynload(p.get('acquire_ndm')), p.get('ndm_handle', '-')))
    for note in parser.probe_notes:
        out.append('  probe note [%s %s]: %s' % (note['ts'], note['proc'], note['text']))
    out.append('  Probe answers:')
    for proc, label in (('menu', 'Wii U Menu'), ('eshop', 'eShop'), ('dm', 'DM')):
        p = parser.probes.get(proc)
        out.append('    %-10s bucket open = %s' % (label + ':', bucket_answer(p)))
        out.append('    %-10s nn_nim load = %s' % ('', nim_answer(p)))
        out.append('    %-10s nn_ndm load = %s' % ('', ndm_answer(p)))
    out.append('')

    # --- 3. eShop --------------------------------------------------------
    out.append('== 3. eShop task calls and configs (Phase 2 steps 3 and 4) ==')
    unique = {}
    for cfg in parser.configs:
        rec = unique.setdefault(cfg['raw_hex'], {'sources': [], 'count': 0, 'first_ts': cfg['ts']})
        if cfg['source'] not in rec['sources']:
            rec['sources'].append(cfg['source'])
        rec['count'] += 1
    out.append('  Unique configs captured: %d' % len(unique))
    for raw_hex, rec in unique.items():
        print_config_block(out, '  config x%d (%s, first at %s)' %
                           (rec['count'], ', '.join(rec['sources']), rec['first_ts']), raw_hex)
    if not unique:
        out.append('  No config bytes captured. The stock eShop on Pretendo shows only an error page,')
        out.append('  and the v1.6.0 store has no Grove page. Step D needs the old v1.5.16 store build;')
        out.append('  see docs/DM_PHASE2_TRACE.md section 3D.')

    out.append('')
    out.append('  MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy calls: %d' % len(parser.makeconfig_calls))
    show_calls = parser.makeconfig_calls if verbose else parser.makeconfig_calls[:20]
    for call in show_calls:
        cfg = call['config']
        cfg_text = ('raw=%s' % cfg['raw_hex']) if cfg else '(returned line missing)'
        out.append('    [%s] titleId=%s (%s) arg2=%d (0x%08X) arg3=%d (0x%08X) -> %s' %
                   (call['ts'], call['tid'], fmt_title_id(int(call['tid'], 16)), call['arg2'],
                    int(call['arg2_hex'], 16), call['arg3'], int(call['arg3_hex'], 16), cfg_text))
    if len(parser.makeconfig_calls) > len(show_calls):
        out.append('    ... %d more call(s) (use --verbose)' % (len(parser.makeconfig_calls) - len(show_calls)))

    out.append('  RegisterTitlePackageTask calls: %d' % len(parser.register_calls))
    show_reg = parser.register_calls if verbose else parser.register_calls[:20]
    for idx, call in enumerate(show_reg, 1):
        cfg = call['config']
        d = decode_config(cfg['raw_hex']) if cfg else None
        if d is None:
            cfg_text = '(no config line or NULL config)'
        elif d.get('invalid_hex'):
            cfg_text = 'raw=%s (invalid hex)' % cfg['raw_hex']
        elif 'bad_len' in d:
            cfg_text = 'raw=%s (%d bytes, expected 24)' % (cfg['raw_hex'], d['bad_len'])
        else:
            cfg_text = ('tid=%s ver=%d type=%d dev1=%d dev2=%d action=%d raw=%s' %
                        (fmt_title_id(d['tid']), d['ver'], d['type'], d['dev1'], d['dev2'], d['action'],
                         cfg['raw_hex']))
        out.append('    %d. [%s] config: %s' % (idx, call['ts'], cfg_text))
        contents = call['contents']
        if contents is None:
            out.append('       contents: (line missing)')
        elif contents['first']:
            out.append('       contents: numContents=%d first=[%s]' % (contents['num'], contents['first']))
        else:
            out.append('       contents: numContents=%d (no first list)' % contents['num'])
        res = call['result']
        if res is None:
            out.append('       result: (no result line)')
        else:
            out.append('       result: res=%s r4=0x%08X' % (fmt_res(res['res']), res['r4']))
    if len(parser.register_calls) > len(show_reg):
        out.append('    ... %d more call(s) (use --verbose)' % (len(parser.register_calls) - len(show_reg)))
    if not parser.register_calls:
        out.append('    (none captured)')
    for rec in parser.register_results_orphan:
        out.append('    unpaired result [%s]: res=%s r4=0x%08X' % (rec['ts'], fmt_res(rec['res']), rec['r4']))

    unreg_eshop = limit_items(parser.unregister['eshop'], verbose, 20)
    out.append('  UnregisterTitlePackageTask (eShop): %d call(s)' % len(parser.unregister['eshop']))
    for rec in unreg_eshop:
        res_text = fmt_res(rec['res']) if rec['res'] is not None else '(no result line)'
        out.append('    [%s] packageId=%s -> %s' % (rec['ts'], rec['pkg'], res_text))
    if len(parser.unregister['eshop']) > len(unreg_eshop):
        out.append('    ... %d more call(s) (use --verbose)' % (len(parser.unregister['eshop']) - len(unreg_eshop)))

    out.append('  GetNumTitlePackages (eShop): %s' % fmt_counts(parser.getnum['eshop'], verbose, 12))
    list_eshop = limit_items(parser.listpkgs['eshop'], verbose, 5)
    out.append('  ListTitlePackages (eShop): %d call(s)' % len(parser.listpkgs['eshop']))
    for rec in list_eshop:
        out.append('    [%s] max=%d res=%s ids=[%s]' %
                   (rec['ts'], rec['max'], fmt_res(rec['res']), fmt_ids(rec['ids'], rec['more'], verbose)))
    if len(parser.listpkgs['eshop']) > len(list_eshop):
        out.append('    ... %d more call(s) (use --verbose)' % (len(parser.listpkgs['eshop']) - len(list_eshop)))
    print_infos(out, parser, 'eshop', verbose)
    stats = dedup_stats(parser, 'eShop GetTitlePackageInfos')
    out.append('  eShop GetTitlePackageInfos dedup: %d logged repeat line(s), %d repeat(s) counted, last=%s' %
               (stats['events'], stats['repeats'], stats['last']['ts'] if stats['last'] else '-'))
    out.append('')

    # --- 4. DM -----------------------------------------------------------
    out.append('== 4. DM internal hooks and calls (Phase 2 step 5) ==')
    out.append('  DM sessions in log: %d (RPL and hook state below are from the latest run)' % parser.dm_session)
    rpl_count = parser.dm_rpl_count
    count_text = str(rpl_count['count']) if rpl_count and rpl_count['session'] == parser.dm_session else 'not logged'
    err_text = ' (OSDynLoad_GetRPLInfo failed)' if parser.dm_session in parser.dm_rpl_errors else ''
    out.append('  DM RPL list: %s%s' % (count_text, err_text))
    rpls = [r for r in parser.dm_rpl if r['session'] == parser.dm_session]
    if not rpls:
        out.append('  scope.rpx RPL lines: none')
    for rpl in rpls:
        out.append('  RPL: name=%s textAddr=0x%08X textOffset=0x%08X textSize=0x%X dataAddr=0x%08X dataSize=0x%X' %
                   (rpl['name'], rpl['text'], rpl['offset'], rpl['size'], rpl['daddr'], rpl['dsize']))
        if 'scope.rpx' in rpl['name'] and rpl['text'] != 0x02000000:
            out.append('    note: textAddr is not 0x02000000 (relocated load or a different layout)')
    inits = [i for i in parser.fp_init if i['session'] == parser.dm_session]
    for init in inits:
        out.append('  FunctionPatcher_InitLibrary: %s (%d)' % (init['status'], init['code']))
    if not inits:
        out.append('  FunctionPatcher_InitLibrary: not logged')
    active = 0
    for name in HOOK_NAMES:
        check = parser.hook_checks.get(name)
        if check is not None and check['session'] != parser.dm_session:
            check = None
        patch = parser.hook_patches.get(name)
        if patch is not None and patch['session'] != parser.dm_session:
            patch = None
        skip = [s for s in parser.hook_skips if s['name'] == name and s['session'] == parser.dm_session]
        out.append('  Hook %s:' % name)
        if not check and not patch and not skip:
            out.append('    no log lines in the latest DM run')
            continue
        if check:
            calc = (check['text'] + check['offset']) & 0xFFFFFFFF
            out.append('    scope: text=0x%08X offset=0x%X addr=0x%08X (text+offset=%s) code=%s %s expect=%s %s -> %s' %
                       (check['text'], check['offset'], check['addr'], 'MATCH' if calc == check['addr'] else 'MISMATCH',
                        check['c0'], check['c1'], check['e0'], check['e1'], 'MATCH' if check['match'] else 'MISMATCH'))
        for s in skip:
            out.append('    SKIP [%s]: %s' % (s['ts'], s['reason']))
        if patch:
            out.append('    patch: %s, handle=%d, patchedNow=%d' %
                       (fmt_fp(patch['code']), patch['handle'], patch['now']))
            if patch['status'] not in ('FUNCTION_PATCHER_RESULT_SUCCESS', ''):
                out.append('    patch status text: %s' % patch['status'])
        else:
            out.append('    patch: no AddFunctionPatch line')
        if check and check['match'] and patch and patch['code'] == 0 and patch['now'] == 1:
            active += 1
        elif check and check['match'] and patch and patch['code'] == 0 and patch['now'] == 0:
            out.append('    note: patch registered but patchedNow=0 (not applied yet)')
    out.append('  Internal hooks active: %d of %d' % (active, len(HOOK_NAMES)))
    out.append('')

    out.append('  Internal hook calls (load_list / setSched / pkgTask): %d event line(s)' % len(parser.dm_events))
    show_events = parser.dm_events if verbose else parser.dm_events[:80]
    for ev in show_events:
        out.append('    [%s] %s %s: %s' % (ev['ts'], ev['kind'], ev['phase'], ev['rest']))
    if len(parser.dm_events) > len(show_events):
        out.append('    ... %d more event(s) (use --verbose)' % (len(parser.dm_events) - len(show_events)))
    counts = {'load_list': 0, 'setSched': 0, 'pkgTask': 0}
    for ev in parser.dm_events:
        if ev['phase'] == 'call' and ev['kind'] in counts:
            counts[ev['kind']] += 1
    out.append('  Internal hook call counts (all runs): load_list=%d setSched=%d pkgTask=%d' %
               (counts['load_list'], counts['setSched'], counts['pkgTask']))

    unreg_dm = limit_items(parser.unregister['dm'], verbose, 20)
    out.append('  UnregisterTitlePackageTask (DM): %d call(s)' % len(parser.unregister['dm']))
    for rec in unreg_dm:
        res_text = fmt_res(rec['res']) if rec['res'] is not None else '(no result line)'
        out.append('    [%s] packageId=%s -> %s' % (rec['ts'], rec['pkg'], res_text))
    if len(parser.unregister['dm']) > len(unreg_dm):
        out.append('    ... %d more call(s) (use --verbose)' % (len(parser.unregister['dm']) - len(unreg_dm)))
    out.append('  GetNumTitlePackages (DM): %s' % fmt_counts(parser.getnum['dm'], verbose, 12))
    list_dm = limit_items(parser.listpkgs['dm'], verbose, 5)
    out.append('  ListTitlePackagesStatically (DM): %d call(s)' % len(parser.listpkgs['dm']))
    for rec in list_dm:
        out.append('    [%s] max=%d res=%s ids=[%s]' %
                   (rec['ts'], rec['max'], fmt_res(rec['res']), fmt_ids(rec['ids'], rec['more'], verbose)))
    if len(parser.listpkgs['dm']) > len(list_dm):
        out.append('    ... %d more call(s) (use --verbose)' % (len(parser.listpkgs['dm']) - len(list_dm)))

    out.append('  QuerySchedulerStatus: %d logged line(s)' % len(parser.dm_sched))
    sched_seen = {}
    for rec in parser.dm_sched:
        if rec['ok']:
            key = ('bytes', tuple(rec['bytes']))
            text = 'res=%s bytes=%s (%s) byte1=%d%s' % (fmt_res(rec['res']), ' '.join(rec['bytes']),
                                                         ','.join(str(v) for v in rec['values']), rec['values'][1],
                                                         ' -> paused' if rec['values'][1] == 1 else ' -> not paused')
        else:
            key = ('err', rec['res'], rec['r4'])
            text = 'res=%s r4=0x%08X (status not read)' % (fmt_res(rec['res']), rec['r4'])
        sched_seen[key] = sched_seen.get(key, [0, text])
        sched_seen[key][0] += 1
    for count, text in sched_seen.values():
        out.append('    x%d %s' % (count, text))

    out.append('  GetDaemonStatus: %d logged line(s)' % len(parser.dm_daemon))
    daemon_seen = {}
    for rec in parser.dm_daemon:
        if rec['ok']:
            key = ('ok', rec['daemon'], rec['res'], rec['status'])
            text = 'daemon=%d res=%s status=%d%s' % (rec['daemon'], fmt_res(rec['res']), rec['status'],
                                                      '' if rec['status'] in (0, 1) else ' (unexpected: must be 0 or 1)')
        else:
            key = ('err', rec['daemon'], rec['res'], rec['r4'])
            text = 'daemon=%d res=%s r4=0x%08X (status not read)' % (rec['daemon'], fmt_res(rec['res']), rec['r4'])
        daemon_seen[key] = daemon_seen.get(key, [0, text])
        daemon_seen[key][0] += 1
    for count, text in daemon_seen.values():
        out.append('    x%d %s' % (count, text))

    out.append('  GetIconDatabaseEntries: %d logged change(s)' % len(parser.dm_icons))
    icons = limit_items(parser.dm_icons, verbose, 5)
    for rec in icons:
        out.append('    [%s] res=%s count=%d id0=%s' % (rec['ts'], fmt_res(rec['res']), rec['count'], rec['id0']))
        entries = limit_items(rec['entries'], verbose, 2)
        for entry in entries:
            out.append('      entry[%d] id=%s first40=%s' % (entry['i'], entry['id'], entry['hex']))
        if len(rec['entries']) > len(entries):
            out.append('      ... %d more entry(ies) (use --verbose)' % (len(rec['entries']) - len(entries)))
    if len(parser.dm_icons) > len(icons):
        out.append('    ... %d more change(s) (use --verbose)' % (len(parser.dm_icons) - len(icons)))
    print_infos(out, parser, 'dm', verbose)
    for name in DEDUP_NAMES:
        stats = dedup_stats(parser, name)
        if name.startswith('eShop'):
            continue
        out.append('  %s dedup: %d repeat line(s), %d repeat(s) counted, last=%s' %
                   (name, stats['events'], stats['repeats'], stats['last']['ts'] if stats['last'] else '-'))
    out.append('')

    # --- 5. answers ------------------------------------------------------
    have_eshop = any('eshop' in st['procs'] for st in file_stats)
    have_dm = any('dm' in st['procs'] for st in file_stats)
    out.append('== 5. Phase 2 answers ==')
    for proc, label in (('eshop', 'eShop'), ('menu', 'Menu')):
        p = parser.probes.get(proc)
        out.append('  %s: bucket open = %s; nn_nim = %s; nn_ndm = %s' %
                   (label, bucket_answer(p), nim_answer(p), ndm_answer(p)))
    if not have_eshop:
        out.append('  eShop task chain: no eShop log provided')
    else:
        cfg_ok = len(unique) > 0
        reg_ok = len(parser.register_calls) > 0
        if reg_ok:
            chain_text = 'Register call observed'
        elif cfg_ok:
            chain_text = 'config captured, no Register call'
        else:
            chain_text = 'not observed'
        out.append('  eShop task chain: MakeConfig calls=%d, Register calls=%d -> %s' %
                   (len(parser.makeconfig_calls), len(parser.register_calls), chain_text))
        for raw_hex in unique:
            d = decode_config(raw_hex)
            if 'b0e' in d:
                out.append('    unknown bytes: 0x0E=%02X 0x10-0x14=%s 0x17=%02X (tid=%s ver=%d)' %
                           (d['b0e'], d['raw'][0x10:0x15].hex().upper(), d['b17'], fmt_title_id(d['tid']), d['ver']))
    if not have_dm:
        out.append('  DM internal hooks: no DM log provided')
        out.append('  DM button calls: no DM log provided')
    else:
        out.append('  DM internal hooks: %d of %d active%s' %
                   (active, len(HOOK_NAMES), '' if active == len(HOOK_NAMES) else ' (latest DM run; see section 4)'))
        out.append('  DM button calls (all runs): pkgTask=%d setSched=%d load_list=%d Unregister=%d' %
                   (counts['pkgTask'], counts['setSched'], counts['load_list'], len(parser.unregister['dm'])))
        daemon_vals = sorted(set(rec['status'] for rec in parser.dm_daemon if rec['ok']))
        if daemon_vals:
            out.append('  DM daemon status values: %s -> %s' %
                       (daemon_vals, 'valid' if all(v in (0, 1) for v in daemon_vals) else 'INVALID (must be 0 or 1)'))
        elif parser.dm_daemon:
            out.append('  DM daemon status values: none read (only error results logged)')
        else:
            out.append('  DM daemon status values: none logged')
        sched_vals = sorted(set(rec['values'][1] for rec in parser.dm_sched if rec['ok']))
        out.append('  QuerySchedulerStatus byte 1 values: %s' % (sched_vals if sched_vals else 'none logged'))
    if not have_eshop:
        out.append('  Step 4 (old 1.5.x store call): no eShop log provided')
    else:
        out.append('  Step 4 (old 1.5.x store call): needs the old build; total eShop Register calls in this log = %d' %
                   len(parser.register_calls))
    out.append('')

    if verbose:
        out.append('== 6. Verbose detail ==')
        for st in file_stats:
            for lineno, text in st['bad_lines']:
                out.append('  bad line %s:%d: %s' % (st['path'].name, lineno, text))
        for entry in parser.unmatched:
            out.append('  unmatched [%s %s %s]: %s' % (entry['file'], entry['ts'], entry['proc'], entry['msg']))
        for key in ('eshop', 'dm'):
            for snap in parser.infos[key]:
                for info in snap['infos']:
                    out.append('  raw info [%s %s] info[%d] %s' %
                               (key, snap['ts'], info['i'], info['raw']))
        for cfg in parser.configs:
            out.append('  config [%s %s]: %s' % (cfg['source'], cfg['ts'], cfg['raw_hex']))
    return out


def read_inputs(paths):
    files = []
    seen = set()
    for item in paths:
        p = Path(item).expanduser()
        if p.is_dir():
            found = sorted(p.glob('dm-tracer-*.log'))
            if not found:
                print('warning: no dm-tracer-*.log files in %s' % p, file=sys.stderr)
            for f in found:
                key = f.resolve()
                if key not in seen:
                    seen.add(key)
                    files.append(f)
        elif p.is_file():
            key = p.resolve()
            if key not in seen:
                seen.add(key)
                files.append(p)
        else:
            print('warning: path not found: %s' % p, file=sys.stderr)
    return files


def main(argv=None):
    ap = argparse.ArgumentParser(description='Analyze dm-tracer log files from the Phase 2 console test.')
    ap.add_argument('paths', nargs='*', default=['.'],
                    help='log files or a folder with dm-tracer-*.log files (default: current folder)')
    ap.add_argument('-v', '--verbose', action='store_true', help='print all calls, info blocks and unmatched lines')
    args = ap.parse_args(argv)

    files = read_inputs(args.paths)
    if not files:
        print('No dm-tracer log files found. Copy sd:/wiiu/dm-tracer-*.log to a folder and pass that folder.',
              file=sys.stderr)
        return 1

    parser = Parser()
    file_stats = []
    entry_count = 0
    for path in files:
        try:
            text = path.read_text(encoding='utf-8', errors='replace')
        except OSError as exc:
            print('warning: cannot read %s: %s' % (path, exc), file=sys.stderr)
            continue
        lines = text.splitlines()
        procs = set()
        first_ts = None
        last_ts = None
        bad_lines = []
        for lineno, line in enumerate(lines, 1):
            if not line.strip():
                continue
            m = PREFIX_RE.match(line)
            if not m:
                bad_lines.append((lineno, line[:160]))
                continue
            entry = {'file': path.name, 'ts': m.group('ts'), 'proc': m.group('proc'), 'msg': m.group('msg')}
            procs.add(entry['proc'])
            entry_count += 1
            if first_ts is None:
                first_ts = entry['ts']
            last_ts = entry['ts']
            if not parser.feed(entry):
                parser.unmatched.append(entry)
        file_stats.append({'path': path, 'lines': len(lines), 'procs': sorted(procs),
                           'first_ts': first_ts, 'last_ts': last_ts, 'bad_lines': bad_lines})

    print('\n'.join(build_report(parser, file_stats, args.verbose)))
    print('')
    print('Parsed %d trace line(s) from %d file(s).' % (entry_count, len(file_stats)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
