// taskq.c - antrean tugas EDF; setiap tugas dijalankan sebagai thread sendiri
//
// Satu mutex (kunci) melindungi seluruh daftar tugas.
// Nomor tugas bertambah atomik di dalam kunci yang sama — aman dan sederhana.
#include "taskq.h"
#include "thread.h"
#include "sync.h"
#include "heap.h"
#include "lib.h"
#include "arch.h"
#include "auth.h"
#include "console.h"

#define MS_PER_MENIT   60000u
#define MENIT_PER_HARI 1440u
#define MAKS_HARI      24u
#define MAKS_MENIT     (MAKS_HARI * MENIT_PER_HARI)
#define POLL_MS        100u
#define LINE_MAX_LOAD  (TQ_MATKUL_MAX + TQ_KET_MAX + 32)

typedef struct tugas {
    uint32_t      nomor;
    uint32_t      deadline;        // tick absolut
    int           pemilik;         // uid pembuat
    int           tid;             // tid thread tugas
    char          matkul[TQ_MATKUL_MAX];
    char          ket[TQ_KET_MAX];
    struct tugas *next;
} tugas_t;

static tugas_t  *antrean;
static int       jumlah;
static uint32_t  nomor_berikut = 1;
static mutex_t   kunci;

// --- Penyangga notifikasi ---
typedef struct {
    uint32_t nomor;
    int      pemilik;
    int      state;
    char     matkul[TQ_MATKUL_MAX];
    char     ket[TQ_KET_MAX];
} notif_t;

static notif_t  notif_buf[TQ_MAX_NOTIF];
static int      notif_kepala = 0;
static int      notif_jumlah = 0;
static mutex_t  kunci_notif;

// ---- Helpers ----

static int sudah_habis(uint32_t deadline, uint32_t now) {
    return (int32_t)(deadline - now) <= 0;
}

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

// Sisipkan urut naik berdasarkan deadline (EDF)
static void sisip_urut(tugas_t *t) {
    tugas_t **pp = &antrean;
    while (*pp && (int32_t)((*pp)->deadline - t->deadline) <= 0)
        pp = &(*pp)->next;
    t->next = *pp;
    *pp = t;
}

static void lepas(tugas_t *t) {
    tugas_t **pp = &antrean;
    while (*pp && *pp != t) pp = &(*pp)->next;
    if (*pp) { *pp = t->next; jumlah--; }
}

// Cari berdasarkan posisi tampil (1 = deadline terdekat)
static tugas_t *cari_posisi(uint32_t urut) {
    if (urut == 0) return NULL;
    tugas_t *t = antrean;
    for (uint32_t i = 1; t && i < urut; i++) t = t->next;
    return t;
}

static int boleh(const tugas_t *t, int uid) {
    return uid == AUTH_ROOT_UID || t->pemilik == uid;
}

static void catat_tolak(const tugas_t *t, int uid, const char *aksi, uint32_t urut) {
    kprintf("[AKSES DITOLAK] uid %d tidak boleh %s tugas %u (milik %s)\n",
            uid, aksi, urut, auth_name(t->pemilik) ? auth_name(t->pemilik) : "?");
}

static void pecah_sisa(uint32_t sisa_ms, uint32_t *d, uint32_t *h, uint32_t *m) {
    uint32_t menit = (sisa_ms + MS_PER_MENIT - 1) / MS_PER_MENIT;
    *d = menit / MENIT_PER_HARI;
    *h = (menit % MENIT_PER_HARI) / 60;
    *m = menit % 60;
}

// ---- Notifikasi ----

static void push_notif(const tugas_t *t) {
    mutex_lock(&kunci_notif);
    notif_t *n = &notif_buf[notif_kepala % TQ_MAX_NOTIF];
    n->nomor   = t->nomor;
    n->pemilik = t->pemilik;
    n->state   = TQ_NOTIF_BARU;
    strncpy(n->matkul, t->matkul, TQ_MATKUL_MAX - 1);
    n->matkul[TQ_MATKUL_MAX - 1] = 0;
    strncpy(n->ket, t->ket, TQ_KET_MAX - 1);
    n->ket[TQ_KET_MAX - 1] = 0;
    notif_kepala++;
    if (notif_jumlah < TQ_MAX_NOTIF) notif_jumlah++;
    mutex_unlock(&kunci_notif);
}

