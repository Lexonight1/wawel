#include <stdbool.h>
#include "init_task.h"
#include "console_task.h"
#include "driver_supervise.h"
#include "shell_loader.h"
#ifdef EXO_QUEUE_ATTACK_TEST
#include "virtio_gpu_driver.h"
#endif
#include "user/sdk/exo_user.h"
#include "user/sdk/exo_account.h"
#include "exo_config.h"

/* The first task. The kernel starts it alone, with one time slice to run on, and hands it
 * the machine: the right to the machine's devices (CAP_DEVICES), the time slices nobody
 * holds (CAP_TIME_POOL), the boot disk, and the right to inspect tasks, twice: once for
 * whoever starts the programs, once for the task that shows the console log. It decides
 * what the kernel used to decide while booting:
 *
 *   which device the console is typed on: a keyboard if the machine has one, as on a PC,
 *   and otherwise its serial port. The console input ring has one producer;
 *   what the display is: a PC's text cells as they are, or cells that a driver task
 *   draws, with the doorbell that tells that driver;
 *   which driver is started for which device, and what each is handed;
 *   that a machine with a display gets the console task (console_task.c), which holds
 *   the input and the display and is to the shell what their drivers would have been:
 *   it fills a ring of its own for the shell and shows the cells the shell writes;
 *   who gets CPU time: one slice for each task it starts, and the rest, with the right
 *   to hand them out, for whoever starts the programs;
 *   that the shell loader gets the disk, a console input ring's other end, the display,
 *   the time slices and the right to inspect tasks, in that order, which it passes on to
 *   the shell.
 *
 * Then it sleeps until a driver it started ends, and starts that driver again
 * (driver_supervise.h has when, and how it learns of the end). It can, because it kept
 * what a driver is made of: the right to the machine's devices, from which a new
 * capability for the device and its line comes; the frame the driver shares with the
 * task on its other side; and a few time slices, since the right to take more is the
 * shell's by then. What a driver's end gives back, the room in the capability table
 * and the task it may spawn, is exactly what the next one takes. No device's memory
 * depends on this task: a device that is told where to read and write has its queue in
 * the kernel, which stops the device when its driver is gone
 * (ports/outbound/device_queue.h). */
#define MAX_DEVICES  16
/* The most capabilities this task holds: what it is handed, its frames, a doorbell on
 * its way from the task that made it to the task that rings it, a doorbell for each
 * driver it watches and the time slices it keeps for starting them again. */
#define OWN_CAPS_MAX 24
#define HANDOVER_TIMEOUT_MS 5000U       /* for a task to take what it is sent, or to answer */

/* Sleep for good, giving back whatever is sent here: nothing to do, and nothing to poll. */
static __attribute__((noreturn)) void park(void) {
    for (;;) {
        sys_mailbox_take_doorbells();
        for (cap_id_t sent; (sent = sys_cap_recv()) != EXO_INVALID_CAP;) sys_cap_revoke(sent);
        if (sys_mailbox_wait(true) != 0) sys_yield();
    }
}

/* Something this task cannot do without failed: say what, and stay. It does not exit:
 * what it had set up by then stays as it is, and its line is the last word on why the
 * machine came no further. */
static __attribute__((noreturn)) void fatal(const char *why) {
    sys_print(why);
    park();
}

/* One line on the console: `text` and then `name`, a full stop and a new line. */
static void say(const char *text, const char *name) {
    char line[80];
    unsigned length = 0;
    for (; *text && length < sizeof(line) - 3; text++) line[length++] = *text;
    for (; *name && length < sizeof(line) - 3; name++) line[length++] = *name;
    line[length++] = '.';
    line[length++] = '\n';
    line[length] = '\0';
    sys_print(line);
}

/* Hand `cap` over to `task`. A task's mailbox holds four capabilities: one that is full
 * is tried again until the task has taken something out. False if there is nothing to
 * hand, the task is gone or it did not make room in time. */
static bool hand(exo_task_t task, cap_id_t cap, uint16_t rights) {
    uint64_t deadline = exo_deadline_ms(HANDOVER_TIMEOUT_MS);
    while (cap == EXO_INVALID_CAP || sys_cap_transfer(task, cap, rights) != 0) {
        if (cap == EXO_INVALID_CAP || exo_deadline_passed(deadline) || sys_task_alive(task) != 1) return false;
        sys_yield();
    }
    return true;
}

