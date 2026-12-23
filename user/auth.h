#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "px.h"


static inline int64_t auth_posix_sc1(uint64_t n, uint64_t a1) {
    int64_t ret;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(n), "D"(a1) : "rcx", "r11", "memory");
    return ret;
}

static inline int64_t auth_posix_sc3(uint64_t n, uint64_t a1, uint64_t a2, uint64_t a3) {
    int64_t ret;
    __asm__ volatile("syscall"
        : "=a"(ret)
        : "a"(n), "D"(a1), "S"(a2), "d"(a3)
        : "rcx", "r11", "memory");
    return ret;
}

static inline uint32_t auth_getuid(void) {
    int64_t r = auth_posix_sc1(102, 0);
    return r >= 0 ? (uint32_t)r : 0;
}

static inline int auth_setuid(uint32_t uid) {
    return (int)auth_posix_sc1(105, (uint64_t)uid);
}

static inline int auth_setgid(uint32_t gid) {
    return (int)auth_posix_sc1(106, (uint64_t)gid);
}

#define AUTH_DB_PATH        "/etc/users.db"
#define AUTH_MAX_USERS      16
#define AUTH_NAME_MAX       32
#define AUTH_ROLE_MAX       16
#define AUTH_PASS_MAX       64
#define AUTH_SALT_BYTES     16
#define AUTH_SALT_HEX_LEN   32
#define AUTH_HASH_HEX_LEN   64
#define AUTH_HASH_ROUNDS    4096

typedef struct {
    char     username[AUTH_NAME_MAX];
    uint32_t uid;
    uint32_t gid;
    char     role[AUTH_ROLE_MAX];
    char     salt_hex[AUTH_SALT_HEX_LEN + 1];
    char     hash_hex[AUTH_HASH_HEX_LEN + 1];
} AuthUser;

typedef struct {
    AuthUser users[AUTH_MAX_USERS];
    int      count;
} AuthDB;

static inline void auth_memset(void* dst, uint8_t val, size_t n) {
    uint8_t* p = (uint8_t*)dst;
    for (size_t i = 0; i < n; i++) p[i] = val;
}

static inline void auth_secure_zero(void* dst, size_t n) {
    volatile uint8_t* p = (volatile uint8_t*)dst;
    for (size_t i = 0; i < n; i++) p[i] = 0;
}

static inline void auth_memcpy(void* dst, const void* src, size_t n) {
    uint8_t* d = (uint8_t*)dst;
    const uint8_t* s = (const uint8_t*)src;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
}

static inline size_t auth_strlen(const char* s) {
    size_t n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static inline void auth_strcpy(char* dst, const char* src, size_t max) {
    if (!dst || max == 0) return;
    size_t i = 0;
    if (src) {
        while (src[i] && i + 1 < max) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static inline int auth_strcmp(const char* a, const char* b) {
    size_t i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i];
        i++;
    }
    return (unsigned char)a[i] - (unsigned char)b[i];
}

static inline bool auth_const_eq(const char* a, const char* b, size_t len) {
    uint8_t diff = 0;
    for (size_t i = 0; i < len; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0;
}

static inline bool auth_valid_username(const char* s) {
    size_t len = auth_strlen(s);
    if (len == 0 || len >= AUTH_NAME_MAX) return false;
    for (size_t i = 0; i < len; i++) {
        char c = s[i];
        bool ok = (c >= 'a' && c <= 'z') ||
                  (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') ||
                  (c == '_' || c == '-');
        if (!ok) return false;
    }
    return true;
}

/* ==================== SHA-256 (FIPS 180-4) ==================== */

typedef struct {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t  data[64];
    size_t   datalen;
} PxSha256Ctx;

static inline uint32_t sha_rotr(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32 - n));
}

static inline void px_sha256_transform(PxSha256Ctx* ctx, const uint8_t data[64]) {
    static const uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
        0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
        0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
        0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };

    uint32_t m[64];
    for (int i = 0, j = 0; i < 16; i++, j += 4) {
        m[i] = ((uint32_t)data[j] << 24) |
               ((uint32_t)data[j + 1] << 16) |
               ((uint32_t)data[j + 2] << 8) |
               ((uint32_t)data[j + 3]);
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = sha_rotr(m[i - 15], 7) ^ sha_rotr(m[i - 15], 18) ^ (m[i - 15] >> 3);
        uint32_t s1 = sha_rotr(m[i - 2], 17) ^ sha_rotr(m[i - 2], 19) ^ (m[i - 2] >> 10);
        m[i] = m[i - 16] + s0 + m[i - 7] + s1;
    }

    uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
    uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];

    for (int i = 0; i < 64; i++) {
        uint32_t S1 = sha_rotr(e, 6) ^ sha_rotr(e, 11) ^ sha_rotr(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + S1 + ch + k[i] + m[i];
        uint32_t S0 = sha_rotr(a, 2) ^ sha_rotr(a, 13) ^ sha_rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = S0 + maj;

        h = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }

    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
    ctx->state[4] += e; ctx->state[5] += f; ctx->state[6] += g; ctx->state[7] += h;
}

