// shell.c - antarmuka perintah (CLI) prabroro-sh
#include "shell.h"
#include "console.h"
#include "thread.h"
#include "sync.h"
#include "heap.h"
#include "vfs.h"
#include "auth.h"
#include "diag.h"
#include "lib.h"
#include "arch.h"
#include "taskq.h"
#include "demo.h"

// Batas panjang baris, jumlah argumen, dan ukuran penyangga berkas
#define LINE_MAX 160
#define MAX_ARGS 8
#define FILE_BUF 8192

// Satu perintah: nama, kelompok, bantuan, khusus root atau tidak, dan fungsinya
typedef struct {
    const char *name;
    const char *group;
    const char *help;
    int root_only;
    void (*fn)(int argc, char **argv, const char *raw);
} cmd_t;

static const cmd_t *get_cmds(void);

// Baca satu baris ketikan; echo=0 untuk password (tidak ditampilkan)
static int readline(char *buf, int max, int echo) {
    int n = 0;
    for (;;) {
        int c = console_getc();
        if (c == '\n' || c == '\r') { console_putc('\n'); buf[n] = 0; return n; }
        if (c == 8 || c == 127) {
            if (n > 0) { n--; if (echo) { console_putc('\b'); console_putc(' '); console_putc('\b'); } }
            continue;
        }
        if (c == 3) { kprintf("^C\n"); buf[0] = 0; return 0; }
        if (c >= 32 && c < 127 && n < max - 1) { buf[n++] = (char)c; if (echo) console_putc((char)c); }
    }
}

// Pecah baris menjadi kata-kata (argumen)
static int tokenize(char *line, char **argv, int max) {
    int argc = 0;
    char *p = line;
    while (*p) {
        while (*p == ' ' || *p == '\t') *p++ = 0;
        if (!*p) break;
        if (argc < max) argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') p++;
    }
    return argc;
}

// Lewati n kata pertama untuk mengambil sisa teks
static const char *skip_words(const char *s, int n) {
    while (n--) { while (*s == ' ') s++; while (*s && *s != ' ') s++; }
    while (*s == ' ') s++;
    return s;
}

// Ubah tulisan backslash-n menjadi baris baru
static int unescape(const char *in, char *out, int max) {
    int n = 0;
    while (*in && n < max - 1) {
        if (in[0] == '\\' && in[1] == 'n') { out[n++] = '\n'; in += 2; }
        else if (in[0] == '\\' && in[1] == 't') { out[n++] = '\t'; in += 2; }
        else if (in[0] == '\\' && in[1] == '\\') { out[n++] = '\\'; in += 2; }
        else out[n++] = *in++;
    }
    out[n] = 0;
    return n;
}

// Tampilkan cara pakai perintah
static void need_args(const char *usage) { kprintf("Penggunaan: %s\n", usage); }

// Daftar kelompok untuk perintah help
static const struct { const char *name, *desc; } groups[] = {
    { "umum",   "perintah dasar" },
    { "tugas",  "antrean tugas (EDF, satu thread per tugas)" },
    { "berkas", "simpan, muat, lihat, dan hapus antrean" },
    { "memori", "pemantau heap" },
    { "user",   "pengguna dan hak akses" },
    { "sistem", "mulai ulang dan matikan" },
    { "debug",  "diagnostik lama, khusus root (debug <perintah>)" },
    { NULL, NULL }
};

// Lebar layar teks dan indentasi daftar perintah di bawah nama kelompok
#define HELP_LEBAR  78
#define HELP_INDENT 10

// Cetak n spasi
static void cetak_spasi(int n) { while (n-- > 0) console_putc(' '); }

// Cetak nama perintah satu kelompok, dibungkus agar tidak melewati lebar layar.
// Tanda '*' menandai perintah khusus root.
static void help_daftar(const char *group) {
    int col = HELP_INDENT, di_baris = 0;
    cetak_spasi(HELP_INDENT);
    for (const cmd_t *c = get_cmds(); c->name; c++) {
        if (strcmp(c->group, group) != 0) continue;
        int lebar = (int)strlen(c->name) + (c->root_only ? 1 : 0);
        int sambung = di_baris ? 2 : 0;
        if (di_baris && col + sambung + lebar > HELP_LEBAR) {
            kprintf("\n");
            cetak_spasi(HELP_INDENT);
            col = HELP_INDENT;
            sambung = 0;
        }
        if (sambung) { kprintf("  "); col += 2; }
        kprintf("%s%s", c->name, c->root_only ? "*" : "");
        col += lebar;
        di_baris = 1;
    }
    kprintf("\n");
}

// help: ringkasan, help <kelompok>, atau help <perintah>
static void cmd_help(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) {
        kprintf("Bantuan PrabroroOS. Ketik 'help <kelompok>' untuk rincian, atau 'help <perintah>'.\n");
        kprintf("Tanda * berarti perintah khusus root.\n\n");
        for (int i = 0; groups[i].name; i++) {
            char tag[16];
            ksnprintf(tag, sizeof tag, "[%s]", groups[i].name);
            kprintf("%-10s%s\n", tag, groups[i].desc);
            help_daftar(groups[i].name);
            kprintf("\n");
        }
        return;
    }
    for (int i = 0; groups[i].name; i++) {
        if (strcmp(argv[1], groups[i].name) != 0) continue;
        kprintf("[%s] %s\n\n", groups[i].name, groups[i].desc);
        for (const cmd_t *c = get_cmds(); c->name; c++)
            if (strcmp(c->group, groups[i].name) == 0)
{
                char nama[16];
                ksnprintf(nama, sizeof nama, "%s%s", c->name, c->root_only ? "*" : "");
                kprintf("  %-10s%s\n", nama, c->help);
            }
        return;
    }
    for (const cmd_t *c = get_cmds(); c->name; c++) {
        if (strcmp(argv[1], c->name) == 0) {
            kprintf("%s%s : %s\n", c->name, c->root_only ? " (hanya root)" : "", c->help);
            return;
        }
    }
    kprintf("help: '%s' bukan kelompok/perintah. Ketik 'help' untuk daftar.\n", argv[1]);
}

