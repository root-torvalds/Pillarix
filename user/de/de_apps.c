#include "de_apps.h"
#include "de_ipc.h"
#define PX_USER_GFX
#include "px.h"

static DeAppContext g_app_ctx;

void de_apps_init(const DeAppContext* ctx) {
    if (ctx) g_app_ctx = *ctx;
    (void)g_app_ctx;
}

static const char* get_app_title(int app_id) {
    if (app_id == 0) return "System Info";
    if (app_id == 1) return "System Monitor";
    return "Terminal";
}

static const char* get_app_bin(int app_id) {
    if (app_id == 2) return "/apps/GUI/de_term";
    return "/apps/GUI/de_qt_apps";
}

static const char* get_app_mode_suffix(int app_id) {
    if (app_id == 0) return ":info";
    if (app_id == 1) return ":mon";
    return "";
}

void de_apps_open(DeWindowManager* wm, const DeTheme* theme, int app_id) {
    (void)wm; (void)theme;
    const char* suf = get_app_mode_suffix(app_id);
    sys_spawn_async(get_app_bin(app_id), (suf && suf[0]) ? suf : 0);
}
