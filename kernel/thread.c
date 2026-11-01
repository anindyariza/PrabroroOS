#include "thread.h"
#include "sync.h"
#include "heap.h"
#include "lib.h"
#include "arch.h"
#include "console.h"

static thread_t table[MAX_THREADS];
static thread_t *current, *idle;
static thread_t *rq_head, *rq_tail;
static int next_tid = 2;
static int trace;
static volatile uint32_t g_ticks;
static uint32_t n_switches;

static const char *snames[] = { "UNUSED", "NEW", "READY", "RUNNING", "WAITING", "TERMINATED" };
const char *tstate_name(tstate_t s) { return snames[s]; }

uint32_t get_ticks(void) { return g_ticks; }
uint32_t sched_switches(void) { return n_switches; }
void sched_set_trace(int on) { trace = on; }
int sched_get_trace(void) { return trace; }
thread_t *thread_self(void) { return current; }
thread_t *thread_at(int i) { return (i >= 0 && i < MAX_THREADS) ? &table[i] : NULL; }

thread_t *thread_by_tid(int tid) {
    for (int i = 0; i < MAX_THREADS; i++)
        if (table[i].state != TS_UNUSED && table[i].tid == tid) return &table[i];
    return NULL;
}

static void set_state(thread_t *t, tstate_t s) {
    if (trace) kprintf("  [sched] T%d %-9s: %s -> %s\n", t->tid, t->name, snames[t->state], snames[s]);
    t->state = s;
}

static void rq_enqueue(thread_t *t) {
    t->qnext = NULL;
    if (rq_tail) rq_tail->qnext = t; else rq_head = t;
    rq_tail = t;
}
static thread_t *rq_dequeue(void) {
    thread_t *t = rq_head;
    if (t) { rq_head = t->qnext; if (!rq_head) rq_tail = NULL; t->qnext = NULL; }
    return t;
}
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

static void switch_to_next(void) {
    thread_t *prev = current;
    thread_t *next = rq_dequeue();
    if (!next) next = idle;
    if (next == prev) {
        if (prev->state != TS_RUNNING) set_state(prev, TS_RUNNING);
        return;
    }
    set_state(next, TS_RUNNING);
    next->quantum_left = QUANTUM_TICKS;
    current = next;
    n_switches++;
    switch_context(&prev->esp, next->esp);

}

void thread_block_current(wait_t kind, void *obj) {
    current->wait_kind = kind;
    current->wait_obj = obj;
    set_state(current, TS_WAITING);
    switch_to_next();
}

void thread_wake(thread_t *t) {
    if (t->state != TS_WAITING) return;
    t->wait_kind = WAIT_NONE;
    t->wait_obj = NULL;
    set_state(t, TS_READY);
    rq_enqueue(t);
}

static void thread_entry(void) {
    cpu_sti();
    current->entry(current->arg);
    thread_exit(0);
}

static void idle_fn(void *arg) { (void)arg; for (;;) cpu_hlt(); }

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

thread_t *thread_create(const char *name, void (*fn)(void *), void *arg) {
    uint32_t f = irq_save();
    int tid = next_tid++;
    irq_restore(f);
    return create_internal(name, fn, arg, tid, 1);
}

void sched_init(void) {
    memset(table, 0, sizeof(table));
    idle = create_internal("idle", idle_fn, NULL, 0, 0);

    thread_t *m = &table[1];
    if (m == idle) m = &table[2];
    memset(m, 0, sizeof(*m));
    m->tid = 1;
    strcpy(m->name, "shell");
    m->state = TS_RUNNING;
    m->quantum_left = QUANTUM_TICKS;
    current = m;
}

static void wake_joiners(thread_t *t) {
    for (int i = 0; i < MAX_THREADS; i++)
        if (table[i].state == TS_WAITING && table[i].wait_kind == WAIT_JOIN && table[i].wait_obj == t)
            thread_wake(&table[i]);
}

void thread_exit(int code) {
    irq_save();
    current->exit_code = code;
    set_state(current, TS_TERMINATED);
    wake_joiners(current);
    switch_to_next();
    panic("thread_exit: thread TERMINATED dijadwalkan kembali");
}

void thread_yield(void) {
    uint32_t f = irq_save();
    if (rq_head && current != idle) {
        set_state(current, TS_READY);
        rq_enqueue(current);
        switch_to_next();
    }
    irq_restore(f);
}

void thread_sleep(uint32_t ms) {
    if (ms == 0) { thread_yield(); return; }
    uint32_t f = irq_save();
    current->wake_tick = g_ticks + ms;
    thread_block_current(WAIT_SLEEP, NULL);
    irq_restore(f);
}

int thread_join(thread_t *t) {
    uint32_t f = irq_save();
    int tid = t->tid;
    while (t->tid == tid && t->state != TS_TERMINATED && t->state != TS_UNUSED)
        thread_block_current(WAIT_JOIN, t);
    int code = (t->tid == tid) ? t->exit_code : 0;
    irq_restore(f);
    return code;
}

int thread_kill(int tid) {
    thread_t *t = thread_by_tid(tid);
    if (!t || t->state == TS_TERMINATED) return -1;
    if (t == current || t == idle || tid <= 1) return -2;
    uint32_t f = irq_save();
    if (t->state == TS_READY) rq_remove(t);
    else if (t->state == TS_WAITING) {
        if (t->wait_kind == WAIT_MUTEX) mutex_remove_waiter((mutex_t *)t->wait_obj, t);
        else if (t->wait_kind == WAIT_SEM) sem_remove_waiter((semaphore_t *)t->wait_obj, t);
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

void thread_reap(void) {
    uint32_t f = irq_save();
    for (int i = 0; i < MAX_THREADS; i++) {
        thread_t *t = &table[i];
        if (t->state == TS_TERMINATED && t != current && t->stack) { kfree(t->stack); t->stack = NULL; }
    }
    irq_restore(f);
}

void sched_tick(void) {
    g_ticks++;
    for (int i = 0; i < MAX_THREADS; i++) {
        thread_t *t = &table[i];
        if (t->state == TS_WAITING && t->wait_kind == WAIT_SLEEP && (int32_t)(g_ticks - t->wake_tick) >= 0)
            thread_wake(t);
    }
    current->cpu_ticks++;
    if (current == idle) {
        if (rq_head) { set_state(idle, TS_READY); switch_to_next(); }
        return;
    }
    if (current->quantum_left > 0) current->quantum_left--;
    if (current->quantum_left == 0) {
        if (rq_head) {
            set_state(current, TS_READY);
            rq_enqueue(current);
            switch_to_next();
        } else {
            current->quantum_left = QUANTUM_TICKS;
        }
    }
}