// about: tentang PrabroroOS
static void cmd_about(int argc, char **argv, const char *raw) {
    (void)argc; (void)argv; (void)raw;
    kprintf("PrabroroOS v1.0 - Mini OS x86 32-bit (ditulis dengan C + GNU Assembly)\n");
    kprintf("Fitur : bootloader sendiri, CLI, kernel thread, scheduler Round Robin\n");
    kprintf("        preemptive, mutex/semaphore, deteksi deadlock, heap allocator,\n");
    kprintf("        VFS+RAMFS, hak akses user.\n");
}

// clear: bersihkan layar
static void cmd_clear(int argc, char **argv, const char *raw) { (void)argc; (void)argv; (void)raw; console_clear(); }

// echo: cetak teks
static void cmd_echo(int argc, char **argv, const char *raw) {
    (void)argc; (void)argv;
    kprintf("%s\n", skip_words(raw, 1));
}

// uptime: lama OS menyala
static void cmd_uptime(int argc, char **argv, const char *raw) {
    (void)argc; (void)argv; (void)raw;
    uint32_t t = get_ticks(), s = t / TIMER_HZ;
    kprintf("Uptime: %u detik (%u tick, timer %d Hz)\n", s, t, TIMER_HZ);
    int aktif; uint32_t detik; int32_t selisih;
    sched_rtc_info(&aktif, &detik, &selisih);
    if (aktif) kprintf("Jam: disinkron ke RTC (%u pergantian detik), timer IRQ tertinggal %d ms\n", detik, selisih);
    else kprintf("Jam: RTC tidak tersedia, memakai timer IRQ saja\n");
}

// ps: snapshot thread; ps all juga menampilkan slot UNUSED
static void cmd_ps(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc > 1 && strcmp(argv[1], "all") != 0) {
        need_args("ps [all]");
        return;
    }
    ps_print(argc > 1);
}

// sched: info penjadwal dan jumlah context switch
static void cmd_sched(int argc, char **argv, const char *raw) {
    (void)argc; (void)argv; (void)raw;
    kprintf("Penjadwal    : Round Robin preemptive (antrian FIFO)\n");
    kprintf("Time slice   : %d tick = %d ms (timer PIT %d Hz, IRQ0)\n", QUANTUM_TICKS, QUANTUM_TICKS * 1000 / TIMER_HZ, TIMER_HZ);
    kprintf("Total tick   : %u, context switch: %u\n", get_ticks(), sched_switches());
    kprintf("Trace status : %s (log transisi; ps adalah snapshot saat ini)\n", sched_get_trace() ? "on" : "off");
    ps_print(0);
}

// trace: tampilkan atau sembunyikan perubahan status thread
static void cmd_trace(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("trace on|off"); return; }
    if (strcmp(argv[1], "on") != 0 && strcmp(argv[1], "off") != 0) {
        need_args("trace on|off");
        return;
    }
    sched_set_trace(strcmp(argv[1], "on") == 0);
    kprintf("Trace transisi thread: %s\n", sched_get_trace() ? "on" : "off");
    kprintf("Catatan: trace = riwayat event; jalankan 'ps' untuk status terkini.\n");
}



// kill: hentikan thread
static void cmd_kill(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("kill <tid>"); return; }
    if (taskq_owns_tid(atoi(argv[1]))) {
        kprintf("Thread ini milik sebuah tugas. Gunakan 'selesai <nomor>' untuk menghentikannya.\n");
        return;
    }
    int r = thread_kill(atoi(argv[1]));
    if (r == 0) kprintf("Thread %d dihentikan (TERMINATED)\n", atoi(argv[1]));
    else if (r == -2) kprintf("Thread ini tidak boleh dihentikan (shell/idle/diri sendiri)\n");
    else kprintf("Thread %d tidak ditemukan atau sudah selesai\n", atoi(argv[1]));
}




// Tabel pointer hasil malloc manual
#define SLOTS 16
static void *slot_ptr[SLOTS];
static uint32_t slot_size[SLOTS];

// mem: statistik memori
static void cmd_mem(int argc, char **argv, const char *raw) { (void)argc; (void)argv; (void)raw; mem_print(); }

// malloc: alokasi memori ke satu slot
static void cmd_malloc(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("malloc <byte>"); return; }
    int n = atoi(argv[1]);
    if (n <= 0) { kprintf("Ukuran tidak valid\n"); return; }
    int id = -1;
    for (int i = 0; i < SLOTS; i++) if (!slot_ptr[i]) { id = i; break; }
    if (id < 0) { kprintf("Tabel slot penuh (maks %d), gunakan 'free <id>'\n", SLOTS); return; }
    void *p = kmalloc((size_t)n);
    if (!p) { kprintf("OUT OF MEMORY: kmalloc(%d) mengembalikan NULL. Kernel tetap berjalan.\n", n); return; }
    memset(p, 0x5A, (size_t)n);
    slot_ptr[id] = p; slot_size[id] = (uint32_t)n;
    kprintf("Slot %d: %d byte dialokasikan di %p\n", id, n, p);
}

