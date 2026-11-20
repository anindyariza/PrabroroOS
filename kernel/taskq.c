// taskq.c - antrean tugas EDF; setiap tugas dijalankan sebagai thread sendiri
//
// Dua kunci melindungi antrean:
//   kunci        : daftar tugas (selalu aktif)
//   kunci_nomor  : penghitung nomor tugas (bisa dimatikan root untuk uji race)
// Operasi bertingkat (selesai) mengambil keduanya. Urutan normal: daftar lalu penghitung.
// Dengan urutan terbalik, dua operasi bertingkat yang berjalan bersamaan bisa deadlock.
#include "taskq.h"
#include "thread.h"
#include "sync.h"
#include "heap.h"
#include "lib.h"
#include "arch.h"
#include "auth.h"

#define MS_PER_MENIT   60000u
#define MENIT_PER_HARI 1440u
#define MAKS_HARI      24u                     // selisih deadline harus muat di int32 (~24,8 hari)
#define MAKS_MENIT     (MAKS_HARI * MENIT_PER_HARI)
#define POLL_MS        100u                    // seberapa sering thread tugas memeriksa waktu
#define UJI_DEADLINE   (MENIT_PER_HARI * MS_PER_MENIT)   // tugas uji tidak habis selama uji
#define LINE_MAX_LOAD  (TQ_MATKUL_MAX + TQ_KET_MAX + 32)

typedef struct tugas {
    uint32_t nomor;                            // nomor tugas (diharapkan unik)
    uint32_t deadline;                         // tick absolut saat tugas habis
    int      pemilik;                          // uid pembuat tugas
    int      tid;                              // thread tugas (-1 untuk tugas uji)
    int      uji;                              // 1 = tugas hasil uji, tanpa thread
    char     matkul[TQ_MATKUL_MAX];
    char     ket[TQ_KET_MAX];
    struct tugas *next;
} tugas_t;

static tugas_t *antrean;                       // kepala daftar, urut naik berdasarkan deadline
static int jumlah;                             // jumlah tugas di daftar
static uint32_t nomor_berikut = 1;
static mutex_t kunci;                          // melindungi daftar antrean
static mutex_t kunci_nomor;                    // melindungi penghitung nomor
static int kunci_aktif = 1;                    // 1 = kunci penghitung dipakai
static int urutan_terbalik = 0;                // 1 = operasi bertingkat ambil penghitung dulu

// Perbandingan aman terhadap wrap-around tick 32-bit
static int sudah_habis(uint32_t deadline, uint32_t now) {
    return (int32_t)(deadline - now) <= 0;
}

// Ubah teks angka menjadi nilai; gagal jika kosong atau bukan angka
static int parse_u(const char *s, uint32_t *out) {
    if (!*s) return 0;
    uint32_t v = 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') return 0;
        if (v > 100000000u) return 0;
        v = v * 10 + (uint32_t)(*s - '0');
    }
    *out = v;
    return 1;
}

// Sisipkan tugas sesuai deadline; deadline sama masuk di belakang (FIFO)
static void sisip_urut(tugas_t *t) {
    tugas_t **pp = &antrean;
    while (*pp && (int32_t)((*pp)->deadline - t->deadline) <= 0)
        pp = &(*pp)->next;
    t->next = *pp;
    *pp = t;
}

// Lepas tugas dari daftar; dipanggil dengan kunci daftar dipegang
static void lepas(tugas_t *t) {
    tugas_t **pp = &antrean;
    while (*pp && *pp != t) pp = &(*pp)->next;
    if (*pp) { *pp = t->next; jumlah--; }
}

// Cari tugas berdasarkan posisi (1 = terdekat); dipanggil dengan kunci daftar dipegang
static tugas_t *cari_posisi(uint32_t urut) {
    if (urut == 0) return NULL;
    tugas_t *t = antrean;
    for (uint32_t i = 1; t && i < urut; i++) t = t->next;
    return t;
}

