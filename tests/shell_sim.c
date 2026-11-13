// shell_sim.c - uji shell asli: ketikan dikirim otomatis dari skrip
#include <stdint.h>
#include "arch.h"
#include "thread.h"
#include "heap.h"
#include "vfs.h"
#include "auth.h"
#include "console.h"
#include "shell.h"
#include "lib.h"

static long sys(long n, long a, long b, long c, long d) {
    long r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d) : "memory"); return r;
}
#define SIGALRM_BIT (1u << 13)
void console_putc(char c) { sys(4, 1, (long)&c, 1, 0); }
void console_puts(const char *s) { while (*s) console_putc(*s++); }
void console_clear(void) { kprintf("<CLEAR>\n"); }
void console_setcolor(uint8_t f, uint8_t b) { (void)f; (void)b; }
void panic(const char *m) { kprintf("PANIC: %s\n", m); sys(1, 99, 0, 0, 0); for (;;) { } }
void isr_handler(regs_t *r) { (void)r; }
uint32_t irq_save(void) { uint64_t s = SIGALRM_BIT, o = 0; sys(175, 0, (long)&s, (long)&o, 8); return (o & SIGALRM_BIT) ? 0 : 0x200; }
void irq_restore(uint32_t f) { if (f & 0x200) { uint64_t s = SIGALRM_BIT; sys(175, 1, (long)&s, 0, 8); } }
void cpu_sti(void) { uint64_t s = SIGALRM_BIT; sys(175, 1, (long)&s, 0, 8); }
void cpu_hlt(void) { sys(29, 0, 0, 0, 0); }
static void on_alarm(int sig) { (void)sig; sched_tick(); }
__asm__(".globl restorer\nrestorer:\n mov $173, %eax\n int $0x80\n");
extern void restorer(void);
struct ksigaction { void *handler; unsigned long flags; void *restorer; uint64_t mask; };

// Ketikan yang dikirim ke shell
static const char *script =
    "help user\n"
    "adduser dina rahasia\n"
    "adduser dina x\n"
    "adduser bad!name x\n"
    "adduser eka\n"
    "pw1\n"
    "pw2\n"
    "adduser eka\n"
    "pwx\n"
    "pwx\n"
    "users\n"
    "su dina\n"
    "whoami\n"
    "write f.txt hi\n"
    "create laporan.pdf\n"
    "write gambar.png data\n"
    "adduser xx yy\n"
    "passwd teddy\n"
    "passwd\n"
    "salah\n"
    "passwd\n"
    "rahasia\n"
    "baru2\n"
    "baru2\n"
    "su root\n"
    "root123\n"
    "rename dina dini\n"
    "ls\n"
    "su dini\n"
    "deluser dini\n"
    "su root\n"
    "root123\n"
    "deluser dini\n"
    "deluser root\n"
    "rename root admin\n"
    "ls\n"
    "passwd prabowo\n"
    "pass2\n"
    "pass2\n"
    "su prabowo\n"
    "su teddy\n"
    "teddy\n"
    "su prabowo\n"
    "salah\n"
    "su prabowo\n"
    "pass2\n"
    "whoami\n"
    "su root\n"
    "root123\n"
    "acltest\n"
    "users\n"
    "malloc 1000\n"
    "malloc 5000\n"
    "memslots\n"
    "memmap\n"
    "free 0\n"
    "memmap\n"
    "memslots\n"
    "malloc 99999999\n"
    "help memori\n";
static int pos;
// Input shell diambil dari skrip, bukan keyboard
int console_getc(void) {
    if (script[pos]) return (unsigned char)script[pos++];
    kprintf("\n[SKRIP SELESAI]\n"); sys(1, 0, 0, 0, 0); return 0;
}
int console_getc_nb(void) { return -1; }

static uint8_t heap_area[2 * 1024 * 1024] __attribute__((aligned(16)));
// Siapkan OS lalu jalankan shell asli
void sim_main(void) {
    heap_init(heap_area, sizeof heap_area);
    sched_init(); vfs_init(); auth_init();
    vfs_create("readme.txt", 0);
    vfs_write("readme.txt", "Selamat datang\n", 15, 0, 0);
    vfs_create("secret.txt", 0); vfs_write("secret.txt", "rahasia\n", 8, 0, 0); vfs_chmod("secret.txt", 60, 0);
    struct ksigaction sa = { (void *)on_alarm, 0x04000000 | 4, (void *)restorer, 0 };
    sys(174, 14, (long)&sa, 0, 8);
    int tv[4] = { 0, 1000, 0, 1000 }; sys(104, 0, (long)tv, 0, 0);
    cpu_sti();
    shell_run();
}
__asm__(".globl _start\n_start:\n call sim_main\n");
