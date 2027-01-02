/* CPU time as something a program holds and hands on (tests/time_slice_qemu.py).
 *
 * The shell starts this program with one time slice. It starts three more copies of
 * itself, which get none: nobody but the holder of the pool can take a slice, and this
 * program does not hold it. The copies count in memory they share with it, and run only
 * when it lends them a turn with a directed yield, three turns to the first for every
 * two to the second and one to the third. The counts must come out 3:2:1. That is the
 * experiment of the exokernel paper's Figure 3 (Engler, Kaashoek and O'Toole, SOSP 1995):
 * a program that schedules others on its own time, with a policy the kernel knows
 * nothing of.
 *
 * Last it starts a fourth copy and lends it nothing. The kernel must name that task on
 * the console when the machine goes quiet; the suite waits for the line and kills it. */
#include "self_image.h"

#define SHARED_VADDR  USER_WORKER_VADDR
#define SHARED_MAGIC  0x54494D4554455354ULL /* what tells a worker's frame from the shell's boot frame */
#define WORKERS       3
#define ROUNDS        20
#define WAIT_MS       30000 /* for a worker */

/* A worker's count, alone in a cache line. With the three side by side, workers that run
 * on different CPUs at once slow each other down by passing the line back and forth, and
 * the counts then measure that, not the turns: 3.9 : 2.4 : 1 at 4 CPUs, each turn worth a
 * fifth of what it is at 1 CPU (found 2026-12-27, the first time this ran on four). */
struct count {
    _Alignas(64) uintptr_t value;
};

/* The frame the parent shares with its workers. Every field but the first is read and
 * written with an atomic operation: the tasks run on different CPUs. So each is one
 * machine word; a 32-bit CPU has no atomic operation on 8 bytes. Nothing but the counts is
 * written while the turns are measured. */
struct shared {
    uint64_t magic;             /* written before the frame is anyone else's */
    uintptr_t claimed;          /* how many workers have taken a number */
    uintptr_t stop;             /* set by the parent: the workers exit */
    uintptr_t ready[WORKERS];   /* set by a worker once slices[] is written and it counts */
    uintptr_t slices[WORKERS];  /* the time slices each worker found it holds */
    struct count count[WORKERS];
};
_Static_assert(sizeof(struct count) == 64 && sizeof(struct shared) <= ARCH_PAGE_SIZE,
               "a count has a cache line to itself and the whole fits the frame");

static const uint8_t turns[] = {0, 0, 0, 1, 1, 2}; /* one round: 3, 2 and 1 */

static struct shared *const shared = (struct shared *)SHARED_VADDR;

static __attribute__((noreturn)) void fail(const char *why) {
    char line[96] = "[TIME TEST] FAIL: ";
    size_t at = exo_strlen(line);
    while (*why && at < sizeof(line) - 2) line[at++] = *why++;
    line[at++] = '\n';
    line[at] = '\0';
    sys_print(line);
    __atomic_store_n(&shared->stop, 1, __ATOMIC_RELEASE);
    sys_exit(1);
}

static uint64_t own_slices(void) {
    struct exo_task_info self;
    return sys_ps(EXO_INVALID_CAP, &self, 1) == 1 ? self.slices : UINT64_MAX;
}

/* A worker: take a number, say what time it holds, and count until told to stop. It
 * never gives its turn up, so it runs for as long as each turn it is lent lasts. */
static __attribute__((noreturn)) void work(void) {
    uintptr_t number = __atomic_fetch_add(&shared->claimed, 1, __ATOMIC_ACQ_REL);
    if (number >= WORKERS) sys_exit(1);
    __atomic_store_n(&shared->slices[number], (uintptr_t)own_slices(), __ATOMIC_RELEASE);
    __atomic_store_n(&shared->ready[number], 1, __ATOMIC_RELEASE);
    for (uintptr_t counted = 1; !__atomic_load_n(&shared->stop, __ATOMIC_ACQUIRE); counted++)
        __atomic_store_n(&shared->count[number].value, counted, __ATOMIC_RELEASE);
    sys_exit(0);
}

/* Wait a few microseconds without calling the kernel. */
static void pause(void) {
    for (volatile int i = 0; i < 2000; i++) {}
}

