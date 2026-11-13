// demos.c - skenario demo dan uji otomatis untuk tiap komponen
#include "demos.h"
#include "thread.h"
#include "sync.h"
#include "heap.h"
#include "vfs.h"
#include "auth.h"
#include "lib.h"
#include "console.h"
#include "arch.h"

// Tabel thread (perintah ps). Ini adalah snapshot saat ini, bukan riwayat trace.
void ps_print(int include_unused) {
    uint32_t flags = irq_save();
    kprintf("Snapshot thread @ tick %u | trace %s\n", get_ticks(),
            sched_get_trace() ? "ON" : "OFF");
    kprintf("SLOT TID  NAMA         STATUS      AKTIF CPU(ms)  MENUNGGU / SUMBER DAYA\n");
    for (int i = 0; i < MAX_THREADS; i++) {
        thread_t *t = thread_at(i);
        if (t->state == TS_UNUSED && !include_unused) continue;
        const char *active = t->state == TS_UNUSED ? "OFF" :
                             t->state == TS_TERMINATED ? "OFF" : "ON";
        if (t->state == TS_UNUSED) {
            kprintf("%-4d %-4s %-12s %-11s %-5s %-8s %s\n",
                    i, "-", "-", tstate_name(t->state), active, "-", "slot kosong");
            continue;
        }
        kprintf("%-4d %-4d %-12s %-11s %-5s %-8u ",
                i, t->tid, t->name, tstate_name(t->state), active, t->cpu_ticks);
        if (t->state == TS_WAITING) {
            switch (t->wait_kind) {
            case WAIT_SLEEP:
                kprintf("sleep sampai tick %u", t->wake_tick);
                break;
            case WAIT_JOIN: {
                thread_t *target = (thread_t *)t->wait_obj;
                kprintf("join T%d", target ? target->tid : -1);
                break;
            }
            case WAIT_MUTEX: {
                mutex_t *m = (mutex_t *)t->wait_obj;
                if (m) kprintf("mutex '%s' (owner T%d)", m->name,
                               m->owner ? m->owner->tid : -1);
                else kprintf("mutex (objek tidak valid)");
                break;
            }
            case WAIT_SEM: {
                semaphore_t *sem = (semaphore_t *)t->wait_obj;
                if (sem) kprintf("semaphore '%s' (count=%d)", sem->name, sem->count);
                else kprintf("semaphore (objek tidak valid)");
                break;
            }
            default:
                kprintf("menunggu (alasan tidak diketahui)");
                break;
            }
        } else if (t->state == TS_TERMINATED) {
            kprintf("exit=%d, stack %s", t->exit_code,
                    t->stack ? "belum bebas" : "bebas");
        } else if (t->state == TS_READY) {
            kprintf("siap di antrean scheduler");
        } else if (t->state == TS_RUNNING) {
            kprintf("sedang memakai CPU");
        } else {
            kprintf("belum dijadwalkan");
        }
        kprintf("\n");
    }
    irq_restore(flags);
}

// Statistik heap (perintah mem)
void mem_print(void) {
    heap_stats_t s;
    heap_get_stats(&s);
    kprintf("Heap kernel      : %u KB total\n", (uint32_t)(s.total / 1024));
    kprintf("  Terpakai       : %u byte (%u%%) dalam %u blok\n", (uint32_t)s.used,
            (uint32_t)(s.total ? (s.used * 100) / s.total : 0), s.blocks - s.free_blocks);
    kprintf("  Tersedia       : %u byte dalam %u blok bebas\n", (uint32_t)s.free_bytes, s.free_blocks);
    kprintf("  Blok bebas maks: %u byte\n", (uint32_t)s.largest_free);
    kprintf("  Overhead header: %u byte\n", (uint32_t)s.overhead);
    kprintf("  Statistik      : alokasi=%u, free=%u, gagal(OOM)=%u, integritas=%s\n",
            s.allocs, s.frees, s.failed, heap_check() == 0 ? "OK" : "RUSAK");
}

