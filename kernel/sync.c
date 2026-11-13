// sync.c - mutex, semaphore, dan deteksi deadlock
#include "sync.h"
#include "arch.h"
#include "lib.h"

// Daftar semua mutex, dipakai untuk melepas mutex thread yang dihentikan
#define MAX_MUTEX 16
static mutex_t *registry[MAX_MUTEX];

// Antrian tunggu: tambah, ambil, dan hapus thread
static void wq_push(thread_t **head, thread_t **tail, thread_t *t) {
    t->wqnext = NULL;
    if (*tail) (*tail)->wqnext = t; else *head = t;
    *tail = t;
}
// Ambil thread terdepan dari antrian tunggu
static thread_t *wq_pop(thread_t **head, thread_t **tail) {
    thread_t *t = *head;
    if (t) { *head = t->wqnext; if (!*head) *tail = NULL; t->wqnext = NULL; }
    return t;
}
// Hapus thread tertentu dari antrian tunggu
static void wq_remove(thread_t **head, thread_t **tail, thread_t *t) {
    thread_t *prev = NULL;
    for (thread_t *p = *head; p; prev = p, p = p->wqnext) {
        if (p == t) {
            if (prev) prev->wqnext = p->wqnext; else *head = p->wqnext;
            if (*tail == p) *tail = prev;
            p->wqnext = NULL;
            return;
        }
    }
}

// Siapkan mutex dalam keadaan terbuka
void mutex_init(mutex_t *m, const char *name) {
    uint32_t f = irq_save();
    m->name = name;
    m->locked = 0;
    m->owner = NULL;
    m->wq_head = m->wq_tail = NULL;
    int found = 0;
    for (int i = 0; i < MAX_MUTEX; i++) if (registry[i] == m) found = 1;
    for (int i = 0; i < MAX_MUTEX && !found; i++)
        if (!registry[i]) { registry[i] = m; found = 1; }
    irq_restore(f);
}

// Telusuri siapa menunggu siapa; kembali ke awal berarti deadlock
static int find_cycle(thread_t *start, thread_t **path, int maxlen) {
    thread_t *x = start;
    int len = 0;
    for (int step = 0; step < MAX_THREADS; step++) {
        if (step > 0 && (x->state != TS_WAITING || x->wait_kind != WAIT_MUTEX)) return 0;
        if (x->wait_kind != WAIT_MUTEX) return 0;
        mutex_t *m = x->wait_obj;
        if (!m || !m->owner) return 0;
        if (len < maxlen) path[len++] = x;
        if (m->owner == start) return len;
        x = m->owner;
    }
    return 0;
}

// Cetak siklus deadlock
static void print_cycle(thread_t **path, int n) {
    kprintf("  [deadlock] SIKLUS TERDETEKSI:\n");
    for (int i = 0; i < n; i++) {
        mutex_t *m = path[i]->wait_obj;
        thread_t *next = path[(i + 1) % n];
        kprintf("    T%d(%s) --menunggu %s--> T%d(%s)\n", path[i]->tid, path[i]->name,
                m->name, next->tid, next->name);
    }
}

// Periksa semua thread untuk mencari deadlock
int deadlock_scan(int verbose) {
    int cycles = 0;
    thread_t *path[MAX_THREADS];
    uint32_t f = irq_save();
    for (int i = 0; i < MAX_THREADS; i++) {
        thread_t *t = thread_at(i);
        if (t->state != TS_WAITING || t->wait_kind != WAIT_MUTEX) continue;
        int n = find_cycle(t, path, MAX_THREADS);
        if (n == 0) continue;
        int smallest = 1;
        for (int k = 0; k < n; k++) if (path[k]->tid < t->tid) smallest = 0;
        if (smallest) { cycles++; if (verbose) print_cycle(path, n); }
    }
    irq_restore(f);
    return cycles;
}

// Ambil kunci; jika dipegang thread lain, antre dan tidur (WAITING)
void mutex_lock(mutex_t *m) {
    uint32_t f = irq_save();
    thread_t *cur = thread_self();
    // Ulangi sampai kunci benar-benar didapat
    while (m->locked) {
        wq_push(&m->wq_head, &m->wq_tail, cur);
        cur->wait_kind = WAIT_MUTEX;
        cur->wait_obj = m;
        thread_t *path[MAX_THREADS];
        int n = find_cycle(cur, path, MAX_THREADS);
        // Beri peringatan jika thread ini menutup siklus deadlock
        if (n) print_cycle(path, n);
        thread_block_current(WAIT_MUTEX, m);
    }
    m->locked = 1;
    m->owner = cur;
    irq_restore(f);
}

// Coba ambil kunci tanpa menunggu
int mutex_trylock(mutex_t *m) {
    uint32_t f = irq_save();
    int ok = !m->locked;
    if (ok) { m->locked = 1; m->owner = thread_self(); }
    irq_restore(f);
    return ok;
}

// Lepas kunci dan bangunkan satu thread yang menunggu
void mutex_unlock(mutex_t *m) {
    uint32_t f = irq_save();
    if (!m->locked || m->owner != thread_self()) {
        kprintf("  [mutex] peringatan: unlock %s oleh thread yang bukan pemilik\n", m->name);
        irq_restore(f);
        return;
    }
    m->locked = 0;
    m->owner = NULL;
    thread_t *w = wq_pop(&m->wq_head, &m->wq_tail);
    if (w) thread_wake(w);
    irq_restore(f);
}

// Keluarkan thread dari antrian mutex
void mutex_remove_waiter(mutex_t *m, thread_t *t) { wq_remove(&m->wq_head, &m->wq_tail, t); }

// Lepas semua mutex milik thread (saat thread dihentikan)
void mutex_release_all(thread_t *t) {
    for (int i = 0; i < MAX_MUTEX; i++) {
        mutex_t *m = registry[i];
        if (m && m->locked && m->owner == t) {
            m->locked = 0;
            m->owner = NULL;
            thread_t *w = wq_pop(&m->wq_head, &m->wq_tail);
            if (w) thread_wake(w);
        }
    }
}

// Semaphore: sem_wait mengurangi hitungan, sem_post menambah
void sem_init(semaphore_t *s, const char *name, int count) {
    s->name = name; s->count = count; s->wq_head = s->wq_tail = NULL;
}

// Minta izin: jika hitungan 0, tunggu (WAITING) sampai ada sem_post
void sem_wait(semaphore_t *s) {
    uint32_t f = irq_save();
    while (s->count <= 0) {
        wq_push(&s->wq_head, &s->wq_tail, thread_self());
        thread_block_current(WAIT_SEM, s);
    }
    s->count--;
    irq_restore(f);
}

// Beri izin: tambah hitungan dan bangunkan satu thread yang menunggu
void sem_post(semaphore_t *s) {
    uint32_t f = irq_save();
    s->count++;
    thread_t *w = wq_pop(&s->wq_head, &s->wq_tail);
    if (w) thread_wake(w);
    irq_restore(f);
}

// Keluarkan thread dari antrian semaphore
void sem_remove_waiter(semaphore_t *s, thread_t *t) { wq_remove(&s->wq_head, &s->wq_tail, t); }