/* Give `task` a capability of its own for what is behind `cap` (a frame, a doorbell),
 * which stays init's. False on the same terms. */
static bool lend(exo_task_t task, cap_id_t cap, uint16_t rights) {
    uint64_t deadline = exo_deadline_ms(HANDOVER_TIMEOUT_MS);
    while (cap == EXO_INVALID_CAP || exo_cap_share(task, cap, rights) == EXO_INVALID_CAP) {
        if (cap == EXO_INVALID_CAP || exo_deadline_passed(deadline) || sys_task_alive(task) != 1) return false;
        sys_yield();
    }
    return true;
}

/* The same while the machine is being set up, where a failure is the end of that. */
static void give(exo_task_t task, cap_id_t cap, uint16_t rights) {
    if (!hand(task, cap, rights)) fatal("[init] FATAL: Could not hand a capability over.\n");
}

static void share(exo_task_t task, cap_id_t frame, uint16_t rights) {
    if (!lend(task, frame, rights)) fatal("[init] FATAL: Could not share a frame.\n");
}

/* A second capability of this task's own for the frame behind `frame`, to hand on. */
static cap_id_t own_copy(cap_id_t frame) {
    cap_id_t copy = sys_cap_dup(frame, sys_getpid(), CAP_RIGHT_READ | CAP_RIGHT_WRITE | CAP_RIGHT_GRANT);
    if (copy == EXO_INVALID_CAP) fatal("[init] FATAL: Could not copy a capability.\n");
    return copy;
}

static cap_id_t new_frame(void) {
    cap_id_t frame = sys_cap_mint_frame(CAP_RIGHT_ALL);
    if (frame == EXO_INVALID_CAP) fatal("[init] FATAL: Out of memory.\n");
    return frame;
}

/* The operator's account, in a frame for the task that signs in: read out of the
 * filesystem's superblock, which is at one place on every disk of this system, while the
 * disk is still this task's. It needs no filesystem server. A disk that cannot be read
 * or has no account gives an empty one, with which nobody signs in. The sector itself
 * is cleared out of the frame again: only the account is handed on. */
#define ACCOUNT_VADDR USER_SCRATCH_VADDR
#define ACCOUNT_SECTOR_AT 2048U
static cap_id_t account_frame(cap_id_t disk) {
    cap_id_t frame = new_frame();
    if (sys_cap_bind(frame, ACCOUNT_VADDR, CAP_RIGHT_READ | CAP_RIGHT_WRITE) != 0)
        fatal("[init] FATAL: Could not map a frame for the account.\n");
    struct exo_account *account = (struct exo_account *)ACCOUNT_VADDR;
    struct exofs_superblock *sector = (struct exofs_superblock *)(ACCOUNT_VADDR + ACCOUNT_SECTOR_AT);
    /* A frame is all zero when it is made, which is the empty account. */
    bool read = sys_disk_read(disk, EXOFS_BASE_LBA, 1, sector) == 0;
    if (read) exo_account_from_superblock(sector, account);
    for (unsigned i = 0; i < SECTOR_SIZE; i++) ((volatile uint8_t *)sector)[i] = 0;
    bool present = exo_account_present(account);
    if (sys_cap_unbind(frame) != 0) fatal("[init] FATAL: Could not unmap the account's frame.\n");
    say("[init] Sign-in: ", present ? "the disk's account" :
                            read ? "no account on this disk" : "the disk's superblock could not be read");
    return frame;
}

/* A device init has chosen, with its driver, and what the driver is started with, the
 * first time and every time after: the frame it shares with the task on its other side,
 * and init's doorbell that it holds for as long as it runs. */
struct chosen {
    bool found;
    struct exo_device device;
    struct init_driver driver;
    cap_id_t shared;          /* the console input ring if it types, the cells if it draws */
    uint16_t rights;          /* what the driver may do with that frame */
    cap_id_t watch;           /* init's doorbell, which tells of the driver's end */
    exo_task_t task;          /* the driver, as last started */
    struct supervised life;
};

/* A structure is copied byte by byte here: a built-in driver has no memcpy(), and the
 * compiler would call one for an assignment (the build refuses a driver that does). */
static void copy(void *to, const void *from, unsigned size) {
    for (unsigned i = 0; i < size; i++) ((volatile uint8_t *)to)[i] = ((const uint8_t *)from)[i];
}

