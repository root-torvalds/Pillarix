#pragma once
#include "de_types.h"
#include "de_theme.h"
#include "de_panel.h"

typedef struct {
    bool active;
    char disk_apps[12][64];
    int  disk_app_count;
} DeLauncher;

void de_launcher_init(DeLauncher* l);
void de_launcher_toggle(DeLauncher* l);
void de_launcher_handle_key(DeLauncher* l, char ch);
bool de_launcher_handle_mouse(DeLauncher* l, const DeTheme* theme, const DeShellCallbacks* cb,
                              int32_t mx, int32_t my, bool left_pressed);
void de_launcher_render(const DeLauncher* l, const DeTheme* theme, int32_t mx, int32_t my);
