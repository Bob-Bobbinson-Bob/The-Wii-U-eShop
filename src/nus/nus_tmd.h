#pragma once
/**
 * title.tmd parsing and validation.
 *
 * This is NUSspli's verifyTmd() (src/file.c) with the diagnostics funnelled through the
 * backend instead of the screen, plus the size helpers from src/downloader.c.
 */
#include "nus_types.h"

// Smallest title.tmd: header + content table for 1 content.
#define NUS_TMD_MIN_SIZE ((uint32_t) sizeof(NusTmdHeader) + (uint32_t) sizeof(NusTmdContent))

// Parses and validates a title.tmd image (the file as served by the CDN, which may carry the
// 0x700 byte certificate chain after the content table).
// @param why  null or a short reason when the image is rejected.
bool nus_tmd_parse(const uint8_t *data, uint32_t size, NusTitleMeta *out, const char **why);

// NUSspli getH3size(): one 0x14 byte hash per 0x1000000D bytes of content.
uint64_t nus_h3_size(uint64_t content_size);

// Fills @p content with content @p index of the parsed TMD.
const NusTmdContent *nus_tmd_content(const uint8_t *tmd, uint16_t index);

// "0005000010101c00" (16 hex digits) -> title id. False when malformed.
bool nus_parse_tid(const char *text, uint64_t *tid);
void nus_format_tid(uint64_t tid, char out[17]);
