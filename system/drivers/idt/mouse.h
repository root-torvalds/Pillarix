#pragma once

void mouse_wait_write();
void mouse_wait_read();
void mouse_write(uint8_t data);
uint8_t mouse_read();
void init_mouse();
void mouse_handler_c();
void draw_mouse (int x, int y, int a);
int mouse_pop_event(void* out_ev);
void input_waitq_init(void);
void input_wake_all(void);
int input_has_pending(void);
int input_wait(uint64_t timeout_ms);
