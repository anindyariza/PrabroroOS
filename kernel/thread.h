// thread.h - thread dan penjadwal Round Robin
#ifndef THREAD_H
#define THREAD_H
#include <stdint.h>

// Pengaturan: 32 thread, stack 8 KB, timer 1000 Hz, jatah 5 ms
#define MAX_THREADS   32
#ifndef STACK_SIZE
#define STACK_SIZE    8192
#endif
#define TIMER_HZ      1000
#define QUANTUM_TICKS 5
int  sched_get_quantum(void);
void sched_set_quantum(int ticks);

// Lima status thread
typedef enum { TS_UNUSED = 0, TS_NEW, TS_READY, TS_RUNNING, TS_WAITING, TS_TERMINATED } tstate_t;
// Alasan thread menunggu
typedef enum { WAIT_NONE = 0, WAIT_SLEEP, WAIT_JOIN, WAIT_MUTEX } wait_t;

// Catatan satu thread
typedef struct thread {
    int       tid;
    char      name[16];
    tstate_t  state;
    uint32_t  esp;
    uint8_t  *stack;
    void    (*entry)(void *);
    void     *arg;
    int       exit_code;
    uint32_t  cpu_ticks;
    uint32_t  quantum_left;
    wait_t    wait_kind;
    void     *wait_obj;
    uint32_t  wake_tick;
    struct thread *qnext;       // tautan khusus antrean READY scheduler
    struct thread *wqnext;      // tautan khusus antrean tunggu mutex
    int    traced_birth;        // 1 = transisi NEW->READY->RUNNING sudah pernah dicetak
} thread_t;

// Fungsi thread dan penjadwal
void       sched_init(void);
thread_t  *thread_create(const char *name, void (*fn)(void *), void *arg);
void       thread_exit(int code) __attribute__((noreturn));
void       thread_yield(void);
void       thread_sleep(uint32_t ms);
int        thread_join(thread_t *t);
int        thread_kill(int tid);
void       thread_reap(void);
thread_t  *thread_self(void);
thread_t  *thread_by_tid(int tid);
thread_t  *thread_at(int index);

// Dipakai mutex (interupsi harus mati)
void       thread_block_current(wait_t kind, void *obj);
void       thread_wake(thread_t *t);

void       sched_tick(void);
void       sched_set_trace(int on);
int        sched_get_trace(void);
uint32_t   sched_switches(void);
uint32_t   get_ticks(void);
void       sched_rtc_info(int *aktif, uint32_t *detik, int32_t *selisih_ms);
const char *tstate_name(tstate_t s);

// Tukar stack antar thread (assembly di isr.S)
void switch_context(uint32_t *old_esp, uint32_t new_esp);
#endif
