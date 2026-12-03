// thread.c - thread, status, dan penjadwal Round Robin preemptive
#include "thread.h"
#include "sync.h"
#include "heap.h"
#include "lib.h"
#include "arch.h"
#include "console.h"

// Tabel thread (maksimal 32)
static thread_t table[MAX_THREADS];
// Thread yang sedang jalan, dan idle (jalan jika tidak ada yang siap)
static thread_t *current, *idle;
// Antrian thread READY (masuk duluan, keluar duluan)
static thread_t *rq_head, *rq_tail;
// Nomor thread berikutnya
static int next_tid = 2;
// 1 = tampilkan setiap perubahan status
static int trace;
static uint32_t trace_events;
// Jumlah detak timer sejak boot (1 tick = 1 ms)
static volatile uint32_t g_ticks;             // jam sistem dalam ms (sleep dan deadline memakai ini)
static uint32_t pit_hitung;                    // jumlah IRQ timer sejak boot
static uint32_t sub_dasar;                     // pit_hitung saat pergantian detik RTC terakhir
static uint32_t rtc_detik_total;               // pergantian detik RTC sejak boot
static int rtc_aktif, rtc_terakhir;

#ifdef SIM_USER
static int rtc_baca(void) { return -1; }       // simulator Linux tidak memakai RTC
#else
static int rtc_baca(void) { return rtc_detik(); }
#endif
static uint32_t n_switches;

// Nama status untuk ditampilkan
static const char *snames[] = { "UNUSED", "NEW", "READY", "RUNNING", "WAITING", "TERMINATED" };
// Nama status untuk ditampilkan
const char *tstate_name(tstate_t s) { return snames[s]; }

// Jumlah tick sejak boot
uint32_t get_ticks(void) { return g_ticks; }

static volatile int g_quantum = QUANTUM_TICKS;
int  sched_get_quantum(void) { return g_quantum; }
void sched_set_quantum(int t) { if (t > 0) g_quantum = t; }

// Info sinkronisasi: selisih = seberapa jauh timer IRQ tertinggal dari jam RTC (ms)
void sched_rtc_info(int *aktif, uint32_t *detik, int32_t *selisih_ms) {
    *aktif = rtc_aktif;
    *detik = rtc_detik_total;
    *selisih_ms = (int32_t)g_ticks - (int32_t)pit_hitung;
}
// Jumlah context switch sejak boot
uint32_t sched_switches(void) { return n_switches; }
// Nyalakan atau matikan trace status
void sched_set_trace(int on) { trace = on; }
// Apakah trace sedang menyala
int sched_get_trace(void) { return trace; }
// Thread yang sedang berjalan
thread_t *thread_self(void) { return current; }
// Thread di slot ke-i
thread_t *thread_at(int i) { return (i >= 0 && i < MAX_THREADS) ? &table[i] : NULL; }

// Cari thread dari nomornya
thread_t *thread_by_tid(int tid) {
    for (int i = 0; i < MAX_THREADS; i++)
        if (table[i].state != TS_UNUSED && table[i].tid == tid) return &table[i];
    return NULL;
}

