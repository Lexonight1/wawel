#include "shell.h"
#include "console_ring.h"
#ifdef EXO_FS_CRASH_TEST
#include "exo_ns.h"
#endif

cap_id_t inspect_cap_handle = EXO_INVALID_CAP;
cap_id_t disk_cap_handle    = EXO_INVALID_CAP;
cap_id_t time_pool_handle   = EXO_INVALID_CAP;
cap_id_t pending_disk_cap   = EXO_INVALID_CAP;
exo_task_t ns_tid_handle    = 0;
exo_task_t fs_tid_handle    = 0;
exo_task_t fs_router_tid_handle = 0;
uint32_t fs_shard_count = 1;
exo_task_t fs_worker_tids[EXOFS_MAX_SHARDS];
#define KBD_DRIVER_TIMEOUT_MS 5000U

/* The doorbell the ring's producer rings when it adds characters, so that shell_getc()
 * can sleep; the producer that holds a capability for it; and what the kernel says at
 * that doorbell when its holder is gone. */
static cap_id_t console_bell = EXO_INVALID_CAP;
static exo_task_t console_producer;
static uint64_t console_producer_gone;

/* Give the producer the ring names a capability to ring the doorbell. False if there is
 * none, or it did not take it. */
static bool give_console_bell(struct console_ring *ring) {
    exo_task_t producer = console_ring_producer(ring);
    cap_id_t shared = producer ? sys_cap_dup(console_bell, sys_getpid(), CAP_RIGHT_WRITE | CAP_RIGHT_GRANT)
                               : EXO_INVALID_CAP;
    if (shared == EXO_INVALID_CAP) return false;
    console_ring_name_bell(ring, shared);
    if (sys_cap_transfer(producer, shared, CAP_RIGHT_WRITE) != 0) {
        sys_cap_revoke(shared);
        return false;
    }
    console_producer = producer;
    return true;
}

/* At start: make the doorbell and give it to the ring's producer, once there is one. */
static bool share_console_bell(struct console_ring *ring) {
    static struct exo_cap_info own[64];
    uint64_t deadline = exo_deadline_ms(KBD_DRIVER_TIMEOUT_MS);
    while (console_ring_producer(ring) == 0) {
        if (exo_deadline_passed(deadline)) return false;
        sys_yield();
    }
    console_bell = sys_mailbox_create_doorbell();
    const struct exo_cap_info *bell = console_bell == EXO_INVALID_CAP ? 0
        : exo_own_cap(console_bell, own, sizeof(own) / sizeof(own[0]));
    if (!bell) return false;
    console_producer_gone = 1ULL << (32 + (uint32_t)bell->resource); /* a doorbell's resource: its task and its bit */
    return give_console_bell(ring);
}

static char shell_getc(struct console_ring *ring) {
    bool looking = false; /* for a new producer, until `deadline` */
    uint64_t deadline = 0;
    for (;;) {
        /* Clear the doorbell, then look, then sleep: a character added in between rings
         * it again and the wait returns at once. */
        uint64_t reasons = sys_mailbox_take_doorbells();
        /* On a machine without a display the producer is the input driver, and the
         * first task starts one again that has ended. The kernel says here that the
         * producer is gone; the next one the ring names is given the doorbell. Until
         * it is there the shell looks again each time round, for as long as a driver
         * is given to start at boot, and then sleeps. */
        if (reasons & console_producer_gone) {
            looking = true;
            deadline = exo_deadline_ms(KBD_DRIVER_TIMEOUT_MS);
        }
        if (console_ring_producer(ring) != console_producer && give_console_bell(ring)) looking = false;
        if (looking && exo_deadline_passed(deadline)) looking = false;
        char c;
        if (console_ring_take(ring, &c)) return c;
        if (looking) {
            sys_yield();
        } else if (sys_mailbox_wait(false) != 0) {
            shell_puts("[shell.elf] ERROR: Console wait failed.\n");
            sys_exit(1);
        }
    }
}

#ifdef EXO_DRIVER_RESTART_TEST
/* A test build (tests/driver_restart_qemu.py): while the shell is still root it ends the
 * machine's drivers, as a fault in one would, and requires the first task to start each
 * again. With the value 1, as often as the first task keeps time for: the input driver,
 * the display's if the machine has one, the input driver again. With 2, the input
 * driver once more than that: the last time it must stay away. A driver is given the
 * time to settle before it is ended, or the first task would leave it for one that ends
 * as soon as it is started. */
#define RESTART_TEST_SETTLE_MS (EXO_DRIVER_SETTLE_MS + 1000U)
#define RESTART_TEST_WAIT_MS   5000U

