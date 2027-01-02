/* Host test of the ARM page tables, the 64-bit CPU's and, built as a program of 32 bits,
 * the 32-bit one's: what the kernel's root of the upper half
 * maps, what a task's address space holds and frees again, and which pages a task may
 * touch. Frames are host memory, which the test's stand-in for the adapter's header
 * reaches at its own addresses. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../adapters/arch/arm_common/mmu.c"

static unsigned allocated, frames_left = 1000;

uint64_t pmm_alloc_frame(void) {
    if (!frames_left) return 0;
    frames_left--;
    void *frame = aligned_alloc(PAGE_SIZE, PAGE_SIZE);
    assert(frame);
    memset(frame, 0xFF, PAGE_SIZE); /* every entry looks valid until the taker clears it */
    allocated++;
    return (uint64_t)(uintptr_t)frame;
}

void pmm_free_frame(uint64_t frame) {
    assert(frame && allocated);
    allocated--;
    free((void *)(uintptr_t)frame);
}

enum { USER = MMU_MAP_USER, R = MMU_MAP_READ, W = MMU_MAP_WRITE, X = MMU_MAP_EXEC,
       DEVICE = MMU_MAP_NOCACHE };
#define CODE  USER_CODE_BASE
#define STACK USER_STACK_VADDR
#define PHYS  0x812345000ULL /* any frame's address: the tables only record it */
/* The bits of an entry that say who may do what with the page, and what kind of memory
 * it is. */
#define RIGHTS (DESC_USER | DESC_READ_ONLY | DESC_NO_KERNEL_EXEC | DESC_NO_USER_EXEC)
#define KIND   (DESC_NORMAL | DESC_SHARED)
/* Who may not execute a page the kernel does: user mode. On a 32-bit CPU the same bit would
 * keep the kernel from it too, and user mode cannot execute what it cannot read. */
#define WIDE (sizeof(uintptr_t) == 8)
#define KERNEL_CODE (WIDE ? DESC_NO_USER_EXEC : 0)
/* An address above the half that has one inside it in its low bits. */
#define HALF_BITS (WIDE ? 39 : 31)

static uint64_t kernel; /* the kernel's own space: a lower half with nothing in it */

static uint64_t leaf_of(uint64_t space, uint64_t virt_addr) {
    uint64_t size;
    const uint64_t *leaf = find_leaf(space, virt_addr, &size);
    assert(leaf);
    return *leaf;
}

/* The kernel's root of the upper half: the devices and all of RAM in gigabyte blocks,
 * each at the index of its physical gigabyte, and no further than the half reaches. */
static void test_kernel_root(void) {
    uint64_t *root = table_at(pmm_alloc_frame());
    arm_kernel_root_init(root, 0x50000000ULL);               /* 256 MiB of RAM */
    /* Blocks, not tables: valid, bit 1 clear, born accessed, the same in every space. */
    assert((root[0] & (DESC_VALID | DESC_TABLE | DESC_ACCESSED | DESC_NOT_GLOBAL)) ==
           (DESC_VALID | DESC_ACCESSED));
    assert((root[1] & (DESC_VALID | DESC_TABLE | DESC_ACCESSED | DESC_NOT_GLOBAL)) ==
           (DESC_VALID | DESC_ACCESSED));
    assert(is_leaf(root[0], 2) && is_leaf(root[1], 2) && !is_table(root[1], 2));
    assert(entry_phys(root[0]) == 0 && entry_phys(root[1]) == ARCH_RAM_BASE);
    /* The kernel executes RAM and never its devices; user mode touches neither. */
    assert((root[1] & RIGHTS) == KERNEL_CODE && (root[1] & KIND) == KIND);
    assert((root[0] & RIGHTS) == (DESC_NO_USER_EXEC | DESC_NO_KERNEL_EXEC) && (root[0] & KIND) == 0);
    for (unsigned i = 2; i < ENTRIES; i++) assert(root[i] == 0);

    if (WIDE) {
        arm_kernel_root_init(root, 0xC0000000ULL);             /* 2 GiB of RAM */
        assert(entry_phys(root[2]) == 0x80000000ULL && root[3] == 0);
        arm_kernel_root_init(root, 0xC0000001ULL);             /* one byte into the next */
        assert(entry_phys(root[3]) == 0xC0000000ULL && root[4] == 0);
    }
    arm_kernel_root_init(root, ~0ULL);                         /* more than the half reaches */
    unsigned reach = WIDE ? 512 : 2;
    for (unsigned i = 1; i < reach; i++) assert(entry_phys(root[i]) == i * GIGABYTE && is_leaf(root[i], 2));
    for (unsigned i = reach; i < ENTRIES; i++) assert(root[i] == 0);
    arm_kernel_root_init(root, ARCH_RAM_BASE);               /* no RAM at all */
    assert(root[0] && root[1] == 0);
    pmm_free_frame((uint64_t)(uintptr_t)root);
}

