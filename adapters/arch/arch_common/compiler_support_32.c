#include <stdint.h>

/* The functions GCC and clang call for 64-bit arithmetic on a CPU with registers of 32
 * bits: division, shifts by a number that is not a constant, one comparison, and the
 * count of low zero bits where the CPU has no instruction for it. Which of them a build
 * calls depends on the CPU. compiler_support.c has what every architecture that needs
 * any needs; a 32-bit one names this file's object beside it. The names and arguments
 * are libgcc's.
 *
 * Nothing in here may be written with the operation it stands for, or it calls itself
 * without end: a 64-bit value is divided, compared and shifted by its halves, and the
 * only shifts of a whole one are by 1 and by 32, which every compiler makes in place. */

static uint64_t from_halves(uint32_t high, uint32_t low) {
    return (uint64_t)high << 32 | low;
}

uint64_t __ashldi3(uint64_t value, int count) {
    uint32_t low = (uint32_t)value, high = (uint32_t)(value >> 32);
    if (count == 0) return value;
    if (count >= 32) return from_halves(low << (count - 32), 0);
    return from_halves(high << count | low >> (32 - count), low << count);
}

uint64_t __lshrdi3(uint64_t value, int count) {
    uint32_t low = (uint32_t)value, high = (uint32_t)(value >> 32);
    if (count == 0) return value;
    if (count >= 32) return from_halves(0, high >> (count - 32));
    return from_halves(high >> count, low >> count | high << (32 - count));
}

/* The sign comes in from the left: the two compilers shift a negative number so. */
int64_t __ashrdi3(int64_t value, int count) {
    uint32_t low = (uint32_t)value;
    int32_t high = (int32_t)(value >> 32);
    if (count == 0) return value;
    if (count >= 32) return (int64_t)from_halves((uint32_t)(high >> 31), (uint32_t)(high >> (count - 32)));
    return (int64_t)from_halves((uint32_t)(high >> count), low >> count | (uint32_t)high << (32 - count));
}

/* 0, 1 or 2: a is less than b, the same, or more. */
int __ucmpdi2(uint64_t a, uint64_t b) {
    uint32_t a_high = (uint32_t)(a >> 32), b_high = (uint32_t)(b >> 32);
    uint32_t a_low = (uint32_t)a, b_low = (uint32_t)b;
    if (a_high != b_high) return a_high < b_high ? 0 : 2;
    return a_low == b_low ? 1 : a_low < b_low ? 0 : 2;
}

/* The number of zero bits below the lowest set bit of a value that is not zero. */
int __ctzsi2(uint32_t value) {
    int count = 0;
    while (!(value & 1)) {
        value >>= 1;
        count++;
    }
    return count;
}

/* The quotient, and the remainder in *rest if the caller wants it. Two numbers that fit
 * a register are divided by the CPU; otherwise a bit at a time, as on paper. */
uint64_t __udivmoddi4(uint64_t dividend, uint64_t divisor, uint64_t *rest) {
    uint32_t high = (uint32_t)(dividend >> 32), low = (uint32_t)dividend;
    if (!divisor) __builtin_trap();
    if (!high && !(uint32_t)(divisor >> 32)) {
        if (rest) *rest = low % (uint32_t)divisor;
        return low / (uint32_t)divisor;
    }
    uint64_t left = 0; /* never more than half the dividend before a shift: no bit is lost */
    for (int i = 0; i < 64; i++) {
        left = left << 1 | high >> 31;
        high = high << 1 | low >> 31;
        low <<= 1;
        if (left >= divisor) {
            left -= divisor;
            low |= 1; /* the quotient comes in where the dividend went out */
        }
    }
    if (rest) *rest = left;
    return from_halves(high, low);
}

uint64_t __udivdi3(uint64_t dividend, uint64_t divisor) {
    return __udivmoddi4(dividend, divisor, 0);
}

uint64_t __umoddi3(uint64_t dividend, uint64_t divisor) {
    uint64_t rest;
    __udivmoddi4(dividend, divisor, &rest);
    return rest;
}

/* ARM's compilers call the division by a name and with results of their own. */
#ifdef __ARM_EABI__
#include "aeabi.h"
#endif
