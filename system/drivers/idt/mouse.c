#include <stdint.h>
#include "../../kernel/kernel/kernel.h"

static inline void m_ser_ch(char c) {
    __asm__ volatile("outb %0, %1" : : "a"((uint8_t)c), "Nd"((uint16_t)0x3F8));
}
static void m_ser_str(const char *s) {
    while (s && *s) m_ser_ch(*s++);
}
static void m_ser_h8(uint8_t v) {
    static const char h[] = "0123456789ABCDEF";
    m_ser_ch(h[(v >> 4) & 0xF]);
    m_ser_ch(h[v & 0xF]);
}
static void m_ser_dec(int32_t v) {
    char buf[16];
    int i = 0;
    uint32_t u;
    if (v < 0) {
        m_ser_ch('-');
        u = (uint32_t)(-v);
    } else {
        u = (uint32_t)v;
    }
    if (u == 0) { m_ser_ch('0'); return; }
    while (u > 0 && i < 15) { buf[i++] = (char)('0' + (u % 10U)); u /= 10U; }
    while (i > 0) m_ser_ch(buf[--i]);
}

extern volatile int has_keyboard_event;
extern volatile int has_mouse_event;
extern volatile uint8_t last_scancode;
extern uint32_t g_screen_w;
extern uint32_t g_screen_h;

volatile int mouse_buttons = 0;
volatile int mouse_click_event = 0;
volatile int mouse_wheel = 0;
volatile int mouse_left_clicks = 0;

static spinlock_t mouse_lock = SPINLOCK_INIT;
static wait_queue_t input_waitq = WAIT_QUEUE_INIT;
static volatile int input_waitq_ready = 0;

/* уносим обработку из IRQ */
static volatile int mouse_cursor_dirty = 0;
static volatile uint64_t mouse_cursor_xy = ((uint64_t)384U << 32) | (uint64_t)512U;

void input_waitq_init(void) {
    if (!__atomic_load_n(&input_waitq_ready, __ATOMIC_ACQUIRE)) {
        wq_init(&input_waitq);
        __atomic_store_n(&input_waitq_ready, 1, __ATOMIC_RELEASE);
    }
}

void input_wake_all(void) {
    if (__atomic_load_n(&input_waitq_ready, __ATOMIC_ACQUIRE)) {
        wq_wake_all(&input_waitq);
    }
}

typedef struct __attribute__((packed)) {
    uint32_t type;    /* 1 вниз, 2 вверх, 3 движ, 5 колесо */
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
        /* забилось — дропаем старый MOVE */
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

    if (__atomic_exchange_n(&mouse_cursor_dirty, 0, __ATOMIC_ACQUIRE)) {
        uint64_t xy = __atomic_load_n(&mouse_cursor_xy, __ATOMIC_ACQUIRE);
        uint32_t cx = (uint32_t)(xy & 0xFFFFFFFFU);
        uint32_t cy = (uint32_t)(xy >> 32);
        int rc = display_manager_move_cursor(cx, cy);
        static uint32_t mv_log = 0;
        if (mv_log < 10U) {
            mv_log++;
            m_ser_str("[mouse] pop->move_cursor x="); m_ser_dec((int32_t)cx);
            m_ser_str(" y="); m_ser_dec((int32_t)cy);
            m_ser_str(" rc="); m_ser_dec(rc);
            m_ser_str("\n");
        }
    }
    return 1;
}

int input_has_pending(void) {
    int mask = 0;
    if (__atomic_load_n(&mouse_ev_head, __ATOMIC_ACQUIRE) !=
        __atomic_load_n(&mouse_ev_tail, __ATOMIC_ACQUIRE)) {
        mask |= 1;
    }
    if (__atomic_load_n(&kbd_head, __ATOMIC_ACQUIRE) !=
        __atomic_load_n(&kbd_tail, __ATOMIC_ACQUIRE)) {
        mask |= 2;
    }
    return mask;
}