// free: bebaskan memori di satu slot
static void cmd_free(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("free <id slot>"); return; }
    int id = atoi(argv[1]);
    if (id < 0 || id >= SLOTS || !slot_ptr[id]) { kprintf("Slot %d kosong\n", id); return; }
    int r = kfree(slot_ptr[id]);
    kprintf("Slot %d: %u byte dibebaskan (%s)\n", id, slot_size[id], r == KFREE_OK ? "OK" : "gagal");
    slot_ptr[id] = NULL;
}

// memmap: peta semua blok heap (alamat, ukuran, status) dan gambar sebarannya
static void cmd_memmap(int argc, char **argv, const char *raw) {
    (void)raw;
    int all = argc >= 2 && strcmp(argv[1], "all") == 0;
    heap_stats_t st;
    heap_get_stats(&st);
    uint32_t total = (uint32_t)st.total;
    kprintf("Peta heap: alamat %p, total %u KB, %u blok\n", (void *)(uintptr_t)st.base, total / 1024, st.blocks);
    kprintf("  NO  ALAMAT       UKURAN  STATUS\n");
    char bar[65];
    memset(bar, '.', 64);
    bar[64] = 0;
    heap_block_t b;
    int n = 0, shown = 0;
    for (int i = 0; heap_block_at(i, &b) == 0; i++) {
        n++;
        if (b.used) {                                    // tandai bagian bar yang dipakai blok ini
            uint32_t c0 = (b.offset * 64u) / total, c1 = ((b.offset + b.span - 1) * 64u) / total;
            if (c1 > 63) c1 = 63;
            for (uint32_t c = c0; c <= c1; c++) bar[c] = '#';
        }
        if (all || shown < 14) {
            kprintf("  %-3d %p %8u  %s\n", i, b.addr, b.size, b.used ? "TERPAKAI" : "BEBAS");
            shown++;
        }
    }
    if (n > shown) kprintf("  ... %d blok lain disembunyikan (ketik: memmap all)\n", n - shown);
    kprintf("[%s]\n", bar);
    kprintf("# terpakai   . bebas   1 karakter = %u KB\n", total / 64 / 1024);
    kprintf("Terpakai %u blok, bebas %u blok, blok bebas terbesar %u byte\n",
            st.blocks - st.free_blocks, st.free_blocks, (uint32_t)st.largest_free);
}

// memslots: daftar slot hasil malloc manual (alamat dan ukuran)
static void cmd_memslots(int argc, char **argv, const char *raw) {
    (void)argc; (void)argv; (void)raw;
    int used = 0;
    uint32_t sum = 0;
    kprintf("SLOT  ALAMAT     UKURAN\n");
    for (int i = 0; i < SLOTS; i++) {
        if (!slot_ptr[i]) continue;
        kprintf("%-5d %p %u\n", i, slot_ptr[i], slot_size[i]);
        used++;
        sum += slot_size[i];
    }
    if (!used) kprintf("(semua slot kosong; gunakan: malloc <byte>)\n");
    kprintf("%d dari %d slot terpakai, total %u byte\n", used, SLOTS, sum);
}


// Penyangga untuk membaca isi berkas
static char fbuf[FILE_BUF + 1];

// Ubah izin berkas menjadi tulisan
static void perm_str(const vfs_stat_t *st, char *out) { vfs_perm_string(st->operm, st->gperm, out); }

// ls: daftar berkas
static void cmd_ls(int argc, char **argv, const char *raw) {
    (void)argc; (void)argv; (void)raw;
    vfs_stat_t st; char p[8];
    kprintf("IZIN    PEMILIK  UKURAN  NAMA\n");
    int n = 0;
    for (int i = 0; vfs_readdir(i, &st) == VFS_OK; i++, n++) {
        const char *o = auth_name(st.uid);
        perm_str(&st, p);
        kprintf("%s  %-8s %-7u %s\n", p, o ? o : "?", st.size, st.name);
    }
    uint32_t tot, fr, bs;
    vfs_statfs(&tot, &fr, &bs);
    kprintf("%d berkas, blok bebas %u/%u (@%u byte)\n", n, fr, tot, bs);
}

// Cetak hasil operasi berkas
static void report(const char *what, const char *name, int rc) {
    if (rc >= 0) kprintf("%s '%s': OK\n", what, name);
    else kprintf("%s '%s' gagal: %s\n", what, name, vfs_strerror(rc));
}

// create: buat berkas kosong
static void cmd_create(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("create <nama.txt>"); return; }
    report("create", argv[1], vfs_create(argv[1], auth_uid()));
}

// cat: tampilkan isi berkas
static void cmd_cat(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("cat <nama.txt>"); return; }
    int r = vfs_read(argv[1], fbuf, FILE_BUF, auth_uid());
    if (r < 0) { report("cat", argv[1], r); return; }
    fbuf[r] = 0;
    kprintf("%s", fbuf);
    if (r == 0 || fbuf[r - 1] != '\n') kprintf("\n");
}

