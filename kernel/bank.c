// bank.c - modul bank rekening
//
// Setiap rekening punya mutex sendiri. Operasi transfer mengunci dua rekening
// sekaligus dengan urutan berdasarkan nomor rekening (lock ordering), sehingga
// deadlock tidak terjadi dalam mode normal. Mode uji bisa membalik urutan untuk
// memperlihatkan deadlock secara nyata. Tanpa mutex, dua transfer bersamaan bisa
// membuat saldo tidak konsisten (race condition).
#include "bank.h"
#include "thread.h"
#include "sync.h"
#include "heap.h"
#include "lib.h"
#include "auth.h"

// --- Struktur data ---

#define LOG_FMT  24                 // lebar teks entri log

typedef struct {
    char teks[LOG_FMT];            // deskripsi singkat transaksi
    int32_t delta;                 // perubahan saldo (positif = masuk, negatif = keluar)
} log_t;

typedef struct {
    int      aktif;                // 1 = slot terpakai
    int      uid;                  // pemilik rekening
    char     nama[BANK_NAMA_MAX];
    int32_t  saldo;                // saldo dalam satuan koin
    mutex_t  kunci;                // melindungi saldo dan log rekening ini
    log_t    log[BANK_LOG_MAX];
    int      log_n;                // jumlah entri log (berputar)
    int      log_mulai;            // indeks entri tertua
} rekening_t;

static rekening_t slot[BANK_MAX_REK];
static int kunci_aktif = 1;        // 0 = mutex dimatikan untuk uji race

// --- Helper internal ---

static rekening_t *cari(int rek) {
    if (rek < 0 || rek >= BANK_MAX_REK) return NULL;
    return slot[rek].aktif ? &slot[rek] : NULL;
}

static int boleh(rekening_t *r, int uid) {
    return uid == AUTH_ROOT_UID || r->uid == uid;
}

static void catat(rekening_t *r, const char *aksi, int32_t delta) {
    int i = (r->log_mulai + r->log_n) % BANK_LOG_MAX;
    if (r->log_n == BANK_LOG_MAX) r->log_mulai = (r->log_mulai + 1) % BANK_LOG_MAX;
    else r->log_n++;
    strncpy(r->log[i].teks, aksi, LOG_FMT - 1);
    r->log[i].teks[LOG_FMT - 1] = 0;
    r->log[i].delta = delta;
}

// Kunci dua rekening dengan urutan berdasarkan indeks (lock ordering).
// Urutan terbalik dipakai saat uji deadlock.
static void kunci_dua(rekening_t *a, rekening_t *b, int terbalik) {
    if (!kunci_aktif) return;
    rekening_t *pertama = (!terbalik && a < b) || (terbalik && a > b) ? a : b;
    rekening_t *kedua   = pertama == a ? b : a;
    mutex_lock(&pertama->kunci);
    thread_yield();                // beri celah agar thread lain bisa mengambil kunci
    mutex_lock(&kedua->kunci);
}

static void buka_dua(rekening_t *a, rekening_t *b) {
    if (!kunci_aktif) return;
    mutex_unlock(&a->kunci);
    mutex_unlock(&b->kunci);
}

static void kunci_satu(rekening_t *r) { if (kunci_aktif) mutex_lock(&r->kunci); }
static void buka_satu(rekening_t *r)  { if (kunci_aktif) mutex_unlock(&r->kunci); }

// --- Operasi publik ---

void bank_init(void) {
    for (int i = 0; i < BANK_MAX_REK; i++) {
        slot[i].aktif = 0;
        char nm[8]; ksnprintf(nm, sizeof nm, "rek%d", i);
        mutex_init(&slot[i].kunci, nm);
    }
}

int bank_buka(const char *nama, uint32_t saldo_awal, int uid) {
    if (!nama || !*nama) return BANK_E_TIDAK_ADA;
    for (int i = 0; i < BANK_MAX_REK; i++) {
        if (!slot[i].aktif) {
            slot[i].aktif = 1;
            slot[i].uid   = uid;
            slot[i].saldo = (int32_t)saldo_awal;
            slot[i].log_n = 0;
            slot[i].log_mulai = 0;
            strncpy(slot[i].nama, nama, BANK_NAMA_MAX - 1);
            slot[i].nama[BANK_NAMA_MAX - 1] = 0;
            catat(&slot[i], "buka rekening", (int32_t)saldo_awal);
            return i;
        }
    }
    return BANK_E_PENUH;
}