int input_wait(uint64_t timeout_ms) {
    input_waitq_init();
    int mask = input_has_pending();
    if (mask != 0) return mask;

    int self_tid = sched_current_tid();
    wq_add(&input_waitq, self_tid);
    sched_prepare_block_current();

    mask = input_has_pending();
    if (mask == 0) {
        if (timeout_ms > 0) {
            uint64_t ticks = timeout_ms;
            if (ticks == 0) ticks = 1;
            uint64_t target = sched_get_total_ticks() + ticks;
            sched_block_current_until(target);
        } else {
            sched_block_current();
        }
        mask = input_has_pending();
    }

    wq_remove(&input_waitq, self_tid);
    return mask;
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
    input_waitq_init();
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

    clean = 1000;
    while ((inb(0x64) & 1) && --clean) {
        inb(0x60);
        io_wait();
    }

    /* колёсико IntelliMouse */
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
    m_ser_str("[mouse] init ack="); m_ser_h8(ack); m_ser_str(" id="); m_ser_h8(dev_id); m_ser_str(" wheel="); m_ser_dec(mouse_has_wheel); m_ser_str("\n");

    mouse_write(0xF4); mouse_read();

    mouse_cycle = 0;
    mouse_x = 512;
    mouse_y = 384;
}

void mouse_handler_c() {
    uint64_t flags = spin_lock_irqsave(&mouse_lock);
    int pkt_len = mouse_has_wheel ? 4 : 3;
    int got_pkt = 0;

    for (int iter = 0; iter < 16; iter++) {
        uint8_t status = inb(0x64);
        if ((status & 0x21U) != 0x21U) {
            break;
        }
        uint8_t data = inb(0x60);

        if (mouse_cycle == 0 && (data & 0x08U) == 0) {
            static uint32_t resync_cnt = 0;
            if ((resync_cnt++ & 15U) == 0) {
                m_ser_str("[mouse] resync d="); m_ser_h8(data);
                m_ser_str(" cnt="); m_ser_dec((int32_t)resync_cnt);
                m_ser_str("\n");
            }
            mouse_cycle = 0;
            continue;
        }

        mouse_bytes[mouse_cycle] = data;
        mouse_cycle++;

        if (mouse_cycle >= pkt_len) {
            mouse_cycle = 0;

            uint8_t b0 = mouse_bytes[0];
            int32_t move_x = 0;
            int32_t move_y = 0;
            if ((b0 & 0xC0U) == 0) {
                /* Полноценное 9-битное декодирование знака PS/2 (иначе быстрые рывки >=128 px
                   переворачивают знак при (int8_t) и телепортируют курсор в противоположную сторону). */
                move_x = (int32_t)mouse_bytes[1] - ((b0 & 0x10U) ? 256 : 0);
                move_y = (int32_t)mouse_bytes[2] - ((b0 & 0x20U) ? 256 : 0);
                mouse_x += move_x;
                mouse_y -= move_y;
            } else {
                static uint32_t ovf_cnt = 0;
                if (ovf_cnt < 20U) {
                    ovf_cnt++;
                    m_ser_str("[mouse] ovf b="); m_ser_h8(mouse_bytes[0]);
                    m_ser_ch(' '); m_ser_h8(mouse_bytes[1]);
                    m_ser_ch(' '); m_ser_h8(mouse_bytes[2]);
                    if (mouse_has_wheel) { m_ser_ch(' '); m_ser_h8(mouse_bytes[3]); }
                    m_ser_str("\n");
                }
            }

            if (mouse_x < 0)    mouse_x = 0;
            if (mouse_y < 0)    mouse_y = 0;
            int max_x = (g_screen_w > 0) ? (int)(g_screen_w - 1) : 1919;
            int max_y = (g_screen_h > 0) ? (int)(g_screen_h - 1) : 1079;
            if (mouse_x > max_x) mouse_x = max_x;
            if (mouse_y > max_y) mouse_y = max_y;

            int prev_btn = mouse_buttons;
            mouse_buttons = b0 & 0x07;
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
            uint64_t cur_xy = ((uint64_t)(uint32_t)mouse_y << 32) | (uint64_t)(uint32_t)mouse_x;
            __atomic_store_n(&mouse_cursor_xy, cur_xy, __ATOMIC_RELEASE);
            __atomic_store_n(&mouse_cursor_dirty, 1, __ATOMIC_RELEASE);
            got_pkt = 1;
        }
    }

    spin_unlock_irqrestore(&mouse_lock, flags);
    outb(0xA0, 0x20);
    outb(0x20, 0x20);
    send_apic_eoi();
    if (got_pkt) {
        static uint32_t pkt_log = 0;
        if (pkt_log < 10U) {
            pkt_log++;
            m_ser_str("[mouse] irq pkt x="); m_ser_dec(mouse_last_x);
            m_ser_str(" y="); m_ser_dec(mouse_last_y);
            m_ser_str("\n");
        }
        input_wake_all();
    }
}