// Root boleh semua, pengguna lain hanya tugasnya sendiri
static int boleh(const tugas_t *t, int uid) {
    return uid == AUTH_ROOT_UID || t->pemilik == uid;
}

// Catat percobaan akses yang ditolak
static void catat_tolak(const tugas_t *t, int uid, const char *aksi, uint32_t urut) {
    kprintf("[AKSES DITOLAK] uid %d tidak boleh %s tugas %u (milik %s)\n",
            uid, aksi, urut, auth_name(t->pemilik) ? auth_name(t->pemilik) : "?");
}

// Pecah sisa milidetik menjadi hari, jam, dan menit (dibulatkan ke atas per menit)
static void pecah_sisa(uint32_t sisa_ms, uint32_t *d, uint32_t *h, uint32_t *m) {
    uint32_t menit = (sisa_ms + MS_PER_MENIT - 1) / MS_PER_MENIT;
    *d = menit / MENIT_PER_HARI;
    *h = (menit % MENIT_PER_HARI) / 60;
    *m = menit % 60;
}

// Ambil nomor tugas berikutnya. Baca dan tulis dipisah oleh yield: tanpa kunci penghitung,
// dua thread bisa membaca nilai yang sama dan menghasilkan nomor ganda (race condition).
static uint32_t ambil_nomor(void) {
    int b = kunci_aktif;
    if (b) mutex_lock(&kunci_nomor);
    uint32_t n = nomor_berikut;
    thread_yield();
    nomor_berikut = n + 1;
    if (b) mutex_unlock(&kunci_nomor);
    return n;
}

// Operasi bertingkat: ambil daftar dan penghitung. Mengembalikan 1 jika penghitung ikut diambil.
// Yield di antara dua pengambilan memberi kesempatan thread lain mengambil kunci kedua.
static int bertingkat_masuk(int terbalik) {
    int b = kunci_aktif;
    if (!terbalik) {
        mutex_lock(&kunci);
        thread_yield();
        if (b) mutex_lock(&kunci_nomor);
    } else {
        if (b) mutex_lock(&kunci_nomor);
        thread_yield();
        mutex_lock(&kunci);
    }
    return b;
}

static void bertingkat_keluar(int terbalik, int b) {
    if (!terbalik) {
        if (b) mutex_unlock(&kunci_nomor);
        mutex_unlock(&kunci);
    } else {
        mutex_unlock(&kunci);
        if (b) mutex_unlock(&kunci_nomor);
    }
}

// Thread satu tugas: bangun berkala, dan berakhir saat tugas habis
static void tugas_thread(void *arg) {
    tugas_t *self = arg;
    for (;;) {
        mutex_lock(&kunci);
        uint32_t now = get_ticks();
        if (sudah_habis(self->deadline, now)) {
            lepas(self);
            kprintf("\n[TUGAS %u] waktu habis: %s (%s). Thread berakhir, memori dibebaskan.\n",
                    self->nomor, self->matkul, self->ket);
            kfree(self);
            mutex_unlock(&kunci);
            return;                            // thread TERMINATED
        }
        uint32_t sisa = self->deadline - now;
        mutex_unlock(&kunci);
        thread_sleep(sisa < POLL_MS ? sisa : POLL_MS);   // status WAITING
    }
}

void taskq_init(void) {
    mutex_init(&kunci, "daftar");
    mutex_init(&kunci_nomor, "penghitung");
}

