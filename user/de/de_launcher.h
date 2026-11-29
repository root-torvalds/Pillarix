#pragma once
#include "de_types.h"
#include "de_theme.h"
#include "de_panel.h"

#define DE_MAX_DESKTOP_APPS 12

typedef struct {
    char name[32];
    char comment[48];
    char exec_path[96];
    char icon[16];
    int  category; /* 1 = System, 2 = Utilities */
    int  app_id;   /* >= 0 -> cb->on_open_app(app_id), -1 -> sys_spawn(exec_path) */
} DeDesktopApp;

typedef struct {
    bool         active;
    DeDesktopApp apps[DE_MAX_DESKTOP_APPS];
    int          app_count;
} DeLauncher;

void de_launcher_init(DeLauncher* l);
void de_launcher_toggle(DeLauncher* l);
void de_launcher_handle_key(DeLauncher* l, char ch);
bool de_launcher_handle_mouse(DeLauncher* l, const DeTheme* theme, const DeShellCallbacks* cb,
                              int32_t mx, int32_t my, bool left_pressed);
void de_launcher_render(const DeLauncher* l, const DeTheme* theme, int32_t mx, int32_t my);
