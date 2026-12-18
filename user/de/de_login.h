#pragma once
#include "de_types.h"
#include "de_theme.h"
#include "auth.h"

typedef enum {
    LOGIN_MODE_SIGNIN = 0,
    LOGIN_MODE_PASSWD = 1,
    LOGIN_MODE_CREATE_USER = 2
} DeLoginMode;

typedef struct {
    bool        active;
    bool        authenticated;
    DeLoginMode mode;

    AuthDB      db;
    int         selected_user;

    int         focus_field; /* 0..2 depending on mode */
    char        field_a[AUTH_PASS_MAX];
    char        field_b[AUTH_PASS_MAX];
    char        field_c[AUTH_PASS_MAX];
    bool        new_user_is_admin;

    bool        shift_down;
    bool        caps_lock;

    char        status_msg[96];
    bool        status_is_err;

    char        logged_user[AUTH_NAME_MAX];
    uint32_t    logged_uid;
    uint32_t    logged_gid;
    char        logged_role[AUTH_ROLE_MAX];

    uint32_t    failed_attempts;
    uint64_t    lockout_until;
} DeLoginState;

void de_login_init(DeLoginState* ls);
void de_login_show(DeLoginState* ls);
void de_login_handle_scancode(DeLoginState* ls, int sc);
bool de_login_handle_mouse(DeLoginState* ls, const DeTheme* theme,
                           int32_t mx, int32_t my, bool left_pressed,
                           void (*on_cycle_theme)(void));
void de_login_render(const DeLoginState* ls, const DeTheme* theme,
                     int32_t mx, int32_t my, uint64_t ticks);