static void restart_test_say(const char *what, const char *name) {
    char line[96] = "[DRIVER RESTART TEST] ";
    size_t at = 0;
    while (line[at]) at++;
    for (; *what && at < sizeof(line) - 2; what++) line[at++] = *what;
    for (; *name && at < sizeof(line) - 2; name++) line[at++] = *name;
    line[at++] = '\n';
    line[at] = '\0';
    shell_puts(line);
}

/* The task of that name, 0 if none runs. */
static exo_task_t restart_test_task(const char *name) {
    static struct exo_task_info list[MAX_TASKS];
    int64_t count = sys_ps(inspect_cap_handle, list, MAX_TASKS);
    for (int64_t i = 0; i < count; i++)
        if (streq(list[i].name, name)) return list[i].id;
    return 0;
}

/* End the driver of that name once it has settled, and wait for another task of that
 * name. True if one came. */
static bool restart_test_end(const char *name) {
    uint64_t deadline = exo_deadline_ms(RESTART_TEST_SETTLE_MS);
    while (!exo_deadline_passed(deadline)) sys_yield();
    exo_task_t was = restart_test_task(name);
    if (!was || sys_kill(inspect_cap_handle, was) != 0) {
        restart_test_say("FAIL: could not end ", name);
        sys_exit(1);
    }
    deadline = exo_deadline_ms(RESTART_TEST_WAIT_MS);
    for (;;) {
        exo_task_t now = restart_test_task(name);
        if (now && now != was) return true;
        if (exo_deadline_passed(deadline)) return false;
        sys_yield();
    }
}

static void driver_restart_test(void) {
    static const char *const inputs[] = {"kbd_driver", "virtio_kbd", "uart_driver", "pl011_driver", "com1_driver"};
    const char *input = 0;
    for (unsigned i = 0; i < sizeof(inputs) / sizeof(inputs[0]); i++)
        if (!input && restart_test_task(inputs[i])) input = inputs[i];
    if (!input) {
        restart_test_say("FAIL: no input driver runs", "");
        sys_exit(1);
    }
#if EXO_DRIVER_RESTART_TEST == 1
    const char *display = restart_test_task("virtio_gpu") ? "virtio_gpu" : input;
    const char *const order[EXO_DRIVER_RESTARTS] = {input, display, input};
    for (unsigned i = 0; i < EXO_DRIVER_RESTARTS; i++) {
        if (!restart_test_end(order[i])) {
            restart_test_say("FAIL: ended and did not come back: ", order[i]);
            sys_exit(1);
        }
        restart_test_say("ended and came back: ", order[i]);
    }
    restart_test_say("PASS: every driver that was ended came back", "");
#else
    for (unsigned i = 0; i < EXO_DRIVER_RESTARTS; i++) {
        if (!restart_test_end(input)) {
            restart_test_say("FAIL: ended and did not come back: ", input);
            sys_exit(1);
        }
        restart_test_say("ended and came back: ", input);
    }
    if (restart_test_end(input)) {
        restart_test_say("FAIL: came back once more than there was time kept for: ", input);
        sys_exit(1);
    }
    restart_test_say("PASS: came back as often as there was time kept for, then stayed away: ", input);
#endif
}
_Static_assert(EXO_DRIVER_RESTARTS == 3, "the test's order of drivers is written for three restarts");
#endif

