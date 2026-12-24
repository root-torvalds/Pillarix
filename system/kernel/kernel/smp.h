#pragma once
#include <stdint.h>

void init_smp(void);
int smp_current_cpu(void);
int smp_cpu_count(void);
int smp_is_cpu_online(int cpu_id);
void smp_tlb_shootdown(uint64_t target_cr3, uint64_t start_va, uint64_t len);
void tlb_shootdown_handler_c(void);
