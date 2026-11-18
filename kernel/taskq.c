// taskq.c - antrean tugas EDF dengan countdown dan memori dinamis
//
// Setiap tugas dialokasikan dengan kmalloc dan disusun berdasarkan deadline
// (tick absolut). Tugas dengan deadline terdekat selalu berada di urutan ke-1.
// Thread "taskq" menghitung mundur setiap 100 ms: tugas yang sudah habis dilepas
// dan memorinya dibebaskan. Semua akses ke antrean dilindungi mutex.
#include "taskq.h"
#include "thread.h"
#include "sync.h"
#include "heap.h"
#include "lib.h"
#include "arch.h"

#define MS_PER_MENIT   60000u
#define MENIT_PER_HARI 1440u
#define MAKS_HARI      24u                      // batas agar selisih deadline muat di int32 (~24,8 hari)
#define MAKS_MENIT     (MAKS_HARI * MENIT_PER_HARI)
#define WATCH_MS       100u                     // periode pengecekan countdown

typedef struct tugas {
    uint32_t nomor;                             // nomor urut pembuatan, tidak dipakai ulang
    uint32_t deadline;                          // tick absolut (1 tick = 1 ms) saat tugas habis
    char matkul[TQ_MATKUL_MAX];
    char ket[TQ_KET_MAX];
    struct tugas *next;
} tugas_t;

static tugas_t *antrean;                        // kepala antrean, urut naik berdasarkan deadline
static uint32_t nomor_berikut = 1;
static mutex_t kunci;
static int tid_penjaga = -1;

// Perbandingan aman terhadap wrap-around tick 32-bit
static int sudah_habis(uint32_t deadline, uint32_t now) {
    return (int32_t)(deadline - now) <= 0;
}

// Pecah sisa milidetik menjadi hari, jam, dan menit
static void pecah_sisa(uint32_t sisa_ms, uint32_t *d, uint32_t *h, uint32_t *m) {
    uint32_t menit = (sisa_ms + MS_PER_MENIT - 1) / MS_PER_MENIT;   // pembulatan ke atas
    *d = menit / MENIT_PER_HARI;
    *h = (menit % MENIT_PER_HARI) / 60;
    *m = menit % 60;
}

// Sisipkan tugas sesuai deadline; tugas dengan deadline sama masuk di belakang (FIFO)
static void sisip_urut(tugas_t *t) {
    tugas_t **pp = &antrean;
    while (*pp && (int32_t)((*pp)->deadline - t->deadline) <= 0)
        pp = &(*pp)->next;
    t->next = *pp;
    *pp = t;
}

// Thread penghitung mundur: melepas tugas yang sudah habis
static void penghitung(void *arg) {
    (void)arg;
    for (;;) {
        mutex_lock(&kunci);
        uint32_t now = get_ticks();
        while (antrean && sudah_habis(antrean->deadline, now)) {
            tugas_t *t = antrean;
            antrean = t->next;
            kprintf("\n[TUGAS] waktu habis: %s (%s). Dihapus dari antrean, memori dibebaskan.\n",
                    t->matkul, t->ket);
            kfree(t);
        }
        mutex_unlock(&kunci);
        thread_sleep(WATCH_MS);
    }
}

void taskq_init(void) {
    mutex_init(&kunci, "antrean");
    thread_t *t = thread_create("taskq", penghitung, NULL);
    tid_penjaga = t ? t->tid : -1;
}

int taskq_tid(void) { return tid_penjaga; }

int taskq_add(const char *matkul, uint32_t hari, uint32_t jam, uint32_t menit, const char *ket) {
    // Validasi dulu: jika gagal, tidak ada data yang masuk antrean
    if (!matkul || !*matkul || !ket || !*ket) return TQ_E_KOSONG;
    if (strlen(matkul) >= TQ_MATKUL_MAX || strlen(ket) >= TQ_KET_MAX) return TQ_E_PANJANG;
    if (hari > MAKS_HARI || jam > 23 || menit > 59) return TQ_E_WAKTU;
    uint32_t total = hari * MENIT_PER_HARI + jam * 60 + menit;
    if (total == 0 || total > MAKS_MENIT) return TQ_E_WAKTU;

    tugas_t *t = kmalloc(sizeof *t);
    if (!t) return TQ_E_OOM;
    memset(t, 0, sizeof *t);
    strncpy(t->matkul, matkul, TQ_MATKUL_MAX - 1);
    strncpy(t->ket, ket, TQ_KET_MAX - 1);

    mutex_lock(&kunci);
    t->nomor = nomor_berikut++;
    t->deadline = get_ticks() + total * MS_PER_MENIT;
    sisip_urut(t);
    mutex_unlock(&kunci);
    return TQ_OK;
}

int taskq_finish(uint32_t nomor_urut) {
    mutex_lock(&kunci);
    tugas_t **pp = &antrean;
    uint32_t i = 1;
    while (*pp && i < nomor_urut) { pp = &(*pp)->next; i++; }
    if (nomor_urut == 0 || !*pp) {
        mutex_unlock(&kunci);
        return TQ_E_TIDAK_ADA;
    }
    tugas_t *t = *pp;
    *pp = t->next;
    kprintf("Tugas %u selesai: %s (%s). Dihapus dari antrean, memori dibebaskan.\n",
            nomor_urut, t->matkul, t->ket);
    kfree(t);
    mutex_unlock(&kunci);
    return TQ_OK;
}

int taskq_count(void) {
    mutex_lock(&kunci);
    int n = 0;
    for (tugas_t *t = antrean; t; t = t->next) n++;
    mutex_unlock(&kunci);
    return n;
}

void taskq_list(void) {
    mutex_lock(&kunci);
    uint32_t now = get_ticks();
    int n = 0;
    if (!antrean) kprintf("Antrean kosong.\n");
    else kprintf("NO  MATKUL                  SISA (Days,Hours,Minutes)  KETERANGAN\n");
    for (tugas_t *t = antrean; t; t = t->next, n++) {
        uint32_t d = 0, h = 0, m = 0;
        if (!sudah_habis(t->deadline, now)) pecah_sisa(t->deadline - now, &d, &h, &m);
        kprintf("%-3d %-24s %3ud %2uh %2um                  %s%s\n",
                n + 1, t->matkul, d, h, m, t->ket, n == 0 ? "  <- aktif" : "");
    }
    if (antrean) kprintf("%d tugas aktif (urut berdasarkan deadline terdekat)\n", n);
    mutex_unlock(&kunci);
}
