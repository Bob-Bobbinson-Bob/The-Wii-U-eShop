/**
 * The Wii U eShop - v12
 *
 * Makes the native Wii U eShop applet load our own page instead of the
 * Pretendo "eShop not available" page.
 *
 * How the block works (Inkay, src/patches/eshop_applet.cpp):
 *   when the eShop opens "vol/content/initial.oma", Inkay rewrites in MEM2
 *     https://ninja.wup.shop.nintendo.net/ninja/wood_index.html?
 *   to http://samurai.wup.shop.pretendo.cc/ninja/wood_index.html?
 *   and the applet's allowlist entry to http + samurai.wup.shop.pretendo.cc.
 *
 * What we do, in the eShop process:
 *   - right after initial.oma is opened (Inkay already ran) we read wiiu-eshop.ini from the SD
 *     and rewrite that URL and allowlist entry to http://<server>/ninja/wood_index.html?;
 *   - background music: when the applet opens its main stream (.../BGM_WOOD_MAIN.dspadpcm.bfstm)
 *     we open the chosen one instead: another applet stream, or the user's own .bfstm on the SD
 *     (bgm=auto picks wiiu/wiiu-eshop/music/<season>.bfstm by date);
 *   - we start a small local server (local_server.cpp) that the page uses for the Mii,
 *     the music setting and store downloads to the SD card.
 *   No IOSU patches, no SSL tricks, no DNS hijacking.
 */

#include "config.h"
#include "i18n.h"
#include "local_server.h"
#include "nus/nus_system.h"
#include "news_watch.h"
#include "assets.h"
#include "store_pack.h"
#include "sdfs.h"
#include "launch_marker.h"
#include "account_compat.h"

#include <wups.h>
#include <wups/config_api.h>
#include <wups/config/WUPSConfigItemBoolean.h>
#include <wups/config/WUPSConfigItemIPAddress.h>
#include <wups/config/WUPSConfigItemMultipleValues.h>
#include <wups/config/WUPSConfigItemStub.h>
#include <notifications/notifications.h>
#include <kernel/kernel.h>
#include <coreinit/cache.h>
#include <coreinit/debug.h>
#include <coreinit/filesystem.h>
#include <coreinit/memorymap.h>
#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <coreinit/title.h>

#include <nsysnet/_socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

WUPS_PLUGIN_NAME("The Wii U eShop");
WUPS_PLUGIN_DESCRIPTION("Native eShop applet with custom content");
WUPS_PLUGIN_VERSION("v1.0.0");
WUPS_PLUGIN_AUTHOR("Bob Bobbinson");
WUPS_PLUGIN_LICENSE("GPL-3.0");

WUPS_USE_WUT_DEVOPTAB();

#define CONFIG_PATH "fs:/vol/external01/" INI_REL
#define LOG_DIR_FS  "fs:/vol/external01/wiiu/wiiu-eshop"
#define LOG_PATH    LOG_DIR_FS "/wiiu-eshop.log"
#define TRACE_PATH  LOG_DIR_FS "/wiiu-eshop-trace.txt"

// MEM2 range scanned in the eShop process (same range Inkay uses).
#define SCAN_START 0x10000000u
#define SCAN_SIZE  0x10000000u

// ---------------------------------------------------------------------------
// Data the applet keeps in memory
// ---------------------------------------------------------------------------
struct eshop_allowlist {
    char scheme[16];
    char domain[128];
    char path[128];
    unsigned char flags[5];
};
static_assert(sizeof(eshop_allowlist) == 277, "allowlist layout");

static const char URL_NINTENDO[] = "https://ninja.wup.shop.nintendo.net/ninja/wood_index.html?";
static const char URL_PRETENDO[] = "http://samurai.wup.shop.pretendo.cc/ninja/wood_index.html?";
static_assert(sizeof(URL_NINTENDO) == sizeof(URL_PRETENDO), "url sizes");
static constexpr size_t URL_SIZE = sizeof(URL_PRETENDO); // 59, includes the NUL
static const char URL_PATH[] = "/ninja/b202/wood_index.html?"; // path tag: bypass cached old page/JS

static const eshop_allowlist ALLOW_NINTENDO = {
        "https", "samurai.wup.shop.nintendo.net", "", {1, 1, 1, 1, 0}};
static const eshop_allowlist ALLOW_PRETENDO = {
        "http", "samurai.wup.shop.pretendo.cc", "", {1, 1, 1, 1, 0}};

// ---------------------------------------------------------------------------
// Config
// ---------------------------------------------------------------------------
Config g_cfg;

static char g_url_new[URL_SIZE];
static eshop_allowlist g_allow_new;
static bool g_ready = false;

// Results of the last eShop launch: written in the eShop, logged later from the menu.
static volatile uint32_t g_runs         = 0;
static volatile uint32_t g_logged_runs  = 0;
static volatile uint32_t g_hit_url_p    = 0;
static volatile uint32_t g_hit_url_n    = 0;
static volatile uint32_t g_hit_allow_p  = 0;
static volatile uint32_t g_hit_allow_n  = 0;
static volatile uint32_t g_write_fail   = 0;
static volatile uint32_t g_scan_ms      = 0;
static volatile bool g_scanning         = false;
static volatile int g_ini_inproc        = 0;   // 1 = ini read inside the eShop, -1 = SD not reachable there
static volatile uint32_t g_bgm_seen     = 0;   // main BGM opens seen
static volatile uint32_t g_bgm_redirect = 0;   // ... and redirected
static char g_bgm_path[160];                    // last path redirected to (for the log)

// Music decided when the eShop opens.
static char g_bgm_applet[40];   // another applet stream name, or ""
static char g_bgm_sdrel[128];   // SD file relative to the SD root, or ""

static const char *const BGM_ALLOWED[] = {"BGM_WOOD_MAIN", "BGM_WOOD_SETTING", "BGM_WOOD_BOOT_0"};
static const char BGM_MAIN_FILE[]      = "BGM_WOOD_MAIN.dspadpcm.bfstm";

// ---------------------------------------------------------------------------
// Logging (only from plugin lifecycle hooks, never from inside the eShop)
// ---------------------------------------------------------------------------
static void log_line(const char *fmt, ...) {
    if (!g_cfg.logging) return;
    mkdir("fs:/vol/external01/wiiu", 0777);
    mkdir(LOG_DIR_FS, 0777);
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return;
    OSCalendarTime ct;
    OSTicksToCalendarTime(OSGetTime(), &ct);
    fprintf(f, "[%02d:%02d:%02d] ", ct.tm_hour, ct.tm_min, ct.tm_sec);
    va_list args;
    va_start(args, fmt);
    vfprintf(f, fmt, args);
    va_end(args);
    fputc('\n', f);
    fclose(f);
}

// Logging helpers for the merged account compatibility module (account_compat.cpp).
// Menu lines go to wiiu/wiiu-eshop/wiiu-eshop.log; eShop lines go to OSReport and to the
// in-memory diag text saved to wiiu/wiiu-eshop/wiiu-eshop-diag.txt after the applet closes.
// logging=0 turns all of these off.
void account_compat_log(const char *fmt, ...) {
    char msg[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    msg[sizeof(msg) - 1] = '\0';
    log_line("[eshop-account-compat] %s", msg);
}

void account_compat_log_eshop(const char *fmt, ...) {
    if (!g_cfg.logging) return;
    char msg[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    msg[sizeof(msg) - 1] = '\0';
    OSReport("[eshop-account-compat] %s\n", msg);
    diag("[eshop-account-compat] %s", msg);
}

// ---------------------------------------------------------------------------
// Ini
// ---------------------------------------------------------------------------
static const char DEFAULT_INI[] =
        "# The Wii U eShop configuration\n"
        "# The store page and the Wii U catalogue ship in the plugin. No server is needed.\n"
        "# Catalogue region: auto (this console), usa, eur or jpn\n"
        "region=auto\n"
        "# 1 = a NUS title page shows the option to only download the files to the SD card\n"
        "ask_install=0\n"
        "# 1 = ask where to install each title (system memory or USB) before Download Management\n"
        "ask_dest=0\n"
        "# 1 = enabled, 0 = leave the eShop unchanged\n"
        "enabled=1\n"
        "# 1 = allow the eShop to start from the Wii U Menu without a NNID/PNID (account compatibility)\n"
        "account_compat=1\n"
        "# 1 = write logs in wiiu/wiiu-eshop (wiiu-eshop.log, -home.log, -diag.txt, -diag-job.txt, -note.txt, -trace.txt); 0 = disable all logs\n"
        "logging=1\n"
        "# 1 = send the IOSU syslog (NIM, EC, ...) to a PC on the local network over TCP (diagnostic):\n"
        "# the PC listens on TCP 7965 and sends the UDP beacon 'WIIU_TCP_SYSLOG_BEACON_V1' to port 4445\n"
        "iosu_syslog=0\n"
        "# Background music: auto (seasonal files in wiiu/wiiu-eshop/music), BGM_WOOD_MAIN,\n"
        "# BGM_WOOD_SETTING, BGM_WOOD_BOOT_0, or sd:<name> (wiiu/wiiu-eshop/music/<name>.bfstm)\n"
        "bgm=auto\n"
        "# 1 = download the original eShop images once (personal use), 0 = disabled\n"
        "assets=1\n"
        "# Language: es, en, fr, de, it, pt, nl, ja\n"
        "lang=en\n"
        "# NUS download server used by the store's download buttons (NUSspli's CDN)\n"
        "nus_host=" NUS_HOST_DEFAULT "\n"
        "nus_port=80\n";

// Hostname or IPv4 address for the NUS mirror setting (nus_host).
static bool host_ok_text(const char *h) {
    size_t n = strlen(h);
    if (n == 0 || n >= 64) return false;
    for (size_t i = 0; i < n; i++) {
        char ch = h[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '-'))
            return false;
    }
    return true;
}

static char *trim(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = '\0';
    return s;
}

bool bgm_value_ok(const char *v) {
    if (strcmp(v, "auto") == 0) return true;
    for (auto name : BGM_ALLOWED) {
        if (strcmp(v, name) == 0) return true;
    }
    if (strncmp(v, "sd:", 3) != 0) return false;
    const char *n = v + 3;
    size_t len    = strlen(n);
    if (len == 0 || len > 32) return false;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char) n[i];
        if (c < 0x20 || c == 0x7F || c == '/' || c == '\\' || c == ':' || c == '"' || c == '?' ||
            c == '*' || c == '<' || c == '>' || c == '|') return false;
    }
    return true;
}

