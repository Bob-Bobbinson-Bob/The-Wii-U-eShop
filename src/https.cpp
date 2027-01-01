#include "https.h"

#include <nsysnet/_netdb.h>
#include <nsysnet/_socket.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>

#include <strings.h>
#include <unistd.h>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

struct Conn {
    int sock;
    KeepGoing keep;
};

static bool wait_sock(const Conn &c, bool rd, int ms) {
    for (int t = 0; t < ms && c.keep(); t += 250) {
        nsysnet_fd_set fs;
        struct nsysnet_timeval tv = {0, 250000};
        NSYSNET_FD_ZERO(&fs);
        NSYSNET_FD_SET(c.sock, &fs);
        int r = rd ? RPLWRAP(select)(c.sock + 1, &fs, nullptr, nullptr, &tv) : RPLWRAP(select)(c.sock + 1, nullptr, &fs, nullptr, &tv);
        if (r > 0) return true;
        if (r < 0) return false;
    }
    return false;
}

static int bio_send(void *ctx, const unsigned char *buf, size_t len) {
    Conn &c = *(Conn *) ctx;
    if (!wait_sock(c, false, 10000)) return MBEDTLS_ERR_NET_SEND_FAILED;
    int r = RPLWRAP(send)(c.sock, buf, (int) len, 0);
    return r > 0 ? r : MBEDTLS_ERR_NET_SEND_FAILED;
}

static int bio_recv(void *ctx, unsigned char *buf, size_t len) {
    Conn &c = *(Conn *) ctx;
    if (!wait_sock(c, true, 15000)) return MBEDTLS_ERR_NET_RECV_FAILED;
    int r = RPLWRAP(recv)(c.sock, buf, (int) len, 0);
    if (r == 0) return MBEDTLS_ERR_NET_CONN_RESET;
    return r > 0 ? r : MBEDTLS_ERR_NET_RECV_FAILED;
}

