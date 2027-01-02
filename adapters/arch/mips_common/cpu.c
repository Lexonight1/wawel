#include "arch_init.h"
#include "clock.h"
#include "console.h"
#include "context.h"
#include "counter.h"
#include "cp0.h"
#include "cps.h"
#include "cpu_local.h"
#include "device_io.h"
#include "firmware.h"
#include "machine.h"
#include "memory_map.h"
#include "mmu.h"
#include "paging.h"
#include "smp.h"
#include "timer.h"
#include "tlb.h"

static __attribute__((noreturn)) void cpu_fatal(const char *reason) {
    kprint(reason);
    arch_halt_forever();
}

/* The registers the kernel keeps its two pointers in, as CONFIG4_KSCRATCH says them. */
#define KSCRATCH_USED (1U << 2 | 1U << 3)
#define PAGEGRAIN_USED (PAGEGRAIN_RIE | PAGEGRAIN_XIE | PAGEGRAIN_IEC)

void arch_cpu_init(void) {
    uint32_t config1 = cp0_read(CP0_CONFIG1), config4 = cp0_read(CP0_CONFIG4);
    kprint("[CPU] " CPU_NAME ", identification ");
    kprint_hex(cp0_read(CP0_PRID));
    kprint(", translations held at once: ");
    kprint_hex(CONFIG1_TLB(config1));
    kprint("\n");

    if (!(cp0_read(CP0_CONFIG3) & CONFIG3_RXI))
        cpu_fatal("[BOOT] FATAL: this CPU cannot keep a page from being executed.\n");
    if (CONFIG4_IE(config4) < 2 || (CONFIG4_KSCRATCH(config4) & KSCRATCH_USED) != KSCRATCH_USED)
        cpu_fatal("[BOOT] FATAL: this CPU lacks a register or an instruction the kernel's page tables need.\n");
    uint64_t ram = firmware_ram_size();
    if (ram <= ARCH_RAM_BASE)
        cpu_fatal("[BOOT] FATAL: the firmware describes no memory this kernel can use.\n");

    cps_init();
    mips_counter_init();
    mips_cpu_setup();
    if ((cp0_read(CP0_PAGEGRAIN) & PAGEGRAIN_USED) != PAGEGRAIN_USED)
        cpu_fatal("[BOOT] FATAL: this CPU does not turn on the protection of its pages.\n");
    kprint("[CPU] Paging by the kernel's own tables: user addresses empty, pages not executable unless code\n");
    kprint("[CPU] This CPU cannot keep the kernel from a task's pages: the access window protects nothing\n");
}

/* In .bss, which kmain() clears: the boot CPU is index 0 without anything having been
 * written. The others are filled in as arch_smp_init() starts them. */
struct mips_cpu mips_cpus[EXO_MAX_CPUS];
struct mips_cpu *mips_starting_cpu; /* whose structure the CPU that starts now is to take */
static uint32_t cpu_count = 1;
/* Where each started CPU waits when it has no task. The boot CPU's is the stack kmain()
 * hands over. */
static uint8_t idle_stacks[EXO_MAX_CPUS][4096] __attribute__((aligned(16)));

#define CPU_START_TIMEOUT_US 1000000ULL /* how long a started CPU gets to report in */

extern const uint8_t mips_secondary_entry[];

uint32_t arch_cpu_id(void) {
    return mips_this_cpu()->index;
}

uint32_t arch_cpu_count(void) {
    return cpu_count;
}

bool arch_cpu_online(uint32_t cpu) {
    return cpu < cpu_count && __atomic_load_n(&mips_cpus[cpu].online, __ATOMIC_ACQUIRE);
}

uint64_t arch_cpu_idle_stack_top(void) {
    return mips_this_cpu()->idle_stack_top;
}

