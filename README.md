# PrabroroOS

Mini OS x86 32-bit buatan Kelompok A5 SO, ditulis dengan C dan GNU Assembly.
OS ini dijalankan di QEMU dan punya shell (CLI) sendiri.

## Fitur

- Bootloader sendiri dan CLI dengan logo ASCII
- Thread dengan status NEW, READY, RUNNING, WAITING, TERMINATED
- Penjadwal Round Robin preemptive (quantum 5 ms)
- Mutex dan semaphore, demo race condition
- Deteksi dan penanganan deadlock
- Alokator memori dinamis (aman saat Out of Memory)
- Antrean tugas EDF (Earliest Deadline First) dengan countdown otomatis
- Pemantau memori heap dengan progress bar (`memori`)
- Sistem berkas di RAM (buat, baca, ubah, hapus)
- Pengguna dan hak akses berkas

## Cara menjalankan

Pakai QEMU dan file `build/prabroro.img`.

Linux / macOS:

    qemu-system-i386 -drive format=raw,file=build/prabroro.img -m 64

Windows (PowerShell), dari folder proyek:

    cd build
    & "C:\Program Files\qemu\qemu-system-i386.exe" -drive format=raw,file=prabroro.img -m 64 -display gtk,zoom-to-fit=on

Image ini berukuran 1,44 MB, jadi bisa juga dipasang sebagai disket (floppy) di
VirtualBox, VMware, atau Bochs. Di QEMU: `qemu-system-i386 -fda build/prabroro.img -m 64`
(atau `make run-floppy`).

## Cara membangun ulang

Butuh Linux (atau WSL) dengan gcc, make, dan qemu:

    sudo apt install build-essential gcc-multilib qemu-system-x86
    make
    make run

## Perintah

Ketik `help` di dalam OS untuk melihat daftar perintah. Perintah dikelompokkan:

    umum    help about clear echo uptime
    thread  ps sched threads trace sleep kill
    sync    race synctest deadlock
    tugas   tambah semua selesai
    memori  memori meminfo mem memmap memslots malloc free memtest
    berkas  ls create write append cat rm stat chmod chown fstest
    user    whoami users su acltest adduser deluser rename passwd
    sistem  selftest reboot halt

Ketik `help <kelompok>` untuk rincian, misalnya `help berkas`.
Perintah bertanda `*` di `help` hanya bisa dijalankan root.

## Pengguna

| Nama    | Password |
|---------|----------|
| root    | root123  |
| prabowo | prabowo  |
| teddy   | teddy    |

OS mulai sebagai root. Pindah pengguna dengan `su <nama>`.
Pengguna yang ditambah dengan `adduser` dan berkas yang dibuat hanya disimpan di RAM,
jadi hilang setelah reboot.

## Cara kerja OS

### Alur boot

1. BIOS memuat sektor pertama disk (bootloader, 512 byte) ke alamat `0x7C00`.
2. Bootloader (`boot/boot.S`, mode 16-bit) membaca kernel mulai sektor 1 ke alamat
   `0x10000` lewat BIOS INT 13h. Jumlah sektor kernel dihitung otomatis oleh Makefile.
   Ada dua jalur baca, dipilih dari nomor disk yang diberikan BIOS (`DL`):
   - Disk keras, SATA, USB, virtio (`DL >= 0x80`): LBA lewat INT 13h `AH=42h`, maksimal
     32 sektor per putaran.
   - Disket (`DL < 0x80`): CHS lewat INT 13h `AH=02h`, geometri 18 sektor x 2 kepala
     (sama dengan image 1,44 MB). BIOS disket tidak punya `AH=42h`, jadi jalur ini perlu.
     Satu putaran tidak melewati ujung track, sisa kernel, maupun batas DMA 64 KB, dan
     pembacaan yang gagal diulang (reset pengendali) sampai 8 kali.

   Jika disk gagal dibaca, muncul pesan "GAGAL membaca disk!" lalu CPU berhenti.
3. Bootloader membuka jalur A20 (port `0x92`), memuat GDT sementara, menyalakan bit PE
   di `CR0`, lalu lompat jauh ke kode 32-bit. Segmen diatur, stack diletakkan di
   `0x90000`, lalu lompat ke `0x10000`.
