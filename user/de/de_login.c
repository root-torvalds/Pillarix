#include "de_login.h"
#include "de_gfx.h"
#define PX_USER_GFX
#include "px.h"

#define SC_ESC          0x01
#define SC_BACKSPACE    0x0E
#define SC_TAB          0x0F
#define SC_ENTER        0x1C
#define SC_LSHIFT_MAKE  0x2A
#define SC_RSHIFT_MAKE  0x36
#define SC_LSHIFT_BREAK 0xAA
#define SC_RSHIFT_BREAK 0xB6
#define SC_CAPS_LOCK    0x3A
#define SC_SPACE        0x39

static const char login_kbd_normal[256] = {
    [0x02] = '1',  [0x03] = '2',  [0x04] = '3',  [0x05] = '4',  [0x06] = '5',
    [0x07] = '6',  [0x08] = '7',  [0x09] = '8',  [0x0A] = '9',  [0x0B] = '0',
    [0x0C] = '-',  [0x0D] = '=',  [0x29] = '`',  [0x1A] = '[',  [0x1B] = ']',
    [0x27] = ';',  [0x28] = '\'', [0x33] = ',',  [0x34] = '.',  [0x35] = '/',
    [0x2B] = '\\', [0x1E] = 'a',  [0x30] = 'b',  [0x2E] = 'c',  [0x20] = 'd',
    [0x12] = 'e',  [0x21] = 'f',  [0x22] = 'g',  [0x23] = 'h',  [0x17] = 'i',
    [0x24] = 'j',  [0x25] = 'k',  [0x26] = 'l',  [0x32] = 'm',  [0x31] = 'n',
    [0x18] = 'o',  [0x19] = 'p',  [0x10] = 'q',  [0x13] = 'r',  [0x1F] = 's',
    [0x14] = 't',  [0x16] = 'u',  [0x2F] = 'v',  [0x11] = 'w',  [0x2D] = 'x',
    [0x15] = 'y',  [0x2C] = 'z'
};

static const char login_kbd_shift[256] = {
    [0x02] = '!',  [0x03] = '@',  [0x04] = '#',  [0x05] = '$',  [0x06] = '%',
    [0x07] = '^',  [0x08] = '&',  [0x09] = '*',  [0x0A] = '(',  [0x0B] = ')',
    [0x0C] = '_',  [0x0D] = '+',  [0x29] = '~',  [0x1A] = '{',  [0x1B] = '}',
    [0x27] = ':',  [0x28] = '\"', [0x33] = '<',  [0x34] = '>',  [0x35] = '?',
    [0x2B] = '|',  [0x1E] = 'A',  [0x30] = 'B',  [0x2E] = 'C',  [0x20] = 'D',
    [0x12] = 'E',  [0x21] = 'F',  [0x22] = 'G',  [0x23] = 'H',  [0x17] = 'I',
    [0x24] = 'J',  [0x25] = 'K',  [0x26] = 'L',  [0x32] = 'M',  [0x31] = 'N',
    [0x18] = 'O',  [0x19] = 'P',  [0x10] = 'Q',  [0x13] = 'R',  [0x1F] = 'S',
    [0x14] = 'T',  [0x16] = 'U',  [0x2F] = 'V',  [0x11] = 'W',  [0x2D] = 'X',
    [0x15] = 'Y',  [0x2C] = 'Z'
};

static void clear_fields(DeLoginState* ls) {
    auth_secure_zero(ls->field_a, sizeof(ls->field_a));
    auth_secure_zero(ls->field_b, sizeof(ls->field_b));
    auth_secure_zero(ls->field_c, sizeof(ls->field_c));
    ls->focus_field = 0;
}

static void set_status(DeLoginState* ls, const char* msg, bool is_err) {
    de_strcpy(ls->status_msg, msg ? msg : "", sizeof(ls->status_msg));
    ls->status_is_err = is_err;
}

