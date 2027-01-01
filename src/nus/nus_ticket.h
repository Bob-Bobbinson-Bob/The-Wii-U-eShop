#pragma once
/**
 * title.tik / title.cert generation.
 *
 * NUSspli src/ticket.c, generateTik() and generateCert(), with the on-screen parts removed:
 * the functions write the same bytes at the same offsets, they just take an SD session and a
 * path instead of NUSspli's ioQueue and menus.
 *
 * A fake ticket is only generated when the CDN has no cetk for the title (NUSspli:
 * downloadFile() returns 2 for a 404 on title.tik). Titles whose cetk exists use it as-is.
 */
#include "nus_types.h"

#include <cstdint>

struct SdSession;

/**
 * Builds a fake (unsigned, licence-type 0) ticket for @p tid in memory, the same bytes
 * nus_ticket_generate_tik() writes. The ticket ID is fixed for a title, so the bucket file name
 * is stable and a second call does not add a duplicate ticket.
 * @param out       buffer of at least 0x350 bytes
 * @param out_size  set to 0x2B8, or 0x350 for a DLC ticket
 * @param tiv       the ticket ID (0x1D0), or null
 * @param why       reason on failure: "otp", "key".
 */
bool nus_ticket_build(uint64_t tid, uint16_t version, uint8_t key_kind, const uint8_t *raw_key,
                      uint8_t *out, uint32_t cap, uint32_t *out_size, uint64_t *tiv, const char **why);

/**
 * Writes a fake (unsigned, licence-type 0) ticket for @p tid into @p rel.
 * @param key_kind  NusTitleKey password of the title (store supplied)
 * @param raw_key   a plain 16 byte title key to use instead of deriving one, or null
 * @param why       reason on failure: "otp" (common key), "key", "open", "write".
 */
bool nus_ticket_generate_tik(SdSession &sd, const char *rel, uint64_t tid, uint16_t version, uint8_t key_kind,
                            const uint8_t *raw_key, const char **why);

/**
 * Writes title.cert for @p tid into @p rel.
 * @param tmd         the full title.tmd image (certificate chain travels behind the content table)
 * @param ticket      the ticket/cetk bytes that were saved as title.tik, or null
 * @param ticket_size length of @p ticket
 * @param default_xs  the 0x300 byte XS certificate taken from another cetk, or null
 *
 * With @p ticket_size == 0 the chain is built with random certificates exactly like
 * NUSspli generateCert(tmd, NULL, 0, path).
 */
bool nus_ticket_generate_cert(SdSession &sd, const char *rel, const uint8_t *tmd, uint32_t tmd_size,
                              uint16_t num_contents, const uint8_t *ticket, uint32_t ticket_size,
                              const uint8_t *default_xs, const char **why);

// NUSspli hasMagicHeader(): true if a ticket carries the NUSspli metadata header.
bool nus_ticket_has_magic(const uint8_t *ticket, uint32_t size);
