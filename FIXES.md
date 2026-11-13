# Catatan Perbaikan PrabroroOS

## Perubahan utama

1. **Trace dan `ps`**
   - Trace sekarang mencatat nomor event dan tick saat transisi status terjadi.
   - State thread diubah sebelum event dicetak.
   - `ps` adalah snapshot kondisi saat ini, bukan salinan histori trace.
   - `ps all` menampilkan 32 slot, termasuk `UNUSED`; kolom `AKTIF` menandai `ON` atau `OFF` dan kolom tunggu menunjukkan sumber WAITING.

2. **Antrean thread dan sinkronisasi**
   - `qnext` khusus untuk antrean READY scheduler.
   - `wqnext` khusus untuk antrean tunggu mutex/semaphore.
   - Thread yang selesai normal maupun dihentikan paksa melepaskan mutex miliknya dan membangunkan waiter.

3. **Sinkronisasi memori dan deadlock**
   - Race test menggunakan counter di shared memory yang dialokasikan dari heap.
   - Mode tanpa lock memaksa interleaving pada operasi read-modify-write agar lost update dapat direproduksi.
   - Mutex/semaphore harus menghasilkan counter tepat.
   - Demo deadlock mengalokasikan dua objek heap; M1 dan M2 masing-masing melindungi satu objek. Worker menulis objek tersebut saat memegang mutex.
   - Saat deadlock, perintah menampilkan status WAITING, isi kedua objek, dan statistik heap. Recovery dengan `thread_kill` melepas mutex korban agar worker lain dapat melanjutkan. Objek heap kemudian dibebaskan.
   - Metadata allocator dilindungi critical section `irq_save`/`irq_restore`; `heap_check` juga memeriksa rantai blok di dalam critical section.

4. **Pengujian langsung dari shell**
   - `synctest`: race tanpa lock, mutex, semaphore, dan pembersihan mutex saat thread exit.
   - `selftest`: uji thread/scheduler, sinkronisasi, deadlock/recovery, lock ordering, dan heap.
   - `threads`, `memtest`, `fstest`, dan `acltest` tetap tersedia sebagai uji per subsistem.

## Verifikasi yang dijalankan

- `make`: berhasil; menghasilkan `build/prabroro.img` (1.44 MB) dan kernel x86 32-bit.
- `make test`: 10.161 pengecekan, 0 gagal.
- `make test-console`: lulus (auto-wrap 165 karakter dan Backspace lintas baris).
- `make test-kbd`: lulus.
- `make test-boot`: lulus.
- Program simulator `tests/shell_sim.c`: berhasil dikompilasi sebagai ELF 32-bit, tetapi tidak dapat dijalankan karena runtime ELF 32-bit tidak tersedia di lingkungan ini.
- Eksekusi QEMU belum dapat dilakukan di lingkungan build ini karena `qemu-system-i386` tidak terpasang.


## Perubahan lanjutan

- Konsol otomatis melanjutkan teks ke baris berikutnya setelah 80 kolom. Backspace juga dapat kembali ke karakter di ujung baris sebelumnya setelah terjadi auto-wrap.
- Sistem berkas kini hanya menerima nama dengan ekstensi `.txt` (huruf kecil). Pemeriksaan diterapkan pada operasi create, write, read, delete, stat, chmod, dan chown di lapisan VFS. Ekstensi yang tidak didukung menghasilkan kode error khusus `VFS_EEXT`.
- Uji konsol mencakup teks 165 karakter dan backspace pada batas baris; uji VFS mencakup penolakan `.pdf`, `.md`, `.png`, `.TXT`, dan nama tanpa ekstensi yang sesuai.

## Perbaikan lanjutan 2

Kali ini OS dijalankan sungguhan di QEMU (boot, shell, semua perintah, `reboot`, `halt`), bukan hanya lewat simulator. Temuannya:

1. **Gagal boot sebagai disket (`boot/boot.S`)**
   - Bootloader hanya memakai INT 13h `AH=42h` (LBA). BIOS disket tidak punya fungsi itu, jadi image 1,44 MB yang dipasang sebagai floppy (`qemu -fda`, VirtualBox, VMware, Bochs) berhenti di "GAGAL membaca disk!". Sebagai disk keras (IDE, SATA, virtio, SCSI) sebelumnya sudah normal.
   - Jika nomor disk `< 0x80`, bootloader kini membaca lewat CHS (`AH=02h`, 18 sektor x 2 kepala). Satu putaran tidak melewati ujung track, sisa kernel, atau batas DMA 64 KB; pembacaan yang gagal diulang sampai 8 kali dengan reset pengendali. Jalur LBA untuk disk keras tidak diubah.
   - Sektor boot tetap 512 byte (sisa 85 byte).

2. **Keluaran lebih lebar dari 80 kolom**
   - Baris yang melewati kolom 80 terpotong di tengah kata dan merusak tabel. Yang paling terlihat: `about` (koma dan kata `user.` jatuh sendirian di baris baru), baris `ps` untuk thread selesai (85 kolom), tabel `acltest` (89 kolom), siklus deadlock (95 kolom), baris `[MEM]` (109 kolom), serta beberapa pesan penggunaan dan galat.
   - Semua dirapikan ke maksimal 79 kolom: `ps` menampilkan `exit=0, stack bebas`, siklus deadlock dicetak satu sisi per baris, baris `[MEM]` dipecah dua, dan pesan panjang diberi baris lanjutan. Pemindaian semua perintah di QEMU menemukan 0 baris dengan lebar 80 kolom atau lebih.

3. **Baris kosong palsu setelah baris selebar 80 kolom (`kernel/console.c`)**
   - Setelah karakter ke-80, kursor sudah pindah ke baris berikutnya (auto-wrap). Enter lalu turun satu baris lagi, sehingga muncul baris kosong antara perintah dan hasilnya (dan satu scroll ekstra di baris paling bawah). Kini Enter tepat setelah auto-wrap tidak turun lagi.

### Verifikasi

- `make test`: 10.161 pengecekan, 0 gagal. `make test-console` (ditambah 5 pengecekan baru; semuanya gagal pada kode lama), `make test-kbd`, `make test-boot`: lulus.
- `make sim` dan `make test-shell`: berjalan di lingkungan ini (ELF 32-bit) dan lulus.
- QEMU: boot dan shell normal lewat IDE, SATA, virtio, SCSI, dan `-fda`. `selftest`, `synctest`, `deadlock`, `memtest`, `fstest`, `acltest`, manajemen pengguna, scrollback, Caps Lock, `reboot`, dan `halt` semuanya berjalan.
- `make test-bootloader` (baru): kernel tiruan 1 sampai 700 sektor (sampai 5 batas 64 KB terlewati) dibaca lewat jalur disket dan disk keras, isi memori identik byte demi byte. Dengan bootloader lama, semua kasus disket gagal.

