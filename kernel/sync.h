// sync.h - mutex dan deteksi deadlock
#ifndef SYNC_H
#define SYNC_H
#include "thread.h"

// Mutex: satu pemilik, thread lain antre
typedef struct mutex {
    const char *name;
    int locked;
    thread_t *owner;
    thread_t *wq_head, *wq_tail;
} mutex_t;

// Fungsi mutex
void mutex_init(mutex_t *m, const char *name);
void mutex_lock(mutex_t *m);
int  mutex_trylock(mutex_t *m);
void mutex_unlock(mutex_t *m);


// Dipakai saat thread dihentikan paksa
void mutex_remove_waiter(mutex_t *m, thread_t *t);
void mutex_release_all(thread_t *t);

// Cari siklus saling menunggu
int  deadlock_scan(int verbose);
#endif
