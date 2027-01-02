#ifndef _ARCH_ARM_32_AEABI_H_
#define _ARCH_ARM_32_AEABI_H_

/* What ARM's compilers call for a 64-bit division (the Run-time ABI for the Arm
 * Architecture, "Integer (32/32 -> 32) division functions" and the two after it): one
 * function for the quotient and the remainder, which come back in r0 and r1 and in r2 and
 * r3. No C type of two numbers is returned so, but a vector of four words is (the Procedure
 * Call Standard, "Result Return"). compiler_support_32.c includes this file behind the
 * division it uses. */
typedef uint32_t four_registers __attribute__((vector_size(16)));

four_registers __aeabi_uldivmod(uint64_t dividend, uint64_t divisor) {
    uint64_t rest, quotient = __udivmoddi4(dividend, divisor, &rest);
    return (four_registers){(uint32_t)quotient, (uint32_t)(quotient >> 32),
                            (uint32_t)rest, (uint32_t)(rest >> 32)};
}

#endif /* !_ARCH_ARM_32_AEABI_H_ */
