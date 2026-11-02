// lib.c - fungsi string, memori, dan printf untuk kernel
#include "lib.h"
#include "arch.h"
#include "console.h"

#ifndef HOST_TEST
// Fungsi standar C yang ditulis sendiri karena tidak ada libc
void *memset(void *d, int c, size_t n) { uint8_t *p = d; while (n--) *p++ = (uint8_t)c; return d; }
// Salin memori
void *memcpy(void *d, const void *s, size_t n) {
    uint8_t *dd = d; const uint8_t *ss = s;
    while (n--) *dd++ = *ss++;
    return d;
}
// Salin memori yang bisa saling tumpang tindih
void *memmove(void *d, const void *s, size_t n) {
    uint8_t *dd = d; const uint8_t *ss = s;
    if (dd < ss) { while (n--) *dd++ = *ss++; }
    else { dd += n; ss += n; while (n--) *--dd = *--ss; }
    return d;
}
// Bandingkan dua blok memori
int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x = a, *y = b;
    while (n--) { if (*x != *y) return *x - *y; x++; y++; }
    return 0;
}
// Panjang string
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
// Bandingkan dua string
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (uint8_t)*a - (uint8_t)*b;
}
// Bandingkan n karakter pertama
int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && *a == *b) { a++; b++; n--; }
    return n ? (uint8_t)*a - (uint8_t)*b : 0;
}
// Salin string
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)); return r; }
// Salin string dengan batas panjang
char *strncpy(char *d, const char *s, size_t n) {
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return d;
}
// Cari satu karakter dalam string
char *strchr(const char *s, int c) {
    for (; *s; s++) if (*s == (char)c) return (char *)s;
    return c == 0 ? (char *)s : NULL;
}
// Ubah teks angka menjadi bilangan
int atoi(const char *s) {
    int sign = 1, v = 0;
    while (*s == ' ') s++;
    if (*s == '-') { sign = -1; s++; }
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return v * sign;
}
#endif

// Tujuan output printf (layar atau buffer)
typedef struct { void (*put)(char, void *); void *ctx; } emit_t;

// Cetak karakter pengisi
static void pad(emit_t *e, int n, char c) { while (n-- > 0) e->put(c, e->ctx); }

// Cetak angka basis 10 atau 16 dengan lebar dan padding
static void emit_num(emit_t *e, uint32_t v, uint32_t base, int neg, int width, int left, int zero, int upper) {
    char tmp[34]; int n = 0;
    const char *dig = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    if (v == 0) tmp[n++] = '0';
    while (v) { tmp[n++] = dig[v % base]; v /= base; }
    int len = n + (neg ? 1 : 0);
    if (!left && !zero) pad(e, width - len, ' ');
    if (neg) e->put('-', e->ctx);
    if (!left && zero) pad(e, width - len, '0');
    while (n--) e->put(tmp[n], e->ctx);
    if (left) pad(e, width - len, ' ');
}

// Inti printf: mendukung %d %u %x %X %c %s %p %%
void kvprintf(void (*put)(char, void *), void *ctx, const char *fmt, va_list ap) {
    emit_t e = { put, ctx };
    for (; *fmt; fmt++) {
        if (*fmt != '%') { put(*fmt, ctx); continue; }
        fmt++;
        int left = 0, zero = 0, width = 0;
        for (;; fmt++) {
            if (*fmt == '-') left = 1;
            else if (*fmt == '0') zero = 1;
            else break;
        }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        while (*fmt == 'l') fmt++;
        switch (*fmt) {
        case 'd': case 'i': {
            int32_t v = va_arg(ap, int32_t);
            if (v < 0) emit_num(&e, (uint32_t)(-(v + 1)) + 1u, 10, 1, width, left, zero, 0);
            else emit_num(&e, (uint32_t)v, 10, 0, width, left, zero, 0);
            break; }
        case 'u': emit_num(&e, va_arg(ap, uint32_t), 10, 0, width, left, zero, 0); break;
        case 'x': emit_num(&e, va_arg(ap, uint32_t), 16, 0, width, left, zero, 0); break;
        case 'X': emit_num(&e, va_arg(ap, uint32_t), 16, 0, width, left, zero, 1); break;
        case 'p': put('0', ctx); put('x', ctx);
                  emit_num(&e, (uint32_t)(uintptr_t)va_arg(ap, void *), 16, 0, 8, 0, 1, 0); break;
        case 'c': { char c = (char)va_arg(ap, int);
                    if (!left) pad(&e, width - 1, ' ');
                    put(c, ctx);
                    if (left) pad(&e, width - 1, ' ');
                    break; }
        case 's': { const char *s = va_arg(ap, const char *);
                    if (!s) s = "(null)";
                    int len = 0; while (s[len]) len++;
                    if (!left) pad(&e, width - len, ' ');
                    while (*s) put(*s++, ctx);
                    if (left) pad(&e, width - len, ' ');
                    break; }
        case '%': put('%', ctx); break;
        case 0: return;
        default: put('%', ctx); put(*fmt, ctx); break;
        }
    }
}

// Tujuan printf: layar
static void put_console(char c, void *ctx) { (void)ctx; console_putc(c); }

// printf ke layar; interupsi dimatikan agar satu baris tidak terpotong
void kprintf(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    uint32_t f = irq_save();
    kvprintf(put_console, NULL, fmt, ap);
    irq_restore(f);
    va_end(ap);
}

// printf ke buffer teks
typedef struct { char *buf; size_t n, pos; } sn_t;
// Tujuan printf: buffer teks
static void put_sn(char c, void *ctx) {
    sn_t *s = ctx;
    if (s->pos + 1 < s->n) s->buf[s->pos] = c;
    s->pos++;
}
// printf ke buffer dengan batas panjang
int ksnprintf(char *buf, size_t n, const char *fmt, ...) {
    sn_t s = { buf, n, 0 };
    va_list ap; va_start(ap, fmt);
    kvprintf(put_sn, &s, fmt, ap);
    va_end(ap);
    if (n) buf[s.pos < n ? s.pos : n - 1] = 0;
    return (int)s.pos;
}
