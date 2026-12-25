#pragma once

#include "../types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Префиксы и маски сканкодов PS/2 Set 1 (чистый C ABI). */
#define PX_SC_EXTENDED_PREFIX  0xE0u
#define PX_SC_RELEASE_BIT      0x80u
#define PX_SC_CODE_MASK        0x7Fu

/* Базовые сканкоды клавиш (Make). */
#define PX_SC_ESC              0x01u
#define PX_SC_BACKSPACE        0x0Eu
#define PX_SC_TAB              0x0Fu
#define PX_SC_ENTER            0x1Cu
#define PX_SC_LCTRL            0x1Du
#define PX_SC_LSHIFT           0x2Au
#define PX_SC_RSHIFT           0x36u
#define PX_SC_LALT             0x38u
#define PX_SC_SPACE            0x39u
#define PX_SC_CAPSLOCK         0x3Au
#define PX_SC_F1               0x3Bu
#define PX_SC_F10              0x44u
#define PX_SC_F11              0x57u
#define PX_SC_F12              0x58u

/* Сканкоды отпускания модификаторов (Break). */
#define PX_SC_LCTRL_BREAK      0x9Du
#define PX_SC_LSHIFT_BREAK     0xAAu
#define PX_SC_RSHIFT_BREAK     0xB6u
#define PX_SC_LALT_BREAK       0xB8u

/* Расширенные (E0-prefixed) сканкоды навигации. */
#define PX_SC_E0_ENTER         0x1Cu
#define PX_SC_E0_HOME          0x47u
#define PX_SC_E0_UP            0x48u
#define PX_SC_E0_PAGEUP        0x49u
#define PX_SC_E0_LEFT          0x4Bu
#define PX_SC_E0_RIGHT         0x4Du
#define PX_SC_E0_END           0x4Fu
#define PX_SC_E0_DOWN          0x50u
#define PX_SC_E0_PAGEDOWN      0x51u
#define PX_SC_E0_INSERT        0x52u
#define PX_SC_E0_DELETE        0x53u

/* Битовые маски модификаторов клавиатуры. */
#define PX_KEY_MOD_NONE        0x00u
#define PX_KEY_MOD_SHIFT       0x01u
#define PX_KEY_MOD_CTRL        0x02u
#define PX_KEY_MOD_ALT         0x04u
#define PX_KEY_MOD_CAPS        0x08u

/* Флаги события клавиши. */
#define PX_KEY_FLAG_RELEASE    0x01u
#define PX_KEY_FLAG_EXTENDED   0x02u

typedef struct {
    uint32_t scancode;
    uint32_t mods;
    uint32_t flags;
    uint32_t _pad0;
} px_key_event_t;

PX_STATIC_ASSERT(sizeof(px_key_event_t) == 16, "px_key_event_t must be 16 bytes");

#ifdef __cplusplus
}
#endif
