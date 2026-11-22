#pragma once
#include "de_types.h"
#include "de_theme.h"
#include "de_wm.h"

typedef struct {
    void (*on_set_theme)(DeThemeId id);
} DeAppContext;

void de_apps_init(const DeAppContext* ctx);
void de_apps_open(DeWindowManager* wm, const DeTheme* theme, int app_id);