static int tcp_connect(const char *host, int port, KeepGoing keep) {
    struct hostent *he = RPLWRAP(gethostbyname)(host);
    if (!he || !he->h_addr_list || !he->h_addr_list[0]) return -1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port   = htons(port);
    memcpy(&a.sin_addr, he->h_addr_list[0], 4);
    int s = RPLWRAP(socket)(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0) return -1;
    if (s >= NSYSNET_FD_SETSIZE) { RPLWRAP(socketclose)(s); return -1; }
    int one = 1;
    RPLWRAP(setsockopt)(s, SOL_SOCKET, SO_NBIO, &one, sizeof(one));
    RPLWRAP(connect)(s, (struct sockaddr *) &a, sizeof(a));
    Conn c = {s, keep};
    bool ok = wait_sock(c, false, 8000);
    if (ok) {
        int err = 0;
        socklen_t el = sizeof(err);
        ok = RPLWRAP(getsockopt)(s, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0;
    }
    if (!ok) { RPLWRAP(socketclose)(s); return -1; }
    RPLWRAP(setsockopt)(s, SOL_SOCKET, SO_BIO, &one, sizeof(one)); // blocking again: every call waits on select first
    return s;
}

// "HTTP/1.x <code> ..." + headers + body: body moved to the start of buf, detail = status code.
static int parse_answer(uint8_t *buf, int got, int *detail) {
    if (got < 12 || strncmp((char *) buf, "HTTP/1.", 7) != 0) return -5;
    int code = atoi((char *) buf + 9);
    uint8_t *body = nullptr;
    for (int i = 0; i + 3 < got; i++)
        if (memcmp(buf + i, "\r\n\r\n", 4) == 0) { body = buf + i + 4; break; }
    if (!body) return -5;
    int len = got - (int) (body - buf);
    memmove(buf, body, len);
    *detail = code; // any HTTP answer: the caller decides what the status means
    return len;
}

// All mbedtls state of one request, on the heap (the callers' threads have small stacks).
struct Tls {
    mbedtls_entropy_context ent;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_ssl_config conf;
    mbedtls_ssl_context ssl;
};

int https_get(const char *host, const char *path, uint8_t *buf, int cap, int *detail, KeepGoing keepGoing) {
    *detail = 0;
    Tls *t = (Tls *) malloc(sizeof(Tls));
    if (!t) return -7;
    mbedtls_entropy_init(&t->ent);
    mbedtls_ctr_drbg_init(&t->drbg);
    mbedtls_ssl_config_init(&t->conf);
    mbedtls_ssl_init(&t->ssl);
    int res = -2, got = 0, r;
    Conn c = {-1, keepGoing};
    r = mbedtls_ctr_drbg_seed(&t->drbg, mbedtls_entropy_func, &t->ent, (const unsigned char *) "The Wii U Eshop", 7);
    if (r == 0) r = mbedtls_ssl_config_defaults(&t->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (r == 0) {
        mbedtls_ssl_conf_authmode(&t->conf, MBEDTLS_SSL_VERIFY_NONE);
        mbedtls_ssl_conf_rng(&t->conf, mbedtls_ctr_drbg_random, &t->drbg);
        r = mbedtls_ssl_setup(&t->ssl, &t->conf);
    }
    if (r == 0) r = mbedtls_ssl_set_hostname(&t->ssl, host);
    if (r == 0) {
        c.sock = tcp_connect(host, 443, keepGoing);
        if (c.sock < 0) res = -1;
    }
    if (r == 0 && c.sock >= 0) {
        mbedtls_ssl_set_bio(&t->ssl, &c, bio_send, bio_recv, nullptr);
        while ((r = mbedtls_ssl_handshake(&t->ssl)) == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
            if (!keepGoing()) break;
        if (r == 0) {
            char req[1100];
            int n = snprintf(req, sizeof(req), "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: The Wii U Eshop\r\nConnection: close\r\n\r\n", path, host);
            int sent = 0;
            if (n > 0 && n < (int) sizeof(req))
                while (sent < n && (r = mbedtls_ssl_write(&t->ssl, (const unsigned char *) req + sent, n - sent)) > 0) sent += r;
            res = n > 0 && sent == n ? 0 : -3;
            while (res == 0) {
                if (got >= cap) { res = -6; break; }
                r = mbedtls_ssl_read(&t->ssl, buf + got, cap - got);
                if (r > 0) { got += r; continue; }
                if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
                if (r != 0 && r != MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY && r != MBEDTLS_ERR_NET_CONN_RESET) res = -4;
                break;
            }
            if (res == 0) mbedtls_ssl_close_notify(&t->ssl);
        }
    }
    if (r < 0) *detail = r;
    mbedtls_ssl_free(&t->ssl);
    mbedtls_ssl_config_free(&t->conf);
    mbedtls_ctr_drbg_free(&t->drbg);
    mbedtls_entropy_free(&t->ent);
    free(t);
    if (c.sock >= 0) RPLWRAP(socketclose)(c.sock);
    if (res != 0) return res;
    return parse_answer(buf, got, detail);
}

// Plain HTTP request: GET when body is null, otherwise POST of head+body (two pieces, sent back to back).
static int http_req(const char *host, const char *path, const uint8_t *head, int headLen, const uint8_t *body, int bodyLen,
                    uint8_t *buf, int cap, int *detail, KeepGoing keepGoing) {
    *detail = 0;
    Conn c  = {tcp_connect(host, 80, keepGoing), keepGoing};
    if (c.sock < 0) return -1;
    char req[1300];
    int n = head || body
        ? snprintf(req, sizeof(req), "POST %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: The Wii U Eshop\r\nContent-Type: application/octet-stream\r\n"
                   "Content-Length: %d\r\nConnection: close\r\n\r\n", path, host, headLen + bodyLen)
        : snprintf(req, sizeof(req), "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: The Wii U Eshop\r\nConnection: close\r\n\r\n", path, host);
    int res = n > 0 && n < (int) sizeof(req) ? 0 : -3, got = 0;
    const uint8_t *parts[3] = {(const uint8_t *) req, head, body};
    int lens[3] = {n, head ? headLen : 0, body ? bodyLen : 0};
    for (int k = 0; k < 3 && res == 0; k++)
        for (int sent = 0; res == 0 && sent < lens[k];) {
            int r = wait_sock(c, false, 10000) ? RPLWRAP(send)(c.sock, parts[k] + sent, lens[k] - sent, 0) : -1;
            if (r <= 0) res = -3;
            else sent += r;
        }
    while (res == 0) {
        if (got >= cap) { res = -6; break; }
        if (!wait_sock(c, true, 15000)) { res = -4; break; }
        int r = RPLWRAP(recv)(c.sock, buf + got, cap - got, 0);
        if (r == 0) break; // the server closed: complete
        if (r < 0) { res = -4; break; }
        got += r;
    }
    RPLWRAP(socketclose)(c.sock);
    if (res != 0) return res;
    return parse_answer(buf, got, detail);
}

int http_get(const char *host, const char *path, uint8_t *buf, int cap, int *detail, KeepGoing keepGoing) {
    return http_req(host, path, nullptr, 0, nullptr, 0, buf, cap, detail, keepGoing);
}

int http_post(const char *host, const char *path, const uint8_t *head, int headLen, const uint8_t *body, int bodyLen,
              uint8_t *buf, int cap, int *detail, KeepGoing keepGoing) {
    return http_req(host, path, head, headLen, body, bodyLen, buf, cap, detail, keepGoing);
}

// ---------------------------------------------------------------------------
// Streaming HTTPS download to a file (first-run store pack).
// The pack is checked against its embedded SHA-256 and size after the transfer.
// ---------------------------------------------------------------------------
static bool header_value(const uint8_t *headers, int len, const char *name, char *out, size_t cap) {
    const char *p = (const char *) headers;
    const char *end = p + len;
    while (p < end) {
        const char *eol = (const char *) memchr(p, '\n', (size_t) (end - p));
        const char *next = eol ? eol + 1 : end;
        size_t lineLen = (size_t) ((eol ? eol : end) - p);
        if (lineLen > 0 && p[lineLen - 1] == '\r') lineLen--;
        const char *colon = (const char *) memchr(p, ':', lineLen);
        if (colon) {
            size_t nameLen = (size_t) (colon - p);
            if (nameLen == strlen(name) && strncasecmp(p, name, nameLen) == 0) {
                const char *v = colon + 1;
                const char *ve = p + lineLen;
                while (v < ve && (*v == ' ' || *v == '\t')) v++;
                while (ve > v && (ve[-1] == ' ' || ve[-1] == '\t')) ve--;
                size_t vl = (size_t) (ve - v);
                if (vl >= cap) vl = cap - 1;
                memcpy(out, v, vl);
                out[vl] = '\0';
                return true;
            }
        }
        p = next;
    }
    return false;
}

static bool next_url(const char *curHost, const char *location, char *newHost, size_t hostCap, char *newPath, size_t pathCap) {
    const char *p;
    if (strncmp(location, "https://", 8) == 0) {
        p = location + 8;
    } else if (location[0] == '/' && location[1] == '/') {
        p = location + 2;
    } else if (location[0] == '/') {
        size_t hl = strlen(curHost), pl = strlen(location);
        if (hl >= hostCap || pl >= pathCap) return false;
        if (newHost != curHost) memcpy(newHost, curHost, hl + 1);
        memcpy(newPath, location, pl + 1);
        return true;
    } else {
        return false;
    }
    const char *slash = strchr(p, '/');
    if (!slash) return false;
    size_t hl = (size_t) (slash - p);
    if (hl == 0 || hl >= hostCap) return false;
    for (size_t i = 0; i < hl; i++) {
        unsigned char ch = (unsigned char) p[i];
        if (!(isalnum(ch) || ch == '.' || ch == '-')) return false;
    }
    size_t pl = strlen(slash);
    if (pl >= pathCap) return false;
    memcpy(newHost, p, hl);
    newHost[hl] = '\0';
    memcpy(newPath, slash, pl + 1);
    return true;
}

static int open_tls(Tls **out, Conn *c, const char *host, KeepGoing keep, int *detail) {
    *out = nullptr;
    Tls *t = (Tls *) malloc(sizeof(Tls));
    if (!t) return HTTPS_FILE_MEMORY;
    mbedtls_entropy_init(&t->ent);
    mbedtls_ctr_drbg_init(&t->drbg);
    mbedtls_ssl_config_init(&t->conf);
    mbedtls_ssl_init(&t->ssl);
    int r = mbedtls_ctr_drbg_seed(&t->drbg, mbedtls_entropy_func, &t->ent, (const unsigned char *) "The Wii U Eshop", 7);
    if (r == 0)
        r = mbedtls_ssl_config_defaults(&t->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (r == 0) {
        mbedtls_ssl_conf_authmode(&t->conf, MBEDTLS_SSL_VERIFY_NONE);
        mbedtls_ssl_conf_rng(&t->conf, mbedtls_ctr_drbg_random, &t->drbg);
        r = mbedtls_ssl_setup(&t->ssl, &t->conf);
    }
    if (r == 0) r = mbedtls_ssl_set_hostname(&t->ssl, host);
    int res = HTTPS_FILE_TLS;
    if (r == 0) {
        c->sock = tcp_connect(host, 443, keep);
        if (c->sock < 0) {
            res = keep() ? HTTPS_FILE_CONNECT : HTTPS_FILE_PAUSED;
        } else {
            mbedtls_ssl_set_bio(&t->ssl, c, bio_send, bio_recv, nullptr);
            while ((r = mbedtls_ssl_handshake(&t->ssl)) == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
                if (!keep()) break;
            if (r == 0) {
                *out = t;
                return HTTPS_FILE_OK;
            }
            if (detail) *detail = r;
            res = keep() ? HTTPS_FILE_TLS : HTTPS_FILE_PAUSED;
        }
    } else if (detail) {
        *detail = r;
    }
    if (c->sock >= 0) RPLWRAP(socketclose)(c->sock);
    c->sock = -1;
    mbedtls_ssl_free(&t->ssl);
    mbedtls_ssl_config_free(&t->conf);
    mbedtls_ctr_drbg_free(&t->drbg);
    mbedtls_entropy_free(&t->ent);
    free(t);
    return res;
}

static void close_tls(Tls *t, Conn *c) {
    if (!t) return;
    mbedtls_ssl_free(&t->ssl);
    mbedtls_ssl_config_free(&t->conf);
    mbedtls_ctr_drbg_free(&t->drbg);
    mbedtls_entropy_free(&t->ent);
    free(t);
    if (c->sock >= 0) RPLWRAP(socketclose)(c->sock);
    c->sock = -1;
}

struct HttpsFileSinkCtx {
    const char *path;
    FILE *file;
};

static bool file_sink_open(void *ctx, uint32_t resumeFrom, bool append) {
    HttpsFileSinkCtx *s = (HttpsFileSinkCtx *) ctx;
    s->file = nullptr;
    if (append) {
        s->file = fopen(s->path, "r+b"); // overwrite from resumeFrom
        if (!s->file) return false;
        if (resumeFrom > 0 && fseek(s->file, (long) resumeFrom, SEEK_SET) != 0) {
            fclose(s->file);
            s->file = nullptr;
            return false;
        }
        // Drop any old bytes after the manifest-checked resume point (best effort: not every
        // devoptab supports ftruncate). Without the old tail the next resume sees only new bytes.
        if (resumeFrom > 0) ftruncate(fileno(s->file), (off_t) resumeFrom);
    } else {
        s->file = fopen(s->path, "wb");
        if (!s->file) return false;
    }
    return true;
}

static bool file_sink_write(void *ctx, const uint8_t *data, uint32_t len) {
    HttpsFileSinkCtx *s = (HttpsFileSinkCtx *) ctx;
    return s->file && fwrite(data, 1, (size_t) len, s->file) == (size_t) len;
}

static bool file_sink_finish(void *ctx) {
    HttpsFileSinkCtx *s = (HttpsFileSinkCtx *) ctx;
    if (!s->file) return false;
    bool ok = fflush(s->file) == 0;
    ok = fclose(s->file) == 0 && ok;
    s->file = nullptr;
    return ok;
}

int https_download_file(const char *host, const char *path, const char *destPath, uint32_t resumeFrom, uint32_t maxSize,
                        KeepGoing keepGoing, DownloadProgress onProgress, void *progressCtx, int *httpStatus, int *detail) {
    HttpsFileSinkCtx fs = {destPath, nullptr};
    HttpsFileSink sink = {&fs, file_sink_open, file_sink_write, file_sink_finish};
    return https_download_file_sink(host, path, resumeFrom, maxSize, keepGoing, onProgress, progressCtx, &sink, httpStatus, detail);
}

int https_download_file_sink(const char *host, const char *path, uint32_t resumeFrom, uint32_t maxSize,
                             KeepGoing keepGoing, DownloadProgress onProgress, void *progressCtx,
                             const HttpsFileSink *sink, int *httpStatus, int *detail) {
    if (httpStatus) *httpStatus = 0;
    if (detail) *detail = 0;
    if (!sink || !sink->open || !sink->write || !sink->finish) return HTTPS_FILE_MEMORY;
    const int HOST_CAP = 128, PATH_CAP = 6144, REQ_CAP = 7168, HDR_CAP = 16384, BUF_CAP = 8192;
    char *curHost = (char *) malloc((size_t) HOST_CAP);
    char *curPath = (char *) malloc((size_t) PATH_CAP);
    char *location = (char *) malloc((size_t) PATH_CAP);
    char *request = (char *) malloc((size_t) REQ_CAP);
    uint8_t *hdr = (uint8_t *) malloc((size_t) HDR_CAP);
    uint8_t *buf = (uint8_t *) malloc((size_t) BUF_CAP);
    int result = HTTPS_FILE_MEMORY;
    if (curHost && curPath && location && request && hdr && buf && strlen(host) < (size_t) HOST_CAP &&
        strlen(path) < (size_t) PATH_CAP) {
        strcpy(curHost, host);
        strcpy(curPath, path);
        result = HTTPS_FILE_REDIRECT;
        for (int redirects = 0; redirects <= 5; redirects++) {
            if (!keepGoing()) {
                result = HTTPS_FILE_PAUSED;
                break;
            }
            Tls *t = nullptr;
            Conn c = {-1, keepGoing};
            int tlsDetail = 0;
            int opened = open_tls(&t, &c, curHost, keepGoing, &tlsDetail);
            if (opened != HTTPS_FILE_OK) {
                if (detail) *detail = tlsDetail;
                result = opened;
                break;
            }
            int reqLen = resumeFrom > 0
                ? snprintf(request, REQ_CAP, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: The Wii U Eshop\r\nRange: bytes=%u-\r\nConnection: close\r\n\r\n",
                           curPath, curHost, (unsigned) resumeFrom)
                : snprintf(request, REQ_CAP, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: The Wii U Eshop\r\nConnection: close\r\n\r\n", curPath, curHost);
            if (reqLen <= 0 || reqLen >= REQ_CAP) {
                close_tls(t, &c);
                result = HTTPS_FILE_REQUEST;
                break;
            }
            int sent = 0, wr = 0;
            while (sent < reqLen) {
                if (!keepGoing()) break;
                int r = mbedtls_ssl_write(&t->ssl, (const unsigned char *) request + sent, (size_t) (reqLen - sent));
                if (r > 0) {
                    sent += r;
                    continue;
                }
                if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
                wr = r;
                break;
            }
            if (sent < reqLen) {
                if (detail && !keepGoing()) *detail = wr;
                close_tls(t, &c);
                result = keepGoing() ? HTTPS_FILE_REQUEST : HTTPS_FILE_PAUSED;
                break;
            }
            int got = 0, hdrEnd = -1, hr = 0;
            while (got < HDR_CAP) {
                if (!keepGoing()) break;
                int r = mbedtls_ssl_read(&t->ssl, hdr + got, (size_t) (HDR_CAP - got));
                if (r > 0) {
                    got += r;
                    int start = got - r - 3;
                    if (start < 0) start = 0;
                    for (int i = start; i + 3 < got; i++) {
                        if (hdr[i] == '\r' && hdr[i + 1] == '\n' && hdr[i + 2] == '\r' && hdr[i + 3] == '\n') {
                            hdrEnd = i + 4;
                            break;
                        }
                    }
                    if (hdrEnd > 0) break;
                    continue;
                }
                if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
                if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == MBEDTLS_ERR_NET_CONN_RESET) {
                    hr = 0;
                    break;
                }
                hr = r;
                break;
            }
            if (hdrEnd <= 0) {
                if (detail) *detail = hr;
                close_tls(t, &c);
                result = keepGoing() ? HTTPS_FILE_PROTOCOL : HTTPS_FILE_PAUSED;
                break;
            }
            if (got < 12 || strncmp((const char *) hdr, "HTTP/1.", 7) != 0) {
                close_tls(t, &c);
                result = HTTPS_FILE_PROTOCOL;
                break;
            }
            int status = atoi((const char *) hdr + 9);
            if (httpStatus) *httpStatus = status;
            if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
                location[0] = '\0';
                if (!header_value(hdr, hdrEnd, "Location", location, PATH_CAP - 1) || !location[0] ||
                    !next_url(curHost, location, curHost, (size_t) HOST_CAP, curPath, (size_t) PATH_CAP)) {
                    close_tls(t, &c);
                    result = HTTPS_FILE_REDIRECT;
                    break;
                }
                close_tls(t, &c);
                if (redirects == 5) {
                    result = HTTPS_FILE_REDIRECT;
                    break;
                }
                continue;
            }
            if (status != 200 && status != 206) {
                close_tls(t, &c);
                result = HTTPS_FILE_HTTP;
                break;
            }
            char clen[32] = "";
            bool haveLen = header_value(hdr, hdrEnd, "Content-Length", clen, sizeof(clen));
            unsigned long long expectBody = haveLen ? strtoull(clen, nullptr, 10) : 0;
            bool append = status == 206 && resumeFrom > 0;
            if (!sink->open(sink->ctx, append ? resumeFrom : 0, append)) {
                close_tls(t, &c);
                result = HTTPS_FILE_IO;
                break;
            }
            unsigned long long total = append ? resumeFrom : 0;
            bool ioOk = true, paused = false, tooBig = false;
            if (total > maxSize) {
                tooBig = true;
            }
            int have = got - hdrEnd;
            if (!tooBig && have > 0) {
                if ((unsigned long long) have > (unsigned long long) maxSize - total) {
                    tooBig = true;
                } else if (!sink->write(sink->ctx, hdr + hdrEnd, (uint32_t) have)) {
                    ioOk = false;
                } else {
                    total += (unsigned long long) have;
                }
            }
            unsigned long long bodyGot = have > 0 ? (unsigned long long) have : 0;
            unsigned long long lastReport = total;
            if (onProgress && !tooBig) onProgress((uint32_t) total, progressCtx);
            while (ioOk && !tooBig && !paused) {
                if (!keepGoing()) {
                    paused = true;
                    break;
                }
                int r = mbedtls_ssl_read(&t->ssl, buf, BUF_CAP);
                if (r > 0) {
                    if ((unsigned long long) r > (unsigned long long) maxSize - total) {
                        tooBig = true;
                        break;
                    }
                    if (!sink->write(sink->ctx, buf, (uint32_t) r)) {
                        ioOk = false;
                        break;
                    }
                    total += (unsigned long long) r;
                    bodyGot += (unsigned long long) r;
                    if (onProgress && total - lastReport >= 16384ull) {
                        onProgress((uint32_t) total, progressCtx);
                        lastReport = total;
                    }
                    continue;
                }
                if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
                if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == MBEDTLS_ERR_NET_CONN_RESET) break;
                if (!keepGoing()) {
                    paused = true;
                    break;
                }
                if (detail) *detail = r;
                ioOk = false;
                break;
            }
            if (onProgress && !tooBig && total != lastReport) onProgress((uint32_t) total, progressCtx);
            bool flushOk = sink->finish(sink->ctx);
            close_tls(t, &c);
            if (paused) {
                result = HTTPS_FILE_PAUSED;
                break;
            }
            if (tooBig) {
                result = HTTPS_FILE_TOO_BIG;
                break;
            }
            if (!ioOk || !flushOk) {
                result = HTTPS_FILE_IO;
                break;
            }
            if (haveLen && bodyGot != expectBody) {
                result = HTTPS_FILE_IO;
                break;
            }
            result = HTTPS_FILE_OK;
            break;
        }
    }
    free(curHost);
    free(curPath);
    free(location);
    free(request);
    free(hdr);
    free(buf);
    return result;
}
