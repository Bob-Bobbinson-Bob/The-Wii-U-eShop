// Checks the compiled title-key table (src/nus/nus_gtitles.cpp) against NUSspli's generated
// database: prints "tid key" for every entry so the table can be diffed against the source.
//
// Build/run: tools/nus_probe/keys_check.sh
#include <cstdio>

#include "../src/nus/nus_gtitles.h"
#include "../src/nus/nus_types.h"

int main() {
    size_t n = nus_gtitles_count();
    for (size_t i = 0; i < n; i++) {
        if (i && nus_gtitles_tid(i) <= nus_gtitles_tid(i - 1)) {
            printf("NOT SORTED at %zu\n", i);
            return 1;
        }
        printf("%016llx %u\n", (unsigned long long) nus_gtitles_tid(i), (unsigned) nus_gtitles_key(i));
    }
    // Every entry must be reproducible by the lookup.
    for (size_t i = 0; i < n; i++) {
        uint8_t k = nus_title_key_kind(nus_gtitles_tid(i));
        // 99 means "no usable key" in NUSspli's generated table; the lookup normalises it to
        // NUS_KEY_UNKNOWN so the backend refuses early instead of deriving a wrong key.
        uint8_t want = nus_gtitles_key(i) == 99 ? NUS_KEY_UNKNOWN : nus_gtitles_key(i);
        if (k != want) {
            printf("LOOKUP MISMATCH %016llx: table %u, lookup %u\n", (unsigned long long) nus_gtitles_tid(i),
                   (unsigned) nus_gtitles_key(i), (unsigned) k);
            return 1;
        }
    }
    // A title that is not in the table falls back to the keygen default.
    if (nus_title_key_kind(0x0005000010101c00ull) != NUS_KEY_mypass) {
        printf("DEFAULT MISMATCH\n");
        return 1;
    }
    fprintf(stderr, "%zu entries, sorted, lookup consistent, default = mypass\n", n);
    return 0;
}
