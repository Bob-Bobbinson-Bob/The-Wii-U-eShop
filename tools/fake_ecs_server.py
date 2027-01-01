#!/usr/bin/env python3
"""Fake EC/NUS server for The Wii U Eshop Download Management runs (24 -> 27).

Not used by the plugin since run 28: the EC URL fields hold Nintendo's real service URLs
and the Download Management fetches the TMD and the contents from Nintendo NUS directly.
Kept as the record of runs 24-27 and for experiments with a local server.

Start it on the PC before the console run:

    python3 tools/fake_ecs_server.py            # serve
    python3 tools/fake_ecs_server.py --prefetch # download all title files to the cache first

What it answers (listen 0.0.0.0:18080; port 8080 is often taken by Docker on macOS):

  GET /ccs/download/00050000101CA800/tmd      real TMD (tools/fake_nus/00050000101CA800/tmd,
  GET /ccs/download/00050000101CA800/tmd.0    sha256 checked), with Range -> 206
  GET /ccs/download/00050000101CA800/tmd.N    N != 0 -> 404
  GET /ccs/download/00050000101CA800/cetk     -> 404 (no public ticket; the plugin makes one)
  GET /ccs/download/00050000101CA800/<cid>    content from Nintendo NUS (plain HTTP), cached
  GET /.../<cid>.h3                           hash file from Nintendo NUS, cached
  GET /.../<cid>.app                          same bytes as <cid> (the path without .app is
                                              the one NUS uses; a .app suffix gives 401 there)
  other /ccs/download/ paths                  -> 404
  any other GET/POST                          -> 200, empty SOAP envelope (as in run 24..26)

Contents are downloaded from http://ccs.cdn.wup.shop.nintendo.net the first time and then
served from /tmp/fake_ecs_cache/<tid>/<name>. `--prefetch` fills the cache before a console
run (11 contents + the .h3 files + the TMD, about 50 MB).

Every request is logged to /tmp/fake_ecs.log: one line with time, method, path (and query),
Range, client IP, status, bytes and source (tmd / cache / nus / 404 / soap), and for the
non-ccs POSTs the headers and body as before.
"""
import hashlib
import http.client
import http.server
import os
import re
import socketserver
import sys
import threading
import time
import urllib.parse

HERE = os.path.dirname(os.path.abspath(__file__))
LOG = '/tmp/fake_ecs.log'
PORT = 18080
TID = '00050000101CA800'
TMD_FILE = os.path.join(HERE, 'fake_nus', TID, 'tmd')
TMD_SHA256 = '1ea7b0fb447e22e579cc899fad8bc1139c3dfbf75b9890ab9af994516803f54f'
CACHE = '/tmp/fake_ecs_cache'
NUS_HOST = 'ccs.cdn.wup.shop.nintendo.net'
H3_BLOCK = 0x1000000D
ENVELOPE = (b'<?xml version="1.0" encoding="utf-8"?>'
            b'<SOAP-ENV:Envelope xmlns:SOAP-ENV="http://schemas.xmlsoap.org/soap/envelope/">'
            b'<SOAP-ENV:Body></SOAP-ENV:Body></SOAP-ENV:Envelope>')


def log(msg):
    try:
        with open(LOG, 'a') as f:
            f.write(msg + '\n')
            f.flush()
    except Exception:
        pass


def load_tmd():
    """The repo-saved TMD, only if its sha256 is the expected one."""
    try:
        with open(TMD_FILE, 'rb') as f:
            data = f.read()
    except OSError as e:
        log('ERROR: cannot read %s: %s' % (TMD_FILE, e))
        return None
    h = hashlib.sha256(data).hexdigest()
    if h != TMD_SHA256:
        log('ERROR: %s sha256 %s != %s' % (TMD_FILE, h, TMD_SHA256))
        return None
    return data