static inline void px_sha256_init(PxSha256Ctx* ctx) {
    ctx->datalen = 0;
    ctx->bitlen = 0;
    ctx->state[0] = 0x6a09e667u;
    ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u;
    ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu;
    ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu;
    ctx->state[7] = 0x5be0cd19u;
}

static inline void px_sha256_update(PxSha256Ctx* ctx, const uint8_t* data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        ctx->data[ctx->datalen++] = data[i];
        if (ctx->datalen == 64) {
            px_sha256_transform(ctx, ctx->data);
            ctx->bitlen += 512;
            ctx->datalen = 0;
        }
    }
}

static inline void px_sha256_final(PxSha256Ctx* ctx, uint8_t hash[32]) {
    size_t i = ctx->datalen;

    if (ctx->datalen < 56) {
        ctx->data[i++] = 0x80;
        while (i < 56) ctx->data[i++] = 0x00;
    } else {
        ctx->data[i++] = 0x80;
        while (i < 64) ctx->data[i++] = 0x00;
        px_sha256_transform(ctx, ctx->data);
        auth_memset(ctx->data, 0, 56);
    }

    ctx->bitlen += (uint64_t)ctx->datalen * 8ULL;
    ctx->data[63] = (uint8_t)(ctx->bitlen);
    ctx->data[62] = (uint8_t)(ctx->bitlen >> 8);
    ctx->data[61] = (uint8_t)(ctx->bitlen >> 16);
    ctx->data[60] = (uint8_t)(ctx->bitlen >> 24);
    ctx->data[59] = (uint8_t)(ctx->bitlen >> 32);
    ctx->data[58] = (uint8_t)(ctx->bitlen >> 40);
    ctx->data[57] = (uint8_t)(ctx->bitlen >> 48);
    ctx->data[56] = (uint8_t)(ctx->bitlen >> 56);
    px_sha256_transform(ctx, ctx->data);


    for (int j = 0; j < 8; j++) {
        hash[j * 4 + 0] = (uint8_t)((ctx->state[j] >> 24) & 0xffu);
        hash[j * 4 + 1] = (uint8_t)((ctx->state[j] >> 16) & 0xffu);
        hash[j * 4 + 2] = (uint8_t)((ctx->state[j] >> 8)  & 0xffu);
        hash[j * 4 + 3] = (uint8_t)(ctx->state[j]         & 0xffu);
    }
}

static inline void px_sha256(const uint8_t* data, size_t len, uint8_t out[32]) {
    PxSha256Ctx ctx;
    px_sha256_init(&ctx);
    px_sha256_update(&ctx, data, len);
    px_sha256_final(&ctx, out);
}

/* ==================== Hex & Salted Password Hashing ==================== */

static inline void auth_bytes_to_hex(const uint8_t* bytes, size_t len, char* out_hex) {
    static const char hx[] = "0123456789abcdef";
    for (size_t i = 0; i < len; i++) {
        out_hex[i * 2]     = hx[(bytes[i] >> 4) & 0x0f];
        out_hex[i * 2 + 1] = hx[bytes[i] & 0x0f];
    }
    out_hex[len * 2] = '\0';
}

