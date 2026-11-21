// console.c - layar VGA 80x25, port serial, input, dan riwayat scroll
#include "console.h"
#include "arch.h"
#include "thread.h"

#ifdef HOST_TEST
extern uint16_t host_vga[80 * 25];
#define VGA ((volatile uint16_t *)host_vga)
// Pengganti port I/O saat diuji di komputer biasa
static inline void outb(uint16_t p, uint8_t v) { (void)p; (void)v; }
static inline uint8_t inb(uint16_t p) { (void)p; return 0x20; }
#else
#define VGA ((volatile uint16_t *)0xB8000)
#endif
// Port serial pertama
#define COM1 0x3F8

// Riwayat: 400 baris yang sudah keluar dari atas layar
#define HIST_LINES 400
static uint16_t hist[HIST_LINES][80];
static int hist_head, hist_count;
// Salinan layar aktif saat sedang melihat riwayat
static uint16_t live[25][80];
// 0 = layar aktif, lebih dari 0 = naik sekian baris
static int view_off;

// Posisi kursor (kolom, baris)
static int cx, cy;
// Warna teks sekarang
static uint8_t attr = 0x07;
// 1 jika kursor baru saja turun ke baris berikutnya karena teks mencapai kolom 80
static int wrapped;

// Pindahkan kursor ke posisi sekarang
static void vga_cursor(void) {
    uint16_t pos = (uint16_t)(cy * 80 + cx);
    outb(0x3D4, 14); outb(0x3D5, (uint8_t)(pos >> 8));
    outb(0x3D4, 15); outb(0x3D5, (uint8_t)(pos & 0xFF));
}

// Simpan baris paling atas ke riwayat sebelum hilang
static void hist_push(void) {
    for (int c = 0; c < 80; c++) hist[hist_head][c] = VGA[c];
    hist_head = (hist_head + 1) % HIST_LINES;
    if (hist_count < HIST_LINES) hist_count++;
}

// Geser layar satu baris ke atas
static void vga_scroll(void) {
    hist_push();
    for (int i = 0; i < 80 * 24; i++) VGA[i] = VGA[i + 80];
    for (int i = 80 * 24; i < 80 * 25; i++) VGA[i] = (uint16_t)(' ' | (attr << 8));
    cy = 24;
}

// Tulis satu karakter ke layar (termasuk enter, backspace, tab)
static void vga_putc(char c) {
    /* Setelah auto-wrap kursor sudah di awal baris berikutnya, jadi Enter di titik itu
       tidak boleh turun lagi (kalau tidak, muncul baris kosong palsu di baris selebar 80 kolom). */
    int after_wrap = wrapped;
    wrapped = 0;
    if (c == '\n') { cx = 0; if (!after_wrap) cy++; }
    else if (c == '\r') cx = 0;
    else if (c == '\b') {
        /* Backspace harus dapat kembali ke baris sebelumnya setelah auto-wrap. */
        if (cx > 0) cx--;
        else if (cy > 0) { cy--; cx = 79; }
    }
    else if (c == '\t') cx = (cx + 8) & ~7;
    else { VGA[cy * 80 + cx] = (uint16_t)((uint8_t)c | (attr << 8)); cx++; }
    if (cx >= 80) { cx = 0; cy++; wrapped = 1; }
    if (cy >= 25) vga_scroll();
    vga_cursor();
}

// Tampilkan kursor
static void cursor_show(void) {
    outb(0x3D4, 0x0A); outb(0x3D5, 14);
    outb(0x3D4, 0x0B); outb(0x3D5, 15);
    vga_cursor();
}
// Sembunyikan kursor saat melihat riwayat
static void cursor_hide(void) { outb(0x3D4, 0x0A); outb(0x3D5, 0x20); }

// Ambil baris ke-i dari gabungan riwayat dan layar aktif
static const uint16_t *line_at(int i) {
    if (i < hist_count) return hist[(hist_head - hist_count + i + HIST_LINES) % HIST_LINES];
    return live[i - hist_count];
}

