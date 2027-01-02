#include "arch_init.h"
#include "clock.h"
#include "console.h"
#include "context.h"
#include "cpu_local.h"
#include "gic.h"
#include "memory_map.h"
#include "mmu.h"
#include "smp.h"
#include "machine.h"
#include "paging.h"
#include "sysreg.h"
#include "ttbr.h"

/* In .data, not .bss: the entry stub fills it before kmain() clears .bss. */
struct boot_info arm_boot_info __attribute__((section(".data"))) = {0};

bool arm_pan;

static struct fdt fdt;
static bool fdt_opened;

/* The kernel's two root tables. The upper half is where it runs and reaches every frame
 * and device, on every CPU and whatever task is running. The lower half is the kernel's
 * own address space, the one a CPU is in when it runs no task: in .bss, so empty. */
uint64_t arm_kernel_upper[512] __attribute__((aligned(4096))); /* boot_entry.S loads it on a started CPU */
static uint64_t kernel_lower[512] __attribute__((aligned(4096)));

/* Where the device tree is. A boot loader that follows the Linux protocol passes its
 * address in a register (arm_boot_info). The emulator's own loader of an ELF image passes 0 and leaves the tree
 * at the start of RAM, the one address its machine promises (measured:
 * reference/arm64-port.md). The tree is first read for the console, while the entry
 * stub's table is still in use, which maps the first gigabyte of RAM and no more: a tree
 * anywhere else is not read, and the boot then stops for want of one. */
const struct fdt *machine_fdt(void) {
    if (fdt_opened) return &fdt;
    uint64_t at = arm_boot_info.tree ? arm_boot_info.tree : ARCH_RAM_BASE;
    if (at < ARCH_RAM_BASE || at >= ARCH_RAM_LIMIT) return 0;
    fdt_opened = fdt_open(&fdt, arch_phys_ptr(at));
    return fdt_opened ? &fdt : 0;
}

static __attribute__((noreturn)) void cpu_fatal(const char *reason) {
    kprint(reason);
    arch_halt_forever();
}

/* What every CPU does once it runs on the kernel's own root of the upper half. With PAN
 * the kernel's access to a page a task can reach is a fault, except inside the
 * user-access window. And the lower half, which the entry stub
 * closed, is opened again on a table with nothing in it. */
static void protect_this_cpu(void) {
    if (arm_pan) cpu_forbid_user_pages();
    mmu_switch_space(arch_ptr_phys(kernel_lower));
    sysreg_write(TCR_EL1, sysreg_read(TCR_EL1) & ~TCR_LOWER_HALF_OFF);
    sysreg_sync();
}

void arch_cpu_init(void) {
    if (!machine_fdt()) {
        kprint("[BOOT] The boot loader's word for the device tree: ");
        kprint_hex(arm_boot_info.tree);
        cpu_fatal("\n[BOOT] FATAL: no readable device tree there, or at the start of RAM if it is 0.\n");
    }
    uint64_t ram_end = machine_ram_end();
    if (ram_end <= ARCH_RAM_BASE)
        cpu_fatal("[BOOT] FATAL: the device tree describes no memory this kernel can use.\n");

    kprint("[CPU] " ARM_NAME ", main ID register ");
    kprint_hex(sysreg_read(MIDR_EL1));
    kprint("\n");

    arm_pan = cpu_has_pan();
    kprint(arm_pan ? "[CPU] Kernel access to user pages: off outside the access window (PAN)\n"
                   : "[CPU] This CPU has no PAN: the kernel's access to user pages is not restricted\n");

    /* The entry stub's two tables were what it took to get here. The kernel's own root
     * for the upper half maps the same gigabyte the same way, so nothing moves under
     * this code when it is loaded, and all of RAM besides. */
    arm_kernel_root_init(arm_kernel_upper, ram_end);
    sysreg_write(TTBR1_EL1, arch_ptr_phys(arm_kernel_upper));
    sysreg_sync();
    arch_flush_everything();
    protect_this_cpu();
    kprint("[CPU] Paging: RAM and devices in the upper half, the lower half empty until a task runs\n");
}

/* In .bss, which kmain() clears: the boot CPU is index 0 without anything having been
 * written. The others are filled in as arch_smp_init() starts them. */
struct arm_cpu arm_cpus[EXO_MAX_CPUS];
static uint32_t cpu_count = 1;
/* Where each started CPU waits when it has no task. The boot CPU's is the stack kmain()
 * hands over. */
static uint8_t idle_stacks[EXO_MAX_CPUS][4096] __attribute__((aligned(16)));

#define CPU_START_TIMEOUT_US 1000000ULL /* how long a started CPU gets to report in */

extern void arm_secondary_entry(void);

uint32_t arch_cpu_id(void) {
    return arm_this_cpu()->index;
}

uint32_t arch_cpu_count(void) {
    return cpu_count;
}

bool arch_cpu_online(uint32_t cpu) {
    return cpu < cpu_count && __atomic_load_n(&arm_cpus[cpu].online, __ATOMIC_ACQUIRE);
}

uint64_t arch_cpu_idle_stack_top(void) {
    return arm_this_cpu()->idle_stack_top;
}