/* Lend the rest of this turn to `task`. A task that cannot take it now is still on
 * another CPU from the turn before, which ends at the tick, and is tried again; between
 * the tries this task stays out of the kernel. The try that succeeds comes just after
 * the tick, often before the tick's word has reached this CPU. Until the kernel let such
 * a turn stand (sched_reschedule()), it was ended at once: on four CPUs the workers
 * counted 2:1:1, one turn of every run of turns to the same worker gone (2026-12-27). */
static bool lend(exo_task_t task) {
    for (uint64_t deadline = exo_deadline_ms(WAIT_MS); !exo_deadline_passed(deadline);) {
        if (sys_yield_to(task) == 0) return true;
        pause();
    }
    return false;
}

static void append_number(char *line, size_t *at, uint64_t value) {
    char digits[20];
    int count = 0;
    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (count) line[(*at)++] = digits[--count];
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

    /* What this program holds and may do: one slice, no pool, and no yield that is not
     * to another task that can run. */
    if (own_slices() != 1) fail("the shell did not give this program exactly one time slice");
    if (sys_time_slice(EXO_INVALID_CAP) != EXO_INVALID_CAP || sys_time_slice(frame) != EXO_INVALID_CAP)
        fail("a time slice was taken without the pool");
    if (sys_yield_to(sys_getpid()) != -1 || sys_yield_to(0) != -1 || sys_yield_to(0xFFFF) != -1)
        fail("a yield to a task that cannot take it was not refused");

    uint32_t size = 0;
    if (!self_image_load(ns, "time.elf", &size)) fail("could not read time.elf");

    /* The workers, one at a time: each takes the next number on its first lent turns. */
    exo_task_t worker[WORKERS];
    for (uint64_t i = 0; i < WORKERS; i++) {
        worker[i] = self_image_spawn(size, "time-worker", EXO_OWN_IDENTITY);
        /* Room for the frame it is handed, out of this program's own. */
        if (!worker[i] || sys_allowance_give(worker[i], 4, 0) != 0 ||
            exo_cap_share(worker[i], frame, CAP_RIGHT_READ | CAP_RIGHT_WRITE) == EXO_INVALID_CAP)
            fail("could not start a worker");
        while (!__atomic_load_n(&shared->ready[i], __ATOMIC_ACQUIRE))
            if (!lend(worker[i])) fail("a worker never became ready");
        if (__atomic_load_n(&shared->slices[i], __ATOMIC_ACQUIRE) != 0)
            fail("a worker holds a time slice nobody gave it");
    }

    /* The measurement: what each worker counts over ROUNDS rounds of lent turns. */
    uintptr_t before[WORKERS], counted[WORKERS];
    for (int i = 0; i < WORKERS; i++) before[i] = __atomic_load_n(&shared->count[i].value, __ATOMIC_ACQUIRE);
    for (int round = 0; round < ROUNDS; round++)
        for (size_t turn = 0; turn < sizeof(turns); turn++)
            if (!lend(worker[turns[turn]])) fail("a worker could not be lent a turn");
    for (int i = 0; i < WORKERS; i++)
        counted[i] = __atomic_load_n(&shared->count[i].value, __ATOMIC_ACQUIRE) - before[i];

    /* The workers exit on their own, on turns lent for it. */
    __atomic_store_n(&shared->stop, 1, __ATOMIC_RELEASE);
    for (int i = 0; i < WORKERS; i++)
        for (uint64_t deadline = exo_deadline_ms(WAIT_MS); sys_task_alive(worker[i]) == 1;) {
            if (exo_deadline_passed(deadline)) fail("a worker did not exit");
            if (sys_yield_to(worker[i]) != 0) pause();
        }

    char line[120] = "[TIME TEST] counts ";
    size_t at = exo_strlen(line);
    for (int i = 0; i < WORKERS; i++) {
        append_number(line, &at, counted[i]);
        line[at++] = i + 1 < WORKERS ? ':' : '\n';
    }
    line[at] = '\0';
    sys_print(line);

    /* Whether that is 3:2:1 is for the suite to say, which knows if this machine can show it. */
    for (int i = 0; i < WORKERS; i++)
        if (counted[i] == 0) fail("a worker that was lent turns never ran");

    /* A task nobody gives time to: the kernel is to say so when the machine goes quiet.
     * This program stays, asleep: a task's children end with it, and the suite ends this
     * one to see that one go too. */
    if (!self_image_spawn(size, "time-stranded", EXO_OWN_IDENTITY)) fail("could not start the stranded task");
    sys_print("[TIME TEST] PASS\n");
    for (;;) sys_mailbox_wait(true);
}
