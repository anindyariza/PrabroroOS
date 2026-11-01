/* Uji scrollback: console.c ASLI dengan layar VGA palsu di memori. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "console.h"

uint16_t host_vga[80 * 25];
int keyboard_getc(void) { return -1; }
void thread_yield(void) { }

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void row(int r, char *out) {                 /* teks baris layar tanpa spasi akhir */
    for (int c = 0; c < 80; c++) out[c] = (char)(host_vga[r * 80 + c] & 0xFF);
    out[80] = 0;
    for (int i = 79; i >= 0 && out[i] == ' '; i--) out[i] = 0;
}
static int top_number(void) { char b[81]; row(0, b); int n; return sscanf(b, "baris %d", &n) == 1 ? n : -1; }
static int bottom_text_is(const char *t) { char b[81]; for (int r = 24; r >= 0; r--) { row(r, b); if (b[0]) return strcmp(b, t) == 0; } return 0; }

int main(void) {
    console_init();
    for (int i = 1; i <= 100; i++) { char l[32]; snprintf(l, sizeof l, "baris %d\n", i); console_puts(l); }
    console_puts("prompt> ");
    int live_top = top_number();                       /* 100 baris + prompt = 101 baris; 25 terlihat */
    CHECK(live_top == 77);                             /* 101 baris total, 25 terlihat -> mulai baris 77 */
    CHECK(bottom_text_is("prompt>"));

    console_scroll(1);                                 /* panah atas: naik 1 baris */
    CHECK(top_number() == 76);
    console_scroll(12);                                /* PageUp */
    CHECK(top_number() == 64);
    console_scroll(-12);                               /* PageDown */
    CHECK(top_number() == 76);
    console_scroll(-1);
    CHECK(top_number() == 77 && bottom_text_is("prompt>"));   /* kembali persis ke layar aktif */

    console_scroll(100000);                            /* Home: paling atas */
    CHECK(top_number() == 1);
    console_scroll(1);                                 /* sudah di batas atas */
    CHECK(top_number() == 1);
    console_scroll(-100000);                           /* End */
    CHECK(top_number() == 77 && bottom_text_is("prompt>"));

    console_scroll(30);                                /* lihat riwayat lalu ketik: harus snap ke bawah */
    CHECK(top_number() == 47);
    console_putc('x');
    CHECK(top_number() == 77);
    CHECK(bottom_text_is("prompt> x"));

    for (int i = 0; i < 1000; i++) console_puts("isi\n");   /* riwayat penuh (>400) tidak rusak */
    console_scroll(100000);
    char t[81]; row(0, t);
    CHECK(strcmp(t, "isi") == 0);                       /* riwayat lama sudah tertimpa ring buffer */
    console_scroll(-100000);
    printf("%s\n", fails ? "GAGAL" : "scrollback: SEMUA LULUS");
    return fails != 0;
}