// Dipakai write dan append; berkas dibuat otomatis jika belum ada
static void do_write(int argc, char **argv, const char *raw, int append) {
    if (argc < 3) { need_args(append ? "append <nama.txt> <teks>" : "write <nama.txt> <teks>   (gunakan \\n untuk baris baru; hanya .txt)"); return; }
    static char text[LINE_MAX];
    int len = unescape(skip_words(raw, 2), text, LINE_MAX);
    int r = vfs_write(argv[1], text, (uint32_t)len, append, auth_uid());
    if (r == VFS_ENOENT) {
        r = vfs_create(argv[1], auth_uid());
        if (r == VFS_OK) r = vfs_write(argv[1], text, (uint32_t)len, append, auth_uid());
    }
    if (r >= 0) kprintf("%s '%s': %d byte ditulis\n", append ? "append" : "write", argv[1], r);
    else report(append ? "append" : "write", argv[1], r);
}
// write: ganti seluruh isi berkas
static void cmd_write(int argc, char **argv, const char *raw) { do_write(argc, argv, raw, 0); }
// append: tambah isi di akhir berkas
static void cmd_append(int argc, char **argv, const char *raw) { do_write(argc, argv, raw, 1); }

// rm: hapus berkas
static void cmd_rm(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("rm <nama.txt>"); return; }
    report("rm", argv[1], vfs_delete(argv[1], auth_uid()));
}

// stat: rincian berkas
static void cmd_stat(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("stat <nama.txt>"); return; }
    vfs_stat_t st; char p[8];
    int r = vfs_stat(argv[1], &st);
    if (r < 0) { report("stat", argv[1], r); return; }
    perm_str(&st, p);
    const char *o = auth_name(st.uid);
    kprintf("Nama   : %s\nPemilik: %s (uid %d)\nIzin   : %s (%d%d)\nUkuran : %u byte, %u blok\nUbah   : tick %u\n",
            st.name, o ? o : "?", st.uid, p, st.operm, st.gperm, st.size, st.blocks, st.mtime);
}

// chmod: ubah izin berkas
static void cmd_chmod(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 3) { need_args("chmod <OG> <nama.txt>\n  contoh: chmod 64 file.txt (O=pemilik, G=lainnya; r=4 w=2 x=1)"); return; }
    report("chmod", argv[2], vfs_chmod(argv[2], atoi(argv[1]), auth_uid()));
}

// chown: ganti pemilik berkas (root)
static void cmd_chown(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 3) { need_args("chown <user> <nama.txt>"); return; }
    int u = auth_find(argv[1]);
    if (u < 0) { kprintf("Pengguna '%s' tidak ada\n", argv[1]); return; }
    report("chown", argv[2], vfs_chown(argv[2], u, auth_uid()));
}


// whoami: pengguna yang aktif
static void cmd_whoami(int argc, char **argv, const char *raw) {
    (void)argc; (void)argv; (void)raw;
    kprintf("%s (uid %d)\n", auth_name(auth_uid()), auth_uid());
}

// users: daftar pengguna
static void cmd_users(int argc, char **argv, const char *raw) {
    (void)argc; (void)argv; (void)raw;
    for (int i = 0; i < auth_user_count(); i++) {
        int uid; const char *n = auth_user_at(i, &uid);
        kprintf("  uid %-5d %s\n", uid, n);
    }
}

// su: pindah pengguna (non-root harus memasukkan password)
static void cmd_su(int argc, char **argv, const char *raw) {
    (void)raw;
    const char *target = argc >= 2 ? argv[1] : "root";
    if (auth_find(target) < 0) { kprintf("Pengguna '%s' tidak ada\n", target); return; }
    char pw[32] = "";
    if (auth_need_password(target)) { kprintf("Password untuk %s: ", target); readline(pw, sizeof(pw), 0); }
    if (auth_login(target, pw) == 0) kprintf("Sekarang sebagai %s (uid %d)\n", auth_name(auth_uid()), auth_uid());
    else kprintf("su: autentikasi gagal\n");
}

// Minta password dua kali agar tidak salah ketik
static void read_pw_twice(const char *prompt1, const char *prompt2, char *out, int max, int *ok) {
    char again[AUTH_PW_MAX + 1];
    kprintf("%s", prompt1); readline(out, max, 0);
    kprintf("%s", prompt2); readline(again, sizeof(again), 0);
    *ok = strcmp(out, again) == 0;
}

// adduser: tambah pengguna (root)
static void cmd_adduser(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("adduser <nama> [password]\n  (tanpa password: akan diminta, tidak tampil)"); return; }
    char pw[AUTH_PW_MAX + 1];
    if (argc >= 3) { strncpy(pw, argv[2], AUTH_PW_MAX); pw[AUTH_PW_MAX] = 0; }
    else {
        int same;
        read_pw_twice("Password baru: ", "Ulangi password: ", pw, sizeof(pw), &same);
        if (!same) { kprintf("adduser: password tidak sama, dibatalkan\n"); return; }
    }
    int r = auth_add(argv[1], pw);
    if (r > 0) kprintf("Pengguna '%s' dibuat (uid %d). Pindah dengan: su %s\n", argv[1], r, argv[1]);
    else kprintf("adduser gagal: %s\n", auth_strerror(r));
}

// deluser: hapus pengguna (root)
static void cmd_deluser(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("deluser <nama>"); return; }
    int uid = auth_find(argv[1]);
    int r = auth_del(argv[1]);
    if (r == AUTH_OK) kprintf("Pengguna '%s' (uid %d) dihapus.\n  Berkas miliknya tetap ada dengan pemilik '?'; ganti dengan chown.\n", argv[1], uid);
    else kprintf("deluser gagal: %s\n", auth_strerror(r));
}

