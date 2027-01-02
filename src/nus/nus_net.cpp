/*
 * Derived from NUSspli's downloader (https://github.com/V10lator/NUSspli), GPLv3.
 * Copyright (c) 2019-2020 Pokes303, 2020-2024 V10lator.
 * This file is part of The Wii U eShop, distributed under the GNU GPLv3.
 */
#include "nus_net.h"

// Use wut's POSIX socket layer (libwut's wutsocket), the same API the rest of the
// plugin uses through <sys/socket.h>. The deprecated nsysnet/_socket.h declares
// RPLWRAP(select) with nsysnet_fd_set and clashes with newlib's fd_set/select.
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

// wut's <sys/socket.h> defines these; the host syntax check uses the platform headers,
// where the Wii U socket options do not exist. The values are wut's.
#ifndef SO_NBIO
#define SO_NBIO 0x1014
#endif
#ifndef SO_BIO
#define SO_BIO 0x1015
#endif

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define NUS_NET_CHUNK 0x8000 // 32 KB header/body chunk, one allocation per transfer
#define NUS_NET_IDLE_TIMEOUT_MS 45000 // NUSspli: CURLOPT_LOW_SPEED_TIME 60 with 1 byte/s
// NUSspli lets curl follow redirects (CURLOPT_FOLLOWLOCATION, CURLOPT_MAXREDIRS 8). A mirror
// host listed by nus_host can answer 3xx, so the client follows a few hops itself.
#define NUS_NET_MAX_REDIRECTS 4

// Every transfer has its own buffer: /nus/info (server thread) and the job (job thread) can
// fetch a title.tmd at the same time, and a shared buffer would mix their bodies.
#define NUS_NET_MAX_ACTIVE 4
static volatile int s_active[NUS_NET_MAX_ACTIVE] = {-1, -1, -1, -1};

// Registers a socket so the eShop closing can close it before socket_lib_finish. Returns the
// slot, or -1 when all slots are taken (the transfer still runs, it just cannot be woken).
static int track_socket(int s) {
    for (int i = 0; i < NUS_NET_MAX_ACTIVE; i++)
        if (__sync_val_compare_and_swap(&s_active[i], -1, s) == -1) return i;
    return -1;
}

// Closes @p s unless nus_net_closing() already did. The compare-and-swap is what prevents a
// double close (and a close of a recycled descriptor) when the eShop is shutting down.
static void close_socket(int s, int slot) {
    if (slot < 0) {
        close(s);
        return;
    }
    if (__sync_val_compare_and_swap(&s_active[slot], s, -1) == s) close(s);
}

void nus_net_closing() {
    for (int i = 0; i < NUS_NET_MAX_ACTIVE; i++) {
        int s = __sync_lock_test_and_set(&s_active[i], -1);
        if (s >= 0) close(s);
    }
}

static int send_all(int s, const void *data, int len) {
    const char *p = (const char *) data;
    while (len > 0) {
        int n = send(s, p, len, 0);
        if (n <= 0) return -1;
        p += n;
        len -= n;
    }
    return 0;
}

// Waits up to ms for the socket to become readable. Checks the cancellation flag every
// 250 ms, so a cancel (or the eShop closing) never waits for the 45 s timeout.
static bool wait_readable(int s, int ms, NusKeepGoing keep, void *ctx) {
    if (s < 0 || s >= FD_SETSIZE) return true; // cannot select: let recv() block
    for (int waited = 0; waited < ms; waited += 250) {
        if (keep && !keep(ctx)) return false;
        fd_set fs;
        struct timeval tv = {0, 250000};
        FD_ZERO(&fs);
        FD_SET(s, &fs);
        int r = select(s + 1, &fs, nullptr, nullptr, &tv);
        if (r > 0) return true;
        if (r < 0) return false;
    }
    return false;
}

