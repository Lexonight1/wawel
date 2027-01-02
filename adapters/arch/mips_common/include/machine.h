#ifndef _ARCH_MIPS_COMMON_MACHINE_H_
#define _ARCH_MIPS_COMMON_MACHINE_H_

/* What every CPU sets for itself before it runs anything: an empty translation buffer
 * whose entries can forbid reading and executing, no register open to tasks but the cycle
 * counter, and its timer started. */
void mips_cpu_setup(void);

#endif /* !_ARCH_MIPS_COMMON_MACHINE_H_ */
