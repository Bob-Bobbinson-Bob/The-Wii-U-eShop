/*
 * Derived from NUSspli (https://github.com/V10lator/NUSspli), GPLv3.
 * Copyright (c) 2019-2020 Pokes303, 2020-2024 V10lator.
 * This file is part of The Wii U eShop, distributed under the GNU GPLv3.
 */
#include "nus_crypto.h"

#include <coreinit/memory.h>
#include <coreinit/time.h>
#include <mocha/mocha.h>

#include <mbedtls/aes.h>
#include <mbedtls/md.h>
#include <mbedtls/md5.h>
#include <mbedtls/pkcs5.h>

#include <cstring>

// ---------------------------------------------------------------------------
// RNG (NUSspli src/crypto.c: xorshift32 seeded from the timers)
// ---------------------------------------------------------------------------
static volatile uint32_t s_entropy = 0;
// A plain compare-and-swap lock instead of NUSspli's spinlock: no header of its own and a
// thread killed with the eShop cannot leave it held for more than one instruction.
static volatile int s_rng_lock = 0;

static inline void rng_lock() {
    while (__sync_val_compare_and_swap(&s_rng_lock, 0, 1) != 0) {}
}
static inline void rng_unlock() { __sync_lock_release(&s_rng_lock); }

static void reseed() {
    s_entropy ^= OSGetSystemTick();
    s_entropy ^= OSGetTick();
    if (s_entropy == 0) s_entropy = 0x9E3779B9; // xorshift never leaves 0
}

// George Marsaglia, "Xorshift RNGs" (the generator NUSspli uses).
static inline void rng_run() {
    if (s_entropy) {
        s_entropy ^= s_entropy << 13;
        s_entropy ^= s_entropy >> 17;
        s_entropy ^= s_entropy << 5;
    } else {
        reseed();
    }
}

static volatile int s_key_lock = 0;
static inline void key_lock() {
    while (__sync_val_compare_and_swap(&s_key_lock, 0, 1) != 0) {}
}
static inline void key_unlock() { __sync_lock_release(&s_key_lock); }

void nus_crypto_init() {
    __sync_lock_release(&s_rng_lock);
    __sync_lock_release(&s_key_lock);
    reseed();
}

int nus_rng(void *ctx, unsigned char *out, size_t len) {
    (void) ctx;
    if (!out || len == 0) return 0;
    if (s_entropy == 0) reseed();
    rng_lock();
    for (size_t i = 0; i < len; i++) {
        rng_run();
        out[i] = (unsigned char) (s_entropy >> 24);
    }
    rng_unlock();
    return 0;
}

// The devkitPro wiiu portlibs build of mbedTLS on this toolchain is patched to call the
// application's NUSrng() from mbedtls_hardware_poll (NUSspli's entropy hook). Export the
// port under that name as well, so linking against the patched libmbedcrypto works while
// the rest of this backend keeps using the prefixed nus_rng().
extern "C" int NUSrng(void *data, unsigned char *out, size_t len) { return nus_rng(data, out, len); }

void nus_add_entropy(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *) data;
    if (!p || len == 0) return;
    rng_lock();
    for (size_t i = 0; i < len; i++) {
        rng_run();
        s_entropy ^= p[i];
    }
    rng_unlock();
}

bool nus_aes_cbc_encrypt(void *data, int len, const unsigned char key[16], unsigned char iv[16], void *out) {
    mbedtls_aes_context ctx;
    mbedtls_aes_init(&ctx);
    mbedtls_aes_setkey_enc(&ctx, key, 128);
    bool ok = mbedtls_aes_crypt_cbc(&ctx, MBEDTLS_AES_ENCRYPT, (size_t) len, iv, (const unsigned char *) data,
                                    (unsigned char *) out) == 0;
    mbedtls_aes_free(&ctx);
    return ok;
}

// ---------------------------------------------------------------------------
// OTP common key (NUSspli src/otp.c, from dimok789)
// ---------------------------------------------------------------------------
static uint8_t s_common_key[16] = {0};