/* Another task of the built-in image, with a time slice from the pool: without one it
 * would never run. */
static exo_task_t start(cap_id_t time, void (*entry)(void), const char *name, uint32_t room) {
    exo_task_t task = sys_spawn_builtin(entry, name);
    /* Room for what it is handed and what it makes, and no task of its own to spawn. */
    if (!task || sys_allowance_give(task, room, 0) != 0 || !exo_give_time(time, task))
        fatal("[init] FATAL: Could not start a task.\n");
    return task;
}

/* Start the chosen device's driver, the first time or again, on the time slice `*slice`,
 * and hand it what it drives with, each made anew: the interrupt line, the device's
 * registers or its queue where the kernel keeps that (a PC's keyboard has neither: its
 * ports go with its line), the frame it shares with the task on its other side, and the
 * doorbell that tells of its end. `*slice` is EXO_INVALID_CAP once the task has it.
 *
 * After a driver's end the kernel may need a moment before its place is free: the task
 * is cleared away once it is off every CPU. So the start is tried for a while. False if
 * any of it failed; what the task was handed by then is the task's. */
static bool run_driver(cap_id_t devices, cap_id_t *slice, struct chosen *chosen) {
    uint64_t deadline = exo_deadline_ms(HANDOVER_TIMEOUT_MS);
    exo_task_t task;
    while ((task = sys_spawn_builtin(chosen->driver.entry, chosen->driver.name)) == 0) {
        if (exo_deadline_passed(deadline)) return false;
        sys_yield();
    }
    chosen->task = task;
    /* Room for what it is handed and what it makes, no task of its own to spawn, and
     * time: without a slice it would never run. */
    if (sys_allowance_give(task, chosen->driver.queue ? EXO_QUEUE_DRIVER_CAPS : EXO_BUILTIN_CAPS, 0) != 0 ||
        *slice == EXO_INVALID_CAP || sys_cap_grant(*slice, task, CAP_RIGHT_READ | CAP_RIGHT_GRANT) != 0)
        return false;
    *slice = EXO_INVALID_CAP;
    if (!hand(task, sys_device_cap(devices, CAP_IRQ, chosen->device.irq_line, CAP_RIGHT_READ | CAP_RIGHT_GRANT),
              CAP_RIGHT_READ)) return false;
    if (chosen->driver.queue || chosen->driver.registers) {
        cap_id_t access = sys_device_cap(devices, chosen->driver.queue ? CAP_DEVICE_QUEUE : CAP_MMIO,
                                         chosen->device.registers,
                                         CAP_RIGHT_READ | CAP_RIGHT_WRITE | CAP_RIGHT_GRANT);
        if (!hand(task, access, chosen->driver.queue ? CAP_RIGHT_WRITE : CAP_RIGHT_READ | CAP_RIGHT_WRITE)) {
            if (access != EXO_INVALID_CAP) sys_cap_revoke(access);
            return false;
        }
    }
    return lend(task, chosen->shared, chosen->rights) && lend(task, chosen->watch, CAP_RIGHT_WRITE);
}

/* The first start of a chosen device's driver, with `shared` as the frame it shares:
 * a time slice from the pool, and a doorbell of this task's for the driver to hold. */
static void start_driver(cap_id_t devices, cap_id_t time, struct chosen *chosen, cap_id_t shared,
                         uint16_t rights) {
    struct exo_cap_info own[OWN_CAPS_MAX];
    chosen->shared = shared;
    chosen->rights = rights;
    chosen->watch = sys_mailbox_create_doorbell();
    const struct exo_cap_info *bell = chosen->watch == EXO_INVALID_CAP ? 0 : exo_own_cap(chosen->watch, own, OWN_CAPS_MAX);
    cap_id_t slice = sys_time_slice(time);
    if (!bell || !run_driver(devices, &slice, chosen)) fatal("[init] FATAL: Could not start a driver.\n");
    chosen->life.bit = (uint32_t)bell->resource; /* a doorbell's resource: its task and its bit */
    supervise_started(&chosen->life, sys_ticks());
}

/* The doorbell a task that shows text cells makes for the task that writes them, sent
 * here by `shower`: a display's driver, or the console task. EXO_INVALID_CAP if it did
 * not come. */
