/* Calls the kernel with everything of the CPU's state that a program may change set against
 * it (tests/segment_qemu.py on an ARM machine): a stack pointer that points nowhere; on a
 * 32-bit CPU Thumb instructions and big-endian data; and a register of user mode's that no
 * task may find another's value in. */
#include "exo_user.h"

#define ROUNDS 2000U
#define MARK 0x5EC2E7U

#ifdef __aarch64__
static void leave_mark(void) { __asm__ volatile ("msr TPIDR_EL0, %0" : : "r"((uint64_t)MARK)); }
static uint64_t read_mark(void) {
    uint64_t mark;
    __asm__ volatile ("mrs %0, TPIDR_EL0" : "=r"(mark));
    return mark;
}

/* The ways to make a call: `way` is not used, there being one. */
#define WAYS 1U
static uint64_t hostile_call(uint64_t number, const char *text, uint32_t way) {
    (void)way;
    register uint64_t x0 __asm__("x0") = (uintptr_t)text;
    register uint64_t x8 __asm__("x8") = number;
    __asm__ volatile ("mov x19, sp\n mov x20, #3\n mov sp, x20\n svc #0\n mov sp, x19"
                      : "+r"(x0) : "r"(x8) : "x1", "x2", "x3", "x19", "x20", "memory", "cc");
    return x0;
}

static void spin(void) {
    for (uint32_t i = 0; i < 100000; i++) __asm__ volatile ("" : : : "memory");
}
static bool thumb_uses_a_float(void) { return true; }
#else
static void leave_mark(void) { __asm__ volatile ("mcr p15, 0, %0, c13, c0, 2" : : "r"(MARK)); }
static uint32_t read_mark(void) {
    uint32_t mark;
    __asm__ volatile ("mrc p15, 0, %0, c13, c0, 2" : "=r"(mark));
    return mark;
}

/* Into Thumb and back: "bx pc" there goes to the next word but one, as ARM code. */
#define THUMB(text) "add r12, pc, #1\n bx r12\n .thumb\n" text "\n .balign 4\n bx pc\n nop\n .arm\n"
#define CALL_WITH(body) \
    __asm__ volatile ("mov r9, sp\n mov sp, #3\n" body "\n mov sp, r9" \
                      : "+r"(r0), "+r"(r1) : "r"(r8) \
                      : "r2", "r3", "r4", "r5", "r6", "r7", "r9", "r12", "memory", "cc")
#define WAYS 4U
static uint64_t hostile_call(uint64_t number, const char *text, uint32_t way) {
    register uint32_t r0 __asm__("r0") = (uintptr_t)text;
    register uint32_t r1 __asm__("r1") = 0;
    register uint32_t r8 __asm__("r8") = (uint32_t)number;
    switch (way) {
    case 0:  CALL_WITH("svc #0"); break;
    case 1:  CALL_WITH("setend be\n svc #0\n setend le"); break;
    case 2:  CALL_WITH(THUMB("svc #0")); break;
    default: CALL_WITH("setend be\n" THUMB("svc #0") "setend le"); break;
    }
    return (uint64_t)r1 << 32 | r0;
}

/* Ticks arrive in here, with the data big-endian and the code Thumb. */
static void spin(void) {
    __asm__ volatile ("mov r0, #0x20000\n setend be\n" THUMB("1: subs r0, #1\n bne 1b") "setend le"
                      : : : "r0", "r12", "cc");
}

/* The first floating-point instruction is a trap that is tried again: of Thumb code, which
 * is not as far behind the return address as ARM code is. */
static bool thumb_uses_a_float(void) {
    uint32_t back;
    __asm__ volatile (".fpu neon\n" THUMB("vmov s1, %1\n vmov %0, s1") ".fpu none"
                      : "=r"(back) : "r"(MARK) : "r12", "cc");
    return back == MARK;
}
#endif

static __attribute__((noreturn)) void fail(const char *line) {
    sys_print(line);
    sys_exit(1);
}

__attribute__((section(".text.entry"), noreturn, no_stack_protector))
void _start(void) {
    uint64_t me = sys_getpid();
    for (uint32_t round = 0; round < ROUNDS; round++)
        if (hostile_call(SYS_GETPID, "", round % WAYS) != me)
            fail("[STATE TEST] FAIL: a call was not answered as this task's\n");
    /* The kernel copies what it prints: byte for byte, whatever the caller's order is. */
    for (uint32_t way = 0; way < WAYS; way++)
        hostile_call(SYS_PRINT, "[STATE TEST] printed with the CPU's state set against the kernel\n", way);
    if (!thumb_uses_a_float()) fail("[STATE TEST] FAIL: the first floating-point instruction was lost\n");

    /* What a program leaves in this register is gone when a task next runs. */
    leave_mark();
    sys_yield();
    if (read_mark() != 0) fail("[STATE TEST] FAIL: a register kept its value from one turn to the next\n");

    uint64_t deadline = exo_deadline_ms(60);
    while (!exo_deadline_passed(deadline)) spin();
    sys_print("[STATE TEST] PASS\n");
    sys_exit(0);
}
