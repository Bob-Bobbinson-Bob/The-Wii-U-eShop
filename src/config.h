#pragma once
// Plugin settings (wiiu-eshop.ini on the SD card), shared by the eShop hooks and the local server.

#define INI_REL "wiiu/wiiu-eshop.ini"          // relative to the SD root
#define MUSIC_DIR_REL "wiiu/wiiu-eshop/music"   // user's own .bfstm files (seasonal music)
#define GLOBAL_HOST "eshop-u.surge.sh"   // default store + global apps and news for everyone
#define LOCAL_PORT 8571                     // in-eShop local server (Mii, music, downloads)

// This fork compiles the NUSspli backend into the plugin. It must not be replaced at runtime by
// an upstream release of the original project (which has no /nus/* endpoints), so the store's self-updater is
// disabled and a staged update is not applied.
#define WIIUESHOP_NUS_BUILD 1
// Archived videos: the plugin relays MP4 byte ranges from the Internet Archive's Wayback
// Machine (plain HTTP first, HTTPS fallback). The old Cloudflare Worker relay was retired.
#define ARCHIVE_HOST "web.archive.org"
// Global reviews (reviews/worker.js on Cloudflare): the default catalogue's titles.
#define REVIEWS_HOST "eshop-u-reviews.mirnuvikiara.workers.dev"
#define LANG_MIGRATION_VER "1.4.2"
#define NUS_HOST_DEFAULT "ccs.cdn.wup.shop.nintendo.net" // NUSspli's download server

struct Config {
    bool enabled           = true;
    bool logging           = true;       // 1 = write project logs in wiiu/wiiu-eshop; 0 = no project logs
    bool account_compat    = true;       // allow eShop launch without NNID/PNID (merged account compat)
    bool proxy             = true;       // the eShop opens http://127.0.0.1/ and the plugin answers it
    // 1 = the store page and the NUS catalogue ship inside the plugin: no PC, no shop server.
    // 0 = load the store from `host` (someone's own shop_server.py or another store).
    bool builtin           = true;
    // Settings -> Downloads -> "Download to SD option": show the "Download to SD only" button on
    // a NUS title page. 0 (default) = Download Management only.
    bool ask_install       = false;
    // Settings -> Downloads -> "Ask where to install titles": ask for system memory (MLC) or USB
    // before each Download Management handoff. 0 (default) = the console's normal default storage.
    bool ask_dest          = false;
    bool iosu_syslog       = false;      // 1 = send the IOSU syslog to a PC on the LAN (Mocha TCP syslog; diagnostic)
    char host[64]          = "";         // only used when builtin = 0
    int port               = 80;
    int catalog_region     = 0;          // built-in catalogue: 0 = this console, 1 = USA, 2 = Europe, 3 = Japan
    char bgm[40]           = "auto";     // auto | BGM_WOOD_MAIN | BGM_WOOD_SETTING | BGM_WOOD_BOOT_0 | sd:<name>
    bool assets            = true;       // get the original eShop images on the console (assets.cpp)
    char lang[8]           = "en";       // es | en | fr | de | it | pt | nl | ja
    char lang_ver[16]      = "";         // version that last applied one-time console language migration
    // NUS backend (NUSspli's download server). Point it elsewhere to mirror the CDN.
    char nus_host[64]      = "ccs.cdn.wup.shop.nintendo.net";
    int nus_port           = 80;
};

extern Config g_cfg;

bool parse_config_text(const char *text, Config &out);
bool bgm_value_ok(const char *v);
const char *season_now(); // "christmas", "halloween", "winter", "spring", "summer" or "autumn"

// Replace (or add) "key=value" in an ini text. Returns the new length, or -1 if it does not fit.
int ini_set(const char *in, const char *key, const char *value, char *out, int outSize);