// Gambar jendela riwayat sesuai posisi scroll
static void view_render(void) {
    int start = hist_count - view_off;
    for (int r = 0; r < 25; r++) {
        const uint16_t *src = line_at(start + r);
        for (int c = 0; c < 80; c++) VGA[r * 80 + c] = src[c];
    }
}

// Kembali ke layar aktif
static void live_restore(void) {
    for (int r = 0; r < 25; r++) for (int c = 0; c < 80; c++) VGA[r * 80 + c] = live[r][c];
    view_off = 0;
    cursor_show();
}

// Scroll layar: angka positif naik, negatif turun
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

// Siapkan port serial: 115200 baud, 8N1
static void serial_init(void) {
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x01);
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, 0xC7);
    outb(COM1 + 4, 0x0B);
}

// Kirim satu karakter ke serial
static void serial_putc(char c) {
    for (int i = 0; i < 100000; i++) if (inb(COM1 + 5) & 0x20) break;
    outb(COM1, (uint8_t)c);
}

// Mulai konsol
void console_init(void) {
    serial_init();
    console_clear();
}

// Atur warna teks dan latar
void console_setcolor(uint8_t fg, uint8_t bg) { attr = (uint8_t)((bg << 4) | (fg & 0x0F)); }

// Bersihkan layar dan riwayat
void console_clear(void) {
    for (int i = 0; i < 80 * 25; i++) VGA[i] = (uint16_t)(' ' | (attr << 8));
    cx = cy = 0; wrapped = 0;
    view_off = 0; hist_count = 0; hist_head = 0;
    cursor_show();
    serial_putc(0x1B); serial_putc('['); serial_putc('2'); serial_putc('J');
    serial_putc(0x1B); serial_putc('['); serial_putc('H');
}

// Hapus n baris di atas posisi kursor saat ini (timpa dengan spasi, warna normal)
// Dipakai untuk menghapus banner notifikasi setelah beberapa detik
void console_erase_lines(int n) {
    uint32_t f = irq_save();
    uint8_t  norm = 0x07;                      // abu-abu di atas hitam
    int start = cy - n;
    if (start < 0) start = 0;
    for (int r = start; r < cy; r++)
        for (int c = 0; c < 80; c++)
            VGA[r * 80 + c] = (uint16_t)(' ' | (norm << 8));
    // Reset attr global ke normal agar teks berikutnya tidak ikut merah
    attr = norm;
    // Pindahkan kursor ke awal area yang baru dihapus
    cy = start;
    cx = 0;
    wrapped = 0;
    vga_cursor();
    irq_restore(f);
}

// Kirim karakter ke serial; karakter blok dan garis ganda VGA (CP437) diubah ke UTF-8 agar terbaca di terminal
static void serial_put_text(char c) {
    static const struct { uint8_t cp; const char *utf8; } map[] = {
        { 0xDB, "\xE2\x96\x88" }, { 0xBB, "\xE2\x95\x97" }, { 0xBA, "\xE2\x95\x91" },
        { 0xC9, "\xE2\x95\x94" }, { 0xC8, "\xE2\x95\x9A" }, { 0xBC, "\xE2\x95\x9D" },
        { 0xCD, "\xE2\x95\x90" },
    };
    for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if ((uint8_t)c != map[i].cp) continue;
        for (const char *p = map[i].utf8; *p; p++) serial_putc(*p);
        return;
    }
    serial_putc(c);
}

// Cetak ke layar dan serial sekaligus
void console_putc(char c) {
    uint32_t f = irq_save();
    if (view_off) live_restore();
    vga_putc(c);
    if (c == '\n') serial_putc('\r');
    serial_put_text(c);
    irq_restore(f);
}

// Cetak satu string
void console_puts(const char *s) { while (*s) console_putc(*s++); }

// Ambil input tanpa menunggu (keyboard dulu, lalu serial); -1 jika kosong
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

// Tunggu sampai ada input sambil memberi giliran thread lain
int console_getc(void) {
    for (;;) {
        int c = console_getc_nb();
        if (c >= 0) return c;
        thread_yield();
        cpu_hlt();
    }
}