bool parse_config_text(const char *text, Config &cfg) {
    char line[200];
    const char *p = text;
    while (*p) {
        size_t n = strcspn(p, "\n");
        size_t k = n < sizeof(line) - 1 ? n : sizeof(line) - 1;
        memcpy(line, p, k);
        line[k] = '\0';
        p += n;
        if (*p == '\n') p++;
        char *l = trim(line);
        if (*l == '#' || *l == ';' || *l == '\0') continue;
        char *eq = strchr(l, '=');
        if (!eq) continue;
        *eq       = '\0';
        char *key = trim(l);
        char *val = trim(eq + 1);
        if (strcmp(key, "server") == 0) {
            snprintf(cfg.host, sizeof(cfg.host), "%s", val);
        } else if (strcmp(key, "port") == 0) {
            cfg.port = atoi(val);
        } else if (strcmp(key, "enabled") == 0) {
            cfg.enabled = atoi(val) != 0;
        } else if (strcmp(key, "proxy") == 0) {
            cfg.proxy = atoi(val) != 0;
        } else if (strcmp(key, "builtin") == 0) {
            cfg.builtin = atoi(val) != 0;
        } else if (strcmp(key, "ask_install") == 0) {
            cfg.ask_install = atoi(val) != 0;
        } else if (strcmp(key, "ask_dest") == 0) {
            cfg.ask_dest = atoi(val) != 0;
        } else if (strcmp(key, "iosu_syslog") == 0) {
            cfg.iosu_syslog = atoi(val) != 0;
        } else if (strcmp(key, "region") == 0) {
            if (strcmp(val, "usa") == 0) cfg.catalog_region = 1;
            else if (strcmp(val, "eur") == 0) cfg.catalog_region = 2;
            else if (strcmp(val, "jpn") == 0) cfg.catalog_region = 3;
            else cfg.catalog_region = 0;
        } else if (strcmp(key, "account_compat") == 0) {
            cfg.account_compat = atoi(val) != 0;
        } else if (strcmp(key, "logging") == 0) {
            cfg.logging = atoi(val) != 0;
        } else if (strcmp(key, "assets") == 0) {
            cfg.assets = atoi(val) != 0;
        } else if (strcmp(key, "bgm") == 0 && bgm_value_ok(val)) {
            snprintf(cfg.bgm, sizeof(cfg.bgm), "%s", val);
        } else if (strcmp(key, "lang") == 0 && lang_valid(val)) {
            snprintf(cfg.lang, sizeof(cfg.lang), "%s", val);
        } else if (strcmp(key, "lang_ver") == 0) {
            snprintf(cfg.lang_ver, sizeof(cfg.lang_ver), "%s", val);
        } else if (strcmp(key, "nus_host") == 0 && host_ok_text(val)) {
            snprintf(cfg.nus_host, sizeof(cfg.nus_host), "%s", val);
        } else if (strcmp(key, "nus_port") == 0) {
            int p = atoi(val);
            if (p > 0 && p <= 65535) cfg.nus_port = p;
        }
    }
    return true;
}

int ini_set(const char *in, const char *key, const char *value, char *out, int outSize) {
    int used = 0;
    bool done = false;
    size_t kl = strlen(key);
    const char *p = in;
    while (*p) {
        size_t n = strcspn(p, "\n");
        const char *l = p;
        while (*l == ' ' || *l == '\t') l++;
        bool match = strncmp(l, key, kl) == 0 && (l[kl] == '=' || l[kl] == ' ' || l[kl] == '\t');
        int w;
        if (match) {
            w = done ? 0 : snprintf(out + used, outSize - used, "%s=%s\n", key, value);
            done = true;
        } else {
            w = snprintf(out + used, outSize - used, "%.*s\n", (int) n, p);
        }
        if (w < 0 || used + w >= outSize) return -1;
        used += w;
        p += n;
        if (*p == '\n') p++;
    }
    if (!done) {
        int w = snprintf(out + used, outSize - used, "%s=%s\n", key, value);
        if (w < 0 || used + w >= outSize) return -1;
        used += w;
    }
    return used;
}

// Translate the plugin's known legacy Spanish comments in place while keeping user settings
// and any custom comments intact. The migration is idempotent and runs when the config is read.
static int englishize_ini_comments(const char *in, char *out, int outSize) {
    static const char *const oldText[] = {
        "# The Wii U eShop - configuracion", "# 1 = activo, 0 = no tocar la eShop",
        "# 1 = reemplazar tambien la eShop real de Nintendo (cuando Inkay/Pretendo esta apagado)",
        "# Musica de fondo: auto (por temporada, archivos en wiiu/wiiu-eshop/music), BGM_WOOD_MAIN,",
        "# BGM_WOOD_SETTING, BGM_WOOD_BOOT_0 o sd:<nombre> (wiiu/wiiu-eshop/music/<nombre>.bfstm)",
        "# 1 = descargar las imagenes originales de la eShop la primera vez (uso personal), 0 = no",
        "# Idioma / Language: es, en, fr, de, it, pt, nl, ja",
        "# Musica de fondo: BGM_WOOD_MAIN, BGM_WOOD_SETTING o BGM_WOOD_BOOT_0",
    };
    static const char *const newText[] = {
        "# The Wii U eShop configuration", "# 1 = enabled, 0 = leave the eShop unchanged",
        "# Old setting (ignored): the Nintendo eShop page is always replaced",
        "# Background music: auto (seasonal files in wiiu/wiiu-eshop/music), BGM_WOOD_MAIN,",
        "# BGM_WOOD_SETTING, BGM_WOOD_BOOT_0, or sd:<name> (wiiu/wiiu-eshop/music/<name>.bfstm)",
        "# 1 = download the original eShop images once (personal use), 0 = disabled",
        "# Language: es, en, fr, de, it, pt, nl, ja",
        "# Background music: BGM_WOOD_MAIN, BGM_WOOD_SETTING, or BGM_WOOD_BOOT_0",
    };
    int used = 0;
    const char *p = in;
    while (*p) {
        size_t n = strcspn(p, "\n");
        size_t len = n;
        if (len && p[len - 1] == '\r') len--;
        const char *line = p;
        size_t outLen = len;
        for (size_t i = 0; i < sizeof(oldText) / sizeof(oldText[0]); i++) {
            if (strlen(oldText[i]) == len && memcmp(p, oldText[i], len) == 0) {
                line = newText[i];
                outLen = strlen(newText[i]);
                break;
            }
        }
        if (used + (int) outLen + 2 > outSize) return -1;
        memcpy(out + used, line, outLen);
        used += (int) outLen;
        out[used++] = '\n';
        p += n;
        if (*p == '\n') p++;
    }
    out[used] = '\0';
    return used;
}