// Ubah status thread (dicetak jika trace aktif)
static void set_state(thread_t *t, tstate_t s) {
    tstate_t old = t->state;
    if (old == s) return;
    /* Ubah state lebih dahulu, baru catat event agar trace dan snapshot ps
       tidak pernah melihat status lama setelah transisi dinyatakan terjadi. */
    t->state = s;
    if (trace) {
        int skip = 0;

        /* 1. Selalu skip thread idle (tid 0) — berpindah READY<->RUNNING
              setiap tick (1000x/detik), tidak informatif */
        if (t->tid == 0) skip = 1;

        /* 2. Selalu skip thread internal antrean tugas dan notif_clr —
              tidur/bangun setiap 100ms sehingga membanjiri layar */
        if (!skip && (strncmp(t->name, "tgs", 3) == 0 ||
                      strncmp(t->name, "notif_clr", 9) == 0)) skip = 1;

        if (!skip) {
            /* 3. Transisi kelahiran (NEW->READY dan READY->RUNNING pertama):
                  tampilkan SEKALI saja per thread agar siklus hidup terlihat
                  lengkap di laporan (NEW, READY, RUNNING, WAITING, TERMINATED) */
            if (old == TS_NEW && s == TS_READY) {
                /* selalu tampilkan — thread baru lahir */
            } else if (old == TS_READY && s == TS_RUNNING && !t->traced_birth) {
                /* READY->RUNNING pertama kali: tandai sudah lahir */
                t->traced_birth = 1;
            } else if (old == TS_RUNNING && s == TS_READY) {
                /* preempt rutin setiap 5ms — skip */
                skip = 1;
            } else if (old == TS_READY && s == TS_RUNNING) {
                /* dispatch rutin (setelah preempt) — skip */
                skip = 1;
            }
            /* Selain itu (RUNNING->WAITING, WAITING->READY, TERMINATED, dll)
               selalu tampilkan — ini event bermakna */
        }

        if (!skip) {
            trace_events++;
            kprintf("  [trace #%u tick=%u] T%d %-10s: %-10s -> %s\n",
                    trace_events, g_ticks, t->tid, t->name, snames[old], snames[s]);
        }
    }
}

// Masukkan thread ke akhir antrian
static void rq_enqueue(thread_t *t) {
    t->qnext = NULL;
    if (rq_tail) rq_tail->qnext = t; else rq_head = t;
    rq_tail = t;
}
// Ambil thread paling depan dari antrian
static thread_t *rq_dequeue(void) {
    thread_t *t = rq_head;
    if (t) { rq_head = t->qnext; if (!rq_head) rq_tail = NULL; t->qnext = NULL; }
    return t;
}
// Keluarkan thread tertentu dari antrian
static void rq_remove(thread_t *t) {
    thread_t *prev = NULL;
    for (thread_t *p = rq_head; p; prev = p, p = p->qnext) {
        if (p == t) {
            if (prev) prev->qnext = p->qnext; else rq_head = p->qnext;
            if (rq_tail == p) rq_tail = prev;
            p->qnext = NULL;
            return;
        }
    }
}

// Pilih thread berikutnya lalu pindahkan CPU ke sana
static void switch_to_next(void) {
    thread_t *prev = current;
    thread_t *next = rq_dequeue();
    // Tidak ada yang siap: jalankan idle
    if (!next) next = idle;
    if (next == prev) {
        if (prev->state != TS_RUNNING) set_state(prev, TS_RUNNING);
        return;
    }
    set_state(next, TS_RUNNING);
    next->quantum_left = g_quantum;
    current = next;
    n_switches++;
    // Tukar stack. Baris sesudahnya baru jalan saat thread ini dijadwalkan lagi
    switch_context(&prev->esp, next->esp);

}

// Ubah thread sekarang jadi WAITING lalu pindah ke thread lain
void thread_block_current(wait_t kind, void *obj) {
    current->wait_kind = kind;
    current->wait_obj = obj;
    set_state(current, TS_WAITING);
    switch_to_next();
}

// Bangunkan thread: WAITING menjadi READY
void thread_wake(thread_t *t) {
    if (t->state != TS_WAITING) return;
    t->wait_kind = WAIT_NONE;
    t->wait_obj = NULL;
    set_state(t, TS_READY);
    rq_enqueue(t);
}

// Awal setiap thread baru: nyalakan interupsi, jalankan fungsinya, lalu keluar
static void thread_entry(void) {
    cpu_sti();
    current->entry(current->arg);
    thread_exit(0);
}

// Thread idle: diam sampai ada interupsi
static void idle_fn(void *arg) { (void)arg; for (;;) cpu_hlt(); }