static bool resolve_host(const char *host, int port, struct sockaddr_in *out) {
    memset(out, 0, sizeof(*out));
    out->sin_family = AF_INET;
    out->sin_port   = htons((uint16_t) port);
    if (inet_pton(AF_INET, host, &out->sin_addr) == 1) return true;
    // getaddrinfo() is thread-safe; gethostbyname() returns one static hostent shared by every
    // caller, and /nus/info and the download job can resolve at the same time.
    char port_s[8];
    snprintf(port_s, sizeof(port_s), "%d", port);
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *res = nullptr;
    if (getaddrinfo(host, port_s, &hints, &res) != 0 || !res || !res->ai_addr) {
        if (res) freeaddrinfo(res);
        return false;
    }
    memcpy(out, res->ai_addr, sizeof(*out));
    freeaddrinfo(res);
    return true;
}

// Value of a header in the NUL-terminated header block, matched case-insensitively (the CDN
// sends "Content-Length:" but a mirror may not). Returns a pointer into @p head, or nullptr.
static const char *header_value(const char *head, const char *name) {
    const char *p = strchr(head, '\n'); // the status line comes first
    if (!p) return nullptr;
    p++;
    const size_t nl = strlen(name);
    while (*p && !(p[0] == '\r' && p[1] == '\n')) {
        const char *eol = p;
        while (*eol && *eol != '\n') eol++;
        const char *colon = (const char *) memchr(p, ':', (size_t) (eol - p));
        if (colon && (size_t) (colon - p) == nl) {
            size_t i = 0;
            while (i < nl && tolower((unsigned char) p[i]) == tolower((unsigned char) name[i])) i++;
            if (i == nl) {
                const char *v = colon + 1;
                while (*v == ' ' || *v == '\t') v++;
                return v;
            }
        }
        p = eol;
        if (*p != '\n' && *p != '\r') break;
        p++;
    }
    return nullptr;
}

// Applies a Location: value to the request target. Absolute http:// URLs and absolute paths are
// supported; https is refused (this client has no TLS) and anything else is used as a path.
static bool apply_location(const char *loc, char *host, int host_cap, int *port, char *path, int path_cap) {
    if (!loc || !*loc) return false;
    if (strncmp(loc, "https://", 8) == 0) return false;
    if (strncmp(loc, "http://", 7) == 0) {
        const char *h     = loc + 7;
        const char *slash = strchr(h, '/');
        const char *hend  = slash ? slash : h + strlen(h);
        const char *colon = (const char *) memchr(h, ':', (size_t) (hend - h));
        size_t hl         = colon ? (size_t) (colon - h) : (size_t) (hend - h);
        if (hl == 0 || hl >= (size_t) host_cap) return false;
        int p = 80;
        if (colon) {
            p = atoi(colon + 1);
            if (p <= 0 || p > 65535) return false;
        }
        memcpy(host, h, hl);
        host[hl] = '\0';
        *port    = p;
        snprintf(path, path_cap, "%s", slash && slash[0] ? slash : "/");
        return true;
    }
    snprintf(path, path_cap, "%s%s", loc[0] == '/' ? "" : "/", loc);
    return true;
}