static char* active_field_buf(DeLoginState* ls) {
    if (ls->mode == LOGIN_MODE_SIGNIN) return ls->field_a;
    if (ls->focus_field == 0) return ls->field_a;
    if (ls->focus_field == 1) return ls->field_b;
    return ls->field_c;
}

static void get_card_rect(DeRect* out) {
    int32_t w = 520;
    int32_t h = 480;
    out->x = (SCREEN_W - w) / 2;
    out->y = (SCREEN_H - h) / 2;
    out->w = w;
    out->h = h;
}

void de_login_init(DeLoginState* ls) {
    auth_memset(ls, 0, sizeof(*ls));
    auth_db_load(&ls->db);
    ls->active = true;
    ls->authenticated = false;
    ls->mode = LOGIN_MODE_SIGNIN;
    /* По умолчанию выбираем user (если есть), иначе 0 */
    int uidx = auth_find_user(&ls->db, "user");
    ls->selected_user = (uidx >= 0) ? uidx : 0;
    set_status(ls, "Sign in to continue", false);
}

void de_login_show(DeLoginState* ls) {
    auth_db_load(&ls->db);
    ls->active = true;
    ls->authenticated = false;
    ls->mode = LOGIN_MODE_SIGNIN;
    if (ls->selected_user < 0 || ls->selected_user >= ls->db.count) {
        ls->selected_user = 0;
    }
    clear_fields(ls);
    set_status(ls, "", false);
}

static void submit_signin(DeLoginState* ls) {
    if (ls->selected_user < 0 || ls->selected_user >= ls->db.count) return;
    uint64_t now = sys_get_ticks();
    if (ls->lockout_until > now) {
        auth_secure_zero(ls->field_a, sizeof(ls->field_a));
        set_status(ls, "Too many attempts. Please wait...", true);
        return;
    }
    const AuthUser* target = &ls->db.users[ls->selected_user];
    AuthUser out;
    if (auth_authenticate(&ls->db, target->username, ls->field_a, &out)) {
        ls->failed_attempts = 0;
        ls->lockout_until = 0;
        ls->authenticated = true;
        ls->active = false;
        de_strcpy(ls->logged_user, out.username, sizeof(ls->logged_user));
        ls->logged_uid = out.uid;
        ls->logged_gid = out.gid;
        de_strcpy(ls->logged_role, out.role, sizeof(ls->logged_role));
        clear_fields(ls);
        set_status(ls, "", false);
    } else {
        auth_secure_zero(ls->field_a, sizeof(ls->field_a));
        ls->failed_attempts++;
        if (ls->failed_attempts >= 5) {
            ls->lockout_until = now + 500; /* ~5s cooldown */
            set_status(ls, "Too many failed attempts (locked 5s)", true);
        } else {
            set_status(ls, "Invalid password", true);
        }
    }
}

static void submit_passwd(DeLoginState* ls) {
    if (ls->selected_user < 0 || ls->selected_user >= ls->db.count) return;
    uint64_t now = sys_get_ticks();
    if (ls->lockout_until > now) {
        clear_fields(ls);
        set_status(ls, "Too many attempts. Please wait...", true);
        return;
    }
    const AuthUser* target = &ls->db.users[ls->selected_user];

    if (!auth_verify_password(ls->field_a, target->salt_hex, target->hash_hex)) {
        ls->failed_attempts++;
        if (ls->failed_attempts >= 5) ls->lockout_until = now + 500;
        auth_secure_zero(ls->field_a, sizeof(ls->field_a));
        set_status(ls, "Current password is incorrect", true);
        return;
    }
    ls->failed_attempts = 0;
    if (!ls->field_b[0]) {
        set_status(ls, "New password cannot be empty", true);
        return;
    }
    if (auth_strcmp(ls->field_b, ls->field_c) != 0) {
        set_status(ls, "Passwords do not match", true);
        return;
    }
    if (auth_set_password(&ls->db, target->username, ls->field_b)) {
        ls->mode = LOGIN_MODE_SIGNIN;
        clear_fields(ls);
        set_status(ls, "Password updated (SHA-256)", false);
    } else {
        set_status(ls, "Failed to save /etc/users.db", true);
    }
}