// Siapkan stack awal supaya switch_context bisa masuk ke thread_entry
static void build_stack(thread_t *t) {
    uint32_t *sp = (uint32_t *)(t->stack + STACK_SIZE);
    *--sp = 0;
    *--sp = (uint32_t)(uintptr_t)thread_entry;
    *--sp = 0;
    *--sp = 0;
    *--sp = 0;
    *--sp = 0;
    t->esp = (uint32_t)(uintptr_t)sp;
}

// Cari slot kosong, atau pakai ulang slot thread yang sudah selesai
static thread_t *alloc_slot(void) {
    for (int i = 0; i < MAX_THREADS; i++)
        if (table[i].state == TS_UNUSED) return &table[i];
    for (int i = 0; i < MAX_THREADS; i++)
        if (table[i].state == TS_TERMINATED && &table[i] != current && &table[i] != idle) {
            if (table[i].stack) { kfree(table[i].stack); table[i].stack = NULL; }
            table[i].state = TS_UNUSED;
            return &table[i];
        }
    return NULL;
}

// Buat thread: siapkan slot dan stack, status NEW lalu READY
static thread_t *create_internal(const char *name, void (*fn)(void *), void *arg, int tid, int enqueue) {
    uint32_t f = irq_save();
    thread_t *t = alloc_slot();
    if (!t) { irq_restore(f); return NULL; }
    uint8_t *stack = kmalloc(STACK_SIZE);
    if (!stack) { irq_restore(f); return NULL; }
    memset(t, 0, sizeof(*t));
    t->tid = tid;
    strncpy(t->name, name, sizeof(t->name) - 1);
    t->stack = stack;
    t->entry = fn;
    t->arg = arg;
    set_state(t, TS_NEW);
    build_stack(t);
    if (enqueue) {
        set_state(t, TS_READY);
        rq_enqueue(t);
    } else {
        t->state = TS_READY;
    }
    irq_restore(f);
    return t;
}

// Buat thread biasa dan langsung masukkan ke antrian
thread_t *thread_create(const char *name, void (*fn)(void *), void *arg) {
    uint32_t f = irq_save();
    int tid = next_tid++;
    irq_restore(f);
    return create_internal(name, fn, arg, tid, 1);
}

// Siapkan thread idle (tid 0) dan thread shell (tid 1)
void sched_init(void) {
    memset(table, 0, sizeof(table));
    trace_events = 0;
    g_ticks = 0;
    pit_hitung = 0;
    sub_dasar = 0;
    rtc_detik_total = 0;
    rtc_terakhir = rtc_baca();
    rtc_aktif = rtc_terakhir >= 0;
    n_switches = 0;
    trace = 0;
    idle = create_internal("idle", idle_fn, NULL, 0, 0);

    thread_t *m = &table[1];
    if (m == idle) m = &table[2];
    memset(m, 0, sizeof(*m));
    m->tid = 1;
    strcpy(m->name, "shell");
    m->state = TS_RUNNING;
    m->quantum_left = g_quantum;
    current = m;
}

// Bangunkan thread yang menunggu thread ini selesai
static void wake_joiners(thread_t *t) {
    for (int i = 0; i < MAX_THREADS; i++)
        if (table[i].state == TS_WAITING && table[i].wait_kind == WAIT_JOIN && table[i].wait_obj == t)
            thread_wake(&table[i]);
}

// Thread selesai: jadi TERMINATED lalu pindah
void thread_exit(int code) {
    irq_save();
    /* Thread yang selesai normal juga tidak boleh meninggalkan mutex terkunci. */
    mutex_release_all(current);
    current->exit_code = code;
    set_state(current, TS_TERMINATED);
    wake_joiners(current);
    switch_to_next();
    panic("thread_exit: thread TERMINATED dijadwalkan kembali");
}

// Serahkan CPU secara sukarela
void thread_yield(void) {
    uint32_t f = irq_save();
    if (rq_head && current != idle) {
        set_state(current, TS_READY);
        rq_enqueue(current);
        switch_to_next();
    }
    irq_restore(f);
}

