// boot_test.c - uji tampilan boot: jalankan kmain asli dengan layar VGA tiruan lalu cetak isi layar
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "arch.h"
#include "console.h"

uint16_t host_vga[80 * 25];

// Pengganti modul lain supaya kmain bisa dijalankan di luar OS
int keyboard_getc(void) { return -1; }
void thread_yield(void) { }
void idt_init(void) { }
void pic_init(void) { }
void pit_init(uint32_t hz) { (void)hz; }
void irq_install(int irq, irq_handler_t h) { (void)irq; (void)h; }
void keyboard_init(void) { }
void heap_init(void *b, size_t s) { (void)b; (void)s; }
void sched_init(void) { }
void sched_tick(void) { }
void vfs_init(void) { }
void auth_init(void) { }
void taskq_init(void) { }
int vfs_create(const char *n, int u) { (void)n; (void)u; return 0; }
int vfs_write(const char *n, const void *d, uint32_t l, int a, int u) { (void)n; (void)d; (void)a; (void)u; return (int)l; }
int vfs_chmod(const char *n, int p, int u) { (void)n; (void)p; (void)u; return 0; }

// Ubah kode CP437 ke UTF-8 agar bisa dicetak di terminal
static const char *cp437(uint8_t c, char *buf) {
    switch (c) {
    case 0xDB: return "\xE2\x96\x88"; case 0xBB: return "\xE2\x95\x97"; case 0xBA: return "\xE2\x95\x91";
    case 0xC9: return "\xE2\x95\x94"; case 0xC8: return "\xE2\x95\x9A"; case 0xBC: return "\xE2\x95\x9D";
    case 0xCD: return "\xE2\x95\x90";
    }
    buf[0] = (char)c; buf[1] = 0;
    return buf;
}

void shell_run(void) {
    char tmp[2];
    int last = 24;
    while (last > 0) {                                 // cari baris terakhir yang berisi
        int empty = 1;
        for (int c = 0; c < 80; c++) if ((host_vga[last * 80 + c] & 0xFF) != ' ') empty = 0;
        if (!empty) break;
        last--;
    }
    for (int r = 0; r <= last; r++) {
        int end = 79;
        while (end >= 0 && (host_vga[r * 80 + end] & 0xFF) == ' ') end--;
        for (int c = 0; c <= end; c++) fputs(cp437((uint8_t)(host_vga[r * 80 + c] & 0xFF), tmp), stdout);
        putchar('\n');
    }
    // Periksa isi layar: hanya logo dan subtitle, tanpa baris [ OK ]
    char all[80 * 25 + 1];
    for (int i = 0; i < 80 * 25; i++) all[i] = (char)(host_vga[i] & 0xFF);
    all[80 * 25] = 0;
    int bad = strstr(all, "[ OK ]") != NULL || strstr(all, "Kelompok A5 SO") == NULL;
    printf("%s\n", bad ? "UJI GAGAL: layar boot tidak sesuai" : "UJI LULUS: logo dan subtitle ada, tanpa baris [ OK ]");
    FILE *f = fopen("/tmp/screen.dat", "w");           // isi mentah (karakter + warna) untuk digambar
    fwrite(host_vga, sizeof(host_vga), 1, f);
    fclose(f);
    exit(bad);
}

void kmain(void);
int main(void) { console_init(); kmain(); return 0; }
