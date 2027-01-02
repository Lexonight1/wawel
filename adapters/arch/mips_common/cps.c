#include "cps.h"
#include "console.h"
#include "cp0.h"
#include "device_io.h"
#include "malta.h"
#include "probe.h"

/* The manager's registers, from where CMGCRBase says they are. Those of a CPU are there
 * twice: the reader's own, and those of the one it has named in OTHER. */
enum {
    MANAGER_CONFIG = 0x0000,      /* bits 7-0: clusters of CPUs beside the first */
    MANAGER_GIC_BASE = 0x0080,    /* bit 0: answer there */
    MANAGER_CPC_BASE = 0x0088,    /* likewise */
    MANAGER_GIC_STATUS = 0x00D0,  /* bit 0: there is one */
    MANAGER_CPC_STATUS = 0x00F0,
    MANAGER_OWN_CONFIG = 0x2010,  /* bits 9-0: CPUs in this cluster beside the first */
    MANAGER_OWN_OTHER = 0x2018,
    MANAGER_OTHER_RESET = 0x4020, /* where that CPU begins */
};
#define BLOCK_ENABLED 1U

/* The power controller's. */
enum { CPC_OWN_RUN = 0x2028 }; /* a bit for each CPU that is to run */

/* The interrupt controller's. It has lines shared by all CPUs, each sent to one CPU, on
 * one of six inputs, which are the CPU's interrupts from INTERRUPT_DEVICE on. */
enum {
    GIC_CONFIG = 0x0000,     /* bits 23-16: shared lines, by eights, less one */
    GIC_COUNTER = 0x0010,    /* the low half of a counter all CPUs read */
    GIC_EDGE = 0x0180,       /* a bit for each line: it signals once, not for as long as it lasts */
    GIC_WRITE_EDGE = 0x0280, /* raise (bit 31) or take away the line of this number */
    GIC_ENABLE = 0x0380,     /* a bit for each line */
    GIC_LINE_INPUT = 0x0500, /* a word for each line: to which input */
    GIC_LINE_CPU = 0x2000,   /* 32 bytes for each line: to which CPU, a bit for each */
};
#define GIC_TO_INPUT (1U << 31)
enum { GIC_INPUT_DEVICE = 0, GIC_INPUT_CPU = 1 };

static uint32_t manager;    /* its physical address; 0 if there is none */
static uint32_t last_line;  /* the interrupt controller's */

static void send_line(uint32_t line, uint32_t cpu, uint32_t input) {
    device_write32(MALTA_GIC + GIC_LINE_INPUT + 4 * line, GIC_TO_INPUT | input);
    device_write32(MALTA_GIC + GIC_LINE_CPU + 32 * line, 1U << cpu);
    device_write32(MALTA_GIC + GIC_ENABLE + line / 32 * 4, 1U << line % 32);
}

/* The CPU may say there is a manager where the board has none (QEMU's does with one CPU),
 * so the first look at it is one that may find nothing. */
void cps_init(void) {
    uint32_t base = cp0_read(CP0_CONFIG3) & CONFIG3_CMGCR ? cp0_read(CP0_CMGCRBASE) << 4 : 0, status;
    if (!base || !mips_probe_read(mips_device(base + MANAGER_GIC_STATUS), &status) || !(status & 1) ||
        !(device_read32(base + MANAGER_CPC_STATUS) & 1)) return;
    device_write32(base + MANAGER_GIC_BASE, MALTA_GIC | BLOCK_ENABLED);
    device_write32(base + MANAGER_CPC_BASE, MALTA_CPC | BLOCK_ENABLED);
    manager = base;
    last_line = ((device_read32(MALTA_GIC + GIC_CONFIG) >> 16 & 0xFF) + 1) * 8 - 1;
    send_line(MALTA_GIC_DEVICES, 0, GIC_INPUT_DEVICE);
}

bool cps_present(void) {
    return manager;
}

uint32_t cps_counter(void) {
    return device_read32(MALTA_GIC + GIC_COUNTER);
}

uint32_t cps_cpu_count(void) {
    if (!manager) return 1;
    if (device_read32(manager + MANAGER_CONFIG) & 0xFF)
        kprint("[SMP] Only the CPUs of the boot CPU's own cluster are used.\n");
    return (device_read32(manager + MANAGER_OWN_CONFIG) & 0x3FF) + 1;
}

void cps_start_cpu(uint32_t number, uintptr_t entry) {
    device_write32(manager + MANAGER_OWN_OTHER, number);
    device_write32(manager + MANAGER_OTHER_RESET, (uint32_t)entry);
    device_write32(MALTA_CPC + CPC_OWN_RUN, 1U << number);
}

/* A CPU is called on a line of its own, from the last one down: the devices have the
 * first. */
void cps_accept_calls(uint32_t number) {
    uint32_t line = last_line - number, edges = MALTA_GIC + GIC_EDGE + line / 32 * 4;
    if (!manager) return;
    device_write32(edges, device_read32(edges) | 1U << line % 32);
    send_line(line, number, GIC_INPUT_CPU);
}

void cps_call(uint32_t number) {
    device_write32(MALTA_GIC + GIC_WRITE_EDGE, GIC_TO_INPUT | (last_line - number));
}

void cps_call_taken(uint32_t number) {
    device_write32(MALTA_GIC + GIC_WRITE_EDGE, last_line - number);
}