int bank_tutup(int rek, int uid) {
    rekening_t *r = cari(rek);
    if (!r) return BANK_E_TIDAK_ADA;
    if (!boleh(r, uid)) return BANK_E_IZIN;
    kunci_satu(r);
    r->aktif = 0;
    buka_satu(r);
    return BANK_OK;
}

int bank_setor(int rek, uint32_t jumlah, int uid) {
    rekening_t *r = cari(rek);
    if (!r) return BANK_E_TIDAK_ADA;
    if (!boleh(r, uid)) return BANK_E_IZIN;
    kunci_satu(r);
    r->saldo += (int32_t)jumlah;
    char buf[LOG_FMT]; ksnprintf(buf, LOG_FMT, "setor %u", jumlah);
    catat(r, buf, (int32_t)jumlah);
    buka_satu(r);
    return BANK_OK;
}

int bank_tarik(int rek, uint32_t jumlah, int uid) {
    rekening_t *r = cari(rek);
    if (!r) return BANK_E_TIDAK_ADA;
    if (!boleh(r, uid)) return BANK_E_IZIN;
    kunci_satu(r);
    if (r->saldo < (int32_t)jumlah) { buka_satu(r); return BANK_E_SALDO; }
    r->saldo -= (int32_t)jumlah;
    char buf[LOG_FMT]; ksnprintf(buf, LOG_FMT, "tarik %u", jumlah);
    catat(r, buf, -(int32_t)jumlah);
    buka_satu(r);
    return BANK_OK;
}

int bank_transfer(int dari, int ke, uint32_t jumlah, int uid) {
    if (dari == ke) return BANK_E_SAMA;
    rekening_t *rd = cari(dari), *rk = cari(ke);
    if (!rd || !rk) return BANK_E_TIDAK_ADA;
    if (!boleh(rd, uid)) return BANK_E_IZIN;
    kunci_dua(rd, rk, 0);
    if (rd->saldo < (int32_t)jumlah) { buka_dua(rd, rk); return BANK_E_SALDO; }
    rd->saldo -= (int32_t)jumlah;
    rk->saldo += (int32_t)jumlah;
    char buf[LOG_FMT];
    ksnprintf(buf, LOG_FMT, "kirim %u ke rek%d", jumlah, ke);
    catat(rd, buf, -(int32_t)jumlah);
    ksnprintf(buf, LOG_FMT, "terima %u dari rek%d", jumlah, dari);
    catat(rk, buf, (int32_t)jumlah);
    buka_dua(rd, rk);
    return BANK_OK;
}

void bank_list(void) {
    int ada = 0;
    kprintf("NO  NAMA             SALDO    PEMILIK    KUNCI\n");
    for (int i = 0; i < BANK_MAX_REK; i++) {
        if (!slot[i].aktif) continue;
        const char *pm = auth_name(slot[i].uid);
        kprintf("%-3d %-16s %-8d %-10s %s\n",
                i, slot[i].nama, slot[i].saldo,
                pm ? pm : "?",
                kunci_aktif ? "ON" : "OFF");
        ada++;
    }
    if (!ada) kprintf("Belum ada rekening. Pakai: bank buka <nama> <saldo>\n");
}

void bank_histori(int rek) {
    rekening_t *r = cari(rek);
    if (!r) { kprintf("bank histori: rekening %d tidak ada\n", rek); return; }
    kprintf("Histori rekening %d (%s), saldo saat ini: %d\n", rek, r->nama, r->saldo);
    if (r->log_n == 0) { kprintf("Belum ada transaksi.\n"); return; }
    kprintf("NO  TRANSAKSI                DELTA\n");
    for (int j = 0; j < r->log_n; j++) {
        int i = (r->log_mulai + j) % BANK_LOG_MAX;
        int32_t dlt = r->log[i].delta;
        if (dlt >= 0) kprintf("%-3d %-24s +%d\n", j + 1, r->log[i].teks, dlt);
        else          kprintf("%-3d %-24s %d\n",   j + 1, r->log[i].teks, dlt);
    }
}