static void run_command(const char *line, struct console_ring *ring) {
    if (line[0] == '\0') return;

    if (streq(line, "help")) {
        shell_puts("Commands: help, ls, cat, touch, write, rm, run, bg, kill, ps, caps, mycaps, log, mem, alloc, clear, exit\n");
    } else if (streq(line, "ls")) {
        cmd_ls();
    } else if (starts_with(line, "cat ")) {
        cmd_cat(line + 4);
    } else if (streq(line, "cat")) {
        shell_puts("Usage: cat <filename>\n");
    } else if (starts_with(line, "touch ")) {
        cmd_touch(line + 6);
    } else if (streq(line, "touch")) {
        shell_puts("Usage: touch <filename>\n");
    } else if (starts_with(line, "write ")) {
        cmd_write(line + 6);
    } else if (streq(line, "write")) {
        shell_puts("Usage: write <filename> <text>\n");
    } else if (starts_with(line, "rm ")) {
        cmd_rm(line + 3);
    } else if (streq(line, "rm")) {
        shell_puts("Usage: rm <filename>\n");
    } else if (starts_with(line, "run ")) {
        cmd_run(line + 4);
    } else if (streq(line, "run")) {
        shell_puts("Usage: run <prog.elf>\n");
    } else if (starts_with(line, "bg ")) {
        cmd_bg(line + 3);
    } else if (streq(line, "bg")) {
        shell_puts("Usage: bg <prog.elf>\n");
    } else if (starts_with(line, "kill ")) {
        cmd_kill(line + 5);
    } else if (streq(line, "kill")) {
        shell_puts("Usage: kill <tid>\n");
     } else if (starts_with(line, "ipc ")) {
        cmd_ipc(line + 4);
    } else if (streq(line, "ipc")) {
        shell_puts("Usage: ipc <tid> <message>\n");
    } else if (streq(line, "ps")) {
        cmd_ps();
    } else if (streq(line, "caps")) {
        cmd_caps(inspect_cap_handle);
    } else if (streq(line, "mycaps")) {
        cmd_caps(EXO_INVALID_CAP);
    } else if (streq(line, "log")) {
        cmd_log();
#ifdef EXO_TRACE
    } else if (streq(line, "trace")) {
        cmd_trace();
#endif
    } else if (streq(line, "mem")) {
        uint64_t free_pages = sys_mem_info();
        shell_puts("Free 4 KiB frames: ");
        shell_print_uint(free_pages);
        shell_puts(" (");
        shell_print_uint((free_pages * 4) / 1024);
        shell_puts(" MiB)\n");
    } else if (streq(line, "alloc")) {
        cmd_alloc();
    } else if (streq(line, "clear")) {
        vga_clear();
   } else if (streq(line, "exit")) {
        shell_puts("Shutting down system services, shell, and keyboard driver...\n");
        if (inspect_cap_handle != EXO_INVALID_CAP) {
            if (fs_router_tid_handle != 0) {
                sys_kill(inspect_cap_handle, fs_router_tid_handle);
                fs_router_tid_handle = 0;
            }
            if (fs_shard_count > 1) {
                for (uint32_t i = 0; i < fs_shard_count; i++) {
                    if (fs_worker_tids[i]) sys_kill(inspect_cap_handle, fs_worker_tids[i]);
                }
            } else if (fs_tid_handle != 0) {
                sys_kill(inspect_cap_handle, fs_tid_handle);
            }
            fs_tid_handle = 0;
            if (ns_tid_handle != 0) {
                sys_kill(inspect_cap_handle, ns_tid_handle);
                ns_tid_handle = 0;
            }
        }
        console_ring_shut_down(ring);
        /* The driver sleeps until something arrives: send it a capability so it wakes
         * and sees the flag. */
        cap_id_t wake = sys_cap_mint_frame(CAP_RIGHT_READ | CAP_RIGHT_GRANT);
        if (wake == EXO_INVALID_CAP ||
            sys_cap_transfer(console_ring_producer(ring), wake, CAP_RIGHT_READ) != 0)
            shell_puts("[shell.elf] WARNING: Could not wake the input driver; it stays until a key comes.\n");
        sys_exit(0);
    } else {
        shell_puts("Unknown command: ");
        shell_puts(line);
        shell_puts("\n");
    }
}

/* After the handshake the loader sends the rest: a display if this machine has one, then
 * the disk and the right to inspect tasks. They are told apart by type, so a machine
 * without a display simply sends none. Returns once the two it cannot do without are in. */
static void receive_devices(void) {
    static struct exo_cap_info own[64];
    bool display = false;
    while (disk_cap_handle == EXO_INVALID_CAP || inspect_cap_handle == EXO_INVALID_CAP) {
        cap_id_t cap;
        while ((cap = sys_cap_recv()) == EXO_INVALID_CAP) sys_yield();
        switch (exo_own_cap_type(cap, own, sizeof(own) / sizeof(own[0]))) {
        case CAP_DISK:    disk_cap_handle = cap; break;
        case CAP_INSPECT: inspect_cap_handle = cap; break;
        case CAP_DOORBELL:
            /* The task that shows the cells is told of what is in them already. */
            display_bell = cap;
            vga_clear();
            break;
        case CAP_FRAME: /* text cells another task shows, whose doorbell follows */
            display = true;
            if (sys_cap_bind(cap, USER_VGA_MMIO_VADDR, CAP_RIGHT_READ | CAP_RIGHT_WRITE) != 0) {
                shell_puts("[shell.elf] WARNING: Failed to bind the display; console output only.\n");
            } else {
                vga_buf = (volatile uint16_t *)USER_VGA_MMIO_VADDR;
                vga_clear();
            }
            break;
        default:
            shell_puts("[shell.elf] ERROR: Handed a capability it cannot identify!\n");
            sys_exit(1);
        }
    }
    if (!display) shell_puts("[shell.elf] No display on this machine; console output only.\n");

    /* The time slices nobody holds were made this task's own before the last of the
     * above was sent. Without them no program it starts would ever run. */
    time_pool_handle = exo_own_cap_of_type(CAP_TIME_POOL, own, sizeof(own) / sizeof(own[0]));
    if (time_pool_handle == EXO_INVALID_CAP) {
        shell_puts("[shell.elf] ERROR: Not handed the machine's time slices!\n");
        sys_exit(1);
    }
}

