#pragma once

#include <stdint.h>
#include "../../kernel/kernel/spinlock.h"

extern volatile uint8_t kbd_ring_buffer[];
extern volatile int kbd_head;
extern volatile int kbd_tail;
extern spinlock_t kbd_lock;

void keyboard_handler_c(void);
