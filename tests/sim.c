// sim.c - simulator: menjalankan scheduler dan demo asli sebagai program Linux 32-bit
#include <stdint.h>
#include "arch.h"
#include "thread.h"
#include "sync.h"
#include "heap.h"
#include "vfs.h"
#include "auth.h"
#include "demos.h"
#include "lib.h"

// Panggilan sistem Linux tanpa libc
static long sys(long n, long a, long b, long c, long d) {
    long r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d) : "memory");
    return r;
}
#define SIGALRM_BIT (1u << 13)

void console_putc(char c) { sys(4, 1, (long)&c, 1, 0); }
void panic(const char *m) { kprintf("PANIC: %s\n", m); sys(1, 99, 0, 0, 0); for (;;) { } }
void isr_handler(regs_t *r) { (void)r; }

// Mematikan interupsi = memblokir sinyal timer
uint32_t irq_save(void) {
    uint64_t set = SIGALRM_BIT, old = 0;
    sys(175, 0 , (long)&set, (long)&old, 8);
    return (old & SIGALRM_BIT) ? 0 : 0x200;
}
void irq_restore(uint32_t f) {
    if (f & 0x200) { uint64_t set = SIGALRM_BIT; sys(175, 1 , (long)&set, 0, 8); }
}
void cpu_sti(void) { uint64_t set = SIGALRM_BIT; sys(175, 1, (long)&set, 0, 8); }
// hlt = menunggu sinyal
void cpu_hlt(void) { sys(29, 0, 0, 0, 0); }

// Sinyal timer berperan sebagai interupsi timer
static void on_alarm(int sig) { (void)sig; sched_tick(); }

__asm__(".globl restorer\nrestorer:\n mov $173, %eax\n int $0x80\n");
extern void restorer(void);
struct ksigaction { void *handler; unsigned long flags; void *restorer; uint64_t mask; };

// Atur sinyal timer setiap 1 ms
static void start_timer(void) {
    struct ksigaction sa = { (void *)on_alarm, 0x04000000 | 4 , (void *)restorer, 0 };
    sys(174, 14, (long)&sa, 0, 8);
    int tv[4] = { 0, 1000, 0, 1000 };
    sys(104, 0, (long)tv, 0, 0);
}

static uint8_t heap_area[2 * 1024 * 1024] __attribute__((aligned(16)));
extern uint8_t __bss_start_dummy;

static volatile int done_count;
static void tiny(void *a) { (void)a; done_count++; }

// Jalankan semua skenario demo
void sim_main(void) {
    heap_init(heap_area, sizeof heap_area);
    sched_init();
    vfs_init(); auth_init();
    start_timer();
    cpu_sti();
    kprintf("##### SIM 1: thread + status (trace)\n");  demo_threads();
    kprintf("##### SIM 2: race tanpa sinkronisasi\n");  demo_race(0, 3000000);
    kprintf("##### SIM 3: race dengan mutex\n");        demo_race(1, 100000);
    kprintf("##### SIM 4: race dengan semaphore\n");    demo_race(2, 100000);
    kprintf("##### SIM 5: deadlock + recovery\n");      demo_deadlock(0);
    kprintf("##### SIM 6: lock ordering\n");            demo_deadlock(1);
    kprintf("##### SIM 7: memtest\n");                  demo_memtest();
    kprintf("##### SIM 8: fstest\n");                   demo_fstest();
    kprintf("##### SIM 9: acltest\n");                  demo_acltest();
    kprintf("##### SIM 10: 120 thread berurutan (daur ulang slot, tabel hanya 32)\n");
    heap_stats_t h0, h1; thread_reap(); heap_get_stats(&h0);
    int created = 0;
    for (int i = 0; i < 120; i++) { thread_t *t = thread_create("tiny", tiny, 0); if (!t) break; created++; thread_join(t); }
    thread_reap(); heap_get_stats(&h1);
    kprintf("dibuat=%d selesai=%d heap used %u -> %u : %s\n", created, done_count, (uint32_t)h0.used, (uint32_t)h1.used,
            (created == 120 && done_count == 120 && h0.used == h1.used) ? "PASS" : "FAIL");
    kprintf("##### AKHIR\n"); ps_print(0); mem_print();
    kprintf("switch=%u ticks=%u\n", sched_switches(), get_ticks());
    sys(1, 0, 0, 0, 0);
}
__asm__(".globl _start\n_start:\n call sim_main\n");