// Worker thread untuk uji lifecycle scheduler.
static volatile int worker_a_finished;
static volatile uint32_t worker_b_primes;
static void worker_a(void *arg) {
    (void)arg;
    for (int i = 1; i <= 3; i++) {
        kprintf("  [A] iterasi %d, tidur 80 ms (WAITING)\n", i);
        thread_sleep(80);
    }
    worker_a_finished++;
}
static void worker_b(void *arg) {
    (void)arg;
    uint32_t count = 0;
    for (uint32_t n = 2; n < 30000; n++) {
        int p = 1;
        for (uint32_t d = 2; d * d <= n; d++) if (n % d == 0) { p = 0; break; }
        count += (uint32_t)p;
    }
    worker_b_primes = count;
    kprintf("  [B] komputasi selesai: ada %u bilangan prima < 30000\n", count);
}

// Uji lifecycle: buat, jalankan, sleep, join, dan pastikan TERMINATED.
int demo_threads(void) {
    kprintf("== Uji thread & scheduler (trace aktif) ==\n");
    int old = sched_get_trace();
    worker_a_finished = 0;
    worker_b_primes = 0;
    sched_set_trace(1);
    thread_t *a = thread_create("worker-A", worker_a, NULL);
    thread_t *b = thread_create("worker-B", worker_b, NULL);
    if (!a || !b) {
        if (a) thread_join(a);
        if (b) thread_join(b);
        sched_set_trace(old);
        thread_reap();
        kprintf("Gagal membuat thread\n");
        return 0;
    }
    thread_join(a);
    thread_join(b);
    int ok = a->state == TS_TERMINATED && b->state == TS_TERMINATED &&
             worker_a_finished == 1 && worker_b_primes == 3245;
    sched_set_trace(old);
    thread_reap();
    kprintf("== Hasil uji thread: %s ==\n", ok ? "PASS" : "FAIL");
    ps_print(0);
    return ok;
}

// Area ini sengaja dialokasikan dari heap: yang disinkronkan adalah data nyata
// di memori bersama, bukan hanya variabel global atau pesan demo.
static volatile int *shared_counter;
static mutex_t race_mutex;
static semaphore_t race_sem;
static int race_mode, race_iters;

static void race_worker(void *arg) {
    (void)arg;
    for (int i = 0; i < race_iters; i++) {
        if (race_mode == 1) mutex_lock(&race_mutex);
        else if (race_mode == 2) sem_wait(&race_sem);

        int tmp = *shared_counter;
        /* Yield di tengah read-modify-write membuat race tanpa lock dapat
           direproduksi; pada mode terkunci, yield dilakukan setelah unlock. */
        if (race_mode == 0) thread_yield();
        for (volatile int d = 0; d < 6; d++) { }
        *shared_counter = tmp + 1;

        if (race_mode == 1) mutex_unlock(&race_mutex);
        else if (race_mode == 2) sem_post(&race_sem);
        if (race_mode != 0) thread_yield();
    }
}

