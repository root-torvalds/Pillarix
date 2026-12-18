#define PX_USER_GFX
#include "px.h"
#include "posix.h"
#include "auth.h"

#define MSH_MAX_LINE   512
#define MSH_HIST_MAX   64
#define MSH_MAX_ARGS   32
#define MSH_MAX_ENV    32
#define MSH_MAX_ALIAS  24
#define MSH_MAX_JOBS   16
#define MSH_IO_BUF     (64 * 1024)

static size_t m_strlen(const char* s) { size_t n = 0; while (s && s[n]) n++; return n; }
static int m_strcmp(const char* a, const char* b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
static int m_strncmp(const char* a, const char* b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i] || !a[i] || !b[i]) return (unsigned char)a[i] - (unsigned char)b[i];
    }
    return 0;
}
static void m_strcpy(char* d, const char* s, size_t max) {
    if (!d || max == 0) return;
    size_t i = 0;
    while (s && s[i] && i < max - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static void m_strcat(char* d, const char* s, size_t max) {
    size_t dl = m_strlen(d), i = 0;
    while (s && s[i] && dl + i < max - 1) { d[dl + i] = s[i]; i++; }
    d[dl + i] = '\0';
}
static void m_itoa(int64_t v, char* out) {
    char tmp[24]; int t = 0, n = 0;
    if (v == 0) { out[0] = '0'; out[1] = '\0'; return; }
    if (v < 0) { out[n++] = '-'; v = -v; }
    while (v > 0) { tmp[t++] = (char)('0' + (v % 10)); v /= 10; }
    while (t > 0) out[n++] = tmp[--t];
    out[n] = '\0';
}
static int64_t m_atoi(const char* s) {
    int64_t v = 0; int neg = 0;
    while (*s == ' ') s++;
    if (*s == '-') { neg = 1; s++; }
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return neg ? -v : v;
}
static int m_strstr(const char* h, const char* n) {
    if (!n[0]) return 1;
    for (int i = 0; h[i]; i++) {
        int j = 0;
        while (n[j] && h[i + j] == n[j]) j++;
        if (!n[j]) return 1;
    }
    return 0;
}

static void out_write(int fd, const char* s, size_t n) {
    if (n == 0) return;
    if (fd == 1 || fd == 2) sys_write(s, (uint64_t)n);
    else px_write(fd, s, n);
}
static void out_str(int fd, const char* s) { out_write(fd, s, m_strlen(s)); }
static void out_ch(int fd, char c) { out_write(fd, &c, 1); }
static void out_num(int fd, int64_t v) { char b[24]; m_itoa(v, b); out_str(fd, b); }

static char   g_cwd[256] = "/";
static int    g_last_status = 0;
static int    g_running = 1;

static struct { char k[32]; char v[128]; } g_env[MSH_MAX_ENV];
static int g_env_cnt = 0;

static struct { char k[32]; char v[128]; } g_alias[MSH_MAX_ALIAS];
static int g_alias_cnt = 0;

static char g_hist[MSH_HIST_MAX][MSH_MAX_LINE];
static int  g_hist_cnt = 0;

static struct { int tid; char cmd[64]; int active; } g_jobs[MSH_MAX_JOBS];
static uint8_t g_io_buf[MSH_IO_BUF];

/* Плоский массив без указателей (безопасно для PLX0 -fPIE) */
static const char g_builtins[][12] = {
    "help", "ver", "uname", "clear", "pwd", "cd", "ls", "cat", "echo",
    "touch", "mkdir", "rmdir", "rm", "cp", "mv", "head", "tail", "wc",
    "grep", "tree", "ps", "cores", "mem", "free", "export", "unset",
    "env", "alias", "history", "which", "jobs", "kill", "sleep",
    "whoami", "id", "users", "passwd", "useradd", "su",
    "exit", "reboot", "shutdown", ""
};

static void env_set(const char* k, const char* v) {
    for (int i = 0; i < g_env_cnt; i++) {
        if (m_strcmp(g_env[i].k, k) == 0) { m_strcpy(g_env[i].v, v, 128); return; }
    }
    if (g_env_cnt < MSH_MAX_ENV) {
        m_strcpy(g_env[g_env_cnt].k, k, 32);
        m_strcpy(g_env[g_env_cnt].v, v, 128);
        g_env_cnt++;
    }
}
static const char* env_get(const char* k) {
    for (int i = 0; i < g_env_cnt; i++) {
        if (m_strcmp(g_env[i].k, k) == 0) return g_env[i].v;
    }
    return 0;
}
static void env_unset(const char* k) {
    for (int i = 0; i < g_env_cnt; i++) {
        if (m_strcmp(g_env[i].k, k) == 0) {
            for (int j = i; j < g_env_cnt - 1; j++) g_env[j] = g_env[j + 1];
            g_env_cnt--;
            return;
        }
    }
}

static void alias_set(const char* k, const char* v) {
    for (int i = 0; i < g_alias_cnt; i++) {
        if (m_strcmp(g_alias[i].k, k) == 0) { m_strcpy(g_alias[i].v, v, 128); return; }
    }
    if (g_alias_cnt < MSH_MAX_ALIAS) {
        m_strcpy(g_alias[g_alias_cnt].k, k, 32);
        m_strcpy(g_alias[g_alias_cnt].v, v, 128);
        g_alias_cnt++;
    }
}
static const char* alias_get(const char* k) {
    for (int i = 0; i < g_alias_cnt; i++) {
        if (m_strcmp(g_alias[i].k, k) == 0) return g_alias[i].v;
    }
    return 0;
}

static void hist_add(const char* line) {
    if (!line[0]) return;
    if (g_hist_cnt > 0 && m_strcmp(g_hist[g_hist_cnt - 1], line) == 0) return;
    if (g_hist_cnt < MSH_HIST_MAX) {
        m_strcpy(g_hist[g_hist_cnt++], line, MSH_MAX_LINE);
    } else {
        for (int i = 0; i < MSH_HIST_MAX - 1; i++) m_strcpy(g_hist[i], g_hist[i + 1], MSH_MAX_LINE);
        m_strcpy(g_hist[MSH_HIST_MAX - 1], line, MSH_MAX_LINE);
    }
}

static void resolve_path(const char* in, char* out, size_t max) {
    char raw[512]; size_t r = 0;
    if (!in || !in[0]) { m_strcpy(out, g_cwd, max); return; }
    if (in[0] == '~' && (in[1] == '\0' || in[1] == '/')) {
        const char* home = env_get("HOME");
        if (!home) home = "/";
        m_strcpy(raw, home, sizeof(raw));
        r = m_strlen(raw);
        if (in[1] == '/') m_strcat(raw, in + 1, sizeof(raw));
        r = m_strlen(raw);
    } else if (in[0] == '/') {
        m_strcpy(raw, in, sizeof(raw));
        r = m_strlen(raw);
    } else {
        m_strcpy(raw, g_cwd, sizeof(raw));
        r = m_strlen(raw);
        if (r > 0 && raw[r - 1] != '/' && r < sizeof(raw) - 1) { raw[r++] = '/'; raw[r] = '\0'; }
        m_strcat(raw, in, sizeof(raw));
        r = m_strlen(raw);
    }
    const char* segs[24]; int depth = 0; size_t i = 0;
    while (i < r) {
        while (i < r && raw[i] == '/') raw[i++] = '\0';
        if (i >= r) break;
        const char* s = &raw[i];
        while (i < r && raw[i] != '/') i++;
        if (m_strcmp(s, ".") == 0) continue;
        if (m_strcmp(s, "..") == 0) { if (depth > 0) depth--; }
        else if (depth < 24) segs[depth++] = s;
    }
    if (depth == 0) { out[0] = '/'; out[1] = '\0'; return; }
    out[0] = '\0';
    for (int d = 0; d < depth; d++) {
        m_strcat(out, "/", max);
        m_strcat(out, segs[d], max);
    }
}


static void msh_read_secret(const char* prompt, char* out, int max) {
    out_str(1, prompt);
    int len = 0;
    out[0] = '\0';
    for (;;) {
        uint8_t ch = 0;
        if (px_read(0, &ch, 1) <= 0) { px_sched_yield(); continue; }
        if (ch == '\r' || ch == '\n') {
            out_ch(1, '\n');
            break;
        }
        if ((ch == 0x7F || ch == '\b') && len > 0) {
            len--;
            out[len] = '\0';
            out_str(1, "\b \b");
        } else if (ch >= 32 && ch < 127 && len < max - 1) {
            out[len++] = (char)ch;
            out[len] = '\0';
            out_ch(1, '*');
        }
    }
}

static int is_known_cmd(const char* cmd) {
    if (!cmd || !cmd[0]) return 0;
    for (int i = 0; g_builtins[i][0]; i++) {
        if (m_strcmp(cmd, g_builtins[i]) == 0) return 1;
    }
    if (alias_get(cmd)) return 1;
    if (cmd[0] == '.' || cmd[0] == '/') {
        char p[256]; resolve_path(cmd[0] == '.' && cmd[1] == '/' ? cmd + 2 : cmd, p, sizeof(p));
        return px_access(p, 0) == 0;
    }
    char p[256];
    m_strcpy(p, "/", sizeof(p)); m_strcat(p, cmd, sizeof(p));
    if (px_access(p, 0) == 0) return 1;
    m_strcpy(p, "/apps/core/", sizeof(p)); m_strcat(p, cmd, sizeof(p));
    if (px_access(p, 0) == 0) return 1;
    return 0;
}

static void builtin_tree(int out_fd, const char* dir_path, const char* prefix, int depth, int max_depth) {
    if (depth > max_depth) return;
    int fd = px_open(dir_path, O_RDONLY | O_DIRECTORY, 0);
    if (fd < 0) return;
    uint8_t dbuf[2048];
    char names[48][64]; uint8_t types[48]; int cnt = 0;
    int64_t n;
    while ((n = px_getdents64(fd, dbuf, sizeof(dbuf))) > 0 && cnt < 48) {
        int64_t pos = 0;
        while (pos < n && cnt < 48) {
            struct px_dirent64* de = (struct px_dirent64*)(dbuf + pos);
            if (m_strcmp(de->d_name, ".") != 0 && m_strcmp(de->d_name, "..") != 0) {
                m_strcpy(names[cnt], de->d_name, 64);
                types[cnt] = de->d_type;
                cnt++;
            }
            pos += de->d_reclen;
        }
    }
    px_close(fd);

    for (int i = 0; i < cnt; i++) {
        int last = (i == cnt - 1);
        out_str(out_fd, prefix);
        out_str(out_fd, last ? "`-- " : "|-- ");
        if (types[i] == 4) out_str(out_fd, "\x1b[94m");
        out_str(out_fd, names[i]);
        if (types[i] == 4) out_str(out_fd, "/\x1b[0m");
        out_ch(out_fd, '\n');

        if (types[i] == 4) {
            char sub[256], npfx[128];
            m_strcpy(sub, dir_path, sizeof(sub));
            if (m_strcmp(sub, "/") != 0) m_strcat(sub, "/", sizeof(sub));
            m_strcat(sub, names[i], sizeof(sub));
            m_strcpy(npfx, prefix, sizeof(npfx));
            m_strcat(npfx, last ? "    " : "|   ", sizeof(npfx));
            builtin_tree(out_fd, sub, npfx, depth + 1, max_depth);
        }
    }
}

static int exec_single(int argc, char* argv[], int in_fd, int out_fd, int bg) {
    if (argc == 0) return 0;

    const char* al = alias_get(argv[0]);
    if (al) {
        static char al_buf[256];
        char* new_argv[MSH_MAX_ARGS]; int na = 0;
        m_strcpy(al_buf, al, sizeof(al_buf));
        int i = 0;
        while (al_buf[i] && na < MSH_MAX_ARGS - 1) {
            while (al_buf[i] == ' ') al_buf[i++] = '\0';
            if (!al_buf[i]) break;
            new_argv[na++] = &al_buf[i];
            while (al_buf[i] && al_buf[i] != ' ') i++;
        }
        for (int k = 1; k < argc && na < MSH_MAX_ARGS - 1; k++) new_argv[na++] = argv[k];
        new_argv[na] = 0;
        argc = na;
        for (int k = 0; k <= na; k++) argv[k] = new_argv[k];
    }

    const char* cmd = argv[0];

    if (m_strcmp(cmd, "help") == 0) {
        out_str(out_fd, "\x1b[96mmsh\x1b[0m - Pillarix Commercial Shell v1.0\n");
        out_str(out_fd, "  \x1b[32mFiles:\x1b[0m   ls [-la], cd, pwd, cat, cp, mv, rm, mkdir, touch, tree\n");
        out_str(out_fd, "  \x1b[32mText:\x1b[0m    echo, head, wc, grep\n");
        out_str(out_fd, "  \x1b[32mSystem:\x1b[0m  ps, cores, mem, uname, ver, clear, sleep, reboot, shutdown\n");
        out_str(out_fd, "  \x1b[32mUsers:\x1b[0m   whoami, id, users, passwd, useradd, su\n");
        out_str(out_fd, "  \x1b[32mShell:\x1b[0m   export, unset, env, alias, history, which, jobs, kill\n");
        return 0;
    }
    if (m_strcmp(cmd, "ver") == 0) { out_str(out_fd, "msh 1.0 (Pillarix OS x86-64 POSIX)\n"); return 0; }
    if (m_strcmp(cmd, "uname") == 0) {
        struct px_utsname u;
        if (px_uname(&u) == 0) {
            out_str(out_fd, u.sysname); out_ch(out_fd, ' ');
            out_str(out_fd, u.nodename); out_ch(out_fd, ' ');
            out_str(out_fd, u.release); out_ch(out_fd, ' ');
            out_str(out_fd, u.machine); out_ch(out_fd, '\n');
            return 0;
        }
        return 1;
    }
    if (m_strcmp(cmd, "clear") == 0) { out_str(out_fd, "\x1b[2J\x1b[H"); return 0; }
    if (m_strcmp(cmd, "pwd") == 0) { out_str(out_fd, g_cwd); out_ch(out_fd, '\n'); return 0; }
    if (m_strcmp(cmd, "exit") == 0) { g_running = 0; return argc > 1 ? (int)m_atoi(argv[1]) : 0; }
    if (m_strcmp(cmd, "reboot") == 0) { sys_reboot(); return 0; }
    if (m_strcmp(cmd, "shutdown") == 0) { sys_shutdown(); return 0; }
    if (m_strcmp(cmd, "cd") == 0) {
        char p[256]; resolve_path(argc > 1 ? argv[1] : "~", p, sizeof(p));
        if (px_chdir(p) < 0) { out_str(2, "msh: cd: no such directory\n"); return 1; }
        m_strcpy(g_cwd, p, sizeof(g_cwd));
        env_set("PWD", g_cwd);
        return 0;
    }
    if (m_strcmp(cmd, "echo") == 0) {
        for (int i = 1; i < argc; i++) {
            if (i > 1) out_ch(out_fd, ' ');
            out_str(out_fd, argv[i]);
        }
        out_ch(out_fd, '\n');
        return 0;
    }
    if (m_strcmp(cmd, "ls") == 0) {
        int show_all = 0, long_fmt = 0;
        const char* target = "";
        for (int i = 1; i < argc; i++) {
            if (argv[i][0] == '-') {
                for (int k = 1; argv[i][k]; k++) {
                    if (argv[i][k] == 'a') show_all = 1;
                    if (argv[i][k] == 'l') long_fmt = 1;
                }
            } else target = argv[i];
        }
        char p[256]; resolve_path(target, p, sizeof(p));
        int fd = px_open(p, O_RDONLY | O_DIRECTORY, 0);
        if (fd < 0) { out_str(2, "ls: cannot open directory\n"); return 1; }
        uint8_t dbuf[2048]; int64_t n;
        while ((n = px_getdents64(fd, dbuf, sizeof(dbuf))) > 0) {
            int64_t pos = 0;
            while (pos < n) {
                struct px_dirent64* de = (struct px_dirent64*)(dbuf + pos);
                if (show_all || de->d_name[0] != '.') {
                    if (long_fmt) {
                        char fp[256]; m_strcpy(fp, p, sizeof(fp));
                        if (m_strcmp(fp, "/") != 0) m_strcat(fp, "/", sizeof(fp));
                        m_strcat(fp, de->d_name, sizeof(fp));
                        struct px_stat st;
                        int64_t sz = (px_stat(fp, &st) == 0) ? st.st_size : 0;
                        out_str(out_fd, de->d_type == 4 ? "drwxr-xr-x " : "-rw-r--r-- ");
                        out_num(out_fd, sz);
                        out_str(out_fd, "  ");
                    }
                    if (de->d_type == 4) out_str(out_fd, "\x1b[94m");
                    out_str(out_fd, de->d_name);
                    if (de->d_type == 4) out_str(out_fd, "/\x1b[0m");
                    out_str(out_fd, long_fmt ? "\n" : "  ");
                }
                pos += de->d_reclen;
            }
        }
        if (!long_fmt) out_ch(out_fd, '\n');
        px_close(fd);
        return 0;
    }
    if (m_strcmp(cmd, "cat") == 0) {
        if (argc < 2) {
            int64_t n;
            while ((n = px_read(in_fd, g_io_buf, sizeof(g_io_buf))) > 0) out_write(out_fd, (const char*)g_io_buf, (size_t)n);
            return 0;
        }
        for (int i = 1; i < argc; i++) {
            char p[256]; resolve_path(argv[i], p, sizeof(p));
            int fd = px_open(p, O_RDONLY, 0);
            if (fd < 0) { out_str(2, "cat: file not found\n"); return 1; }
            int64_t n;
            while ((n = px_read(fd, g_io_buf, sizeof(g_io_buf))) > 0) out_write(out_fd, (const char*)g_io_buf, (size_t)n);
            px_close(fd);
        }
        return 0;
    }
    if (m_strcmp(cmd, "touch") == 0) {
        if (argc < 2) return 1;
        char p[256]; resolve_path(argv[1], p, sizeof(p));
        int fd = px_open(p, O_CREAT | O_WRONLY, 0644);
        if (fd < 0) return 1;
        px_close(fd);
        return 0;
    }
    if (m_strcmp(cmd, "mkdir") == 0) {
        if (argc < 2) return 1;
        char p[256]; resolve_path(argv[1], p, sizeof(p));
        if (px_mkdir(p, 0755) < 0) { out_str(2, "mkdir: failed\n"); return 1; }
        return 0;
    }
    if (m_strcmp(cmd, "rm") == 0 || m_strcmp(cmd, "rmdir") == 0) {
        if (argc < 2) return 1;
        char p[256]; resolve_path(argv[argc - 1], p, sizeof(p));
        if (px_unlink(p) < 0) { out_str(2, "rm: failed\n"); return 1; }
        return 0;
    }
    if (m_strcmp(cmd, "cp") == 0 && argc >= 3) {
        char s[256], d[256]; resolve_path(argv[1], s, sizeof(s)); resolve_path(argv[2], d, sizeof(d));
        int f1 = px_open(s, O_RDONLY, 0); if (f1 < 0) return 1;
        int f2 = px_open(d, O_CREAT | O_WRONLY | O_TRUNC, 0644);
        if (f2 < 0) { px_close(f1); return 1; }
        int64_t n;
        while ((n = px_read(f1, g_io_buf, sizeof(g_io_buf))) > 0) px_write(f2, g_io_buf, (size_t)n);
        px_close(f1); px_close(f2);
        return 0;
    }
    if (m_strcmp(cmd, "mv") == 0 && argc >= 3) {
        char s[256], d[256]; resolve_path(argv[1], s, sizeof(s)); resolve_path(argv[2], d, sizeof(d));
        return px_rename(s, d) == 0 ? 0 : 1;
    }
    if (m_strcmp(cmd, "head") == 0 || m_strcmp(cmd, "wc") == 0 || m_strcmp(cmd, "grep") == 0) {
        int fd = in_fd; int need_close = 0;
        const char* pat = (m_strcmp(cmd, "grep") == 0 && argc >= 2) ? argv[1] : 0;
        const char* farg = (m_strcmp(cmd, "grep") == 0) ? (argc >= 3 ? argv[2] : 0) : (argc >= 2 ? argv[1] : 0);
        if (farg) {
            char p[256]; resolve_path(farg, p, sizeof(p));
            fd = px_open(p, O_RDONLY, 0); if (fd < 0) return 1;
            need_close = 1;
        }
        int64_t n = px_read(fd, g_io_buf, sizeof(g_io_buf) - 1);
        if (need_close) px_close(fd);
        if (n < 0) return 1;
        g_io_buf[n] = '\0';

        if (m_strcmp(cmd, "wc") == 0) {
            int64_t lines = 0, words = 0, in_w = 0;
            for (int64_t i = 0; i < n; i++) {
                if (g_io_buf[i] == '\n') lines++;
                if (g_io_buf[i] == ' ' || g_io_buf[i] == '\n' || g_io_buf[i] == '\t') in_w = 0;
                else if (!in_w) { in_w = 1; words++; }
            }
            out_num(out_fd, lines); out_ch(out_fd, ' ');
            out_num(out_fd, words); out_ch(out_fd, ' ');
            out_num(out_fd, n); out_ch(out_fd, '\n');
            return 0;
        }
        int lines = 0; int64_t start = 0;
        for (int64_t i = 0; i <= n; i++) {
            if (i == n || g_io_buf[i] == '\n') {
                g_io_buf[i] = '\0';
                const char* line = (const char*)&g_io_buf[start];
                if (m_strcmp(cmd, "head") == 0) {
                    if (lines < 10 && i > start) { out_str(out_fd, line); out_ch(out_fd, '\n'); lines++; }
                } else if (pat && m_strstr(line, pat)) {
                    out_str(out_fd, line); out_ch(out_fd, '\n');
                }
                start = i + 1;
            }
        }
        return 0;
    }
    if (m_strcmp(cmd, "tree") == 0) {
        char p[256]; resolve_path(argc > 1 ? argv[1] : "", p, sizeof(p));
        out_str(out_fd, "\x1b[94m"); out_str(out_fd, p); out_str(out_fd, "\x1b[0m\n");
        builtin_tree(out_fd, p, "", 0, 4);
        return 0;
    }
    if (m_strcmp(cmd, "ps") == 0) {
        PxTaskInfo list[128]; int cnt = sys_ps(list, 128);
        out_str(out_fd, "PID  CPU  TICKS  NAME\n");
        for (int i = 0; i < cnt; i++) {
            out_num(out_fd, list[i].id); out_str(out_fd, "    ");
            out_num(out_fd, list[i].cpu_id); out_str(out_fd, "    ");
            out_num(out_fd, (int64_t)list[i].ticks_used); out_str(out_fd, "      ");
            out_str(out_fd, list[i].name); out_ch(out_fd, '\n');
        }
        return 0;
    }
    if (m_strcmp(cmd, "cores") == 0) {
        PxCpuInfo cpus[16]; int n = sys_cores(cpus, 16);
        for (int i = 0; i < n; i++) {
            out_str(out_fd, "CPU #"); out_num(out_fd, cpus[i].cpu_id);
            out_str(out_fd, "  tasks="); out_num(out_fd, cpus[i].task_count);
            out_str(out_fd, "  ticks="); out_num(out_fd, (int64_t)cpus[i].ticks);
            out_ch(out_fd, '\n');
        }
        return 0;
    }
    if (m_strcmp(cmd, "mem") == 0 || m_strcmp(cmd, "free") == 0) {
        struct px_sysinfo si;
        if (px_sysinfo(&si) == 0) {
            out_str(out_fd, "MemTotal: "); out_num(out_fd, (int64_t)(si.totalram / 1048576)); out_str(out_fd, " MB\n");
            out_str(out_fd, "MemFree:  "); out_num(out_fd, (int64_t)(si.freeram / 1048576)); out_str(out_fd, " MB\n");
            out_str(out_fd, "Uptime:   "); out_num(out_fd, si.uptime); out_str(out_fd, " s\n");
        }
        return 0;
    }
    if (m_strcmp(cmd, "env") == 0) {
        for (int i = 0; i < g_env_cnt; i++) {
            out_str(out_fd, g_env[i].k); out_ch(out_fd, '='); out_str(out_fd, g_env[i].v); out_ch(out_fd, '\n');
        }
        return 0;
    }
    if (m_strcmp(cmd, "export") == 0 && argc >= 2) {
        char* eq = argv[1]; while (*eq && *eq != '=') eq++;
        if (*eq == '=') { *eq = '\0'; env_set(argv[1], eq + 1); }
        return 0;
    }
    if (m_strcmp(cmd, "unset") == 0 && argc >= 2) { env_unset(argv[1]); return 0; }
    if (m_strcmp(cmd, "alias") == 0) {
        if (argc < 2) {
            for (int i = 0; i < g_alias_cnt; i++) {
                out_str(out_fd, "alias "); out_str(out_fd, g_alias[i].k);
                out_str(out_fd, "='"); out_str(out_fd, g_alias[i].v); out_str(out_fd, "'\n");
            }
            return 0;
        }
        char* eq = argv[1]; while (*eq && *eq != '=') eq++;
        if (*eq == '=') { *eq = '\0'; alias_set(argv[1], eq + 1); }
        return 0;
    }
    if (m_strcmp(cmd, "history") == 0) {
        for (int i = 0; i < g_hist_cnt; i++) {
            out_num(out_fd, i + 1); out_str(out_fd, "  "); out_str(out_fd, g_hist[i]); out_ch(out_fd, '\n');
        }
        return 0;
    }
    if (m_strcmp(cmd, "sleep") == 0 && argc >= 2) {
        px_usleep((uint64_t)m_atoi(argv[1]) * 1000000ULL);
        return 0;
    }
    if (m_strcmp(cmd, "jobs") == 0) {
        for (int i = 0; i < MSH_MAX_JOBS; i++) {
            if (g_jobs[i].active) {
                out_ch(out_fd, '['); out_num(out_fd, g_jobs[i].tid); out_str(out_fd, "] ");
                out_str(out_fd, g_jobs[i].cmd); out_ch(out_fd, '\n');
            }
        }
        return 0;
    }
    if (m_strcmp(cmd, "kill") == 0 && argc >= 2) {
        int pid = (int)m_atoi(argv[argc - 1]);
        return px_kill(pid, SIGTERM) == 0 ? 0 : 1;
    }
    if (m_strcmp(cmd, "whoami") == 0) {
        AuthDB db; auth_db_load(&db);
        uint32_t uid = (uint32_t)px_getuid();
        int idx = auth_find_by_uid(&db, uid);
        out_str(out_fd, idx >= 0 ? db.users[idx].username : (uid == 0 ? "root" : "user"));
        out_ch(out_fd, '\n');
        return 0;
    }
    if (m_strcmp(cmd, "id") == 0) {
        AuthDB db; auth_db_load(&db);
        uint32_t uid = (uint32_t)px_getuid();
        uint32_t gid = (uint32_t)px_getgid();
        int idx = auth_find_by_uid(&db, uid);
        const char* uname = (idx >= 0) ? db.users[idx].username : (uid == 0 ? "root" : "user");
        const char* role  = (idx >= 0) ? db.users[idx].role : (uid == 0 ? "admin" : "user");
        out_str(out_fd, "uid="); out_num(out_fd, uid);
        out_ch(out_fd, '('); out_str(out_fd, uname); out_str(out_fd, ") ");
        out_str(out_fd, "gid="); out_num(out_fd, gid);
        out_ch(out_fd, '('); out_str(out_fd, uname); out_str(out_fd, ") ");
        out_str(out_fd, "role="); out_str(out_fd, role); out_ch(out_fd, '\n');
        return 0;
    }
    if (m_strcmp(cmd, "users") == 0) {
        AuthDB db; auth_db_load(&db);
        for (int i = 0; i < db.count; i++) {
            out_str(out_fd, db.users[i].username);
            out_str(out_fd, " (uid="); out_num(out_fd, db.users[i].uid);
            out_str(out_fd, ", gid="); out_num(out_fd, db.users[i].gid);
            out_str(out_fd, ", role="); out_str(out_fd, db.users[i].role);
            out_str(out_fd, ")\n");
        }
        return 0;
    }
    if (m_strcmp(cmd, "passwd") == 0) {
        AuthDB db; auth_db_load(&db);
        uint32_t cur_uid = (uint32_t)px_getuid();
        int cur_idx = auth_find_by_uid(&db, cur_uid);
        const char* target = (argc >= 2) ? argv[1] : (cur_idx >= 0 ? db.users[cur_idx].username : "root");
        int tidx = auth_find_user(&db, target);
        if (tidx < 0) { out_str(2, "passwd: user not found\n"); return 1; }
        if (cur_uid != 0 && db.users[tidx].uid != cur_uid) {
            out_str(2, "passwd: permission denied\n");
            return 1;
        }
        if (cur_uid != 0) {
            char cur_p[AUTH_PASS_MAX];
            msh_read_secret("Current password: ", cur_p, sizeof(cur_p));
            bool ok = auth_verify_password(cur_p, db.users[tidx].salt_hex, db.users[tidx].hash_hex);
            auth_secure_zero(cur_p, sizeof(cur_p));
            if (!ok) {
                out_str(2, "passwd: incorrect password\n");
                return 1;
            }
        }
        char p1[AUTH_PASS_MAX], p2[AUTH_PASS_MAX];
        msh_read_secret("New password: ", p1, sizeof(p1));
        msh_read_secret("Confirm password: ", p2, sizeof(p2));
        bool match = (p1[0] != '\0' && m_strcmp(p1, p2) == 0);
        auth_secure_zero(p2, sizeof(p2));
        if (!match) {
            auth_secure_zero(p1, sizeof(p1));
            out_str(2, "passwd: passwords do not match or empty\n");
            return 1;
        }
        bool saved = auth_set_password(&db, target, p1);
        auth_secure_zero(p1, sizeof(p1));
        if (!saved) {
            out_str(2, "passwd: failed to save\n");
            return 1;
        }
        out_str(out_fd, "passwd: password updated (SHA-256)\n");
        return 0;
    }
    if (m_strcmp(cmd, "useradd") == 0) {
        if ((uint32_t)px_getuid() != 0) {
            out_str(2, "useradd: permission denied (root required)\n");
            return 1;
        }
        if (argc < 2) { out_str(out_fd, "usage: useradd <name> [root|user]\n"); return 1; }
        AuthDB db; auth_db_load(&db);
        const char* role = (argc >= 3) ? argv[2] : "user";
        char p1[AUTH_PASS_MAX], p2[AUTH_PASS_MAX];
        msh_read_secret("Password: ", p1, sizeof(p1));
        msh_read_secret("Confirm password: ", p2, sizeof(p2));
        bool match = (p1[0] != '\0' && m_strcmp(p1, p2) == 0);
        auth_secure_zero(p2, sizeof(p2));
        if (!match) {
            auth_secure_zero(p1, sizeof(p1));
            out_str(2, "useradd: passwords do not match or empty\n");
            return 1;
        }
        bool created = auth_create_user(&db, argv[1], role, p1);
        auth_secure_zero(p1, sizeof(p1));
        if (!created) {
            out_str(2, "useradd: failed (invalid name or user exists)\n");
            return 1;
        }
        out_str(out_fd, "useradd: user created (SHA-256)\n");
        return 0;
    }
    if (m_strcmp(cmd, "su") == 0) {
        AuthDB db; auth_db_load(&db);
        const char* target = (argc >= 2) ? argv[1] : "root";
        int tidx = auth_find_user(&db, target);
        if (tidx < 0) { out_str(2, "su: user not found\n"); return 1; }
        if ((uint32_t)px_getuid() != 0) {
            char pass[AUTH_PASS_MAX];
            msh_read_secret("Password: ", pass, sizeof(pass));
            bool ok = auth_verify_password(pass, db.users[tidx].salt_hex, db.users[tidx].hash_hex);
            auth_secure_zero(pass, sizeof(pass));
            if (!ok) {
                out_str(2, "su: authentication failure\n");
                return 1;
            }
        }
        if (px_setgid((int)db.users[tidx].gid) < 0 || px_setuid((int)db.users[tidx].uid) < 0) {
            out_str(2, "su: failed to switch credentials\n");
            return 1;
        }
        env_set("USER", db.users[tidx].username);
        out_str(out_fd, "Switched to "); out_str(out_fd, db.users[tidx].username); out_ch(out_fd, '\n');
        return 0;
    }
    if (m_strcmp(cmd, "which") == 0 && argc >= 2) {
        for (int i = 0; g_builtins[i][0]; i++) {
            if (m_strcmp(argv[1], g_builtins[i]) == 0) {
                out_str(out_fd, argv[1]); out_str(out_fd, ": msh built-in\n"); return 0;
            }
        }
        char p[256];
        m_strcpy(p, "/apps/core/", sizeof(p)); m_strcat(p, argv[1], sizeof(p));
        if (px_access(p, 0) == 0) { out_str(out_fd, p); out_ch(out_fd, '\n'); return 0; }
        m_strcpy(p, "/", sizeof(p)); m_strcat(p, argv[1], sizeof(p));
        if (px_access(p, 0) == 0) { out_str(out_fd, p); out_ch(out_fd, '\n'); return 0; }
        return 1;
    }

    char bin_path[256];
    if (cmd[0] == '.' && cmd[1] == '/') resolve_path(cmd + 2, bin_path, sizeof(bin_path));
    else if (cmd[0] == '/') resolve_path(cmd, bin_path, sizeof(bin_path));
    else {
        m_strcpy(bin_path, "/apps/core/", sizeof(bin_path)); m_strcat(bin_path, cmd, sizeof(bin_path));
        if (px_access(bin_path, 0) != 0) {
            m_strcpy(bin_path, "/", sizeof(bin_path)); m_strcat(bin_path, cmd, sizeof(bin_path));
        }
    }

    char args[256]; args[0] = '\0';
    for (int i = 1; i < argc; i++) {
        if (i > 1) m_strcat(args, " ", sizeof(args));
        m_strcat(args, argv[i], sizeof(args));
    }

    int tid = sys_spawn_args(bin_path, args[0] ? args : 0);
    if (tid < 0) {
        out_str(2, "\x1b[31mmsh: command not found: \x1b[0m");
        out_str(2, cmd); out_ch(2, '\n');
        return 127;
    }
    if (bg) {
        for (int i = 0; i < MSH_MAX_JOBS; i++) {
            if (!g_jobs[i].active) {
                g_jobs[i].active = 1; g_jobs[i].tid = tid;
                m_strcpy(g_jobs[i].cmd, cmd, 64);
                break;
            }
        }
        out_str(out_fd, "[bg tid="); out_num(out_fd, tid); out_str(out_fd, "]\n");
        return 0;
    }
    return (int)sys_wait(tid);
}

static int run_segment(char* seg) {
    static char exp[MSH_MAX_LINE * 2];
    size_t ep = 0;
    int in_sq = 0;
    for (size_t i = 0; seg[i] && ep < sizeof(exp) - 2; ) {
        if (seg[i] == '\'') { in_sq = !in_sq; exp[ep++] = seg[i++]; continue; }
        if (!in_sq && seg[i] == '$') {
            i++;
            if (seg[i] == '?') {
                char b[16]; m_itoa(g_last_status, b);
                for (int k = 0; b[k] && ep < sizeof(exp) - 2; k++) exp[ep++] = b[k];
                i++;
            } else if (seg[i] == '$') {
                char b[16]; m_itoa(px_getpid(), b);
                for (int k = 0; b[k] && ep < sizeof(exp) - 2; k++) exp[ep++] = b[k];
                i++;
            } else {
                char vn[32]; int vp = 0;
                while ((seg[i] >= 'A' && seg[i] <= 'Z') || (seg[i] >= 'a' && seg[i] <= 'z') ||
                       (seg[i] >= '0' && seg[i] <= '9') || seg[i] == '_') {
                    if (vp < 31) vn[vp++] = seg[i];
                    i++;
                }
                vn[vp] = '\0';
                const char* val = env_get(vn);
                if (val) for (int k = 0; val[k] && ep < sizeof(exp) - 2; k++) exp[ep++] = val[k];
            }
            continue;
        }
        exp[ep++] = seg[i++];
    }
    exp[ep] = '\0';

    char* argv[MSH_MAX_ARGS]; int argc = 0;
    const char* redir_out = 0; int redir_app = 0;
    const char* redir_in = 0;
    int bg = 0;

    size_t i = 0;
    while (exp[i] && argc < MSH_MAX_ARGS - 1) {
        while (exp[i] == ' ' || exp[i] == '\t') exp[i++] = '\0';
        if (!exp[i]) break;
        if (exp[i] == '>' || exp[i] == '<') {
            int is_out = (exp[i] == '>');
            int app = (is_out && exp[i + 1] == '>');
            i += app ? 2 : 1;
            while (exp[i] == ' ' || exp[i] == '\t') i++;
            const char* fn = &exp[i];
            while (exp[i] && exp[i] != ' ' && exp[i] != '\t') i++;
            if (exp[i]) exp[i++] = '\0';
            if (is_out) { redir_out = fn; redir_app = app; }
            else redir_in = fn;
            continue;
        }
        if (exp[i] == '"' || exp[i] == '\'') {
            char q = exp[i++];
            argv[argc++] = &exp[i];
            while (exp[i] && exp[i] != q) i++;
            if (exp[i] == q) exp[i++] = '\0';
        } else {
            argv[argc++] = &exp[i];
            while (exp[i] && exp[i] != ' ' && exp[i] != '\t' && exp[i] != '>' && exp[i] != '<') i++;
        }
    }
    if (argc > 0 && m_strcmp(argv[argc - 1], "&") == 0) { bg = 1; argc--; }
    argv[argc] = 0;

    int in_fd = 0, out_fd = 1;
    if (redir_in) {
        char p[256]; resolve_path(redir_in, p, sizeof(p));
        in_fd = px_open(p, O_RDONLY, 0);
        if (in_fd < 0) { out_str(2, "msh: cannot open input file\n"); return 1; }
    }
    if (redir_out) {
        char p[256]; resolve_path(redir_out, p, sizeof(p));
        int fl = O_CREAT | O_WRONLY | (redir_app ? O_APPEND : O_TRUNC);
        out_fd = px_open(p, fl, 0644);
        if (out_fd < 0) { if (in_fd > 0) px_close(in_fd); out_str(2, "msh: cannot open output file\n"); return 1; }
    }

    int rc = exec_single(argc, argv, in_fd, out_fd, bg);
    if (in_fd > 0) px_close(in_fd);
    if (out_fd > 1) px_close(out_fd);
    return rc;
}

static void eval_line(char* line) {
    char* cur = line;
    int last_rc = 0;
    int skip_next = 0;

    while (*cur) {
        char* seg = cur;
        int op = 0;
        int q = 0;
        while (*cur) {
            if (*cur == '"' || *cur == '\'') q = !q;
            else if (!q) {
                if (*cur == ';') { op = 1; *cur++ = '\0'; break; }
                if (cur[0] == '&' && cur[1] == '&') { op = 2; *cur = '\0'; cur += 2; break; }
                if (cur[0] == '|' && cur[1] == '|') { op = 3; *cur = '\0'; cur += 2; break; }
            }
            cur++;
        }
        if (!skip_next) last_rc = run_segment(seg);
        g_last_status = last_rc;
        skip_next = (op == 2 && last_rc != 0) || (op == 3 && last_rc == 0);
        if (op == 0) break;
    }
}

static void run_autostart(void) {
    int fd = px_open("/config/autostart.sh", O_RDONLY, 0);
    if (fd < 0) return;
    int64_t n = px_read(fd, g_io_buf, sizeof(g_io_buf) - 1);
    px_close(fd);
    if (n <= 0) return;
    g_io_buf[n] = '\0';

    int64_t start = 0;
    for (int64_t i = 0; i <= n; i++) {
        if (i == n || g_io_buf[i] == '\n') {
            g_io_buf[i] = '\0';
            char* line = (char*)&g_io_buf[start];
            while (*line == ' ' || *line == '\t') line++;
            if (*line && *line != '#') eval_line(line);
            start = i + 1;
        }
    }
    /* Если автозапуск стартовал /de, ждем его, чтобы не перехватывать ввод у mterm */
    for (int j = 0; j < MSH_MAX_JOBS; j++) {
        if (g_jobs[j].active && (m_strcmp(g_jobs[j].cmd, "/de") == 0 || m_strcmp(g_jobs[j].cmd, "de") == 0)) {
            sys_wait(g_jobs[j].tid);
            g_jobs[j].active = 0;
        }
    }
}

static void redraw_prompt(const char* buf, int len, int cur) {
    out_str(1, "\r\x1b[2K");
    out_str(1, "\x1b[96mpillarix\x1b[0m:\x1b[94m");
    out_str(1, g_cwd);
    out_str(1, "\x1b[0m ");
    if (g_last_status != 0) {
        out_str(1, "\x1b[31m["); out_num(1, g_last_status); out_str(1, "]\x1b[0m ");
    }
    out_str(1, "\x1b[95m>\x1b[0m ");

    int i = 0;
    while (i < len && buf[i] == ' ') { out_ch(1, ' '); i++; }
    int cs = i;
    while (i < len && buf[i] != ' ') i++;
    if (i > cs) {
        char first[64]; int fl = (i - cs < 63) ? (i - cs) : 63;
        for (int k = 0; k < fl; k++) first[k] = buf[cs + k];
        first[fl] = '\0';
        out_str(1, is_known_cmd(first) ? "\x1b[92m" : "\x1b[31m");
        out_write(1, &buf[cs], (size_t)(i - cs));
        out_str(1, "\x1b[0m");
    }
    int in_q = 0;
    for (; i < len; i++) {
        if (buf[i] == '"' || buf[i] == '\'') {
            in_q = !in_q;
            out_str(1, in_q ? "\x1b[33m" : "\x1b[0m");
            out_ch(1, buf[i]);
            if (!in_q) out_str(1, "\x1b[0m");
        } else if (!in_q && buf[i] == '-' && i > 0 && buf[i - 1] == ' ') {
            out_str(1, "\x1b[36m-");
            while (i + 1 < len && buf[i + 1] != ' ') { i++; out_ch(1, buf[i]); }
            out_str(1, "\x1b[0m");
        } else {
            out_ch(1, buf[i]);
        }
    }
    out_str(1, "\x1b[0m");
    int back = len - cur;
    if (back > 0) {
        out_str(1, "\x1b["); out_num(1, back); out_ch(1, 'D');
    }
}

static void do_tab_complete(char* buf, int* len, int* cur) {
    int start = *cur;
    while (start > 0 && buf[start - 1] != ' ') start--;
    int plen = *cur - start;
    if (plen <= 0) return;

    char pfx[64]; int pl = plen < 63 ? plen : 63;
    for (int i = 0; i < pl; i++) pfx[i] = buf[start + i];
    pfx[pl] = '\0';

    const char* match = 0;
    if (start == 0) {
        for (int i = 0; g_builtins[i][0]; i++) {
            if (m_strncmp(g_builtins[i], pfx, (size_t)pl) == 0) { match = g_builtins[i]; break; }
        }
    }
    static char file_match[64];
    if (!match) {
        int fd = px_open(g_cwd, O_RDONLY | O_DIRECTORY, 0);
        if (fd >= 0) {
            uint8_t dbuf[1024];
            int64_t n = px_getdents64(fd, dbuf, sizeof(dbuf));
            int64_t pos = 0;
            while (pos < n) {
                struct px_dirent64* de = (struct px_dirent64*)(dbuf + pos);
                if (m_strncmp(de->d_name, pfx, (size_t)pl) == 0) {
                    m_strcpy(file_match, de->d_name, sizeof(file_match));
                    if (de->d_type == 4) m_strcat(file_match, "/", sizeof(file_match));
                    match = file_match;
                    break;
                }
                pos += de->d_reclen;
            }
            px_close(fd);
        }
    }
    if (match) {
        const char* rest = match + pl;
        int rlen = (int)m_strlen(rest);
        if (*len + rlen < MSH_MAX_LINE - 2) {
            for (int i = *len; i >= *cur; i--) buf[i + rlen] = buf[i];
            for (int i = 0; i < rlen; i++) buf[*cur + i] = rest[i];
            *len += rlen; *cur += rlen;
            buf[*len] = '\0';
        }
    }
}

int main(int argc, char** argv) {
    int is_login = (argc >= 2 && m_strcmp(argv[1], "--no-autostart") == 0) ? 0 : 1;

    env_set("HOME", "/");
    env_set("PATH", "/:/apps/core:/apps/GUI:/system/bin");
    env_set("TERM", "xterm-256color");
    env_set("SHELL", "/apps/core/msh");
    env_set("PWD", "/");
    alias_set("ll", "ls -l");
    alias_set("la", "ls -a");
    alias_set("cls", "clear");

    struct px_termios orig_t, raw_t;
    if (px_tcgetattr(0, &orig_t) == 0) {
        raw_t = orig_t;
        raw_t.c_lflag &= ~(uint32_t)(ICANON | ECHO);
        px_tcsetattr(0, TCSANOW, &raw_t);
    }

    out_str(1, "\x1b[96mmsh\x1b[0m - Pillarix Modern Shell ready. Type \x1b[32mhelp\x1b[0m.\n");

    if (is_login) {
        run_autostart();
    }

    char line[MSH_MAX_LINE];
    while (g_running) {
        int len = 0, cur = 0, hidx = g_hist_cnt;
        line[0] = '\0';
        redraw_prompt(line, len, cur);

        for (;;) {
            uint8_t ch = 0;
            if (px_read(0, &ch, 1) <= 0) { px_sched_yield(); continue; }

            if (ch == '\r' || ch == '\n') {
                out_ch(1, '\n');
                line[len] = '\0';
                if (len > 0) { hist_add(line); eval_line(line); }
                break;
            }
            if (ch == 0x1B) {
                uint8_t s1 = 0, s2 = 0;
                if (px_read(0, &s1, 1) > 0 && s1 == '[') {
                    if (px_read(0, &s2, 1) > 0) {
                        if (s2 == 'A' && hidx > 0) {
                            hidx--; m_strcpy(line, g_hist[hidx], MSH_MAX_LINE);
                            len = (int)m_strlen(line); cur = len;
                        } else if (s2 == 'B') {
                            if (hidx < g_hist_cnt - 1) {
                                hidx++; m_strcpy(line, g_hist[hidx], MSH_MAX_LINE);
                            } else { hidx = g_hist_cnt; line[0] = '\0'; }
                            len = (int)m_strlen(line); cur = len;
                        } else if (s2 == 'C' && cur < len) cur++;
                        else if (s2 == 'D' && cur > 0) cur--;
                        else if (s2 == 'H') cur = 0;
                        else if (s2 == 'F') cur = len;
                        else if (s2 == '3') {
                            uint8_t s3 = 0;
                            if (px_read(0, &s3, 1) > 0 && s3 == '~' && cur < len) {
                                for (int i = cur; i < len - 1; i++) line[i] = line[i + 1];
                                len--; line[len] = '\0';
                            }
                        }
                        redraw_prompt(line, len, cur);
                    }
                }
                continue;
            }
            if (ch == 0x7F || ch == 0x08) {
                if (cur > 0) {
                    for (int i = cur - 1; i < len - 1; i++) line[i] = line[i + 1];
                    len--; cur--; line[len] = '\0';
                    redraw_prompt(line, len, cur);
                }
            } else if (ch == '\t') {
                do_tab_complete(line, &len, &cur);
                redraw_prompt(line, len, cur);
            } else if (ch == 1) { cur = 0; redraw_prompt(line, len, cur); }
            else if (ch == 5) { cur = len; redraw_prompt(line, len, cur); }
            else if (ch == 11) { len = cur; line[len] = '\0'; redraw_prompt(line, len, cur); }
            else if (ch == 21) {
                for (int i = 0; i < len - cur; i++) line[i] = line[cur + i];
                len -= cur; cur = 0; line[len] = '\0';
                redraw_prompt(line, len, cur);
            } else if (ch == 12) {
                out_str(1, "\x1b[2J\x1b[H");
                redraw_prompt(line, len, cur);
            } else if (ch >= 32 && ch < 127 && len < MSH_MAX_LINE - 2) {
                for (int i = len; i > cur; i--) line[i] = line[i - 1];
                line[cur++] = (char)ch; line[++len] = '\0';
                redraw_prompt(line, len, cur);
            }
        }
    }

    px_tcsetattr(0, TCSANOW, &orig_t);
    return g_last_status;
}