int nus_net_get(const char *host, int port, const char *path, uint64_t resume, NusSink sink, void *ctx,
                NusKeepGoing keep, uint64_t *got, uint64_t *total, int *status) {
    if (got) *got = 0;
    if (total) *total = 0;
    if (status) *status = 0;

    // The request target, mutable because a 3xx answer can move it to another host or path.
    char cur_host[128], cur_path[256];
    int cur_port = port;
    snprintf(cur_host, sizeof(cur_host), "%s", host ? host : "");
    snprintf(cur_path, sizeof(cur_path), "%s", path ? path : "");

    // The sink hands these bytes straight to FSWriteFile(), and the Wii U file system needs the
    // buffer 0x40-aligned (see SdSession::buf in sdfs.h). malloc() only guarantees 8, so ask for a
    // little more and align by hand: an unaligned write failed every content on the console with
    // "00000000.app: download failed".
    uint8_t *raw = (uint8_t *) malloc(NUS_NET_CHUNK + 0x40);
    if (!raw) return NUS_NET_SOCKET;
    uint8_t *buf = (uint8_t *) (((uintptr_t) raw + 0x3F) & ~(uintptr_t) 0x3F);
    struct FreeBuf {
        uint8_t *p;
        ~FreeBuf() { free(p); }
    } free_buf = {raw};

    for (int hop = 0;; hop++) {
        struct sockaddr_in a;
        if (!resolve_host(cur_host, cur_port, &a)) return NUS_NET_DNS;
        if (keep && !keep(ctx)) return NUS_NET_CANCELLED;

        int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s < 0) return NUS_NET_SOCKET;
        int slot = track_socket(s);

        // Bounded connect, like the store proxy in local_server.cpp: a dead network must not
        // hold the job thread for the kernel's default timeout.
        bool conn = false;
        if (s < FD_SETSIZE) {
            int one = 1;
            setsockopt(s, SOL_SOCKET, SO_NBIO, &one, sizeof(one));
            connect(s, (struct sockaddr *) &a, sizeof(a));
            fd_set fs;
            struct timeval tv = {10, 0};
            FD_ZERO(&fs);
            FD_SET(s, &fs);
            if (select(s + 1, nullptr, &fs, nullptr, &tv) > 0) {
                int err = 0;
                socklen_t el = sizeof(err);
                conn = getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0;
            }
            setsockopt(s, SOL_SOCKET, SO_BIO, &one, sizeof(one));
        } else {
            conn = connect(s, (struct sockaddr *) &a, sizeof(a)) >= 0;
        }
        if (!conn) {
            close_socket(s, slot);
            return NUS_NET_CONNECT;
        }
        if (keep && !keep(ctx)) {
            close_socket(s, slot);
            return NUS_NET_CANCELLED;
        }

        char hosthdr[144];
        if (cur_port == 80) snprintf(hosthdr, sizeof(hosthdr), "%s", cur_host);
        else snprintf(hosthdr, sizeof(hosthdr), "%s:%d", cur_host, cur_port);

        char req[768];
        int n;
        if (resume > 0) {
            // Same as curl's CURLOPT_RESUME_FROM_LARGE: the server answers 206 with the rest.
            n = snprintf(req, sizeof(req),
                         "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: The Wii U eShop NUSspli backend (Wii U)\r\n"
                         "Range: bytes=%llu-\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
                         cur_path, hosthdr, (unsigned long long) resume);
        } else {
            n = snprintf(req, sizeof(req),
                         "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: The Wii U eShop NUSspli backend (Wii U)\r\n"
                         "Accept-Encoding: identity\r\nConnection: close\r\n\r\n",
                         cur_path, hosthdr);
        }
        if (n <= 0 || n >= (int) sizeof(req) || send_all(s, req, n) != 0) {
            close_socket(s, slot);
            return NUS_NET_SEND;
        }

        // Headers.
        int have = 0, body = -1;
        while (have < NUS_NET_CHUNK - 1) {
            if (!wait_readable(s, NUS_NET_IDLE_TIMEOUT_MS, keep, ctx)) {
                close_socket(s, slot);
                return keep && !keep(ctx) ? NUS_NET_CANCELLED : NUS_NET_TIMEOUT;
            }
            int r = recv(s, buf + have, NUS_NET_CHUNK - 1 - have, 0);
            if (r <= 0) break;
            have += r;
            buf[have] = 0;
            char *e = strstr((char *) buf, "\r\n\r\n");
            if (e) {
                body = (int) (e - (char *) buf) + 4;
                break;
            }
        }
        if (body < 0) {
            close_socket(s, slot);
            return NUS_NET_PROTOCOL;
        }

        int code = 0;
        sscanf((char *) buf, "HTTP/%*d.%*d %d", &code);
        if (status) *status = code;
        const char *cl = header_value((char *) buf, "content-length");
        uint64_t clen = cl ? strtoull(cl, nullptr, 10) : 0;

        if (code >= 300 && code < 400 && code != 304) {
            // Follow the same request (Range included) to the new target, like curl does.
            const char *lv = header_value((char *) buf, "location");
            char loc[256];
            int k = 0;
            if (lv) {
                while (lv[k] && lv[k] != '\r' && lv[k] != '\n' && k < (int) sizeof(loc) - 1) {
                    loc[k] = lv[k];
                    k++;
                }
            }
            loc[k] = '\0';
            bool moved = k > 0 && hop < NUS_NET_MAX_REDIRECTS &&
                         apply_location(loc, cur_host, sizeof(cur_host), &cur_port, cur_path, sizeof(cur_path));
            close_socket(s, slot);
            if (!moved) return NUS_NET_HTTP;
            continue;
        }

        if (code == 404) {
            close_socket(s, slot);
            return NUS_NET_HTTP404;
        }
        // 200 = full body, 206 = the remainder after a resume. NUSspli treats 206 as success too.
        if (code != 200 && code != 206) {
            close_socket(s, slot);
            return NUS_NET_HTTP;
        }
        if (total) *total = code == 206 ? clen : (clen ? clen : 0);

        // A 206 must resume at exactly the requested offset; otherwise the body would be
        // appended at the wrong place and silently corrupt the file.
        if (code == 206 && resume > 0) {
            const char *cr = header_value((char *) buf, "content-range");
            unsigned long long lo = 0;
            bool rangeOk = false;
            if (cr && strncmp(cr, "bytes ", 6) == 0) {
                const char *p = cr + 6;
                while (*p == ' ') p++;
                char *end = nullptr;
                lo = strtoull(p, &end, 10);
                rangeOk = end != p && *end == '-' && lo == resume;
            }
            if (!rangeOk) {
                close_socket(s, slot);
                return NUS_NET_PROTOCOL;
            }
        }

        // Body: whatever the header read already pulled in, then the rest in chunks.
        int fill = have - body;
        memmove(buf, buf + body, fill);
        uint64_t sum = 0;
        bool sink_ok = true, read_err = false;
        for (;;) {
            if (keep && !keep(ctx)) {
                close_socket(s, slot);
                if (got) *got = sum;
                return NUS_NET_CANCELLED;
            }
            if (fill > 0) {
                if (sink && !sink(ctx, buf, (uint32_t) fill)) {
                    sink_ok = false;
                    break;
                }
                sum += (uint64_t) fill;
                fill = 0;
            }
            if (!wait_readable(s, NUS_NET_IDLE_TIMEOUT_MS, keep, ctx)) {
                close_socket(s, slot);
                if (got) *got = sum;
                return keep && !keep(ctx) ? NUS_NET_CANCELLED : NUS_NET_TIMEOUT;
            }
            int r = recv(s, buf, NUS_NET_CHUNK, 0);
            if (r < 0) {
                read_err = true; // socket error: the body may be incomplete even without Content-Length
                break;
            }
            if (r == 0) break; // server closed: done
            fill = r;
        }
        close_socket(s, slot);
        if (got) *got = sum;
        if (!sink_ok) return NUS_NET_WRITE;
        if (read_err) return NUS_NET_TIMEOUT;
        // A short read is a failed transfer (NUSspli: CURLE_PARTIAL_FILE).
        if (clen != 0 && sum != clen) return NUS_NET_TIMEOUT;
        return NUS_NET_OK;
    }
}