// Jalankan dua thread pada satu integer shared-memory yang berasal dari heap.
// mode 0 harus menunjukkan lost update; mode 1/2 harus menghasilkan nilai tepat.
int demo_race(int mode, int iters) {
    static const char *mname[] = { "TANPA sinkronisasi", "DENGAN mutex", "DENGAN semaphore (biner)" };
    if (mode < 0 || mode > 2) return 0;
    if (iters < 1) iters = 1;
    if (iters > 50000) iters = 50000;

    heap_stats_t before, during;
    heap_get_stats(&before);
    shared_counter = (volatile int *)kmalloc(sizeof(int));
    if (!shared_counter) {
        kprintf("Gagal mengalokasikan shared memory untuk race test\n");
        return 0;
    }
    *shared_counter = 0;
    race_mode = mode;
    race_iters = iters;
    mutex_init(&race_mutex, "counter_lock");
    sem_init(&race_sem, "counter_sem", 1);

    kprintf("== Race test: %s ==\n", mname[mode]);
    kprintf("Shared memory: %p (%u byte dari heap), 2 thread x %d kenaikan\n",
            (void *)shared_counter, (uint32_t)sizeof(int), iters);
    heap_get_stats(&during);
    kprintf("Heap terpakai: %u -> %u byte\n", (uint32_t)before.used, (uint32_t)during.used);

    uint32_t sw0 = sched_switches(), t0 = get_ticks();
    thread_t *a = thread_create("racer-1", race_worker, NULL);
    thread_t *b = thread_create("racer-2", race_worker, NULL);
    if (!a || !b) {
        if (a) thread_join(a);
        if (b) thread_join(b);
        thread_reap();
        kfree((void *)shared_counter);
        shared_counter = NULL;
        kprintf("Gagal membuat thread race test\n");
        return 0;
    }
    thread_join(a);
    thread_join(b);
    int expected = 2 * iters;
    int actual = *shared_counter;
    int passed = mode == 0 ? actual < expected : actual == expected;
    kprintf("  Waktu       : %u ms, context switch: %u\n", get_ticks() - t0, sched_switches() - sw0);
    kprintf("  Diharapkan  : %d\n  Hasil aktual: %d\n", expected, actual);
    if (mode == 0) {
        kprintf("  => %s (%d update hilang)\n", passed ? "RACE TERBUKTI" : "RACE TIDAK TERAMATI",
                expected - actual);
    } else {
        kprintf("  => %s (sinkronisasi %s)\n", passed ? "PASS" : "FAIL", mname[mode]);
    }

    thread_reap();
    kfree((void *)shared_counter);
    shared_counter = NULL;
    heap_get_stats(&during);
    kprintf("Heap sesudah free shared memory: %u byte (awal %u byte)\n",
            (uint32_t)during.used, (uint32_t)before.used);
    return passed && heap_check() == 0;
}

static mutex_t exit_test_mutex;
static volatile int exit_test_recovered;
static void exit_test_owner(void *arg) {
    (void)arg;
    mutex_lock(&exit_test_mutex);
    kprintf("  [exit-test] owner memegang mutex lalu keluar tanpa unlock\n");
    thread_yield(); /* Pastikan waiter sempat masuk WAITING pada mutex ini. */
}
static void exit_test_waiter(void *arg) {
    (void)arg;
    mutex_lock(&exit_test_mutex);
    exit_test_recovered = 1;
    mutex_unlock(&exit_test_mutex);
}
static int demo_exit_mutex_test(void) {
    mutex_init(&exit_test_mutex, "exit_cleanup");
    exit_test_recovered = 0;
    thread_t *owner = thread_create("exit-owner", exit_test_owner, NULL);
    thread_t *waiter = thread_create("exit-waiter", exit_test_waiter, NULL);
    if (!owner || !waiter) {
        if (owner) thread_join(owner);
        if (waiter) thread_join(waiter);
        thread_reap();
        return 0;
    }
    thread_join(owner);
    thread_join(waiter);
    int ok = exit_test_recovered && owner->state == TS_TERMINATED &&
             waiter->state == TS_TERMINATED && !exit_test_mutex.locked;
    thread_reap();
    kprintf("  [exit-test] mutex otomatis dilepas saat thread exit: %s\n", ok ? "PASS" : "FAIL");
    return ok;
}

int demo_sync_test(void) {
    kprintf("== Uji sinkronisasi otomatis: race, mutex, semaphore, cleanup exit ==\n");
    int no_lock = demo_race(0, 1000);
    int mutex_ok = demo_race(1, 5000);
    int sem_ok = demo_race(2, 5000);
    int exit_ok = demo_exit_mutex_test();
    int ok = no_lock && mutex_ok && sem_ok && exit_ok;
    kprintf("HASIL SYNCTEST: %s\n", ok ? "PASS" : "FAIL");
    return ok;
}

// Dua mutex melindungi dua objek shared-memory yang benar-benar dialokasikan.
static mutex_t dl_m1, dl_m2;
typedef struct {
    volatile uint32_t writes;
    char last_writer[8];
    uint8_t payload[32];
} dl_mem_cell_t;
static dl_mem_cell_t *dl_cell[2];

