#include "mmu.h"
#include "memory_map.h"
#include "paging.h"
#include "pmm.h"
#include "ttbr.h"

/* Page tables of 4 KiB pages, three levels of them, for both sizes of ARM: the 64-bit CPU's
 * format (the Arm Architecture Reference Manual, "The VMSAv8-64 translation table format")
 * and the 32-bit one's "Long-descriptor translation table format" have the same entries but
 * for what one bit means (DESC_NO_USER_EXEC below). What differs besides is the root: 512
 * entries for the 39 bits of address of a half in 64 bits; in 32, where a half is 2 GiB,
 * two, in a frame of its own all the same. The levels are counted here as in the RISC-V
 * file, 2 for the root down to 0 (the manual calls them 1, 2 and 3). An entry of the root or the middle level points at the next
 * table if its bit 1 is set and maps a block (a gigabyte, 2 MiB) if it is clear; at the
 * last level bit 1 must be set, and the entry maps a page. The registers are called by
 * their 64-bit names here.
 *
 * There are two roots at any time. The upper half of the address space is the kernel's
 * (TTBR1_EL1): the devices and RAM, a gigabyte block each, made once by
 * arm_kernel_root_init() and never changed. The lower half (TTBR0_EL1) is an
 * address space in the sense of the port: a task's pages, 4 KiB each, and nothing of
 * the kernel's. The kernel's own space is a lower half with nothing in it. So a new
 * space starts empty, and destroying one frees every table under it: none is shared. */
#define DESC_VALID          (1ULL << 0)
#define DESC_TABLE          (1ULL << 1)   /* at the last level: a page */
#define DESC_NORMAL         (1ULL << 2)   /* memory attribute 1 of MAIR_EL1: ordinary, cached
                                           * memory; attribute 0, without the bit, is a device */
#define DESC_USER           (1ULL << 6)   /* user mode may read it, and write it unless: */
#define DESC_READ_ONLY      (1ULL << 7)
#define DESC_SHARED         (3ULL << 8)   /* inner shareable: every CPU sees the same memory */
#define DESC_ACCESSED       (1ULL << 10)
#define DESC_NOT_GLOBAL     (1ULL << 11)  /* belongs to one address space */
#define DESC_NO_KERNEL_EXEC (1ULL << 53)
#define DESC_NO_USER_EXEC   (1ULL << 54)  /* in 32 bits: nobody executes it, the kernel included */
#define DESC_ADDRESS        0x0000FFFFFFFFF000ULL

#define ENTRIES    512U
#define GIGABYTE   0x40000000ULL
#define HALF_LIMIT (1ULL << ARM_ADDRESS_BITS) /* each half of the address space */

static uint64_t entry_phys(uint64_t entry) {
    return entry & DESC_ADDRESS;
}

static uint64_t *table_at(uint64_t phys) {
    return arch_phys_ptr(phys);
}

/* Index into the table of `level` (2 is the root) for a virtual address. */
static unsigned index_at(uint64_t virt_addr, unsigned level) {
    return (virt_addr >> (PAGE_SHIFT + 9 * level)) & (ENTRIES - 1);
}

/* Does this entry of a table of `level` map memory itself: a block, or a page? */
static bool is_leaf(uint64_t entry, unsigned level) {
    return (entry & DESC_VALID) && (level == 0) == !!(entry & DESC_TABLE);
}

/* Does it point at the next table? At the last level nothing does. */
static bool is_table(uint64_t entry, unsigned level) {
    return (entry & DESC_VALID) && level > 0 && (entry & DESC_TABLE);
}

/* The CPU faults on an entry whose accessed bit is clear and expects the kernel to set
 * it. This kernel does not track access, so every mapping is born accessed. */
static uint64_t leaf_bits(uint64_t map_flags) {
    uint64_t bits = DESC_VALID | DESC_ACCESSED;
    /* A device's registers are not cached, gathered or reordered. */
    if (!(map_flags & MMU_MAP_NOCACHE)) bits |= DESC_NORMAL | DESC_SHARED;
    if (!(map_flags & MMU_MAP_WRITE)) bits |= DESC_READ_ONLY;
    /* A page is executed by user mode or by the kernel, never by both, and by neither
     * unless asked. Every page is readable, whether or not MMU_MAP_READ was said: there
     * is no bit that would take reading away from a page user mode may execute. */
    if (map_flags & MMU_MAP_USER) {
        bits |= DESC_USER | DESC_NO_KERNEL_EXEC;
        if (!(map_flags & MMU_MAP_EXEC)) bits |= DESC_NO_USER_EXEC;
    } else {
        bits |= (map_flags & MMU_MAP_EXEC) ? ARM_KERNEL_CODE : DESC_NO_USER_EXEC | DESC_NO_KERNEL_EXEC;
    }
    return bits;
}

/* An entry of a table that may be in use is written with one store: the CPU reads tables
 * whenever it likes, and would take half an entry for a whole one. */
static void write_entry(uint64_t *entry, uint64_t value) {
    *(volatile uint64_t *)entry = value;
}

/* The table an entry points at, made first if `create`. 0 if there is none, if the
 * entry maps a block (a larger page already covers the address), or if no frame is left. */
static uint64_t *next_table(uint64_t *table, unsigned index, unsigned level, bool create) {
    uint64_t entry = table[index];
    if (entry & DESC_VALID) return is_table(entry, level) ? table_at(entry_phys(entry)) : 0;
    if (!create) return 0;

    uint64_t frame = pmm_alloc_frame();
    if (!frame) return 0;
    uint64_t *next = table_at(frame);
    for (unsigned i = 0; i < ENTRIES; i++) next[i] = 0;
    write_entry(&table[index], frame | DESC_VALID | DESC_TABLE);
    return next;
}

