/* Host test of the MIPS page tables: what a task's address space holds and frees again,
 * which pages a task may touch, and what the CPU is given for an address. The last is the
 * part trap_entry.S does; refill() below follows the tables as those instructions do, by
 * the numbers in them, so that the two cannot come to differ in what an entry means. */
#include <stdio.h>
#include <string.h>
#include "../adapters/arch/mips_common/mmu.c"

static unsigned allocated, frames_left = TEST_FRAMES;
static bool taken[TEST_FRAMES];

uint64_t pmm_alloc_frame(void) {
    if (!frames_left) return 0;
    for (unsigned i = 0; i < TEST_FRAMES; i++) {
        if (taken[i]) continue;
        taken[i] = true;
        frames_left--;
        allocated++;
        memset(&test_ram[i * PAGE_SIZE], 0xFF, PAGE_SIZE); /* every entry looks valid until the taker clears it */
        return ARCH_RAM_BASE + (uint64_t)i * PAGE_SIZE;
    }
    return 0;
}

void pmm_free_frame(uint64_t frame) {
    uint64_t i = (frame - ARCH_RAM_BASE) / PAGE_SIZE;
    assert(frame % PAGE_SIZE == 0 && i < TEST_FRAMES && taken[i]);
    taken[i] = false;
    frames_left++;
    allocated--;
}

enum { USER = MMU_MAP_USER, R = MMU_MAP_READ, W = MMU_MAP_WRITE, X = MMU_MAP_EXEC };
#define CODE  USER_CODE_BASE
#define STACK USER_STACK_VADDR
#define PHYS  0x0ABCD000ULL

/* What the refill vector puts in the translation buffer for an address: the entry of its
 * page, and through `other` that of the page beside it. False if it goes to the kernel. */
static bool refill(uint64_t space, uint64_t address, uint32_t *own, uint32_t *other) {
    if ((address >> 30 ^ 1) != 0) return false;
    uint32_t table = ((const uint32_t *)arch_phys_ptr(space))[(uint32_t)address >> 22];
    if (!table) return false;
    assert(table >= 0x80000000U && table % PAGE_SIZE == 0); /* an address the CPU shows RAM at */
    const uint32_t *pair = (const uint32_t *)arch_phys_ptr(table - 0x80000000U) + ((uint32_t)address >> 13 & 511) * 2;
    *own = pair[address >> 12 & 1];
    *other = pair[~address >> 12 & 1];
    return true;
}

static uint32_t entry_for(uint64_t space, uint64_t address) {
    uint32_t own, other;
    assert(refill(space, address, &own, &other));
    return own;
}

static void test_entries(void) {
    uint64_t space = mmu_create_address_space(0);
    uint32_t own, other;
    assert(space && allocated == 1);
    assert(!refill(space, CODE, &own, &other) && mmu_virt_to_phys(space, CODE) == 0);

    /* EntryLo as the architecture has it: V is bit 1, D bit 2, the cache's attribute bits 3
     * to 5 (5: coherent, 2: uncached), the page's number from bit 6, XI bit 30, RI bit 31. */
    const uint32_t number = (uint32_t)(PHYS >> 12) << 6;
    assert(mmu_map_page(space, CODE, PHYS, USER | R | X));
    assert(entry_for(space, CODE) == (number | 5U << 3 | 2U));
    assert(mmu_map_page(space, STACK, PHYS, USER | R | W));
    assert(entry_for(space, STACK) == (1U << 30 | number | 5U << 3 | 4U | 2U));
    assert(mmu_map_page(space, STACK + PAGE_SIZE, 0x18000000ULL, USER | R | W | MMU_MAP_NOCACHE));
    assert(entry_for(space, STACK + PAGE_SIZE) == (1U << 30 | (0x18000U << 6) | 2U << 3 | 4U | 2U));
    /* Every mapping is readable; "user, execute" is how shared code maps a task's code. */
    assert(mmu_map_page(space, STACK + 2 * PAGE_SIZE, PHYS, USER | X));
    assert(entry_for(space, STACK + 2 * PAGE_SIZE) == (number | 5U << 3 | 2U));
    assert(mmu_map_page(space, STACK + 3 * PAGE_SIZE, PHYS, USER));
    assert(entry_for(space, STACK + 3 * PAGE_SIZE) == (1U << 30 | number | 5U << 3 | 2U));
    /* The highest page an entry can name, and none above. */
    assert(mmu_map_page(space, STACK + 4 * PAGE_SIZE, 0xFFFFF000ULL, USER));
    assert(mmu_virt_to_phys(space, STACK + 4 * PAGE_SIZE + 5) == 0xFFFFF005ULL);
    assert(!mmu_map_page(space, STACK + 5 * PAGE_SIZE, 1ULL << 32, USER));

    /* The page beside a mapped one goes into the buffer with it, as one that is not there. */
    assert(refill(space, CODE, &own, &other) && own && !other);
    assert(refill(space, CODE + PAGE_SIZE, &own, &other) && !own && other);
    /* All the other pages of a table are not there either, to its last entry. */
    for (uint64_t page = CODE + PAGE_SIZE; page < CODE + PT_ENTRIES * PAGE_SIZE; page += PAGE_SIZE)
        assert(entry_for(space, page) == 0 && mmu_virt_to_phys(space, page) == 0);
    mmu_destroy_address_space(space, 0);
    assert(allocated == 0);
}

