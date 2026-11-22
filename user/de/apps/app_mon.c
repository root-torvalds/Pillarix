#include "app_gfx.h"

static uint64_t prev_cpu_ticks[8];
static uint64_t prev_busy_ticks[8];
static int32_t  core_pct[8];
static bool     mon_inited = false;

static void sample_cpu_load(PxCpuInfo* cpus, int ncpu, PxTaskInfo* tasks, int ntasks) {
    uint64_t cur_busy[8];
    for (int i = 0; i < 8; i++) cur_busy[i] = 0;

    for (int t = 0; t < ntasks; t++) {
        int c = tasks[t].cpu_id;
        if (c >= 0 && c < 8) {
            cur_busy[c] += tasks[t].ticks_used;
        }
    }

    if (!mon_inited) {
        for (int i = 0; i < ncpu && i < 8; i++) {
            prev_cpu_ticks[i] = cpus[i].ticks;
            prev_busy_ticks[i] = cur_busy[i];
            core_pct[i] = (cpus[i].task_count > 0) ? (int32_t)(cpus[i].task_count * 25) : 4;
            if (core_pct[i] > 100) core_pct[i] = 100;
        }
        mon_inited = true;
        return;
    }

    for (int i = 0; i < ncpu && i < 8; i++) {
        uint64_t dt = (cpus[i].ticks >= prev_cpu_ticks[i]) ? (cpus[i].ticks - prev_cpu_ticks[i]) : 0;
        uint64_t db = (cur_busy[i] >= prev_busy_ticks[i]) ? (cur_busy[i] - prev_busy_ticks[i]) : 0;
        prev_cpu_ticks[i] = cpus[i].ticks;
        prev_busy_ticks[i] = cur_busy[i];

        int32_t raw_pct = 0;
        if (dt > 0) {
            raw_pct = (int32_t)((db * 100) / dt);
        } else if (cpus[i].task_count > 0) {
            raw_pct = (int32_t)(cpus[i].task_count * 25);
        }
        if (raw_pct < 2 && cpus[i].task_count > 0) raw_pct = 8;
        if (raw_pct > 100) raw_pct = 100;

        /* Плавное сглаживание полоски (EMA) */
        core_pct[i] = (core_pct[i] * 2 + raw_pct) / 3;
        if (core_pct[i] < 2) core_pct[i] = 2;
        if (core_pct[i] > 100) core_pct[i] = 100;
    }
}

static void render(DeWindowIpc* ipc) {
    int32_t w = ipc->win_w;
    int32_t h = ipc->win_h;
    uint32_t accent = ipc->accent_rgb ? ipc->accent_rgb : app_rgb(61, 174, 233);

    PxCpuInfo cpus[8];
    int ncpu = sys_cores(cpus, 8);
    if (ncpu <= 0) ncpu = 1;

    PxTaskInfo tasks[16];
    int ntasks = sys_ps(tasks, 16);
    if (ntasks < 0) ntasks = 0;

    sample_cpu_load(cpus, ncpu, tasks, ntasks);

    app_begin(ipc);
    app_fill_rect(ipc, 0, 0, w, h, app_rgb(27, 31, 39));
    app_draw_text(ipc, "CPU Cores & EEVDF Load", 20, 28, 238, 242, 248);

    int32_t bar_max_w = w - 180;
    if (bar_max_w < 80) bar_max_w = 80;

    for (int i = 0; i < ncpu && i < 6; i++) {
        int32_t cy = 44 + i * 28;
        char lbl[24], nb[8], pb[8];
        de_itoa(i, nb);
        de_strcpy(lbl, "Core ", 24); de_strcat(lbl, nb, 24);
        app_draw_text(ipc, lbl, 20, cy + 16, 152, 162, 182);

        app_fill_rect(ipc, 96, cy + 2, bar_max_w, 16, app_rgb(42, 48, 60));

        int32_t pct = core_pct[i];
        int32_t bar_w = (bar_max_w * pct) / 100;
        if (bar_w < 4) bar_w = 4;

        uint32_t bar_col = accent;
        if (pct >= 80) bar_col = app_rgb(235, 92, 108);
        else if (pct >= 50) bar_col = app_rgb(244, 182, 68);

        app_fill_rect(ipc, 96, cy + 2, bar_w, 16, bar_col);

        de_itoa(pct, pb);
        de_strcat(pb, "%", 8);
        app_draw_text(ipc, pb, 106 + bar_max_w, cy + 16, 220, 228, 240);
    }

    int32_t py_base = 44 + (ncpu > 6 ? 6 : ncpu) * 28 + 20;
    app_draw_text(ipc, "Active Processes (sys_ps)", 20, py_base, 238, 242, 248);

    for (int i = 0; i < ntasks && i < 10; i++) {
        int32_t ty = py_base + 14 + i * 26;
        if (ty + 22 > h) break;
        app_fill_rect(ipc, 20, ty, w - 40, 22, app_rgb(36, 42, 52));
        char row[64], idb[8], cpub[8];
        de_itoa(tasks[i].id, idb);
        de_itoa(tasks[i].cpu_id, cpub);
        de_strcpy(row, "#", 64); de_strcat(row, idb, 64);
        de_strcat(row, "  CPU", 64); de_strcat(row, cpub, 64);
        de_strcat(row, "  ", 64); de_strcat(row, tasks[i].name, 64);
        app_draw_text(ipc, row, 32, ty + 16, 238, 242, 248);
    }
    app_commit(ipc);
}

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    int shm_id = de_atoi(argv[1]);
    DeWindowIpc* ipc = (DeWindowIpc*)sys_shm_map(shm_id);
    if (!ipc || ipc->magic != DE_IPC_MAGIC) return 1;

    app_font_init();
    uint64_t last_t = sys_get_ticks();
    int32_t last_w = ipc->win_w, last_h = ipc->win_h;
    render(ipc);

    while (!ipc->close_req) {
        uint64_t now = sys_get_ticks();
        if (now - last_t >= 25 || ipc->win_w != last_w || ipc->win_h != last_h) {
            last_t = now;
            last_w = ipc->win_w; last_h = ipc->win_h;
            render(ipc);
        }
        sys_yield();
    }
    return 0;
}