static inline int auth_hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static inline bool auth_hex_to_bytes(const char* hex, uint8_t* out, size_t out_len) {
    for (size_t i = 0; i < out_len; i++) {
        int hi = auth_hex_val(hex[i * 2]);
        int lo = auth_hex_val(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static inline uint64_t auth_rdtsc(void) {
    uint32_t lo = 0, hi = 0;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static inline void auth_gen_salt(uint8_t salt[AUTH_SALT_BYTES]) {
    static uint64_t g_seq = 0x9e3779b97f4a7c15ULL;
    g_seq += 0xbf58476d1ce4e5b9ULL;

    uint8_t krand[32];
    auth_memset(krand, 0, sizeof(krand));
    (void)auth_posix_sc3(318, (uint64_t)krand, sizeof(krand), 0); /* SYS_getrandom */

    uint64_t entropy[4];
    entropy[0] = auth_rdtsc();
    entropy[1] = sys_get_ticks();
    entropy[2] = (uint64_t)(uintptr_t)&entropy ^ g_seq;
    entropy[3] = auth_rdtsc() ^ (g_seq >> 13);

    PxSha256Ctx ctx;
    px_sha256_init(&ctx);
    px_sha256_update(&ctx, krand, sizeof(krand));
    px_sha256_update(&ctx, (const uint8_t*)entropy, sizeof(entropy));
    uint8_t digest[32];
    px_sha256_final(&ctx, digest);
    auth_memcpy(salt, digest, AUTH_SALT_BYTES);
    auth_secure_zero(krand, sizeof(krand));
    auth_secure_zero(digest, sizeof(digest));
}

static inline void px_hmac_sha256(const uint8_t* key, size_t key_len,
                                  const uint8_t* data, size_t data_len,
                                  uint8_t out[32]) {
    uint8_t k_pad[64];
    uint8_t k_hash[32];
    auth_memset(k_pad, 0, sizeof(k_pad));
    if (key_len > 64) {
        px_sha256(key, key_len, k_hash);
        auth_memcpy(k_pad, k_hash, 32);
        auth_secure_zero(k_hash, sizeof(k_hash));
    } else if (key_len > 0) {
        auth_memcpy(k_pad, key, key_len);
    }

    uint8_t ipad[64], opad[64];
    for (size_t i = 0; i < 64; i++) {
        ipad[i] = k_pad[i] ^ 0x36;
        opad[i] = k_pad[i] ^ 0x5c;
    }

    uint8_t inner[32];
    PxSha256Ctx ctx;
    px_sha256_init(&ctx);
    px_sha256_update(&ctx, ipad, 64);
    if (data_len > 0) px_sha256_update(&ctx, data, data_len);
    px_sha256_final(&ctx, inner);

    px_sha256_init(&ctx);
    px_sha256_update(&ctx, opad, 64);
    px_sha256_update(&ctx, inner, 32);
    px_sha256_final(&ctx, out);

    auth_secure_zero(k_pad, sizeof(k_pad));
    auth_secure_zero(ipad, sizeof(ipad));
    auth_secure_zero(opad, sizeof(opad));
    auth_secure_zero(inner, sizeof(inner));
}

/* PBKDF2-HMAC-SHA256 (RFC 8018, 1 блок = 32 байта) */
static inline void auth_hash_password(const char* password, const uint8_t salt[AUTH_SALT_BYTES],
                                      char out_hex[AUTH_HASH_HEX_LEN + 1]) {
    size_t plen = auth_strlen(password);
    uint8_t salt_blk[AUTH_SALT_BYTES + 4];
    auth_memcpy(salt_blk, salt, AUTH_SALT_BYTES);
    salt_blk[AUTH_SALT_BYTES + 0] = 0;
    salt_blk[AUTH_SALT_BYTES + 1] = 0;
    salt_blk[AUTH_SALT_BYTES + 2] = 0;
    salt_blk[AUTH_SALT_BYTES + 3] = 1;

    uint8_t u[32], t[32];
    px_hmac_sha256((const uint8_t*)password, plen, salt_blk, sizeof(salt_blk), u);
    auth_memcpy(t, u, 32);

    for (int r = 1; r < AUTH_HASH_ROUNDS; r++) {
        px_hmac_sha256((const uint8_t*)password, plen, u, 32, u);
        for (int j = 0; j < 32; j++) t[j] ^= u[j];
    }

    auth_bytes_to_hex(t, 32, out_hex);
    auth_secure_zero(u, sizeof(u));
    auth_secure_zero(t, sizeof(t));
    auth_secure_zero(salt_blk, sizeof(salt_blk));
}

static inline bool auth_verify_password(const char* password, const char* salt_hex,
                                        const char* expected_hash_hex) {
    if (!password || !salt_hex || !expected_hash_hex) return false;
    if (auth_strlen(salt_hex) != AUTH_SALT_HEX_LEN) return false;
    if (auth_strlen(expected_hash_hex) != AUTH_HASH_HEX_LEN) return false;

    uint8_t salt[AUTH_SALT_BYTES];
    if (!auth_hex_to_bytes(salt_hex, salt, AUTH_SALT_BYTES)) return false;

    char computed[AUTH_HASH_HEX_LEN + 1];
    auth_hash_password(password, salt, computed);
    bool ok = auth_const_eq(computed, expected_hash_hex, AUTH_HASH_HEX_LEN);
    auth_secure_zero(computed, sizeof(computed));
    return ok;
}

/* ==================== User Database (/etc/users.db) ==================== */

static inline int auth_append_str(char* buf, int pos, int cap, const char* s) {
    int i = 0;
    while (s && s[i] && pos < cap - 1) buf[pos++] = s[i++];
    return pos;
}

static inline int auth_append_u32(char* buf, int pos, int cap, uint32_t v) {
    char tmp[16];
    int t = 0;
    if (v == 0) {
        if (pos < cap - 1) buf[pos++] = '0';
        return pos;
    }
    while (v > 0 && t < 15) {
        tmp[t++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (t > 0 && pos < cap - 1) buf[pos++] = tmp[--t];
    return pos;
}

static inline uint32_t auth_parse_u32(const char* s) {
    uint32_t v = 0;
    for (int i = 0; s && s[i] >= '0' && s[i] <= '9'; i++) {
        v = v * 10u + (uint32_t)(s[i] - '0');
    }
    return v;
}

static inline bool auth_db_save(const AuthDB* db) {
    if (!db) return false;
    if (fs_is_dir("/etc") <= 0) {
        fs_mkdir("/etc");
    }

    char buf[4096];
    int pos = 0;
    int cap = (int)sizeof(buf);

    for (int i = 0; i < db->count && i < AUTH_MAX_USERS; i++) {
        const AuthUser* u = &db->users[i];
        pos = auth_append_str(buf, pos, cap, u->username);
        pos = auth_append_str(buf, pos, cap, ":");
        pos = auth_append_u32(buf, pos, cap, u->uid);
        pos = auth_append_str(buf, pos, cap, ":");
        pos = auth_append_u32(buf, pos, cap, u->gid);
        pos = auth_append_str(buf, pos, cap, ":");
        pos = auth_append_str(buf, pos, cap, u->role);
        pos = auth_append_str(buf, pos, cap, ":");
        pos = auth_append_str(buf, pos, cap, u->salt_hex);
        pos = auth_append_str(buf, pos, cap, ":");
        pos = auth_append_str(buf, pos, cap, u->hash_hex);
        pos = auth_append_str(buf, pos, cap, "\n");
    }
    if (pos >= cap - 1) {
        auth_secure_zero(buf, sizeof(buf));
        return false;
    }
    buf[pos] = '\0';

    int wr = fs_write(AUTH_DB_PATH, buf, (uint64_t)pos);
    auth_secure_zero(buf, sizeof(buf));
    return wr >= 0;
}

static inline void auth_add_default_user(AuthDB* db, const char* name, uint32_t uid, uint32_t gid,
                                         const char* role, const char* default_pass) {
    if (db->count >= AUTH_MAX_USERS) return;
    AuthUser* u = &db->users[db->count++];
    auth_memset(u, 0, sizeof(*u));
    auth_strcpy(u->username, name, sizeof(u->username));
    u->uid = uid;
    u->gid = gid;
    auth_strcpy(u->role, role, sizeof(u->role));

    uint8_t salt[AUTH_SALT_BYTES];
    auth_gen_salt(salt);
    auth_bytes_to_hex(salt, AUTH_SALT_BYTES, u->salt_hex);
    auth_hash_password(default_pass, salt, u->hash_hex);
}

static inline void auth_db_init_defaults(AuthDB* db) {
    db->count = 0;
    auth_add_default_user(db, "root", 0, 0, "admin", "root");
    auth_add_default_user(db, "user", 1000, 1000, "user", "user");
    auth_db_save(db);
}

static inline int auth_find_user(const AuthDB* db, const char* username) {
    if (!db || !username) return -1;
    for (int i = 0; i < db->count; i++) {
        if (auth_strcmp(db->users[i].username, username) == 0) return i;
    }
    return -1;
}

static inline int auth_find_by_uid(const AuthDB* db, uint32_t uid) {
    if (!db) return -1;
    for (int i = 0; i < db->count; i++) {
        if (db->users[i].uid == uid) return i;
    }
    return -1;
}

static inline void auth_db_load(AuthDB* db) {
    if (!db) return;
    auth_memset(db, 0, sizeof(*db));

    char buf[4096];
    int n = fs_read(AUTH_DB_PATH, buf, sizeof(buf) - 1);
    if (n < 0) {
        /* -1 (EXT4_E_NOENT): файл /etc/users.db ещё не создан — инициализируем дефолтных пользователей */
        if (n == -1) {
            auth_db_init_defaults(db);
        }
        return;
    }
    if (n == 0) {
        auth_db_init_defaults(db);
        return;
    }
    buf[n] = '\0';

    int pos = 0;
    while (pos < n && db->count < AUTH_MAX_USERS) {
        char line[256];
        int li = 0;
        while (pos < n && buf[pos] != '\n' && buf[pos] != '\r' && li < 255) {
            line[li++] = buf[pos++];
        }
        line[li] = '\0';
        while (pos < n && (buf[pos] == '\n' || buf[pos] == '\r')) pos++;

        if (li == 0 || line[0] == '#') continue;

        /* Format: username:uid:gid:role:salt_hex:hash_hex */
        char* fields[6] = { 0 };
        int fc = 0;
        fields[fc++] = line;
        for (int i = 0; line[i] && fc < 6; i++) {
            if (line[i] == ':') {
                line[i] = '\0';
                fields[fc++] = &line[i + 1];
            }
        }
        if (fc != 6 || !fields[0][0]) continue;

        AuthUser* u = &db->users[db->count++];
        auth_memset(u, 0, sizeof(*u));
        auth_strcpy(u->username, fields[0], sizeof(u->username));
        u->uid = auth_parse_u32(fields[1]);
        u->gid = auth_parse_u32(fields[2]);
        auth_strcpy(u->role, fields[3], sizeof(u->role));
        auth_strcpy(u->salt_hex, fields[4], sizeof(u->salt_hex));
        auth_strcpy(u->hash_hex, fields[5], sizeof(u->hash_hex));
    }

    auth_secure_zero(buf, sizeof(buf));
    /* Не пересоздаём дефолтных пользователей, если файл повреждён (count == 0 при n > 0) */
}

static inline bool auth_is_admin_uid(const AuthDB* db, uint32_t uid) {
    if (uid == 0) return true;
    int idx = auth_find_by_uid(db, uid);
    if (idx < 0) return false;
    return auth_strcmp(db->users[idx].role, "admin") == 0 ||
           auth_strcmp(db->users[idx].role, "root") == 0;
}

static inline bool auth_authenticate(const AuthDB* db, const char* username, const char* password,
                                     AuthUser* out_user) {
    int idx = auth_find_user(db, username);
    if (idx < 0) return false;
    const AuthUser* u = &db->users[idx];
    if (!auth_verify_password(password, u->salt_hex, u->hash_hex)) return false;
    if (out_user) *out_user = *u;
    return true;
}

static inline bool auth_set_password(AuthDB* db, const char* username, const char* new_password) {
    if (!db || !username || !new_password || !new_password[0] || auth_strlen(new_password) >= AUTH_PASS_MAX) return false;
    int idx = auth_find_user(db, username);
    if (idx < 0) return false;

    uint8_t salt[AUTH_SALT_BYTES];
    auth_gen_salt(salt);
    auth_bytes_to_hex(salt, AUTH_SALT_BYTES, db->users[idx].salt_hex);
    auth_hash_password(new_password, salt, db->users[idx].hash_hex);
    return auth_db_save(db);
}

static inline bool auth_create_user(AuthDB* db, const char* username, const char* role,
                                    const char* password) {
    if (!db || !auth_valid_username(username) || !password || !password[0] || auth_strlen(password) >= AUTH_PASS_MAX) return false;
    if (db->count >= AUTH_MAX_USERS) return false;
    if (auth_find_user(db, username) >= 0) return false;

    bool is_admin = (role && (auth_strcmp(role, "root") == 0 || auth_strcmp(role, "admin") == 0));
    uint32_t uid = 0;
    uint32_t gid = 0;
    if (!is_admin) {
        uid = 1000;
        for (int i = 0; i < db->count; i++) {
            if (db->users[i].uid >= uid) uid = db->users[i].uid + 1;
        }
        gid = uid;
    }

    AuthUser* u = &db->users[db->count++];
    auth_memset(u, 0, sizeof(*u));
    auth_strcpy(u->username, username, sizeof(u->username));
    u->uid = uid;
    u->gid = gid;
    auth_strcpy(u->role, is_admin ? "admin" : "user", sizeof(u->role));

    uint8_t salt[AUTH_SALT_BYTES];
    auth_gen_salt(salt);
    auth_bytes_to_hex(salt, AUTH_SALT_BYTES, u->salt_hex);
    auth_hash_password(password, salt, u->hash_hex);

    return auth_db_save(db);
}
