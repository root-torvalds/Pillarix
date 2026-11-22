#include "px.h"

PX_ICON("math");

typedef struct { const char* p; int err; } MathParser;

static void math_skip(MathParser* m) {
    while (*m->p == ' ' || *m->p == '\t') m->p++;
}

static double math_expr(MathParser* m);

static double math_primary(MathParser* m) {
    math_skip(m);
    if (*m->p == '(') {
        m->p++;
        double v = math_expr(m);
        math_skip(m);
        if (*m->p != ')') { if (!m->err) m->err = 1; return 0; }
        m->p++;
        return v;
    }
    if ((*m->p >= '0' && *m->p <= '9') || *m->p == '.') {
        double v = 0; int digits = 0;
        while (*m->p >= '0' && *m->p <= '9') { v = v * 10.0 + (*m->p - '0'); m->p++; digits++; }
        if (*m->p == '.') {
            m->p++;
            double scale = 0.1;
            while (*m->p >= '0' && *m->p <= '9') { v += (*m->p - '0') * scale; scale /= 10.0; m->p++; digits++; }
        }
        if (digits == 0) { if (!m->err) m->err = 1; return 0; }
        return v;
    }
    if (!m->err) m->err = 1;
    return 0;
}

static double math_unary(MathParser* m) {
    math_skip(m);
    if (*m->p == '-') { m->p++; return -math_unary(m); }
    if (*m->p == '+') { m->p++; return math_unary(m); }
    return math_primary(m);
}

static double math_term(MathParser* m) {
    double v = math_unary(m);
    for (;;) {
        math_skip(m);
        if (*m->p == '*') { m->p++; v *= math_unary(m); }
        else if (*m->p == '/') {
            m->p++;
            double d = math_unary(m);
            if (d == 0.0) { if (!m->err) m->err = 2; return 0; }
            v /= d;
        } else break;
    }
    return v;
}

static double math_expr(MathParser* m) {
    double v = math_term(m);
    for (;;) {
        math_skip(m);
        if (*m->p == '+') { m->p++; v += math_term(m); }
        else if (*m->p == '-') { m->p++; v -= math_term(m); }
        else break;
    }
    return v;
}

static void math_format(double v, char* out) {
    int n = 0;
    if (v != v) { out[0]='n'; out[1]='a'; out[2]='n'; out[3]='\0'; return; }
    if (v < 0) { out[n++] = '-'; v = -v; }
    if (v >= 1e18) {
        const char* ov = "overflow";
        for (int i = 0; ov[i]; i++) out[n++] = ov[i];
        out[n] = '\0';
        return;
    }
    uint64_t ip = (uint64_t)v;
    uint64_t f = (uint64_t)((v - (double)ip) * 100000000.0 + 0.5);
    if (f >= 100000000ULL) { ip++; f -= 100000000ULL; }
    char tmp[24]; int t = 0;
    if (ip == 0) tmp[t++] = '0';
    while (ip > 0) { tmp[t++] = '0' + (int)(ip % 10); ip /= 10; }
    while (t > 0) out[n++] = tmp[--t];
    if (f > 0) {
        char fd[8];
        for (int i = 7; i >= 0; i--) { fd[i] = '0' + (int)(f % 10); f /= 10; }
        int last = 7;
        while (last >= 0 && fd[last] == '0') last--;
        out[n++] = '.';
        for (int i = 0; i <= last; i++) out[n++] = fd[i];
    }
    out[n] = '\0';
}

int main(int argc, char** argv) {
    if (argc < 2) {
        printf("Usage: math <expr>\n");
        return 1;
    }
    char expr[256];
    int ei = 0;
    for (int a = 1; a < argc; a++) {
        for (int k = 0; argv[a][k] != '\0' && ei < 250; k++) expr[ei++] = argv[a][k];
        if (ei < 250) expr[ei++] = ' ';
    }
    expr[ei] = '\0';

    MathParser mp = { expr, 0 };
    double res = math_expr(&mp);
    math_skip(&mp);
    if (!mp.err && *mp.p != '\0') mp.err = 1;

    if (mp.err == 2) {
        printf("math: division by zero\n");
        return 1;
    }
    if (mp.err) {
        printf("math: syntax error\n");
        return 1;
    }

    char rb[48];
    math_format(res, rb);
    printf(rb);
    printf("\n");
    return 0;
}
