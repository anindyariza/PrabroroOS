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
- Sistem berkas di RAM (buat, baca, ubah, hapus)
- Pengguna dan hak akses berkas

## Cara menjalankan

Pakai QEMU dan file `build/prabroro.img`.

Linux / macOS:

    qemu-system-i386 -drive format=raw,file=build/prabroro.img -m 64

Windows (PowerShell), dari folder proyek:

    cd build
    & "C:\Program Files\qemu\qemu-system-i386.exe" -drive format=raw,file=prabroro.img -m 64 -display gtk,zoom-to-fit=on

## Cara membangun ulang

Butuh Linux (atau WSL) dengan gcc, make, dan qemu:

    sudo apt install build-essential gcc-multilib qemu-system-x86
    make
    make run

## Perintah

Ketik `help` di dalam OS untuk melihat daftar perintah. Perintah dikelompokkan:

    umum    help about clear echo uptime
    thread  ps sched threads trace sleep kill
    sync    race deadlock
    memori  mem malloc free memtest
    berkas  ls create write append cat rm stat chmod chown fstest
    user    whoami users su acltest adduser deluser rename passwd
    sistem  reboot halt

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

## Isi folder

    boot/     bootloader
    kernel/   kode kernel (C dan assembly)
    tests/    program pengujian
    build/    hasil build (prabroro.img)
    Makefile  aturan build

## Catatan

- Layar tetap 80 x 25 karakter.
- Scroll layar: PageUp, PageDown, panah atas/bawah, Home, End.
- Proteksi memakai hak akses berkas; user mode dan kernel mode (ring 3) belum ada.
- Kode dibuat dengan bantuan AI (Claude untuk bantuan coding, Gemini untuk saran pengeditan dan riset, ChatGpt untuk riset keseluruhan os yang dibangun, dan perplexity untuk mencari jurnal relevan untuk menguatkan hasil riset kami mengenai membangun miniOS ini).