// rename: ganti nama pengguna (root)
static void cmd_rename(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 3) { need_args("rename <nama lama> <nama baru>   (mengganti nama PENGGUNA)"); return; }
    int r = auth_rename(argv[1], argv[2]);
    if (r == AUTH_OK) kprintf("Pengguna '%s' kini bernama '%s' (uid %d tetap)\n", argv[1], argv[2], auth_find(argv[2]));
    else kprintf("rename gagal: %s\n", auth_strerror(r));
}

// passwd: ganti password; pengguna biasa hanya untuk dirinya sendiri
static void cmd_passwd(int argc, char **argv, const char *raw) {
    (void)raw;
    int me = auth_uid();
    const char *target = argc >= 2 ? argv[1] : auth_name(me);
    if (!target || auth_find(target) < 0) { kprintf("passwd: pengguna tidak ditemukan\n"); return; }
    if (me != AUTH_ROOT_UID && auth_find(target) != me) {
        kprintf("passwd: izin ditolak. Anda hanya boleh mengganti password sendiri.\n");
        return;
    }
    char pw[AUTH_PW_MAX + 1];
    if (me != AUTH_ROOT_UID) {
        kprintf("Password lama: "); readline(pw, sizeof(pw), 0);
        if (!auth_check_password(target, pw)) { kprintf("passwd: password lama salah\n"); return; }
    }
    int same;
    read_pw_twice("Password baru: ", "Ulangi password baru: ", pw, sizeof(pw), &same);
    if (!same) { kprintf("passwd: password tidak sama, tidak diubah\n"); return; }
    int r = auth_set_password(target, pw);
    if (r == AUTH_OK) kprintf("Password '%s' berhasil diganti\n", target);
    else kprintf("passwd gagal: %s\n", auth_strerror(r));
}

// reboot: mulai ulang
static void cmd_reboot(int argc, char **argv, const char *raw) {
    (void)argc; (void)argv; (void)raw;
    kprintf("Reboot...\n");
    for (volatile int i = 0; i < 1000000; i++) { }
    outb(0x64, 0xFE);
    for (;;) __asm__ volatile("hlt");
}

// halt: hentikan sistem
static void cmd_halt(int argc, char **argv, const char *raw) {
    (void)argc; (void)argv; (void)raw;
    kprintf("Sistem dihentikan. Aman untuk menutup QEMU.\n");
    outw(0xB004, 0x2000); outw(0x604, 0x2000);
    __asm__ volatile("cli");
    for (;;) __asm__ volatile("hlt");
}

// Ubah teks angka menjadi nilai; gagal jika ada karakter selain 0-9 atau kosong
static int parse_angka(const char *s, uint32_t *out) {
    if (!*s) return 0;
    uint32_t v = 0;
    for (const char *p = s; *p; p++) {
        if (*p < '0' || *p > '9') return 0;
        if (v > 100000) return 0;               // mencegah overflow; batas waktu dicek di taskq
        v = v * 10 + (uint32_t)(*p - '0');
    }
    *out = v;
    return 1;
}

// Terjemahkan kode hasil antrean menjadi pesan untuk pengguna
static void lapor_antrean(int r, const char *aksi) {
    switch (r) {
    case TQ_OK: break;
    case TQ_E_KOSONG:    kprintf("%s: mata kuliah dan keterangan wajib diisi. Tidak ada perubahan.\n", aksi); break;
    case TQ_E_PANJANG:   kprintf("%s: teks terlalu panjang (mata kuliah maks 23, keterangan maks 95 karakter).\n", aksi); break;
    case TQ_E_WAKTU:     kprintf("%s: waktu tidak valid (hari 0-24, jam 0-23, menit 0-59, minimal 1 menit).\n", aksi); break;
    case TQ_E_OOM:       kprintf("OUT OF MEMORY: %s gagal. Kernel tetap berjalan.\n", aksi); break;
    case TQ_E_TIDAK_ADA: kprintf("%s: nomor tugas tidak ada di antrean.\n", aksi); break;
    case TQ_E_IZIN:      kprintf("%s: izin ditolak. Hanya pemilik tugas atau root.\n", aksi); break;
    case TQ_E_PENUH:     kprintf("%s: antrean penuh (maks %d tugas aktif).\n", aksi, TQ_MAX_TUGAS); break;
    case TQ_E_THREAD:    kprintf("%s: thread tugas tidak tersedia. Coba lagi setelah ada tugas selesai.\n", aksi); break;
    case TQ_E_FORMAT:    kprintf("%s: karakter '|' tidak diizinkan.\n", aksi); break;
    default:             kprintf("%s: gagal (kode %d)\n", aksi, r);
    }
}

// tambah <matkul> <hari> <jam> <menit> <keterangan>: validasi, lalu buat tugas (thread baru)
static void cmd_tambah(int argc, char **argv, const char *raw) {
    if (argc < 6) {
        need_args("tambah <matkul> <hari> <jam> <menit> <keterangan>");
        kprintf("  contoh     : tambah Algoritma 2 5 30 Tugas bab sorting\n");
        kprintf("  matkul     : satu kata (pakai _ untuk spasi), wajib diisi\n");
        kprintf("  waktu      : hari, jam, menit berupa angka (jam 0-23, menit 0-59)\n");
        kprintf("  keterangan : deskripsi tugas, wajib diisi\n");
        return;
    }
    uint32_t hari, jam, menit;
    if (!parse_angka(argv[2], &hari) || !parse_angka(argv[3], &jam) || !parse_angka(argv[4], &menit)) {
        kprintf("tambah: hari, jam, dan menit harus berupa angka. Tugas TIDAK ditambahkan.\n");
        return;
    }
    int r = taskq_add(argv[1], hari, jam, menit, skip_words(raw, 5), auth_uid());
    if (r == TQ_OK) kprintf("Tugas ditambahkan ke antrean. Ketik 'semua antrean' untuk melihat urutannya.\n");
    else lapor_antrean(r, "tambah");
}