static void submit_create_user(DeLoginState* ls) {
    if (!auth_valid_username(ls->field_a)) {
        set_status(ls, "Invalid username (a-z, 0-9, _ , -)", true);
        return;
    }
    if (auth_find_user(&ls->db, ls->field_a) >= 0) {
        set_status(ls, "User already exists", true);
        return;
    }
    if (!ls->field_b[0]) {
        set_status(ls, "Password cannot be empty", true);
        return;
    }
    if (auth_strcmp(ls->field_b, ls->field_c) != 0) {
        set_status(ls, "Passwords do not match", true);
        return;
    }
    const char* role = "user"; /* UID 0 creation forbidden from login screen */
    char created_name[AUTH_NAME_MAX];
    de_strcpy(created_name, ls->field_a, sizeof(created_name));
    if (auth_create_user(&ls->db, created_name, role, ls->field_b)) {
        int idx = auth_find_user(&ls->db, created_name);
        if (idx >= 0) ls->selected_user = idx;
        ls->mode = LOGIN_MODE_SIGNIN;
        clear_fields(ls);
        set_status(ls, "User created (SHA-256)", false);
    } else {
        set_status(ls, "Failed to create user", true);
    }
}

static void submit_current_mode(DeLoginState* ls) {
    if (ls->mode == LOGIN_MODE_SIGNIN) submit_signin(ls);
    else if (ls->mode == LOGIN_MODE_PASSWD) submit_passwd(ls);
    else submit_create_user(ls);
}

void de_login_handle_scancode(DeLoginState* ls, int sc) {
    if (!ls || !ls->active || sc <= 0) return;

    if (sc == SC_LSHIFT_MAKE || sc == SC_RSHIFT_MAKE) { ls->shift_down = true; return; }
    if (sc == SC_LSHIFT_BREAK || sc == SC_RSHIFT_BREAK) { ls->shift_down = false; return; }
    if (sc == SC_CAPS_LOCK) { ls->caps_lock = !ls->caps_lock; return; }
    if (sc & 0x80) return; /* ignore other break codes */

    if (sc == SC_ESC) {
        if (ls->mode != LOGIN_MODE_SIGNIN) {
            ls->mode = LOGIN_MODE_SIGNIN;
            clear_fields(ls);
            set_status(ls, "", false);
        }
        return;
    }

    if (sc == SC_TAB) {
        if (ls->mode == LOGIN_MODE_SIGNIN) {
            if (ls->db.count > 0) {
                ls->selected_user = (ls->selected_user + 1) % ls->db.count;
            }
        } else {
            ls->focus_field = (ls->focus_field + 1) % 3;
        }
        return;
    }

    if (sc == SC_ENTER) {
        submit_current_mode(ls);
        return;
    }

    char* buf = active_field_buf(ls);
    int len = de_strlen(buf);

    if (sc == SC_BACKSPACE) {
        if (len > 0) buf[len - 1] = '\0';
        return;
    }

    char ch = 0;
    if (sc == SC_SPACE) {
        ch = ' ';
    } else if (sc < 256) {
        char base = login_kbd_normal[sc];
        if (base >= 'a' && base <= 'z') {
            bool upper = ls->shift_down ^ ls->caps_lock;
            ch = upper ? login_kbd_shift[sc] : base;
        } else {
            ch = ls->shift_down ? login_kbd_shift[sc] : base;
        }
    }

    if (ch >= 32 && ch < 127) {
        int max_len = (ls->mode == LOGIN_MODE_CREATE_USER && ls->focus_field == 0)
                      ? (AUTH_NAME_MAX - 1) : (AUTH_PASS_MAX - 1);
        if (len < max_len) {
            buf[len] = ch;
            buf[len + 1] = '\0';
        }
    }
}