static cap_id_t bell_from(exo_task_t shower) {
    uint64_t deadline = exo_deadline_ms(HANDOVER_TIMEOUT_MS);
    for (;;) {
        struct exo_cap_info own[OWN_CAPS_MAX];
        exo_task_t sender = 0;
        cap_id_t cap = sys_cap_recv_from(EXO_INVALID_CAP, &sender);
        if (cap != EXO_INVALID_CAP && sender == shower &&
            exo_own_cap_type(cap, own, OWN_CAPS_MAX) == CAP_DOORBELL) return cap;
        if (cap != EXO_INVALID_CAP) sys_cap_revoke(cap);
        if (exo_deadline_passed(deadline) || !sys_task_alive(shower)) return EXO_INVALID_CAP;
        sys_yield();
    }
}

/* The same while the machine is being set up, where a failure is the end of that. */
static cap_id_t doorbell_from(exo_task_t shower) {
    cap_id_t bell = bell_from(shower);
    if (bell == EXO_INVALID_CAP)
        fatal("[init] FATAL: A task that shows the display's cells did not send its doorbell.\n");
    return bell;
}

/* A driver this task started may have ended, by what `reasons` says: start it again, or
 * leave it and say why (driver_supervise.h decides). A restart takes one of the time
 * slices kept for it, `spare[*spares - 1]`. A display's new driver makes a new doorbell
 * for the task that writes its cells, which is `console`: the console task is told by
 * being handed it. An input driver's ring tells its consumer of the new producer by
 * itself (console_ring.h). */
static void ended(cap_id_t devices, struct chosen *chosen, uint64_t reasons, cap_id_t *spare, uint32_t *spares,
                  exo_task_t console) {
    switch (supervise_event(&chosen->life, reasons, sys_ticks(),
                            (uint64_t)EXO_DRIVER_SETTLE_MS * EXO_TICK_HZ / 1000U, *spares)) {
    case SUPERVISE_NOTHING:
        return;
    case SUPERVISE_LEAVE_TOO_SOON:
        say("[init] Ended as soon as it was started, and is left: ", chosen->driver.name);
        return;
    case SUPERVISE_LEAVE_NO_TIME:
        say("[init] Ended, and no time slice is left to start it again: ", chosen->driver.name);
        return;
    case SUPERVISE_START_AGAIN:
        break;
    }
    cap_id_t *slice = &spare[*spares - 1];
    bool started = run_driver(devices, slice, chosen);
    if (*slice == EXO_INVALID_CAP) (*spares)--; /* the new task has it, whatever came after */
    if (started && chosen->driver.draws) started = hand(console, bell_from(chosen->task), CAP_RIGHT_WRITE);
    if (!started) {
        supervise_left(&chosen->life);
        say("[init] Ended, and could not be started again: ", chosen->driver.name);
        return;
    }
    supervise_started(&chosen->life, sys_ticks());
    say("[init] Started again after it ended: ", chosen->driver.name);
}

/* The second right to inspect tasks: the one the kernel made this task's own without a
 * message, so the one that is not `first`. EXO_INVALID_CAP if this task holds no other. */
static cap_id_t other_inspect(cap_id_t first) {
    struct exo_cap_info own[OWN_CAPS_MAX];
    int64_t held = sys_caps(EXO_INVALID_CAP, own, OWN_CAPS_MAX);
    for (int64_t i = 0; i < held; i++)
        if (own[i].type == CAP_INSPECT && own[i].id != first) return own[i].id;
    return EXO_INVALID_CAP;
}

/* Is this kind of device a serial port? The console is typed on one only where the
 * machine has no keyboard. */
static bool serial_port(uint32_t kind) {
    return kind == EXO_DEVICE_SERIAL_16550 || kind == EXO_DEVICE_SERIAL_PL011 ||
           kind == EXO_DEVICE_SERIAL_COM1;
}

