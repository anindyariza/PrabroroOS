// console.h - layar, input, dan keyboard
#ifndef CONSOLE_H
#define CONSOLE_H
#include <stdint.h>

// Warna teks VGA
enum { C_BLACK, C_BLUE, C_GREEN, C_CYAN, C_RED, C_MAGENTA, C_BROWN, C_LGREY,
       C_DGREY, C_LBLUE, C_LGREEN, C_LCYAN, C_LRED, C_LMAGENTA, C_YELLOW, C_WHITE };

// Tampilan dan input
void console_init(void);
void console_putc(char c);
void console_puts(const char *s);
void console_clear(void);
void console_setcolor(uint8_t fg, uint8_t bg);
int  console_getc_nb(void);
int  console_getc(void);
void console_scroll(int delta);
void console_erase_lines(int n);    // hapus n baris di atas kursor (untuk auto-clear banner)

// Keyboard PS/2
void keyboard_init(void);
int  keyboard_getc(void);
#endif