static int dl_memory_begin(void) {
    dl_cell[0] = (dl_mem_cell_t *)kmalloc(sizeof(dl_mem_cell_t));
    dl_cell[1] = (dl_mem_cell_t *)kmalloc(sizeof(dl_mem_cell_t));
    if (!dl_cell[0] || !dl_cell[1]) {
        if (dl_cell[0]) kfree(dl_cell[0]);
        if (dl_cell[1]) kfree(dl_cell[1]);
        dl_cell[0] = dl_cell[1] = NULL;
        kprintf("Gagal mengalokasikan dua objek shared-memory deadlock\n");
        return 0;
    }
    memset(dl_cell[0], 0, sizeof(*dl_cell[0]));
    memset(dl_cell[1], 0, sizeof(*dl_cell[1]));
    kprintf("[MEM] M1 melindungi objek %p, M2 melindungi objek %p\n",
            (void *)dl_cell[0], (void *)dl_cell[1]);
    mem_print();
    return 1;
}
static void dl_memory_touch(mutex_t *m, const char *writer) {
    int i = (m == &dl_m1) ? 0 : 1;
    dl_cell[i]->writes++;
    strncpy(dl_cell[i]->last_writer, writer, sizeof(dl_cell[i]->last_writer) - 1);
    memset(dl_cell[i]->payload, (uint8_t)writer[0], sizeof(dl_cell[i]->payload));
}
static void dl_memory_report(const char *label) {
    kprintf("[MEM] %s\n      M1 writes=%u last=%s | M2 writes=%u last=%s\n",
            label, dl_cell[0]->writes, dl_cell[0]->last_writer,
            dl_cell[1]->writes, dl_cell[1]->last_writer);
    mem_print();
}
static void dl_memory_end(void) {
    if (dl_cell[0]) kfree(dl_cell[0]);
    if (dl_cell[1]) kfree(dl_cell[1]);
    dl_cell[0] = dl_cell[1] = NULL;
    mem_print();
}

// Thread A: M1 lalu M2. Thread B: M2 lalu M1, kecuali lock-ordering aktif.
static void dl_worker(void *arg) {
    int which = (int)(uintptr_t)arg;
    int ordered = which >= 10;
    which %= 10;
    const char *nm = which == 1 ? "A" : "B";
    mutex_t *first, *second;
    if (which == 1 || ordered) { first = &dl_m1; second = &dl_m2; }
    else { first = &dl_m2; second = &dl_m1; }
    mutex_lock(first);
    dl_memory_touch(first, nm);
    kprintf("  [%s] memegang %s dan mengubah objek shared-memory (%p)\n", nm,
            first->name, (void *)((first == &dl_m1) ? dl_cell[0] : dl_cell[1]));
    thread_sleep(100);
    kprintf("  [%s] ingin mengambil %s ...\n", nm, second->name);
    mutex_lock(second);
    dl_memory_touch(second, nm);
    kprintf("  [%s] memegang %s dan %s -> critical section selesai\n", nm, first->name, second->name);
    mutex_unlock(second);
    mutex_unlock(first);
    kprintf("  [%s] selesai\n", nm);
}

