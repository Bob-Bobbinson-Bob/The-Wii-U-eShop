#pragma once
// Minimal mbedTLS SHA-1 declaration used by the NUS backend (host check only).
#include <cstddef>

int mbedtls_sha1_ret(const unsigned char *input, size_t ilen, unsigned char output[20]);
