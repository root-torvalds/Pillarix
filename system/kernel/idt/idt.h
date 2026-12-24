#pragma once

#include <stdint.h>

#define TLB_SHOOTDOWN_VECTOR 0xF0

struct IDTPointer {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

void init_ioapic(void);
void init_idt(void);
void load_idt_ap(void);
