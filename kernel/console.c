#include "console.h"
#include "arch.h"
#include "thread.h"

#ifdef HOST_TEST
extern uint16_t host_vga[80 * 25];
#define VGA ((volatile uint16_t *)host_vga)
static inline void outb(uint16_t p, uint8_t v) { (void)p; (void)v; }
static inline uint8_t inb(uint16_t p) { (void)p; return 0x20; }   /* THR kosong, tidak ada input */
#else
#define VGA ((volatile uint16_t *)0xB8000)
#endif
#define COM1 0x3F8

/* ---- scrollback: baris yang keluar dari atas layar disimpan di ring buffer ---- */
#define HIST_LINES 400
static uint16_t hist[HIST_LINES][80];
static int hist_head, hist_count;       /* posisi tulis berikutnya, jumlah baris tersimpan */
static uint16_t live[25][80];           /* salinan layar aktif saat sedang melihat riwayat */
static int view_off;                    /* 0 = layar aktif; >0 = naik sekian baris */

static int cx, cy;
static uint8_t attr = 0x07;

static void vga_cursor(void) {
    uint16_t pos = (uint16_t)(cy * 80 + cx);
    outb(0x3D4, 14); outb(0x3D5, (uint8_t)(pos >> 8));
    outb(0x3D4, 15); outb(0x3D5, (uint8_t)(pos & 0xFF));
}

static void hist_push(void) {
    for (int c = 0; c < 80; c++) hist[hist_head][c] = VGA[c];
    hist_head = (hist_head + 1) % HIST_LINES;
    if (hist_count < HIST_LINES) hist_count++;
}

static void vga_scroll(void) {
    hist_push();
    for (int i = 0; i < 80 * 24; i++) VGA[i] = VGA[i + 80];
    for (int i = 80 * 24; i < 80 * 25; i++) VGA[i] = (uint16_t)(' ' | (attr << 8));
    cy = 24;
}

static void vga_putc(char c) {
    if (c == '\n') { cx = 0; cy++; }
    else if (c == '\r') cx = 0;
    else if (c == '\b') { if (cx > 0) cx--; }
    else if (c == '\t') cx = (cx + 8) & ~7;
    else { VGA[cy * 80 + cx] = (uint16_t)((uint8_t)c | (attr << 8)); cx++; }
    if (cx >= 80) { cx = 0; cy++; }
    if (cy >= 25) vga_scroll();
    vga_cursor();
}

static void cursor_show(void) {
    outb(0x3D4, 0x0A); outb(0x3D5, 14);
    outb(0x3D4, 0x0B); outb(0x3D5, 15);
    vga_cursor();
}
static void cursor_hide(void) { outb(0x3D4, 0x0A); outb(0x3D5, 0x20); }

static const uint16_t *line_at(int i) {      /* baris ke-i dari (riwayat + layar aktif) */
    if (i < hist_count) return hist[(hist_head - hist_count + i + HIST_LINES) % HIST_LINES];
    return live[i - hist_count];
}

static void view_render(void) {
    int start = hist_count - view_off;
    for (int r = 0; r < 25; r++) {
        const uint16_t *src = line_at(start + r);
        for (int c = 0; c < 80; c++) VGA[r * 80 + c] = src[c];
    }
}

static void live_restore(void) {
    for (int r = 0; r < 25; r++) for (int c = 0; c < 80; c++) VGA[r * 80 + c] = live[r][c];
    view_off = 0;
    cursor_show();
}

/* Dipanggil dari keyboard IRQ (IF=0) : delta>0 naik, delta<0 turun */
void console_scroll(int delta) {
    uint32_t f = irq_save();
    int target = view_off + delta;
    if (target > hist_count) target = hist_count;
    if (target < 0) target = 0;
    if (target != view_off) {
        if (view_off == 0) {
            for (int r = 0; r < 25; r++) for (int c = 0; c < 80; c++) live[r][c] = VGA[r * 80 + c];
            cursor_hide();
        }
        if (target == 0) live_restore();
        else { view_off = target; view_render(); }
    }
    irq_restore(f);
}

static void serial_init(void) {
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x01);
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, 0xC7);
    outb(COM1 + 4, 0x0B);
}

static void serial_putc(char c) {
    for (int i = 0; i < 100000; i++) if (inb(COM1 + 5) & 0x20) break;
    outb(COM1, (uint8_t)c);
}

void console_init(void) {
    serial_init();
    console_clear();
}

void console_setcolor(uint8_t fg, uint8_t bg) { attr = (uint8_t)((bg << 4) | (fg & 0x0F)); }

void console_clear(void) {
    for (int i = 0; i < 80 * 25; i++) VGA[i] = (uint16_t)(' ' | (attr << 8));
    cx = cy = 0;
    view_off = 0; hist_count = 0; hist_head = 0;
    cursor_show();
    serial_putc(0x1B); serial_putc('['); serial_putc('2'); serial_putc('J');
    serial_putc(0x1B); serial_putc('['); serial_putc('H');
}

void console_putc(char c) {
    uint32_t f = irq_save();
    if (view_off) live_restore();            /* ada output baru -> kembali ke layar aktif */
    vga_putc(c);
    if (c == '\n') serial_putc('\r');
    serial_putc(c);
    irq_restore(f);
}

void console_puts(const char *s) { while (*s) console_putc(*s++); }

int console_getc_nb(void) {
    int c = keyboard_getc();
    if (c >= 0) return c;
    if (inb(COM1 + 5) & 0x01) {
        c = inb(COM1);
        if (c == '\r') c = '\n';
        return c;
    }
    return -1;
}

int console_getc(void) {
    for (;;) {
        int c = console_getc_nb();
        if (c >= 0) return c;
        thread_yield();
        cpu_hlt();
    }
}
