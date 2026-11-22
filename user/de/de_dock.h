#pragma once
#include "de_types.h"
#include "de_theme.h"
#include "de_wm.h"
#include "de_panel.h"

void de_dock_init(void);
void de_dock_reload(void);
void de_dock_render(const DeWindowManager* wm, const DeTheme* theme, int32_t mx, int32_t my);
bool de_dock_handle_mouse(DeWindowManager* wm, const DeTheme* theme, const DeShellCallbacks* cb,
                          int32_t mx, int32_t my, bool left_pressed);
