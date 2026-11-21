// bank.h - modul bank rekening: transfer bersamaan, mutex, deadlock, race condition
#ifndef BANK_H
#define BANK_H
#include <stdint.h>

#define BANK_MAX_REK    8           // maksimal rekening
#define BANK_NAMA_MAX   16          // termasuk nol
#define BANK_LOG_MAX    32          // entri histori per rekening

// Kode hasil operasi bank
#define BANK_OK          0
#define BANK_E_TIDAK_ADA -1         // nomor rekening tidak valid
#define BANK_E_SALDO     -2         // saldo tidak cukup
#define BANK_E_IZIN      -3         // bukan pemilik dan bukan admin
#define BANK_E_PENUH     -4         // slot rekening penuh
#define BANK_E_OOM       -5         // kmalloc gagal
#define BANK_E_SAMA      -6         // transfer ke rekening yang sama

void bank_init(void);               // inisialisasi modul (dipanggil dari kmain)

// Operasi rekening (lewat CLI)
int  bank_buka(const char *nama, uint32_t saldo_awal, int uid);
int  bank_transfer(int dari, int ke, uint32_t jumlah, int uid);
int  bank_setor(int rek, uint32_t jumlah, int uid);
int  bank_tarik(int rek, uint32_t jumlah, int uid);
void bank_list(void);               // tampilkan semua rekening dan saldo
void bank_histori(int rek);         // riwayat transaksi satu rekening
void bank_total(void);              // audit: total semua saldo harus tetap sama
int  bank_tutup(int rek, int uid);  // hapus rekening, kembalikan ke pemilik

// Pengujian konkurensi (khusus root, lewat 'bank uji')
void bank_uji_race(int pakai_kunci, uint32_t n);    // dua thread transfer bersamaan
void bank_uji_mutex(void);                           // satu thread menahan kunci, lain WAITING
void bank_uji_deadlock(int fix);                     // transfer silang, deadlock atau lock ordering
void bank_uji_oom(void);                             // buka rekening sampai heap penuh
void bank_status_kunci(void);                        // tampilkan mode kunci saat ini
void bank_set_kunci(int aktif);                      // nyalakan/matikan mutex rekening
#endif