void init_task(void) {
    /* 1. What the kernel hands over, told apart by type. */
    cap_id_t devices = EXO_INVALID_CAP, disk = EXO_INVALID_CAP, inspect = EXO_INVALID_CAP;
    cap_id_t time = EXO_INVALID_CAP;
    while (devices == EXO_INVALID_CAP || disk == EXO_INVALID_CAP || inspect == EXO_INVALID_CAP ||
           time == EXO_INVALID_CAP) {
        struct exo_cap_info own[OWN_CAPS_MAX];
        cap_id_t cap;
        while ((cap = sys_cap_recv()) == EXO_INVALID_CAP) sys_yield();
        switch (exo_own_cap_type(cap, own, OWN_CAPS_MAX)) {
        case CAP_DEVICES: devices = cap; break;
        case CAP_DISK:    disk = cap; break;
        case CAP_INSPECT: inspect = cap; break;
        case CAP_TIME_POOL: time = cap; break;
        default: fatal("[init] FATAL: Handed a capability it cannot identify!\n");
        }
    }

    /* 2. The machine's devices: the console's input, a keyboard before a serial port, and
     *    the display. The list says what each device is. */
    struct exo_device list[MAX_DEVICES];
    int64_t count = sys_devices(devices, list, MAX_DEVICES);
    if (count < 0) fatal("[init] FATAL: Could not list the machine's devices.\n");
    struct chosen input, drawn;
    input.found = drawn.found = false;
    input.life.life = drawn.life.life = DRIVER_ABSENT;
#ifdef EXO_QUEUE_ATTACK_TEST
    /* The test's machine has a second GPU, which no driver gets. */
    struct exo_device second_gpu;
    bool second_found = false;
#endif
    cap_id_t cells_of_adapter = EXO_INVALID_CAP; /* a display that is its adapter's own memory */
    for (int64_t i = 0; i < count; i++) {
        const struct exo_device *device = &list[i];
        if (device->kind == EXO_DEVICE_VGA_TEXT) {
            if (cells_of_adapter == EXO_INVALID_CAP)
                cells_of_adapter = sys_device_cap(devices, CAP_MMIO, device->registers,
                                                  CAP_RIGHT_READ | CAP_RIGHT_WRITE | CAP_RIGHT_GRANT);
            continue;
        }
        struct chosen candidate;
        candidate.found = true;
        candidate.shared = candidate.watch = EXO_INVALID_CAP;
        candidate.rights = 0;
        candidate.task = 0;
        candidate.life.life = DRIVER_ABSENT;
        candidate.life.bit = 0;
        candidate.life.started_at = 0;
        copy(&candidate.device, device, sizeof(*device));
        bool driven = init_machine_driver(device, &candidate.driver);
        struct chosen *place = candidate.driver.draws ? &drawn : &input;
        bool better = driven && (!place->found ||
                                 (place == &input && serial_port(place->device.kind) &&
                                  !serial_port(device->kind)));
#ifdef EXO_QUEUE_ATTACK_TEST
        if (driven && !better && candidate.driver.draws && !second_found) {
            copy(&second_gpu, device, sizeof(*device));
            second_found = true;
        }
#endif
        if (!better) continue;
        copy(place, &candidate, sizeof(candidate));
    }
    if (!input.found) fatal("[init] FATAL: The machine has no device to type the console on.\n");
    say("[init] Console input: ", input.driver.name);

    /* 3. The console input ring, one frame, and the driver that fills it. */
    cap_id_t ring = new_frame();
    start_driver(devices, time, &input, ring, CAP_RIGHT_READ | CAP_RIGHT_WRITE);

    /* 4. A display that a driver task draws: the frame of its text cells, the driver,
     *    and the doorbell the driver makes for whoever writes the cells. */
    cap_id_t cells = EXO_INVALID_CAP, bell = EXO_INVALID_CAP;
    if (cells_of_adapter != EXO_INVALID_CAP) {
        say("[init] Display: ", "the adapter's text cells");
    } else if (drawn.found) {
        cells = new_frame();
        start_driver(devices, time, &drawn, cells, CAP_RIGHT_READ);
        bell = doorbell_from(drawn.task);
        say("[init] Display: ", drawn.driver.name);
    }

#ifdef EXO_QUEUE_ATTACK_TEST
    /* The second GPU's registers are given to nobody, init included; its queue goes to
     * a task that tries to misuse it. */
    if (!second_found) fatal("[QUEUE ATTACK TEST] FAIL: the machine has no second GPU\n");
    if (sys_device_cap(devices, CAP_MMIO, second_gpu.registers, CAP_RIGHT_READ | CAP_RIGHT_WRITE) != EXO_INVALID_CAP)
        fatal("[QUEUE ATTACK TEST] FAIL: a virtio device's registers were handed out\n");
    give(start(time, queue_attack_task, "queue_attack", EXO_QUEUE_DRIVER_CAPS),
         sys_device_cap(devices, CAP_DEVICE_QUEUE, second_gpu.registers, CAP_RIGHT_WRITE | CAP_RIGHT_GRANT),
         CAP_RIGHT_WRITE);
#endif

    /* 5. With a display, the console task between the two drivers and the shell. It is
     *    handed, in the order it expects: the operator's account, read from the disk here
     *    and now; the input driver's ring, a ring of its own to
     *    fill for the shell, a frame of cells the shell is to write, the display (the
     *    adapter's memory, or the driver's cells and then its doorbell), and last its
     *    own right to inspect tasks, to read only, with which it may read the console
     *    log. From here on the shell's ring, cells and doorbell are the console task's.
     *    A machine without a display has no second console to switch to and no console
     *    task: the shell reads the input driver's ring itself, and nobody is to hold
     *    the second right. */
    cap_id_t log_right = other_inspect(inspect);
    exo_task_t console = 0;
#ifdef EXO_AHCI_STAGING_TEST
    /* The loader's test reads a sector into memory that is no frame: the adapter's. */
    cap_id_t no_frame = sys_cap_dup(cells_of_adapter, sys_getpid(),
                                    CAP_RIGHT_READ | CAP_RIGHT_WRITE | CAP_RIGHT_GRANT);
#endif
    if (cells_of_adapter != EXO_INVALID_CAP || cells != EXO_INVALID_CAP) {
        console = start(time, console_task, "console", EXO_BUILTIN_CAPS);
        cap_id_t typed = new_frame(), written = new_frame();
        give(console, account_frame(disk), CAP_RIGHT_READ);
        share(console, ring, CAP_RIGHT_READ | CAP_RIGHT_WRITE);
        share(console, typed, CAP_RIGHT_READ | CAP_RIGHT_WRITE);
        share(console, written, CAP_RIGHT_READ);
        if (cells_of_adapter != EXO_INVALID_CAP) {
            give(console, cells_of_adapter, CAP_RIGHT_READ | CAP_RIGHT_WRITE);
        } else {
            share(console, cells, CAP_RIGHT_READ | CAP_RIGHT_WRITE);
            give(console, bell, CAP_RIGHT_WRITE);
        }
        give(console, log_right, CAP_RIGHT_READ);
        ring = typed;
        cells = written;
        bell = doorbell_from(console);
        say("[init] Consoles: ", "the shell's, and the console log at F12");
    } else if (log_right != EXO_INVALID_CAP) {
        sys_cap_revoke(log_right);
    }

    /* 5b. Time for starting a driver again, taken now: the slices nobody holds go to the
     *     shell next, with the right to take them. */
    cap_id_t spare[EXO_DRIVER_RESTARTS];
    uint32_t spares = 0;
    while (spares < EXO_DRIVER_RESTARTS && (spare[spares] = sys_time_slice(time)) != EXO_INVALID_CAP) spares++;

    /* 6. The shell, read from the disk and started by this task itself (shell_loader.h):
     *    the disk, a copy of the ring's capability and of the cells' if there is a
     *    display, with its doorbell, the time slices nobody holds, which are whoever
     *    starts the programs' to hand out from here on, and the right to inspect tasks. */
    struct shell_start with;
    with.disk = disk;
    with.ring = own_copy(ring);
    with.cells = cells != EXO_INVALID_CAP ? own_copy(cells) : EXO_INVALID_CAP;
    with.bell = bell;
    with.time = time;
    with.inspect = inspect;
#ifdef EXO_AHCI_STAGING_TEST
    with.no_frame = no_frame;
#endif
    shell_loader_run(&with);

    /* 7. The machine is set up. From here on: a driver that ends is started again. */
    for (;;) {
        /* Clear the wake-up reasons first, then look at every source, then sleep. What
         * is sent here unasked is given back. */
        uint64_t reasons = sys_mailbox_take_doorbells();
        for (cap_id_t sent; (sent = sys_cap_recv()) != EXO_INVALID_CAP;) sys_cap_revoke(sent);
        ended(devices, &input, reasons, spare, &spares, 0);
        ended(devices, &drawn, reasons, spare, &spares, console);
        if (sys_mailbox_wait(true) != 0) sys_yield();
    }
}
