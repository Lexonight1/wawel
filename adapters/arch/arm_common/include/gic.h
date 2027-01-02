#ifndef _ARCH_ARM_COMMON_GIC_H_
#define _ARCH_ARM_COMMON_GIC_H_

#include <stdbool.h>
#include <stdint.h>

/* The machine's interrupt controller (the Arm Generic Interrupt Controller, version 2).
 * A line that is level-sensitive stays raised until its device is served. Most drivers
 * are tasks: a line that has interrupted is then held back, which here means disabled
 * at the controller, until the driver says it is done (SYS_IRQ_DONE). The boot disk's
 * driver and the timer are in the kernel and are served before the trap returns. */

/* Find the controller in the device tree and let it interrupt this CPU, the boot CPU.
 * False if the tree has none this kernel can use; then nothing interrupts, the timer
 * included, and no other CPU is started. */
bool arm_gic_init(void);
/* Let the controller interrupt the CPU this is called on, and let other CPUs call it.
 * This CPU as the controller names it, one bit; 0 if there is no controller. */
uint32_t arm_gic_cpu_init(void);
/* Call the CPU the controller names `cpu_mask`, with one of the sixteen numbers a call
 * can carry. */
void arm_gic_call(uint32_t cpu_mask, uint32_t number);
/* Was the interrupt taken another CPU's call? Then *number is the number it carried. */
bool arm_gic_called(uint32_t taken, uint32_t *number);
/* Hold line `line` back until arch_irq_line_open() (ports/outbound/devices.h) or
 * machine_line_served() (machine_tree.h) lets it through again. */
void arm_gic_disable(uint32_t line);
/* The interrupt this CPU has just taken, as the controller names it: pass it to
 * arm_gic_line() for the line, and back to arm_gic_served(). */
uint32_t arm_gic_take(void);
/* The line of a taken interrupt; 0 if the controller had none to give, or if it was
 * another CPU's call, which is not a line. */
uint32_t arm_gic_line(uint32_t taken);
/* The kernel is done with the interrupt it took. */
void arm_gic_served(uint32_t taken);

/* The line the CPU's own timer raises (the virtual timer of the tree's
 * "arm,armv8-timer" or "arm,armv7-timer" node); 0 if the tree does not say. */
uint32_t arm_timer_line(void);

#endif /* !_ARCH_ARM_COMMON_GIC_H_ */
