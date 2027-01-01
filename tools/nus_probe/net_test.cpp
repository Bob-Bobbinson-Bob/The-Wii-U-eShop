/*
 * Host exercise of the production NUS transport (src/nus/nus_net.cpp): HTTP 200, 404, Range
 * resume and cancellation, against the live NUS CDN. No Wii U SDK and no console needed.
 *
 *   tools/nus_probe/net_test.sh
 */
#include "nus_net.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static const char *kHost = "ccs.cdn.wup.shop.nintendo.net";
static const int kPort    = 80;

static int s_fail = 0;

#define CHECK(cond, msg)                                       \
    do {                                                       \
        if (!(cond)) {                                         \
            printf("FAIL  %s\n", msg);                         \
            s_fail++;                                          \
        } else {                                               \
            printf("ok    %s\n", msg);                         \
        }                                                      \
    } while (0)

struct Sink {
    std::vector<uint8_t> data;
};

static bool sink(void *ctx, const uint8_t *data, uint32_t len) {
    Sink *s = (Sink *) ctx;
    s->data.insert(s->data.end(), data, data + len);
    return true;
}

static bool keep_yes(void *) { return true; }
static bool keep_no(void *) { return false; }

static int fetch_at(const char *host, int port, const char *path, uint64_t resume, std::vector<uint8_t> *out,
                    uint64_t *expected, int *status, bool cancel) {
    Sink s;
    uint64_t got = 0;
    int st       = 0;
    int r        = nus_net_get(host, port, path, resume, sink, &s, cancel ? keep_no : keep_yes, &got, expected, &st);
    if (out) out->swap(s.data);
    if (status) *status = st;
    return r;
}

static int fetch(const char *path, uint64_t resume, std::vector<uint8_t> *out, uint64_t *expected, int *status,
                 bool cancel) {
    return fetch_at(kHost, kPort, path, resume, out, expected, status, cancel);
}

int main() {
    const char *cetk = "/ccs/download/000500101000400a/cetk";
    const char *missing = "/ccs/download/0005000210135001/cetk";

    std::vector<uint8_t> full;
    uint64_t total = 0;
    int status = 0;
    int r      = fetch(cetk, 0, &full, &total, &status, false);
    printf("cetk: result=%d status=%d bytes=%zu total=%llu\n", r, status, full.size(),
           (unsigned long long) total);
    CHECK(r == NUS_NET_OK, "200 response parses");
    CHECK(status == 200, "status is 200");
    CHECK(total == full.size() && full.size() >= 0x650, "body length matches Content-Length");

    std::vector<uint8_t> none;
    total  = 0;
    status = 0;
    r      = fetch(missing, 0, &none, &total, &status, false);
    printf("missing cetk: result=%d status=%d\n", r, status);
    CHECK(r == NUS_NET_HTTP404, "404 is reported as HTTP404");
    CHECK(status == 404, "status is 404");

    // Contents. A content lives at <tid>/<content id> with NO file extension: "<content id>.app"
    // is answered 401 by the CDN, which failed every content on the console with "the NUS
    // refused the download". 00050000101B9B00 (Mutant Mudds Super Challenge, US) is small:
    // content 0 is 32 KiB and unhashed, content 3 is 192 KiB and hashed (its .h3 is 20 bytes).
    std::vector<uint8_t> content;
    total  = 0;
    status = 0;
    r      = fetch("/ccs/download/00050000101B9B00/00000000", 0, &content, &total, &status, false);
    printf("content: result=%d status=%d bytes=%zu\n", r, status, content.size());
    if (status == 404) {
        printf("skip  the sample title is no longer on the CDN\n");
    } else {
        CHECK(r == NUS_NET_OK && status == 200, "a content is fetched as <tid>/<content id>");
        CHECK(content.size() == 32768 && total == 32768, "content length matches the TMD size");
    }

    std::vector<uint8_t> suffixed;
    total  = 0;
    status = 0;
    r      = fetch("/ccs/download/00050000101B9B00/00000000.app", 0, &suffixed, &total, &status, false);
    printf("content with .app: result=%d status=%d\n", r, status);
    CHECK(r == NUS_NET_HTTP && status == 401, "a \".app\" suffix is refused (401): never request it");

    std::vector<uint8_t> h3;
    total  = 0;
    status = 0;
    r      = fetch("/ccs/download/00050000101B9B00/00000003.h3", 0, &h3, &total, &status, false);
    printf("h3: result=%d status=%d bytes=%zu\n", r, status, h3.size());
    CHECK(r == NUS_NET_OK && status == 200 && h3.size() == 20, "a hashed content's .h3 keeps its .h3 suffix");

    std::vector<uint8_t> tail;
    total  = 0;
    status = 0;
    r      = fetch(cetk, 1000, &tail, &total, &status, false);
    printf("resume 1000: result=%d status=%d bytes=%zu total=%llu\n", r, status, tail.size(),
           (unsigned long long) total);
    if (r == NUS_NET_OK && status == 206) {
        CHECK(tail.size() == full.size() - 1000, "206 body is the remainder");
        CHECK(total == tail.size(), "206 Content-Length is the remainder");
        CHECK(memcmp(tail.data(), full.data() + 1000, tail.size()) == 0, "resumed bytes match the full body");
    } else if (r == NUS_NET_OK && status == 200) {
        printf("skip  the CDN ignored Range and sent the full body (the job restarts the file)\n");
        CHECK(tail.size() == full.size(), "full body on an ignored Range");
    } else {
        CHECK(false, "resume request succeeds");
    }

    std::vector<uint8_t> cancelled;
    total  = 0;
    status = 0;
    r      = fetch(cetk, 0, &cancelled, &total, &status, true);
    printf("cancel: result=%d status=%d\n", r, status);
    CHECK(r == NUS_NET_CANCELLED, "cancellation returns NUS_NET_CANCELLED");

    // Redirects: net_test.sh starts redirect_server.py and passes its http://127.0.0.1:<port> base.
    const char *base = getenv("NUS_REDIRECT_BASE");
    if (base && *base) {
        char host[64] = "";
        int port      = 80;
        sscanf(base, "http://%63[^:]:%d", host, &port);
        std::vector<uint8_t> red;
        total  = 0;
        status = 0;
        r      = fetch_at(host, port, "/ccs/download/00050000101B9B00/00000000", 0, &red, &total, &status, false);
        printf("redirect: result=%d status=%d bytes=%zu\n", r, status, red.size());
        CHECK(r == NUS_NET_OK && status == 200 && red.size() == 32768, "a 302 is followed to the CDN");

        std::vector<uint8_t> loop;
        total  = 0;
        status = 0;
        r      = fetch_at(host, port, "/loop", 0, &loop, &total, &status, false);
        printf("redirect loop: result=%d status=%d\n", r, status);
        CHECK(r == NUS_NET_HTTP, "a redirect loop gives up instead of spinning");
    } else {
        printf("skip  NUS_REDIRECT_BASE is not set (no local 302 server)\n");
    }

    printf("%s (%d failure%s)\n", s_fail ? "FAILED" : "PASSED", s_fail, s_fail == 1 ? "" : "s");
    return s_fail ? 1 : 0;
}