// Bounded TCP connect check (same non-blocking connect as nus_net_get(), no request sent).
int nus_net_tcp_probe(const char *host, int port, int timeout_s) {
    if (!host || timeout_s <= 0) return NUS_NET_CONNECT;
    struct sockaddr_in a;
    if (!resolve_host(host, port, &a)) return NUS_NET_DNS;
    int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0) return NUS_NET_SOCKET;
    int slot = track_socket(s);
    bool conn = false;
    if (s < FD_SETSIZE) {
        int one = 1;
        setsockopt(s, SOL_SOCKET, SO_NBIO, &one, sizeof(one));
        connect(s, (struct sockaddr *) &a, sizeof(a));
        fd_set fs;
        struct timeval tv = {timeout_s, 0};
        FD_ZERO(&fs);
        FD_SET(s, &fs);
        if (select(s + 1, nullptr, &fs, nullptr, &tv) > 0) {
            int err = 0;
            socklen_t el = sizeof(err);
            conn = getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0;
        }
        setsockopt(s, SOL_SOCKET, SO_BIO, &one, sizeof(one));
    } else {
        conn = connect(s, (struct sockaddr *) &a, sizeof(a)) >= 0;
    }
    close_socket(s, slot);
    return conn ? NUS_NET_OK : NUS_NET_CONNECT;
}
