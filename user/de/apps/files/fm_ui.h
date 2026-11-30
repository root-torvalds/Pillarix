#pragma once
#include "fm_types.h"
#include "de_ipc.h"

#define FM_TOOLBAR_H   38
#define FM_TABS_H      26
#define FM_CRUMB_H     28
#define FM_STATUS_H    24
#define FM_SIDEBAR_W   156
#define FM_INFO_W      200

typedef struct {
    int32_t x, y, w, h;
    int     id;
} FmRectHit;

void fm_ui_render(DeWindowIpc* ipc, const FmState* st);

/* Вспомогательные функции проверки попадания для рендера и цикла событий */
int  fm_ui_toolbar_hit(int32_t mx, int32_t my, int32_t win_w);
int  fm_ui_sidebar_hit(int32_t mx, int32_t my);
int  fm_ui_tab_hit(const FmState* st, int32_t mx, int32_t my, int32_t win_w, bool* out_close, bool* out_new);
int  fm_ui_crumb_hit(const FmPane* p, int32_t mx, int32_t my, int32_t win_w, bool show_info, char* out_path, int max_len);
int  fm_ui_pane_item_hit(const FmState* st, const FmPane* p, int32_t px, int32_t py, int32_t pw, int32_t ph, int32_t mx, int32_t my);
int  fm_ui_ctx_hit(const FmState* st, int32_t mx, int32_t my);