4. `kernel/entry.S` memuat GDT milik kernel (datar 4 GB, kode dan data ring 0), mengatur
   segmen dan stack, menolkan `.bss` (karena tidak ada di berkas kernel), lalu memanggil
   `kmain`.
5. `kmain` (`kernel/kernel.c`) menyalakan komponen berurutan: konsol, logo, IDT dan PIC,
   heap, penjadwal, timer dan keyboard, sistem berkas, daftar pengguna, lalu mengizinkan
   interupsi (`sti`) dan masuk ke shell.

Image disk berukuran 1,44 MB (2880 sektor): sektor 0 berisi bootloader, sektor 1 dan
seterusnya berisi kernel.

### Peta memori

    0x00007C00            bootloader (dimuat BIOS)
    0x00010000            kernel: kode, data, bss (urutan diatur kernel/linker.ld)
    0x00070000-0x00090000 stack utama (dipakai shell), tumbuh turun dari 0x90000
    0x000B8000            memori layar teks VGA 80 x 25
    0x00400000            heap kernel 2 MiB (kmalloc)

Kernel harus selesai sebelum `0x70000`. Jika kernel membesar sampai menabrak stack,
`make` gagal dengan pesan "Kernel terlalu besar" (diperiksa oleh `ASSERT` di linker
script). Stack thread lain (8 KB per thread) diambil dari heap.

Port perangkat keras yang dipakai: `0x20`/`0xA0` (PIC), `0x40`/`0x43` (timer PIT),
`0x60`/`0x64` (keyboard), `0x3F8` (serial COM1), `0x3D4`/`0x3D5` (kursor VGA).

### Interupsi dan error CPU

- IDT berisi 48 entri: vektor 0-31 untuk error CPU dan 32-47 untuk IRQ.
- PIC dipetakan ulang agar IRQ 0-15 menjadi vektor 32-47 dan tidak bentrok dengan error
  CPU. Hanya IRQ0 (timer) dan IRQ1 (keyboard) yang diaktifkan.
- Timer PIT diatur 1000 Hz, sehingga 1 tick = 1 ms.
- Alur sebuah interupsi: stub `isrN` di `isr.S` menyimpan register (`pusha`), lalu
  memanggil `isr_handler` (C), yang meneruskan ke fungsi yang didaftarkan lewat
  `irq_install`. Sinyal EOI ke PIC dikirim sebelum handler dipanggil, karena handler
  timer bisa memindahkan CPU ke thread lain di tengah jalan.
- Error CPU (misalnya divide error, page fault, general protection fault) berakhir di
  layar merah "KERNEL PANIC" yang menampilkan nomor dan nama error, EIP, CS, EFLAGS, CR2,
  dan register umum, lalu sistem berhenti. `panic()` juga dipakai untuk kondisi yang
  tidak seharusnya terjadi di dalam kernel.
- Operasi yang tidak boleh terpotong (antrian thread, heap, mutex, dan sebagainya)
  dilindungi dengan `irq_save()` dan `irq_restore()`: interupsi dimatikan sebentar lalu
  keadaannya dikembalikan seperti semula.

### Thread dan penjadwal

- Maksimal 32 thread (termasuk idle dan shell), masing-masing punya stack 8 KB.
- Thread tid 0 adalah idle, yang menjalankan `hlt` sampai ada interupsi. Thread tid 1
  adalah shell. Thread baru dimulai dari tid 2 dan nomor tid tidak dipakai ulang.
- Lima status dan perpindahannya:

        NEW -> READY            thread dibuat dan masuk antrian
        READY -> RUNNING        dipilih penjadwal
        RUNNING -> READY        jatah waktu habis, atau thread_yield
        RUNNING -> WAITING      sleep, join, menunggu mutex, menunggu semaphore
        WAITING -> READY        sleep selesai, thread yang ditunggu selesai, kunci dilepas
        RUNNING/lainnya -> TERMINATED   fungsi thread selesai, atau di-kill