static void test_tasks(void) {
    uint64_t first = mmu_create_address_space(0), second = mmu_create_address_space(0);
    assert(first && second && allocated == 2);
    assert(mmu_map_page(first, CODE, PHYS, USER | R | X) && mmu_map_page(first, STACK, PHYS + PAGE_SIZE, USER | R | W));
    assert(allocated == 4); /* a table for each */
    assert(mmu_virt_to_phys(first, CODE + 0x123) == PHYS + 0x123);
    assert(mmu_virt_to_phys(first, STACK + 0xFFF) == PHYS + PAGE_SIZE + 0xFFF);
    assert(mmu_check_user_page(first, CODE, false) && !mmu_check_user_page(first, CODE, true));
    assert(mmu_check_user_page(first, STACK, false) && mmu_check_user_page(first, STACK, true));
    assert(!mmu_check_user_page(first, CODE + PAGE_SIZE, false));
    assert(!mmu_check_user_page(second, CODE, false) && mmu_virt_to_phys(second, STACK) == 0);

    /* Mapped twice: refused, and the first mapping stands. */
    assert(!mmu_map_page(first, CODE, PHYS + 0x5000, USER | R));
    assert(mmu_virt_to_phys(first, CODE) == PHYS);
    /* For the kernel alone: there is no such page here. */
    assert(!mmu_map_page(first, CODE + PAGE_SIZE, PHYS, R | W) && !mmu_check_user_page(first, CODE + PAGE_SIZE, false));

    /* The first and the last page a task can have. Anything else is refused, and no table is
     * made for it, and it is not taken for the page inside that shares its low bits. */
    const uint64_t last = ARCH_USER_VADDR_MAX - PAGE_SIZE;
    assert(mmu_map_page(first, last, PHYS, USER | R) && mmu_virt_to_phys(first, last) == PHYS);
    assert(allocated == 5);
    const uint64_t outside[] = {0, CODE - PAGE_SIZE, ARCH_USER_VADDR_MAX, 0xFFFFF000ULL, (1ULL << 32) + CODE,
                                (1ULL << 40) + STACK, 0xFFFFFFFF00000000ULL + CODE, ~0ULL << 12};
    for (unsigned i = 0; i < sizeof(outside) / sizeof(outside[0]); i++) {
        uint32_t own, other;
        assert(!mmu_map_page(first, outside[i], PHYS, USER | R));
        assert(mmu_virt_to_phys(first, outside[i]) == 0 && !mmu_check_user_page(first, outside[i], false));
        assert(!refill(first, outside[i], &own, &other));
        mmu_unmap_page(first, outside[i]);
    }
    assert(allocated == 5);
    assert(mmu_virt_to_phys(first, CODE) == PHYS && mmu_virt_to_phys(first, STACK) == PHYS + PAGE_SIZE);

    /* Unmapping takes the page away and nothing else; unmapping nothing is harmless. */
    mmu_unmap_page(first, CODE);
    mmu_unmap_page(first, CODE);
    mmu_unmap_page(second, STACK);
    assert(mmu_virt_to_phys(first, CODE) == 0 && entry_for(first, CODE) == 0);
    assert(mmu_virt_to_phys(first, CODE + 0x123) == 0); /* and no place within it is anywhere */
    assert(mmu_virt_to_phys(first, STACK) == PHYS + PAGE_SIZE && mmu_map_page(first, CODE, PHYS, USER | R | X));

    /* Destroying a space frees its tables; the kernel's, and none, are left alone. */
    mmu_destroy_address_space(first, second);
    assert(allocated == 1);
    mmu_destroy_address_space(second, second);
    mmu_destroy_address_space(0, second);
    assert(allocated == 1);
    mmu_destroy_address_space(second, 0);
    assert(allocated == 0);
}

/* The CPU forgets what it holds when the tables it holds it from change, and only then. */
static void test_flushes(void) {
    uint64_t first = mmu_create_address_space(0), second = mmu_create_address_space(0);
    flushes = 0;
    mmu_switch_space(first);
    assert(flushes == 1 && mmu_current_space() == first && root_register == arch_phys_ptr(first));
    assert(mmu_map_page(second, CODE, PHYS, USER) && flushes == 1);
    mmu_unmap_page(second, CODE);
    assert(flushes == 1);
    /* A page that appears beside one the CPU holds, which it holds as not there. */
    assert(mmu_map_page(first, CODE, PHYS, USER) && flushes == 2);
    assert(mmu_map_page(first, CODE + PAGE_SIZE, PHYS, USER) && flushes == 3);
    mmu_unmap_page(first, CODE);
    assert(flushes == 4);
    mmu_flush_page(CODE);
    assert(flushes == 5);
    mmu_switch_space(second);
    assert(flushes == 6 && mmu_current_space() == second);
    mmu_destroy_address_space(first, 0);
    mmu_destroy_address_space(second, 0);
}

/* With no frame left: a space is not made, and a page whose table cannot be made is
 * refused, with nothing changed. */
static void test_no_frames(void) {
    uint64_t space = mmu_create_address_space(0);
    unsigned left = frames_left;
    frames_left = 0;
    assert(mmu_create_address_space(0) == 0);
    assert(!mmu_map_page(space, CODE, PHYS, USER | R) && mmu_virt_to_phys(space, CODE) == 0);
    frames_left = left;
    assert(mmu_map_page(space, CODE, PHYS, USER | R));
    mmu_destroy_address_space(space, 0);
    assert(allocated == 0);
}

int main(void) {
    test_entries();
    test_tasks();
    test_flushes();
    test_no_frames();
    for (unsigned i = 0; i < PT_ENTRIES; i++) assert(mips_kernel_root[i] == 0);
    printf("MIPS page table test passed\n");
    return 0;
}
