#ifndef CONSOLE_H
#define CONSOLE_H
#include <stdint.h>

enum { C_BLACK, C_BLUE, C_GREEN, C_CYAN, C_RED, C_MAGENTA, C_BROWN, C_LGREY,
       C_DGREY, C_LBLUE, C_LGREEN, C_LCYAN, C_LRED, C_LMAGENTA, C_YELLOW, C_WHITE };

void console_init(void);
void console_putc(char c);
void console_puts(const char *s);
void console_clear(void);
void console_setcolor(uint8_t fg, uint8_t bg);
int  console_getc_nb(void);
int  console_getc(void);
void console_scroll(int delta);   /* scrollback: >0 naik, <0 turun (dipanggil dari keyboard) */

void keyboard_init(void);
int  keyboard_getc(void);
#endif