- Penjadwal Round Robin preemptive dengan satu antrian FIFO untuk thread READY. Jatah
  waktu (quantum) 5 tick = 5 ms. Setiap tick timer: waktu sistem bertambah, thread yang
  tidur dan waktunya sudah tiba dibangunkan, jatah thread berjalan dikurangi, dan jika
  habis serta ada thread lain yang siap, CPU dipindahkan. Jika tidak ada thread lain,
  jatah diisi ulang. Thread idle langsung digantikan begitu ada thread yang siap.
- Perpindahan thread (`switch_context` di `isr.S`) menyimpan register ebp, ebx, esi, edi
  lalu menukar stack. Karena perpindahan bisa terjadi di dalam handler timer, setiap
  thread punya stack sendiri yang menyimpan frame interupsinya, dan thread dilanjutkan
  lewat `iret`. Thread yang baru dibuat mulai dari `thread_entry`, yang menyalakan
  interupsi, menjalankan fungsi thread, lalu memanggil `thread_exit`.
- Operasi yang tersedia: buat, selesai, serahkan CPU (`thread_yield`), tidur
  (`thread_sleep`), tunggu thread lain (`thread_join`), dan hentikan paksa (`thread_kill`).
  `kill` maupun `thread_exit` melepas semua mutex milik thread yang dihentikan/selesai dan
  membangunkan thread yang menunggunya.
  Thread idle, shell, dan thread yang sedang berjalan tidak bisa di-`kill`.
- Stack thread yang sudah TERMINATED dibebaskan oleh `thread_reap` (dipanggil setiap
  putaran shell) atau saat slotnya dipakai ulang.
- `trace on` mencatat setiap transisi status sebagai event berurutan dengan nomor dan tick.
  Trace adalah riwayat (history), bukan snapshot. `ps` menampilkan keadaan terkini pada saat
  perintah dijalankan; karena thread terus berubah, hasil `ps` setelah trace memang tidak
  harus sama dengan baris trace yang lebih lama. `ps all` juga menampilkan slot thread yang
  kosong. Kolom AKTIF membedakan thread ON (NEW/READY/RUNNING/WAITING) dan OFF
  (TERMINATED/UNUSED), serta kolom menunggu menjelaskan sleep, join, mutex, atau semaphore.
  `sched` menampilkan statistik penjadwal dan snapshot thread.

### Sinkronisasi

- Mutex: satu pemilik, thread lain antre FIFO dan tidur (WAITING). Jika pemilik berakhir
  normal atau di-`kill`, mutex miliknya dilepas dan waiter dibangunkan. Tersedia
  `mutex_lock`, `mutex_trylock`, dan `mutex_unlock`. Unlock oleh thread yang bukan
  pemilik ditolak dengan peringatan. Semua mutex tercatat di registry (maks 16) agar bisa
  dilepas otomatis saat pemiliknya di-`kill`. Tautan antrean READY scheduler (`qnext`)
  dipisahkan dari tautan antrean tunggu sinkronisasi (`wqnext`) agar satu thread tidak
  merusak dua antrean berbeda.
- Semaphore: penghitung izin dengan `sem_wait` dan `sem_post`.
- Deteksi deadlock: `find_cycle` menelusuri rantai "thread menunggu mutex milik thread
  siapa". Jika rantai kembali ke thread awal, terjadi siklus saling menunggu. Pemeriksaan
  dilakukan saat sebuah thread akan menunggu mutex (peringatan langsung muncul) dan oleh
  `deadlock_scan` untuk semua thread. Pemulihannya dengan menghentikan salah satu thread
  korban.

Alasan memilih mutex dan semaphore dijelaskan di bagian "Mengapa memakai mutex dan
semaphore" di bawah.

### Alokator memori (heap)

- Heap kernel 2 MiB di `0x400000`, dikelola dengan first-fit: blok bebas pertama yang
  cukup dipakai. Alokasi dibulatkan ke kelipatan 8 byte.
- Setiap blok punya header (16 byte pada x86 32-bit) berisi penanda (magic), ukuran, dan
  penunjuk ke blok sebelum dan sesudahnya. Penanda membedakan blok terpakai dan bebas,
  sekaligus mendeteksi kerusakan.
