// kernel.c - kmain: urutan menyalakan semua bagian OS
#include "arch.h"
#include "console.h"
#include "lib.h"
#include "heap.h"
#include "thread.h"
#include "vfs.h"
#include "auth.h"
#include "shell.h"

// Heap 2 MiB di alamat 4 MiB
#define HEAP_BASE 0x00400000u
#define HEAP_SIZE 0x00200000u

// Setiap detak timer (1 ms) panggil penjadwal
static void timer_irq(regs_t *r) { (void)r; sched_tick(); }

// Tampilkan logo dan identitas kelompok
static void show_logo(void) {
    static const char *logo =
    " ____                  _                                     ___   ____\n"
    "|  _ \\  _ __    __ _  | |__   _ __    ___    _ __    ___    / _ \\ / ___|\n"
    "| |_) || '__|  / _` | | '_ \\ | '__|  / _ \\  | '__|  / _ \\  | | | |\\___ \\\n"
    "|  __/ | |    | (_| | | |_) || |    | (_) | | |    | (_) | | |_| | ___) |\n"
    "|_|    |_|     \\__,_| |_.__/ |_|     \\___/  |_|     \\___/   \\___/ |____/\n"
    ;
    console_setcolor(C_LCYAN, C_BLACK);
    kprintf("\n%s", logo);
    console_setcolor(C_YELLOW, C_BLACK);
    kprintf("\n          Mini OS x86 32-bit  |  versi 1.0  |  Kelompok A5 SO\n\n");
    console_setcolor(C_LGREY, C_BLACK);
}

// Cetak baris [ OK ] saat satu tahap selesai
static void ok(const char *msg) {
    console_setcolor(C_LGREEN, C_BLACK); kprintf("[ OK ] ");
    console_setcolor(C_LGREY, C_BLACK);  kprintf("%s\n", msg);
}

// Dipanggil dari entry.S setelah kernel dimuat
void kmain(void) {
    console_init();
    show_logo();
    ok("Bootloader -> kernel dimuat di 0x10000, mode protected 32-bit, GDT flat");
    ok("Konsol VGA 80x25 + serial COM1");
    // Siapkan interupsi
    idt_init(); pic_init();
    ok("IDT 48 vektor, PIC dipetakan ulang (IRQ0-15 -> int 32-47)");
    // Siapkan memori dan penjadwal
    heap_init((void *)HEAP_BASE, HEAP_SIZE);
    ok("Heap allocator 2 MiB (first-fit, split, coalesce)");
    sched_init();
    ok("Penjadwal Round Robin + thread idle & shell");
    // Nyalakan timer dan keyboard
    irq_install(0, timer_irq);
    pit_init(TIMER_HZ);
    keyboard_init();
    ok("Timer PIT 1000 Hz (preemption) + keyboard PS/2");
    // Siapkan berkas dan pengguna, lalu buat dua berkas awal
    vfs_init();
    auth_init();
    vfs_create("readme.txt", 0);
    {
        const char *t = "Selamat datang di PrabroroOS!\nCoba: help, threads, race, deadlock, memtest, fstest, acltest\n";
        vfs_write("readme.txt", t, (uint32_t)strlen(t), 0, 0);
        vfs_create("secret.txt", 0);
        vfs_write("secret.txt", "hanya root yang boleh membaca ini\n", 34, 0, 0);
        vfs_chmod("secret.txt", 60, 0);
    }
    ok("VFS + RAMFS (RAMDisk 128 KB), pengguna root/prabowo/teddy");
    // Izinkan interupsi, lalu masuk ke shell
    __asm__ volatile("sti");
    shell_run();
}