int taskq_add(const char *matkul, uint32_t hari, uint32_t jam, uint32_t menit, const char *ket, int uid) {
    // Validasi dulu: jika gagal, tidak ada data yang masuk antrean
    if (!matkul || !*matkul || !ket || !*ket) return TQ_E_KOSONG;
    if (strlen(matkul) >= TQ_MATKUL_MAX || strlen(ket) >= TQ_KET_MAX) return TQ_E_PANJANG;
    if (strchr(matkul, '|') || strchr(ket, '|')) return TQ_E_FORMAT;
    if (hari > MAKS_HARI || jam > 23 || menit > 59) return TQ_E_WAKTU;
    uint32_t total = hari * MENIT_PER_HARI + jam * 60 + menit;
    if (total == 0 || total > MAKS_MENIT) return TQ_E_WAKTU;

    tugas_t *t = kmalloc(sizeof *t);
    if (!t) return TQ_E_OOM;
    memset(t, 0, sizeof *t);
    strncpy(t->matkul, matkul, TQ_MATKUL_MAX - 1);
    strncpy(t->ket, ket, TQ_KET_MAX - 1);
    t->pemilik = uid;
    t->tid = -1;

    uint32_t n = ambil_nomor();
    mutex_lock(&kunci);
    if (jumlah >= TQ_MAX_TUGAS) {
        mutex_unlock(&kunci);
        kfree(t);
        return TQ_E_PENUH;
    }
    t->nomor = n;
    t->deadline = get_ticks() + total * MS_PER_MENIT;
    char nama[16];
    ksnprintf(nama, sizeof nama, "tgs%u", t->nomor);
    thread_t *th = thread_create(nama, tugas_thread, t);
    if (!th) {
        mutex_unlock(&kunci);
        kfree(t);
        return TQ_E_THREAD;
    }
    t->tid = th->tid;
    sisip_urut(t);                             // thread yang sudah jalan menunggu kunci ini
    jumlah++;
    mutex_unlock(&kunci);
    return TQ_OK;
}

int taskq_finish(uint32_t urut, int uid) {
    int terbalik = urutan_terbalik;
    int b = bertingkat_masuk(terbalik);
    tugas_t *t = cari_posisi(urut);
    if (!t) { bertingkat_keluar(terbalik, b); return TQ_E_TIDAK_ADA; }
    if (!boleh(t, uid)) {
        catat_tolak(t, uid, "menyelesaikan", urut);
        bertingkat_keluar(terbalik, b);
        return TQ_E_IZIN;
    }
    if (!t->uji) thread_kill(t->tid);          // hentikan thread tugas (melepas mutex-nya)
    lepas(t);
    kprintf("Tugas %u selesai: %s (%s). Memori dibebaskan.\n", urut, t->matkul, t->ket);
    kfree(t);
    bertingkat_keluar(terbalik, b);
    return TQ_OK;
}

int taskq_edit(uint32_t urut, const char *ket, int uid) {
    if (!ket || !*ket) return TQ_E_KOSONG;
    if (strlen(ket) >= TQ_KET_MAX) return TQ_E_PANJANG;
    if (strchr(ket, '|')) return TQ_E_FORMAT;
    mutex_lock(&kunci);
    tugas_t *t = cari_posisi(urut);
    if (!t) { mutex_unlock(&kunci); return TQ_E_TIDAK_ADA; }
    if (!boleh(t, uid)) {
        catat_tolak(t, uid, "mengubah", urut);
        mutex_unlock(&kunci);
        return TQ_E_IZIN;
    }
    memset(t->ket, 0, sizeof t->ket);
    strncpy(t->ket, ket, TQ_KET_MAX - 1);
    mutex_unlock(&kunci);
    return TQ_OK;
}

int taskq_count(void) {
    mutex_lock(&kunci);
    int n = jumlah;
    mutex_unlock(&kunci);
    return n;
}

int taskq_owns_tid(int tid) {
    if (tid < 0) return 0;
    mutex_lock(&kunci);
    int ada = 0;
    for (tugas_t *t = antrean; t; t = t->next)
        if (!t->uji && t->tid == tid) ada = 1;
    mutex_unlock(&kunci);
    return ada;
}