const char *season_now() {
    OSCalendarTime ct;
    OSTicksToCalendarTime(OSGetTime(), &ct);
    int md = (ct.tm_mon + 1) * 100 + ct.tm_mday; // e.g. 1225
    if (md >= 1201 || md <= 106) return "christmas";
    if (md >= 1020 && md <= 1031) return "halloween";
    if (md >= 320 && md <= 620) return "spring";
    if (md >= 621 && md <= 922) return "summer";
    if (md >= 923 && md <= 1130) return "autumn";
    return "winter";
}

// Point the replacement URL and allowlist entry at another host (proxy mode: 127.0.0.1).
static void set_target(const char *hostport) {
    memset(g_url_new, 0, sizeof(g_url_new));
    snprintf(g_url_new, sizeof(g_url_new), "http://%s%s", hostport, URL_PATH);
    memset(&g_allow_new, 0, sizeof(g_allow_new));
    strcpy(g_allow_new.scheme, "http");
    strncpy(g_allow_new.domain, hostport, sizeof(g_allow_new.domain) - 1);
    memcpy(g_allow_new.flags, ALLOW_PRETENDO.flags, sizeof(g_allow_new.flags));
}

// Build the replacement URL and allowlist entry from a config. Returns false if the URL is too long.
static bool apply_config(const Config &cfg) {
    // The built-in store is served by this plugin on 127.0.0.1, so it always runs in proxy
    // mode and needs no host of its own.
    Config c = cfg;
    // 1.5.5: the store always ships in the plugin. The old store-server mode is gone, so a
    // console whose ini still says builtin=0 goes back to the built-in catalogue.
    c.builtin = true;
    c.proxy   = true;
    snprintf(c.host, sizeof(c.host), "127.0.0.1");
    c.port = 80;
    const char *host = "127.0.0.1";
    char hostport[80];
    int port = 80;
    snprintf(hostport, sizeof(hostport), "%s", host);

    char url[128];
    int n = snprintf(url, sizeof(url), "http://%s%s", hostport, URL_PATH);
    g_cfg      = c;
    g_cfg.port = port;
    if (host[0] == '\0' || n <= 0 || (size_t) n >= URL_SIZE) {
        g_ready = false;
        return false;
    }
    memset(g_url_new, 0, sizeof(g_url_new));
    memcpy(g_url_new, url, n);
    memset(&g_allow_new, 0, sizeof(g_allow_new));
    strcpy(g_allow_new.scheme, "http");
    strncpy(g_allow_new.domain, hostport, sizeof(g_allow_new.domain) - 1);
    memcpy(g_allow_new.flags, ALLOW_PRETENDO.flags, sizeof(g_allow_new.flags));
    g_ready = true;
    return true;
}

// Plugin context (Wii U Menu etc.): wut devoptab works here.
static void load_config() {
    static char text[0x1000], outA[0x1100], outB[0x1100];
    const char *consoleLang = detect_console_lang();
    const bool loggingWasOn = g_cfg.logging;
    Config cfg;
    FILE *f = fopen(CONFIG_PATH, "r");
    if (!f) {
        parse_config_text(DEFAULT_INI, cfg);
        g_cfg.logging = cfg.logging;
        snprintf(cfg.lang, sizeof(cfg.lang), "%s", consoleLang);
        snprintf(cfg.lang_ver, sizeof(cfg.lang_ver), "%s", LANG_MIGRATION_VER);
        int m = ini_set(DEFAULT_INI, "lang", cfg.lang, outA, sizeof(outA));
        if (m > 0) m = ini_set(outA, "lang_ver", cfg.lang_ver, outB, sizeof(outB));
        f = fopen(CONFIG_PATH, "w");
        if (f) {
            if (m > 0) fwrite(outB, 1, (size_t) m, f);
            else fputs(DEFAULT_INI, f);
            fclose(f);
        }
        log_line("Config: created %s (language=%s, console=%s)", CONFIG_PATH, cfg.lang, consoleLang);
    } else {
        size_t n = fread(text, 1, sizeof(text) - 1, f);
        text[n]  = '\0';
        fclose(f);
        parse_config_text(text, cfg);
        g_cfg.logging = cfg.logging; // set before any log_line below
        int en = englishize_ini_comments(text, outA, sizeof(outA));
        if (en > 0 && ((size_t) en != n || memcmp(text, outA, (size_t) en) != 0)) {
            memcpy(text, outA, (size_t) en + 1);
            f = fopen(CONFIG_PATH, "w");
            if (f) { fwrite(text, 1, (size_t) en, f); fclose(f); }
            log_line("Config: translated legacy comments to English");
        }
        // One-time migration for users upgrading from previous versions (only for v1.4.2).
        if (strcmp(cfg.lang_ver, LANG_MIGRATION_VER) != 0) {
            snprintf(cfg.lang, sizeof(cfg.lang), "%s", consoleLang);
            snprintf(cfg.lang_ver, sizeof(cfg.lang_ver), "%s", LANG_MIGRATION_VER);
            int m = ini_set(text, "lang", cfg.lang, outA, sizeof(outA));
            if (m > 0) m = ini_set(outA, "lang_ver", cfg.lang_ver, outB, sizeof(outB));
            if (m > 0 && (f = fopen(CONFIG_PATH, "w")) != nullptr) {
                fwrite(outB, 1, (size_t) m, f);
                fclose(f);
            }
            log_line("Config: v%s language migration -> lang=%s (console=%s)", LANG_MIGRATION_VER, cfg.lang, consoleLang);
        }
    }
    if (!apply_config(cfg)) {
        log_line("Config ERROR: server '%s' makes the URL too long (maximum %u characters). Plugin disabled.",
                 cfg.host, (unsigned) (URL_SIZE - 1));
        return;
    }
    if (loggingWasOn && !g_cfg.logging && g_cfg.iosu_syslog) nus_system_syslog_stop();
    log_line("Config: enabled=%d account_compat=%d logging=%d url=%s bgm=%s lang=%s", g_cfg.enabled, g_cfg.account_compat,
             g_cfg.logging, g_url_new, g_cfg.bgm, g_cfg.lang);
}

// Wii U Menu (plugin context, devoptab works): read the ini and decide the music for the next
// eShop launch. The eShop itself never reads the SD (it can be killed in the middle of it).
static bool sd_file_exists(const char *rel) {
    char p[200];
    snprintf(p, sizeof(p), "fs:/vol/external01/%s", rel);
    struct stat st;
    return stat(p, &st) == 0;
}

// One-time SD layout migration from the old project names (eShop-U / larp):
//   wiiu/eshop-u.ini               -> wiiu/wiiu-eshop.ini
//   wiiu/wiiu-eshop*.log/txt       -> wiiu/wiiu-eshop/ (only with logging=1)
//   wiiu/eshop-u/larp              -> wiiu/wiiu-eshop/store
//   wiiu/eshop-u/{music,cache,...} -> wiiu/wiiu-eshop/{music,cache,...}
//   wiiu/eshop-u-{log,diag,...}    -> wiiu/wiiu-eshop-{log,diag,...}
//   plugins/eshop-u.wps            -> removed once plugins/wiiu-eshop.wps exists
// Existing data in the new layout is never overwritten; old folders are removed only when empty.
static void migrate_one(const char *from, const char *to) {
    struct stat st;
    if (stat(to, &st) == 0) return;
    if (stat(from, &st) != 0) return;
    if (rename(from, to) == 0) log_line("Migration: %s -> %s", from + 19, to + 19);
    else log_line("Migration FAILED: %s -> %s", from + 19, to + 19);
}

// A log file whose destination already exists (the new start banner is written before
// migration runs) is appended to the destination; the old file is removed only after a
// complete append, so old lines are kept and nothing in the new layout is overwritten.
static void migrate_log(const char *from, const char *to) {
    struct stat st;
    if (stat(from, &st) != 0) return;
    if (stat(to, &st) != 0) {
        migrate_one(from, to);
        return;
    }
    FILE *in  = fopen(from, "rb");
    FILE *out = fopen(to, "ab");
    if (!in || !out) {
        if (in) fclose(in);
        if (out) fclose(out);
        log_line("Migration FAILED: %s -> %s (append)", from + 19, to + 19);
        return;
    }
    char buf[512];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            ok = false;
            break;
        }
    }
    if (ferror(in)) ok = false;
    fclose(in);
    fclose(out);
    if (ok && remove(from) == 0) log_line("Migration: merged %s -> %s", from + 19, to + 19);
    else log_line("Migration FAILED: %s -> %s (append)", from + 19, to + 19);
}