// semua antrean: daftar tugas aktif berurutan deadline
static void cmd_semua(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2 || strcmp(argv[1], "antrean") != 0) { need_args("semua antrean"); return; }
    taskq_list();
}

// selesai <nomor>: hentikan thread tugas dan bebaskan memorinya (pemilik atau root)
static void cmd_selesai(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("selesai <nomor_tugas>   (lihat nomornya dengan: semua antrean)"); return; }
    uint32_t n;
    if (!parse_angka(argv[1], &n)) { kprintf("selesai: nomor tugas harus berupa angka\n"); return; }
    int r = taskq_finish(n, auth_uid());
    if (r != TQ_OK) lapor_antrean(r, "selesai");
}

// ubah <nomor> <keterangan>: ubah keterangan tugas (pemilik atau root)
static void cmd_ubah(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 3) { need_args("ubah <nomor_tugas> <keterangan baru>"); return; }
    uint32_t n;
    if (!parse_angka(argv[1], &n)) { kprintf("ubah: nomor tugas harus berupa angka\n"); return; }
    int r = taskq_edit(n, skip_words(raw, 2), auth_uid());
    if (r == TQ_OK) kprintf("Keterangan tugas %u diubah\n", n);
    else lapor_antrean(r, "ubah");
}

// Penyangga untuk menulis dan membaca antrean sebagai berkas
static char tq_buf[4096];

// simpan <nama.txt>: tulis antrean aktif ke RAMFS (CRUD: create/update)
static void cmd_simpan(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("simpan <nama.txt>"); return; }
    int n = taskq_serialize(tq_buf, sizeof tq_buf);
    if (n < 0) { kprintf("simpan: antrean terlalu besar untuk satu berkas\n"); return; }
    int uid = auth_uid();
    int r = vfs_write(argv[1], tq_buf, (uint32_t)n, 0, uid);
    if (r == VFS_ENOENT) {
        r = vfs_create(argv[1], uid);
        if (r == VFS_OK) r = vfs_write(argv[1], tq_buf, (uint32_t)n, 0, uid);
    }
    if (r >= 0) kprintf("simpan '%s': %d byte, %d tugas aktif\n", argv[1], n, taskq_count());
    else report("simpan", argv[1], r);
}

// muat <nama.txt>: baca berkas (CRUD: read) lalu tambahkan tugasnya ke antrean
static void cmd_muat(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("muat <nama.txt>   (format per baris: matkul|menit|keterangan)"); return; }
    int uid = auth_uid();
    int r = vfs_read(argv[1], tq_buf, sizeof tq_buf - 1, uid);
    if (r < 0) { report("muat", argv[1], r); return; }
    tq_buf[r] = 0;
    int gagal = 0;
    int masuk = taskq_load(tq_buf, (uint32_t)r, uid, &gagal);
    kprintf("muat '%s': %d tugas dimasukkan, %d baris dilewati\n", argv[1], masuk, gagal);
}

// antrean: pengaturan dan pengujian antrean (khusus root)
static void cmd_antrean(int argc, char **argv, const char *raw) {
    (void)raw;
    const char *pakai = "antrean status | kunci on|off | urutan normal|terbalik | uji race [n] | uji mutex | uji deadlock | uji oom";
    if (argc < 2) { need_args(pakai); return; }
    if (strcmp(argv[1], "status") == 0) { taskq_status(); return; }
    if (strcmp(argv[1], "kunci") == 0 && argc >= 3) {
        if (strcmp(argv[2], "on") == 0) { taskq_set_kunci(1); return; }
        if (strcmp(argv[2], "off") == 0) { taskq_set_kunci(0); return; }
    }
    if (strcmp(argv[1], "urutan") == 0 && argc >= 3) {
        if (strcmp(argv[2], "normal") == 0) { taskq_set_urutan(0); return; }
        if (strcmp(argv[2], "terbalik") == 0) { taskq_set_urutan(1); return; }
    }
    if (strcmp(argv[1], "uji") == 0 && argc >= 3) {
        if (strcmp(argv[2], "race") == 0) {
            uint32_t n = 100;
            if (argc >= 4) {
                uint32_t v;
                if (!parse_angka(argv[3], &v) || v == 0 || v > TQ_UJI_MAKS) {
                    kprintf("antrean uji race: n harus 1-%d\n", TQ_UJI_MAKS);
                    return;
                }
                n = v;
            }
            taskq_uji_race(n);
            return;
        }
        if (strcmp(argv[2], "mutex") == 0) { taskq_uji_mutex(); return; }
        if (strcmp(argv[2], "deadlock") == 0) { taskq_uji_deadlock(); return; }
        if (strcmp(argv[2], "oom") == 0) { taskq_uji_oom(); return; }
    }
    need_args(pakai);
}

