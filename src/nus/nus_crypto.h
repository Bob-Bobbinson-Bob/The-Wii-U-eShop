#pragma once
/**
 * Cryptography of the NUS backend.
 *
 * NUSspli src/crypto.c (RNG + AES-CBC), src/otp.c (console common key via libmocha) and
 * src/keygen.c (title key derivation), adapted to this project: the spin lock uses the
 * console's own primitives and the mbedtls calls are the same ones NUSspli makes.
 */
#include "nus_types.h"

#include <cstddef>
#include <cstdint>

// NUSspli initCrypto()/deinitCrypto(): seeds the RNG from the system timers.
void nus_crypto_init();

// NUSspli addEntropy(): mixes data into the RNG state.
void nus_add_entropy(const void *data, size_t len);

// NUSspli NUSrng(): fills out. Returns 0 like NUSspli, so it can be used as an mbedtls RNG.
int nus_rng(void *ctx, unsigned char *out, size_t len);

// NUSspli encryptAES(): AES-128-CBC. @p iv is updated by the cipher.
bool nus_aes_cbc_encrypt(void *data, int len, const unsigned char key[16], unsigned char iv[16], void *out);

/**
 * The console's common key, read from the OTP through libmocha (NUSspli getCommonKey()).
 * Returns false when the OTP is not reachable - on a console without Aroma/Mocha this is
 * the reason a fake ticket cannot be signed, and the job reports it as "otp".
 */
bool nus_common_key(uint8_t out[16]);

// NUSspli generateKey(): derives and encrypts the title key for a title.
// @param key_kind  the NusTitleKey password the store supplied for this title.
bool nus_title_key(uint64_t tid, uint8_t key_kind, uint8_t out[16]);

// Wraps a plain 16 byte title key the way the ticket stores it: AES-128-CBC with the console
// common key, IV = title id padded with zeroes (the last step of NUSspli generateKey()).
bool nus_wrap_title_key(uint64_t tid, const uint8_t raw[16], uint8_t out[16]);