/* Jumlah baris banner — harus cocok persis dengan kprintf di cetak_banner */
#define BANNER_BARIS  5
#define BANNER_DETIK  10

/* Lebar banner dalam karakter (harus <= 80) */
#define BANNER_LEBAR  46

typedef struct {
    uint32_t nomor;
} clear_arg_t;

/* Window toleransi deadline "sama" = 2 detik (2000 ms) */
#define DEADLINE_WINDOW_MS  2000u

/* Simpan salinan tugas yang sudah habis untuk dicetak di banner */
typedef struct {
    char     matkul[TQ_MATKUL_MAX];
    char     ket[TQ_KET_MAX];
    uint32_t nomor;
} selesai_t;

/* --- Antrian notifikasi yang perlu diakui otomatis setelah BANNER_DETIK --- */
typedef struct {
    uint32_t hapus_pada;   /* tick saat banner dianggap sudah hilang */
    int      used;
} pending_clear_t;

#define MAX_PENDING_CLEAR 8
static pending_clear_t pending_clears[MAX_PENDING_CLEAR];
static mutex_t         kunci_clear;

/* Dipanggil dari shell loop — hanya tandai slot sebagai selesai (banner sudah hilang
   secara visual karena ter-scroll). Tidak mengakui notifikasi — itu hak user. */
void taskq_check_clear(void) {
    uint32_t now = get_ticks();
    mutex_lock(&kunci_clear);
    for (int i = 0; i < MAX_PENDING_CLEAR; i++) {
        pending_clear_t *pc = &pending_clears[i];
        if (!pc->used) continue;
        if ((int32_t)(now - pc->hapus_pada) >= 0)
            pc->used = 0;   /* slot bebas, tidak ada ack */
    }
    mutex_unlock(&kunci_clear);
}

/* Cetak banner untuk satu atau lebih tugas yang selesai bersamaan */
static void cetak_banner_grup(selesai_t *grup, int n) {
    /* Simpan warna saat ini (mungkin sedang di tengah readline) */
    console_save_color();

    /* Newline di awal agar tidak menempel di baris prompt */
    kprintf("\n");

    console_setcolor(C_LRED, C_BLACK);

    if (n == 1) {
        kprintf("  WAKTU HABIS\n");
        kprintf("  Matkul     : %s\n", grup[0].matkul);
        kprintf("  Keterangan : %s\n", grup[0].ket);
        kprintf("  Segera kumpulkan tugas ke dosen!\n");
        kprintf("  Ketik: accept task %u\n", grup[0].nomor);
    } else {
        kprintf("  WAKTU HABIS (%d tugas)\n", n);
        kprintf("  Matkul     : ");
        for (int i = 0; i < n; i++) {
            kprintf("%s", grup[i].matkul);
            if (i < n - 1) kprintf(", ");
        }
        kprintf("\n");
        for (int i = 0; i < n; i++)
            kprintf("  %-10s : %s\n", grup[i].matkul, grup[i].ket);
        kprintf("  Segera kumpulkan tugas ke dosen!\n");
        kprintf("  Ketik: accept all task\n");
    }

    kprintf("\n");
    /* Pulihkan warna yang ada sebelum banner dicetak */
    console_restore_color();

    /* Daftarkan nomor pertama untuk di-ack otomatis setelah BANNER_DETIK */
    mutex_lock(&kunci_clear);
    for (int i = 0; i < MAX_PENDING_CLEAR; i++) {
        if (!pending_clears[i].used) {
            pending_clears[i].used       = 1;
            pending_clears[i].hapus_pada = get_ticks() + BANNER_DETIK * 1000u;
            break;
        }
    }
    mutex_unlock(&kunci_clear);
}

// ---- Thread tugas ----

