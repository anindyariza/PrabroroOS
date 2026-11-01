#ifndef SYNC_H
#define SYNC_H
#include "thread.h"

typedef struct mutex {
    const char *name;
    int locked;
    thread_t *owner;
    thread_t *wq_head, *wq_tail;
} mutex_t;

typedef struct semaphore {
    const char *name;
    int count;
    thread_t *wq_head, *wq_tail;
} semaphore_t;

void mutex_init(mutex_t *m, const char *name);
void mutex_lock(mutex_t *m);
int  mutex_trylock(mutex_t *m);
void mutex_unlock(mutex_t *m);

void sem_init(semaphore_t *s, const char *name, int count);
void sem_wait(semaphore_t *s);
void sem_post(semaphore_t *s);

void mutex_remove_waiter(mutex_t *m, thread_t *t);
void sem_remove_waiter(semaphore_t *s, thread_t *t);
void mutex_release_all(thread_t *t);

int  deadlock_scan(int verbose);
#endif