// Jalankan deadlock sungguhan pada dua objek heap; setelah recovery, heap dibersihkan.
int demo_deadlock(int fix) {
    if (!dl_memory_begin()) return 0;
    mutex_init(&dl_m1, "M1");
    mutex_init(&dl_m2, "M2");
    int ok = 1;
    if (!fix) {
        kprintf("== Demo DEADLOCK: A kunci M1->M2, B kunci M2->M1 ==\n");
        thread_t *a = thread_create("dl-A", dl_worker, (void *)(uintptr_t)1);
        thread_t *b = thread_create("dl-B", dl_worker, (void *)(uintptr_t)2);
        if (!a || !b) {
            if (a) thread_join(a);
            if (b) thread_join(b);
            thread_reap();
            dl_memory_end();
            return 0;
        }
        thread_sleep(400);
        int cycles = deadlock_scan(0);
        /* Beri scheduler beberapa tick tambahan jika worker belum sama-sama
           sampai di mutex kedua. Ini menghindari hasil bergantung timing QEMU. */
        for (int retry = 0; !cycles && retry < 10; retry++) {
            thread_sleep(20);
            cycles = deadlock_scan(0);
        }
        kprintf("-- Status ketika diperiksa --\n");
        ps_print(0);
        cycles = deadlock_scan(1);
        if (cycles) {
            dl_memory_report("ketika deadlock: dua thread tertahan, isi memori tetap terjaga");
            kprintf("-- Terdapat %d siklus circular-wait -> DEADLOCK terdeteksi --\n", cycles);
            kprintf("-- Recovery: hentikan korban dl-A (T%d), lepaskan mutex miliknya --\n", a->tid);
            if (thread_kill(a->tid) != 0) ok = 0;
            thread_join(b);
            thread_join(a);
            if (b->state != TS_TERMINATED || a->state != TS_TERMINATED) ok = 0;
            kprintf("-- dl-B %s setelah mutex korban dilepas --\n",
                    b->state == TS_TERMINATED ? "berhasil menyelesaikan tugas" : "gagal melanjutkan");
        } else {
            kprintf("-- FAIL: deadlock tidak terbentuk setelah waktu tunggu --\n");
            thread_kill(a->tid);
            thread_kill(b->tid);
            ok = 0;
        }
    } else {
        kprintf("== Demo PENCEGAHAN: keduanya mengunci M1 lalu M2 (lock ordering) ==\n");
        thread_t *a = thread_create("ok-A", dl_worker, (void *)(uintptr_t)11);
        thread_t *b = thread_create("ok-B", dl_worker, (void *)(uintptr_t)12);
        if (!a || !b) {
            if (a) thread_join(a);
            if (b) thread_join(b);
            thread_reap();
            dl_memory_end();
            return 0;
        }
        thread_join(a);
        thread_join(b);
        int cycles = deadlock_scan(0);
        dl_memory_report("setelah lock ordering: kedua thread selesai");
        if (cycles || a->state != TS_TERMINATED || b->state != TS_TERMINATED ||
            dl_cell[0]->writes != 2 || dl_cell[1]->writes != 2) ok = 0;
        kprintf("-- Kedua thread selesai: %s --\n", ok ? "tidak ada deadlock" : "uji pencegahan gagal");
    }
    thread_reap();
    dl_memory_end();
    kprintf("HASIL DEADLOCK %s: %s\n", fix ? "FIX" : "RECOVERY", ok ? "PASS" : "FAIL");
    return ok && heap_check() == 0;
}

int demo_selftest(void) {
    int thread_ok, sync_ok, deadlock_ok, order_ok, memory_ok;
    kprintf("==================================================\n");
    kprintf(" PRABRORO OS - INTEGRATED KERNEL SELF TEST\n");
    kprintf("==================================================\n");
    thread_ok = demo_threads();
    sync_ok = demo_sync_test();
    deadlock_ok = demo_deadlock(0);
    order_ok = demo_deadlock(1);
    memory_ok = demo_memtest();
    int ok = thread_ok && sync_ok && deadlock_ok && order_ok && memory_ok;
    kprintf("\nSELFTEST: %s\n", ok ? "SEMUA KOMPONEN LULUS" : "ADA KOMPONEN GAGAL");
    kprintf("thread=%s sync=%s deadlock=%s lock-order=%s heap=%s\n",
            thread_ok ? "PASS" : "FAIL", sync_ok ? "PASS" : "FAIL",
            deadlock_ok ? "PASS" : "FAIL", order_ok ? "PASS" : "FAIL",
            memory_ok ? "PASS" : "FAIL");
    return ok;
}

