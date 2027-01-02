/* An ARM kernel, of either size. The machine's own linker.ld says KERNEL_OFFSET and
 * includes this file. The kernel runs in the upper half of the address space, at its load
 * address plus KERNEL_OFFSET, and is loaded 2 MiB into RAM (size_arch.h says why). The
 * emulator's loader puts each segment at its load address and jumps to the entry, with
 * paging off: so the entry is a load address, and boot_entry.S runs there until it has turned
 * paging on. */
ENTRY(_start_load)

PHDRS {
    rx   PT_LOAD FLAGS(5);
    rw   PT_LOAD FLAGS(6);
    urx  PT_LOAD FLAGS(5); /* the built-in user-mode drivers, mapped at 0x40000000 */
    zero PT_LOAD FLAGS(6); /* memory with nothing in the file, apart from the writable data: in
                            * one segment with it, LLVM's linker counts the drivers' bytes,
                            * which lie between, as that segment's too */
}

SECTIONS {
    . = KERNEL_OFFSET + 0x40200000;
    _kernel_start = .;

    .text : AT(ADDR(.text) - KERNEL_OFFSET) {
        *(.text.boot)
        *(.text.entry)
        *(EXCLUDE_FILE(*shell_loader.o *pl011_driver.o *virtio_kbd_driver.o *virtio_gpu_driver.o *init_task.o *init_arm_virt.o *console_task.o *driver_support.o) .text*)
    } :rx

    .rodata : AT(ADDR(.rodata) - KERNEL_OFFSET) {
        *(EXCLUDE_FILE(*shell_loader.o *pl011_driver.o *virtio_kbd_driver.o *virtio_gpu_driver.o *init_task.o *init_arm_virt.o *console_task.o *driver_support.o) .rodata*)
    } :rx

    . = ALIGN(4096);

    .data : AT(ADDR(.data) - KERNEL_OFFSET) {
        *(EXCLUDE_FILE(*shell_loader.o *pl011_driver.o *virtio_kbd_driver.o *virtio_gpu_driver.o *init_task.o *init_arm_virt.o *console_task.o *driver_support.o) .data*)
    } :rw

    /* The built-in user-mode drivers: linked to run at the start of user addresses, and
     * loaded here, where the scheduler maps them from for each task it starts. The two
     * symbols are the kernel's own addresses of that copy, in the upper half like the
     * rest of its image. */
    . = ALIGN(4096);
    _user_phys_start = ABSOLUTE(.);

    .user_text 0x40000000 : AT(_user_phys_start - KERNEL_OFFSET) {
        *shell_loader.o(.text* .rodata*)
        *init_task.o(.text* .rodata*)
        *init_arm_virt.o(.text* .rodata*)
        *pl011_driver.o(.text* .rodata*)
        *virtio_kbd_driver.o(.text* .rodata*)
        *virtio_gpu_driver.o(.text* .rodata*)
        *console_task.o(.text* .rodata*)
        *driver_support.o(.text* .rodata*)
    } :urx

    . = ALIGN(4096);
    _user_phys_end = _user_phys_start + (. - 0x40000000);

    . = _user_phys_end;
    .bss : AT(ADDR(.bss) - KERNEL_OFFSET) {
        _bss_start = .;
        *(COMMON)
        *(EXCLUDE_FILE(*shell_loader.o *pl011_driver.o *virtio_kbd_driver.o *virtio_gpu_driver.o *init_task.o *init_arm_virt.o *console_task.o *driver_support.o) .bss*)
        _bss_end = .;
    } :zero

    /* The built-in drivers run from .user_text alone. Writable globals of their own
     * would sit in memory only the kernel can reach and fault on first use. */
    .user_rw : {
        *shell_loader.o(.data* .bss*)
        *init_task.o(.data* .bss*)
        *init_arm_virt.o(.data* .bss*)
        *pl011_driver.o(.data* .bss*)
        *virtio_kbd_driver.o(.data* .bss*)
        *virtio_gpu_driver.o(.data* .bss*)
        *console_task.o(.data* .bss*)
        *driver_support.o(.data* .bss*)
    } :rw
    ASSERT(SIZEOF(.user_rw) == 0, "Built-in user-mode drivers must not have writable globals")

    /* Outside .bss: kmain() clears .bss while it stands on this stack and while the CPU
     * translates addresses through these tables. */
    .boot_tables (NOLOAD) : ALIGN(4096) {
        *(.boot_tables)
    } :zero
    .boot_stack (NOLOAD) : {
        *(.boot_stack)
    } :zero

    . = ALIGN(4096);
    _kernel_end = .;

    _start_load = _start - KERNEL_OFFSET;

    /DISCARD/ : { *(.eh_frame .eh_frame.* .comment .note.* .ARM.*) }
}