void arm_cpu_setup(void) {
    /* A task reads the counter for itself (exo_arch_cycles() in the SDK). */
    sysreg_write(CNTKCTL_EL1, sysreg_read(CNTKCTL_EL1) | CNTKCTL_USER_COUNTER);
    /* Off until a task first uses them (fpu.c), whatever the loader left. */
    sysreg_write(CPACR_EL1, CPACR_ALL_OFF);
    sysreg_sync();
}

/* Called by boot_entry.S on a CPU the boot CPU has started, on that CPU's idle stack. The
 * timer and the devices interrupt the boot CPU only, as the tick does on a PC: this CPU
 * is asked for through another CPU's call. */
__attribute__((noreturn)) void arm_secondary_main(void) {
    struct arm_cpu *cpu = arm_this_cpu();
    protect_this_cpu();
    arm_cpu_setup();
    cpu->gic_mask = arm_gic_cpu_init();
    __atomic_store_n(&cpu->online, 1, __ATOMIC_RELEASE);
    arch_enter_idle(cpu->idle_stack_top);
}

/* The firmware's function that starts a CPU, from the device tree's /psci node; 0 if
 * the tree has none this kernel can call, which it does by the instruction "hvc", where a
 * hypervisor or the emulator answers (cpu_firmware_call()). */
static uint64_t cpu_on_function(const struct fdt *fdt) {
    int psci = fdt_node(fdt, "/psci");
    uint32_t len = 0;
    const uint8_t *method = fdt_property(fdt, psci, "method", &len);
    uint64_t function;
    if (!method || len != 4 || method[0] != 'h' || method[1] != 'v' || method[2] != 'c' || method[3] ||
        !fdt_property_number(fdt, psci, "cpu_on", &function)) return 0;
    return function;
}

/* Start the CPU the tree names `name` as the next CPU. False if the firmware refuses or
 * the CPU does not report in. */
static bool start_cpu(uint64_t function, uint64_t name) {
    struct arm_cpu *cpu = &arm_cpus[cpu_count];
    *cpu = (struct arm_cpu){
        .idle_stack_top = (uint64_t)(uintptr_t)&idle_stacks[cpu_count][sizeof(idle_stacks[0])],
        .name = name, .index = cpu_count,
    };
    if (cpu_firmware_call(function, name, arch_ptr_phys(arm_secondary_entry), (uintptr_t)cpu) != 0) return false;
    uint64_t deadline = exo_clock_deadline_us(CPU_START_TIMEOUT_US);
    for (;;) {
        bool expired = exo_clock_passed(deadline);
        if (__atomic_load_n(&cpu->online, __ATOMIC_ACQUIRE)) return true;
        if (expired) return false;
        arch_cpu_pause();
    }
}

void arch_smp_init(uint64_t bsp_idle_stack_top) {
    struct arm_cpu *boot = arm_this_cpu();
    boot->idle_stack_top = bsp_idle_stack_top;
    boot->name = ARM_CPU_NAME(sysreg_read(MPIDR_EL1));
    __atomic_store_n(&boot->online, 1, __ATOMIC_RELEASE);

    const struct fdt *fdt = machine_fdt();
    uint64_t function = cpu_on_function(fdt);
    int cpus = fdt_node(fdt, "/cpus");
    for (int node = fdt_first_child(fdt, cpus); node >= 0 && cpu_count < EXO_MAX_CPUS;
         node = fdt_next_sibling(fdt, node)) {
        uint64_t name;
        if (!fdt_name_is(fdt, node, "cpu") || !fdt_property_number(fdt, node, "reg", &name) ||
            name == boot->name) continue;
        /* A CPU that no other can call would run its first task and never be told of
         * another. On a machine with one CPU the controller names none, and none is here. */
        if (!function || !boot->gic_mask) {
            kprint("[SMP] No way to start or to call another CPU (firmware, interrupt controller); staying on one.\n");
            break;
        }
        if (start_cpu(function, name)) {
            cpu_count++;
        } else {
            /* It may still arrive, into the structure it was given: that slot is not
             * handed to another CPU, so no more are started. */
            kprint("[SMP] A CPU did not start; no more are tried. CPU ");
            kprint_hex(name);
            kprint("\n");
            break;
        }
    }
    kprint("[SMP] CPUs online: ");
    kprint_hex(cpu_count);
    kprint("\n");
}

/* One CPU calls another through the interrupt controller, and the call carries its
 * reason as its number. */
void arch_send_ipi(uint32_t target_cpu, enum exo_ipi kind) {
    if (arch_cpu_online(target_cpu)) arm_gic_call(arm_cpus[target_cpu].gic_mask, (uint32_t)kind);
}

/* Were interrupts on? They are off from here. */
uint64_t arch_irq_save(void) {
    bool on = cpu_interrupts_on();
    cpu_interrupts_off();
    return on;
}

void arch_irq_restore(uint64_t flags) {
    if (flags) cpu_interrupts_allow();
}

void arch_cpu_pause(void) {
    __asm__ volatile ("yield");
}

void arch_cpu_halt(void) {
    __asm__ volatile ("wfi");
}

void arch_halt_forever(void) {
    cpu_everything_off();
    for (;;) __asm__ volatile ("wfi");
}