void taskq_list(void) {
    mutex_lock(&kunci);
    uint32_t now = get_ticks();
    int n = 0;
    if (!antrean) kprintf("Antrean kosong.\n");
    else kprintf("NO  MATKUL                   SISA (d h m)    PEMILIK   THREAD    KETERANGAN\n");
    for (tugas_t *t = antrean; t; t = t->next, n++) {
        uint32_t d = 0, h = 0, m = 0;
        if (!sudah_habis(t->deadline, now)) pecah_sisa(t->deadline - now, &d, &h, &m);
        const char *st = "-";
        if (!t->uji) {
            thread_t *th = thread_by_tid(t->tid);
            st = th ? tstate_name(th->state) : "?";
        }
        const char *pm = auth_name(t->pemilik);
        kprintf("%-3d %-24s %3ud %2uh %2um    %-9s %-9s %s%s\n",
                n + 1, t->matkul, d, h, m, pm ? pm : "?", st, t->ket,
                n == 0 ? "  <- aktif" : "");
    }
    if (antrean) kprintf("%d tugas aktif (urut berdasarkan deadline terdekat)\n", n);
    mutex_unlock(&kunci);
}

// Status antrean: mode kunci, urutan, dan pemeriksaan konsistensi daftar
void taskq_status(void) {
    mutex_lock(&kunci);
    int di_daftar = 0, uji = 0, ganda = 0;
    for (tugas_t *t = antrean; t; t = t->next) {
        di_daftar++;
        if (t->uji) uji++;
    }
    for (tugas_t *a = antrean; a; a = a->next)
        for (tugas_t *b = a->next; b; b = b->next)
            if (a->nomor == b->nomor) ganda++;
    kprintf("Kunci penghitung : %s\n", kunci_aktif ? "ON (aman)" : "OFF (race condition mungkin)");
    kprintf("Urutan kunci     : %s\n", urutan_terbalik ? "TERBALIK (penghitung dulu)" : "normal (daftar dulu)");
    kprintf("Jumlah tugas     : %d (penghitung), %d (daftar)\n", jumlah, di_daftar);
    kprintf("Nomor berikut    : %u\n", nomor_berikut);
    kprintf("Nomor ganda      : %d\n", ganda);
    if (uji) kprintf("Tugas uji        : %d (dihapus otomatis setelah uji)\n", uji);
    kprintf("Status           : %s\n",
            (ganda == 0 && jumlah == di_daftar) ? "KONSISTEN" : "TIDAK KONSISTEN");
    mutex_unlock(&kunci);
}

void taskq_set_kunci(int aktif) {
    kunci_aktif = aktif ? 1 : 0;
    kprintf("Kunci penghitung: %s\n", kunci_aktif ? "ON" : "OFF");
}

void taskq_set_urutan(int terbalik) {
    urutan_terbalik = terbalik ? 1 : 0;
    kprintf("Urutan kunci: %s\n", urutan_terbalik ? "TERBALIK" : "normal");
}

int taskq_serialize(char *buf, uint32_t max) {
    if (max == 0) return TQ_E_PANJANG;
    uint32_t n = 0;
    mutex_lock(&kunci);
    uint32_t now = get_ticks();
    for (tugas_t *t = antrean; t; t = t->next) {
        if (t->uji || sudah_habis(t->deadline, now)) continue;
        uint32_t sisa_menit = ((t->deadline - now) + MS_PER_MENIT - 1) / MS_PER_MENIT;
        char angka[12];
        ksnprintf(angka, sizeof angka, "%u", sisa_menit);
        int ok = 1;
        const char *bagian[] = { t->matkul, "|", angka, "|", t->ket, "\n" };
        for (uint32_t i = 0; i < 6 && ok; i++) {
            const char *s = bagian[i];
            while (*s && ok) {
                if (n + 1 >= max) ok = 0;
                else buf[n++] = *s++;
            }
        }
        if (!ok) { mutex_unlock(&kunci); return TQ_E_PANJANG; }
    }
    buf[n] = 0;
    mutex_unlock(&kunci);
    return (int)n;
}

