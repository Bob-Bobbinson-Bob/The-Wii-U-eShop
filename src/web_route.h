/* Pack-relative path for a /ninja/store/ URL, or nullptr. The prefix length comes from the
 * literal itself, so the one-character off-by-one that silently 404'd every store file (all
 * artwork except the icons) cannot return. Host-tested by tools/web_probe/check.cpp. */
#ifndef WIIUESHOP_WEB_ROUTE_H
#define WIIUESHOP_WEB_ROUTE_H

#include <cstring>

static inline const char *web_store_rel(const char *path) {
    static const char kPrefix[] = "/ninja/store/";
    return path && std::strncmp(path, kPrefix, sizeof(kPrefix) - 1) == 0 ? path + (sizeof(kPrefix) - 1) : nullptr;
}

// Title-page artwork path: /title-art/<64 hex>.jpg or .png -> lower-case <name>.
// Host-tested by tools/web_probe/check.cpp.
static inline bool web_title_art_name(const char *path, char *out, int cap) {
    static const char kPrefix[] = "/title-art/";
    if (!path || std::strncmp(path, kPrefix, sizeof(kPrefix) - 1) != 0) return false;
    const char *name = path + (sizeof(kPrefix) - 1);
    if (std::strlen(name) != 68) return false;
    if (std::strcmp(name + 64, ".jpg") != 0 && std::strcmp(name + 64, ".png") != 0) return false;
    if (cap < 69) return false;
    for (int i = 0; i < 64; i++) {
        char c = name[i];
        if (c >= '0' && c <= '9') out[i] = c;
        else if (c >= 'a' && c <= 'f') out[i] = c;
        else if (c >= 'A' && c <= 'F') out[i] = (char) (c - 'A' + 'a');
        else return false;
    }
    std::memcpy(out + 64, name + 64, 5);
    return true;
}

#endif
