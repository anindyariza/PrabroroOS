// keyboard.c - driver keyboard PS/2 (IRQ1)
#include "console.h"
#include "arch.h"

// Antrian tombol yang belum dibaca
#define KB_BUF 64
static volatile uint8_t buf[KB_BUF];
static volatile uint32_t head, tail;
// Status Shift, Caps Lock, dan awalan tombol khusus 0xE0
static int shift, caps, e0;

// Tabel scancode ke karakter tanpa Shift
static const char normal[58] = {
    0, 27, '1','2','3','4','5','6','7','8','9','0','-','=', '\b', '\t',
    'q','w','e','r','t','y','u','i','o','p','[',']','\n', 0, 'a','s',
    'd','f','g','h','j','k','l',';','\'','`', 0, '\\','z','x','c','v',
    'b','n','m',',','.','/', 0, '*', 0, ' '
};
// Tabel scancode ke karakter dengan Shift
static const char shifted[58] = {
    0, 27, '!','@','#','$','%','^','&','*','(',')','_','+', '\b', '\t',
    'Q','W','E','R','T','Y','U','I','O','P','{','}','\n', 0, 'A','S',
    'D','F','G','H','J','K','L',':','"','~', 0, '|','Z','X','C','V',
    'B','N','M','<','>','?', 0, '*', 0, ' '
};

// Masukkan tombol ke antrian
static void kb_push(char c) {
    uint32_t n = (head + 1) % KB_BUF;
    if (n != tail) { buf[head] = (uint8_t)c; head = n; }
}

// Dipanggil setiap ada tombol ditekan atau dilepas
static void kb_irq(regs_t *r) {
    (void)r;
    uint8_t sc = inb(0x60);
    if (sc == 0xE0) { e0 = 1; return; }
    // Tombol khusus (PageUp, PageDown, panah, Home, End) dipakai untuk scroll layar
    if (e0) {
        e0 = 0;
        if (sc & 0x80) return;
        switch (sc) {
        case 0x49: console_scroll(12); break;
        case 0x51: console_scroll(-12); break;
        case 0x48: console_scroll(1); break;
        case 0x50: console_scroll(-1); break;
        case 0x47: console_scroll(100000); break;
        case 0x4F: console_scroll(-100000); break;
        }
        return;
    }
    int release = sc & 0x80;
    sc &= 0x7F;
    if (sc == 0x2A || sc == 0x36) { shift = !release; return; }
    if (sc == 0x3A) { if (!release) caps = !caps; return; }
    if (release || sc >= 58) return;
    char c = shift ? shifted[sc] : normal[sc];
    if (caps && c >= 'a' && c <= 'z') c = (char)(c - 32);
    else if (caps && c >= 'A' && c <= 'Z' && shift) c = (char)(c + 32);
    if (c) kb_push(c);
}

// Siapkan keyboard
void keyboard_init(void) {
    while (inb(0x64) & 0x01) (void)inb(0x60);
    irq_install(1, kb_irq);
}

// Ambil satu tombol dari antrian; -1 jika kosong
int keyboard_getc(void) {
    uint32_t f = irq_save();
    int c = -1;
    if (tail != head) { c = buf[tail]; tail = (tail + 1) % KB_BUF; }
    irq_restore(f);
    return c;
}