static void tugas_thread(void *arg) {
    tugas_t *self = arg;
    for (;;) {
        mutex_lock(&kunci);
        uint32_t now = get_ticks();
        if (!sudah_habis(self->deadline, now)) {
            uint32_t sisa = self->deadline - now;
            mutex_unlock(&kunci);
            thread_sleep(sisa < POLL_MS ? sisa : POLL_MS);
            continue;
        }

        /* Tugas ini habis — kumpulkan semua tugas lain yang deadline-nya
           dalam window DEADLINE_WINDOW_MS dari deadline tugas ini */
        static selesai_t grup[TQ_MAX_TUGAS];
        int n_grup = 0;

        /* Tambahkan diri sendiri */
        strncpy(grup[n_grup].matkul, self->matkul, TQ_MATKUL_MAX - 1);
        strncpy(grup[n_grup].ket,    self->ket,    TQ_KET_MAX   - 1);
        grup[n_grup].nomor = self->nomor;
        n_grup++;

        uint32_t my_deadline = self->deadline;
        lepas(self);
        push_notif(self);
        kfree(self);

        /* Scan sisa antrean untuk tugas dengan deadline sangat dekat */
        tugas_t *t = antrean;
        while (t) {
            tugas_t *next = t->next;
            int32_t selisih = (int32_t)(t->deadline - my_deadline);
            if (selisih < 0) selisih = -selisih;
            if ((uint32_t)selisih <= DEADLINE_WINDOW_MS && n_grup < TQ_MAX_TUGAS) {
                strncpy(grup[n_grup].matkul, t->matkul, TQ_MATKUL_MAX - 1);
                strncpy(grup[n_grup].ket,    t->ket,    TQ_KET_MAX   - 1);
                grup[n_grup].nomor = t->nomor;
                n_grup++;
                /* Tandai habis: hentikan threadnya, lepas dari antrean */
                thread_kill(t->tid);
                push_notif(t);
                lepas(t);
                kfree(t);
                t = antrean;   /* mulai ulang karena lepas() mengubah list */
                continue;
            }
            t = next;
        }

        mutex_unlock(&kunci);

        /* Cetak satu banner untuk seluruh grup */
        cetak_banner_grup(grup, n_grup);
        return;
    }
}

// ---- API utama ----

void taskq_init(void) {
    mutex_init(&kunci, "daftar");
    mutex_init(&kunci_notif, "notif");
    mutex_init(&kunci_clear, "clear");
    memset(pending_clears, 0, sizeof pending_clears);
}

int taskq_add(const char *matkul, uint32_t hari, uint32_t jam, uint32_t menit,
              const char *ket, int uid) {
    if (!matkul || !*matkul || !ket || !*ket)             return TQ_E_KOSONG;
    if (strlen(matkul) >= TQ_MATKUL_MAX ||
        strlen(ket)    >= TQ_KET_MAX)                     return TQ_E_PANJANG;
    if (strchr(matkul, '|') || strchr(ket, '|'))          return TQ_E_FORMAT;
    if (hari > MAKS_HARI || jam > 23 || menit > 59)       return TQ_E_WAKTU;
    uint32_t total = hari * MENIT_PER_HARI + jam * 60 + menit;
    if (total == 0 || total > MAKS_MENIT)                 return TQ_E_WAKTU;

    tugas_t *t = kmalloc(sizeof *t);
    if (!t) return TQ_E_OOM;
    memset(t, 0, sizeof *t);
    strncpy(t->matkul, matkul, TQ_MATKUL_MAX - 1);
    strncpy(t->ket,    ket,    TQ_KET_MAX   - 1);
    t->pemilik = uid;
    t->tid     = -1;

    mutex_lock(&kunci);
    if (jumlah >= TQ_MAX_TUGAS) {
        mutex_unlock(&kunci);
        kfree(t);
        return TQ_E_PENUH;
    }
    t->nomor    = nomor_berikut++;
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
    sisip_urut(t);
    jumlah++;
    mutex_unlock(&kunci);
    return TQ_OK;
}

