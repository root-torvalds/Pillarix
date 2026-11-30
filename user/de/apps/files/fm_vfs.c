#include "fm_vfs.h"
#include "de_types.h"

static char fm_tolower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int fm_strcasecmp(const char* a, const char* b) {
    while (*a && *b) {
        char ca = fm_tolower(*a++);
        char cb = fm_tolower(*b++);
        if (ca != cb) return (unsigned char)ca - (unsigned char)cb;
    }
    return (unsigned char)fm_tolower(*a) - (unsigned char)fm_tolower(*b);
}

static bool fm_contains_ci(const char* hay, const char* needle) {
    if (!needle || !needle[0]) return true;
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (needle[j] && hay[i + j] &&
               fm_tolower(hay[i + j]) == fm_tolower(needle[j])) {
            j++;
        }
        if (!needle[j]) return true;
    }
    return false;
}

void fm_join_path(const char* dir, const char* name, char* out, int max_len) {
    de_strcpy(out, dir, max_len);
    int len = de_strlen(out);
    if (len > 0 && out[len - 1] != '/') de_strcat(out, "/", max_len);
    de_strcat(out, name, max_len);
}

void fm_parent_path(const char* path, char* out, int max_len) {
    de_strcpy(out, path, max_len);
    int len = de_strlen(out);
    if (len <= 1) {
        de_strcpy(out, "/", max_len);
        return;
    }
    if (out[len - 1] == '/') out[--len] = '\0';
    int last = -1;
    for (int i = len - 1; i >= 0; i--) {
        if (out[i] == '/') { last = i; break; }
    }
    if (last <= 0) de_strcpy(out, "/", max_len);
    else out[last] = '\0';
}

const char* fm_basename(const char* path) {
    int last = -1;
    for (int i = 0; path[i]; i++) {
        if (path[i] == '/') last = i;
    }
    return (last >= 0) ? (path + last + 1) : path;
}

static void fm_utoa(uint32_t v, char* out) {
    char tmp[16];
    int n = 0;
    if (v == 0) { out[0] = '0'; out[1] = '\0'; return; }
    while (v > 0 && n < 15) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    out[n] = '\0';
}

void fm_format_size(uint32_t size, char* out, int max_len) {
    char num[16];
    if (size < 1024) {
        fm_utoa(size, num);
        de_strcpy(out, num, max_len);
        de_strcat(out, " B", max_len);
    } else if (size < 1024 * 1024) {
        fm_utoa(size / 1024, num);
        de_strcpy(out, num, max_len);
        de_strcat(out, " KB", max_len);
    } else {
        fm_utoa(size / (1024 * 1024), num);
        de_strcpy(out, num, max_len);
        de_strcat(out, " MB", max_len);
    }
}

const char* fm_file_type_label(const FmItem* it) {
    if (it->file_type == 2) return "Folder";
    if (de_ends_with(it->name, ".plx")) return "PLX App";
    if (de_ends_with(it->name, ".elf")) return "ELF Binary";
    if (de_ends_with(it->name, ".bin")) return "Binary Data";
    if (de_ends_with(it->name, ".sh"))  return "Shell Script";
    if (de_ends_with(it->name, ".txt") || de_ends_with(it->name, ".md")) return "Text File";
    if (de_ends_with(it->name, ".cfg") || de_ends_with(it->name, ".conf") || de_ends_with(it->name, ".lnk"))
        return "Config";
    return "File";
}

void fm_pane_init(FmPane* p, const char* path) {
    de_strcpy(p->cwd, path, FM_PATH_MAX);
    de_strcpy(p->history[0], path, FM_PATH_MAX);
    p->hist_len = 1;
    p->hist_pos = 0;
    p->count = 0;
    p->filtered_count = 0;
    p->scroll = 0;
    p->selected = -1;
    p->hovered = -1;
}

void fm_pane_navigate(FmPane* p, const char* path, bool record_hist) {
    de_strcpy(p->cwd, path, FM_PATH_MAX);
    p->scroll = 0;
    p->selected = -1;
    if (record_hist) {
        if (p->hist_pos + 1 < FM_MAX_HIST) {
            p->hist_pos++;
            de_strcpy(p->history[p->hist_pos], path, FM_PATH_MAX);
            p->hist_len = p->hist_pos + 1;
        }
    }
}

void fm_pane_back(FmPane* p) {
    if (p->hist_pos > 0) {
        p->hist_pos--;
        de_strcpy(p->cwd, p->history[p->hist_pos], FM_PATH_MAX);
        p->scroll = 0;
        p->selected = -1;
    }
}

void fm_pane_forward(FmPane* p) {
    if (p->hist_pos + 1 < p->hist_len) {
        p->hist_pos++;
        de_strcpy(p->cwd, p->history[p->hist_pos], FM_PATH_MAX);
        p->scroll = 0;
        p->selected = -1;
    }
}

void fm_pane_up(FmPane* p) {
    char parent[FM_PATH_MAX];
    fm_parent_path(p->cwd, parent, FM_PATH_MAX);
    if (de_strcmp(parent, p->cwd) != 0) {
        fm_pane_navigate(p, parent, true);
    }
}

static uint8_t probe_buf[65536];

