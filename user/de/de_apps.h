#pragma once
#include "de_types.h"
#include "de_theme.h"
#include "de_wm.h"

typedef struct {
    void (*on_set_theme)(DeThemeId id);
} DeAppContext;

void de_apps_init(const DeAppContext* ctx);
void de_apps_open(DeWindowManager* wm, const DeTheme* theme, int app_id);
void de_apps_set_session(uint32_t uid, uint32_t gid);
int de_apps_spawn(const char* path, const char* args);
