#pragma once

#include "../../../include/uapi/syscall.h"

typedef px_plx_header_t PlxHeader;

int64_t  syscall_dispatch(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3);
void     sys_out_begin(int x, int y);
int      sys_out_lines(void);

int      user_ptr_ok(uint64_t ptr, uint64_t len);
int      user_ptr_ok_write(uint64_t ptr, uint64_t len);
int      copy_from_user_safe(void* kdst, uint64_t uptr, uint64_t len);
int      copy_from_user_cr3_safe(uint64_t expected_cr3, void* kdst, uint64_t uptr, uint64_t len);
int      copy_to_user_safe(uint64_t uptr, const void* ksrc, uint64_t len);
int      px_run(const char* name, int x, int y);
int      px_run_mode(const char* name, int x, int y, int background);
int      px_spawn(const char* name);
int      px_spawn_args(const char* name, const char* args);
uint64_t px_wait(int tid);
int      vm_map_user(void* addr, uint64_t len, int exec);
int      vm_unmap_range(uint64_t addr, uint64_t len);
int      vm_map_mmio_user(uint64_t phys_addr, uint64_t len);
uint64_t vm_virt_to_phys(uint64_t va);
int      px_spawn_from_memory(const char* name, const uint8_t* raw, int raw_len, const char* args);

int kbd_wait_char(void);