// debug <perintah>: jalankan perintah diagnostik lama (khusus root)
static void cmd_debug(int argc, char **argv, const char *raw) {
    if (auth_uid() != AUTH_ROOT_UID) {
        kprintf("debug: izin ditolak. Perintah diagnostik hanya untuk root.\n");
        return;
    }
    if (argc < 2) {
        kprintf("Perintah diagnostik (khusus root). Pakai: debug <perintah>\n  ");
        for (const cmd_t *c = get_cmds(); c->name; c++)
            if (strcmp(c->group, "debug") == 0) kprintf("%s ", c->name);
        kprintf("\n");
        return;
    }
    for (const cmd_t *c = get_cmds(); c->name; c++) {
        if (strcmp(c->group, "debug") == 0 && strcmp(c->name, argv[1]) == 0) {
            c->fn(argc - 1, argv + 1, skip_words(raw, 1));
            return;
        }
    }
    kprintf("debug: '%s' tidak dikenal. Ketik 'debug' untuk daftar.\n", argv[1]);
}

// memori: pemantau heap dengan progress bar (dibaca langsung dari alokator)
static void cmd_memori(int argc, char **argv, const char *raw) {
    (void)argc; (void)argv; (void)raw;
    heap_stats_t s;
    heap_get_stats(&s);
    uint32_t total = (uint32_t)s.total, used = (uint32_t)s.used, bebas = (uint32_t)s.free_bytes;
    uint32_t pct10 = total ? (used * 1000u) / total : 0;          // persen x10 (satu desimal)
    uint32_t isi = total ? (used * 40u) / total : 0;
    char bar[41];
    for (int i = 0; i < 40; i++) bar[i] = (uint32_t)i < isi ? '#' : '.';
    bar[40] = 0;
    kprintf("Total Memori Heap : %u KB (%u byte)\n", total / 1024, total);
    kprintf("Memori Terpakai   : %u byte\n", used);
    kprintf("Memori Tersedia   : %u byte\n", bebas);
    kprintf("Penggunaan        : %u.%u%%  [%s]\n", pct10 / 10, pct10 % 10, bar);
    kprintf("Tugas aktif       : %d  (lihat: semua antrean)\n", taskq_count());
    uint32_t aktif = s.allocs >= s.frees ? s.allocs - s.frees : 0;
    kprintf("Blok aktif        : %u blok (alokasi kumulatif=%u, dibebaskan=%u)\n",
            aktif, s.allocs, s.frees);
    kprintf("Kegagalan (OOM)   : %u kali\n", s.failed);
    kprintf("Integritas heap   : %s\n", heap_check() == 0 ? "OK" : "RUSAK");
}

// demo race [none|mutex] [n] | demo deadlock [fix]: skenario terpisah
static void cmd_demo(int argc, char **argv, const char *raw) {
    (void)raw;
    const char *pakai = "demo race [none|mutex] [n]  |  demo deadlock [fix]";
    if (argc < 2) { need_args(pakai); return; }
    if (strcmp(argv[1], "race") == 0) {
        int kunci = argc >= 3 && strcmp(argv[2], "mutex") == 0;
        uint32_t n = 1000;
        int arg_n = kunci ? 3 : (argc >= 3 && strcmp(argv[2], "none") == 0 ? 3 : 2);
        if (argc > arg_n) { uint32_t v; if (parse_angka(argv[arg_n], &v) && v > 0 && v <= 100000) n = v; }
        demo_race(kunci, n);
        return;
    }
    if (strcmp(argv[1], "deadlock") == 0) {
        demo_deadlock(argc >= 3 && strcmp(argv[2], "fix") == 0);
        return;
    }
    need_args(pakai);
}

// quantum [n]: lihat atau ubah quantum Round Robin (tick per giliran)
static void cmd_quantum(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) {
        kprintf("Quantum saat ini : %d tick = %d ms\n",
                sched_get_quantum(), sched_get_quantum() * 1000 / TIMER_HZ);
        kprintf("Pakai: quantum <tick>  (contoh: quantum 5, quantum 10, quantum 15)\n");
        return;
    }
    uint32_t n;
    if (!parse_angka(argv[1], &n) || n < 1 || n > 1000) {
        kprintf("quantum: nilai harus 1-1000\n"); return;
    }
    int lama = sched_get_quantum();
    sched_set_quantum((int)n);
    kprintf("Quantum diubah: %d tick (%d ms) -> %d tick (%d ms)\n",
            lama, lama * 1000 / TIMER_HZ, (int)n, (int)n * 1000 / TIMER_HZ);
    kprintf("Efek: thread kini mendapat giliran CPU selama %d ms sebelum dipaksa berpindah.\n", (int)n * 1000 / TIMER_HZ);
}

