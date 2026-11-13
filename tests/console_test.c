// console_test.c - uji scroll layar memakai layar VGA tiruan di memori
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "console.h"

// Layar VGA tiruan
uint16_t host_vga[80 * 25];
int keyboard_getc(void) { return -1; }
void thread_yield(void) { }

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

// Ambil teks satu baris layar
static void row(int r, char *out) {
    for (int c = 0; c < 80; c++) out[c] = (char)(host_vga[r * 80 + c] & 0xFF);
    out[80] = 0;
    for (int i = 79; i >= 0 && out[i] == ' '; i--) out[i] = 0;
}
static int top_number(void) { char b[81]; row(0, b); int n; return sscanf(b, "baris %d", &n) == 1 ? n : -1; }
static int bottom_text_is(const char *t) { char b[81]; for (int r = 24; r >= 0; r--) { row(r, b); if (b[0]) return strcmp(b, t) == 0; } return 0; }

// Cetak 100 baris lalu uji scroll naik, turun, batas, dan kembali ke layar aktif
int main(void) {
    console_init();
    for (int i = 1; i <= 100; i++) { char l[32]; snprintf(l, sizeof l, "baris %d\n", i); console_puts(l); }
    console_puts("prompt> ");
    int live_top = top_number();
    CHECK(live_top == 77);
    CHECK(bottom_text_is("prompt>"));

    console_scroll(1);
    CHECK(top_number() == 76);
    console_scroll(12);
    CHECK(top_number() == 64);
    console_scroll(-12);
    CHECK(top_number() == 76);
    console_scroll(-1);
    CHECK(top_number() == 77 && bottom_text_is("prompt>"));

    console_scroll(100000);
    CHECK(top_number() == 1);
    console_scroll(1);
    CHECK(top_number() == 1);
    console_scroll(-100000);
    CHECK(top_number() == 77 && bottom_text_is("prompt>"));

    console_scroll(30);
    CHECK(top_number() == 47);
    console_putc('x');
    CHECK(top_number() == 77);
    CHECK(bottom_text_is("prompt> x"));

    for (int i = 0; i < 1000; i++) console_puts("isi\n");
    console_scroll(100000);
    char t[81]; row(0, t);
    CHECK(strcmp(t, "isi") == 0);
    console_scroll(-100000);

    // Teks yang melebihi lebar 80 kolom harus berlanjut ke baris berikutnya.
    console_clear();
    char long_text[166];
    memset(long_text, 'A', 165);
    long_text[165] = 0;
    console_puts(long_text);
    char first[81], second[81], third[81];
    row(0, first); row(1, second); row(2, third);
    CHECK(strlen(first) == 80 && strspn(first, "A") == 80);
    CHECK(strlen(second) == 80 && strspn(second, "A") == 80);
    CHECK(strcmp(third, "AAAAA") == 0);

    // Backspace setelah auto-wrap harus menghapus karakter di ujung baris lama.
    console_clear();
    for (int i = 0; i < 80; i++) console_putc('X');
    console_putc('\b'); console_putc(' '); console_putc('\b');
    console_putc('Z');
    CHECK((host_vga[79] & 0xFF) == 'Z');
    CHECK((host_vga[80] & 0xFF) == ' ');

    // Baris tepat selebar 80 kolom lalu Enter: baris berikutnya langsung dipakai, tanpa baris kosong palsu.
    console_clear();
    for (int i = 0; i < 80; i++) console_putc('B');
    console_putc('\n');
    console_puts("lanjut");
    char r0[81], r1[81], r2[81];
    row(0, r0); row(1, r1); row(2, r2);
    CHECK(strspn(r0, "B") == 80);
    CHECK(strcmp(r1, "lanjut") == 0);
    CHECK(r2[0] == 0);

    // Dua Enter setelah baris 80 kolom tetap menghasilkan tepat satu baris kosong.
    console_clear();
    for (int i = 0; i < 80; i++) console_putc('B');
    console_puts("\n\nz");
    row(1, r1); row(2, r2);
    CHECK(r1[0] == 0);
    CHECK(strcmp(r2, "z") == 0);

    // Baris 160 kolom (dua baris penuh) lalu Enter.
    console_clear();
    for (int i = 0; i < 160; i++) console_putc('C');
    console_puts("\nujung");
    row(0, r0); row(1, r1); row(2, r2);
    CHECK(strspn(r0, "C") == 80 && strspn(r1, "C") == 80);
    CHECK(strcmp(r2, "ujung") == 0);

    // Di baris paling bawah: auto-wrap menggulung layar sekali saja, Enter tidak menggulung lagi.
    console_clear();
    for (int i = 0; i < 24; i++) console_puts("x\n");
    for (int i = 0; i < 80; i++) console_putc('D');
    console_putc('\n');
    console_puts("akhir");
    char r23[81], r24[81];
    row(23, r23); row(24, r24);
    CHECK(strspn(r23, "D") == 80);
    CHECK(strcmp(r24, "akhir") == 0);

    // Enter biasa (baris pendek) tetap turun satu baris.
    console_clear();
    console_puts("a\nb\n\nc");
    row(0, r0); row(1, r1); row(2, r2); char r3[81]; row(3, r3);
    CHECK(strcmp(r0, "a") == 0 && strcmp(r1, "b") == 0 && r2[0] == 0 && strcmp(r3, "c") == 0);

    printf("%s\n", fails ? "GAGAL" : "console: SEMUA LULUS");
    return fails != 0;
}