// Tidur sekian milidetik (status WAITING)
void thread_sleep(uint32_t ms) {
    if (ms == 0) { thread_yield(); return; }
    uint32_t f = irq_save();
    current->wake_tick = g_ticks + ms;
    thread_block_current(WAIT_SLEEP, NULL);
    irq_restore(f);
}

// Tunggu thread lain sampai selesai
int thread_join(thread_t *t) {
    uint32_t f = irq_save();
    int tid = t->tid;
    while (t->tid == tid && t->state != TS_TERMINATED && t->state != TS_UNUSED)
        thread_block_current(WAIT_JOIN, t);
    int code = (t->tid == tid) ? t->exit_code : 0;
    irq_restore(f);
    return code;
}

// Hentikan paksa thread lain dan lepas mutex miliknya
int thread_kill(int tid) {
    thread_t *t = thread_by_tid(tid);
    if (!t || t->state == TS_TERMINATED) return -1;
    if (t == current || t == idle || tid <= 1) return -2;
    uint32_t f = irq_save();
    if (t->state == TS_READY) rq_remove(t);
    else if (t->state == TS_WAITING) {
        if (t->wait_kind == WAIT_MUTEX) mutex_remove_waiter((mutex_t *)t->wait_obj, t);
    }
    t->wait_kind = WAIT_NONE;
    t->wait_obj = NULL;
    t->exit_code = -9;
    set_state(t, TS_TERMINATED);
    mutex_release_all(t);
    wake_joiners(t);
    irq_restore(f);
    return 0;
}

// Bebaskan stack thread yang sudah selesai
void thread_reap(void) {
    uint32_t f = irq_save();
    for (int i = 0; i < MAX_THREADS; i++) {
        thread_t *t = &table[i];
        if (t->state == TS_TERMINATED && t != current && t->stack) { kfree(t->stack); t->stack = NULL; }
    }
    irq_restore(f);
}

// Dipanggil tiap 1 ms oleh timer: bangunkan yang tidur, cek jatah waktu
void sched_tick(void) {
    pit_hitung++;
    // Cek RTC tiap 10 ms: setiap pergantian detik RTC, mulai hitung sub-detik dari nol
    if (rtc_aktif && (pit_hitung % 10) == 0) {
        int s = rtc_baca();
        if (s >= 0 && s != rtc_terakhir) {
            rtc_detik_total += (uint32_t)((s - rtc_terakhir + 60) % 60);
            rtc_terakhir = s;
            sub_dasar = pit_hitung;
        }
    }
    if (rtc_aktif) {
        // Jam = detik RTC * 1000 + sub-detik dari timer (dibatasi 999). Tidak pernah mundur.
        uint32_t sub = pit_hitung - sub_dasar;
        if (sub > 999) sub = 999;
        uint32_t jam = rtc_detik_total * 1000u + sub;
        if ((int32_t)(jam - g_ticks) > 0) g_ticks = jam;
    } else {
        g_ticks = pit_hitung;
    }
    for (int i = 0; i < MAX_THREADS; i++) {
        thread_t *t = &table[i];
        if (t->state == TS_WAITING && t->wait_kind == WAIT_SLEEP && (int32_t)(g_ticks - t->wake_tick) >= 0)
            thread_wake(t);
    }
    current->cpu_ticks++;
    // Idle langsung diganti begitu ada thread siap
    if (current == idle) {
        if (rq_head) { set_state(idle, TS_READY); switch_to_next(); }
        return;
    }
    if (current->quantum_left > 0) current->quantum_left--;
    // Jatah habis dan ada thread lain siap: ganti (preempt)
    if (current->quantum_left == 0) {
        if (rq_head) {
            set_state(current, TS_READY);
            rq_enqueue(current);
            switch_to_next();
        } else {
            current->quantum_left = g_quantum;
        }
    }
}
