#pragma once

#include "../types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PX_PROTO_MAGIC       0x5058534Bu /* "PXSK" */
#define PX_SOCK_ABSTRACT     "\0pillarix-de"
#define PX_SOCK_ABSTRACT_LEN 12u         /* 1 байт '\0' + 11 символов "pillarix-de" */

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

/* Типы сообщений протокола композитора (uint16_t PxProtoMsg.type) */
/* Клиент -> Композитор */
#define PX_C2S_CREATE_WINDOW   1u
#define PX_C2S_SET_GEOMETRY    2u
#define PX_C2S_ATTACH_BUFFER   3u  /* передает 1 файловый дескриптор memfd через SCM_RIGHTS */
#define PX_C2S_COMMIT          4u
#define PX_C2S_DESTROY_WINDOW  5u
#define PX_C2S_SET_THEME       6u
#define PX_C2S_SET_CLIPBOARD   7u

/* Оболочка -> Композитор (только доверенный канал pillarix_shell) */
#define PX_C2S_WIN_ACTION      8u  /* win_id, param = PX_WIN_ACT_* */
#define PX_C2S_SPAWN_APP       9u  /* text = путь (/apps/GUI/...), param = 0 */
#define PX_C2S_AUTH_SESSION    10u /* text = "username\npassword" */
#define PX_C2S_SHOW_LAYER      11u /* win_id, param = 1 (show) / 0 (hide) */
#define PX_C2S_SET_TITLE       12u /* win_id, text = новый заголовок */
#define PX_C2S_SET_CURSOR      13u /* win_id, param = Qt::CursorShape */
#define PX_C2S_SHELL_HELLO     14u /* text = одноразовый hex-токен из argv[1] */
#define PX_C2S_WINDOW_STATE    15u /* win_id, param = 0 (normal) / 1 (min) / 2 (max) */

/* Композитор -> Клиент / Оболочка */
#define PX_S2C_CREATED         101u
#define PX_S2C_CONFIGURE       102u
#define PX_S2C_MOUSE           103u
#define PX_S2C_KEY             104u
#define PX_S2C_FOCUS           105u
#define PX_S2C_CLOSE           106u
#define PX_S2C_THEME           107u
#define PX_S2C_CLIPBOARD       108u
#define PX_S2C_WIN_EVENT       109u /* win_id, flags = PX_WEV_*, param = PX_WSTATE_*, text = title */
#define PX_S2C_AUTH_RESULT     110u /* param = 1(ok) / 0(bad) / -1(lockout), flags = uid, text = user */
#define PX_S2C_LEAVE           111u /* win_id: курсор покинул окно */
#define PX_S2C_SHELL_ACK       112u /* param = 1(ok) / 0(denied), flags = authenticated(0/1) */
#define PX_S2C_OVERLAY_DISMISS 113u /* win_id: клик вне overlay / Esc */

/* Естественно выровненная структура (96 байт, без __attribute__((packed))) */
typedef struct {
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

PX_STATIC_ASSERT(sizeof(PxProtoMsg) == 96, "PxProtoMsg ABI size must stay 96 bytes");

#ifdef __cplusplus
}
#endif
