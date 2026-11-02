// demos.c - skenario demo dan uji otomatis untuk tiap komponen
#include "demos.h"
#include "thread.h"
#include "sync.h"
#include "heap.h"
#include "vfs.h"
#include "auth.h"
#include "lib.h"
#include "console.h"

// Tabel thread (perintah ps)
void ps_print(void) {
    kprintf("TID NAMA       STATUS      CPU(ms)  MENUNGGU\n");
    for (int i = 0; i < MAX_THREADS; i++) {
        thread_t *t = thread_at(i);
        if (t->state == TS_UNUSED) continue;
        kprintf("%-3d %-10s %-11s %-8u ", t->tid, t->name, tstate_name(t->state), t->cpu_ticks);
        if (t->state == TS_WAITING) {
            switch (t->wait_kind) {
            case WAIT_SLEEP: kprintf("tidur sampai tick %u", t->wake_tick); break;
            case WAIT_JOIN:  kprintf("join T%d", ((thread_t *)t->wait_obj)->tid); break;
            case WAIT_MUTEX: { mutex_t *m = t->wait_obj;
                               kprintf("mutex '%s' (dipegang T%d)", m->name, m->owner ? m->owner->tid : -1); break; }
            case WAIT_SEM:   kprintf("semaphore '%s'", ((semaphore_t *)t->wait_obj)->name); break;
            default: break;
            }
        }
        kprintf("\n");
    }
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

// Thread A: mencetak lalu tidur (contoh status WAITING)
static void worker_a(void *arg) {
    (void)arg;
    for (int i = 1; i <= 3; i++) {
        kprintf("  [A] iterasi %d, tidur 80 ms (WAITING)\n", i);
        thread_sleep(80);
    }
}
// Thread B: menghitung bilangan prima (contoh status RUNNING)
static void worker_b(void *arg) {
    (void)arg;
    uint32_t count = 0;
    for (uint32_t n = 2; n < 30000; n++) {
        int p = 1;
        for (uint32_t d = 2; d * d <= n; d++) if (n % d == 0) { p = 0; break; }
        count += (uint32_t)p;
    }
    kprintf("  [B] komputasi selesai: ada %u bilangan prima < 30000\n", count);
}

// Demo dua thread dengan trace perubahan status
void demo_threads(void) {
    kprintf("== Demo thread & perubahan status (trace aktif) ==\n");
    int old = sched_get_trace();
    sched_set_trace(1);
    thread_t *a = thread_create("worker-A", worker_a, NULL);
    thread_t *b = thread_create("worker-B", worker_b, NULL);
    if (!a || !b) { sched_set_trace(old); kprintf("Gagal membuat thread\n"); return; }
    thread_join(a);
    thread_join(b);
    sched_set_trace(old);
    kprintf("== Selesai. Status akhir: ==\n");
    ps_print();
}

// Variabel bersama untuk demo race condition
static volatile int shared_counter;
static mutex_t race_mutex;
static semaphore_t race_sem;
static int race_mode, race_iters;

// Naikkan counter: baca, tunda sebentar, tulis (celah ini memicu race)
static void race_worker(void *arg) {
    (void)arg;
    for (int i = 0; i < race_iters; i++) {
        if (race_mode == 1) mutex_lock(&race_mutex);
        else if (race_mode == 2) sem_wait(&race_sem);
        int tmp = shared_counter;
        for (volatile int d = 0; d < 6; d++) { }
        shared_counter = tmp + 1;
        if (race_mode == 1) mutex_unlock(&race_mutex);
        else if (race_mode == 2) sem_post(&race_sem);
    }
}

// Jalankan dua thread lalu bandingkan hasilnya dengan angka seharusnya
void demo_race(int mode, int iters) {
    static const char *mname[] = { "TANPA sinkronisasi", "DENGAN mutex", "DENGAN semaphore (biner)" };
    if (iters < 1) iters = 1;
    shared_counter = 0;
    race_mode = mode;
    race_iters = iters;
    mutex_init(&race_mutex, "counter_lock");
    sem_init(&race_sem, "counter_sem", 1);
    kprintf("== Race test: %s ==\n", mname[mode]);
    kprintf("2 thread x %d kenaikan pada shared counter (read-modify-write)\n", iters);
    uint32_t sw0 = sched_switches(), t0 = get_ticks();
    thread_t *a = thread_create("racer-1", race_worker, NULL);
    thread_t *b = thread_create("racer-2", race_worker, NULL);
    if (!a || !b) { kprintf("Gagal membuat thread\n"); return; }
    thread_join(a);
    thread_join(b);
    int expected = 2 * iters, actual = shared_counter;
    kprintf("  Waktu       : %u ms, context switch: %u\n", get_ticks() - t0, sched_switches() - sw0);
    kprintf("  Diharapkan  : %d\n  Hasil aktual: %d\n", expected, actual);
    if (actual == expected) kprintf("  => KONSISTEN (tidak ada update yang hilang)\n");
    else kprintf("  => RACE CONDITION! %d update hilang\n", expected - actual);
}

// Dua mutex untuk demo deadlock
static mutex_t dl_m1, dl_m2;

// Thread A: M1 lalu M2. Thread B: M2 lalu M1 (deadlock), atau sama urutan (aman)
static void dl_worker(void *arg) {
    int which = (int)(uintptr_t)arg;
    int ordered = which >= 10;
    which %= 10;
    const char *nm = which == 1 ? "A" : "B";
    mutex_t *first, *second;
    if (which == 1 || ordered) { first = &dl_m1; second = &dl_m2; }
    else { first = &dl_m2; second = &dl_m1; }
    mutex_lock(first);
    kprintf("  [%s] memegang %s\n", nm, first->name);
    thread_sleep(100);
    kprintf("  [%s] ingin mengambil %s ...\n", nm, second->name);
    mutex_lock(second);
    kprintf("  [%s] memegang %s dan %s -> critical section\n", nm, first->name, second->name);
    mutex_unlock(second);
    mutex_unlock(first);
    kprintf("  [%s] selesai\n", nm);
}

// fix=0: picu deadlock lalu pulihkan. fix=1: tunjukkan lock ordering
void demo_deadlock(int fix) {
    mutex_init(&dl_m1, "M1");
    mutex_init(&dl_m2, "M2");
    if (!fix) {
        kprintf("== Demo DEADLOCK: A kunci M1->M2, B kunci M2->M1 ==\n");
        thread_t *a = thread_create("dl-A", dl_worker, (void *)(uintptr_t)1);
        thread_t *b = thread_create("dl-B", dl_worker, (void *)(uintptr_t)2);
        if (!a || !b) { kprintf("Gagal membuat thread\n"); return; }
        thread_sleep(400);
        kprintf("-- 400 ms kemudian, status thread: --\n");
        ps_print();
        int cycles = deadlock_scan(1);
        if (cycles) {
            kprintf("-- Terdapat %d siklus: kondisi circular wait terpenuhi -> DEADLOCK --\n", cycles);
            kprintf("-- Recovery: mengakhiri korban dl-A (T%d), mutex miliknya dilepas --\n", a->tid);
            thread_kill(a->tid);
            thread_join(b);
            kprintf("-- dl-B berhasil menyelesaikan tugas setelah korban dihentikan --\n");
        } else {
            kprintf("-- Tidak ada deadlock terdeteksi (timing) --\n");
            thread_join(a); thread_join(b);
        }
    } else {
        kprintf("== Demo PENCEGAHAN: keduanya mengunci M1 lalu M2 (lock ordering) ==\n");
        thread_t *a = thread_create("ok-A", dl_worker, (void *)(uintptr_t)11);
        thread_t *b = thread_create("ok-B", dl_worker, (void *)(uintptr_t)12);
        if (!a || !b) { kprintf("Gagal membuat thread\n"); return; }
        thread_join(a);
        thread_join(b);
        kprintf("-- Kedua thread selesai: tidak ada circular wait, tidak ada deadlock --\n");
    }
}

// Uji alokator
#define MT_MAX 64
// Habiskan memori sampai OOM, bebaskan, lalu cek kembali normal
void demo_memtest(void) {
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
    kprintf("[6] kfree(pointer sembarang) -> %s\n", kfree((void *)0x1234) == KFREE_INVALID ? "ditolak" : "DITERIMA?!");

    if (b.used != a.used || b.blocks != a.blocks || heap_check() != 0) ok = 0;
    kprintf("HASIL: %s (memori kembali ke kondisi awal: used %u -> %u byte)\n",
            ok ? "PASS" : "FAIL", (uint32_t)a.used, (uint32_t)b.used);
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
            rc >= 0 ? "DIIZINKAN" : vfs_strerror(rc));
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