void fm_pane_refresh(FmPane* p, const char* filter, FmSortMode sort, bool desc, bool show_hidden) {
    PxDirEntry raw[FM_MAX_ITEMS];
    int n = fs_list(p->cwd, raw, FM_MAX_ITEMS);
    if (n < 0) n = 0;

    p->count = 0;
    for (int i = 0; i < n && p->count < FM_MAX_ITEMS; i++) {
        if (de_strcmp(raw[i].name, ".") == 0 || de_strcmp(raw[i].name, "..") == 0) continue;
        FmItem* it = &p->items[p->count++];
        de_strcpy(it->name, raw[i].name, 256);
        it->file_type = raw[i].file_type;
        it->size = 0;

        if (it->file_type != 2) {
            char full[FM_PATH_MAX];
            fm_join_path(p->cwd, it->name, full, FM_PATH_MAX);
            int sz = fs_read(full, probe_buf, sizeof(probe_buf));
            if (sz > 0) it->size = (uint32_t)sz;
        }
    }
    fm_pane_apply_filter(p, filter, sort, desc, show_hidden);
}

static int cmp_items(const FmItem* a, const FmItem* b, FmSortMode sort, bool desc) {
    if (a->file_type != b->file_type) {
        return (a->file_type == 2) ? -1 : 1; /* каталоги всегда первые */
    }
    int r = 0;
    if (sort == SORT_SIZE) {
        if (a->size < b->size) r = -1;
        else if (a->size > b->size) r = 1;
        else r = fm_strcasecmp(a->name, b->name);
    } else if (sort == SORT_TYPE) {
        r = fm_strcasecmp(fm_file_type_label(a), fm_file_type_label(b));
        if (r == 0) r = fm_strcasecmp(a->name, b->name);
    } else {
        r = fm_strcasecmp(a->name, b->name);
    }
    return desc ? -r : r;
}

void fm_pane_apply_filter(FmPane* p, const char* filter, FmSortMode sort, bool desc, bool show_hidden) {
    p->filtered_count = 0;
    for (int i = 0; i < p->count; i++) {
        const char* name = p->items[i].name;
        if (!show_hidden && name[0] == '.') continue;
        if (!fm_contains_ci(name, filter)) continue;
        p->filtered[p->filtered_count++] = i;
    }

    for (int i = 0; i < p->filtered_count - 1; i++) {
        for (int j = i + 1; j < p->filtered_count; j++) {
            const FmItem* ia = &p->items[p->filtered[i]];
            const FmItem* ib = &p->items[p->filtered[j]];
            if (cmp_items(ia, ib, sort, desc) > 0) {
                int tmp = p->filtered[i];
                p->filtered[i] = p->filtered[j];
                p->filtered[j] = tmp;
            }
        }
    }
    if (p->selected >= p->filtered_count) p->selected = p->filtered_count - 1;
}

int fm_copy_recursive(const char* src, const char* dst) {
    if (fs_is_dir(src) > 0) {
        fs_mkdir(dst);
        PxDirEntry entries[64];
        int n = fs_list(src, entries, 64);
        for (int i = 0; i < n; i++) {
            if (de_strcmp(entries[i].name, ".") == 0 || de_strcmp(entries[i].name, "..") == 0) continue;
            char s_sub[FM_PATH_MAX], d_sub[FM_PATH_MAX];
            fm_join_path(src, entries[i].name, s_sub, FM_PATH_MAX);
            fm_join_path(dst, entries[i].name, d_sub, FM_PATH_MAX);
            fm_copy_recursive(s_sub, d_sub);
        }
        return 0;
    }
    int n = fs_read(src, probe_buf, sizeof(probe_buf));
    if (n < 0) return -1;
    return fs_write(dst, probe_buf, (uint64_t)n);
}

int fm_remove_recursive(const char* path) {
    if (fs_is_dir(path) > 0) {
        PxDirEntry entries[64];
        int n = fs_list(path, entries, 64);
        for (int i = 0; i < n; i++) {
            if (de_strcmp(entries[i].name, ".") == 0 || de_strcmp(entries[i].name, "..") == 0) continue;
            char sub[FM_PATH_MAX];
            fm_join_path(path, entries[i].name, sub, FM_PATH_MAX);
            fm_remove_recursive(sub);
        }
    }
    return fs_remove(path);
}

int fm_move_item(const char* src, const char* dst) {
    if (de_strcmp(src, dst) == 0) return 0;
    if (fm_copy_recursive(src, dst) != 0) return -1;
    return fm_remove_recursive(src);
}

int fm_duplicate_item(const char* path) {
    char dst[FM_PATH_MAX];
    de_strcpy(dst, path, FM_PATH_MAX);
    de_strcat(dst, "_copy", FM_PATH_MAX);
    return fm_copy_recursive(path, dst);
}

void fm_open_selected(FmState* st, FmPane* p, int filtered_idx) {
    if (filtered_idx < 0 || filtered_idx >= p->filtered_count) return;
    const FmItem* it = &p->items[p->filtered[filtered_idx]];
    char full[FM_PATH_MAX];
    fm_join_path(p->cwd, it->name, full, FM_PATH_MAX);

    if (it->file_type == 2 || fs_is_dir(full) > 0) {
        fm_pane_navigate(p, full, true);
        fm_pane_refresh(p, st->filter, st->sort_mode, st->sort_desc, st->show_hidden);
        de_strcpy(st->status_msg, "Opened folder", sizeof(st->status_msg));
        return;
    }

    if (de_ends_with(it->name, ".plx") || de_ends_with(it->name, ".elf")) {
        int tid = sys_spawn_args(full, 0);
        de_strcpy(st->status_msg, tid >= 0 ? "Launched application" : "Failed to launch", sizeof(st->status_msg));
        return;
    }

    int n = fs_read(full, st->preview_buf, FM_PREVIEW_MAX - 1);
    if (n >= 0) {
        st->preview_buf[n] = '\0';
        st->preview_len = n;
        de_strcpy(st->modal_target, full, FM_PATH_MAX);
        st->modal = MODAL_PREVIEW;
    }
}
