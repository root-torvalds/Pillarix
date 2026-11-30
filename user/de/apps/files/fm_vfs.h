#pragma once
#include "fm_types.h"

void fm_join_path(const char* dir, const char* name, char* out, int max_len);
void fm_parent_path(const char* path, char* out, int max_len);
const char* fm_basename(const char* path);
void fm_format_size(uint32_t size, char* out, int max_len);
const char* fm_file_type_label(const FmItem* it);

void fm_pane_init(FmPane* p, const char* path);
void fm_pane_navigate(FmPane* p, const char* path, bool record_hist);
void fm_pane_back(FmPane* p);
void fm_pane_forward(FmPane* p);
void fm_pane_up(FmPane* p);

void fm_pane_refresh(FmPane* p, const char* filter, FmSortMode sort, bool desc, bool show_hidden);
void fm_pane_apply_filter(FmPane* p, const char* filter, FmSortMode sort, bool desc, bool show_hidden);

int fm_copy_recursive(const char* src, const char* dst);
int fm_remove_recursive(const char* path);
int fm_move_item(const char* src, const char* dst);
int fm_duplicate_item(const char* path);
void fm_open_selected(FmState* st, FmPane* p, int filtered_idx);
