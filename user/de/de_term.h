#pragma once
#include "de_types.h"
#include "de_theme.h"
#include "de_wm.h"

void de_term_init(void);
void de_term_handle_scancode(int sc);
void de_term_paint_direct(DeWindow* win, const DeTheme* theme,
                          int32_t cx, int32_t cy, int32_t cw, int32_t ch);
