# PrabroroOS

Mini OS x86 32-bit buatan Kelompok A5 SO, ditulis dengan C dan GNU Assembly. OS ini punya
bootloader, kernel, dan shell (CLI) sendiri tanpa libc, dan dijalankan di QEMU.

PrabroroOS difokuskan pada satu aplikasi: **antrean tugas kuliah**. Setiap tugas adalah
sebuah thread yang menghitung mundur sampai deadline-nya, dan semua komponen kernel
(thread, penjadwal, mutex, heap, berkas, hak akses) dipakai lewat fitur antrean itu.

## Fitur

| Komponen | Yang ada di PrabroroOS | Coba dengan |
|---|---|---|
| CLI | Shell dengan 38 perintah dalam 6 kelompok, bantuan per kelompok dan per perintah | `help` |
| Thread dan status | Maks 32 thread, status NEW, READY, RUNNING, WAITING, TERMINATED | `ps`, `trace on` |
| Penjadwal | Round Robin preemptive, jatah 5 ms, perpindahan konteks nyata | `sched` |
| Mutex dan race condition | Mutex dengan pemilik dan antrean FIFO, demo lost update | `demo race none`, `demo race mutex` |
| Deadlock | Deteksi siklus saling menunggu, pemulihan, dan pencegahan lock ordering | `demo deadlock`, `demo deadlock fix` |
| Memori | Heap 2 MiB, `kmalloc`/`kfree`, aman saat memori habis (OOM) | `memori`, `malloc`, `free`, `memmap` |
| Berkas | RAMDisk 128 KB di balik VFS, operasi CRUD | `simpan`, `lihat`, `muat`, `hapus`, `ls`, `stat` |
| Hak akses | Pengguna dengan login, izin berkas `rwx`, kepemilikan tugas (belum ada ring 3) | `su`, `chmod`, `chown` |
| Antrean tugas EDF | Tugas dengan deadline terdekat ada di urutan 1, notifikasi saat waktu habis | `tambah`, `semua antrean` |
| Boot | Bootloader 512 byte, logo ASCII saat boot | `make run` |

## Cara menjalankan

Pakai QEMU dan file `build/prabroro.img`.

Linux / macOS:

    qemu-system-i386 -drive format=raw,file=build/prabroro.img -m 64

Windows (PowerShell), dari folder proyek:

    cd build
    & "C:\Program Files\qemu\qemu-system-i386.exe" -drive format=raw,file=prabroro.img -m 64 -display gtk,zoom-to-fit=on

Image berukuran 1,44 MB, jadi bisa juga dipasang sebagai disket di VirtualBox, VMware,
atau Bochs. Di QEMU: `qemu-system-i386 -fda build/prabroro.img -m 64` (atau `make run-floppy`).

Dari `make`:

| Perintah | Fungsi |
|---|---|
| `make run` | QEMU dengan jendela, serial diarahkan ke terminal |
| `make run-serial` | QEMU tanpa jendela, lewat terminal (keluar: Ctrl+A lalu X) |
| `make run-floppy` | QEMU dengan image dipasang sebagai disket |

Di dalam OS, `halt` mematikan QEMU dan `reboot` memulai ulang (keduanya hanya untuk root).

## Cara membangun ulang

Butuh Linux (atau WSL) dengan gcc, make, dan qemu:

    sudo apt install build-essential gcc-multilib qemu-system-x86
    make
    make run

Hasil build ada di `build/`: `boot.bin`, `kernel.elf`, `kernel.bin`, dan `prabroro.img`.
Kernel dikompilasi 32-bit tanpa libc, tanpa PIE, tanpa stack protector, dan tanpa
instruksi SSE/MMX (`-ffreestanding`). Jumlah sektor kernel dihitung otomatis oleh
Makefile dan dimasukkan ke bootloader. `make clean` menghapus hasil build.

