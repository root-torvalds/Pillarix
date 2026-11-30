#pragma once
#include <stdint.h>

#define PX_PROTO_MAGIC       0x5058534Bu /* "PXSK" */
#define PX_SOCK_ABSTRACT     "\0pillarix-de"
#define PX_SOCK_ABSTRACT_LEN 12          /* 1 байт '\0' + 11 символов "pillarix-de" */

#define PX_WIN_FLAG_FRAMELESS 1u

enum PxProtoMsgType {
    /* Клиент -> Композитор */
    PX_C2S_CREATE_WINDOW  = 1,
    PX_C2S_SET_GEOMETRY   = 2,
    PX_C2S_ATTACH_BUFFER  = 3, /* передает 1 файловый дескриптор memfd через SCM_RIGHTS */
    PX_C2S_COMMIT         = 4,
    PX_C2S_DESTROY_WINDOW = 5,
    PX_C2S_SET_THEME      = 6,
    PX_C2S_SET_CLIPBOARD  = 7,

    /* Композитор -> Клиент */
    PX_S2C_CREATED        = 101,
    PX_S2C_CONFIGURE      = 102,
    PX_S2C_MOUSE          = 103,
    PX_S2C_KEY            = 104,
    PX_S2C_FOCUS          = 105,
    PX_S2C_CLOSE          = 106,
    PX_S2C_THEME          = 107,
    PX_S2C_CLIPBOARD      = 108
};

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t type;
    uint16_t flags;
    uint32_t win_id;
    int32_t  x;
    int32_t  y;
    int32_t  w;
    int32_t  h;
    int32_t  param;
    char     text[64];
} PxProtoMsg;
