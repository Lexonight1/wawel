#ifndef _ARCH_MIPS_COMMON_COUNTER_ARCH_H_
#define _ARCH_MIPS_COMMON_COUNTER_ARCH_H_

/* MIPS's half of machine_counter.h: a counter of 32 bits, made 64 wide (counter.c). */
uint64_t mips_counter(void);

static inline uint64_t machine_counter(void) {
    return mips_counter();
}

#endif /* !_ARCH_MIPS_COMMON_COUNTER_ARCH_H_ */
