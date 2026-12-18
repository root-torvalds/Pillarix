#pragma once
#include "de_types.h"
#include "de_theme.h"
#include "de_wm.h"

typedef struct {
    bool show_apple_menu;
    bool show_control_center;
    char current_user[32];
    uint32_t current_uid;
} DePanelState;

typedef struct {
    void (*on_open_app)(int app_id);
    void (*on_toggle_launcher)(void);
    void (*on_cycle_theme)(void);
    void (*on_lock_screen)(void);
} DeShellCallbacks;

void de_panel_init(DePanelState* ps);
bool de_panel_handle_mouse(DePanelState* ps, const DeTheme* theme,
                           const DeShellCallbacks* cb, int32_t mx, int32_t my, bool left_pressed);
void de_panel_render(const DePanelState* ps, const DeWindowManager* wm, const DeTheme* theme,
                     int32_t mx, int32_t my, uint64_t ticks);
