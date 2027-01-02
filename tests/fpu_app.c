/* The floating-point registers are a task's own (tests/fpu_qemu.py).
 *
 * This program runs three copies of itself on turns it lends them. Each of the four fills
 * every register with a pattern of its own, with a rounding mode of its own, and looks
 * again and again whether it is still there: across its own syscalls, ticks that end its
 * turn in the middle, and moves from one CPU to another. Before it writes anything each
 * looks at what it was given, which must be what every new program is given and nothing of
 * the others'. Then the copies end and new ones started in their places, which look
 * too. */
#include "self_image.h"
#include "fpu_registers.h"

#define SHARED_VADDR  USER_WORKER_VADDR
#define SHARED_MAGIC  0x4650555445535421ULL
#define WORKERS       3
#define GENERATIONS   4
#define ROUNDS        60
#define CHECKS        50      /* of a worker, before it gives up its turn */
#define WAIT_MS       30000   /* for a worker */

/* All but the first are read and written by several tasks at once, with atomic operations:
 * one machine word each, since a 32-bit CPU has none on 8 bytes. */
struct shared {
    uint64_t magic;               /* written before the frame is anyone else's */
    uintptr_t claimed;
    uintptr_t stop;               /* the generation whose workers are to exit, counted from 1 */
    uintptr_t not_new;            /* a worker found something in its registers at the start */
    uintptr_t not_kept;           /* or lost what it had written */
    uintptr_t checks[WORKERS];    /* how often each has looked */
};

static struct shared *const shared = (struct shared *)SHARED_VADDR;
static uint64_t words[FPU_WORDS] __attribute__((aligned(16)));

static __attribute__((noreturn)) void fail(const char *why) {
    char line[96] = "[FPU TEST] FAIL: ";
    size_t at = exo_strlen(line);
    while (*why && at < sizeof(line) - 2) line[at++] = *why++;
    line[at++] = '\n';
    line[at] = '\0';
    sys_print(line);
    sys_exit(1);
}

static uint64_t pattern(uint64_t seed, int word) { return (seed << 8 | (uint64_t)word) * 0x0101000100010001ULL; }

static void write_pattern(uint64_t seed) {
    for (int i = 0; i < FPU_WORDS; i++) words[i] = pattern(seed, i);
    fpu_write(words, FPU_CONTROL(seed & 3));
}

static bool holds_pattern(uint64_t seed) {
    if (fpu_read(words) != FPU_CONTROL(seed & 3)) return false;
    for (int i = 0; i < FPU_WORDS; i++)
        if (words[i] != pattern(seed, i)) return false;
    return true;
}

static bool as_new(void) {
    if (fpu_read(words) != FPU_CONTROL(0)) return false;
    for (int i = 0; i < FPU_WORDS; i++)
        if (words[i]) return false;
    return true;
}

static __attribute__((noreturn)) void work(void) {
    uintptr_t number = __atomic_fetch_add(&shared->claimed, 1, __ATOMIC_ACQ_REL);
    if (!as_new()) __atomic_store_n(&shared->not_new, 1, __ATOMIC_RELEASE);
    for (uint64_t seed = (uint64_t)number * 1000 + 1;; seed++) {
        write_pattern(seed);
        for (int i = 0; i < CHECKS; i++) {
            if (!holds_pattern(seed)) __atomic_store_n(&shared->not_kept, 1, __ATOMIC_RELEASE);
            __atomic_fetch_add(&shared->checks[number % WORKERS], 1, __ATOMIC_ACQ_REL);
            if (__atomic_load_n(&shared->stop, __ATOMIC_ACQUIRE) > number / WORKERS) sys_exit(0);
            if (i == CHECKS / 2 && seed % 2) sys_yield(); /* else a tick ends the turn, anywhere */
        }
    }
}

static void pause(void) {
    for (volatile int i = 0; i < 2000; i++) {}
}

