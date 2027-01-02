#ifndef _ARCH_MIPS_COMMON_MALTA_H_
#define _ARCH_MIPS_COMMON_MALTA_H_

/* The MIPS Malta board: physical addresses. The board does not describe itself, so what is
 * where is written down here. Its devices are a PC's, behind a GT-64120 bridge. */
#define MALTA_IO_PORTS    0x18000000U /* the PC's I/O ports, from port 0 */
#define MALTA_PCI_ADDRESS 0x1BE00CF8U /* the bridge's two registers for PCI configuration, */
#define MALTA_PCI_DATA    0x1BE00CFCU /* used as a PC's ports 0xCF8 and 0xCFC are */

/* On a board with several CPUs: where the kernel puts the interrupt controller and the
 * power controller that go with them. The manager that places them says itself where it
 * is (CMGCRBase). */
#define MALTA_GIC         0x1BDC0000U
#define MALTA_CPC         0x1BDE0000U
#define MALTA_GIC_DEVICES 3U          /* the PC's interrupt controllers, on the line of this number */

#endif /* !_ARCH_MIPS_COMMON_MALTA_H_ */
