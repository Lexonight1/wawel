#include "boot_arguments.h"
#include "entropy.h"

/* The machine's random bits are the seed its firmware left it. They are handed out eight
 * bytes at a time and each byte only once: it is cleared as it is taken, and when the
 * seed is used up there is no hardware randomness left to give. */
bool arch_entropy_hardware(uint64_t *out) {
    static uint32_t taken;
    uint32_t len = 0;
    uint8_t *seed = machine_random_seed(&len);
    if (!seed || len < sizeof(*out) || taken > len - sizeof(*out)) return false;

    uint64_t value = 0;
    for (unsigned i = 0; i < sizeof(*out); i++) {
        value = value << 8 | seed[taken + i];
        seed[taken + i] = 0;
    }
    taken += sizeof(*out);
    *out = value;
    return true;
}