/* The rest of this turn to `task`; tried again while it is still on another CPU. */
static void lend(exo_task_t task) {
    for (uint64_t deadline = exo_deadline_ms(WAIT_MS); !exo_deadline_passed(deadline);) {
        if (sys_yield_to(task) == 0) return;
        pause();
    }
    fail("a worker could not be lent a turn");
}

__attribute__((section(".text.entry"), noreturn, no_stack_protector))
void _start(void) {
    exo_user_init_canary();
    cap_id_t boot;
    while ((boot = sys_cap_recv()) == EXO_INVALID_CAP) sys_yield();
    if (sys_cap_bind(boot, USER_SCRATCH_VADDR, CAP_RIGHT_READ) != 0) sys_exit(1);
    uint64_t first_word = *(const uint64_t *)USER_SCRATCH_VADDR;
    if (sys_cap_unbind(boot) != 0) sys_exit(1);
    if (first_word == SHARED_MAGIC) {
        if (sys_cap_bind(boot, SHARED_VADDR, CAP_RIGHT_READ | CAP_RIGHT_WRITE) != 0) sys_exit(1);
        work();
    }
    exo_task_t ns = (exo_task_t)first_word; /* the shell's boot frame begins with the name service */
    sys_cap_revoke(boot);

    cap_id_t frame = sys_cap_mint_frame(CAP_RIGHT_ALL);
    if (frame == EXO_INVALID_CAP ||
        sys_cap_bind(frame, SHARED_VADDR, CAP_RIGHT_READ | CAP_RIGHT_WRITE) != 0) sys_exit(1);
    shared->magic = SHARED_MAGIC;
    uint32_t size = 0;
    if (!self_image_load(ns, "fpu.elf", &size)) fail("could not read fpu.elf");

    if (!as_new()) fail("the first use found something in the registers");
    uint64_t seed = 0x5000;
    write_pattern(seed);
    for (int generation = 0; generation < GENERATIONS; generation++) {
        exo_task_t worker[WORKERS];
        uintptr_t before[WORKERS];
        for (int i = 0; i < WORKERS; i++) {
            before[i] = __atomic_load_n(&shared->checks[i], __ATOMIC_ACQUIRE);
            worker[i] = self_image_spawn(size, "fpu-worker", EXO_OWN_IDENTITY);
            if (!worker[i] || sys_allowance_give(worker[i], 4, 0) != 0 ||
                exo_cap_share(worker[i], frame, CAP_RIGHT_READ | CAP_RIGHT_WRITE) == EXO_INVALID_CAP)
                fail("could not start a worker");
        }
        for (int round = 0; round < ROUNDS; round++)
            for (int i = 0; i < WORKERS; i++) {
                lend(worker[i]);
                if (!holds_pattern(seed)) fail("this program lost what was in its registers");
                write_pattern(++seed);
            }
        /* They end with their patterns in the registers, on turns lent for it. */
        __atomic_store_n(&shared->stop, (uintptr_t)generation + 1, __ATOMIC_RELEASE);
        for (int i = 0; i < WORKERS; i++) {
            for (uint64_t deadline = exo_deadline_ms(WAIT_MS); sys_task_alive(worker[i]) == 1;) {
                if (exo_deadline_passed(deadline)) fail("a worker did not end");
                if (sys_yield_to(worker[i]) != 0) pause();
            }
            if (__atomic_load_n(&shared->checks[i], __ATOMIC_ACQUIRE) < before[i] + CHECKS)
                fail("a worker hardly ran");
        }
        if (!holds_pattern(seed)) fail("this program lost what was in its registers");
    }
    if (__atomic_load_n(&shared->not_new, __ATOMIC_ACQUIRE)) fail("a worker began with another's registers");
    if (__atomic_load_n(&shared->not_kept, __ATOMIC_ACQUIRE)) fail("a worker lost what was in its registers");
    sys_print("[FPU TEST] PASS\n");
    sys_exit(0);
}