// Tabel semua perintah. Entri 'debug' hanya bisa dijalankan lewat: debug <perintah>
static const cmd_t cmds[] = {
    { "help", "umum", "help [kelompok|perintah] bantuan", 0, cmd_help },
    { "about", "umum", "tentang PrabroroOS", 0, cmd_about },
    { "clear", "umum", "bersihkan layar", 0, cmd_clear },
    { "echo", "umum", "cetak teks", 0, cmd_echo },
    { "uptime", "umum", "waktu sejak boot", 0, cmd_uptime },
    { "debug", "umum", "debug <perintah> jalankan perintah diagnostik lama (khusus root)", 0, cmd_debug },

    { "tambah", "tugas", "tambah <matkul> <hari> <jam> <menit> <keterangan>", 0, cmd_tambah },
    { "semua", "tugas", "semua antrean: daftar tugas urut deadline terdekat", 0, cmd_semua },
    { "selesai", "tugas", "selesai <nomor>: hentikan tugas (pemilik atau root)", 0, cmd_selesai },
    { "ubah", "tugas", "ubah <nomor> <keterangan>: ubah keterangan (pemilik atau root)", 0, cmd_ubah },
    { "ps", "tugas", "ps [all]: status thread tiap tugas", 0, cmd_ps },
    { "antrean", "tugas", "antrean status|kunci on|off|urutan normal|terbalik|uji race|mutex|deadlock|oom", 1, cmd_antrean },

    { "simpan", "berkas", "simpan <nama.txt>: tulis antrean ke berkas", 0, cmd_simpan },
    { "muat", "berkas", "muat <nama.txt>: baca tugas dari berkas", 0, cmd_muat },
    { "lihat", "berkas", "lihat <nama.txt>: baca isi berkas", 0, cmd_cat },
    { "hapus", "berkas", "hapus <nama.txt>: hapus berkas", 0, cmd_rm },


    { "memori", "memori", "memori: total, terpakai, tersedia, progress bar", 0, cmd_memori },

    { "whoami", "user", "pengguna aktif", 0, cmd_whoami },
    { "users", "user", "daftar pengguna", 0, cmd_users },
    { "su", "user", "su [user] ganti pengguna", 0, cmd_su },
    { "adduser", "user", "adduser <nama> [password] tambah pengguna", 1, cmd_adduser },
    { "deluser", "user", "deluser <nama> hapus pengguna", 1, cmd_deluser },
    { "rename",  "user", "rename <lama> <baru> ganti nama pengguna", 1, cmd_rename },
    { "passwd",  "user", "passwd [nama] ganti password (sendiri, atau root untuk siapa saja)", 0, cmd_passwd },

    { "reboot", "sistem", "mulai ulang", 1, cmd_reboot },
    { "halt", "sistem", "matikan sistem", 1, cmd_halt },

    // Perintah diagnostik lama: hanya lewat 'debug <perintah>', khusus root
    { "demo", "debug", "demo race [none|mutex] [n] | demo deadlock [fix]: skenario terpisah", 0, cmd_demo },
    { "quantum", "debug", "quantum [n]: lihat atau ubah quantum Round Robin", 0, cmd_quantum },
    { "sched", "debug", "info penjadwal & statistik", 0, cmd_sched },
    { "trace", "debug", "trace on|off perubahan status thread", 0, cmd_trace },
    { "kill", "debug", "kill <tid> hentikan thread", 0, cmd_kill },
    { "mem", "debug", "statistik heap", 0, cmd_mem },
    { "memmap", "debug", "memmap [all] peta blok heap", 0, cmd_memmap },
    { "memslots", "debug", "memslots daftar slot hasil malloc", 0, cmd_memslots },
    { "malloc", "debug", "malloc <byte> alokasi memori", 0, cmd_malloc },
    { "free", "debug", "free <slot> bebaskan memori", 0, cmd_free },
    { "ls", "debug", "daftar berkas", 0, cmd_ls },
    { "create", "debug", "create <nama.txt> buat berkas kosong", 0, cmd_create },
    { "write", "debug", "write <nama.txt> <teks> tulis/ganti isi", 0, cmd_write },
    { "append", "debug", "append <nama.txt> <teks> tambah isi", 0, cmd_append },
    { "cat", "debug", "cat <nama.txt> baca berkas", 0, cmd_cat },
    { "rm", "debug", "rm <nama.txt> hapus berkas", 0, cmd_rm },
    { "stat", "debug", "stat <nama.txt> detail berkas", 0, cmd_stat },
    { "chmod", "debug", "chmod <OG> <nama.txt> ubah izin", 0, cmd_chmod },
    { "chown", "debug", "chown <user> <nama.txt> ganti pemilik", 1, cmd_chown },
    { NULL, NULL, NULL, 0, NULL }
};

// Akses tabel perintah dari fungsi di atas
static const cmd_t *get_cmds(void) { return cmds; }

// Loop utama: baca perintah, cek izin, lalu jalankan
void shell_run(void) {
    char line[LINE_MAX], raw[LINE_MAX];
    char *argv[MAX_ARGS];
    kprintf("Ketik 'help' untuk melihat daftar perintah dan rincian fitur.\n\n");
    for (;;) {
        thread_reap();
        int uid = auth_uid();
        console_setcolor(uid == 0 ? C_LRED : C_LGREEN, C_BLACK);
        kprintf("%s@prabroro", auth_name(uid) ? auth_name(uid) : "?");
        console_setcolor(C_WHITE, C_BLACK);
        kprintf(":%s ", uid == 0 ? "#" : "$");
        console_setcolor(C_LGREY, C_BLACK);
        if (readline(line, LINE_MAX, 1) == 0) continue;
        strcpy(raw, line);
        int argc = tokenize(line, argv, MAX_ARGS);
        if (argc == 0) continue;
        const cmd_t *c;
        for (c = cmds; c->name; c++) if (strcmp(c->name, argv[0]) == 0 && strcmp(c->group, "debug") != 0) break;
        if (!c->name) { kprintf("%s: perintah tidak dikenal. Ketik 'help'.\n", argv[0]); continue; }
        // Perintah khusus root ditolak untuk pengguna lain
        if (c->root_only && uid != AUTH_ROOT_UID) {
            kprintf("%s: izin ditolak. Perintah ini hanya untuk root (gunakan 'su').\n", c->name);
            continue;
        }
        c->fn(argc, argv, raw);
    }
}