- Blok yang terlalu besar dipecah (sisa harus cukup untuk header ditambah 16 byte). Saat
  `kfree`, blok bebas yang bertetangga digabung (coalescing) agar heap tidak terpecah-pecah.
- Metadata allocator (`first`, header blok, rantai `next/prev`, dan statistik) diserialisasi
  dengan `irq_save`/`irq_restore`. Ini membuat operasi heap atomik terhadap preemption timer
  pada desain satu CPU. Isi payload yang dipakai bersama oleh beberapa thread tetap harus
  dilindungi mutex/semaphore; uji `race` dan `deadlock` memperlihatkan hal tersebut.
- Aman saat memori habis: `kmalloc` mengembalikan `NULL` dan kernel tetap berjalan.
  `kfree` hanya menerima alamat awal payload dari blok yang valid, menolak pointer interior
  atau pointer di luar heap, dan mendeteksi double free.
- `heap_check` memeriksa keutuhan seluruh rantai blok. Statistik dan peta heap dilihat
  dengan `mem`, `memmap`, dan `memslots`.

### Sistem berkas

Ada dua lapis: VFS (memeriksa nama dan izin) di atas penyimpanan RAMFS. VFS memakai tabel
fungsi, sehingga penyimpanan lain bisa dipasang tanpa mengubah VFS.

- RAMFS: maksimal 32 berkas, 256 blok x 512 byte (128 KB), tiap berkas maksimal 16 blok
  (8 KB). Pemakaian blok dicatat dengan bitmap. Tidak ada direktori (semua berkas berada
  di satu daftar). Waktu ubah dicatat dalam tick.
- Nama berkas wajib memakai ekstensi `.txt` (huruf kecil), tanpa spasi dan tanpa `/`; panjang total maksimum 23 karakter (nama dasar maksimum 19 karakter). Pembuatan maupun penulisan dengan ekstensi lain ditolak.
- Izin ditulis dua digit `OG` (O = pemilik, G = pengguna lain) dengan r=4, w=2, x=1.
  Berkas baru berizin `64` (rw-r--). Baca butuh izin r, tulis butuh izin w. Hapus dan
  `chmod` hanya untuk pemilik atau root, `chown` hanya untuk root, dan root melewati
  semua pemeriksaan. Bit x disimpan tetapi belum ada program yang dieksekusi.
- Penulisan memeriksa ruang lebih dulu, sehingga isi lama tidak rusak jika penulisan gagal.
- Perintah `write` dan `append` membuat berkas otomatis jika belum ada. Gunakan `\n` untuk
  baris baru.
- Kode kesalahan: berkas tidak ditemukan, sudah ada, izin ditolak, ruang penuh, nama tidak
  valid, dan berkas terlalu besar.
- Semua berkas ada di RAM dan hilang saat reboot.

### Pengguna dan login

- Maksimal 8 pengguna. Nama 1-15 karakter (huruf, angka, `_`, `-`), password 1-31 karakter.
- Password disimpan sebagai hash djb2 (cukup untuk demo, bukan pengaman yang kuat).
- UID tidak pernah dipakai ulang: pengguna bawaan memakai 0, 1000, dan 1001, pengguna
  baru mulai dari 1002.
- Root pindah pengguna dengan `su` tanpa password, pengguna lain wajib memasukkan password.
  `passwd` untuk pengguna biasa hanya untuk dirinya sendiri dan meminta password lama.
- Root dan pengguna yang sedang aktif tidak bisa dihapus. Root tidak bisa diganti namanya.
  Berkas milik pengguna yang dihapus tetap ada dan pemiliknya tampil sebagai `?`.

### Konsol, serial, dan keyboard

- Layar teks VGA 80 x 25 dengan 16 warna dan kursor perangkat keras. Teks panjang otomatis berlanjut ke baris berikutnya saat mencapai kolom ke-80; Backspace tetap dapat menghapus karakter dari baris sebelumnya.
- Riwayat 400 baris yang sudah keluar dari atas layar. Scroll dengan PageUp/PageDown
  (12 baris), panah atas/bawah (1 baris), Home dan End. Saat ada keluaran baru, tampilan
  otomatis kembali ke layar aktif.