// Muat tugas dari teks "matkul|menit|ket" per baris; kembalikan jumlah yang masuk
int taskq_load(const char *data, uint32_t len, int uid, int *gagal) {
    int masuk = 0;
    *gagal = 0;
    char baris[LINE_MAX_LOAD];
    uint32_t i = 0;
    while (i < len) {
        uint32_t k = 0;
        int terlalu_panjang = 0;
        while (i < len && data[i] != '\n') {
            if (k < sizeof baris - 1) baris[k++] = data[i];
            else terlalu_panjang = 1;
            i++;
        }
        i++;                                   // lewati '\n'
        baris[k] = 0;
        if (k == 0) continue;
        if (terlalu_panjang) { (*gagal)++; continue; }
        char *p1 = strchr(baris, '|');
        if (!p1) { (*gagal)++; continue; }
        *p1 = 0;
        char *p2 = strchr(p1 + 1, '|');
        if (!p2) { (*gagal)++; continue; }
        *p2 = 0;
        uint32_t menit_total;
        if (!parse_u(p1 + 1, &menit_total)) { (*gagal)++; continue; }
        uint32_t hari = menit_total / MENIT_PER_HARI;
        uint32_t jam = (menit_total % MENIT_PER_HARI) / 60;
        uint32_t mnt = menit_total % 60;
        if (taskq_add(baris, hari, jam, mnt, p2 + 1, uid) == TQ_OK) masuk++;
        else (*gagal)++;
    }
    return masuk;
}

// --- Uji: semua berjalan lewat operasi antrean ---

// Tambahkan satu tugas uji (tanpa thread). Dipakai hanya oleh uji.
static tugas_t *uji_buat(const char *ket) {
    tugas_t *t = kmalloc(sizeof *t);
    if (!t) return NULL;
    memset(t, 0, sizeof *t);
    strncpy(t->matkul, "uji", TQ_MATKUL_MAX - 1);
    strncpy(t->ket, ket, TQ_KET_MAX - 1);
    t->pemilik = AUTH_ROOT_UID;
    t->tid = -1;
    t->uji = 1;
    t->deadline = get_ticks() + UJI_DEADLINE;
    t->nomor = ambil_nomor();
    mutex_lock(&kunci);
    sisip_urut(t);
    jumlah++;
    mutex_unlock(&kunci);
    return t;
}

// Hapus semua tugas uji dari daftar
static void uji_bersihkan(void) {
    int hapus = 0;
    mutex_lock(&kunci);
    tugas_t **pp = &antrean;
    while (*pp) {
        if ((*pp)->uji) {
            tugas_t *t = *pp;
            *pp = t->next;
            kfree(t);
            jumlah--;
            hapus++;
        } else {
            pp = &(*pp)->next;
        }
    }
    mutex_unlock(&kunci);
    kprintf("Tugas uji dibersihkan: %d\n", hapus);
}

static uint32_t uji_n;

static void uji_penulis(void *arg) {
    (void)arg;
    for (uint32_t i = 0; i < uji_n; i++) {
        if (!uji_buat("race")) return;         // OOM: berhenti tanpa merusak daftar
    }
}