static void shell_main(void) {
    cap_id_t ring_cap = EXO_INVALID_CAP;
    while ((ring_cap = sys_cap_recv()) == EXO_INVALID_CAP) sys_yield();
    if (sys_cap_bind(ring_cap, USER_CONSOLE_RING_VADDR, CAP_RIGHT_READ | CAP_RIGHT_WRITE) != 0) {
        shell_puts("[shell.elf] ERROR: Failed to bind the console input ring!\n");
        sys_exit(1);
    }
    struct console_ring *ring = (struct console_ring *)USER_CONSOLE_RING_VADDR;
    if (!share_console_bell(ring)) {
        shell_puts("[shell.elf] ERROR: The input driver did not take the console doorbell!\n");
        sys_exit(1);
    }

    cap_id_t reply_cap = EXO_INVALID_CAP;
    while ((reply_cap = sys_cap_recv()) == EXO_INVALID_CAP) sys_yield();
    cap_id_t ack_cap = EXO_INVALID_CAP;
    while ((ack_cap = sys_cap_recv()) == EXO_INVALID_CAP) sys_yield();
    if (sys_cap_reply(reply_cap, ack_cap, CAP_RIGHT_READ) != 0) {
        shell_puts("[shell.elf] ERROR: Capability ACK handshake failed!\n");
        sys_exit(1);
    }

    receive_devices();

    shell_puts("=== Standalone shell.elf + ExoFS Ready! ===\n");

    if (disk_cap_handle != EXO_INVALID_CAP) {
        cmd_bg("ns.elf");
        if (ns_tid_handle != 0) {
            shell_start_sharded_fs();
        }
    }

    if (disk_cap_handle != EXO_INVALID_CAP || pending_disk_cap != EXO_INVALID_CAP ||
        fs_tid_handle == 0 || fs_router_tid_handle == 0) {
        shell_puts("ERROR: Filesystem services unavailable; refusing unprivileged shell.\n");
        sys_exit(1);
    }
#ifdef EXO_FS_CRASH_TEST
    cmd_bg("crash.elf");
    bool crash_ready = false;
    for (int tries = 0; tries < 20000; tries++) {
        if (exo_ns_lookup(ns_tid_handle, USER_SCRATCH_VADDR, "crash-inflight")) {
            crash_ready = true;
            break;
        }
        sys_yield();
    }
    if (!crash_ready || fs_shard_count != 2 || !fs_worker_tids[1] ||
        sys_kill(inspect_cap_handle, fs_worker_tids[1]) != 0) {
        shell_puts("[FS CRASH TEST] SETUP FAILED\n");
        sys_exit(1);
    }
#endif
#ifdef EXO_PRIVACY_TEST
    cmd_bg("privacy.elf");
#endif
#ifdef EXO_CONSOLE_LOG_TEST
    /* While the shell is still root: at its prompt the kernel refuses it the log. */
    cmd_log();
#endif
#ifdef EXO_DRIVER_RESTART_TEST
    /* While the shell is still root: at its prompt it may end no task of root's. */
    driver_restart_test();
#endif
    if (sys_set_identity(1000, 0) != 0) {
        shell_puts("ERROR: Could not drop shell privileges.\n");
        sys_exit(1);
    }

    shell_puts("Type 'help', 'ls', 'cat readme.txt', or 'run hello.elf'.\n\n");

    char line[128];
    for (;;) {
        shell_tidy_mailbox();
        shell_puts("exo> ");
        int len = 0;
        for (;;) {
            char ch = shell_getc(ring);
            if (ch == '\n') {
                shell_puts("\n");
                line[len] = '\0';
                break;
            } else if (ch == '\b') {
                if (len > 0) {
                    len--;
                    shell_puts("\b \b");
                }
            } else if (len < 126 && !console_ring_is_key(ch)) {
                /* A key that types nothing (F12, say) is the console task's to act on;
                 * one that reaches the shell, on a machine without a display, is dropped. */
                line[len++] = ch;
                char tmp[2] = { ch, '\0' };
                shell_puts(tmp);
            }
        }
        run_command(line, ring);
    }
}

__attribute__((section(".text.entry"), noreturn, no_stack_protector))
void _start(void) {
    exo_user_init_canary();
    shell_main();
    sys_exit(0);
}