static void migrate_legacy_sd() {
    static const char *const root = "fs:/vol/external01/";
    char a[256], b[256];
    struct stat st;
    const char *oldRoot = "fs:/vol/external01/wiiu/eshop-u";
    const char *newRoot = "fs:/vol/external01/wiiu/wiiu-eshop";
    mkdir(newRoot, 0777);
    // ini next to the wiiu folder's root
    migrate_one("fs:/vol/external01/wiiu/eshop-u.ini", "fs:/vol/external01/wiiu/wiiu-eshop.ini");
    // Logs moved into wiiu/wiiu-eshop. Only move them while logging is on: with logging off,
    // no log file is created or written.
    if (g_cfg.logging) {
        static const char *const logs[][2] = {
                {"wiiu/eshop-u.log", "wiiu/wiiu-eshop/wiiu-eshop.log"},
                {"wiiu/eshop-u-diag.txt", "wiiu/wiiu-eshop/wiiu-eshop-diag.txt"},
                {"wiiu/eshop-u-diag-job.txt", "wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt"},
                {"wiiu/eshop-u-note.txt", "wiiu/wiiu-eshop/wiiu-eshop-note.txt"},
                {"wiiu/eshop-u-trace.txt", "wiiu/wiiu-eshop/wiiu-eshop-trace.txt"},
                {"wiiu/wiiu-eshop.log", "wiiu/wiiu-eshop/wiiu-eshop.log"},
                {"wiiu/wiiu-eshop-diag.txt", "wiiu/wiiu-eshop/wiiu-eshop-diag.txt"},
                {"wiiu/wiiu-eshop-diag-job.txt", "wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt"},
                {"wiiu/wiiu-eshop-note.txt", "wiiu/wiiu-eshop/wiiu-eshop-note.txt"},
                {"wiiu/wiiu-eshop-home.log", "wiiu/wiiu-eshop/wiiu-eshop-home.log"},
                {"wiiu/wiiu-eshop-trace.txt", "wiiu/wiiu-eshop/wiiu-eshop-trace.txt"},
        };
        for (auto &f : logs) {
            snprintf(a, sizeof(a), "%s%s", root, f[0]);
            snprintf(b, sizeof(b), "%s%s", root, f[1]);
            migrate_log(a, b);
        }
    }
    // old data folder -> new data folder (page folder larp -> store)
    if (stat(oldRoot, &st) == 0) {
        snprintf(a, sizeof(a), "%s/larp", oldRoot);
        snprintf(b, sizeof(b), "%s/store", newRoot);
        migrate_one(a, b);
        static const char *const entries[] = {"music", "cache", "tickets", "img", "update", "tmp", "data", "news_seen.txt"};
        for (auto e : entries) {
            snprintf(a, sizeof(a), "%s/%s", oldRoot, e);
            snprintf(b, sizeof(b), "%s/%s", newRoot, e);
            migrate_one(a, b);
        }
        if (rmdir(oldRoot) == 0) log_line("Migration: removed empty wiiu/eshop-u");
        else log_line("Migration: wiiu/eshop-u still has files (new layout already complete)");
    }
    // the old plugin binary is no longer loaded once the new one is installed
    const char *newPlug  = "fs:/vol/external01/wiiu/environments/aroma/plugins/wiiu-eshop.wps";
    const char *oldPlug  = "fs:/vol/external01/wiiu/environments/aroma/plugins/eshop-u.wps";
    if (stat(newPlug, &st) == 0 && stat(oldPlug, &st) == 0) {
        if (remove(oldPlug) == 0) log_line("Migration: removed old plugins/eshop-u.wps");
    }
    // v1.8.0 merged the account compatibility plugin into this one.
    const char *compatPlug = "fs:/vol/external01/wiiu/environments/aroma/plugins/eshop-account-compat.wps";
    if (stat(newPlug, &st) == 0 && stat(compatPlug, &st) == 0) {
        if (remove(compatPlug) == 0) log_line("Migration: removed old plugins/eshop-account-compat.wps (merged into this plugin)");
    }
}

static void prepare_launch() {
    load_config();
    g_ini_inproc    = 1;
    g_bgm_applet[0] = '\0';
    g_bgm_sdrel[0]  = '\0';
    {
        // Music: user's file on the SD (sd:<name>, or auto -> <season>.bfstm), else an applet stream.
        char rel[128];
        if (strncmp(g_cfg.bgm, "sd:", 3) == 0) {
            snprintf(rel, sizeof(rel), "%s/%s.bfstm", MUSIC_DIR_REL, g_cfg.bgm + 3);
            if (sd_file_exists(rel)) snprintf(g_bgm_sdrel, sizeof(g_bgm_sdrel), "%s", rel);
        } else if (strcmp(g_cfg.bgm, "auto") == 0) {
            // <season>.bfstm in English; older Spanish names still work. Christmas falls back to
            // winter and Halloween to autumn when there is no file for them.
            static const char *const order[][4] = {
                    {"christmas", "navidad", "winter", "invierno"}, {"halloween", "halloween", "autumn", "otono"},
                    {"spring", "primavera", nullptr, nullptr},     {"summer", "verano", nullptr, nullptr},
                    {"autumn", "otono", nullptr, nullptr},         {"winter", "invierno", nullptr, nullptr}};
            const char *season = season_now();
            for (auto &row : order) {
                if (strcmp(row[0], season) != 0) continue;
                for (const char *name : row) {
                    if (!name) break;
                    snprintf(rel, sizeof(rel), "%s/%s.bfstm", MUSIC_DIR_REL, name);
                    if (sd_file_exists(rel)) { snprintf(g_bgm_sdrel, sizeof(g_bgm_sdrel), "%s", rel); break; }
                }
                break;
            }
        }
    }
    if (!g_bgm_sdrel[0] && strncmp(g_cfg.bgm, "BGM_WOOD_", 9) == 0 && strcmp(g_cfg.bgm, "BGM_WOOD_MAIN") != 0) {
        snprintf(g_bgm_applet, sizeof(g_bgm_applet), "%s", g_cfg.bgm);
    }
}

// ---------------------------------------------------------------------------
// Memory rewrite (runs inside the eShop process)
// ---------------------------------------------------------------------------
static bool kernel_write(uint32_t dst, const void *src_stack, size_t len) {
    uint32_t pdst = OSEffectiveToPhysical(dst);
    uint32_t psrc = OSEffectiveToPhysical((uint32_t) src_stack);
    if (pdst == 0 || psrc == 0) return false;
    KernelCopyData(pdst, psrc, len);
    DCFlushRange((void *) dst, len);
    return memcmp((const void *) dst, src_stack, len) == 0;
}

// Addresses where the last scan found the eShop URL / allowlist. The applet loads at the same
// addresses every launch, so a new launch shows up as the original URL back at one of them.
#define MAX_SPOTS 6
static uint32_t g_spot[MAX_SPOTS];
static uint8_t g_spot_kind[MAX_SPOTS]; // 0 = url, 1 = allowlist
static volatile int g_spots = 0;
static volatile uint32_t g_quickUrls = 0; // URL (not allowlist) spots rewritten by quick_rewrite
static char g_url_written[URL_SIZE];           // URL written in the previous launch ("" = none)
static eshop_allowlist g_allow_written;

static void add_spot(uint32_t addr, int kind) {
    for (int i = 0; i < g_spots; i++) if (g_spot[i] == addr) return;
    if (g_spots < MAX_SPOTS) { g_spot[g_spots] = addr; g_spot_kind[g_spots] = (uint8_t) kind; g_spots = g_spots + 1; }
}

// True when a remembered spot holds the original URL again: the applet was loaded anew without
// opening initial.oma. Only used once per eShop instance (see after_open), because the original
// URL also reappears while the eShop closes.
static bool spot_mapped(uint32_t addr, size_t len) {
    return addr != 0 && OSEffectiveToPhysical(addr) != 0 &&
           OSEffectiveToPhysical(addr + (uint32_t) len - 1u) != 0;
}

static bool original_url_back() {
    for (int i = 0; i < g_spots; i++) {
        if (g_spot_kind[i] != 0) continue;
        if (!spot_mapped(g_spot[i], URL_SIZE)) continue;
        const void *a = (const void *) g_spot[i];
        if (memcmp(a, URL_PRETENDO, URL_SIZE) == 0) return true;
        if (memcmp(a, URL_NINTENDO, URL_SIZE) == 0) return true;
    }
    return false;
}

