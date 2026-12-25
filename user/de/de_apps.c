#include "de_apps.h"
#include "de_ipc.h"
#define PX_USER_GFX
#include "px.h"

static DeAppContext g_app_ctx;
static uint32_t g_session_uid = 1000;
static uint32_t g_session_gid = 1000;

static void dbg_s(const char* s) {
    while (s && *s) syscall3(SYS_IO_OUT, 0x3F8, 1, (uint64_t)(uint8_t)*s++);
}
static void dbg_i(int64_t v) {
    char b[24]; int i = 0;
    if (v < 0) { dbg_s("-"); v = -v; }
    if (v == 0) { dbg_s("0"); return; }
    while (v > 0 && i < 23) { b[i++] = (char)('0' + (v % 10)); v /= 10; }
    while (i > 0) { char c[2] = { b[--i], 0 }; dbg_s(c); }
}

void de_apps_set_session(uint32_t uid, uint32_t gid) {
    g_session_uid = uid;
    g_session_gid = gid;
    dbg_s("[de] session uid="); dbg_i((int64_t)uid);
    dbg_s(" gid="); dbg_i((int64_t)gid); dbg_s("\n");
}

int de_apps_spawn(const char* path, const char* args) {
    int rc = sys_spawn_async_as(path, args, g_session_uid, g_session_gid);
    dbg_s("[de] spawn "); dbg_s(path ? path : "(null)");
    dbg_s(" uid="); dbg_i((int64_t)g_session_uid);
    dbg_s(" rc="); dbg_i((int64_t)rc); dbg_s("\n");
    return rc;
}

void de_apps_init(const DeAppContext* ctx) {
    if (ctx) g_app_ctx = *ctx;
    (void)g_app_ctx;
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
    de_apps_spawn(get_app_bin(app_id), (suf && suf[0]) ? suf : 0);
}
