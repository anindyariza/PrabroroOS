// lib.h - fungsi string, memori, dan printf untuk kernel
#ifndef LIB_H
#define LIB_H
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

// Kernel tidak punya libc, jadi fungsi ini ditulis sendiri di lib.c
#ifdef HOST_TEST
#include <string.h>
#include <stdlib.h>
#else
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
char *strcpy(char *d, const char *s);
char *strncpy(char *d, const char *s, size_t n);
char *strchr(const char *s, int c);
int atoi(const char *s);
#endif

// printf ke layar dan ke buffer teks
void kprintf(const char *fmt, ...);
int ksnprintf(char *buf, size_t n, const char *fmt, ...);
void kvprintf(void (*put)(char, void *), void *ctx, const char *fmt, va_list ap);

#endif
