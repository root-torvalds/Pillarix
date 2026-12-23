#include <stdint.h>
#include "../../kernel/kernel/kernel.h"

extern volatile int has_keyboard_event;
extern volatile int has_mouse_event;
extern volatile uint8_t last_scancode;

volatile int mouse_buttons = 0;
volatile int mouse_click_event = 0;
volatile int mouse_wheel = 0;
volatile int mouse_left_clicks = 0;

static spinlock_t mouse_lock = SPINLOCK_INIT;

typedef struct __attribute__((packed)) {
    uint32_t type;    /* 1=нажатие, 2=отпускание, 3=движение, 5=колесо */
    uint32_t buttons;
    int32_t  x;
    int32_t  y;
    int32_t  wheel;
    uint32_t tick;
} mouse_ev_t;

#define MOUSE_EV_CAP 64
static mouse_ev_t mouse_ev_ring[MOUSE_EV_CAP];
static volatile int mouse_ev_head = 0;
static volatile int mouse_ev_tail = 0;

static void mouse_push_ev_locked(uint32_t type, uint32_t btns, int32_t x, int32_t y, int32_t wheel, uint32_t tick) {
    if (type == 3 && mouse_ev_head != mouse_ev_tail) {
        int last = (mouse_ev_head - 1 + MOUSE_EV_CAP) % MOUSE_EV_CAP;
        if (mouse_ev_ring[last].type == 3 && mouse_ev_ring[last].buttons == btns) {
            mouse_ev_ring[last].x = x;
            mouse_ev_ring[last].y = y;
            mouse_ev_ring[last].tick = tick;
            return;
        }
    }
    int next = (mouse_ev_head + 1) % MOUSE_EV_CAP;
    if (next == mouse_ev_tail) {
        /* Если очередь полна, выбрасываем самое старое MOVE или самое старое событие */
        mouse_ev_tail = (mouse_ev_tail + 1) % MOUSE_EV_CAP;
    }
    mouse_ev_ring[mouse_ev_head].type = type;
    mouse_ev_ring[mouse_ev_head].buttons = btns;
    mouse_ev_ring[mouse_ev_head].x = x;
    mouse_ev_ring[mouse_ev_head].y = y;
    mouse_ev_ring[mouse_ev_head].wheel = wheel;
    mouse_ev_ring[mouse_ev_head].tick = tick;
    mouse_ev_head = next;
}

int mouse_pop_event(void* out_ev) {
    if (!out_ev) return 0;
    uint64_t flags = spin_lock_irqsave(&mouse_lock);
    if (mouse_ev_head == mouse_ev_tail) {
        spin_unlock_irqrestore(&mouse_lock, flags);
        return 0;
    }
    *(mouse_ev_t*)out_ev = mouse_ev_ring[mouse_ev_tail];
    mouse_ev_tail = (mouse_ev_tail + 1) % MOUSE_EV_CAP;
    spin_unlock_irqrestore(&mouse_lock, flags);
    return 1;
}
static int mouse_has_wheel = 0;

int mouse_last_x = 512;
int mouse_last_y = 384;
int mouse_cycle = 0;
int mouse_x = 512;
int mouse_y = 384;

uint8_t mouse_bytes[4];

void mouse_wait_write() {
    volatile uint32_t timeout = 1000000;
    while ((inb(0x64) & 2) != 0 && --timeout) {
        io_wait();
    }
}

void mouse_wait_read() {
    volatile uint32_t timeout = 1000000;
    while ((inb(0x64) & 1) == 0 && --timeout) {
        io_wait();
    }
}

void mouse_write(uint8_t data) {
    mouse_wait_write();
    outb(0x64, 0xD4);
    mouse_wait_write();
    outb(0x60, data);
}

uint8_t mouse_read() {
    mouse_wait_read();
    return inb(0x60);
}