## Contoh pemakaian

    tambah Algoritma 0 0 2 Tugas bab sorting    # matkul, hari, jam, menit, lalu keterangan
    tambah Basdat 0 0 1 Latihan ER
    semua antrean                                # urut deadline terdekat
    ps                                           # tiap tugas adalah thread tgsN (WAITING)
    ubah 1 Latihan ER dan normalisasi            # ubah keterangan (pemilik atau root)
    simpan antrean.txt                           # tulis antrean ke berkas
    lihat antrean.txt                            # baca berkas
    memori                                       # statistik heap
    selesai 1                                    # hentikan tugas nomor urut 1

Contoh keluaran `semua antrean`:

    NO  MATKUL           SISA         PEMILIK  STATUS   KETERANGAN
    --- ---------------- ------------ -------- -------- --------------------
    1   Basdat           0h0j1m       root     WAITING  Latihan ER
    2   Algoritma        0h0j2m       root     WAITING  Tugas bab sorting
    2 tugas aktif (urut EDF: deadline terdekat lebih dulu)

Isi `antrean.txt` setelah `simpan` (format per baris: `matkul|sisa_menit|keterangan`):

    Basdat|1|Latihan ER dan normalisasi
    Algoritma|2|Tugas bab sorting

## Pengguna

| Nama    | Password |
|---------|----------|
| root    | root123  |
| prabowo | prabowo  |
| teddy   | teddy    |

OS selalu mulai sebagai root. Pindah pengguna dengan `su <nama>`: root tidak perlu
memasukkan password, pengguna lain wajib. Prompt root berwarna merah dan berakhiran `#`,
pengguna biasa berwarna hijau dan berakhiran `$`.

Pengguna yang ditambah dengan `adduser` dan semua berkas hanya ada di RAM, jadi kembali
ke keadaan awal setelah reboot.

## Daftar perintah

Ketik `help` untuk ringkasan, `help <kelompok>` untuk rincian satu kelompok, atau
`help <perintah>`. Tanda `*` berarti perintah khusus root.

**umum**

| Perintah | Fungsi |
|---|---|
| `help [kelompok\|perintah]` | Bantuan |
| `about` | Tentang PrabroroOS |
| `clear` | Bersihkan layar |
| `echo <teks>` | Cetak teks |
| `uptime` | Waktu sejak boot, plus status sinkronisasi jam ke RTC |

**tugas**

| Perintah | Fungsi |
|---|---|
| `tambah <matkul> <hari> <jam> <menit> <keterangan>` | Tambah satu tugas |
| `batch` | Input banyak tugas sekaligus (interaktif, maks 16) |
| `semua antrean` | Daftar tugas aktif, urut deadline |
| `selesai <nomor urut>` | Hentikan tugas (pemilik atau root) |
| `ubah <nomor urut> <keterangan>` | Ubah keterangan (pemilik atau root) |
| `notif [semua]` | Lihat notifikasi tugas yang sudah jatuh tempo |
| `notif akui <nomor tugas>\|semua` | Akui notifikasi |
| `accept task <nomor tugas>` / `accept all task` | Sama seperti `notif akui` |
| `ps [all]` | Tabel thread; `all` juga menampilkan slot kosong |

**berkas**

| Perintah | Fungsi |
|---|---|
| `simpan <nama.txt>` | Tulis antrean aktif ke berkas (membuat jika belum ada) |
| `muat <nama.txt>` | Baca berkas dan tambahkan tugasnya ke antrean |
| `lihat <nama.txt>` | Tampilkan isi berkas |
| `hapus <nama.txt>` | Hapus berkas (pemilik atau root) |

**memori**

| Perintah | Fungsi |
|---|---|
| `memori` | Statistik heap lengkap dengan progress bar |
| `malloc <byte>` | Alokasikan memori ke salah satu dari 16 slot |
| `free <id slot>` | Bebaskan memori satu slot |
| `memmap [all]` | Peta blok heap |

**user**

| Perintah | Fungsi |
|---|---|
| `whoami` | Pengguna aktif |
| `users` | Daftar pengguna |
| `su [nama]` | Ganti pengguna |
| `adduser* <nama> [password]` | Tambah pengguna |
| `deluser* <nama>` | Hapus pengguna |
| `rename* <lama> <baru>` | Ganti nama pengguna |
| `passwd [nama]` | Ganti password |

**sistem**

