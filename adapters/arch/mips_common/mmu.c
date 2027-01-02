#include "mmu.h"
#include "memory_map.h"
#include "paging.h"
#include "pmm.h"
#include "tlb.h"

/* MIPS page tables, the same for both sizes of CPU. What the kernel uses, RAM and devices,
 * it reaches through addresses the CPU translates by itself (memory_map_arch.h), so the
 * tables hold a task's pages and nothing else, and user addresses are all they know.
 *
 * Two levels, one frame each. An entry of the root is for 4 MiB: the low 32 bits of the
 * kernel's pointer to a table, or 0. An entry of that table is for a page of 4 KiB, in the
 * form in which the CPU's translation buffer takes it (EntryLo); trap_entry.S moves it
 * there, two at a time, whenever the CPU asks. */
#define PTE_V    (1U << 1)
#define PTE_D    (1U << 2)   /* may be written */
#define PTE_CACHED   (5U << 3) /* and kept the same in every CPU's cache */
#define PTE_UNCACHED (2U << 3)
#define PTE_PFN_SHIFT 6
#define PTE_PFN_MASK  (0xFFFFFU << PTE_PFN_SHIFT)
#define PTE_XI   (1U << 30)  /* may not be executed */
#define PHYS_LIMIT (1ULL << 32) /* what an entry of 32 bits can name */

#define ROOT_SHIFT 22 /* an entry of the root is for this much: 1,024 pages */

_Static_assert(sizeof(page_entry_t) * PT_ENTRIES == PAGE_SIZE, "a table is one frame");
_Static_assert(USER_CODE_BASE == 1ULL << 30 && ARCH_USER_VADDR_MAX == 2ULL << 30,
               "trap_entry.S takes user addresses to be the second gigabyte");

page_entry_t mips_kernel_root[PT_ENTRIES] __attribute__((aligned(4096)));

static page_entry_t *table_at(uint64_t phys) {
    return arch_phys_ptr(phys);
}

/* A table as an entry of a root names it, and back. */
#define TABLE_BASE 0x80000000U
static page_entry_t table_entry(uint64_t phys) {
    return TABLE_BASE + (uint32_t)phys;
}

static uint64_t table_phys(page_entry_t entry) {
    return entry - TABLE_BASE;
}

static bool user_address(uint64_t virt_addr) {
    return virt_addr >= USER_CODE_BASE && virt_addr < ARCH_USER_VADDR_MAX;
}

/* The entry for virt_addr's page, mapped or not; 0 if there is no table for it, or if it
 * is no user address. */
static page_entry_t *entry_of(uint64_t root_phys, uint64_t virt_addr) {
    if (!user_address(virt_addr)) return 0;
    page_entry_t table = table_at(root_phys)[virt_addr >> ROOT_SHIFT];
    return table ? &table_at(table_phys(table))[virt_addr >> PAGE_SHIFT & (PT_ENTRIES - 1)] : 0;
}

uint64_t mmu_current_space(void) {
    return arch_ptr_phys(mips_root_read());
}

/* Every address space uses address-space ID 0, so another root makes every translation
 * the CPU holds stale. */
void mmu_switch_space(uint64_t root_phys) {
    mips_root_write(table_at(root_phys));
    mips_tlb_flush();
}

/* All of them, and not the one page's: the buffer has a few dozen, they are asked for
 * again one at a time, and a mapping changes seldom. */
void mmu_flush_page(uint64_t virt_addr) {
    (void)virt_addr;
    mips_tlb_flush();
}

/* Every mapping is a task's and readable, whether or not MMU_MAP_READ was said, as on the
 * other machines. One for the kernel alone is refused: an entry has no bit to say it. */
bool mmu_map_page(uint64_t root_phys, uint64_t virt_addr, uint64_t phys_addr, uint64_t map_flags) {
    if (!user_address(virt_addr) || phys_addr >= PHYS_LIMIT || !(map_flags & MMU_MAP_USER)) return false;
    page_entry_t *entry = entry_of(root_phys, virt_addr);
    if (!entry) {
        uint64_t frame = pmm_alloc_frame();
        if (!frame) return false;
        for (unsigned i = 0; i < PT_ENTRIES; i++) table_at(frame)[i] = 0;
        table_at(root_phys)[virt_addr >> ROOT_SHIFT] = table_entry(frame);
        entry = entry_of(root_phys, virt_addr);
    }
    if (*entry & PTE_V) return false;
    *entry = (uint32_t)(phys_addr >> PAGE_SHIFT) << PTE_PFN_SHIFT | PTE_V |
             (map_flags & MMU_MAP_NOCACHE ? PTE_UNCACHED : PTE_CACHED) |
             (map_flags & MMU_MAP_WRITE ? PTE_D : 0) | (map_flags & MMU_MAP_EXEC ? 0 : PTE_XI);
    /* The CPU may hold this page as one that is not there, with the page beside it. */
    if (mmu_current_space() == root_phys) mips_tlb_flush();
    return true;
}

void mmu_unmap_page(uint64_t root_phys, uint64_t virt_addr) {
    page_entry_t *entry = entry_of(root_phys, virt_addr);
    if (!entry) return;
    *entry = 0;
    if (mmu_current_space() == root_phys) mips_tlb_flush();
}

uint64_t mmu_virt_to_phys(uint64_t root_phys, uint64_t virt_addr) {
    const page_entry_t *entry = entry_of(root_phys, virt_addr);
    if (!entry || !(*entry & PTE_V)) return 0;
    return (uint64_t)((*entry & PTE_PFN_MASK) >> PTE_PFN_SHIFT) << PAGE_SHIFT | (virt_addr & (PAGE_SIZE - 1));
}

bool mmu_check_user_page(uint64_t root_phys, uint64_t virt_addr, bool require_write) {
    const page_entry_t *entry = entry_of(root_phys, virt_addr);
    page_entry_t needed = PTE_V | (require_write ? PTE_D : 0);
    return entry && (*entry & needed) == needed;
}

/* A root that maps nothing: there is nothing of the kernel's to put in it. */
uint64_t mmu_create_address_space(uint64_t kernel_root_phys) {
    (void)kernel_root_phys;
    uint64_t root_phys = pmm_alloc_frame();
    if (!root_phys) return 0;
    for (unsigned i = 0; i < PT_ENTRIES; i++) table_at(root_phys)[i] = 0;
    return root_phys;
}

void mmu_destroy_address_space(uint64_t target_root_phys, uint64_t kernel_root_phys) {
    if (!target_root_phys || target_root_phys == kernel_root_phys) return;
    const page_entry_t *root = table_at(target_root_phys);
    for (unsigned i = 0; i < PT_ENTRIES; i++)
        if (root[i]) pmm_free_frame(table_phys(root[i]));
    pmm_free_frame(target_root_phys);
}