bool de_login_handle_mouse(DeLoginState* ls, const DeTheme* theme,
                           int32_t mx, int32_t my, bool left_pressed,
                           void (*on_cycle_theme)(void)) {
    (void)theme;
    if (!ls || !ls->active || !left_pressed) return false;

    DeRect c;
    get_card_rect(&c);

    /* Theme cycle button in top-right of card */
    if (de_pt_in_rect(mx, my, (DeRect){ c.x + c.w - 110, c.y + 16, 92, 26 })) {
        if (on_cycle_theme) on_cycle_theme();
        return true;
    }

    /* User selector pills (in SignIn and Passwd modes) */
    if (ls->mode == LOGIN_MODE_SIGNIN || ls->mode == LOGIN_MODE_PASSWD) {
        int vis = ls->db.count > 4 ? 4 : ls->db.count;
        int32_t pill_w = 112;
        int32_t gap = 10;
        int32_t total_w = vis * pill_w + (vis > 1 ? (vis - 1) * gap : 0);
        int32_t sx = c.x + (c.w - total_w) / 2;
        int32_t sy = c.y + 72;
        for (int i = 0; i < vis; i++) {
            DeRect pr = { sx + i * (pill_w + gap), sy, pill_w, 64 };
            if (de_pt_in_rect(mx, my, pr)) {
                ls->selected_user = i;
                set_status(ls, "", false);
                return true;
            }
        }
    }

    if (ls->mode == LOGIN_MODE_SIGNIN) {
        /* Password input box */
        DeRect inp = { c.x + 56, c.y + 188, c.w - 112, 40 };
        if (de_pt_in_rect(mx, my, inp)) return true;

        /* Sign In button */
        if (de_pt_in_rect(mx, my, (DeRect){ c.x + 56, c.y + 266, c.w - 112, 42 })) {
            submit_signin(ls);
            return true;
        }
        /* Create / Change Password button */
        if (de_pt_in_rect(mx, my, (DeRect){ c.x + 56, c.y + 322, 200, 34 })) {
            ls->mode = LOGIN_MODE_PASSWD;
            clear_fields(ls);
            set_status(ls, "", false);
            return true;
        }
        /* Create User button */
        if (de_pt_in_rect(mx, my, (DeRect){ c.x + 268, c.y + 322, 196, 34 })) {
            ls->mode = LOGIN_MODE_CREATE_USER;
            ls->new_user_is_admin = false;
            clear_fields(ls);
            set_status(ls, "", false);
            return true;
        }
    } else if (ls->mode == LOGIN_MODE_PASSWD) {
        for (int f = 0; f < 3; f++) {
            DeRect fr = { c.x + 56, c.y + 168 + f * 60, c.w - 112, 34 };
            if (de_pt_in_rect(mx, my, fr)) {
                ls->focus_field = f;
                return true;
            }
        }
        if (de_pt_in_rect(mx, my, (DeRect){ c.x + 56, c.y + 368, 220, 38 })) {
            submit_passwd(ls);
            return true;
        }
        if (de_pt_in_rect(mx, my, (DeRect){ c.x + 292, c.y + 368, 172, 38 })) {
            ls->mode = LOGIN_MODE_SIGNIN;
            clear_fields(ls);
            set_status(ls, "", false);
            return true;
        }
    } else if (ls->mode == LOGIN_MODE_CREATE_USER) {
        /* Username field */
        if (de_pt_in_rect(mx, my, (DeRect){ c.x + 56, c.y + 92, c.w - 112, 34 })) {
            ls->focus_field = 0;
            return true;
        }
        /* Standard user role only (admin accounts require root shell) */
        ls->new_user_is_admin = false;
        /* Password & Confirm fields */
        if (de_pt_in_rect(mx, my, (DeRect){ c.x + 56, c.y + 210, c.w - 112, 34 })) {
            ls->focus_field = 1;
            return true;
        }
        if (de_pt_in_rect(mx, my, (DeRect){ c.x + 56, c.y + 270, c.w - 112, 34 })) {
            ls->focus_field = 2;
            return true;
        }
        /* Create & Back buttons */
        if (de_pt_in_rect(mx, my, (DeRect){ c.x + 56, c.y + 344, 220, 38 })) {
            submit_create_user(ls);
            return true;
        }
        if (de_pt_in_rect(mx, my, (DeRect){ c.x + 292, c.y + 344, 172, 38 })) {
            ls->mode = LOGIN_MODE_SIGNIN;
            clear_fields(ls);
            set_status(ls, "", false);
            return true;
        }
    }

    /* Bottom power controls: Reboot & Shutdown */
    if (de_pt_in_rect(mx, my, (DeRect){ c.x + 56, c.y + c.h - 48, 196, 32 })) {
        sys_reboot();
        return true;
    }
    if (de_pt_in_rect(mx, my, (DeRect){ c.x + 268, c.y + c.h - 48, 196, 32 })) {
        sys_shutdown();
        return true;
    }

    return false;
}