- Semua keluaran juga dikirim ke port serial COM1 (115200 baud, 8N1). Karakter blok dan
  garis ganda pada logo (kode CP437) diubah ke UTF-8 agar terbaca di terminal.
  Gunakan `make run-serial` untuk menjalankan OS lewat terminal.
- Input diterima dari keyboard PS/2 (IRQ1, scancode set 1, penyangga 64 tombol, mendukung
  Shift dan Caps Lock) atau dari serial. Saat menunggu input, shell menyerahkan CPU ke
  thread lain lalu `hlt`. Ctrl+C lewat serial membatalkan baris yang sedang diketik.

### Shell

Shell berjalan sebagai thread tid 1 dengan prompt `nama@prabroro:#` (root, merah) atau
`nama@prabroro:$` (pengguna biasa, hijau). Setiap putaran: membebaskan stack thread yang
sudah selesai, membaca satu baris (password tidak ditampilkan), memecahnya menjadi kata
(maksimal 8 argumen), mencari perintah di tabel, memeriksa apakah perintah khusus root,
lalu menjalankannya. Baris maksimal 159 karakter. `reboot` mengirim sinyal reset lewat
keyboard controller, `halt` mengirim sinyal mati ke QEMU lalu menghentikan CPU.

### Demo dan uji otomatis di dalam OS

| Perintah | Isi |
|----------|-----|
| `threads` | Uji lifecycle scheduler: membuat dua thread, memperlihatkan transisi trace, menguji sleep/join, lalu memverifikasi status TERMINATED. |
| `ps [all]` | Snapshot status thread saat ini. `ps all` menampilkan seluruh slot termasuk UNUSED; kolom AKTIF menunjukkan ON/OFF dan alasan WAITING. |
| `race [none\|mutex\|sem] [n]` | Dua thread menaikkan counter pada shared memory yang dialokasikan dari heap. Mode tanpa pengunci harus menunjukkan lost update; mutex/semaphore harus menghasilkan nilai tepat. |
| `synctest` | Uji otomatis race, mutex, semaphore, dan pelepasan mutex saat thread exit tanpa pengguna harus menyiapkan skenario sendiri. |
| `deadlock` | Dua thread mengunci objek shared-memory M1/M2 dengan urutan berlawanan. Siklus dideteksi, korban dihentikan, mutex dilepas, lalu thread lain menyelesaikan tugas. Statistik heap dan isi dua objek memori ditampilkan sebelum, saat, dan setelah recovery. |
| `deadlock fix` | Kedua thread mengunci dua objek memori dengan urutan sama (lock ordering), lalu memverifikasi bahwa tidak ada siklus. |
| `selftest` | Menjalankan pengujian terintegrasi thread/scheduler, race + mutex + semaphore, deadlock/recovery, lock ordering, dan heap. |
| `memtest` | Alokasi blok 64 KB sampai Out of Memory, minta ~2 GB (harus NULL), cek isi memori, free blok ganjil lalu sisanya (uji coalescing), uji double free dan pointer sembarang. Hasil PASS atau FAIL. |
| `fstest` | Uji create, read, update (timpa dan tambah), dan delete berkas. |
| `acltest` | Uji hak akses sebagai root dan sebagai pengguna biasa. Perlu minimal satu pengguna selain root. |
| `malloc`, `free`, `memslots`, `memmap` | Alokasi dan pembebasan memori secara manual, lalu melihat petanya (16 slot). |

### Library kernel

Kernel tidak memakai libc. Fungsi `memset`, `memcpy`, `memmove`, `memcmp`, `strlen`,
`strcmp`, `strncmp`, `strcpy`, `strncpy`, `strchr`, dan `atoi` ditulis sendiri di
`kernel/lib.c`, begitu juga `kprintf` dan `ksnprintf` yang mendukung `%d %i %u %x %X %c %s
%p %%` beserta lebar dan flag `-` dan `0`.

### Build dan pengujian di komputer

Kernel dikompilasi 32-bit tanpa libc, tanpa PIE, tanpa stack protector, dan tanpa
instruksi SSE/MMX (`-ffreestanding`). Hasil build ada di `build/`: `boot.bin`,
`kernel.elf`, `kernel.bin`, dan `prabroro.img`.

