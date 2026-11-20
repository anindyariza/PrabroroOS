// demo.c - skenario demo race condition dan deadlock terpisah
// Berdiri sendiri, tidak memakai data antrean tugas.
// Hanya memakai mutex, thread, dan kprintf dari kernel.
#include "demo.h"
#include "thread.h"
#include "sync.h"
#include "lib.h"

// ---- Race Condition ----
// Dua thread menaikkan shared counter tanpa/dengan mutex.
// Tanpa mutex: thread bisa berpindah di antara baca dan tulis
// sehingga sebagian kenaikan hilang.

static volatile uint32_t rc_counter;
static mutex_t rc_mutex;
static int rc_pakai_kunci;
static uint32_t rc_iter;

static void rc_worker(void *arg) {
    (void)arg;
    for (uint32_t i = 0; i < rc_iter; i++) {
        if (rc_pakai_kunci) mutex_lock(&rc_mutex);
        uint32_t tmp = rc_counter;
        thread_yield();             // paksa context switch di antara baca dan tulis
        rc_counter = tmp + 1;
        if (rc_pakai_kunci) mutex_unlock(&rc_mutex);
    }
}

void demo_race(int pakai_kunci, uint32_t n) {
    rc_counter = 0;
    rc_pakai_kunci = pakai_kunci;
    rc_iter = n;
    if (!rc_mutex.name) mutex_init(&rc_mutex, "demo-rc");
    kprintf("Skenario    : %s\n", pakai_kunci ? "dengan mutex" : "TANPA mutex");
    kprintf("Thread      : 2 thread, masing-masing menaikkan counter %u kali\n", n);
    kprintf("Diharapkan  : %u\n", 2 * n);
    thread_t *a = thread_create("rc-a", rc_worker, NULL);
    thread_t *b = thread_create("rc-b", rc_worker, NULL);
    if (!a || !b) { kprintf("demo race: thread tidak tersedia\n"); return; }
    thread_join(a); thread_join(b);
    kprintf("Hasil nyata : %u\n", rc_counter);
    if ((uint32_t)rc_counter == 2 * n)
        kprintf("Kesimpulan  : KONSISTEN (tidak ada race condition)\n");
    else
        kprintf("Kesimpulan  : RACE CONDITION, %u kenaikan hilang\n", 2*n - rc_counter);
}

// ---- Deadlock ----
// Dua thread mengunci dua mutex dalam urutan berlawanan.
// W1: ambil A, lalu B. W2: ambil B, lalu A.
// Karena keduanya sudah memegang satu kunci sambil menunggu
// kunci yang dipegang lawan, keduanya macet (deadlock).
// Solusi: urutan kunci yang sama di semua thread (lock ordering).

static mutex_t dl_A, dl_B;
static volatile int dl_selesai;

typedef struct { mutex_t *pertama, *kedua; const char *nama; } dl_arg_t;
static dl_arg_t dl_arg[2];

static void dl_worker(void *arg) {
    dl_arg_t *a = arg;
    mutex_lock(a->pertama);
    kprintf("  [%s] memegang '%s', menunggu '%s'\n",
            a->nama, a->pertama->name, a->kedua->name);
    thread_yield();
    mutex_lock(a->kedua);
    dl_selesai++;
    kprintf("  [%s] selesai, kedua kunci dilepas\n", a->nama);
    mutex_unlock(a->kedua);
    mutex_unlock(a->pertama);
}

void demo_deadlock(int fix) {
    dl_selesai = 0;
    if (!dl_A.name) mutex_init(&dl_A, "A");
    if (!dl_B.name) mutex_init(&dl_B, "B");
    dl_arg[0].pertama = &dl_A; dl_arg[0].kedua = &dl_B; dl_arg[0].nama = "W1";
    dl_arg[1].nama = "W2";
    if (fix) {
        // Solusi: urutan sama (W1 dan W2 sama-sama A lalu B)
        dl_arg[1].pertama = &dl_A; dl_arg[1].kedua = &dl_B;
        kprintf("Mode    : LOCK ORDERING (W1 dan W2 ambil A dulu, baru B)\n");
    } else {
        // Deadlock: urutan berlawanan
        dl_arg[1].pertama = &dl_B; dl_arg[1].kedua = &dl_A;
        kprintf("Mode    : BERLAWANAN (W1: A->B, W2: B->A)\n");
    }
    thread_t *w1 = thread_create("dl-w1", dl_worker, &dl_arg[0]);
    thread_t *w2 = thread_create("dl-w2", dl_worker, &dl_arg[1]);
    if (!w1 || !w2) { kprintf("demo deadlock: thread tidak tersedia\n"); return; }
    thread_sleep(80);
    if (!fix && deadlock_scan(0) > 0) {
        kprintf("DEADLOCK terdeteksi: W1 menunggu '%s' yang dipegang W2,\n"
                "                     W2 menunggu '%s' yang dipegang W1.\n",
                dl_B.name, dl_A.name);
        kprintf("Pemulihan: W2 dihentikan sebagai korban.\n");
        thread_kill(w2->tid);
    }
    thread_join(w1); thread_join(w2);
    if (fix)
        kprintf("Hasil   : %d dari 2 pekerjaan selesai (tidak ada deadlock)\n", dl_selesai);
    else
        kprintf("Hasil   : %d dari 2 pekerjaan selesai (setelah pemulihan)\n", dl_selesai);
}
