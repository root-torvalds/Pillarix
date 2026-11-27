#define PX_USER_GFX
#include "px.h"
#include "posix.h"

/* =========================================================================
 * init — System Service & Session Manager (PID 0/1) for Pillarix OS
 * Reads /config/autostart.sh, spawns services & DE, falls back to msh.
 * ========================================================================= */

#define INIT_MAX_JOBS 16

static size_t i_strlen(const char* s) { size_t n = 0; while (s && s[n]) n++; return n; }
static void i_strcpy(char* d, const char* s, size_t max) {
    size_t i = 0; while (s && s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = '\0';
}

static char g_cfg[16384];
static int  g_fg_tids[INIT_MAX_JOBS];
static int  g_fg_cnt = 0;

static void spawn_line(char* line) {
    while (*line == ' ' || *line == '\t') line++;
    if (*line == '\0' || *line == '#') return;

    int bg = 0;
    size_t len = i_strlen(line);
    while (len > 0 && (line[len - 1] == ' ' || line[len - 1] == '\t' || line[len - 1] == '\r')) {
        line[--len] = '\0';
    }
    if (len > 0 && line[len - 1] == '&') {
        bg = 1;
        line[--len] = '\0';
        while (len > 0 && (line[len - 1] == ' ' || line[len - 1] == '\t')) line[--len] = '\0';
    }
    if (len == 0) return;

    char* prog = line;
    char* args = 0;
    for (size_t i = 0; i < len; i++) {
        if (line[i] == ' ' || line[i] == '\t') {
            line[i] = '\0';
            args = &line[i + 1];
            while (*args == ' ' || *args == '\t') args++;
            if (*args == '\0') args = 0;
            break;
        }
    }

    char path[256];
    if (prog[0] == '/') i_strcpy(path, prog, sizeof(path));
    else {
        i_strcpy(path, "/apps/core/", sizeof(path));
        size_t pl = i_strlen(path);
        i_strcpy(path + pl, prog, sizeof(path) - pl);
    }

    int tid = sys_spawn_args(path, args);
    if (tid >= 0) {
        if (!bg) {
            sys_wait(tid);
        } else if (g_fg_cnt < INIT_MAX_JOBS) {
            g_fg_tids[g_fg_cnt++] = tid;
        }
    }
}

int main(int argc, char** argv) {
    (void)argc; (void)argv;

    int fd = px_open("/config/autostart.sh", O_RDONLY, 0);
    if (fd >= 0) {
        int64_t n = px_read(fd, g_cfg, sizeof(g_cfg) - 1);
        px_close(fd);
        if (n > 0) {
            g_cfg[n] = '\0';
            int64_t start = 0;
            for (int64_t i = 0; i <= n; i++) {
                if (i == n || g_cfg[i] == '\n') {
                    g_cfg[i] = '\0';
                    spawn_line(&g_cfg[start]);
                    start = i + 1;
                }
            }
        }
    }

    /* Ждём завершения основной графической сессии / сервисов */
    for (int i = 0; i < g_fg_cnt; i++) {
        sys_wait(g_fg_tids[i]);
    }

    /* Если DE завершился или автозагрузка пуста — запускаем аварийную консоль msh */
    for (;;) {
        int tid = sys_spawn_args("/apps/core/msh", "--no-autostart");
        if (tid < 0) tid = sys_spawn_args("/apps/core/sh", "--no-autostart");
        if (tid >= 0) sys_wait(tid);
        else px_usleep(500000);
    }
    return 0;
}
