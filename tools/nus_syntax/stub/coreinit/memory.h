#pragma once
#include <cstddef>
#include <cstdint>

void OSBlockMove(void *dst, const void *src, size_t len, bool flush);
void OSBlockSet(void *dst, int value, size_t len);
