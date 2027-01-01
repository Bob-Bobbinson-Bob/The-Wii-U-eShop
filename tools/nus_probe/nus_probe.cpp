// Host-side protocol test for The Wii U Eshop NUS backend (the NUSspli-derived core in src/nus).
//
// It speaks the same NUS protocol as src/nus/nus_net.cpp (plain HTTP to the CCS CDN) and uses
// the *real* backend code to parse the title: src/nus/nus_tmd.cpp and src/sha256.cpp are
// compiled as-is. With --content N it downloads a whole content and checks the byte count
// against the TMD, and it always checks the .h3 size against nus_h3_size().
//
// Build/run: tools/nus_probe/run.sh
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "../src/nus/nus_tmd.h"
#include "../src/nus/nus_types.h"
#include "../src/sha256.h"

#define NUS_HOST "ccs.cdn.wup.shop.nintendo.net"

static bool http_get(const std::string &path, std::vector<uint8_t> &out, int *status) {
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *res = nullptr;
    if (getaddrinfo(NUS_HOST, "80", &hints, &res) != 0 || !res) {
        printf("  dns: cannot resolve %s\n", NUS_HOST);
        return false;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { freeaddrinfo(res); return false; }
    struct timeval tv = { 30, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    if (connect(fd, res->ai_addr, (socklen_t) res->ai_addrlen) != 0) {
        printf("  tcp: connect failed\n");
        close(fd);
        freeaddrinfo(res);
        return false;
    }
    freeaddrinfo(res);

    std::string req = "GET " + path + " HTTP/1.1\r\nHost: " NUS_HOST
                      "\r\nUser-Agent: TheWiiUEshop-NUS/1.0\r\nConnection: close\r\n\r\n";
    size_t sent = 0;
    while (sent < req.size()) {
        ssize_t w = send(fd, req.data() + sent, req.size() - sent, 0);
        if (w <= 0) { close(fd); return false; }
        sent += (size_t) w;
    }

    std::vector<uint8_t> raw;
    uint8_t buf[65536];
    for (;;) {
        ssize_t r = recv(fd, buf, sizeof(buf), 0);
        if (r <= 0) break;
        raw.insert(raw.end(), buf, buf + r);
    }
    close(fd);

    size_t hdr = raw.size();
    for (size_t i = 0; i + 3 < raw.size(); i++) {
        if (raw[i] == '\r' && raw[i + 1] == '\n' && raw[i + 2] == '\r' && raw[i + 3] == '\n') { hdr = i + 4; break; }
    }
    if (hdr >= raw.size()) { printf("  http: malformed response\n"); return false; }
    std::string head((const char *) raw.data(), hdr);
    *status = atoi(head.c_str() + 9);
    out.assign(raw.begin() + (long) hdr, raw.end());
    return true;
}

static void cid_hex(const NusTmdContent &c, char out[33]) {
    snprintf(out, 33, "%08x", nus_content_cid(&c)); // NUS content ids are 4 bytes
}

static void sha_hex(const uint8_t *data, size_t n, char out[65]) {
    Sha256 c;
    sha256_init(c);
    sha256_update(c, data, n);
    uint8_t d[32];
    sha256_final(c, d);
    for (int i = 0; i < 32; i++) snprintf(out + i * 2, 3, "%02x", d[i]);
}

int main(int argc, char **argv) {
    const char *tid_s = argc > 1 && argv[1][0] != '-' ? argv[1] : "000500101000400a";
    int content_idx   = -1;
    for (int i = 1; i < argc; i++)
        if (strcmp(argv[i], "--content") == 0 && i + 1 < argc) content_idx = atoi(argv[++i]);

    uint64_t tid = 0;
    if (!nus_parse_tid(tid_s, &tid)) { printf("bad title id %s\n", tid_s); return 2; }
    char tidhex[17];
    nus_format_tid(tid, tidhex);
    printf("title %s  installable=%d\n", tidhex, nus_tid_installable(tid) ? 1 : 0);

    std::string base = std::string(NUS_URL_PREFIX) + tidhex + "/";
    int status       = 0;
    std::vector<uint8_t> tmd;
    if (!http_get(base + "tmd", tmd, &status)) return 1;
    printf("  tmd  HTTP %d, %u bytes\n", status, (unsigned) tmd.size());
    if (status != 200) return 1;

    // The real parser from the plugin.
    NusTitleMeta m;
    const char *why = nullptr;
    if (!nus_tmd_parse(tmd.data(), (uint32_t) tmd.size(), &m, &why)) {
        printf("  nus_tmd_parse FAILED: %s\n", why ? why : "?");
        return 1;
    }
    printf("  parsed ok: tid=%016llx ver=%u type=%u contents=%u app=%llu h3=%llu total=%llu tmd=%u\n",
           (unsigned long long) m.tid, (unsigned) m.version, (unsigned) m.type, (unsigned) m.num_contents,
           (unsigned long long) m.size_contents, (unsigned long long) m.size_h3,
           (unsigned long long) m.size_total, (unsigned) m.raw_size);

    std::vector<uint8_t> tik;
    if (http_get(base + "cetk", tik, &status)) {
        printf("  cetk HTTP %d, %u bytes%s\n", status, (unsigned) tik.size(),
               status == 200 ? " (a real ticket: NUSspli's generateTik is only needed when this 404s)" : "");
    }

    // Check the .h3 size of each content against NUSspli's getH3size().
    for (uint16_t i = 0; i < m.num_contents && i < 64; i++) {
        const uint8_t *tmdp = tmd.data();
        const NusTmdContent *c = nus_tmd_content(tmdp, i);
        if (!c) { printf("  content %u: missing\n", (unsigned) i); continue; }
        char ch[33];
        cid_hex(*c, ch);
        const uint64_t csize = nus_content_size(c);
        uint64_t want        = nus_h3_size(csize);
        std::vector<uint8_t> h3;
        std::string rel    = (m.num_contents == 1 ? std::string("h3") : std::string(ch) + ".h3");
        std::string h3path = base + rel;
        int st             = 0;
        if (!http_get(h3path, h3, &st)) continue;
        printf("  content %u cid=%s size=%llu hashed=%d h3 %s HTTP %d: %u bytes, nus_h3_size=%llu %s\n",
               (unsigned) i, ch, (unsigned long long) csize, nus_content_hashed(c) ? 1 : 0, rel.c_str(), st,
               (unsigned) h3.size(), (unsigned long long) want,
               (st == 200 && h3.size() == want) ? "MATCH" : "(differs)");

    }

    if (content_idx < 0) return 0;
    if ((uint32_t) content_idx >= m.num_contents) { printf("no such content\n"); return 2; }
    const NusTmdContent *c = nus_tmd_content(tmd.data(), (uint16_t) content_idx);
    if (!c) return 2;
    char ch[33];
    cid_hex(*c, ch);
    std::vector<uint8_t> body;
    if (!http_get(base + ch, body, &status)) return 1;
    char dig[65];
    sha_hex(body.data(), body.size(), dig);
    printf("  content[%d] HTTP %d: %u bytes (tmd says %llu) %s\n", content_idx, status, (unsigned) body.size(),
           (unsigned long long) nus_content_size(c),
           body.size() == nus_content_size(c) ? "SIZE MATCH" : "SIZE MISMATCH");
    printf("  sha256(encrypted as served) = %s\n", dig);
    printf("  sha256(tmd record)          = ");
    for (int i = 0; i < 8; i++) printf("%02x%02x%02x%02x", (unsigned) ((c->hash[i] >> 24) & 0xff),
                                       (unsigned) ((c->hash[i] >> 16) & 0xff), (unsigned) ((c->hash[i] >> 8) & 0xff),
                                       (unsigned) (c->hash[i] & 0xff));
    printf("  (the TMD hashes the decrypted content; MCP checks it on install)\n");
    return 0;
}