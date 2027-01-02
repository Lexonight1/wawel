/* Calls the kernel with everything of a MIPS CPU's state that a program may change set
 * against it (tests/segment_qemu.py on that machine): a stack pointer that points nowhere,
 * and nonsense in the registers the convention gives to addresses ($28, $30, $31) and to the
 * kernel itself ($26, $27). In those two, which the kernel uses on its way in and does not
 * save, the program then looks for anything of the kernel's. */
#include "exo_user.h"

#define ROUNDS 2000U

/* Every value but the program's own that was found in $26 or $27. */
static uintptr_t left_behind;

#define AGAINST "li $26, -1\n li $27, -1\n li $28, -1\n li $30, -1\n li $31, -1\n"

static uint64_t hostile_call(uint64_t number, const char *text) {
    register uint64_t result __asm__("$2") = number;
    register uintptr_t first __asm__("$4") = (uintptr_t)text;
    uintptr_t kept;
    __asm__ volatile (".set push\n .set noat\n .set noreorder\n"
                      "move $16, $29\n move $17, $30\n" AGAINST
                      "li $29, 3\n syscall\n move $29, $16\n move $30, $17\n or %1, $26, $27\n .set pop"
                      : "+r"(result), "=r"(kept) : "r"(first)
                      : "$3", "$5", "$6", "$7", "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15",
                        "$16", "$17", "$1", "$24", "$25", "$26", "$27", "$28", "$31", "memory");
    left_behind |= kept;
    return result;
}

/* Ticks arrive in here, and find the same. Each clears $26 and $27: a round in which one
 * came ends with another value in them than it began with, and that must be zero. */
static uint32_t spin(void) {
    uintptr_t kept;
    __asm__ volatile (".set push\n .set noat\n .set noreorder\n"
                      "move $16, $29\n move $17, $30\n li $18, 0x20000\n" AGAINST "li $29, 3\n"
                      "1: addiu $18, $18, -1\n bnez $18, 1b\n nop\n"
                      "move $29, $16\n move $30, $17\n move %0, $26\n .set pop"
                      : "=r"(kept) : : "$1", "$16", "$17", "$18", "$26", "$27", "$28", "$31", "memory");
    if (kept != 0 && kept != (uintptr_t)-1) left_behind |= kept;
    return kept == 0;
}

static __attribute__((noreturn)) void fail(const char *line) {
    sys_print(line);
    sys_exit(1);
}

__attribute__((section(".text.entry"), noreturn, no_stack_protector))
void _start(void) {
    uint64_t me = sys_getpid();
    for (uint32_t round = 0; round < ROUNDS; round++)
        if (hostile_call(SYS_GETPID, "") != me) fail("[STATE TEST] FAIL: a call was not answered as this task's\n");
    hostile_call(SYS_PRINT, "[STATE TEST] printed with the CPU's state set against the kernel\n");

    uint32_t interrupted = 0;
    uint64_t deadline = exo_deadline_ms(60);
    while (!exo_deadline_passed(deadline)) interrupted += spin();
    if (!interrupted) fail("[STATE TEST] FAIL: no interrupt came while the state was set\n");
    if (left_behind) fail("[STATE TEST] FAIL: the kernel left something of its own in $26 or $27\n");
    sys_print("[STATE TEST] PASS\n");
    sys_exit(0);
}
