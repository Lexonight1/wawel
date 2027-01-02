/* A MIPS kernel, of either size. The machine's own linker.ld says where the CPU shows the
 * kernel RAM (KSEG0) and includes this file. The kernel runs at the addresses it is loaded
 * at as the CPU shows them, so a load address is such an address too, and the emulator
 * makes a physical one of it. */
ENTRY(_start)

PHDRS {
    rx   PT_LOAD FLAGS(5);
    rw   PT_LOAD FLAGS(6);
    urx  PT_LOAD FLAGS(5); /* the built-in user-mode drivers, mapped at 0x40000000 */
    zero PT_LOAD FLAGS(6); /* what is not in the file: .bss and the boot stack */
}

SECTIONS {
    /* 1 MiB into RAM: the firmware's tables lie below (memory_map_arch.h). */
    . = KSEG0 + 0x100000;
    _kernel_start = .;

    .text : {
        *(.text.vectors)
        *(.text.boot)
        *(.text.entry)
        *(EXCLUDE_FILE(*shell_loader.o *com1_driver.o *init_task.o *init_malta.o *console_task.o *driver_support.o) .text*)
    } :rx

    .rodata : {
        *(EXCLUDE_FILE(*shell_loader.o *com1_driver.o *init_task.o *init_malta.o *console_task.o *driver_support.o) .rodata*)
    } :rx

    . = ALIGN(4096);

    .data : {
        *(EXCLUDE_FILE(*shell_loader.o *com1_driver.o *init_task.o *init_malta.o *console_task.o *driver_support.o) .data*)
        *(.got) /* the linker makes one, and nothing here uses it */
    } :rw

    /* The built-in user-mode drivers: linked to run at the start of user addresses, and
     * loaded here, where the scheduler maps them from for each task it starts. The two
     * symbols are the kernel's own addresses of that copy. */
    . = ALIGN(4096);
    _user_phys_start = ABSOLUTE(.);

    .user_text 0x40000000 : AT(_user_phys_start) {
        *shell_loader.o(.text* .rodata*)
        *init_task.o(.text* .rodata*)
        *init_malta.o(.text* .rodata*)
        *com1_driver.o(.text* .rodata*)
        *console_task.o(.text* .rodata*)
        *driver_support.o(.text* .rodata*) /* a 32-bit machine's */
    } :urx

    . = ALIGN(4096);
    _user_phys_end = _user_phys_start + (. - 0x40000000);

    . = _user_phys_end;
    .bss : AT(ADDR(.bss)) {
        _bss_start = .;
        *(COMMON)
        *(EXCLUDE_FILE(*shell_loader.o *com1_driver.o *init_task.o *init_malta.o *console_task.o *driver_support.o) .bss*)
        _bss_end = .;
    } :zero

    /* The built-in drivers run from .user_text alone. Writable globals of their own
     * would sit in memory only the kernel can reach and fault on first use. */
    .user_rw : {
        *shell_loader.o(.data* .bss*)
        *init_task.o(.data* .bss*)
        *init_malta.o(.data* .bss*)
        *com1_driver.o(.data* .bss*)
        *console_task.o(.data* .bss*)
        *driver_support.o(.data* .bss*)
    } :zero
    ASSERT(SIZEOF(.user_rw) == 0, "Built-in user-mode drivers must not have writable globals")

    /* Outside .bss: kmain() clears .bss while it stands on this stack. */
    .boot_stack (NOLOAD) : {
        *(.boot_stack)
    } :zero

    . = ALIGN(4096);
    _kernel_end = .;

    /DISCARD/ : { *(.eh_frame .eh_frame.* .comment .note.* .pdr .mdebug* .reginfo .MIPS.*) }
}