// Uji alokator
#define MT_MAX 64
// Habiskan memori sampai OOM, bebaskan, lalu cek kembali normal
int demo_memtest(void) {
    static void *ptr[MT_MAX];
    int n = 0, ok = 1;
    const size_t chunk = 64 * 1024;
    heap_stats_t a, b;
    kprintf("== Uji alokator: alokasi sampai Out of Memory, lalu bebaskan ==\n");
    kprintf("[1] Kondisi awal:\n"); mem_print();
    heap_get_stats(&a);

    kprintf("[2] kmalloc(%u KB) berulang...\n", (uint32_t)(chunk / 1024));
    while (n < MT_MAX) {
        uint8_t *q = kmalloc(chunk);
        if (!q) break;
        memset(q, 0xA5, chunk);
        ptr[n++] = q;
    }
    kprintf("    %d blok berhasil; kmalloc berikutnya mengembalikan NULL (Out of Memory)\n", n);
    void *big = kmalloc(0x7FFFFFF0u);
    kprintf("    kmalloc(~2 GB) = %s -> ditangani aman, kernel tetap hidup\n", big ? "BERHASIL?!" : "NULL");
    if (big) { kfree(big); ok = 0; }
    mem_print();

    kprintf("[3] Verifikasi isi memori lalu free blok indeks ganjil (fragmentasi)...\n");
    for (int i = 0; i < n; i++) if (((uint8_t *)ptr[i])[0] != 0xA5 || ((uint8_t *)ptr[i])[chunk - 1] != 0xA5) ok = 0;
    for (int i = 1; i < n; i += 2) if (kfree(ptr[i]) != KFREE_OK) ok = 0;
    mem_print();

    kprintf("[4] Free sisanya (blok bebas bertetangga harus bergabung / coalesce)...\n");
    for (int i = 0; i < n; i += 2) if (kfree(ptr[i]) != KFREE_OK) ok = 0;
    mem_print();
    heap_get_stats(&b);

    kprintf("[5] Uji double free: ");
    void *x = kmalloc(100);
    kfree(x);
    int r = kfree(x);
    kprintf("kfree kedua -> %s\n", r == KFREE_DOUBLE ? "terdeteksi & ditolak" : "TIDAK terdeteksi");
    if (r != KFREE_DOUBLE) ok = 0;
    int invalid = kfree((void *)0x1234);
    kprintf("[6] kfree(pointer sembarang) -> %s\n", invalid == KFREE_INVALID ? "ditolak" : "DITERIMA?!");
    if (invalid != KFREE_INVALID) ok = 0;

    if (b.used != a.used || b.blocks != a.blocks || heap_check() != 0) ok = 0;
    kprintf("HASIL: %s (memori kembali ke kondisi awal: used %u -> %u byte)\n",
            ok ? "PASS" : "FAIL", (uint32_t)a.used, (uint32_t)b.used);
    return ok;
}

// Cetak PASS atau FAIL
static int ck(const char *what, int ok) { kprintf("  [%s] %s\n", ok ? "PASS" : "FAIL", what); return ok; }

// Uji buat, baca, ubah, dan hapus berkas
void demo_fstest(void) {
    static char buf[256];
    int uid = auth_uid(), all = 1, r;
    const char *f = "demo.txt";
    kprintf("== Uji VFS/RAMFS: Create, Read, Update, Delete (sebagai %s) ==\n", auth_name(uid));
    vfs_delete(f, uid);

    r = vfs_create(f, uid);                 all &= ck("CREATE demo.txt", r == VFS_OK);
    const char *t1 = "Halo dari PrabroroOS!";
    r = vfs_write(f, t1, (uint32_t)strlen(t1), 0, uid);
    all &= ck("WRITE isi awal", r == (int)strlen(t1));
    memset(buf, 0, sizeof(buf));
    r = vfs_read(f, buf, sizeof(buf) - 1, uid);
    kprintf("      READ  -> \"%s\"\n", buf);
    all &= ck("READ sama dengan yang ditulis", r > 0 && strcmp(buf, t1) == 0);

    const char *t2 = "Isi baru setelah UPDATE.";
    r = vfs_write(f, t2, (uint32_t)strlen(t2), 0, uid);
    memset(buf, 0, sizeof(buf));
    vfs_read(f, buf, sizeof(buf) - 1, uid);
    kprintf("      READ  -> \"%s\"\n", buf);
    all &= ck("UPDATE (overwrite) berhasil", r > 0 && strcmp(buf, t2) == 0);

    const char *t3 = " +tambahan";
    vfs_write(f, t3, (uint32_t)strlen(t3), 1, uid);
    memset(buf, 0, sizeof(buf));
    vfs_read(f, buf, sizeof(buf) - 1, uid);
    kprintf("      READ  -> \"%s\"\n", buf);
    all &= ck("UPDATE (append) berhasil", strcmp(buf, "Isi baru setelah UPDATE. +tambahan") == 0);

    r = vfs_delete(f, uid);                 all &= ck("DELETE demo.txt", r == VFS_OK);
    r = vfs_read(f, buf, sizeof(buf) - 1, uid);
    all &= ck("READ setelah delete -> berkas tidak ada", r == VFS_ENOENT);
    kprintf("HASIL: %s\n", all ? "PASS" : "FAIL");
}