void bank_total(void) {
    int32_t total = 0; int n = 0;
    for (int i = 0; i < BANK_MAX_REK; i++) {
        if (!slot[i].aktif) continue;
        total += slot[i].saldo; n++;
    }
    kprintf("Total saldo semua rekening (%d rekening): %d koin\n", n, total);
    if (n == 0) kprintf("Tidak ada rekening aktif.\n");
}

void bank_set_kunci(int aktif) {
    kunci_aktif = aktif ? 1 : 0;
    kprintf("Mutex rekening: %s\n", kunci_aktif ? "ON (aman)" : "OFF (race condition mungkin)");
}

void bank_status_kunci(void) {
    kprintf("Mutex rekening : %s\n", kunci_aktif ? "ON" : "OFF");
    int32_t total = 0; int n = 0;
    for (int i = 0; i < BANK_MAX_REK; i++) {
        if (!slot[i].aktif) continue;
        total += slot[i].saldo; n++;
    }
    kprintf("Total saldo    : %d koin (%d rekening)\n", total, n);
}

// =====================================================================
// Pengujian konkurensi
// =====================================================================

// --- Race condition ---
// Dua thread melakukan transfer bersamaan dari rek 0 ke rek 1 dan sebaliknya.
// Tanpa mutex: saldo dibaca sebelum thread lain menulis, uang bisa "menghilang".
// Dengan mutex: total saldo sebelum dan sesudah selalu sama.

typedef struct { int dari; int ke; uint32_t jumlah; uint32_t n; } race_arg_t;
static race_arg_t race_arg[2];

static void race_worker(void *arg) {
    race_arg_t *a = arg;
    for (uint32_t i = 0; i < a->n; i++) {
        rekening_t *rd = &slot[a->dari], *rk = &slot[a->ke];
        // Tanpa mutex: baca saldo, context switch, tulis - thread lain bisa menulis di tengah
        // Dengan mutex: kunci kedua rekening sebelum baca-tulis (pakai lock ordering)
        if (kunci_aktif) {
            kunci_dua(rd, rk, 0);
        }
        int32_t tmp_d = rd->saldo;
        thread_yield();            // paksa context switch di antara baca dan tulis
        int32_t tmp_k = rk->saldo;
        if (tmp_d >= (int32_t)a->jumlah) {
            rd->saldo = tmp_d - (int32_t)a->jumlah;
            rk->saldo = tmp_k + (int32_t)a->jumlah;
        }
        if (kunci_aktif) {
            buka_dua(rd, rk);
        }
    }
}

void bank_uji_race(int pakai_kunci, uint32_t n) {
    // Siapkan dua rekening sementara
    int r0 = bank_buka("uji-A", 10000, AUTH_ROOT_UID);
    int r1 = bank_buka("uji-B", 10000, AUTH_ROOT_UID);
    if (r0 < 0 || r1 < 0) {
        kprintf("uji race: slot rekening tidak cukup\n");
        if (r0 >= 0) bank_tutup(r0, AUTH_ROOT_UID);
        if (r1 >= 0) bank_tutup(r1, AUTH_ROOT_UID);
        return;
    }
    bank_set_kunci(pakai_kunci);
    int32_t total_awal = slot[r0].saldo + slot[r1].saldo;
    kprintf("Saldo awal   : rek-%d=%d, rek-%d=%d, total=%d\n",
            r0, slot[r0].saldo, r1, slot[r1].saldo, total_awal);
    kprintf("Operasi      : 2 thread, masing-masing %u transfer bolak-balik\n", n);

    race_arg[0].dari = r0; race_arg[0].ke = r1; race_arg[0].jumlah = 100; race_arg[0].n = n;
    race_arg[1].dari = r1; race_arg[1].ke = r0; race_arg[1].jumlah = 100; race_arg[1].n = n;
    thread_t *a = thread_create("rc-bank-a", race_worker, &race_arg[0]);
    thread_t *b = thread_create("rc-bank-b", race_worker, &race_arg[1]);
    if (!a || !b) { kprintf("uji race: thread tidak tersedia\n"); goto bersih; }
    thread_join(a); thread_join(b);

    int32_t total_akhir = slot[r0].saldo + slot[r1].saldo;
    kprintf("Saldo akhir  : rek-%d=%d, rek-%d=%d, total=%d\n",
            r0, slot[r0].saldo, r1, slot[r1].saldo, total_akhir);
    int32_t hilang = total_awal - total_akhir;
    if (hilang != 0)
        kprintf("Hasil        : RACE CONDITION, %d koin hilang dari sistem\n", hilang);
    else
        kprintf("Hasil        : KONSISTEN, total saldo tetap %d\n", total_akhir);

bersih:
    bank_set_kunci(1);
    bank_tutup(r0, AUTH_ROOT_UID);
    bank_tutup(r1, AUTH_ROOT_UID);
}