int taskq_add_at(const char *matkul, uint32_t deadline_tick,
                 const char *ket, int uid) {
    if (!matkul || !*matkul || !ket || !*ket)             return TQ_E_KOSONG;
    if (strlen(matkul) >= TQ_MATKUL_MAX ||
        strlen(ket)    >= TQ_KET_MAX)                     return TQ_E_PANJANG;
    if (strchr(matkul, '|') || strchr(ket, '|'))          return TQ_E_FORMAT;

    tugas_t *t = kmalloc(sizeof *t);
    if (!t) return TQ_E_OOM;
    memset(t, 0, sizeof *t);
    strncpy(t->matkul, matkul, TQ_MATKUL_MAX - 1);
    strncpy(t->ket,    ket,    TQ_KET_MAX   - 1);
    t->pemilik = uid;
    t->tid     = -1;

    mutex_lock(&kunci);
    if (jumlah >= TQ_MAX_TUGAS) {
        mutex_unlock(&kunci);
        kfree(t);
        return TQ_E_PENUH;
    }
    t->nomor    = nomor_berikut++;
    t->deadline = deadline_tick;

    char nama[16];
    ksnprintf(nama, sizeof nama, "tgs%u", t->nomor);
    thread_t *th = thread_create(nama, tugas_thread, t);
    if (!th) {
        mutex_unlock(&kunci);
        kfree(t);
        return TQ_E_THREAD;
    }
    t->tid = th->tid;
    sisip_urut(t);
    jumlah++;
    mutex_unlock(&kunci);
    return TQ_OK;
}

int taskq_finish(uint32_t urut, int uid) {
    mutex_lock(&kunci);
    tugas_t *t = cari_posisi(urut);
    if (!t) { mutex_unlock(&kunci); return TQ_E_TIDAK_ADA; }
    if (!boleh(t, uid)) {
        catat_tolak(t, uid, "menyelesaikan", urut);
        mutex_unlock(&kunci);
        return TQ_E_IZIN;
    }
    thread_kill(t->tid);
    lepas(t);
    kprintf("Tugas %u selesai: %s (%s). Memori dibebaskan.\n",
            urut, t->matkul, t->ket);
    kfree(t);
    mutex_unlock(&kunci);
    return TQ_OK;
}

int taskq_edit(uint32_t urut, const char *ket, int uid) {
    if (!ket || !*ket)              return TQ_E_KOSONG;
    if (strlen(ket) >= TQ_KET_MAX) return TQ_E_PANJANG;
    if (strchr(ket, '|'))          return TQ_E_FORMAT;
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
        if (t->tid == tid) ada = 1;
    mutex_unlock(&kunci);
    return ada;
}

void taskq_list(void) {
    mutex_lock(&kunci);
    uint32_t now = get_ticks();
    int n = 0;
    if (!antrean) {
        kprintf("Antrean kosong.\n");
    } else {
        kprintf("NO  MATKUL           SISA         PEMILIK  STATUS   KETERANGAN\n");
        kprintf("--- ---------------- ------------ -------- -------- --------------------\n");
    }
    for (tugas_t *t = antrean; t; t = t->next, n++) {
        uint32_t d = 0, h = 0, m = 0;
        if (!sudah_habis(t->deadline, now))
            pecah_sisa(t->deadline - now, &d, &h, &m);
        thread_t *th    = thread_by_tid(t->tid);
        const char *st  = th ? tstate_name(th->state) : "?";
        const char *pm  = auth_name(t->pemilik);
        char sisa[14];
        ksnprintf(sisa, sizeof sisa, "%uh%uj%um", d, h, m);
        char ket_trunc[21];
        strncpy(ket_trunc, t->ket, 20);
        ket_trunc[20] = 0;
        kprintf("%-3d %-16s %-12s %-8s %-8s %s\n",
                n + 1, t->matkul, sisa,
                pm ? pm : "?", st, ket_trunc);
    }
    if (antrean)
        kprintf("%d tugas aktif (urut EDF: deadline terdekat lebih dulu)\n", n);
    mutex_unlock(&kunci);
}

int taskq_serialize(char *buf, uint32_t max) {
    if (max == 0) return TQ_E_PANJANG;
    uint32_t n = 0;
    mutex_lock(&kunci);
    uint32_t now = get_ticks();
    for (tugas_t *t = antrean; t; t = t->next) {
        if (sudah_habis(t->deadline, now)) continue;
        uint32_t sisa_menit =
            ((t->deadline - now) + MS_PER_MENIT - 1) / MS_PER_MENIT;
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
        i++;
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
        uint32_t jam  = (menit_total % MENIT_PER_HARI) / 60;
        uint32_t mnt  = menit_total % 60;
        if (taskq_add(baris, hari, jam, mnt, p2 + 1, uid) == TQ_OK) masuk++;
        else (*gagal)++;
    }
    return masuk;
}

