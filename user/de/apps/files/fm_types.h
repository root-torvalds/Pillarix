#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "px.h"

#define FM_MAX_ITEMS      128
#define FM_MAX_TABS       6
#define FM_MAX_HIST       16
#define FM_PATH_MAX       256
#define FM_FILTER_MAX     64
#define FM_INPUT_MAX      128
#define FM_PREVIEW_MAX    1024

typedef enum {
    VIEW_ICONS   = 0,
    VIEW_LIST    = 1,
    VIEW_DETAILS = 2
} FmViewMode;

typedef enum {
    SORT_NAME = 0,
    SORT_TYPE = 1,
    SORT_SIZE = 2
} FmSortMode;

typedef enum {
    CLIP_NONE = 0,
    CLIP_COPY = 1,
    CLIP_CUT  = 2
} FmClipOp;

typedef enum {
    MODAL_NONE        = 0,
    MODAL_MKDIR       = 1,
    MODAL_MKFILE      = 2,
    MODAL_RENAME      = 3,
    MODAL_PROPS       = 4,
    MODAL_PREVIEW     = 5,
    MODAL_CONFIRM_DEL = 6
} FmModalKind;

typedef struct {
    char     name[256];
    uint8_t  file_type; /* 2 = каталог, 1 = файл */
    uint32_t size;
} FmItem;

typedef struct {
    char   cwd[FM_PATH_MAX];
    char   history[FM_MAX_HIST][FM_PATH_MAX];
    int    hist_len;
    int    hist_pos;

    FmItem items[FM_MAX_ITEMS];
    int    count;
    int    filtered[FM_MAX_ITEMS];
    int    filtered_count;

    int    scroll;
    int    selected; /* индекс в filtered[] или -1 */
    int    hovered;
} FmPane;

typedef struct {
    FmPane pane;
    char   title[32];
} FmTab;

typedef struct {
    FmTab  tabs[FM_MAX_TABS];
    int    tab_count;
    int    active_tab;

    bool   split_mode;
    int    active_pane; /* 0 = левая/активная вкладка, 1 = правая панель */
    FmPane right_pane;

    FmViewMode view_mode;
    FmSortMode sort_mode;
    bool       sort_desc;
    bool       show_hidden;
    bool       show_info;

    char   filter[FM_FILTER_MAX];
    bool   filter_active;

    FmClipOp clip_op;
    char     clip_path[FM_PATH_MAX];
    bool     clip_is_dir;

    bool   ctx_open;
    int32_t ctx_x;
    int32_t ctx_y;
    int    ctx_item; /* индекс в filtered[] или -1 */

    FmModalKind modal;
    char        modal_input[FM_INPUT_MAX];
    char        modal_target[FM_PATH_MAX];
    char        preview_buf[FM_PREVIEW_MAX];
    int         preview_len;
    uint32_t    props_size;
    int         props_subcount;

    char        status_msg[96];
    uint64_t    last_click_tick;
    int         last_click_item;
    int         last_click_pane;
    bool        shift_down;
} FmState;