// Dua thread membuat tugas uji bersamaan. Dengan kunci ON: nomor unik.
// Dengan kunci OFF: nomor bisa ganda karena pembacaan dan penulisan penghitung bisa terpisah.
void taskq_uji_race(uint32_t n) {
    uji_n = n;
    thread_t *a = thread_create("uji-a", uji_penulis, NULL);
    thread_t *b = thread_create("uji-b", uji_penulis, NULL);
    if (!a || !b) { kprintf("uji race: thread tidak tersedia\n"); return; }
    thread_join(a);
    thread_join(b);

    uint32_t harap = 2 * n;
    int tercatat = 0, ganda = 0;
    mutex_lock(&kunci);
    for (tugas_t *t = antrean; t; t = t->next) {
        if (!t->uji) continue;
        tercatat++;
        for (tugas_t *u = t->next; u; u = u->next)
            if (u->uji && u->nomor == t->nomor) { ganda++; break; }
    }
    mutex_unlock(&kunci);
    kprintf("Kunci penghitung : %s\n", kunci_aktif ? "ON" : "OFF");
    kprintf("Tugas diharapkan : %u\n", harap);
    kprintf("Tugas tercatat   : %d\n", tercatat);
    kprintf("Nomor ganda      : %d\n", ganda);
    if (ganda > 0) kprintf("Hasil            : RACE CONDITION, nomor tugas bentrok\n");
    else if ((uint32_t)tercatat == harap) kprintf("Hasil            : KONSISTEN\n");
    else kprintf("Hasil            : TIDAK KONSISTEN, tugas hilang\n");
    uji_bersihkan();
}

// Pemilik menahan kunci daftar; penunggu harus WAITING sampai kunci dilepas
static void mtx_pemilik(void *arg) {
    (void)arg;
    mutex_lock(&kunci);
    kprintf("  [pemilik] memegang kunci daftar selama 200 ms\n");
    thread_sleep(200);
    kprintf("  [pemilik] melepas kunci daftar\n");
    mutex_unlock(&kunci);
}

static void mtx_penunggu(void *arg) {
    (void)arg;
    kprintf("  [penunggu] ingin mengambil kunci daftar\n");
    mutex_lock(&kunci);
    kprintf("  [penunggu] dapat kunci daftar setelah dilepas pemilik\n");
    mutex_unlock(&kunci);
}

void taskq_uji_mutex(void) {
    thread_t *p = thread_create("mtx-pemilik", mtx_pemilik, NULL);
    if (!p) { kprintf("uji mutex: thread tidak tersedia\n"); return; }
    thread_sleep(30);                          // pemilik sempat memegang kunci
    thread_t *w = thread_create("mtx-penunggu", mtx_penunggu, NULL);
    if (!w) { kprintf("uji mutex: thread tidak tersedia\n"); thread_join(p); return; }
    thread_sleep(50);                          // penunggu sekarang menunggu di antrean mutex
    if (w->state == TS_WAITING && w->wait_kind == WAIT_MUTEX) {
        mutex_t *m = (mutex_t *)w->wait_obj;
        kprintf("Status penunggu: %s, menunggu kunci '%s' yang dipegang %s\n",
                tstate_name(w->state), m->name, m->owner ? m->owner->name : "?");
    } else {
        kprintf("Status penunggu: %s\n", tstate_name(w->state));
    }
    thread_join(p);
    thread_join(w);
    kprintf("Hasil: penunggu masuk hanya setelah pemilik melepas kunci\n");
}

// Operasi bertingkat untuk uji deadlock: hapus satu tugas uji dengan dua kunci
typedef struct { tugas_t *t; int terbalik; const char *nama; } hapus_arg_t;
static hapus_arg_t hapus_arg[2];

static void hapus_bertingkat(void *arg) {
    hapus_arg_t *a = arg;
    int b = bertingkat_masuk(a->terbalik);
    lepas(a->t);
    kprintf("  [%s] menghapus tugas uji\n", a->nama);
    kfree(a->t);
    bertingkat_keluar(a->terbalik, b);
    kprintf("  [%s] selesai\n", a->nama);
}

