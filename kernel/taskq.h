// taskq.h - antrean tugas EDF; setiap tugas dijalankan sebagai thread sendiri
#ifndef TASKQ_H
#define TASKQ_H
#include <stdint.h>

#define TQ_MATKUL_MAX  24          // termasuk byte nol
#define TQ_KET_MAX     96
#define TQ_MAX_TUGAS   24          // batas tugas aktif (satu thread per tugas)
#define TQ_UJI_MAKS    1000        // batas jumlah tugas uji per thread

// Kode hasil operasi antrean
#define TQ_OK           0
#define TQ_E_KOSONG    -1          // mata kuliah atau keterangan kosong
#define TQ_E_PANJANG   -2          // teks melebihi batas
#define TQ_E_WAKTU     -3          // hari/jam/menit tidak valid atau total 0
#define TQ_E_OOM       -4          // kmalloc gagal (Out of Memory)
#define TQ_E_TIDAK_ADA -5          // nomor urut tidak ada di antrean
#define TQ_E_IZIN      -6          // bukan pemilik tugas dan bukan root
#define TQ_E_PENUH     -7          // sudah ada TQ_MAX_TUGAS tugas aktif
#define TQ_E_THREAD    -8          // thread tugas tidak bisa dibuat
#define TQ_E_FORMAT    -9          // karakter '|' tidak diizinkan

void taskq_init(void);
int  taskq_add(const char *matkul, uint32_t hari, uint32_t jam, uint32_t menit, const char *ket, int uid);
int  taskq_finish(uint32_t nomor_urut, int uid);
int  taskq_edit(uint32_t nomor_urut, const char *ket, int uid);
void taskq_list(void);
int  taskq_count(void);
int  taskq_owns_tid(int tid);                  // 1 jika tid adalah thread sebuah tugas
int  taskq_serialize(char *buf, uint32_t max); // antrean ke teks "matkul|menit|ket" per baris
int  taskq_load(const char *data, uint32_t len, int uid, int *gagal);

// Pengaturan dan status (khusus root, lewat perintah 'antrean')
void taskq_status(void);
void taskq_set_kunci(int aktif);               // 1 = kunci penghitung ON, 0 = OFF
void taskq_set_urutan(int terbalik);           // 0 = daftar lalu penghitung, 1 = terbalik
void taskq_uji_race(uint32_t n);               // dua thread membuat n tugas uji
void taskq_uji_mutex(void);                    // pemilik menahan kunci, penunggu WAITING
void taskq_uji_deadlock(void);                 // dua operasi bertingkat, urutan sesuai pengaturan
void taskq_uji_oom(void);                      // alokasi sampai heap penuh, lalu dibebaskan
#endif