static void test_task_space(void) {
    unsigned before = allocated;
    uint64_t first = mmu_create_address_space(kernel);
    uint64_t second = mmu_create_address_space(kernel);
    assert(first && second && allocated == before + 2);
    /* A task's space starts with nothing in it: the kernel is in the other half. */
    for (unsigned i = 0; i < ENTRIES; i++) assert(table_at(first)[i] == 0);
    assert(mmu_virt_to_phys(first, CODE) == 0 && !mmu_check_user_page(first, CODE, false));
    assert(mmu_virt_to_phys(first, 0x09000000ULL) == 0 && mmu_virt_to_phys(first, 0x40201234ULL) == 0);

    /* Code: read and execute. Stack: read and write. Each kind of page as asked for. */
    assert(mmu_map_page(first, CODE, PHYS, USER | R | X));
    assert(mmu_map_page(first, STACK, PHYS + PAGE_SIZE, USER | R | W));
    assert(allocated == before + 2 + 3); /* one middle table, two last tables */
    assert(mmu_virt_to_phys(first, CODE + 0x123) == PHYS + 0x123);
    assert(mmu_virt_to_phys(first, STACK + 0xFFF) == PHYS + PAGE_SIZE + 0xFFF);
    assert(mmu_check_user_page(first, CODE, false) && !mmu_check_user_page(first, CODE, true));
    assert(mmu_check_user_page(first, STACK, true) && mmu_check_user_page(first, STACK, false));
    uint64_t code = leaf_of(first, CODE), stack = leaf_of(first, STACK);
    /* Pages: valid with bit 1 set, born accessed, ordinary memory, one space's own. */
    uint64_t page = DESC_VALID | DESC_TABLE | DESC_ACCESSED | DESC_NOT_GLOBAL | KIND;
    assert((code & (page | DESC_ADDRESS)) == (page | PHYS));
    assert((stack & (page | DESC_ADDRESS)) == (page | (PHYS + PAGE_SIZE)));
    /* The kernel executes no page a task can reach, and a task none it can write unless
     * asked. */
    assert((code & RIGHTS) == (DESC_USER | DESC_READ_ONLY | DESC_NO_KERNEL_EXEC));
    assert((stack & RIGHTS) == (DESC_USER | DESC_NO_KERNEL_EXEC | DESC_NO_USER_EXEC));
    /* Shared code does not always say "read" (a task's code is bound as "user,
     * execute"): every page is readable all the same, as it is on a PC. */
    assert(mmu_map_page(first, STACK + PAGE_SIZE, PHYS, USER | W));
    assert(mmu_check_user_page(first, STACK + PAGE_SIZE, true));
    assert(mmu_map_page(first, STACK + 2 * PAGE_SIZE, PHYS, USER | X));
    assert((leaf_of(first, STACK + 2 * PAGE_SIZE) & RIGHTS) ==
           (DESC_USER | DESC_READ_ONLY | DESC_NO_KERNEL_EXEC));
    assert(mmu_map_page(first, STACK + 3 * PAGE_SIZE, PHYS, USER));
    assert(mmu_check_user_page(first, STACK + 3 * PAGE_SIZE, false) &&
           !mmu_check_user_page(first, STACK + 3 * PAGE_SIZE, true) &&
           mmu_virt_to_phys(first, STACK + 3 * PAGE_SIZE) == PHYS);
    /* A device's registers for a driver task: device memory, never executed. */
    assert(mmu_map_page(first, STACK + 4 * PAGE_SIZE, 0x0A003000ULL, USER | W | DEVICE));
    uint64_t registers = leaf_of(first, STACK + 4 * PAGE_SIZE);
    assert((registers & KIND) == 0 && entry_phys(registers) == 0x0A003000ULL);
    assert((registers & RIGHTS) == (DESC_USER | DESC_NO_KERNEL_EXEC | DESC_NO_USER_EXEC));
    /* A page the kernel maps for itself inside the user gigabyte is not a task's, and
     * only the kernel may be let execute it. */
    assert(mmu_map_page(first, CODE + PAGE_SIZE, PHYS, R | W));
    assert(!mmu_check_user_page(first, CODE + PAGE_SIZE, false));
    assert((leaf_of(first, CODE + PAGE_SIZE) & RIGHTS) == (DESC_NO_KERNEL_EXEC | DESC_NO_USER_EXEC));
    assert(mmu_map_page(first, CODE + 2 * PAGE_SIZE, PHYS, R | X));
    assert((leaf_of(first, CODE + 2 * PAGE_SIZE) & RIGHTS) == (DESC_READ_ONLY | KERNEL_CODE));

    /* The other task sees none of it. */
    assert(mmu_virt_to_phys(second, CODE) == 0 && !mmu_check_user_page(second, STACK, false));
    /* Mapped twice: refused, and the first mapping stands. */
    assert(!mmu_map_page(first, CODE, PHYS + 0x5000, USER | R));
    assert(mmu_virt_to_phys(first, CODE) == PHYS);
    /* Outside the half: refused, and nothing is allocated for it. */
    unsigned tables = allocated;
    assert(!mmu_map_page(first, 1ULL << HALF_BITS, PHYS, R) && !mmu_map_page(first, ~0ULL << 12, PHYS, R));
    assert(mmu_virt_to_phys(first, 1ULL << HALF_BITS) == 0 && !mmu_check_user_page(first, ~0ULL << 12, false));
    mmu_unmap_page(first, 1ULL << HALF_BITS);
    assert(allocated == tables);
    /* Nor is such an address the one inside the half that shares its low bits: it is
     * not found where that one is mapped, and unmapping it takes nothing away. */
    uint64_t above = (1ULL << HALF_BITS) + CODE, kernel_half = (~0ULL << HALF_BITS) + STACK;
    assert(mmu_virt_to_phys(first, above) == 0 && !mmu_check_user_page(first, above, false));
    assert(mmu_virt_to_phys(first, kernel_half) == 0 && !mmu_check_user_page(first, kernel_half, false));
    mmu_unmap_page(first, above);
    mmu_unmap_page(first, kernel_half);
    assert(mmu_virt_to_phys(first, CODE) == PHYS && mmu_virt_to_phys(first, STACK) == PHYS + PAGE_SIZE);
    /* The last address of the half is inside it. */
    assert(mmu_map_page(first, (1ULL << HALF_BITS) - PAGE_SIZE, PHYS, USER | R));
    assert(mmu_virt_to_phys(first, (1ULL << HALF_BITS) - 1) == PHYS + 0xFFF);

    /* Unmapping takes the page away and nothing else; unmapping nothing is harmless. */
    mmu_unmap_page(first, CODE);
    mmu_unmap_page(first, CODE);
    mmu_unmap_page(second, STACK);
    assert(mmu_virt_to_phys(first, CODE) == 0 && mmu_virt_to_phys(first, STACK) == PHYS + PAGE_SIZE);
    assert(mmu_map_page(first, CODE, PHYS, USER | R | X));

    /* Destroying a space frees its tables. The kernel's own space, and no space at all,
     * are left alone. */
    mmu_destroy_address_space(first, kernel);
    mmu_destroy_address_space(second, kernel);
    assert(allocated == before);
    mmu_destroy_address_space(kernel, kernel);
    mmu_destroy_address_space(0, kernel);
    assert(allocated == before);
}

