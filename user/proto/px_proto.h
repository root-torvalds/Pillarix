#pragma once
#include <stdint.h>

#define PX_PROTO_MAGIC       0x5058534Bu /* "PXSK" */
#define PX_SOCK_ABSTRACT     "\0pillarix-de"
#define PX_SOCK_ABSTRACT_LEN 12          /* 1 байт '\0' + 11 символов "pillarix-de" */

/* Флаги окон (PxProtoMsg.flags при PX_C2S_CREATE_WINDOW) */
#define PX_WIN_FLAG_FRAMELESS 1u
#define PX_WIN_FLAG_DESKTOP   2u /* нижний слой: обои и иконки */
#define PX_WIN_FLAG_PANEL     4u /* панель/таскбар: поверх обычных окон, резервирует рабочую область */
#define PX_WIN_FLAG_OVERLAY   8u /* верхний слой: меню «Пуск», экран входа */

/* Действия для PX_C2S_WIN_ACTION */
#define PX_WIN_ACT_FOCUS      1
#define PX_WIN_ACT_MINIMIZE   2
#define PX_WIN_ACT_CLOSE      3
#define PX_WIN_ACT_MAXIMIZE   4
#define PX_WIN_ACT_RESTORE    5

/* Типы событий для PX_S2C_WIN_EVENT (flags) */
#define PX_WEV_ADD            1u
#define PX_WEV_REMOVE         2u
#define PX_WEV_TITLE          3u
#define PX_WEV_STATE          4u

/* Биты состояния для PX_S2C_WIN_EVENT (param) */
#define PX_WSTATE_FOCUSED     1
#define PX_WSTATE_MINIMIZED   2
#define PX_WSTATE_MAXIMIZED   4

enum PxProtoMsgType {
    /* Клиент -> Композитор */
    PX_C2S_CREATE_WINDOW  = 1,
    PX_C2S_SET_GEOMETRY   = 2,
    PX_C2S_ATTACH_BUFFER  = 3,  /* передает 1 файловый дескриптор memfd через SCM_RIGHTS */
    PX_C2S_COMMIT         = 4,
    PX_C2S_DESTROY_WINDOW = 5,
    PX_C2S_SET_THEME      = 6,
    PX_C2S_SET_CLIPBOARD  = 7,

    /* Оболочка -> Композитор (только доверенный канал pillarix_shell) */
    PX_C2S_WIN_ACTION     = 8,  /* win_id, param = PX_WIN_ACT_* */
    PX_C2S_SPAWN_APP      = 9,  /* text = путь (/apps/GUI/...), param = 0 */
    PX_C2S_AUTH_SESSION   = 10, /* text = "username\npassword" */
    PX_C2S_SHOW_LAYER     = 11, /* win_id, param = 1 (show) / 0 (hide) */
    PX_C2S_SET_TITLE      = 12, /* win_id, text = новый заголовок */
    PX_C2S_SET_CURSOR     = 13, /* win_id, param = Qt::CursorShape */
    PX_C2S_SHELL_HELLO    = 14, /* text = одноразовый hex-токен из argv[1] */
    PX_C2S_WINDOW_STATE   = 15, /* win_id, param = 0 (normal) / 1 (min) / 2 (max) */

    /* Композитор -> Клиент / Оболочка */
    PX_S2C_CREATED        = 101,
    PX_S2C_CONFIGURE      = 102,
    PX_S2C_MOUSE          = 103,
    PX_S2C_KEY            = 104,
    PX_S2C_FOCUS          = 105,
    PX_S2C_CLOSE          = 106,
    PX_S2C_THEME          = 107,
    PX_S2C_CLIPBOARD      = 108,
    PX_S2C_WIN_EVENT      = 109, /* win_id, flags = PX_WEV_*, param = PX_WSTATE_*, text = title */
    PX_S2C_AUTH_RESULT    = 110, /* param = 1(ok) / 0(bad) / -1(lockout), flags = uid, text = user */
    PX_S2C_LEAVE          = 111, /* win_id: курсор покинул окно */
    PX_S2C_SHELL_ACK      = 112, /* param = 1(ok) / 0(denied), flags = authenticated(0/1) */
    PX_S2C_OVERLAY_DISMISS= 113  /* win_id: клик вне overlay / Esc */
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

#ifdef __cplusplus
static_assert(sizeof(PxProtoMsg) == 96, "PxProtoMsg ABI size must stay 96 bytes");
#endif
