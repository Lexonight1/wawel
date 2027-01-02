#ifndef _ADAPTERS_PC_PC_DEVICES_H_
#define _ADAPTERS_PC_PC_DEVICES_H_

/* The devices of a PC, and of a board that has them, that capabilities name: the resource
 * of the capability a task is given for each, checked when the task uses it
 * (machine_syscall.c), and the ports that go with it. */
#define PC_KBD_IRQ_LINE       1          /* CAP_IRQ: the PS/2 keyboard */
#define PC_KBD_DATA_PORT      0x60
#define PC_KBD_STATUS_PORT    0x64
#define PC_COM1_IRQ_LINE      4          /* CAP_IRQ: the receiver of the first serial port */
#define PC_COM1_PORT          0x3F8      /* a 16550 */
#define PC_VGA_TEXT_BUFFER    0xB8000ULL /* CAP_MMIO: the VGA text buffer */
#define PC_ATA_PRIMARY_PORTS  0x1F0ULL   /* CAP_DISK: names the disk; the block layer does the I/O */

#endif /* !_ADAPTERS_PC_PC_DEVICES_H_ */
