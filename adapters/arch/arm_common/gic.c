#include "gic.h"
#include "devices.h"
#include "exo_config.h"
#include "machine.h"
#include "memory_map.h"

/* Registers, as offsets in bytes (the ARM Generic Interrupt Controller Architecture
 * Specification, version 2: the distributor, which every CPU shares, and the CPU
 * interface, of which each CPU sees its own at the same address). */
#define GICD_CTLR         0x000U
#define GICD_TYPER        0x004U
#define GICD_ISENABLER    0x100U   /* a bit a line: writing 1 enables it */
#define GICD_ICENABLER    0x180U   /* a bit a line: writing 1 disables it */
#define GICD_IPRIORITYR   0x400U   /* a byte a line */
#define GICD_ITARGETSR    0x800U   /* a byte a line: which CPUs it goes to; for a CPU's own
                                    * lines it reads as the CPU that asks */
#define GICD_SGIR         0xF00U   /* write: call other CPUs */
#define GICC_CTLR         0x000U
#define GICC_PMR          0x004U   /* only priorities below this value interrupt */
#define GICC_IAR          0x00CU   /* read: take the interrupt */
#define GICC_EOIR         0x010U   /* write what was read: done with it */

#define TAKEN_LINE(taken) ((taken) & 0x3FFU)
/* The controller counts every line in one row: sixteen for one CPU's calls to another,
 * then each CPU's own lines from 16, then the shared ones from 32. 1020 and above are
 * not lines: 1023 is "nothing to take". */
enum { GIC_OWN_FIRST = 16, GIC_SHARED_FIRST = 32, GIC_LINES = 1020 };
#define PRIORITY      0xA0U
#define CALLS         0xFFFFU  /* in the first word of enable bits: the sixteen calls */

static volatile uint32_t *distributor; /* 0 until arm_gic_init() has found one */
static volatile uint32_t *cpu_interface;
static uint32_t lines;                 /* one more than the highest line the controller has */
static uint32_t boot_cpu;              /* the boot CPU as the controller names it: shared lines go there */

static volatile uint32_t *word(volatile uint32_t *registers, uint32_t offset) {
    return registers + offset / 4;
}

/* The registers that hold a byte a line may be written a byte at a time. */
static volatile uint8_t *byte(volatile uint32_t *registers, uint32_t offset) {
    return (volatile uint8_t *)registers + offset;
}

/* Entry `index` of a node's "interrupts", each three cells (the tree's binding for this
 * controller): the kind, 0 for a shared line and 1 for a CPU's own; the line's number
 * within its kind; how it signals. How it signals is left as the controller has it. */
static uint32_t tree_line(const struct fdt *fdt, int node, uint32_t index) {
    uint32_t len = 0;
    const uint8_t *cells = fdt_property(fdt, node, "interrupts", &len);
    if (!cells || len < 12 * (index + 1)) return 0;
    uint64_t kind = fdt_number(cells + 12 * index, 1), number = fdt_number(cells + 12 * index + 4, 1);
    if (kind > 1) return 0;
    uint64_t line = (kind ? GIC_OWN_FIRST : GIC_SHARED_FIRST) + number;
    return line < GIC_LINES ? (uint32_t)line : 0;
}

uint32_t machine_interrupt_line(const struct fdt *fdt, int node) {
    return tree_line(fdt, node, 0);
}

uint32_t arm_timer_line(void) {
    const struct fdt *fdt = machine_fdt();
    int parent = FDT_NONE;
    /* One binding under two names: a 32-bit CPU's node has the second alone. */
    int node = fdt ? fdt_next_compatible(fdt, FDT_NONE, "arm,armv8-timer", &parent) : FDT_NONE;
    if (fdt && node < 0) node = fdt_next_compatible(fdt, FDT_NONE, "arm,armv7-timer", &parent);
    /* Four timers in the binding's order: secure, non-secure, virtual, hypervisor. */
    return node < 0 ? 0 : tree_line(fdt, node, 2);
}

