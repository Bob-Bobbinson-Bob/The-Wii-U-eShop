#pragma once
// Minimal NNResult of wut's nn/result.h (host check only).
#include <cstdint>

struct NNResult {
    int32_t value;
};

static inline int NNResult_IsFailure(NNResult result) { return result.value < 0; }