Kode yang sama bisa dikompilasi dalam tiga mode (diatur dengan macro `HOST_TEST`,
`SIM_USER`, dan mode kernel asli), sehingga bisa diuji tanpa QEMU:

| Target | Fungsi |
|--------|--------|
| `make test` | Uji unit di komputer biasa: printf, heap, VFS, izin, dan pengguna. |
| `make sim` | Menjalankan penjadwal dan demo asli sebagai program Linux 32-bit (sinyal SIGALRM berperan sebagai interupsi timer). |
| `make test-shell` | Menguji shell dengan input otomatis. |
| `make test-console` | Menguji scroll, auto-wrap teks panjang, Backspace pada batas baris, dan Enter setelah baris tepat 80 kolom (AddressSanitizer dan UBSan). |
| `make test-kbd` | Menguji tombol PageUp, PageDown, dan panah. |
| `make test-boot` | Memastikan logo boot muat di layar 80 x 25. |
| `make test-bootloader` | Butuh QEMU dan Python 3. Memuat kernel tiruan (sampai 350 KB, melintasi batas 64 KB) lewat jalur disket dan disk keras, membandingkan isi memori byte demi byte, lalu mem-boot image asli sampai prompt. |
| `make run`, `make run-serial`, `make run-floppy` | Menjalankan di QEMU: dengan jendela, lewat terminal, atau sebagai disket. |
| `make clean` | Menghapus hasil build. |

## Antrean tugas (EDF) dan pemantau memori

Antrean tugas menyimpan tugas dengan urutan deadline terdekat didahulukan (EDF), bukan FIFO.

    tambah <matkul> <hari> <jam> <menit> <keterangan>
    semua antrean
    selesai <nomor>

- `tambah` wajib mengisi mata kuliah (satu kata, gunakan `_` untuk spasi), waktu berupa
  tiga angka `hari jam menit` (jam 0-23, menit 0-59, total 1 menit sampai 24 hari), dan
  keterangan. Jika ada yang kosong atau tidak valid, tugas tidak masuk antrean.
- Setiap tugas dialokasikan dengan `kmalloc`. Tugas yang habis (countdown mencapai
  `0d 0h 0m`) atau diselesaikan dengan `selesai` dilepas dan memorinya dibebaskan dengan
  `kfree`.
- Countdown dijalankan oleh thread `taskq` yang memeriksa antrean setiap 100 ms, dengan
  akses antrean dilindungi mutex. Thread ini tidak bisa dihentikan dengan `kill`.
- Waktu sisa dibulatkan ke atas per menit, sehingga `0d 0h 0m` hanya muncul saat tugas
  sudah habis.
- Batas: tugas maksimal 24 hari, karena selisih deadline harus muat dalam 32 bit.

`memori` (alias `meminfo`) menampilkan total heap, memori terpakai, memori tersedia,
persentase, progress bar, dan jumlah tugas aktif. Nilainya dibaca langsung dari alokator
setiap kali perintah dijalankan.

Contoh alur demo:

    root@prabroro:# memori
    root@prabroro:# tambah Algoritma 2 5 30 Tugas bab sorting
    root@prabroro:# tambah Basis_Data 0 0 1 Quiz singkat
    root@prabroro:# semua antrean
    root@prabroro:# memori             # used bertambah karena kmalloc
    root@prabroro:# selesai 1          # Basis_Data dihapus, memori dibebaskan

## Mengapa memakai mutex dan semaphore

Penjadwal PrabroroOS bersifat preemptive: timer menginterupsi setiap 5 ms dan bisa
memindahkan CPU ke thread lain di tengah sebuah operasi. Akibatnya, dua thread yang
mengubah data bersama bisa saling menimpa (race condition). Perintah `race` memperlihatkan
hal ini: dua thread masing-masing menaikkan satu counter bersama, dengan langkah
baca-ubah-tulis. Tanpa pengunci, sebagian kenaikan hilang. Dengan mutex atau semaphore,
hasilnya selalu tepat.

