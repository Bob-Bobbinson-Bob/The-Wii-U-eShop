// Host check for the built-in store data (src/web_assets.cpp).
//
// It inflates exactly the bytes the plugin will serve and compares them with the
// files in shop/ninja, so a broken generator or a stale build cannot ship a page
// the console cannot load. It also proves WEB_ASSETS is sorted, which is what the
// plugin's binary search in web_serve() relies on.
//
//   tools/web_probe/check.sh
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <string>
#include <vector>

#include <zlib.h>

#include "../../src/web_assets.cpp"
#include "../../src/web_route.h"

static int failures = 0;

static void fail(const char *fmt, const char *a = "", const char *b = "") {
    std::printf("FAIL ");
    std::printf(fmt, a, b);
    std::printf("\n");
    failures++;
}

// Request path -> file in the repo, which is what the generator read.
static std::string source_file(const char *path) {
    if (strcmp(path, "/favicon.svg") == 0) return "shop/favicon.svg";
    if (strcmp(path, "/catalog-store.json") == 0) return "data/store_catalog.json";
    if (strcmp(path, "/title-videos.json") == 0) return "data/title_videos.json";
    if (strcmp(path, "/reviews.json") == 0) return "shop/ninja/store/data/reviews.json";
    if (strncmp(path, "/ninja/", 7) == 0) return std::string("shop") + path;
    return "";
}

static bool inflate(const WebAsset &a, std::vector<unsigned char> &out) {
    out.resize(a.rawLen);
    uLongf got = a.rawLen;
    if (a.rawLen > WEB_BUF_SIZE) { fail("asset %s inflates beyond the web buffer", a.path); return false; }
    if (uncompress(out.data(), &got, a.gz, a.gzLen) != Z_OK || got != a.rawLen) {
        fail("asset %s does not inflate to its recorded size", a.path);
        return false;
    }
    return true;
}

static std::vector<unsigned char> read_file(const std::string &path) {
    std::vector<unsigned char> data;
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return data;
    unsigned char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) data.insert(data.end(), buf, buf + n);
    fclose(f);
    return data;
}