/* A block where a table is expected: nothing is mapped under it, nothing above it is
 * taken for a table, and a space that holds one is destroyed without freeing memory the
 * block maps. mmu_map_page() never makes one in a task's space; a table read wrongly
 * must not turn one into a pointer. */
static void test_blocks(void) {
    unsigned before = allocated;
    uint64_t space = mmu_create_address_space(kernel);
    uint64_t gigabyte = WIDE ? 5 * GIGABYTE : 0, two_mib = 1ULL << 21;
    table_at(space)[index_at(gigabyte, 2)] = gigabyte | leaf_bits(USER | R);
    assert(mmu_virt_to_phys(space, gigabyte + 0x1234567) == gigabyte + 0x1234567);
    assert(mmu_check_user_page(space, gigabyte, false) && !mmu_check_user_page(space, gigabyte, true));
    assert(!mmu_map_page(space, gigabyte + PAGE_SIZE, PHYS, USER | R));
    mmu_unmap_page(space, gigabyte + PAGE_SIZE);
    assert(mmu_virt_to_phys(space, gigabyte + PAGE_SIZE) == gigabyte + PAGE_SIZE);

    /* A 2 MiB block in a middle table, beside a table of pages. */
    assert(mmu_map_page(space, CODE, PHYS, USER | R));
    uint64_t *middle = table_at(entry_phys(table_at(space)[index_at(CODE, 2)]));
    middle[index_at(CODE + two_mib, 1)] = (PHYS & ~(two_mib - 1)) | leaf_bits(R | W);
    assert(mmu_virt_to_phys(space, CODE + two_mib + 0x5432) == (PHYS & ~(two_mib - 1)) + 0x5432);
    assert(!mmu_check_user_page(space, CODE + two_mib, false));
    assert(!mmu_map_page(space, CODE + two_mib, PHYS, USER | R));

    /* At the last level an entry with bit 1 clear maps nothing. */
    uint64_t *last = table_at(entry_phys(middle[index_at(CODE, 1)]));
    last[index_at(CODE + PAGE_SIZE, 0)] = PHYS | DESC_VALID | DESC_ACCESSED | DESC_USER;
    assert(mmu_virt_to_phys(space, CODE + PAGE_SIZE) == 0 && !mmu_check_user_page(space, CODE + PAGE_SIZE, false));

    assert(allocated == before + 3);
    mmu_destroy_address_space(space, kernel);
    assert(allocated == before);
}