// --- Mutex ---
// Satu thread menahan kunci rekening selama 200 ms.
// Thread lain mencoba mengakses rekening yang sama dan masuk status WAITING.

static int mtx_rek;
static void mtx_pemilik(void *arg) {
    (void)arg;
    mutex_lock(&slot[mtx_rek].kunci);
    kprintf("  [pemilik] memegang kunci rek-%d selama 200 ms\n", mtx_rek);
    thread_sleep(200);
    kprintf("  [pemilik] melepas kunci rek-%d\n", mtx_rek);
    mutex_unlock(&slot[mtx_rek].kunci);
}
static void mtx_penunggu(void *arg) {
    (void)arg;
    kprintf("  [penunggu] ingin mengakses rek-%d\n", mtx_rek);
    mutex_lock(&slot[mtx_rek].kunci);
    kprintf("  [penunggu] mendapat akses ke rek-%d\n", mtx_rek);
    mutex_unlock(&slot[mtx_rek].kunci);
}

void bank_uji_mutex(void) {
    mtx_rek = bank_buka("uji-mtx", 1000, AUTH_ROOT_UID);
    if (mtx_rek < 0) { kprintf("uji mutex: slot tidak cukup\n"); return; }
    thread_t *p = thread_create("mtx-p", mtx_pemilik, NULL);
    if (!p) { kprintf("uji mutex: thread tidak tersedia\n"); goto bersih; }
    thread_sleep(30);
    thread_t *w = thread_create("mtx-w", mtx_penunggu, NULL);
    if (!w) { goto bersih; }
    thread_sleep(50);
    if (w->state == TS_WAITING && w->wait_kind == WAIT_MUTEX) {
        mutex_t *m = (mutex_t *)w->wait_obj;
        kprintf("Status penunggu : %s, menunggu kunci '%s' yang dipegang %s\n",
                tstate_name(w->state), m->name,
                m->owner ? m->owner->name : "?");
        kprintf("Ketik 'ps' untuk melihat status thread secara langsung.\n");
    }
    thread_join(p); thread_join(w);
    kprintf("Hasil: penunggu hanya masuk setelah pemilik melepas kunci rekening.\n");
bersih:
    bank_tutup(mtx_rek, AUTH_ROOT_UID);
}

// --- Deadlock ---
// Thread W1: transfer dari rek 0 ke rek 1 (kunci rek0 dulu, baru rek1).
// Thread W2: transfer dari rek 1 ke rek 0 (kunci rek1 dulu, baru rek0).
// Dengan urutan terbalik keduanya saling menunggu -> deadlock.
// Solusi (fix): urutan kunci berdasarkan nomor rekening (lock ordering).

typedef struct { int dari; int ke; int terbalik; const char *nama; } dl_arg_t;
static dl_arg_t dl_arg[2];
static volatile int dl_selesai;

static void dl_worker(void *arg) {
    dl_arg_t *a = arg;
    rekening_t *rd = &slot[a->dari], *rk = &slot[a->ke];
    kunci_dua(rd, rk, a->terbalik);
    kprintf("  [%s] transfer 100 dari rek-%d ke rek-%d\n", a->nama, a->dari, a->ke);
    if (rd->saldo >= 100) { rd->saldo -= 100; rk->saldo += 100; }
    buka_dua(rd, rk);
    dl_selesai++;
    kprintf("  [%s] selesai\n", a->nama);
}

