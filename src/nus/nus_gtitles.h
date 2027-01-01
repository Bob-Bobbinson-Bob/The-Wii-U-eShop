#pragma once
/**
 * Title-key database: which keygen password each Wii U title uses (NUSspli generateKey()).
 *
 * NUSspli generates this table at build time (build.py downloads src/gtitles.c from the NUSspli
 * title database) and looks up te->key to pick the password for generateKey(). The same table is
 * compiled in here so a store entry does not have to name a key at all: this is what makes
 * "no key needed" work in NUSspli.
 *
 * Table generated from NUSspli src/gtitles.c (header: "auto generated at 03. May 2022",
 * Xpl0itU/NUSspli master, GPLv3). Titles NUSspli marks as having no usable key (99) are kept
 * so they fail with an explicit "key" error instead of deriving a wrong key.
 */
#include <cstddef>
#include <cstdint>

#include "nus_types.h"

// NusTitleKey for @p title_id, NUS_KEY_mypass (the keygen default) when the table has no entry
// for it, or NUS_KEY_UNKNOWN when NUSspli knows the title has no derivable key.
uint8_t nus_title_key_kind(uint64_t title_id);

// Table accessors for the tests (tools/nus_probe/keys_check.cpp).
size_t nus_gtitles_count();
uint64_t nus_gtitles_tid(size_t i);
uint8_t nus_gtitles_key(size_t i);