static void draw_input_box(int32_t x, int32_t y, int32_t w, int32_t h,
                           const char* text, bool masked, bool focused,
                           const DeTheme* theme) {
    DeColor bg = DE_RGBA(14, 18, 26, 220);
    DeColor brd = focused ? theme->accent : theme->panel_border;
    de_gfx_fill_round_rect(x, y, w, h, 6, bg);
    de_gfx_stroke_round_rect(x, y, w, h, 6, brd);

    char disp[AUTH_PASS_MAX + 4];
    int n = de_strlen(text);
    if (n > AUTH_PASS_MAX - 1) n = AUTH_PASS_MAX - 1;
    if (masked) {
        for (int i = 0; i < n; i++) disp[i] = '*';
    } else {
        for (int i = 0; i < n; i++) disp[i] = text[i];
    }
    if (focused && n < AUTH_PASS_MAX) {
        disp[n++] = '_';
    }
    disp[n] = '\0';
    de_gfx_draw_text(disp, x + 12, y + h / 2 + 5, theme->text_primary);
}

void de_login_render(const DeLoginState* ls, const DeTheme* theme,
                     int32_t mx, int32_t my, uint64_t ticks) {
    (void)ticks;
    de_gfx_draw_wallpaper();

    DeRect c;
    get_card_rect(&c);

    de_gfx_draw_shadow(c.x, c.y, c.w, c.h, 12, 22);
    de_gfx_fill_round_rect(c.x, c.y, c.w, c.h, 12, theme->panel_bg);
    de_gfx_stroke_round_rect(c.x, c.y, c.w, c.h, 12, theme->panel_border);

    /* Header */
    const char* title = (ls->mode == LOGIN_MODE_PASSWD)      ? "Pillarix OS - Set Password"
                      : (ls->mode == LOGIN_MODE_CREATE_USER) ? "Pillarix OS - Create User"
                                                             : "Pillarix OS - Sign In";
    de_gfx_draw_text(title, c.x + 24, c.y + 34, theme->text_primary);

    /* Theme button */
    DeRect tbtn = { c.x + c.w - 110, c.y + 16, 92, 26 };
    bool thov = de_pt_in_rect(mx, my, tbtn);
    de_gfx_fill_round_rect(tbtn.x, tbtn.y, tbtn.w, tbtn.h, 5,
                           thov ? DE_RGBA(61, 174, 233, 60) : DE_RGBA(255, 255, 255, 16));
    de_gfx_draw_text(theme->name, tbtn.x + 8, tbtn.y + 18, theme->text_secondary);

    de_gfx_fill_rect(c.x + 20, c.y + 52, c.w - 40, 1, theme->panel_border);

    /* User selector pills */
    if (ls->mode == LOGIN_MODE_SIGNIN || ls->mode == LOGIN_MODE_PASSWD) {
        int vis = ls->db.count > 4 ? 4 : ls->db.count;
        int32_t pill_w = 112;
        int32_t gap = 10;
        int32_t total_w = vis * pill_w + (vis > 1 ? (vis - 1) * gap : 0);
        int32_t sx = c.x + (c.w - total_w) / 2;
        int32_t sy = c.y + 72;

        for (int i = 0; i < vis; i++) {
            const AuthUser* u = &ls->db.users[i];
            DeRect pr = { sx + i * (pill_w + gap), sy, pill_w, 64 };
            bool sel = (i == ls->selected_user);
            bool hov = de_pt_in_rect(mx, my, pr);
            DeColor pbg = sel ? DE_RGBA(61, 174, 233, 55)
                        : hov ? DE_RGBA(255, 255, 255, 20)
                              : DE_RGBA(255, 255, 255, 10);
            de_gfx_fill_round_rect(pr.x, pr.y, pr.w, pr.h, 8, pbg);
            if (sel) de_gfx_stroke_round_rect(pr.x, pr.y, pr.w, pr.h, 8, theme->accent);

            bool is_root = (u->uid == 0);
            DeColor av_col = is_root ? DE_RGB(218, 68, 83) : theme->accent;
            de_gfx_fill_circle(pr.x + 22, pr.y + 32, 14, av_col);
            char init_ch[2] = { u->username[0] >= 'a' && u->username[0] <= 'z'
                                ? (char)(u->username[0] - 32) : u->username[0], '\0' };
            de_gfx_draw_text(init_ch, pr.x + 17, pr.y + 37, DE_RGB(255, 255, 255));

            char uname[12];
            de_strcpy(uname, u->username, sizeof(uname));
            de_gfx_draw_text(uname, pr.x + 42, pr.y + 28, theme->text_primary);
            de_gfx_draw_text(is_root ? "root" : "user", pr.x + 42, pr.y + 46, theme->text_secondary);
        }
    }

    if (ls->mode == LOGIN_MODE_SIGNIN) {
        const char* sel_name = (ls->selected_user >= 0 && ls->selected_user < ls->db.count)
                               ? ls->db.users[ls->selected_user].username : "user";
        char lbl[64];
        de_strcpy(lbl, "Password for ", sizeof(lbl));
        de_strcat(lbl, sel_name, sizeof(lbl));
        de_strcat(lbl, " (SHA-256):", sizeof(lbl));
        de_gfx_draw_text(lbl, c.x + 56, c.y + 178, theme->text_secondary);

        draw_input_box(c.x + 56, c.y + 188, c.w - 112, 40, ls->field_a, true, true, theme);

        /* Sign In button */
        DeRect sbtn = { c.x + 56, c.y + 266, c.w - 112, 42 };
        de_gfx_fill_round_rect(sbtn.x, sbtn.y, sbtn.w, sbtn.h, 8, theme->accent);
        de_gfx_draw_text("Sign In", sbtn.x + sbtn.w / 2 - 28, sbtn.y + 26, DE_RGB(255, 255, 255));

        /* Secondary actions */
        DeRect pbtn = { c.x + 56, c.y + 322, 200, 34 };
        de_gfx_fill_round_rect(pbtn.x, pbtn.y, pbtn.w, pbtn.h, 6, DE_RGBA(255, 255, 255, 18));
        de_gfx_draw_text("Create / Set Password", pbtn.x + 18, pbtn.y + 22, theme->text_primary);

        DeRect ubtn = { c.x + 268, c.y + 322, 196, 34 };
        de_gfx_fill_round_rect(ubtn.x, ubtn.y, ubtn.w, ubtn.h, 6, DE_RGBA(255, 255, 255, 18));
        de_gfx_draw_text("New User", ubtn.x + 58, ubtn.y + 22, theme->text_primary);
    } else if (ls->mode == LOGIN_MODE_PASSWD) {
        de_gfx_draw_text("Current Password:", c.x + 56, c.y + 160, theme->text_secondary);
        draw_input_box(c.x + 56, c.y + 168, c.w - 112, 34, ls->field_a, true, ls->focus_field == 0, theme);

        de_gfx_draw_text("New Password:", c.x + 56, c.y + 220, theme->text_secondary);
        draw_input_box(c.x + 56, c.y + 228, c.w - 112, 34, ls->field_b, true, ls->focus_field == 1, theme);

        de_gfx_draw_text("Confirm Password:", c.x + 56, c.y + 280, theme->text_secondary);
        draw_input_box(c.x + 56, c.y + 288, c.w - 112, 34, ls->field_c, true, ls->focus_field == 2, theme);

        de_gfx_fill_round_rect(c.x + 56, c.y + 368, 220, 38, 7, theme->accent);
        de_gfx_draw_text("Save Password", c.x + 112, c.y + 392, DE_RGB(255, 255, 255));

        de_gfx_fill_round_rect(c.x + 292, c.y + 368, 172, 38, 7, DE_RGBA(255, 255, 255, 18));
        de_gfx_draw_text("Back", c.x + 360, c.y + 392, theme->text_primary);
    } else if (ls->mode == LOGIN_MODE_CREATE_USER) {
        de_gfx_draw_text("Username:", c.x + 56, c.y + 84, theme->text_secondary);
        draw_input_box(c.x + 56, c.y + 92, c.w - 112, 34, ls->field_a, false, ls->focus_field == 0, theme);

        /* Standard role indicator (UID 0 creation disabled on login screen) */
        DeRect r_user = { c.x + 56, c.y + 148, c.w - 112, 30 };
        de_gfx_fill_round_rect(r_user.x, r_user.y, r_user.w, r_user.h, 6, DE_RGBA(61, 174, 233, 45));
        de_gfx_draw_text("Role: Standard User (UID 1000+)", r_user.x + 16, r_user.y + 20, theme->text_primary);

        de_gfx_draw_text("Password:", c.x + 56, c.y + 202, theme->text_secondary);
        draw_input_box(c.x + 56, c.y + 210, c.w - 112, 34, ls->field_b, true, ls->focus_field == 1, theme);

        de_gfx_draw_text("Confirm Password:", c.x + 56, c.y + 262, theme->text_secondary);
        draw_input_box(c.x + 56, c.y + 270, c.w - 112, 34, ls->field_c, true, ls->focus_field == 2, theme);

        de_gfx_fill_round_rect(c.x + 56, c.y + 344, 220, 38, 7, theme->accent);
        de_gfx_draw_text("Create User", c.x + 122, c.y + 368, DE_RGB(255, 255, 255));

        de_gfx_fill_round_rect(c.x + 292, c.y + 344, 172, 38, 7, DE_RGBA(255, 255, 255, 18));
        de_gfx_draw_text("Back", c.x + 360, c.y + 368, theme->text_primary);
    }

    /* Status / Error message */
    if (ls->status_msg[0]) {
        DeColor scol = ls->status_is_err ? DE_RGB(240, 96, 108) : DE_RGB(110, 220, 150);
        int32_t sy = (ls->mode == LOGIN_MODE_SIGNIN) ? (c.y + 248) : (c.y + 344 + (ls->mode == LOGIN_MODE_PASSWD ? 0 : -16));
        de_gfx_draw_text(ls->status_msg, c.x + 56, sy, scol);
    }

    /* Power buttons */
    de_gfx_fill_round_rect(c.x + 56, c.y + c.h - 48, 196, 32, 6, DE_RGB(210, 130, 42));
    de_gfx_draw_text("Reboot", c.x + 128, c.y + c.h - 27, theme->text_primary);

    de_gfx_fill_round_rect(c.x + 268, c.y + c.h - 48, 196, 32, 6, DE_RGB(205, 58, 68));
    de_gfx_draw_text("Shutdown", c.x + 332, c.y + c.h - 27, theme->text_primary);

}
