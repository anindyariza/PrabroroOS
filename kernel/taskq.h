// taskq.h - antrean tugas EDF; setiap tugas dijalankan sebagai thread sendiri
#ifndef TASKQ_H
#define TASKQ_H
#include <stdint.h>

#define TQ_MATKUL_MAX  24          // termasuk byte nol
#define TQ_KET_MAX     96
#define TQ_MAX_TUGAS   24          // batas tugas aktif (satu thread per tugas)

// --- Notifikasi jatuh tempo ---
#define TQ_MAX_NOTIF   32          // batas notifikasi yang disimpan
#define TQ_NOTIF_BARU  0           // belum diakui pengguna
#define TQ_NOTIF_ACK   1           // sudah diakui (dismiss)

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

// --- Operasi antrean tugas ---
void taskq_init(void);
int  taskq_add(const char *matkul, uint32_t hari, uint32_t jam, uint32_t menit,
               const char *ket, int uid);
// Versi dengan deadline absolut (tick) — untuk batch agar semua tugas mulai dari tick yang sama
int  taskq_add_at(const char *matkul, uint32_t deadline_tick,
                  const char *ket, int uid);
int  taskq_finish(uint32_t nomor_urut, int uid);
int  taskq_edit(uint32_t nomor_urut, const char *ket, int uid);
void taskq_list(void);
int  taskq_count(void);
int  taskq_owns_tid(int tid);
int  taskq_serialize(char *buf, uint32_t max);
int  taskq_load(const char *data, uint32_t len, int uid, int *gagal);

// Dipanggil dari shell loop — cek dan hapus banner yang sudah 10 detik
void taskq_check_clear(void);

// --- API Notifikasi ---
int  taskq_notif_pending(void);
void taskq_notif_list(int uid);
int  taskq_notif_ack(uint32_t nomor, int uid);

#endif