// Rewrite the remembered spots straight away (the full scan takes ~1.7 s).
static uint32_t quick_rewrite() {
    char url_new[URL_SIZE];
    eshop_allowlist allow_new;
    memcpy(url_new, g_url_new, sizeof(url_new));
    memcpy(&allow_new, &g_allow_new, sizeof(allow_new));
    uint32_t n = 0;
    for (int i = 0; i < g_spots; i++) {
        const void *a = (const void *) g_spot[i];
        size_t len = g_spot_kind[i] == 0 ? URL_SIZE : sizeof(eshop_allowlist);
        if (!spot_mapped(g_spot[i], len)) continue;
        if (g_spot_kind[i] == 0) {
            if (memcmp(a, URL_PRETENDO, URL_SIZE) == 0 || memcmp(a, URL_NINTENDO, URL_SIZE) == 0 ||
                (g_url_written[0] && memcmp(a, g_url_written, URL_SIZE) == 0)) {
                bool wrote = kernel_write(g_spot[i], url_new, URL_SIZE);
                if (wrote) { n++; g_quickUrls = g_quickUrls + 1; }
            }
        } else {
            if (memcmp(a, &ALLOW_PRETENDO, sizeof(eshop_allowlist)) == 0 ||
                memcmp(a, &ALLOW_NINTENDO, sizeof(eshop_allowlist)) == 0 ||
                (g_url_written[0] && memcmp(a, &g_allow_written, sizeof(eshop_allowlist)) == 0))
                n += kernel_write(g_spot[i], &allow_new, sizeof(allow_new)) ? 1 : 0;
        }
    }
    return n;
}