def tmd_contents(tmd):
    """[(cid, index, type, size)] from the content table at 0xB04 (src/nus/nus_types.h)."""
    out = []
    n = int.from_bytes(tmd[0x1DE:0x1E0], 'big')
    for i in range(n):
        e = tmd[0xB04 + i * 0x30:0xB04 + (i + 1) * 0x30]
        out.append((int.from_bytes(e[0:4], 'big'), int.from_bytes(e[4:6], 'big'),
                    int.from_bytes(e[6:8], 'big'), int.from_bytes(e[8:16], 'big')))
    return out


def cache_file(tid, name):
    return os.path.join(CACHE, tid, name)


def fetch_nus(tid, name):
    """GET /ccs/download/<tid>/<name> from Nintendo NUS over plain HTTP. Returns (status, bytes)."""
    try:
        c = http.client.HTTPConnection(NUS_HOST, 80, timeout=60)
        c.request('GET', '/ccs/download/%s/%s' % (tid, name), headers={'User-Agent': 'fake_ecs_server'})
        r = c.getresponse()
        body = r.read()
        st = r.status
        c.close()
    except Exception as e:
        log('NUS fetch %s/%s failed: %s' % (tid, name, e))
        return 0, b''
    if st == 200:
        d = os.path.join(CACHE, tid)
        os.makedirs(d, exist_ok=True)
        tmp = os.path.join(d, '%s.part.%d' % (name, threading.get_ident()))
        with open(tmp, 'wb') as f:
            f.write(body)
        os.replace(tmp, cache_file(tid, name))
    return st, body


def get_nus(tid, name):
    """Cached file bytes, else fetched from NUS and cached. Returns (status, bytes, source)."""
    p = cache_file(tid, name)
    if os.path.isfile(p):
        with open(p, 'rb') as f:
            return 200, f.read(), 'cache'
    st, body = fetch_nus(tid, name)
    if st == 200:
        return 200, body, 'nus'
    return st or 502, b'', 'nus'


def parse_range(hdr, total):
    """'bytes=a-b' -> (start, end) inclusive, or None (no/ignored header), or 'bad'."""
    if not hdr:
        return None
    m = re.match(r'^\s*bytes=(\d*)-(\d*)\s*$', hdr)
    if not m:
        return None
    a, b = m.group(1), m.group(2)
    if a == '' and b == '':
        return 'bad'
    if a == '':  # suffix: last N bytes
        n = int(b)
        if n <= 0:
            return 'bad'
        return max(0, total - n), total - 1
    start = int(a)
    end = int(b) if b != '' else total - 1
    if end >= total:
        end = total - 1
    if start > end or start >= total:
        return 'bad'
    return start, end


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def _log_headers(self, body, reply):
        try:
            with open(LOG, 'a') as f:
                f.write('==== %s %s %s from %s -> %s\n' % (time.strftime('%H:%M:%S'), self.command, self.path,
                                                          self.client_address[0], reply))
                for k, v in self.headers.items():
                    f.write('%s: %s\n' % (k, v))
                f.write('BODY(%d): %s\n' % (len(body), body[:4000].decode('latin1', 'replace')))
                f.flush()
        except Exception:
            pass

    def _send(self, code, body, ctype='application/octet-stream', extra=None, ranges=True):
        self.send_response(code)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        if ranges:
            self.send_header('Accept-Ranges', 'bytes')
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.send_header('Connection', 'close')
        self.end_headers()
        self.close_connection = True
        if body and self.command != 'HEAD':
            try:
                self.wfile.write(body)
            except Exception:
                pass

    def _answer_soap(self, body):
        self._log_headers(body, '200 SOAP envelope %d B' % len(ENVELOPE))
        self._send(200, ENVELOPE, 'text/xml; charset=utf-8', ranges=False)

    def do_POST(self):
        n = int(self.headers.get('Content-Length', '0') or 0)
        body = self.rfile.read(n) if n > 0 else b''
        self._answer_soap(body)

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        u = urllib.parse.urlsplit(self.path)
        m = re.match(r'^/ccs/download/([0-9A-Fa-f]{16})/(.+)$', u.path)
        if not m:
            self._answer_soap(b'')
            return
        tid = m.group(1).upper()
        rest = m.group(2)
        rng = self.headers.get('Range', '')
        stamp = time.strftime('%H:%M:%S')
        ip = self.client_address[0]

        def done(code, body, source, ctype='application/octet-stream', extra=None):
            log('==== %s %s %s?%s Range=%s from %s -> %d %d B (%s)' % (
                stamp, self.command, u.path, u.query, rng or '-', ip, code, len(body), source))
            self._send(code, body, ctype, extra, ranges=code in (200, 206))

        if tid != TID:
            done(404, b'', 'other title')
            return
        lname = rest.lower()
        if lname in ('tmd', 'tmd.0'):
            tmd = load_tmd()
            if tmd is None:
                done(500, b'', 'tmd missing or bad sha256')
                return
            self._serve_range(done, tmd, 'tmd')
            return
        if lname == 'cetk':
            done(404, b'', 'cetk 404')
            return
        if re.match(r'^tmd\.\d+$', lname):
            done(404, b'', 'tmd.N 404')
            return
        m2 = re.match(r'^([0-9a-f]{8})(\.h3|\.app)?$', lname)
        if not m2:
            done(404, b'', 'unknown ccs path')
            return
        name = m2.group(1) + ('.h3' if m2.group(2) == '.h3' else '')
        st, data, src = get_nus(tid, name)
        if st != 200:
            done(st if st in (404, 403, 500, 502) else 502, b'', 'nus %d' % st)
            return
        self._serve_range(done, data, src)

    def _serve_range(self, done, data, source):
        total = len(data)
        r = parse_range(self.headers.get('Range', ''), total)
        if r == 'bad':
            done(416, b'', source + ' range', extra={'Content-Range': 'bytes */%d' % total})
            return
        if r is None:
            done(200, data, source)
            return
        a, b = r
        done(206, data[a:b + 1], source + ' range',
             extra={'Content-Range': 'bytes %d-%d/%d' % (a, b, total)})

    def log_message(self, *a):
        pass