void taskq_uji_deadlock(void) {
    tugas_t *a = uji_buat("deadlock A");
    tugas_t *b = uji_buat("deadlock B");
    if (!a || !b) { kprintf("uji deadlock: memori tidak cukup\n"); uji_bersihkan(); return; }
    hapus_arg[0].t = a; hapus_arg[0].terbalik = 0;            hapus_arg[0].nama = "W1";
    hapus_arg[1].t = b; hapus_arg[1].terbalik = urutan_terbalik; hapus_arg[1].nama = "W2";
    kprintf("Urutan kunci: W1 normal, W2 %s, kunci penghitung %s\n",
            urutan_terbalik ? "terbalik" : "normal", kunci_aktif ? "ON" : "OFF");
    thread_t *w1 = thread_create("dl-w1", hapus_bertingkat, &hapus_arg[0]);
    thread_t *w2 = thread_create("dl-w2", hapus_bertingkat, &hapus_arg[1]);
    if (!w1 || !w2) { kprintf("uji deadlock: thread tidak tersedia\n"); uji_bersihkan(); return; }
    thread_sleep(50);                          // beri waktu keduanya saling menunggu
    if (deadlock_scan(0) > 0) {
        kprintf("Deadlock terdeteksi: W1 memegang daftar menunggu penghitung,\n");
        kprintf("                     W2 memegang penghitung menunggu daftar.\n");
        kprintf("W2 dihentikan sebagai korban, kuncinya dilepas.\n");
        thread_kill(w2->tid);
    } else {
        kprintf("Tidak ada deadlock: kedua operasi selesai.\n");
    }
    thread_join(w1);
    thread_join(w2);
    uji_bersihkan();
}

// --- Uji OOM: isi heap sampai kmalloc gagal, pastikan kernel tetap hidup, lalu bebaskan ---

#include "heap.h"

typedef struct blok_uji {
    struct blok_uji *next;
    char isi[1016];                            // blok 1 KB dengan header
} blok_uji_t;

void taskq_uji_oom(void) {
    heap_stats_t awal, penuh, akhir;
    heap_get_stats(&awal);

    blok_uji_t *daftar = NULL;
    uint32_t n = 0;
    for (;;) {
        blok_uji_t *b = kmalloc(sizeof *b);
        if (!b) break;                         // kmalloc gagal: heap sudah penuh
        b->next = daftar;
        daftar = b;
        n++;
    }
    // Sisa heap diisi blok kecil agar habis sama sekali; tugas baru harus gagal di kmalloc
    typedef struct kecil { struct kecil *next; } kecil_t;
    kecil_t *daftar_kecil = NULL;
    for (;;) {
        kecil_t *k = kmalloc(sizeof *k);
        if (!k) break;
        k->next = daftar_kecil;
        daftar_kecil = k;
    }

    heap_get_stats(&penuh);
    kprintf("Blok 1 KB dialokasikan : %u (%u KB)\n", n, n);
    kprintf("Memori terpakai        : %u byte dari %u byte\n", (uint32_t)penuh.used, (uint32_t)penuh.total);
    kprintf("Memori tersedia        : %u byte\n", (uint32_t)penuh.free_bytes);

    // Saat heap penuh, operasi antrean harus gagal dengan aman, tanpa crash
    int r = taskq_add("Uji", 0, 0, 1, "Tugas saat OOM", AUTH_ROOT_UID);
    if (r == TQ_E_OOM) kprintf("tambah saat OOM      : ditolak dengan aman (OUT OF MEMORY)\n");
    else kprintf("tambah saat OOM      : hasil %d (tidak terduga)\n", r);

    // Bebaskan semua blok
    while (daftar_kecil) {
        kecil_t *nx = daftar_kecil->next;
        kfree(daftar_kecil);
        daftar_kecil = nx;
    }
    while (daftar) {
        blok_uji_t *nx = daftar->next;
        kfree(daftar);
        daftar = nx;
    }
    heap_get_stats(&akhir);
    kprintf("Setelah dibebaskan     : terpakai %u byte, tersedia %u byte\n",
            (uint32_t)akhir.used, (uint32_t)akhir.free_bytes);
    kprintf("Kegagalan alokasi      : %u\n", akhir.failed - awal.failed);
    kprintf("Integritas heap        : %s\n", heap_check() == 0 ? "OK" : "RUSAK");
    kprintf("Hasil: OUT OF MEMORY ditangani tanpa crash, memori kembali pulih\n");
}