// ---- API Notifikasi ----

int taskq_notif_pending(void) {
    mutex_lock(&kunci_notif);
    int total = notif_jumlah < TQ_MAX_NOTIF ? notif_jumlah : TQ_MAX_NOTIF;
    int awal  = notif_jumlah <= TQ_MAX_NOTIF ? 0 : notif_kepala % TQ_MAX_NOTIF;
    int n = 0;
    for (int i = 0; i < total; i++) {
        int idx = (awal + i) % TQ_MAX_NOTIF;
        if (notif_buf[idx].state == TQ_NOTIF_BARU) n++;
    }
    mutex_unlock(&kunci_notif);
    return n;
}

void taskq_notif_list(int uid) {
    mutex_lock(&kunci_notif);
    int total = notif_jumlah < TQ_MAX_NOTIF ? notif_jumlah : TQ_MAX_NOTIF;
    if (total == 0) {
        kprintf("Tidak ada notifikasi.\n");
        mutex_unlock(&kunci_notif);
        return;
    }
    int awal   = notif_jumlah <= TQ_MAX_NOTIF ? 0 : notif_kepala % TQ_MAX_NOTIF;
    int tampil = 0, baru = 0;
    kprintf("NO   MATKUL           STATUS   KETERANGAN\n");
    kprintf("---- ---------------- -------- ------------------------------\n");
    for (int i = total - 1; i >= 0; i--) {
        int idx = (awal + i) % TQ_MAX_NOTIF;
        notif_t *n = &notif_buf[idx];
        if (uid != -1 && n->pemilik != uid) continue;
        if (n->state == TQ_NOTIF_BARU) {
            console_setcolor(C_LRED, C_BLACK);
            baru++;
        } else {
            console_setcolor(C_DGREY, C_BLACK);
        }
        /* Truncate keterangan agar tidak melewati layar 80 kolom */
        char ket_trunc[31];
        strncpy(ket_trunc, n->ket, 30);
        ket_trunc[30] = 0;
        kprintf("%-4u %-16s %-8s %s\n",
                n->nomor, n->matkul,
                n->state == TQ_NOTIF_BARU ? "BARU" : "diakui",
                ket_trunc);
        console_setcolor(C_LGREY, C_BLACK);
        tampil++;
    }
    if (!tampil) {
        kprintf("(tidak ada notifikasi untuk pengguna ini)\n");
    } else {
        kprintf("%d notifikasi", tampil);
        if (baru) kprintf(", %d belum diakui", baru);
        kprintf(".\n");
        if (baru) kprintf("Gunakan: accept task <no>  atau  accept all task\n");
    }
    mutex_unlock(&kunci_notif);
}

int taskq_notif_ack(uint32_t nomor, int uid) {
    mutex_lock(&kunci_notif);
    int total  = notif_jumlah < TQ_MAX_NOTIF ? notif_jumlah : TQ_MAX_NOTIF;
    int awal   = notif_jumlah <= TQ_MAX_NOTIF ? 0 : notif_kepala % TQ_MAX_NOTIF;
    int diakui = 0, ada = 0;
    for (int i = 0; i < total; i++) {
        int idx = (awal + i) % TQ_MAX_NOTIF;
        notif_t *n = &notif_buf[idx];
        int boleh_akui = (uid == AUTH_ROOT_UID || n->pemilik == uid);
        if (nomor == 0) {
            if (boleh_akui && n->state == TQ_NOTIF_BARU) {
                n->state = TQ_NOTIF_ACK;
                diakui++;
            }
        } else {
            if (n->nomor == nomor) {
                ada = 1;
                if (!boleh_akui) {
                    mutex_unlock(&kunci_notif);
                    return -2;
                }
                if (n->state == TQ_NOTIF_BARU) {
                    n->state = TQ_NOTIF_ACK;
                    diakui++;
                }
            }
        }
    }
    mutex_unlock(&kunci_notif);
    if (nomor != 0 && !ada) return -1;
    return diakui;
}