class S(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def prefetch():
    tmd = load_tmd()
    if tmd is None:
        return 1
    rc = 0
    total = 0
    for cid, idx, ctype, size in tmd_contents(tmd):
        c = '%08x' % cid
        hashed = (ctype & 2) != 0
        st, data, src = get_nus(TID, c)
        ok = st == 200 and len(data) == size
        print('content %s idx=%u type=%04x size=%d -> %s %d B (%s) %s' % (
            c, idx, ctype, size, st, len(data), src, 'OK' if ok else 'MISMATCH'))
        if not ok:
            rc = 1
        else:
            total += len(data)
        if hashed:
            st, data, src = get_nus(TID, c + '.h3')
            want = 0x14 * ((size + H3_BLOCK - 1) // H3_BLOCK)
            ok = st == 200 and len(data) == want
            print('h3      %s.h3 -> %s %d B (%s, want %d) %s' % (
                c, st, len(data), src, want, 'OK' if ok else 'MISMATCH'))
            if not ok:
                rc = 1
            else:
                total += len(data)
        else:
            p = cache_file(TID, c + '.h3')
            if os.path.isfile(p):
                os.remove(p)
            print('h3      %s.h3 skipped (type %04x is not hashed)' % (c, ctype))
    print('TMD %d B sha256 %s' % (len(tmd), hashlib.sha256(tmd).hexdigest()))
    print('prefetch %s, %d bytes cached in %s' % ('OK' if rc == 0 else 'FAILED', total, CACHE))
    return rc


if __name__ == '__main__':
    if '--prefetch' in sys.argv:
        sys.exit(prefetch())
    with open(LOG, 'a') as f:
        f.write('listening on 0.0.0.0:%d %s (tmd=%s)\n' % (PORT, time.strftime('%H:%M:%S'), TMD_FILE))
    S(('0.0.0.0', PORT), H).serve_forever()