// Uji hak akses
static int acl_all = 1;
// Cek hasilnya sesuai harapan (diizinkan atau ditolak)
static void expect(const char *what, int rc, int should_succeed) {
    int ok = should_succeed ? (rc >= 0) : (rc == VFS_EACCES);
    kprintf("  [%s] %-44s -> %s\n", ok ? "PASS" : "FAIL", what,
            rc >= 0 ? "DIIZINKAN" : rc == VFS_EACCES ? "ditolak (EACCES)" : vfs_strerror(rc));
    if (!ok) acl_all = 0;
}

// Coba akses sebagai root lalu sebagai pengguna biasa
void demo_acltest(void) {
    static char buf[64];
    int saved = auth_uid();
    acl_all = 1;
    kprintf("== Uji proteksi & hak akses (root vs pengguna biasa) ==\n");
    auth_set_uid(AUTH_ROOT_UID);
    vfs_delete("acl_secret.txt", 0); vfs_delete("acl_public.txt", 0); vfs_delete("prabowo_note.txt", 0);
    vfs_create("acl_secret.txt", 0); vfs_write("acl_secret.txt", "rahasia", 7, 0, 0); vfs_chmod("acl_secret.txt", 60, 0);
    vfs_create("acl_public.txt", 0); vfs_write("acl_public.txt", "publik", 6, 0, 0); vfs_chmod("acl_public.txt", 64, 0);
    kprintf("Setup oleh root: acl_secret.txt (rw-------), acl_public.txt (rw-r-----)\n");

    int g = -1;
    for (int i = 0; i < auth_user_count() && g < 0; i++) { int u; auth_user_at(i, &u); if (u != AUTH_ROOT_UID) g = u; }
    if (g < 0) { kprintf("Tidak ada pengguna biasa untuk diuji. Buat dengan: adduser <nama>\n"); auth_set_uid(saved); return; }
    auth_set_uid(g);
    kprintf("Beralih ke pengguna '%s' (uid %d):\n", auth_name(g), g);
    expect("baca  acl_public.txt   (others: r--)", vfs_read("acl_public.txt", buf, 63, g), 1);
    expect("tulis acl_public.txt   (others: r--)", vfs_write("acl_public.txt", "x", 1, 1, g), 0);
    expect("baca  acl_secret.txt   (others: ---)", vfs_read("acl_secret.txt", buf, 63, g), 0);
    expect("tulis acl_secret.txt   (others: ---)", vfs_write("acl_secret.txt", "x", 1, 1, g), 0);
    expect("hapus acl_secret.txt   (bukan pemilik)", vfs_delete("acl_secret.txt", g), 0);
    expect("chmod acl_secret.txt   (bukan pemilik)", vfs_chmod("acl_secret.txt", 66, g), 0);
    expect("chown acl_public.txt   (hanya root)", vfs_chown("acl_public.txt", g, g), 0);
    expect("buat  prabowo_note.txt   (berkas sendiri)", vfs_create("prabowo_note.txt", g), 1);
    expect("tulis prabowo_note.txt   (pemilik: rw-)", vfs_write("prabowo_note.txt", "catatan", 7, 0, g), 1);
    expect("hapus prabowo_note.txt   (pemilik)", vfs_delete("prabowo_note.txt", g), 1);

    auth_set_uid(AUTH_ROOT_UID);
    kprintf("Kembali sebagai root:\n");
    expect("baca  acl_secret.txt   (root: bypass)", vfs_read("acl_secret.txt", buf, 63, 0), 1);
    vfs_delete("acl_secret.txt", 0); vfs_delete("acl_public.txt", 0);
    auth_set_uid(saved);
    kprintf("HASIL: %s\n", acl_all ? "PASS (akses sah berhasil, akses terlarang ditolak)" : "FAIL");
}