static void rewrite_eshop_memory() {
    // Copies on this thread's stack (process memory), so OSEffectiveToPhysical
    // can always translate the source address.
    char url_new[URL_SIZE];
    eshop_allowlist allow_new;
    memcpy(url_new, g_url_new, sizeof(url_new));
    memcpy(&allow_new, &g_allow_new, sizeof(allow_new));

    struct Pattern {
        const void *orig;
        size_t size;
        const void *repl;
        volatile uint32_t *hits;
    } patterns[] = {
            {URL_PRETENDO, URL_SIZE, url_new, &g_hit_url_p},
            {&ALLOW_PRETENDO, sizeof(eshop_allowlist), &allow_new, &g_hit_allow_p},
            {URL_NINTENDO, URL_SIZE, url_new, &g_hit_url_n},
            {&ALLOW_NINTENDO, sizeof(eshop_allowlist), &allow_new, &g_hit_allow_n},
    };

    const uint32_t end = SCAN_START + SCAN_SIZE - sizeof(eshop_allowlist);
    for (uint32_t addr = SCAN_START; addr < end; addr++) {
        if (*(const volatile char *) addr != 'h') continue; // every pattern starts with "http"
        for (auto &p : patterns) {
            if (memcmp((const void *) addr, p.orig, p.size) != 0) continue;
            if (kernel_write(addr, p.repl, p.size)) {
                *p.hits = *p.hits + 1;
                add_spot(addr, p.size == URL_SIZE ? 0 : 1);
            } else {
                g_write_fail = g_write_fail + 1;
            }
            addr += p.size - 1;
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// Background music redirect
// ---------------------------------------------------------------------------
// If path is the main BGM stream and another track is chosen, write the new path to out and return it.
static const char *bgm_redirect(FSClient *client, const char *path, char *out, size_t outSize) {
    if (!path || !g_cfg.enabled) return path;
    const char *hit = strstr(path, BGM_MAIN_FILE);
    if (!hit) return path;
    g_bgm_seen = g_bgm_seen + 1;
    int n = 0;
    if (g_bgm_sdrel[0]) {
        char mount[128];
        if (!sd_mount_on(client, mount, sizeof(mount))) return path; // SD not reachable: keep the original
        n = snprintf(out, outSize, "%s/%s", mount, g_bgm_sdrel);
    } else if (g_bgm_applet[0]) {
        n = snprintf(out, outSize, "%.*s%s.dspadpcm.bfstm", (int) (hit - path), path, g_bgm_applet);
    } else {
        return path;
    }
    if (n <= 0 || (size_t) n >= outSize) return path;
    size_t keep = (size_t) n < sizeof(g_bgm_path) - 1 ? (size_t) n : sizeof(g_bgm_path) - 1;
    memcpy(g_bgm_path, out, keep);
    g_bgm_path[keep] = '\0';
    g_bgm_redirect   = g_bgm_redirect + 1;
    return out;
}

// Trace of the files the eShop opens (wiiu/wiiu-eshop/wiiu-eshop-trace.txt). Only in memory: the Wii U Menu
// writes it to the SD when it gets the screen back (nothing is written from inside the eShop).
static char g_trace[0x1400];
static volatile int g_traceLen = 0, g_traceN = 0;
static OSTime g_traceLast = 0;
static volatile uint32_t g_traceSerial = 0;

static void trace_open(const char *path, char kind) {
    if (!g_cfg.logging || !path || strstr(path, "wiiu/wiiu-eshop")) return;
    OSTime now = OSGetTime();
    if (g_traceLast == 0 || OSTicksToMilliseconds(now - g_traceLast) > 8000) { // a new burst of opens
        g_traceLen = 0;
        g_traceN   = 0;
        g_trace[0] = 0;
    }
    g_traceLast = now;
    g_traceN = g_traceN + 1;
    if (g_traceN > 64) return;
    OSCalendarTime ct;
    OSTicksToCalendarTime(now, &ct);
    int len = g_traceLen;
    int n = snprintf(g_trace + len, sizeof(g_trace) - len, "[%02d:%02d:%02d.%03d] %c %s srv=%d inst=%u\n", ct.tm_hour, ct.tm_min,
                     ct.tm_sec, ct.tm_msec, kind, path, g_srv_state, (unsigned) g_es_instance);
    if (n > 0 && len + n < (int) sizeof(g_trace)) {
        g_traceLen    = len + n;
        g_traceSerial = g_traceSerial + 1;
    }
}

static OSTime g_initial_at = 0;          // last launch started by initial.oma
static volatile uint32_t g_setup_inst = 0; // eShop instance in which the last launch was set up
static volatile uint32_t g_sockfix_inst = 0; // eShop instance in which the socket-init host fix ran
static uint32_t g_connLog = 0;              // diag budget: browser connections to the local store port

// A launch is set up:
//   - on initial.oma, which only a real start opens (the sync/async pair of the same open, a few
//     ms apart, counts once);
//   - or, once per eShop instance, when the original URL is back in memory (a start that did not
//     open initial.oma). The instance changes only when the Wii U Menu gets the screen back, so
//     the files the eShop opens while it closes can no longer look like a new launch.
// Everything done here runs inside the eShop's own FSOpenFile call: no SD access, no waiting.
static void launch_setup(const char *trigger, const char *path, bool initial) {
    // A setup cut off by the end of the previous eShop process must not block the next launch.
    if (g_scanning && g_setup_inst != g_es_instance) g_scanning = false;
    if (g_scanning || local_server_own_thread()) return;
    if (initial) {
        // The sync/async pair of one open counts once, but only within the same eShop instance:
        // a relaunch started within three seconds after the previous setup must still run it.
        if (g_setup_inst == g_es_instance && g_initial_at != 0 &&
            OSTicksToMilliseconds(OSGetTime() - g_initial_at) < 3000) return;
        // initial.oma means a new eShop process. If the Wii U Menu did not report a close since
        // the last setup (its hook did not run), everything from before belongs to a dead
        // process anyway.
        if (g_setup_inst == g_es_instance) local_server_on_applet_closed();
    } else {
        // Early hook (socket/network/file open): only act once the eShop has loaded its URL
        // string into the remembered spot again. This works even when the relaunch never opens
        // initial.oma through one of the hooked file functions.
        if (g_setup_inst == g_es_instance) return;
        if (g_spots <= 0 || !original_url_back()) return;
    }
    g_initial_at = OSGetTime();
    g_setup_inst = g_es_instance;
    g_scanning = true;
    launch_marker_mark("setup: start (%s, initial=%d, instance=%u, path=%s)", trigger, initial ? 1 : 0,
                       (unsigned) g_es_instance, path ? path : "-");
    diag_reset();
    diag("eShop opened (The Wii U eShop v1.0.0) via %s, instance %u", trigger, (unsigned) g_es_instance);
    diag("config read in menu: %s | server=%s | bgm=%s | SD music=%s | applet stream=%s",
         g_ini_inproc == 1 ? "yes" : "no", g_cfg.host, g_cfg.bgm, g_bgm_sdrel[0] ? g_bgm_sdrel : "-",
         g_bgm_applet[0] ? g_bgm_applet : "-");
    // NIM's eShop client (in IOSU) takes the shop hosts when the eShop starts: put Nintendo's
    // icon and shop hosts back (Inkay points them at dead Pretendo hosts), then repeat what
    // the Menu-start and first-socket calls found (the diag text was just reset).
    if (g_cfg.enabled) nus_system_early_host_fix("eShop open");
    nus_system_early_report();
    launch_marker_mark("setup: hosts checked; ready=%d enabled=%d", g_ready ? 1 : 0, g_cfg.enabled ? 1 : 0);
    if (g_ready && g_cfg.enabled) {
        g_hit_url_p    = 0;
        g_hit_url_n    = 0;
        g_hit_allow_p  = 0;
        g_hit_allow_n  = 0;
        g_write_fail   = 0;
        g_bgm_seen     = 0;
        g_bgm_redirect = 0;
        launch_marker_mark("setup: open proxy");
        int px = local_server_open_proxy(g_cfg.proxy);
        launch_marker_mark("setup: open proxy -> %d", px);
        if (px == 80) set_target("127.0.0.1");
        else if (px > 0) {
            char hp[24];
            snprintf(hp, sizeof(hp), "127.0.0.1:%d", px);
            set_target(hp);
        }
        diag("page: %s", g_url_new);
        g_quickUrls = 0;
        uint32_t quick = g_spots > 0 ? quick_rewrite() : 0;
        if (g_spots > 0) diag("fast rewrite: %u of %d (file: %s)", quick, g_spots, path ? path : trigger);
        launch_marker_mark("setup: rewrite quick=%u spots=%d", (unsigned) quick, g_spots);
        OSTime t0 = OSGetTime();
        if (g_cfg.logging) OSReport("[The Wii U eShop] %s, rewriting eShop URL -> %s\n", trigger, g_url_new);
        if (!quick) {
            launch_marker_mark("setup: full memory scan");
            rewrite_eshop_memory();
        }
        launch_marker_mark("setup: memory done hits=%u/%u allow=%u/%u fail=%u ms=%u", g_hit_url_p, g_hit_url_n,
                           g_hit_allow_p, g_hit_allow_n, g_write_fail, (unsigned) (OSTicksToMilliseconds(OSGetTime() - t0)));
        memcpy(g_url_written, g_url_new, URL_SIZE);
        memcpy(&g_allow_written, &g_allow_new, sizeof(g_allow_written));
        g_scan_ms = (uint32_t) OSTicksToMilliseconds(OSGetTime() - t0);
        if (g_cfg.logging)
            OSReport("[The Wii U eShop] url(pretendo)=%u url(nintendo)=%u allow(pretendo)=%u allow(nintendo)=%u fail=%u (%u ms)\n",
                     g_hit_url_p, g_hit_url_n, g_hit_allow_p, g_hit_allow_n, g_write_fail, g_scan_ms);
        launch_marker_mark("setup: local_server_start");
        local_server_start();
        launch_marker_mark("setup: local_server_start returned, server=%d", g_srv_state);
        if (g_hit_url_p + g_hit_url_n == 0 && g_quickUrls == 0) {
            diag("no eShop URL found yet; a later hook will try again");
            launch_marker_mark("setup: no eShop URL found yet; next hook will retry");
            g_setup_inst = 0; // the URL was not in memory yet: allow the next hook to retry
        }
    }
    g_runs     = g_runs + 1;
    launch_marker_mark("setup: done (runs=%u, server=%d)", g_runs, g_srv_state);
    g_scanning = false;
}

// Public to the account-compat eShop hook: gives the launch setup an early trigger in normal
// eShop startup (network time is read before the browser opens the page).
void eshop_launch_probe(const char *trigger) {
    launch_marker_mark("probe: %s", trigger ? trigger : "-");
    launch_setup(trigger, nullptr, false);
}

static void after_open(const char *path) {
    if (!path || local_server_own_thread()) return;
    if (strstr(path, "content/initial.oma")) launch_setup("initial.oma", path, true);
    else launch_setup("file open", path, false);
}

DECL_FUNCTION(FSStatus, FSOpenFile_eShop, FSClient *client, FSCmdBlock *block, const char *path, const char *mode,
              FSFileHandle *handle, FSErrorFlag errorMask) {
    if (launch_marker_own_thread()) return real_FSOpenFile_eShop(client, block, path, mode, handle, errorMask);
    char buf[256];
    launch_marker_open('S', path);
    trace_open(path, 'S');
    const char *p = bgm_redirect(client, path, buf, sizeof(buf));
    // Call through first: if Inkay is hooked "inside" us, its rewrite happens here.
    FSStatus res = real_FSOpenFile_eShop(client, block, p, mode, handle, errorMask);
    after_open(path);
    return res;
}

DECL_FUNCTION(FSStatus, FSOpenFileAsync_eShop, FSClient *client, FSCmdBlock *block, const char *path, const char *mode,
              FSFileHandle *handle, FSErrorFlag errorMask, FSAsyncData *asyncData) {
    if (launch_marker_own_thread())
        return real_FSOpenFileAsync_eShop(client, block, path, mode, handle, errorMask, asyncData);
    // The path is copied into the command block before this returns, so a stack buffer is fine.
    char buf[256];
    launch_marker_open('A', path);
    trace_open(path, 'A');
    FSStatus res = real_FSOpenFileAsync_eShop(client, block, bgm_redirect(client, path, buf, sizeof(buf)), mode, handle, errorMask, asyncData);
    // A relaunch can open its start files asynchronously; run the same launch setup as the
    // synchronous open, otherwise a second eShop start never rewrites the URL or starts the server.
    after_open(path);
    return res;
}

DECL_FUNCTION(FSStatus, FSOpenFileEx_eShop, FSClient *client, FSCmdBlock *block, const char *path, const char *mode,
              FSMode createMode, FSOpenFileFlags openFlag, uint32_t preallocSize, FSFileHandle *handle, FSErrorFlag errorMask) {
    if (launch_marker_own_thread())
        return real_FSOpenFileEx_eShop(client, block, path, mode, createMode, openFlag, preallocSize, handle, errorMask);
    char buf[256];
    launch_marker_open('X', path);
    trace_open(path, 'X');
    FSStatus res = real_FSOpenFileEx_eShop(client, block, bgm_redirect(client, path, buf, sizeof(buf)), mode, createMode, openFlag,
                                           preallocSize, handle, errorMask);
    after_open(path);
    return res;
}

DECL_FUNCTION(FSStatus, FSOpenFileExAsync_eShop, FSClient *client, FSCmdBlock *block, const char *path, const char *mode,
              FSMode createMode, FSOpenFileFlags openFlag, uint32_t preallocSize, FSFileHandle *handle, FSErrorFlag errorMask,
              FSAsyncData *asyncData) {
    if (launch_marker_own_thread())
        return real_FSOpenFileExAsync_eShop(client, block, path, mode, createMode, openFlag, preallocSize, handle, errorMask,
                                           asyncData);
    char buf[256];
    launch_marker_open('Y', path);
    trace_open(path, 'X');
    FSStatus res = real_FSOpenFileExAsync_eShop(client, block, bgm_redirect(client, path, buf, sizeof(buf)), mode, createMode,
                                                openFlag, preallocSize, handle, errorMask, asyncData);
    after_open(path);
    return res;
}

WUPS_MUST_REPLACE_FOR_PROCESS(FSOpenFile_eShop, WUPS_LOADER_LIBRARY_COREINIT, FSOpenFile, WUPS_FP_TARGET_PROCESS_ESHOP);
WUPS_MUST_REPLACE_FOR_PROCESS(FSOpenFileAsync_eShop, WUPS_LOADER_LIBRARY_COREINIT, FSOpenFileAsync, WUPS_FP_TARGET_PROCESS_ESHOP);
WUPS_MUST_REPLACE_FOR_PROCESS(FSOpenFileEx_eShop, WUPS_LOADER_LIBRARY_COREINIT, FSOpenFileEx, WUPS_FP_TARGET_PROCESS_ESHOP);
WUPS_MUST_REPLACE_FOR_PROCESS(FSOpenFileExAsync_eShop, WUPS_LOADER_LIBRARY_COREINIT, FSOpenFileExAsync, WUPS_FP_TARGET_PROCESS_ESHOP);

// Self-healing: when the eShop's browser connects to our local address and no server of this
// eShop instance is running (a start that was not detected, or a server that died), the server
// is started right there, before the connection goes through. The page URL always points at
// 127.0.0.1:<port>, so with this the page can never wait for a server that does not exist.
DECL_FUNCTION(int, connect_eShop, int s, const struct sockaddr *addr, socklen_t len) {
    if (addr && len >= (socklen_t) sizeof(struct sockaddr_in) &&
        !local_server_own_thread()) {
        const struct sockaddr_in *a = (const struct sockaddr_in *) addr;
        int port = ntohs(a->sin_port);
        if (a->sin_family == AF_INET && a->sin_addr.s_addr == htonl(INADDR_LOOPBACK)) launch_marker_connect(port);
        if (!g_scanning) launch_setup("connect", nullptr, false);
        if (a->sin_family == AF_INET && a->sin_addr.s_addr == htonl(INADDR_LOOPBACK) && local_server_port_known(port)) {
            // A relaunch can restore the saved local page URL before initial.oma is opened
            // (or open it asynchronously). Start the local server for any local store port,
            // even when this process has not run after_open() yet.
            if (g_scanning) {
                for (int i = 0; i < 80 && g_scanning; i++) OSSleepTicks(OSMillisecondsToTicks(25));
            }
            if (__atomic_fetch_add(&g_connLog, 1u, __ATOMIC_RELAXED) < 4u)
                diag("connect: 127.0.0.1:%d setup=%u instance=%u scanning=%d server=%d", port, (unsigned) g_setup_inst,
                     (unsigned) g_es_instance, g_scanning ? 1 : 0, local_server_alive() ? 1 : 0);
            if (!g_scanning && !local_server_alive()) local_server_heal(port);
        }
    }
    return real_connect_eShop(s, addr, len);
}

// The eShop shuts its sockets down when it closes: stop our server first, so no worker is left
// using a library that is going away.
DECL_FUNCTION(void, socket_lib_finish_eShop) {
    if (!local_server_own_thread()) launch_marker_mark("hook socket_lib_finish entered (eShop closing sockets)");
    local_server_closing();
    real_socket_lib_finish_eShop();
    if (!local_server_own_thread()) launch_marker_mark("hook socket_lib_finish returned");
}

DECL_FUNCTION(void, socket_lib_init_eShop) {
    if (!local_server_own_thread()) launch_marker_mark("hook socket_lib_init entered");
    real_socket_lib_init_eShop();
    if (!local_server_own_thread()) launch_marker_mark("hook socket_lib_init returned");
    if (!local_server_own_thread() && !g_scanning) {
        launch_setup("socket_lib_init", nullptr, false);
        local_server_reopened();
        // Once per eShop instance: the eShop process is the first place in which the plugin can
        // reach IOSU memory after the eShop start; repair the hosts before NIM uses them.
        if (g_cfg.enabled && g_sockfix_inst != g_es_instance) {
            g_sockfix_inst = g_es_instance;
            nus_system_early_host_fix("first sockets");
        }
    }
}

WUPS_MUST_REPLACE_FOR_PROCESS(connect_eShop, WUPS_LOADER_LIBRARY_NSYSNET, connect, WUPS_FP_TARGET_PROCESS_ESHOP);
WUPS_MUST_REPLACE_FOR_PROCESS(socket_lib_finish_eShop, WUPS_LOADER_LIBRARY_NSYSNET, socket_lib_finish, WUPS_FP_TARGET_PROCESS_ESHOP);
WUPS_MUST_REPLACE_FOR_PROCESS(socket_lib_init_eShop, WUPS_LOADER_LIBRARY_NSYSNET, socket_lib_init, WUPS_FP_TARGET_PROCESS_ESHOP);

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------
static void flush_eshop_results() {
    if (g_runs == g_logged_runs) return;
    g_logged_runs = g_runs;
    log_line("eShop opened: pretendo_urls=%u nintendo_urls=%u pretendo_allowlist=%u nintendo_allowlist=%u write_failures=%u (%u ms)",
             g_hit_url_p, g_hit_url_n, g_hit_allow_p, g_hit_allow_n, g_write_fail, g_scan_ms);
    log_line("  config read in menu: %s | local server=%d (port %d)", g_ini_inproc == 1 ? "yes" : "no", g_srv_state,
             local_server_port());
    log_line("  Music: bgm=%s season=%s, main stream opened %u times, redirected %u%s%s", g_cfg.bgm, season_now(),
             g_bgm_seen, g_bgm_redirect, g_bgm_redirect ? " -> " : "", g_bgm_redirect ? g_bgm_path : "");
    if (g_hit_url_p == 0 && g_hit_url_n == 0) {
        log_line("  -> eShop URL not found (Pretendo or Nintendo). Check that the applet opens initial.oma.");
    } else if (g_hit_allow_p == 0 && g_hit_allow_n == 0) {
        log_line("  -> URL changed but the allowlist was not: the applet may reject the domain");
    }
}

// ---------------------------------------------------------------------------
// Aroma config menu (L + Down + Select): changes are written to the ini when the menu closes.
// ---------------------------------------------------------------------------
static Config s_edit;
static bool s_editChanged = false, s_rebuild = false;
static ConfigItemMultipleValuesPair s_bgmPairs[5], s_langPairs[LANG_COUNT];
static char s_bgmOther[40];
static const char *const BGM_IDS[] = {"auto", "BGM_WOOD_MAIN", "BGM_WOOD_SETTING", "BGM_WOOD_BOOT_0"};
static const StrKey BGM_STR_KEYS[] = {STR_BGM_AUTO, STR_BGM_MAIN, STR_BGM_SETTING, STR_BGM_BOOT};

static void cb_enabled(ConfigItemBoolean *, bool v) { s_edit.enabled = v; s_editChanged = true; }
static void cb_logging(ConfigItemBoolean *, bool v) { s_edit.logging = v; s_editChanged = true; }
static void cb_account_compat(ConfigItemBoolean *, bool v) { s_edit.account_compat = v; s_editChanged = true; }
static void cb_rebuild(ConfigItemBoolean *, bool v) { s_rebuild = v; }

static void cb_bgm(ConfigItemMultipleValues *, uint32_t v) {
    snprintf(s_edit.bgm, sizeof(s_edit.bgm), "%s", v < 4 ? BGM_IDS[v] : s_bgmOther);
    s_editChanged = true;
}
static void cb_lang(ConfigItemMultipleValues *, uint32_t v) {
    snprintf(s_edit.lang, sizeof(s_edit.lang), "%s", lang_code((int) v));
    s_editChanged = true;
}

static WUPSConfigAPICallbackStatus cfg_open(WUPSConfigCategoryHandle root) {
    s_edit        = g_cfg;
    s_editChanged = false;
    s_rebuild     = false;
    bool ok = true;
    ok &= WUPSConfigItemBoolean_AddToCategory(root, "enabled", tr(STR_CFG_ENABLED), true, s_edit.enabled, cb_enabled) == WUPSCONFIG_API_RESULT_SUCCESS;
    ok &= WUPSConfigItemBoolean_AddToCategory(root, "logging", tr(STR_CFG_LOGGING), true, s_edit.logging, cb_logging) ==
          WUPSCONFIG_API_RESULT_SUCCESS;
    ok &= WUPSConfigItemBoolean_AddToCategory(root, "account_compat", tr(STR_CFG_ACCOUNT_COMPAT), true,
                                              s_edit.account_compat, cb_account_compat) == WUPSCONFIG_API_RESULT_SUCCESS;
    int nb = 4, bcur = 0;
    for (int i = 0; i < 4; i++) {
        s_bgmPairs[i] = {(uint32_t) i, tr(BGM_STR_KEYS[i])};
        if (strcmp(s_edit.bgm, BGM_IDS[i]) == 0) bcur = i;
    }
    if (strncmp(s_edit.bgm, "sd:", 3) == 0) {
        snprintf(s_bgmOther, sizeof(s_bgmOther), "%s", s_edit.bgm);
        s_bgmPairs[4] = {4, s_bgmOther};
        nb   = 5;
        bcur = 4;
    }
    ok &= WUPSConfigItemMultipleValues_AddToCategory(root, "bgm", tr(STR_CFG_BGM), 0, bcur, s_bgmPairs, nb, cb_bgm) ==
          WUPSCONFIG_API_RESULT_SUCCESS;
    int lcur = lang_index(s_edit.lang);
    if (lcur < 0) lcur = LANG_EN;
    for (int i = 0; i < LANG_COUNT; i++) {
        s_langPairs[i] = {(uint32_t) i, lang_name(i)};
    }
    ok &= WUPSConfigItemMultipleValues_AddToCategory(root, "lang", tr(STR_CFG_LANG), LANG_EN, lcur, s_langPairs, LANG_COUNT, cb_lang) ==
          WUPSCONFIG_API_RESULT_SUCCESS;
    ok &= WUPSConfigItemBoolean_AddToCategory(root, "rebuild", tr(STR_CFG_REBUILD), false, false, cb_rebuild) ==
          WUPSCONFIG_API_RESULT_SUCCESS;
    WUPSConfigItemStub_AddToCategory(root, tr(STR_CFG_FOOTER));
    return ok ? WUPSCONFIG_API_CALLBACK_RESULT_SUCCESS : WUPSCONFIG_API_CALLBACK_RESULT_ERROR;
}

static void cfg_close() {
    if (s_editChanged) {
        static char in[0x1000], a[0x1100], b[0x1100];
        FILE *f = fopen(CONFIG_PATH, "r");
        size_t n = 0;
        if (f) { n = fread(in, 1, sizeof(in) - 1, f); fclose(f); }
        in[n] = '\0';
        if (!n) snprintf(in, sizeof(in), "%s", DEFAULT_INI);
        int m = ini_set(in, "enabled", s_edit.enabled ? "1" : "0", a, sizeof(a));
        if (m > 0) m = ini_set(a, "account_compat", s_edit.account_compat ? "1" : "0", b, sizeof(b));
        if (m > 0) m = ini_set(b, "logging", s_edit.logging ? "1" : "0", a, sizeof(a));
        if (m > 0) m = ini_set(a, "bgm", s_edit.bgm, b, sizeof(b));
        if (m > 0) m = ini_set(b, "lang", s_edit.lang, a, sizeof(a));
        if (m > 0) m = ini_set(a, "lang_ver", LANG_MIGRATION_VER, b, sizeof(b));
        if (m > 0 && (f = fopen(CONFIG_PATH, "w")) != nullptr) {
            const bool loggingWasOn = g_cfg.logging;
            fwrite(b, 1, (size_t) m, f);
            fclose(f);
            g_cfg.logging = s_edit.logging; // apply before the change is logged
            if (loggingWasOn && !g_cfg.logging && g_cfg.iosu_syslog) nus_system_syslog_stop();
            log_line("Config changed from the Aroma menu");
        }
        load_config();
    }
    if (s_rebuild) {
        remove("fs:/vol/external01/wiiu/wiiu-eshop/cache/titles.json");
        remove("fs:/vol/external01/wiiu/wiiu-eshop/cache/sizes.txt");
        local_server_cache_titles();
    }
}

INITIALIZE_PLUGIN() {
    load_config();
    log_line("==== The Wii U eShop v1.0.0 (NUSspli backend, built-in store) loaded ====");
    NotificationModule_InitLibrary();
    WUPSConfigAPIOptionsV1 opts = {.name = "The Wii U eShop"};
    if (WUPSConfigAPI_Init(opts, cfg_open, cfg_close) != WUPSCONFIG_API_RESULT_SUCCESS) log_line("Config menu unavailable");
}

static bool is_wii_u_menu() { return (OSGetTitleID() & 0xFFFFFFFFFFFFF0FFull) == 0x0005001010040000ull; }

// Writes the diag and trace of the last eShop launch to the SD. Only from the Wii U Menu, once
// the eShop is gone: nothing can cut these writes in the middle any more. The HOME Menu trace
// ring lives in plugin RAM: return to the Wii U Menu in the same boot (no reboot) to flush it.
static uint32_t g_diagSaved = 0, g_traceSaved = 0;
static void save_eshop_files() {
    // No eShop session in this boot: the diag text holds only the menu-start lines. Keep the
    // diag file of the last session (run 14: the menu-start save overwrote its diag).
    if (!g_cfg.logging || g_runs == 0) return;
    mkdir("fs:/vol/external01/wiiu", 0777);
    mkdir(LOG_DIR_FS, 0777);
    int len = 0;
    uint32_t serial = 0;
    const char *t = diag_text(&len, &serial);
    if (serial != g_diagSaved && len > 0) {
        FILE *f = fopen("fs:/vol/external01/" WIIUESHOP_DIAG_SD_REL, "w");
        if (f) { fwrite(t, 1, (size_t) len, f); fclose(f); }
        g_diagSaved = serial;
    }
    if (g_traceSerial != g_traceSaved && g_traceLen > 0) {
        FILE *f = fopen(TRACE_PATH, "w");
        if (f) { fwrite(g_trace, 1, (size_t) g_traceLen, f); fclose(f); }
        g_traceSaved = g_traceSerial;
    }
}

// The eShop applet is already closed when this callback runs. Install the verified update that
// the store staged outside Aroma's plugin folder, keeping a rollback copy until rename succeeds.
static bool apply_staged_plugin_update() {
#if WIIUESHOP_NUS_BUILD
    // A staged upstream release would replace this NUS build with one that has no /nus/*
    // endpoints. The store no longer offers that update; this also catches a file staged by an
    // older build before the plugin was replaced.
    log_line("NUS build: ignoring a staged upstream plugin update");
    return false;
#else
    const char *staged = "fs:/vol/external01/wiiu/wiiu-eshop/update/wiiu-eshop.wps";
    const char *current = "fs:/vol/external01/wiiu/environments/aroma/plugins/wiiu-eshop.wps";
    const char *backup = "fs:/vol/external01/wiiu/wiiu-eshop/update/wiiu-eshop.previous.wps";
    struct stat st;
    if (stat(staged, &st) != 0 || st.st_size <= 0) return false;

    bool hadCurrent = stat(current, &st) == 0;
    remove(backup);
    if (hadCurrent && rename(current, backup) != 0) {
        log_line("Plugin update is staged but the current WPS could not be backed up");
        return false;
    }
    if (rename(staged, current) == 0) {
        remove(backup);
        log_line("Plugin update installed on SD; restart the console to load it");
        return true;
    }
    if (hadCurrent) rename(backup, current);
    log_line("Plugin update is staged but could not be installed; the old WPS was restored");
    return false;
#endif
}

ON_APPLICATION_START() {
    flush_eshop_results();
    log_line("App: %016llX", OSGetTitleID());
    if (is_wii_u_menu()) {
        migrate_legacy_sd(); // one-time move to wiiu/wiiu-eshop and the store/ page folder
        account_compat_flush_home_trace(); // HOME Menu events from the last suspend-menu attempt
        apply_staged_plugin_update(); // also finish a staged update left by a forced shutdown
        prepare_launch(); // ini + music for the next eShop launch
        // Inkay's plugin init has already rewritten the icon and shop hosts in IOSU memory: put
        // Nintendo's hosts back before the Menu's own NIM work and before the eShop starts.
        if (g_cfg.enabled) nus_system_early_host_fix("menu start");
        // Diagnostic (ini iosu_syslog=1): let the MCP send the IOSU syslog to a PC on the local
        // network (the PC sends the UDP beacon; see nus_system_syslog_start()).
        if (g_cfg.logging && g_cfg.enabled && g_cfg.iosu_syslog) log_line("IOSU syslog over TCP: start %d", nus_system_syslog_start());
        save_eshop_files();
        int n = local_server_cache_mii();
        log_line("Mii copied for the eShop: %d (slot %d) | titles cached previously: %d", n, local_server_account_slot(), g_cache_result);
        local_server_cache_titles();
        news_watch_start();
        assets_start(); // original eShop images: load, or get them the first time
        store_pack_start(); // original store files: download once from the repository store pack
    } else {
        load_config(); // pick up ini edits made over FTP
    }
}

// The Wii U Menu gives the screen to an applet (the eShop, HOME Menu...). The account is copied
// again here: the user selected in the Menu can change without the Menu restarting, and the
// eShop process cannot call nn::act itself. The menu's background work pauses until it gets the
// screen back.
ON_RELEASE_FOREGROUND() {
    if (!is_wii_u_menu()) return;
    launch_marker_release(g_es_instance);
    int n = local_server_cache_mii();
    log_line("Foreground released: account slot %d, Mii %d bytes (instance %u)", local_server_account_slot(), n,
             (unsigned) g_es_instance);
    news_watch_pause(true);
    assets_pause(true);
    store_pack_pause(true);
}

// The Wii U Menu has the screen again: the applet closed, and its process with it. Every thread
// and socket it had is gone, so the next eShop launch starts from a clean state.
ON_ACQUIRED_FOREGROUND() {
    if (!is_wii_u_menu()) return;
    uint32_t before = g_es_instance;
    g_scanning = false; // no eShop process exists now; clear any setup flag it left behind
    local_server_on_applet_closed();
    launch_marker_menu_closed(before);
    flush_eshop_results();
    save_eshop_files();
    account_compat_flush_home_trace(); // HOME Menu events when returning from an applet
    apply_staged_plugin_update();
    prepare_launch();
    log_line("Wii U Menu regained focus: applet closed (instance %u -> %u)", (unsigned) before, (unsigned) g_es_instance);
    news_watch_pause(false);
    assets_pause(false);
    store_pack_pause(false);
}

ON_APPLICATION_REQUESTS_EXIT() {
    news_watch_stop();
    assets_stop();
    store_pack_stop();
    local_server_stop("salida pedida");
}

ON_APPLICATION_ENDS() {
    news_watch_stop();
    assets_stop();
    store_pack_stop();
    local_server_stop("app terminada");
}

DEINITIALIZE_PLUGIN() {
    flush_eshop_results();
    NotificationModule_DeInitLibrary();
    log_line("The Wii U eShop unloaded");
}