void init_mouse() {
    uint8_t init_status = inb(0x64);
    if (init_status == 0xFF) return;

    volatile uint32_t clean = 1000;
    while ((inb(0x64) & 1) && --clean) {
        inb(0x60);
        io_wait();
    }

    mouse_wait_write(); outb(0x64, 0xA8);
    mouse_wait_write(); outb(0x64, 0x20);
    mouse_wait_read();
    uint8_t comp_status = inb(0x60);

    comp_status |= 0x02;
    comp_status &= ~0x20;

    mouse_wait_write(); outb(0x64, 0x60);
    mouse_wait_write(); outb(0x60, comp_status);

    mouse_write(0xF6); mouse_read();

    /* Очищаем буфер перед согласованием IntelliMouse */
    clean = 1000;
    while ((inb(0x64) & 1) && --clean) {
        inb(0x60);
        io_wait();
    }

    /* Включаем IntelliMouse (4-байтовые пакеты с колесом прокрутки) */
    mouse_write(0xF3); mouse_read(); mouse_write(200); mouse_read();
    mouse_write(0xF3); mouse_read(); mouse_write(100); mouse_read();
    mouse_write(0xF3); mouse_read(); mouse_write(80);  mouse_read();
    mouse_write(0xF2);
    uint8_t ack = mouse_read();
    uint8_t dev_id = (ack == 0xFA) ? mouse_read() : ack;
    if (dev_id != 3 && dev_id != 4) {
        mouse_write(0xF3); mouse_read(); mouse_write(200); mouse_read();
        mouse_write(0xF3); mouse_read(); mouse_write(200); mouse_read();
        mouse_write(0xF3); mouse_read(); mouse_write(80);  mouse_read();
        mouse_write(0xF2);
        ack = mouse_read();
        dev_id = (ack == 0xFA) ? mouse_read() : ack;
    }
    mouse_has_wheel = (dev_id == 3 || dev_id == 4) ? 1 : 0;

    mouse_write(0xF4); mouse_read();

    mouse_cycle = 0;
    mouse_x = 512;
    mouse_y = 384;
}

void mouse_handler_c() {
    uint64_t flags = spin_lock_irqsave(&mouse_lock);
    uint8_t status = inb(0x64);

    if ((status & 0x01) == 0 || (status & 0x20) == 0) {
        spin_unlock_irqrestore(&mouse_lock, flags);
        send_apic_eoi();
        return;
    }

    uint8_t data = inb(0x60);

    if (mouse_cycle == 0 && (data & 0x08) == 0) {
        mouse_cycle = 0;
        spin_unlock_irqrestore(&mouse_lock, flags);
        outb(0xA0, 0x20);
        outb(0x20, 0x20);
        send_apic_eoi();
        return;
    }

    mouse_bytes[mouse_cycle] = data;
    mouse_cycle++;

    int pkt_len = mouse_has_wheel ? 4 : 3;
    if (mouse_cycle >= pkt_len) {
        mouse_cycle = 0;

        int32_t move_x = (int8_t)mouse_bytes[1];
        int32_t move_y = (int8_t)mouse_bytes[2];

        mouse_x += move_x;
        mouse_y -= move_y;

        if (mouse_x < 0)    mouse_x = 0;
        if (mouse_y < 0)    mouse_y = 0;
        if (mouse_x > 1919) mouse_x = 1919;
        if (mouse_y > 1079) mouse_y = 1079;

        int prev_btn = mouse_buttons;
        mouse_buttons = mouse_bytes[0] & 0x07;
        uint32_t now_t = (uint32_t)sched_get_total_ticks();
        uint32_t pressed_mask = (uint32_t)(mouse_buttons & ~prev_btn) & 0x07u;
        uint32_t released_mask = (uint32_t)(prev_btn & ~mouse_buttons) & 0x07u;
        if (pressed_mask != 0) {
            mouse_click_event = 1;
            if ((pressed_mask & 1u) != 0) {
                mouse_left_clicks++;
            }
            mouse_push_ev_locked(1, (uint32_t)mouse_buttons, mouse_x, mouse_y, (int32_t)pressed_mask, now_t);
        }
        if (released_mask != 0) {
            mouse_push_ev_locked(2, (uint32_t)mouse_buttons, mouse_x, mouse_y, (int32_t)released_mask, now_t);
        }
        if (move_x != 0 || move_y != 0) {
            mouse_push_ev_locked(3, (uint32_t)mouse_buttons, mouse_x, mouse_y, 0, now_t);
        }

        if (mouse_has_wheel) {
            int8_t dz = (int8_t)(mouse_bytes[3] & 0x0F);
            if (dz & 0x08) dz |= (int8_t)0xF0;
            if (dz != 0) {
                mouse_wheel += (int)dz;
                mouse_push_ev_locked(5, (uint32_t)mouse_buttons, mouse_x, mouse_y, (int32_t)dz, now_t);
            }
        }
        has_mouse_event = 1;
        mouse_last_x = mouse_x;
        mouse_last_y = mouse_y;
        uint32_t cur_x = (uint32_t)mouse_x;
        uint32_t cur_y = (uint32_t)mouse_y;
        spin_unlock_irqrestore(&mouse_lock, flags);
        display_manager_move_cursor(cur_x, cur_y);
        outb(0xA0, 0x20);
        outb(0x20, 0x20);
        send_apic_eoi();
        return;
    }

    spin_unlock_irqrestore(&mouse_lock, flags);
    outb(0xA0, 0x20);
    outb(0x20, 0x20);
    send_apic_eoi();
}