bool arm_gic_init(void) {
    const struct fdt *fdt = machine_fdt();
    int parent = FDT_NONE;
    int node = fdt ? fdt_next_compatible(fdt, FDT_NONE, "arm,cortex-a15-gic", &parent) : FDT_NONE;
    uint32_t address_cells = fdt_cells(fdt, parent, "#address-cells", 2);
    uint32_t size_cells = fdt_cells(fdt, parent, "#size-cells", 1), len = 0;
    const uint8_t *reg = fdt_property(fdt, node, "reg", &len);
    uint32_t entry = 4 * (address_cells + size_cells);
    if (node < 0 || !reg || address_cells < 1 || address_cells > 2 || size_cells < 1 ||
        size_cells > 2 || len < 2 * entry) return false;
    /* Two regions: the distributor, then the CPU interface. The kernel reaches devices
     * in the gigabyte below user addresses, and no further. */
    uint64_t shared = fdt_number(reg, address_cells), own = fdt_number(reg + entry, address_cells);
    if (!shared || !own || shared >= USER_CODE_BASE || own >= USER_CODE_BASE || shared % 4 || own % 4)
        return false;

    distributor = arch_phys_ptr(shared);
    cpu_interface = arch_phys_ptr(own);
    lines = 32 * ((*word(distributor, GICD_TYPER) & 0x1F) + 1);
    if (lines > GIC_LINES) lines = GIC_LINES;
    *word(distributor, GICD_CTLR) = 1;
    boot_cpu = arm_gic_cpu_init();
    return true;
}

uint32_t arm_gic_cpu_init(void) {
    if (!distributor) return 0;
    *word(cpu_interface, GICC_PMR) = 0xFF; /* every priority interrupts */
    *word(cpu_interface, GICC_CTLR) = 1;
    for (uint32_t call = 0; call < GIC_OWN_FIRST; call++) *byte(distributor, GICD_IPRIORITYR + call) = PRIORITY;
    *word(distributor, GICD_ISENABLER) = CALLS;
    return *byte(distributor, GICD_ITARGETSR);
}

void arm_gic_call(uint32_t cpu_mask, uint32_t number) {
    if (distributor && number < GIC_OWN_FIRST) *word(distributor, GICD_SGIR) = (cpu_mask & 0xFF) << 16 | number;
}

bool arm_gic_called(uint32_t taken, uint32_t *number) {
    *number = TAKEN_LINE(taken);
    return cpu_interface && *number < GIC_OWN_FIRST;
}

bool arch_irq_line_open(uint32_t line) {
    if (!distributor || line < GIC_OWN_FIRST || line >= lines) return false;
    *byte(distributor, GICD_IPRIORITYR + line) = PRIORITY;
    /* A shared line goes to the boot CPU, as the tick and the devices do on a PC. */
    if (line >= GIC_SHARED_FIRST) *byte(distributor, GICD_ITARGETSR + line) = (uint8_t)boot_cpu;
    *word(distributor, GICD_ISENABLER + 4 * (line / 32)) = 1U << (line % 32);
    return true;
}

void arm_gic_disable(uint32_t line) {
    if (distributor && line >= GIC_OWN_FIRST && line < lines)
        *word(distributor, GICD_ICENABLER + 4 * (line / 32)) = 1U << (line % 32);
}

uint32_t arm_gic_take(void) {
    return cpu_interface ? *word(cpu_interface, GICC_IAR) : GIC_LINES;
}

uint32_t arm_gic_line(uint32_t taken) {
    uint32_t line = TAKEN_LINE(taken);
    return line >= GIC_OWN_FIRST && line < lines ? line : 0;
}

void arm_gic_served(uint32_t taken) {
    if (cpu_interface && TAKEN_LINE(taken) < GIC_LINES) *word(cpu_interface, GICC_EOIR) = taken;
}

/* A line is held back by disabling it, so its driver's word is what enables it again. */
bool machine_line_served(uint32_t line) {
    return arch_irq_line_open(line);
}