| Perintah | Fungsi |
|---|---|
| `reboot*`, `halt*` | Mulai ulang, matikan |
| `demo race [none\|mutex] [n]` | Demo race condition |
| `demo deadlock [fix]` | Demo deadlock, atau pencegahannya dengan `fix` |
| `sched` | Info penjadwal, jumlah context switch, tabel thread |
| `trace on\|off` | Tampilkan perubahan status thread |
| `kill* <tid>` | Hentikan thread (bukan thread tugas) |
| `ls` | Daftar berkas |
| `stat <nama.txt>` | Rincian berkas |
| `chmod <OG> <nama.txt>` | Ubah izin (pemilik atau root) |
| `chown* <user> <nama.txt>` | Ganti pemilik berkas |

Satu baris maksimal 159 karakter dan dipecah menjadi maksimal 8 kata. Teks keterangan
pada `tambah` dan `ubah` diambil dari sisa baris, jadi boleh lebih dari satu kata.

## Antrean tugas (EDF)

Gambaran singkat: antrean ini seperti daftar tugas di papan tulis yang selalu diurutkan
dari deadline paling dekat, dan setiap tugas punya "alarm" sendiri (thread) yang berbunyi
saat waktunya habis.

- `tambah` wajib mengisi mata kuliah (satu kata, pakai `_` untuk spasi, maks 23 karakter),
  waktu `hari jam menit` (jam 0-23, menit 0-59, total 1 menit sampai 24 hari), dan
  keterangan (maks 95 karakter). Karakter `|` tidak boleh dipakai. Jika ada yang kosong
  atau tidak valid, tugas tidak masuk antrean.
- Batas 24 tugas aktif, satu thread per tugas (diberi nama `tgsN`).
- Antrean diurutkan EDF: deadline terdekat di nomor urut 1. `selesai` dan `ubah` memakai
  nomor urut ini, jadi nomornya bergeser saat ada tugas yang selesai atau masuk.
- Tiap thread tugas bangun setiap 100 ms untuk memeriksa sisa waktu. Waktu sisa
  dibulatkan ke atas per menit, sehingga `0h0j0m` hanya muncul saat tugas habis.
- `batch` menerima banyak baris `<matkul> <hari> <jam> <menit> <keterangan>` (akhiri dengan
  `selesai` atau baris kosong). Timer baru mulai setelah semua baris diinput, dengan satu
  titik nol yang sama, jadi tugas dengan durasi sama habis bersamaan.
- Saat waktu habis, tugas dilepas dari antrean, memorinya dibebaskan, threadnya berakhir
  (TERMINATED), dan muncul banner merah "WAKTU HABIS" berisi mata kuliah dan keterangan.
  Tugas yang deadline-nya berselisih paling lama 2 detik digabung dalam satu banner.
- Tiap tugas yang habis menambah satu notifikasi (penyangga 32 notifikasi, yang terlama
  tertimpa). Notifikasi dilihat dengan `notif`: pengguna biasa hanya melihat miliknya,
  root melihat semuanya. Notifikasi diakui dengan `accept task <nomor tugas>` atau
  `accept all task`. **Nomor tugas** adalah nomor serial yang tidak pernah dipakai ulang
  (sama dengan angka di nama thread `tgsN` pada `ps`), berbeda dengan nomor urut antrean.
- Setiap tugas menyimpan uid pembuatnya. Mengubah atau menyelesaikan tugas milik orang
  lain ditolak dan dicatat dengan pesan `[AKSES DITOLAK]`, kecuali oleh root.
  `kill` pada thread tugas juga ditolak; gunakan `selesai`.
- `simpan` menulis tugas yang masih aktif ke berkas dengan sisa waktu dalam menit. `muat`
  menambahkan isi berkas ke antrean (tidak mengganti), jadi memuat berkas yang sama dua
  kali menggandakan tugas. Baris yang tidak valid dilewati dan dihitung.
- Jam sistem mengikuti RTC (CMOS) per detik, dan timer hanya mengisi sub-detik. Hitung
  mundur tetap sesuai waktu nyata walau emulator sedang lambat, dengan akurasi sekitar
  satu detik dan jam tidak pernah mundur. `uptime` menampilkan selisih timer terhadap RTC.