bool nus_common_key(uint8_t out[16]) {
    if (s_common_key[0] == 0x00 && s_common_key[15] == 0x00) {
        // /nus/version and the download job can ask for the key at the same time: only one
        // thread may initialise Mocha and publish the key.
        key_lock();
        if (s_common_key[0] == 0x00 && s_common_key[15] == 0x00) {
            uint8_t key[16] = {0};
            WiiUConsoleOTP otp;
            memset(&otp, 0, sizeof(otp));
            MochaUtilsStatus s = Mocha_InitLibrary();
            if (s == MOCHA_RESULT_SUCCESS) {
                OSTime t = OSGetSystemTime();
                if (Mocha_ReadOTP(&otp) == MOCHA_RESULT_SUCCESS) {
                    memcpy(key, otp.wiiUBank.wiiUCommonKey, 16);
                    t = OSGetSystemTime() - t;
                    nus_add_entropy(&t, sizeof(OSTime));
                }
                Mocha_DeInitLibrary();
            }
            bool any = false;
            for (int i = 0; i < 16; i++) any |= key[i] != 0;
            if (any) memcpy(s_common_key, key, 16); // publish only a complete key
        }
        key_unlock();
        bool any = false;
        for (int i = 0; i < 16; i++) any |= s_common_key[i] != 0;
        if (!any) return false;
    }
    if (out) memcpy(out, s_common_key, 16);
    return true;
}

// ---------------------------------------------------------------------------
// Title key (NUSspli src/keygen.c)
// ---------------------------------------------------------------------------
static const uint8_t KEYGEN_SECRET[10] = {0xfd, 0x04, 0x01, 0x05, 0x06, 0x0b, 0x11, 0x1c, 0x2d, 0x49};

// The keygen reads the title id as the NUS stores it: big-endian. The console's memory order
// happens to match, but the host build (tools) is little-endian, so write the bytes explicitly.
static void tid_bytes(uint64_t tid, uint8_t out[8]) {
    for (int i = 0; i < 8; i++) out[i] = (uint8_t) (tid >> (56 - 8 * i));
}

static const char *key_password(uint8_t kind) {
    switch (kind) {
        case NUS_KEY_mypass:
        case NUS_KEY_MAGIC:
            return "mypass";
        case NUS_KEY_nintendo:
            return "nintendo";
        case NUS_KEY_test:
            return "test";
        case NUS_KEY_1234567890:
            return "1234567890";
        case NUS_KEY_Lucy131211:
            return "Lucy131211";
        case NUS_KEY_fbf10:
            return "fbf10";
        case NUS_KEY_5678:
            return "5678";
        case NUS_KEY_1234:
            return "1234";
        case NUS_KEY_none:
            return "";
        default: // NUS_KEY_UNKNOWN: NUSspli has no usable key for this title
            return nullptr;
    }
}

bool nus_wrap_title_key(uint64_t tid, const uint8_t raw[16], uint8_t out[16]) {
    uint8_t common[16];
    if (!nus_common_key(common)) return false;
    uint8_t tid_be[8];
    tid_bytes(tid, tid_be);
    uint8_t iv_src[16];
    memcpy(iv_src, tid_be, 8);
    memset(iv_src + 8, 0, 8);
    unsigned char iv[16];
    memcpy(iv, iv_src, 16);
    uint8_t plain[16];
    memcpy(plain, raw, 16);
    return nus_aes_cbc_encrypt(plain, 16, (const unsigned char *) common, iv, out);
}

bool nus_title_key(uint64_t tid, uint8_t kind, uint8_t out[16]) {
    const char *pw = key_password(kind);
    if (!pw || !out) return false;

    // The salt is an MD5 of the keygen secret plus part of the title id.
    uint8_t tid_be[8];
    tid_bytes(tid, tid_be);
    const uint8_t *ti = tid_be;
    size_t i, j;
    switch (nus_tid_high(tid)) {
        case NUS_TID_HIGH_VWII_IOS:
            ti += 2;
            i = 8 - 3;
            j = 8 - 3 + 10;
            break;
        default:
            i = 8 - 1;
            j = 8 - 1 + 10;
    }

    uint8_t salt[17];
    OSBlockMove(salt, KEYGEN_SECRET, 10, false);
    OSBlockMove(salt + 10, ++ti, i, false);
    mbedtls_md5(salt, j, salt);

    // The key is the password salted with that hash (PBKDF2-HMAC-SHA1, 20 iterations).
    uint8_t key[16];
    mbedtls_md_context_t ctx;
    mbedtls_md_init(&ctx);
    int r = mbedtls_md_setup(&ctx, mbedtls_md_info_from_type(MBEDTLS_MD_SHA1), 1);
    if (r == 0)
        r = mbedtls_pkcs5_pbkdf2_hmac(&ctx, (const unsigned char *) pw, strlen(pw), salt, 16, 20, 16, key);
    mbedtls_md_free(&ctx);
    if (r != 0) return false;

    // Finally it is AES-CBC encrypted with the console's common key, IV = title id + zeroes.
    return nus_wrap_title_key(tid, key, out);
}
