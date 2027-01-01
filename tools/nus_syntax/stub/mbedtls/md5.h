#pragma once
#include <cstddef>

int mbedtls_md5(const unsigned char *input, size_t ilen, unsigned char output[16]);