- Jika memori habis, `tambah` ditolak dengan pesan `OUT OF MEMORY` (atau "thread tugas
  tidak tersedia" jika yang habis adalah memori untuk stack thread), dan kernel tetap
  berjalan.

## Demo race condition dan deadlock

Dua demo ini berdiri sendiri dan tidak memakai data antrean.

    demo race none 1000     # dua thread, masing-masing menaikkan counter 1000 kali, tanpa mutex
    demo race mutex 1000    # sama, tetapi dengan mutex
    demo deadlock           # W1 mengambil A lalu B, W2 mengambil B lalu A
    demo deadlock fix       # keduanya mengambil A lalu B (lock ordering)

`n` bernilai 1 sampai 100000 (default 1000). Tanpa mutex, hasil akhir counter lebih kecil
dari 2n karena ada kenaikan yang hilang (lost update). Dengan mutex, hasilnya tepat 2n.
Pada `demo deadlock`, kernel mencetak siklus saling menunggu, menghentikan W2 sebagai
korban, lalu W1 bisa selesai. Pada `demo deadlock fix`, keduanya selesai tanpa deadlock.

## Cara kerja OS

### Alur boot

1. BIOS memuat sektor pertama disk (bootloader, 512 byte) ke `0x7C00`.
2. Bootloader (`boot/boot.S`, 16-bit) mencetak "PrabroroOS bootloader: memuat kernel...",
   lalu membaca kernel mulai sektor 1 ke `0x10000` lewat BIOS INT 13h. Ada dua jalur baca,
   dipilih dari nomor disk yang diberikan BIOS (`DL`):
   - Disk keras, SATA, USB, virtio (`DL >= 0x80`): LBA lewat INT 13h `AH=42h`, maks 32
     sektor per putaran.
   - Disket (`DL < 0x80`): CHS lewat INT 13h `AH=02h`, geometri 18 sektor x 2 kepala.
     Satu putaran tidak melewati ujung track, sisa kernel, maupun batas DMA 64 KB, dan
     pembacaan yang gagal diulang sampai 8 kali.

   Jika disk gagal dibaca, muncul "GAGAL membaca disk!" lalu CPU berhenti.
3. Bootloader membuka jalur A20 (port `0x92`), memuat GDT sementara, menyalakan bit PE di
   `CR0`, lalu lompat ke kode 32-bit. Stack diletakkan di `0x90000`, lalu lompat ke `0x10000`.
4. `kernel/entry.S` memuat GDT kernel (datar 4 GB, kode dan data ring 0), mengatur segmen
   dan stack, menolkan `.bss`, lalu memanggil `kmain`.
5. `kmain` (`kernel/kernel.c`) menyalakan komponen berurutan: konsol, logo, IDT dan PIC,
   heap, penjadwal, timer dan keyboard, sistem berkas, daftar pengguna, antrean tugas,
   lalu mengizinkan interupsi (`sti`) dan masuk ke shell.

Image disk 1,44 MB (2880 sektor): sektor 0 berisi bootloader, sektor 1 dan seterusnya
berisi kernel.

### Peta memori

    0x00007C00            bootloader (dimuat BIOS)
    0x00010000            kernel: kode, data, bss (urutan diatur kernel/linker.ld)
    0x00070000-0x00090000 stack utama (dipakai shell), tumbuh turun dari 0x90000
    0x000B8000            memori layar teks VGA 80 x 25
    0x00400000-0x005FFFFF heap kernel 2 MiB (kmalloc)

Kernel harus selesai sebelum `0x70000`. Jika membesar sampai menabrak stack, `make`
gagal dengan pesan "Kernel terlalu besar" (diperiksa `ASSERT` di linker script). Stack
thread lain (8 KB per thread) diambil dari heap.

Port perangkat keras yang dipakai: `0x20`/`0xA0` (PIC), `0x40`/`0x43` (timer PIT),
`0x60`/`0x64` (keyboard), `0x70`/`0x71` (RTC), `0x3F8` (serial COM1), `0x3D4`/`0x3D5`
(kursor VGA).

### Interupsi dan error CPU

- IDT berisi 48 entri: vektor 0-31 untuk error CPU dan 32-47 untuk IRQ.
- PIC dipetakan ulang agar IRQ 0-15 menjadi vektor 32-47. Hanya IRQ0 (timer) dan IRQ1
  (keyboard) yang diaktifkan.
- Timer PIT diatur 1000 Hz, jadi 1 tick = 1 ms.
- Alur interupsi: stub `isrN` di `isr.S` menyimpan register (`pusha`), memanggil
  `isr_handler` (C), yang meneruskan ke fungsi terdaftar lewat `irq_install`. EOI ke PIC
  dikirim sebelum handler dipanggil, karena handler timer bisa memindahkan CPU ke thread
  lain di tengah jalan.
- Error CPU (divide error, page fault, general protection fault, dan sebagainya) berakhir
  di layar "KERNEL PANIC" (teks putih di latar merah) berisi nomor dan nama error, EIP, CS,
  EFLAGS, CR2, dan register umum, lalu sistem berhenti. `panic()` juga dipakai untuk
  kondisi yang tidak seharusnya terjadi di kernel.
- Bagian yang tidak boleh terpotong (antrian thread, heap, mutex) dilindungi
  `irq_save()` dan `irq_restore()`: interupsi dimatikan sebentar, lalu keadaannya dikembalikan.

### Thread dan penjadwal

Gambaran singkat: satu kasir (CPU) melayani banyak antrean pelanggan (thread) secara
bergiliran, masing-masing paling lama 5 ms, lalu pindah ke pelanggan berikutnya.

- Maksimal 32 thread (termasuk idle dan shell), tiap thread punya stack 8 KB dari heap.
- Thread tid 0 adalah idle (menjalankan `hlt` sampai ada interupsi). Thread tid 1 adalah
  shell, yang berjalan di stack utama. Thread baru dimulai dari tid 2 dan nomornya tidak
  dipakai ulang.
- Status dan perpindahannya:

        NEW -> READY            thread dibuat dan masuk antrian
        READY -> RUNNING        dipilih penjadwal
        RUNNING -> READY        jatah waktu habis, atau thread_yield
        RUNNING -> WAITING      sleep, join, menunggu mutex
        WAITING -> READY        sleep selesai, thread yang ditunggu selesai, kunci dilepas
        RUNNING/lainnya -> TERMINATED   fungsi thread selesai, atau di-kill

- Penjadwal Round Robin preemptive dengan satu antrian FIFO untuk thread READY. Jatah
  waktu (quantum) 5 tick = 5 ms. Tiap tick timer: waktu sistem bertambah, thread yang
  tidur dan waktunya tiba dibangunkan, jatah thread berjalan dikurangi, dan jika habis
  serta ada thread lain yang siap, CPU dipindahkan. Jika tidak ada thread lain, jatah
  diisi ulang. Thread idle langsung digantikan begitu ada thread yang siap.
- Perpindahan thread (`switch_context` di `isr.S`) menyimpan ebp, ebx, esi, edi lalu
  menukar stack. Karena perpindahan bisa terjadi di dalam handler timer, tiap thread
  menyimpan frame interupsinya di stack sendiri. Thread baru mulai dari `thread_entry`,
  yang menyalakan interupsi, menjalankan fungsi thread, lalu memanggil `thread_exit`.
- Operasi yang tersedia: `thread_create`, `thread_exit`, `thread_yield`, `thread_sleep`,
  `thread_join`, dan `thread_kill`. Thread yang selesai normal maupun di-kill melepas
  semua mutex miliknya dan membangunkan yang menunggu. Thread idle, shell, dan thread
  yang sedang berjalan tidak bisa di-kill.
- Stack thread yang sudah TERMINATED dibebaskan oleh `thread_reap` (dipanggil tiap putaran
  shell) atau saat slotnya dipakai ulang.
- `trace on` mencatat transisi status sebagai riwayat berurutan dengan nomor dan tick
  (thread idle dan thread tugas `tgsN` tidak ditampilkan karena terlalu sering berubah).
  `ps` adalah snapshot keadaan saat ini, jadi tidak harus sama dengan baris trace yang
  lebih lama. Kolom AKTIF membedakan thread ON (NEW/READY/RUNNING/WAITING) dan OFF
  (TERMINATED/UNUSED), dan kolom terakhir menjelaskan sumber yang ditunggu (sleep, join,
  atau mutex beserta pemiliknya).

### Mutex dan deteksi deadlock

Gambaran singkat: mutex seperti kunci kamar mandi. Yang memegang kunci boleh masuk, yang
lain menunggu di depan pintu tanpa memakai CPU. Deadlock terjadi saat dua orang masing-masing
memegang satu kunci dan saling menunggu kunci yang lain.

- Mutex punya satu pemilik, dan thread lain antre FIFO dalam status WAITING. Fungsinya
  `mutex_lock`, `mutex_trylock`, dan `mutex_unlock`. Unlock oleh thread yang bukan pemilik
  ditolak dengan peringatan.
- Semua mutex tercatat di registry (maks 16) agar bisa dilepas otomatis saat pemiliknya
  selesai atau di-kill. Tautan antrean READY (`qnext`) dipisahkan dari tautan antrean
  tunggu mutex (`wqnext`) supaya satu thread tidak merusak dua antrean.
- Antrean tugas memakai tiga mutex: `daftar` (daftar tugas), `notif` (penyangga
  notifikasi), dan `clear` (daftar banner). Tanpa mutex, thread tugas dan shell bisa
  mengubah daftar yang sama di waktu bersamaan.
- Deteksi deadlock: `find_cycle` menelusuri rantai "thread menunggu mutex milik siapa".
  Jika rantai kembali ke thread awal, terjadi siklus. Pemeriksaan dilakukan setiap kali
  sebuah thread akan menunggu mutex (peringatan langsung dicetak) dan oleh `deadlock_scan`
  untuk semua thread. Pemulihannya dengan menghentikan salah satu thread korban, dan
  pencegahannya dengan urutan pengambilan kunci yang sama di semua thread.
- Mutex dipilih (tanpa semaphore) karena punya pemilik, sehingga kernel bisa melacak
  siapa menunggu siapa, melepas kunci otomatis saat pemilik di-kill, dan memberi
  peringatan jika di-unlock oleh yang bukan pemilik.
- `irq_save` saja tidak cukup untuk melindungi data bersama: cara itu hanya cocok untuk
  bagian sangat singkat di kernel, karena selama interupsi mati timer dan keyboard tidak
  dilayani.

### Alokator memori (heap)

Gambaran singkat: heap seperti rak berlaci. `kmalloc` mencari laci kosong pertama yang
cukup besar, dan `kfree` mengembalikan laci itu sambil menyatukan laci kosong yang
bersebelahan.

- Heap kernel 2 MiB di `0x400000`, dikelola first-fit. Alokasi dibulatkan ke kelipatan 8 byte.
- Tiap blok punya header 16 byte (penanda magic, ukuran, dan penunjuk ke blok sebelum dan
  sesudahnya). Penanda membedakan blok terpakai dan bebas, sekaligus mendeteksi kerusakan.
- Blok yang terlalu besar dipecah (sisa harus cukup untuk header ditambah 16 byte). Saat
  `kfree`, blok bebas yang bertetangga digabung agar heap tidak terpecah-pecah.
- Metadata allocator dilindungi `irq_save`/`irq_restore` sehingga atomik terhadap
  preemption timer pada satu CPU. Isi payload yang dipakai bersama beberapa thread tetap
  harus dilindungi mutex.
- Aman saat memori habis: `kmalloc` mengembalikan `NULL` dan kernel tetap berjalan.
  `kfree` hanya menerima alamat awal payload dari blok yang valid, menolak pointer interior
  atau di luar heap, dan mendeteksi double free.
- `heap_check` memeriksa keutuhan seluruh rantai blok. `memori` menampilkan statistik
  (total, terpakai, tersedia, persentase, jumlah alokasi, kegagalan OOM, integritas),
  `memmap` menampilkan peta blok, dan `malloc`/`free` mengalokasikan memori manual ke
  16 slot untuk dicoba.

### Sistem berkas

Gambaran singkat: VFS seperti resepsionis yang memeriksa nama dan izin lebih dulu sebelum
meneruskan permintaan ke gudang (RAMFS).

- RAMFS: maksimal 32 berkas, 256 blok x 512 byte (128 KB), tiap berkas maks 16 blok
  (8 KB). Pemakaian blok dicatat dengan bitmap. Tidak ada direktori. Waktu ubah dicatat
  dalam tick. VFS memakai tabel fungsi sehingga penyimpanan lain bisa dipasang.
- Nama berkas wajib berakhiran `.txt` (huruf kecil), tanpa spasi dan tanpa `/`, maksimum 23
  karakter termasuk ekstensi. Ekstensi lain ditolak.
- Izin ditulis dua digit `OG` (O = pemilik, G = pengguna lain) dengan r=4, w=2, x=1.
  Berkas baru berizin `64` (rw-r--). Baca butuh izin r, tulis butuh w. Hapus dan `chmod`
  hanya untuk pemilik atau root, `chown` hanya untuk root, dan root melewati semua
  pemeriksaan. Bit x disimpan tetapi belum ada program yang dieksekusi.
- Penulisan memeriksa ruang lebih dulu, sehingga isi lama tidak rusak jika penulisan gagal.
- Pesan kesalahan: berkas tidak ditemukan, sudah ada, izin ditolak, ruang penuh, nama tidak
  valid, format bukan `.txt`, dan berkas terlalu besar.
- `ls` menampilkan izin, pemilik, ukuran, dan nama, ditambah sisa blok. `stat` menampilkan
  rincian satu berkas.
- Berkas dibuat lewat `simpan`, dibaca lewat `lihat` dan `muat`, dan dihapus lewat `hapus`.
  Semua isinya hilang saat reboot.

### Pengguna dan login

- Maksimal 8 pengguna. Nama 1-15 karakter (huruf, angka, `_`, `-`), password 1-31 karakter.
- Password disimpan sebagai hash djb2 (cukup untuk demo, bukan pengaman yang kuat).
- UID tidak pernah dipakai ulang: pengguna bawaan memakai 0, 1000, dan 1001, pengguna baru
  mulai dari 1002.
- `passwd` untuk pengguna biasa hanya untuk dirinya sendiri dan meminta password lama.
- Root dan pengguna yang sedang aktif tidak bisa dihapus, dan root tidak bisa diganti
  namanya. Berkas milik pengguna yang dihapus tetap ada dengan pemilik `?`, dan bisa
  dialihkan dengan `chown`.

### Konsol, serial, dan keyboard

- Layar teks VGA 80 x 25 dengan 16 warna dan kursor perangkat keras. Teks yang mencapai
  kolom ke-80 otomatis lanjut ke baris berikutnya.
- Riwayat 400 baris yang sudah keluar dari atas layar. Scroll dengan PageUp/PageDown
  (12 baris), panah atas/bawah (1 baris), Home, dan End. Saat ada keluaran baru, tampilan
  kembali ke layar aktif.
- Semua keluaran juga dikirim ke serial COM1 (115200 baud, 8N1). Karakter blok dan garis
  ganda pada logo (CP437) diubah ke UTF-8 agar terbaca di terminal.
- Input dari keyboard PS/2 (IRQ1, scancode set 1, penyangga 64 tombol, mendukung Shift dan
  Caps Lock) atau dari serial. Saat menunggu input, shell menyerahkan CPU ke thread lain
  lalu `hlt`. Ctrl+C lewat serial membatalkan baris yang sedang diketik.

### Shell

Shell berjalan sebagai thread tid 1. Tiap putaran: membebaskan stack thread yang sudah
selesai, memeriksa banner yang sudah lewat 10 detik, mencetak prompt, membaca satu baris
(password tidak ditampilkan), memecahnya menjadi kata, mencari perintah di tabel,
memeriksa apakah perintah khusus root, lalu menjalankannya.

### Library kernel

Kernel tidak memakai libc. Fungsi `memset`, `memcpy`, `memmove`, `memcmp`, `strlen`,
`strcmp`, `strncmp`, `strcpy`, `strncpy`, `strchr`, dan `atoi` ditulis sendiri di
`kernel/lib.c`, begitu juga `kprintf` dan `ksnprintf` yang mendukung `%d %i %u %x %X %c %s
%p %%` beserta lebar dan flag `-` dan `0`.

## Isi folder

    boot/     bootloader
    kernel/   kode kernel (C dan assembly)
    tests/    program pengujian
    build/    hasil build (prabroro.img)
    Makefile  aturan build

Berkas di `kernel/`:

| Berkas | Isi |
|--------|-----|
| `entry.S` | Titik masuk kernel: GDT, segmen, stack, menolkan bss, memanggil `kmain` |
| `kernel.c` | `kmain` (urutan menyalakan OS) dan logo boot |
| `isr.S` | Pintu masuk interupsi dan `switch_context` (penukar thread) |
| `arch.c`, `arch.h` | IDT, PIC, timer PIT, RTC, panic, port I/O, `irq_save`/`irq_restore` |
| `thread.c`, `thread.h` | Thread, status, dan penjadwal Round Robin |
| `sync.c`, `sync.h` | Mutex dan deteksi deadlock |
| `heap.c`, `heap.h` | Alokator memori dinamis |
| `vfs.c`, `vfs.h` | Lapisan sistem berkas virtual (nama dan izin) |
| `ramfs.c` | Penyimpanan berkas di RAM |
| `auth.c`, `auth.h` | Pengguna, login, dan hak akses |
| `console.c`, `console.h` | Layar VGA, serial, scroll, dan input |
| `keyboard.c` | Driver keyboard PS/2 |
| `lib.c`, `lib.h` | Fungsi string, memori, dan printf |
| `shell.c`, `shell.h` | Shell (CLI) dan tabel perintah |
| `taskq.c`, `taskq.h` | Antrean tugas EDF, thread penghitung mundur, dan notifikasi |
| `demo.c`, `demo.h` | Perintah `demo race` dan `demo deadlock` |
| `diag.c`, `diag.h` | Tampilan tabel thread (`ps`) dan statistik heap |
| `demos.c`, `demos.h` | Kumpulan uji otomatis lama; tidak ikut dikompilasi (dikecualikan di Makefile) |
| `linker.ld` | Peta memori kernel |

## Pengujian

Kode yang sama bisa dikompilasi dalam tiga mode (`HOST_TEST`, `SIM_USER`, dan kernel asli),
sehingga sebagian besar bisa diuji di komputer biasa tanpa QEMU.

| Target | Fungsi |
|--------|--------|
| `make test` | Uji unit di komputer biasa: printf, heap, VFS, izin, dan pengguna |
| `make test-shell` | Menjalankan shell asli sebagai program Linux 32-bit dengan input dari skrip |
| `make test-console` | Menguji scroll, auto-wrap, Backspace pada batas baris, dan Enter setelah baris tepat 80 kolom (AddressSanitizer dan UBSan) |
| `make test-kbd` | Menguji tombol PageUp, PageDown, dan panah |
| `make test-boot` | Memastikan logo boot muat di layar 80 x 25 |
| `make test-bootloader` | Butuh QEMU dan Python 3. Memuat kernel tiruan (sampai 350 KB, melintasi batas 64 KB) lewat jalur disket dan disk keras, membandingkan isi memori byte demi byte, lalu mem-boot image asli sampai prompt |

## Batasan dan catatan

- Satu CPU, tanpa paging atau memori virtual, dan tanpa penyimpanan permanen: berkas dan
  pengguna ada di RAM dan hilang saat reboot.
- Proteksi memakai hak akses berkas dan kepemilikan tugas. User mode dan kernel mode
  (ring 3) belum ada, semua kode berjalan di ring 0.
- Tidak ada direktori, nama berkas wajib `.txt`, dan stack thread tetap 8 KB tanpa
  pengecekan overflow.
- Layar tetap 80 x 25 karakter.
- Kode dibuat dengan bantuan AI: Claude untuk bantuan kode, serta ChatGPT, Gemini, dan
  Perplexity untuk bantuan riset dalam membangun mini OS ini.