/* The entry that maps virt_addr in the lower half whose root is at root_phys, at
 * whatever level, and the size of what it maps; 0 if nothing does. */
static const uint64_t *find_leaf(uint64_t root_phys, uint64_t virt_addr, uint64_t *page_size) {
    if (virt_addr >= HALF_LIMIT) return 0;
    const uint64_t *table = table_at(root_phys);
    for (unsigned level = 2;; level--) {
        const uint64_t *entry = &table[index_at(virt_addr, level)];
        if (is_leaf(*entry, level)) {
            *page_size = 1ULL << (PAGE_SHIFT + 9 * level);
            return entry;
        }
        if (!is_table(*entry, level)) return 0;
        table = table_at(entry_phys(*entry));
    }
}

void arm_kernel_root_init(uint64_t *root, uint64_t ram_end) {
    for (unsigned i = 0; i < ENTRIES; i++) root[i] = 0;
    /* The machine's devices, below RAM: read and write, never execute. */
    root[0] = leaf_bits(MMU_MAP_READ | MMU_MAP_WRITE | MMU_MAP_NOCACHE);
    /* RAM, which the kernel runs from: every gigabyte that holds any, as far as the
     * upper half reaches. */
    if (ram_end > HALF_LIMIT) ram_end = HALF_LIMIT;
    for (uint64_t base = ARCH_RAM_BASE; base < ram_end; base += GIGABYTE)
        root[index_at(base, 2)] = base | leaf_bits(MMU_MAP_READ | MMU_MAP_WRITE | MMU_MAP_EXEC);
}
_Static_assert(ARCH_RAM_BASE % GIGABYTE == 0 && ARCH_RAM_LIMIT <= HALF_LIMIT,
               "RAM is mapped in whole gigabytes, and the window lies within the upper half");

uint64_t mmu_current_space(void) {
    return arch_read_ttbr0() & DESC_ADDRESS;
}

void mmu_switch_space(uint64_t root_phys) {
    arch_write_ttbr0(root_phys);
}

void mmu_flush_page(uint64_t virt_addr) {
    arch_flush_page(virt_addr);
}

bool mmu_map_page(uint64_t root_phys, uint64_t virt_addr, uint64_t phys_addr, uint64_t map_flags) {
    if (virt_addr >= HALF_LIMIT) return false;
    uint64_t *table = table_at(root_phys);
    for (unsigned level = 2; level > 0; level--) {
        table = next_table(table, index_at(virt_addr, level), level, true);
        if (!table) return false;
    }
    uint64_t *entry = &table[index_at(virt_addr, 0)];
    if (*entry & DESC_VALID) return false;
    write_entry(entry, (phys_addr & DESC_ADDRESS) | leaf_bits(map_flags) | DESC_TABLE | DESC_NOT_GLOBAL);
    if (mmu_current_space() == root_phys) arch_flush_page(virt_addr);
    return true;
}

void mmu_unmap_page(uint64_t root_phys, uint64_t virt_addr) {
    if (virt_addr >= HALF_LIMIT) return;
    uint64_t *table = table_at(root_phys);
    for (unsigned level = 2; level > 0; level--) {
        table = next_table(table, index_at(virt_addr, level), level, false);
        if (!table) return;
    }
    write_entry(&table[index_at(virt_addr, 0)], 0);
    if (mmu_current_space() == root_phys) arch_flush_page(virt_addr);
}

uint64_t mmu_virt_to_phys(uint64_t root_phys, uint64_t virt_addr) {
    uint64_t page_size;
    const uint64_t *leaf = find_leaf(root_phys, virt_addr, &page_size);
    return leaf ? (entry_phys(*leaf) & ~(page_size - 1)) | (virt_addr & (page_size - 1)) : 0;
}

bool mmu_check_user_page(uint64_t root_phys, uint64_t virt_addr, bool require_write) {
    uint64_t page_size;
    const uint64_t *leaf = find_leaf(root_phys, virt_addr, &page_size);
    return leaf && (*leaf & DESC_USER) && !(require_write && (*leaf & DESC_READ_ONLY));
}

/* A task's space shares nothing with the kernel's, which is in the other half and has
 * its own root: it starts empty. */
uint64_t mmu_create_address_space(uint64_t kernel_root_phys) {
    (void)kernel_root_phys;
    uint64_t root_phys = pmm_alloc_frame();
    if (!root_phys) return 0;
    uint64_t *root = table_at(root_phys);
    for (unsigned i = 0; i < ENTRIES; i++) root[i] = 0;
    return root_phys;
}

void mmu_destroy_address_space(uint64_t target_root_phys, uint64_t kernel_root_phys) {
    if (!target_root_phys || target_root_phys == kernel_root_phys) return;
    const uint64_t *root = table_at(target_root_phys);

    for (unsigned i = 0; i < ENTRIES; i++) {
        if (!is_table(root[i], 2)) continue;
        const uint64_t *middle = table_at(entry_phys(root[i]));
        for (unsigned j = 0; j < ENTRIES; j++)
            if (is_table(middle[j], 1)) pmm_free_frame(entry_phys(middle[j]));
        pmm_free_frame(entry_phys(root[i]));
    }
    pmm_free_frame(target_root_phys);
}
