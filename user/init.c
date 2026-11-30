#define PX_USER_GFX
#include "px.h"
#include "posix.h"

#define INIT_MAX_BG_JOBS 16
#define INIT_CFG_BUF_SZ  16384

static char g_cfg[INIT_CFG_BUF_SZ];
static int  g_bg_tids[INIT_MAX_BG_JOBS];
static int  g_bg_cnt = 0;

static size_t cstr_len(const char *s) {
    size_t n = 0;
    while (s && s[n]) {
        n++;
    }
    return n;
}

static void cstr_copy(char *dst, const char *src, size_t max) {
    if (!dst || max == 0) {
        return;
    }
    size_t i = 0;
    while (src && src[i] && i < max - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void spawn_line(char *line) {
    while (*line == ' ' || *line == '\t') {
        line++;
    }
    if (*line == '\0' || *line == '#') {
        return;
    }

    int bg = 0;
    size_t len = cstr_len(line);
    while (len > 0 && (line[len - 1] == ' ' || line[len - 1] == '\t' || line[len - 1] == '\r')) {
        line[--len] = '\0';
    }
    if (len > 0 && line[len - 1] == '&') {
        bg = 1;
        line[--len] = '\0';
        while (len > 0 && (line[len - 1] == ' ' || line[len - 1] == '\t')) {
            line[--len] = '\0';
        }
    }
    if (len == 0) {
        return;
    }

    char *prog = line;
    char *args = NULL;
    for (size_t i = 0; i < len; i++) {
        if (line[i] == ' ' || line[i] == '\t') {
            line[i] = '\0';
            args = &line[i + 1];
            while (*args == ' ' || *args == '\t') {
                args++;
            }
            if (*args == '\0') {
                args = NULL;
            }
            break;
        }
    }

    char path[256];
    if (prog[0] == '/') {
        cstr_copy(path, prog, sizeof(path));
    } else {
        cstr_copy(path, "/apps/core/", sizeof(path));
        size_t prefix_len = cstr_len(path);
        cstr_copy(path + prefix_len, prog, sizeof(path) - prefix_len);
    }

    int tid = sys_spawn_args(path, args);
    if (tid >= 0) {
        if (!bg) {
            sys_wait(tid);
        } else if (g_bg_cnt < INIT_MAX_BG_JOBS) {
            g_bg_tids[g_bg_cnt++] = tid;
        }
    }
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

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

    for (int i = 0; i < g_bg_cnt; i++) {
        sys_wait(g_bg_tids[i]);
    }

    /* Запасная консоль восстановления, если графическая сессия завершилась или автозапуск пуст. */
    for (;;) {
        int tid = sys_spawn_args("/apps/core/msh", "--no-autostart");
        if (tid < 0) {
            tid = sys_spawn_args("/apps/core/sh", "--no-autostart");
        }
        if (tid >= 0) {
            sys_wait(tid);
        } else {
            px_usleep(500000);
        }
    }
}