int main() {
    // Routing regression: /ninja/store/ is 13 characters and must be stripped completely.
    struct { const char *path; const char *rel; } routes[] = {
        {"/ninja/store/meta/index.json", "meta/index.json"},
        {"/ninja/store/data/videos.json", "data/videos.json"},
        {"/ninja/store/", ""},
        {"/ninja/store", nullptr},
        {"/ninja/storex/a", nullptr},
        {"/ninja/art/000500001010ed00.jpg", nullptr},
    };
    for (auto &r : routes) {
        const char *got = web_store_rel(r.path);
        if ((got == nullptr) != (r.rel == nullptr) || (got && strcmp(got, r.rel) != 0))
            fail("web_store_rel(%s) returned the wrong pack path", r.path);
    }
    // Title artwork route: /title-art/<64 hex>.jpg|png -> lower-case file name.
    std::string hexA(64, 'a'), hexB(64, 'B'), hexLong(65, 'a');
    const std::string titleJpg = "/title-art/" + hexA + ".jpg";
    const std::string titlePng = "/title-art/" + hexB + ".png";
    const std::string wantPng = std::string(64, 'b') + ".png";
    const std::string wantJpg = hexA + ".jpg";
    struct { const char *path; const char *want; } titleRoutes[] = {
        {titleJpg.c_str(), wantJpg.c_str()},
        {titlePng.c_str(), wantPng.c_str()},
        {"/title-art/not-a-hash.jpg", nullptr},
        {"/title-art/0000000000000000000000000000000000000000000000000000000000000000.gif", nullptr},
        {"/title-art/0000000000000000000000000000000000000000000000000000000000000000", nullptr},
        {"/title-artx/0000000000000000000000000000000000000000000000000000000000000000.jpg", nullptr},
        {"/ninja/art/000500001010ed00.jpg", nullptr},
    };
    for (auto &r : titleRoutes) {
        char out[80] = "";
        bool ok = web_title_art_name(r.path, out, (int) sizeof(out));
        if ((r.want == nullptr) != !ok || (ok && strcmp(out, r.want) != 0))
            fail("web_title_art_name(%s) returned the wrong name", r.path);
    }
    char tiny[4];
    if (web_title_art_name(titleJpg.c_str(), tiny, (int) sizeof(tiny)))
        fail("title route accepted a too small output buffer %s", titleJpg.c_str());
    const std::string titleLong = "/title-art/" + hexLong + ".jpg";
    char smallOut[40];
    if (web_title_art_name(titleLong.c_str(), smallOut, (int) sizeof(smallOut)))
        fail("title route accepted a 65-character hash %s", titleLong.c_str());
    for (int i = 1; i < WEB_ASSET_COUNT; i++) {
        if (strcmp(WEB_ASSETS[i - 1].path, WEB_ASSETS[i].path) >= 0) {
            fail("WEB_ASSETS is not sorted at %s (binary search would miss files)", WEB_ASSETS[i].path);
        }
    }
    // Artwork: one JPEG per catalogue title, shipped in the artwork pack
    // (the plugin answers /ninja/art/<title id>.jpg from store-art.pack path art/).
    // It is not compiled into the plugin: the 8.8 MB blob exhausted Aroma's plugin memory.
    int arts = 0;
    if (DIR *d = opendir("data/nus_art")) {
        while (dirent *e = readdir(d)) {
            const char *name = e->d_name;
            if (strlen(name) != 20 || strcmp(name + 16, ".jpg") != 0) continue;
            bool hex = true;
            for (int k = 0; k < 16; k++) {
                hex = hex && ((name[k] >= '0' && name[k] <= '9') || (name[k] >= 'a' && name[k] <= 'f'));
            }
            if (!hex) continue;
            std::vector<unsigned char> disk = read_file(std::string("data/nus_art/") + name);
            std::vector<unsigned char> shipped = read_file(std::string("shop/ninja/store/art/") + name);
            if (disk.size() < 4 || disk[0] != 0xFF || disk[1] != 0xD8 ||
                disk[disk.size() - 2] != 0xFF || disk[disk.size() - 1] != 0xD9) {
                fail("icon %s is not a JPEG", name);
                continue;
            }
            if (shipped.size() != disk.size() || memcmp(shipped.data(), disk.data(), disk.size()) != 0) {
                fail("icon %s is missing from shop/ninja/store/art or differs from data/nus_art", name);
                continue;
            }
            std::printf("ART /ninja/art/%s\n", name);
            arts++;
        }
        closedir(d);
    }
    if (arts == 0) fail("data/nus_art has no icons");
    std::printf("%d game icons shipped in shop/ninja/store/art\n", arts);

    int checked = 0;
    for (int i = 0; i < WEB_ASSET_COUNT; i++) {
        const WebAsset &a = WEB_ASSETS[i];
        std::vector<unsigned char> raw;
        if (!inflate(a, raw)) continue;
        std::string src = source_file(a.path);
        if (src.empty()) { fail("asset %s has no source file mapping", a.path); continue; }
        std::vector<unsigned char> disk = read_file(src);
        if (disk.empty()) { fail("cannot read %s for %s", src.c_str(), a.path); continue; }
        if (disk.size() != raw.size() || memcmp(disk.data(), raw.data(), raw.size()) != 0) {
            fail("asset %s does not match %s", a.path, src.c_str());
            continue;
        }
        checked++;
    }
    std::printf("%d page files match their source\n", checked);

    const struct { const WebAsset *a; const char *name; } cats[] = {
        {&WEB_CATALOG_USA, "usa"}, {&WEB_CATALOG_EUR, "eur"}, {&WEB_CATALOG_JPN, "jpn"},
    };
    for (const auto &c : cats) {
        std::vector<unsigned char> raw;
        if (!inflate(*c.a, raw)) continue;
        if (raw.empty() || raw[0] != '{' || raw[raw.size() - 1] != '\n') { fail("catalogue %s is not JSON text", c.name); continue; }
        std::string out = std::string("obj/") + "builtin_catalog_" + c.name + ".json";
        FILE *f = fopen(out.c_str(), "wb");
        if (!f) { fail("cannot write %s", out.c_str()); continue; }
        fwrite(raw.data(), 1, raw.size(), f);
        fclose(f);
        std::printf("catalogue %s: %u bytes -> %s\n", c.name, (unsigned) raw.size(), out.c_str());
    }
    for (int i = 0; i < WEB_ASSET_COUNT; i++) std::printf("PATH %s\n", WEB_ASSETS[i].path);
    std::printf("WEB_MAX_RAW = %u\n", (unsigned) WEB_MAX_RAW);
    if (failures) {
        std::printf("%d FAILURES\n", failures);
        return 1;
    }
    std::printf("OK\n");
    return 0;
}
