#ifndef _ADAPTERS_PC_I8259_H_
#define _ADAPTERS_PC_I8259_H_

#include <stdbool.h>
#include <stdint.h>

#define IRQ_BASE_VECTOR 32

void pic_init(void);
void pic_send_eoi(uint8_t irq);
/* Mask or unmask one line (0..15) at its controller. */
void pic_set_masked(uint8_t irq, bool masked);

#endif /* !_ADAPTERS_PC_I8259_H_ */
