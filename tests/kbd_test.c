// kbd_test.c - uji jalur tombol: scancode PageUp, PageDown, panah, Home, dan End
#include <stdio.h>
#include <stdint.h>
#include "arch.h"
#include "console.h"
static int n; static int last[8];
void console_scroll(int d) { last[n++] = d; }
static uint8_t feed[16]; static int fi;
uint8_t inb(uint16_t p) { (void)p; return feed[fi++]; }
void outb(uint16_t p, uint8_t v) { (void)p; (void)v; }
static irq_handler_t h;
void irq_install(int irq, irq_handler_t f) { (void)irq; h = f; }
#define KB_TEST
#include "../kernel/keyboard.c"
// Kirim scancode ke handler keyboard asli lalu cek scroll yang dipanggil
int main(void) {
    keyboard_init();
    uint8_t seq[][2] = { {0x49,0}, {0x51,0}, {0x48,0}, {0x50,0}, {0x47,0}, {0x4F,0} };
    int want[] = { 12, -12, 1, -1, 100000, -100000 }, ok = 1;
    for (int i = 0; i < 6; i++) { n = 0; fi = 0; feed[0] = 0xE0; feed[1] = seq[i][0]; h(0); h(0); if (n != 1 || last[0] != want[i]) ok = 0; }
    n = 0; fi = 0; feed[0] = 0xE0; feed[1] = 0xC9; h(0); h(0); if (n != 0) ok = 0;
    n = 0; fi = 0; feed[0] = 0x1E; h(0); if (n != 0 || keyboard_getc() != 'a') ok = 0;
    printf("jalur tombol scroll: %s\n", ok ? "LULUS" : "GAGAL");
    return !ok;
}