void mips_cpu_setup(void) {
    cp0_write(CP0_PAGEGRAIN, cp0_read(CP0_PAGEGRAIN) | PAGEGRAIN_USED);
    cp0_write(CP0_PAGEMASK, 0); /* pages of 4 KiB */
    cp0_write(CP0_WIRED, 0);    /* and every entry may be replaced */
    cp0_write(CP0_INDEX, 0);
    cp0_write_address(CP0_ENTRYHI, 0); /* address-space ID 0, for every space */
    mips_tlb_flush();
    /* A task reads the cycle counter for itself (exo_arch_cycles() in the SDK), and has
     * none of the vector registers, which are also the floating-point ones. */
    cp0_write(CP0_HWRENA, HWRENA_COUNT);
    cp0_write(CP0_CONFIG5, cp0_read(CP0_CONFIG5) & ~CONFIG5_MSAEN);
    mips_timer_start();
}

/* Called by boot_entry.S on a CPU the boot CPU has started, on that CPU's idle stack. The
 * devices interrupt the boot CPU only, as on a PC: this one is asked for by the others. */
__attribute__((noreturn)) void mips_secondary_main(void) {
    struct mips_cpu *cpu = mips_this_cpu();
    mips_cpu_setup();
    cps_accept_calls(cpu->index);
    __atomic_store_n(&cpu->online, 1, __ATOMIC_RELEASE);
    arch_enter_idle(cpu->idle_stack_top);
}

/* Start the next CPU. False if it does not report in. */
static bool start_next_cpu(void) {
    struct mips_cpu *cpu = &mips_cpus[cpu_count];
    *cpu = (struct mips_cpu){
        .idle_stack_top = (uintptr_t)&idle_stacks[cpu_count][sizeof(idle_stacks[0])],
        .index = cpu_count,
    };
    __atomic_store_n(&mips_starting_cpu, cpu, __ATOMIC_RELEASE);
    cps_start_cpu(cpu_count, (uintptr_t)mips_device((uint32_t)arch_ptr_phys(mips_secondary_entry)));
    uint64_t deadline = exo_clock_deadline_us(CPU_START_TIMEOUT_US);
    for (;;) {
        bool expired = exo_clock_passed(deadline);
        if (__atomic_load_n(&cpu->online, __ATOMIC_ACQUIRE)) return true;
        if (expired) return false;
        arch_cpu_pause();
    }
}

void arch_smp_init(uint64_t bsp_idle_stack_top) {
    struct mips_cpu *boot = mips_this_cpu();
    boot->idle_stack_top = (uintptr_t)bsp_idle_stack_top;
    cps_accept_calls(boot->index);
    __atomic_store_n(&boot->online, 1, __ATOMIC_RELEASE);

    for (uint32_t there = cps_cpu_count(); cpu_count < there && cpu_count < EXO_MAX_CPUS; cpu_count++)
        if (!start_next_cpu()) {
            /* It may still arrive, into the structure it was given: that slot is not
             * handed to another CPU, so no more are started. */
            kprint("[SMP] A CPU did not start; no more are tried. CPU ");
            kprint_hex(cpu_count);
            kprint("\n");
            break;
        }
    kprint("[SMP] CPUs online: ");
    kprint_hex(cpu_count);
    kprint("\n");
}

/* One interrupt carries every reason: the reason is left for the target to read before
 * the interrupt is raised. */
void arch_send_ipi(uint32_t target_cpu, enum exo_ipi kind) {
    if (!arch_cpu_online(target_cpu)) return;
    __atomic_fetch_or(&mips_cpus[target_cpu].ipi_reasons, 1U << kind, __ATOMIC_RELEASE);
    cps_call(target_cpu);
}

uint64_t arch_irq_save(void) {
    uint32_t status;
    __asm__ volatile ("di %0\n\tehb" : "=r"(status) : : "memory");
    return status & STATUS_IE;
}

void arch_irq_restore(uint64_t flags) {
    if (flags) __asm__ volatile ("ei\n\tehb" : : : "memory");
}

void arch_cpu_pause(void) {
    __asm__ volatile ("pause");
}

void arch_cpu_halt(void) {
    __asm__ volatile ("wait");
}

/* With no kind of interrupt let through, nothing ends the wait. */
void arch_halt_forever(void) {
    cp0_write(CP0_STATUS, STATUS_SIZE);
    for (;;) __asm__ volatile ("wait");
}
