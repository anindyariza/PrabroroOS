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

/* Jumlah baris banner (harus cocok dengan yang dicetak cetak_banner) */
#define BANNER_BARIS  9
#define BANNER_DETIK  10          /* banner otomatis hilang setelah 10 detik */

/* Data yang dioper ke thread auto-clear (alokasi di heap, dibebaskan thread itu sendiri) */
typedef struct {
    uint32_t nomor;
} clear_arg_t;

/* Thread: tunggu 10 detik, hapus banner, akui notifikasi otomatis */
static void banner_clear_thread(void *arg) {
    clear_arg_t *a = arg;
    uint32_t nomor  = a->nomor;
    kfree(a);

    thread_sleep(BANNER_DETIK * 1000u);    /* 10 detik nyata */

    /* Hapus baris-baris banner dari layar */
    console_erase_lines(BANNER_BARIS);

    /* Akui notifikasi secara otomatis (agar badge [!] hilang) */
    taskq_notif_ack(nomor, 0);             /* uid 0 = root, boleh akui semua */
}

static void cetak_banner(const tugas_t *t) {
    console_setcolor(C_BLACK, C_LRED);
    kprintf("\n");
    kprintf(" ======================================== \n");
    kprintf(" !! WAKTU HABIS : %-20s !!\n", t->matkul);
    kprintf(" !! Keterangan  : %-20s !!\n", t->ket);
    kprintf(" !!                                     !!\n");
    kprintf(" !!  KUMPULKAN TUGAS KE DOSEN!          !!\n");
    kprintf(" !!  (banner hilang otomatis 10 detik)  !!\n");
    kprintf(" ======================================== \n");
    kprintf("\n");
    console_setcolor(C_LGREY, C_BLACK);

    /* Buat thread auto-clear */
    clear_arg_t *a = kmalloc(sizeof *a);
    if (a) {
        a->nomor = t->nomor;
        thread_create("notif_clr", banner_clear_thread, a);
    }
}

// ---- Thread tugas ----

static void tugas_thread(void *arg) {
    tugas_t *self = arg;
    for (;;) {
        mutex_lock(&kunci);
        uint32_t now = get_ticks();
        if (sudah_habis(self->deadline, now)) {
            lepas(self);
            push_notif(self);
            cetak_banner(self);
            kfree(self);
            mutex_unlock(&kunci);
            return;
        }
        uint32_t sisa = self->deadline - now;
        mutex_unlock(&kunci);
        thread_sleep(sisa < POLL_MS ? sisa : POLL_MS);
    }
}

// ---- API utama ----

void taskq_init(void) {
    mutex_init(&kunci, "daftar");
    mutex_init(&kunci_notif, "notif");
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
        if (baru) kprintf("Gunakan: notif akui <no>  atau  notif akui semua\n");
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