static void test_out_of_frames(void) {
    uint64_t task = mmu_create_address_space(kernel);
    assert(task);
    unsigned before = allocated;
    frames_left = 1; /* enough for the middle table, not for the last table */
    assert(!mmu_map_page(task, CODE, PHYS, USER | R));
    assert(mmu_virt_to_phys(task, CODE) == 0);
    frames_left = 0;
    assert(mmu_create_address_space(kernel) == 0);
    frames_left = 1000;
    /* The half-built path is the space's and goes with it. */
    assert(allocated == before + 1);
    mmu_destroy_address_space(task, kernel);
    assert(allocated == before - 1);
}

static void test_switching(void) {
    uint64_t task = mmu_create_address_space(kernel);
    assert(task && mmu_current_space() == 0); /* no root is loaded yet */
    mmu_switch_space(kernel);
    assert(mmu_current_space() == kernel && flushed_everything == 1);

    /* A change to the space that is loaded drops the page from the TLB; a change to
     * another space has nothing to drop. */
    flushed_pages = 0;
    assert(mmu_map_page(task, CODE, PHYS, USER | R));
    mmu_unmap_page(task, CODE);
    assert(flushed_pages == 0);
    mmu_switch_space(task);
    assert(mmu_current_space() == task && flushed_everything == 2);
    assert(mmu_map_page(task, CODE, PHYS, USER | R));
    mmu_unmap_page(task, CODE);
    mmu_flush_page(CODE);
    assert(flushed_pages == 3);
    /* The register's upper bits are not part of the root's address. */
    fake_ttbr0 |= 0xFFFFULL << 48;
    assert(mmu_current_space() == task);
    mmu_switch_space(kernel);
    mmu_destroy_address_space(task, kernel);
}

int main(void) {
    kernel = mmu_create_address_space(0);
    test_kernel_root();
    test_task_space();
    test_blocks();
    test_out_of_frames();
    test_switching();
    pmm_free_frame(kernel);
    assert(allocated == 0);
    puts("ARM page table tests passed");
    return 0;
}
