// taskq.h - antrean tugas dinamis berurutan EDF (Earliest Deadline First)
#ifndef TASKQ_H
#define TASKQ_H
#include <stdint.h>

#define TQ_MATKUL_MAX 24          // termasuk byte nol
#define TQ_KET_MAX    96

// Kode hasil taskq_add dan taskq_finish
#define TQ_OK          0
#define TQ_E_KOSONG   -1          // mata kuliah atau keterangan kosong
#define TQ_E_PANJANG  -2          // teks melebihi batas
#define TQ_E_WAKTU    -3          // hari/jam/menit tidak valid atau total 0
#define TQ_E_OOM      -4          // kmalloc gagal (Out of Memory)
#define TQ_E_TIDAK_ADA -5         // nomor urut tidak ada di antrean

void     taskq_init(void);        // buat thread penghitung mundur (dipanggil dari kmain)
int      taskq_add(const char *matkul, uint32_t hari, uint32_t jam, uint32_t menit, const char *ket);
int      taskq_finish(uint32_t nomor_urut);
void     taskq_list(void);        // cetak seluruh antrean (semua antrean)
int      taskq_count(void);       // jumlah tugas aktif
int      taskq_tid(void);         // tid thread penghitung mundur (dilindungi dari kill)
#endif