Mematikan interupsi (`irq_save`) tidak cukup untuk keperluan ini. Cara itu hanya cocok
untuk bagian sangat singkat di dalam kernel (antrian thread, heap), karena selama
interupsi mati timer dan keyboard tidak dilayani. Mutex dan semaphore membuat thread yang
harus menunggu berstatus WAITING dan tidak memakai CPU, lalu dibangunkan (READY) saat
kunci dilepas.

Keduanya dipakai karena perannya berbeda:

| | Mutex | Semaphore |
|---|---|---|
| Punya pemilik (owner) | Ya | Tidak, hanya penghitung izin |
| Dipakai di | `race mutex`, `deadlock` | `race sem` (semaphore biner) |
| Ikut deteksi deadlock | Ya (status WAIT_MUTEX) | Tidak |
| Dilepas otomatis saat thread di-`kill` | Ya | Tidak |
| Peringatan jika di-unlock thread lain | Ya | Tidak berlaku |

Karena mutex tahu siapa pemiliknya, kernel bisa menelusuri "thread ini menunggu mutex
milik siapa" dan menemukan siklus saling menunggu (deadlock). Hal yang sama tidak bisa
dilakukan pada semaphore karena tidak ada konsep pemilik. Itu sebabnya demo `deadlock`
memakai mutex: thread A mengunci M1 lalu M2, thread B mengunci M2 lalu M1. Setelah
siklus terdeteksi, kernel menghentikan satu thread korban, mutex miliknya dilepas, dan
thread lain bisa menyelesaikan tugasnya. Pencegahannya (`deadlock fix`) memakai urutan
kunci yang sama di kedua thread.

Catatan: pada demo `race sem`, semaphore dipakai dengan hitungan awal 1 sehingga
perilakunya sama dengan mutex. Semaphore juga cocok untuk kebutuhan lain, misalnya
pemberian sinyal antar thread atau membatasi jumlah sumber daya yang boleh dipakai
bersamaan, tetapi pola itu belum didemokan di OS ini.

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
| `arch.c`, `arch.h` | IDT, PIC, timer PIT, panic, port I/O, `irq_save`/`irq_restore` |
| `thread.c`, `thread.h` | Thread, status, dan penjadwal Round Robin |
| `sync.c`, `sync.h` | Mutex, semaphore, dan deteksi deadlock |
| `heap.c`, `heap.h` | Alokator memori dinamis |
| `vfs.c`, `vfs.h` | Lapisan sistem berkas virtual (nama dan izin) |
| `ramfs.c` | Penyimpanan berkas di RAM |
| `auth.c`, `auth.h` | Pengguna, login, dan hak akses |
| `console.c`, `console.h` | Layar VGA, serial, scroll, dan input |
| `keyboard.c` | Driver keyboard PS/2 |
| `lib.c`, `lib.h` | Fungsi string, memori, dan printf |
| `shell.c`, `shell.h` | Shell (CLI) dan tabel perintah |
| `demos.c`, `demos.h` | Demo dan uji otomatis yang dipanggil dari shell |
| `taskq.c`, `taskq.h` | Antrean tugas EDF dan thread penghitung mundur |
| `linker.ld` | Peta memori kernel |

Berkas di `tests/`: `host_test.c`, `sim.c`, `shell_sim.c`, `console_test.c`,
`kbd_test.c`, `boot_test.c`, dan `bootloader_test.py` (dijalankan lewat target
`make test*` dan `make sim`).

## Catatan

- Layar tetap 80 x 25 karakter.
- Scroll layar: PageUp, PageDown, panah atas/bawah, Home, End.
- Proteksi memakai hak akses berkas; user mode dan kernel mode (ring 3) belum ada.
- Batasan: satu CPU, tanpa paging/memori virtual, tanpa penyimpanan permanen (berkas dan
  pengguna ada di RAM), tanpa direktori, dan stack thread tetap 8 KB tanpa pengecekan
  overflow.
- Kode dibuat dengan bantuan AI (Claude sebagai bantuan dalam kode, seerta ChatGpt, Gemini, dan Perplexity untuk bantuan riset dalam membangun mini os ini agar kompatibel).