void bank_uji_deadlock(int fix) {
    int r0 = bank_buka("dl-X", 5000, AUTH_ROOT_UID);
    int r1 = bank_buka("dl-Y", 5000, AUTH_ROOT_UID);
    if (r0 < 0 || r1 < 0) {
        kprintf("uji deadlock: slot tidak cukup\n");
        if (r0 >= 0) bank_tutup(r0, AUTH_ROOT_UID);
        if (r1 >= 0) bank_tutup(r1, AUTH_ROOT_UID);
        return;
    }
    dl_selesai = 0;
    int32_t total_awal = slot[r0].saldo + slot[r1].saldo;
    dl_arg[0].dari = r0; dl_arg[0].ke = r1; dl_arg[0].nama = "W1";
    dl_arg[1].dari = r1; dl_arg[1].ke = r0; dl_arg[1].nama = "W2";
    if (fix) {
        dl_arg[0].terbalik = 0; dl_arg[1].terbalik = 0;
        kprintf("Mode    : LOCK ORDERING (kunci berdasarkan nomor rekening)\n");
        kprintf("W1 transfer rek-%d -> rek-%d, W2 transfer rek-%d -> rek-%d\n",r0,r1,r1,r0);
    } else {
        dl_arg[0].terbalik = 0; dl_arg[1].terbalik = 1;
        kprintf("Mode    : BERLAWANAN (W1: kunci rek-%d dulu, W2: kunci rek-%d dulu)\n",r0,r1);
    }
    thread_t *w1 = thread_create("dl-w1", dl_worker, &dl_arg[0]);
    thread_t *w2 = thread_create("dl-w2", dl_worker, &dl_arg[1]);
    if (!w1 || !w2) { kprintf("uji deadlock: thread tidak tersedia\n"); goto bersih; }
    thread_sleep(80);
    if (!fix && deadlock_scan(0) > 0) {
        kprintf("DEADLOCK terdeteksi: W1 memegang kunci rek-%d, menunggu kunci rek-%d (dipegang W2)\n", r0, r1);
        kprintf("                     W2 memegang kunci rek-%d, menunggu kunci rek-%d (dipegang W1)\n", r1, r0);
        kprintf("Pemulihan: W2 dihentikan sebagai korban.\n");
        thread_kill(w2->tid);
    }
    thread_join(w1); thread_join(w2);
    int32_t total_akhir = slot[r0].saldo + slot[r1].saldo;
    kprintf("Total saldo  : sebelum=%d, sesudah=%d (%s)\n",
            total_awal, total_akhir,
            total_awal == total_akhir ? "konsisten" : "TIDAK KONSISTEN");
    if (fix) kprintf("Hasil: %d dari 2 transfer selesai tanpa deadlock.\n", dl_selesai);
    else     kprintf("Hasil: %d dari 2 transfer selesai setelah pemulihan.\n", dl_selesai);
bersih:
    bank_tutup(r0, AUTH_ROOT_UID); bank_tutup(r1, AUTH_ROOT_UID);
}

// --- OOM ---
// Buka rekening terus sampai slot penuh atau kmalloc gagal.
// (Rekening memakai slot statis, bukan heap. OOM diuji lewat histori
//  yang dialokasikan dinamis saat disimpan ke berkas VFS.)
void bank_uji_oom(void) {
    int dibuka = 0;
    int slot_id[BANK_MAX_REK];
    for (int i = 0; i < BANK_MAX_REK; i++) {
        char nm[8]; ksnprintf(nm, sizeof nm, "oom%d", i);
        int r = bank_buka(nm, 100, AUTH_ROOT_UID);
        if (r == BANK_E_PENUH) break;
        if (r >= 0) { slot_id[dibuka++] = r; }
    }
    kprintf("Rekening dibuka  : %d (maks %d)\n", dibuka, BANK_MAX_REK);
    kprintf("Status           : slot penuh, permintaan baru ditolak\n");
    int r = bank_buka("gagal", 100, AUTH_ROOT_UID);
    kprintf("Buka ke-%d       : %s\n", dibuka + 1,
            r == BANK_E_PENUH ? "ditolak (PENUH), bank tetap berjalan" : "berhasil (tidak terduga)");
    for (int i = 0; i < dibuka; i++) bank_tutup(slot_id[i], AUTH_ROOT_UID);
    kprintf("Semua slot uji ditutup kembali.\n");
}
