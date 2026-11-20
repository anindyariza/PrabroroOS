// arch.h - akses port I/O, kontrol interupsi, dan isi stack saat interupsi
#ifndef ARCH_H
#define ARCH_H
#include <stdint.h>
#include <stddef.h>

// Tiga mode: uji di komputer biasa, simulator, dan kernel asli
#if defined(HOST_TEST)

static inline uint32_t irq_save(void) { return 0; }
static inline void irq_restore(uint32_t f) { (void)f; }
static inline void cpu_sti(void) { }
static inline void cpu_hlt(void) { }
#elif defined(SIM_USER)

uint32_t irq_save(void);
void irq_restore(uint32_t f);
void cpu_sti(void);
void cpu_hlt(void);
static inline void outb(uint16_t p, uint8_t v) { (void)p; (void)v; }
static inline void outw(uint16_t p, uint16_t v) { (void)p; (void)v; }
#else
// Baca dan tulis port perangkat keras
static inline void outb(uint16_t port, uint8_t v) { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port)); }
static inline void outw(uint16_t port, uint16_t v) { __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(port)); }
static inline uint8_t inb(uint16_t port) { uint8_t r; __asm__ volatile("inb %1, %0" : "=a"(r) : "Nd"(port)); return r; }

// Matikan interupsi dan ingat keadaan lamanya (membuat operasi menjadi atomik)
static inline uint32_t irq_save(void) {
    uint32_t f;
    __asm__ volatile("pushf; pop %0; cli" : "=r"(f) : : "memory");
    return f;
}
// Kembalikan keadaan interupsi seperti sebelum irq_save
static inline void irq_restore(uint32_t f) {
    if (f & 0x200) __asm__ volatile("sti" : : : "memory");
}
static inline void cpu_sti(void) { __asm__ volatile("sti" : : : "memory"); }
static inline void cpu_hlt(void) { __asm__ volatile("hlt" : : : "memory"); }
#endif

// Isi stack saat interupsi, urutannya sama dengan isr.S
typedef struct regs {
    uint32_t edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax;
    uint32_t int_no, err_code;
    uint32_t eip, cs, eflags;
} regs_t;

typedef void (*irq_handler_t)(regs_t *);

// Fungsi interupsi dan timer (ada di arch.c)
void idt_init(void);
void pic_init(void);
void pit_init(uint32_t hz);
int  rtc_detik(void);                    // detik RTC (CMOS) 0-59, -1 jika gagal
void irq_install(int irq, irq_handler_t h);
void panic(const char *msg) __attribute__((noreturn));

#endif
