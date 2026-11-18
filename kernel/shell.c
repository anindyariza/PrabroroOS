// shell.c - antarmuka perintah (CLI) prabroro-sh
#include "shell.h"
#include "console.h"
#include "thread.h"
#include "sync.h"
#include "heap.h"
#include "vfs.h"
#include "auth.h"
#include "demos.h"
#include "lib.h"
#include "arch.h"
#include "taskq.h"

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
    { "thread", "thread, status, dan penjadwal" },
    { "sync",   "sinkronisasi: race condition & deadlock" },
    { "tugas",  "antrean tugas EDF (deadline terdekat didahulukan)" },
    { "memori", "alokator memori dinamis" },
    { "berkas", "sistem berkas (CRUD, izin)" },
    { "user",   "pengguna & hak akses" },
    { "sistem", "reboot / matikan" },
    { NULL, NULL }
};

// Cetak nama perintah satu kelompok (bintang = khusus root)
static void print_group_names(const char *g) {
    for (const cmd_t *c = get_cmds(); c->name; c++)
        if (strcmp(c->group, g) == 0) kprintf("%s%s ", c->name, c->root_only ? "*" : "");
}

// help: ringkasan, help <kelompok>, atau help <perintah>
static void cmd_help(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) {
        kprintf("Bantuan PrabroroOS. Ketik 'help <kelompok>' untuk rincian ('*' = hanya root)\n");
        for (int i = 0; groups[i].name; i++) {
            kprintf("  %-7s ", groups[i].name);
            print_group_names(groups[i].name);
            kprintf("\n");
        }
        return;
    }
    for (int i = 0; groups[i].name; i++) {
        if (strcmp(argv[1], groups[i].name) != 0) continue;
        kprintf("[%s] %s\n", groups[i].name, groups[i].desc);
        for (const cmd_t *c = get_cmds(); c->name; c++)
            if (strcmp(c->group, groups[i].name) == 0)
                kprintf("  %-9s%c %s\n", c->name, c->root_only ? '*' : ' ', c->help);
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

// threads: demo dua thread
static void cmd_threads(int argc, char **argv, const char *raw) { (void)argc; (void)argv; (void)raw; demo_threads(); }

// sleep: shell tidur sekian milidetik
static void cmd_sleep(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("sleep <ms>"); return; }
    kprintf("shell tidur %d ms (status WAITING)...\n", atoi(argv[1]));
    thread_sleep((uint32_t)atoi(argv[1]));
    kprintf("bangun (status READY -> RUNNING)\n");
}

// kill: hentikan thread
static void cmd_kill(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("kill <tid>"); return; }
    if (atoi(argv[1]) == taskq_tid()) {
        kprintf("Thread penghitung antrean tugas dilindungi (tidak boleh di-kill)\n");
        return;
    }
    int r = thread_kill(atoi(argv[1]));
    if (r == 0) kprintf("Thread %d dihentikan (TERMINATED)\n", atoi(argv[1]));
    else if (r == -2) kprintf("Thread ini tidak boleh dihentikan (shell/idle/diri sendiri)\n");
    else kprintf("Thread %d tidak ditemukan atau sudah selesai\n", atoi(argv[1]));
}

// race: demo race condition (tanpa dan dengan pengunci)
static void cmd_race(int argc, char **argv, const char *raw) {
    (void)raw;
    int iters = 5000;
    if (argc >= 3) iters = atoi(argv[2]);
    if (argc < 2) { demo_race(0, iters); demo_race(1, iters); demo_race(2, iters); return; }
    if (strcmp(argv[1], "none") == 0) demo_race(0, iters);
    else if (strcmp(argv[1], "mutex") == 0) demo_race(1, iters);
    else if (strcmp(argv[1], "sem") == 0) demo_race(2, iters);
    else need_args("race [none|mutex|sem] [iterasi]\n  (tanpa argumen: bandingkan none, mutex, dan semaphore)");
}

// deadlock: uji deadlock + recovery atau pencegahan dengan lock ordering
static void cmd_deadlock(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc > 1 && strcmp(argv[1], "fix") != 0) {
        need_args("deadlock [fix]");
        return;
    }
    demo_deadlock(argc >= 2);
}

static void cmd_synctest(int argc, char **argv, const char *raw) {
    (void)argc; (void)argv; (void)raw;
    demo_sync_test();
}
static void cmd_selftest(int argc, char **argv, const char *raw) {
    (void)argc; (void)argv; (void)raw;
    demo_selftest();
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

// memtest: uji alokator sampai kehabisan memori
static void cmd_memtest(int argc, char **argv, const char *raw) { (void)argc; (void)argv; (void)raw; demo_memtest(); }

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

// fstest: uji otomatis buat, baca, ubah, hapus
static void cmd_fstest(int argc, char **argv, const char *raw) { (void)argc; (void)argv; (void)raw; demo_fstest(); }
// acltest: uji otomatis hak akses
static void cmd_acltest(int argc, char **argv, const char *raw) { (void)argc; (void)argv; (void)raw; demo_acltest(); }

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

// tambah <matkul> <hari> <jam> <menit> <keterangan>: validasi dulu, baru masuk antrean
static void cmd_tambah(int argc, char **argv, const char *raw) {
    if (argc < 6) {
        need_args("tambah <matkul> <hari> <jam> <menit> <keterangan>");
        kprintf("  contoh : tambah Algoritma 2 5 30 Tugas bab sorting\n");
        kprintf("  matkul : satu kata (pakai _ untuk spasi), wajib diisi\n");
        kprintf("  waktu  : hari, jam, menit berupa angka (jam 0-23, menit 0-59)\n");
        kprintf("  keterangan : deskripsi tugas, wajib diisi\n");
        return;
    }
    uint32_t hari, jam, menit;
    if (!parse_angka(argv[2], &hari) || !parse_angka(argv[3], &jam) || !parse_angka(argv[4], &menit)) {
        kprintf("tambah: hari, jam, dan menit harus berupa angka. Tugas TIDAK ditambahkan.\n");
        return;
    }
    const char *ket = skip_words(raw, 5);
    switch (taskq_add(argv[1], hari, jam, menit, ket)) {
    case TQ_OK:
        kprintf("Tugas ditambahkan ke antrean. Ketik 'semua antrean' untuk melihat urutannya.\n");
        break;
    case TQ_E_KOSONG:
        kprintf("tambah: mata kuliah dan keterangan wajib diisi. Tugas TIDAK ditambahkan.\n");
        break;
    case TQ_E_PANJANG:
        kprintf("tambah: teks terlalu panjang (mata kuliah maks 23, keterangan maks 95 karakter).\n");
        break;
    case TQ_E_WAKTU:
        kprintf("tambah: waktu tidak valid (hari 0-24, jam 0-23, menit 0-59, minimal 1 menit). TIDAK ditambahkan.\n");
        break;
    case TQ_E_OOM:
        kprintf("OUT OF MEMORY: tugas tidak dapat ditambahkan. Kernel tetap berjalan.\n");
        break;
    default:
        kprintf("tambah: gagal (kode tidak dikenal)\n");
    }
}

// semua antrean: daftar tugas aktif berurutan deadline
static void cmd_semua(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2 || strcmp(argv[1], "antrean") != 0) { need_args("semua antrean"); return; }
    taskq_list();
}

// selesai <nomor>: hapus tugas dari antrean dan bebaskan memorinya
static void cmd_selesai(int argc, char **argv, const char *raw) {
    (void)raw;
    if (argc < 2) { need_args("selesai <nomor_tugas>   (lihat nomornya dengan: semua antrean)"); return; }
    uint32_t n;
    if (!parse_angka(argv[1], &n)) { kprintf("selesai: nomor tugas harus berupa angka\n"); return; }
    if (taskq_finish(n) != TQ_OK) kprintf("selesai: tugas nomor %u tidak ada di antrean\n", n);
}

// meminfo / memori: pemantau heap dengan progress bar (dibaca langsung dari alokator)
static void cmd_meminfo(int argc, char **argv, const char *raw) {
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
    kprintf("Statistik         : alokasi=%u, free=%u, OOM=%u, integritas=%s\n",
            s.allocs, s.frees, s.failed, heap_check() == 0 ? "OK" : "RUSAK");
}

// Tabel semua perintah
static const cmd_t cmds[] = {
    { "help", "umum", "help [kelompok|perintah] bantuan", 0, cmd_help },
    { "about", "umum", "tentang PrabroroOS", 0, cmd_about },
    { "clear", "umum", "bersihkan layar", 0, cmd_clear },
    { "echo", "umum", "cetak teks", 0, cmd_echo },
    { "uptime", "umum", "waktu sejak boot", 0, cmd_uptime },
    { "ps", "thread", "ps [all] snapshot status thread (all menampilkan slot kosong)", 0, cmd_ps },
    { "sched", "thread", "info penjadwal & statistik", 0, cmd_sched },
    { "threads", "thread", "uji lifecycle scheduler + trace status thread", 0, cmd_threads },
    { "trace", "thread", "trace on|off perubahan status thread", 1, cmd_trace },
    { "sleep", "thread", "tidur <ms> (demo status WAITING)", 0, cmd_sleep },
    { "kill", "thread", "kill <tid> hentikan thread", 1, cmd_kill },
    { "race", "sync", "race [none|mutex|sem] [n] uji shared-memory", 0, cmd_race },
    { "synctest", "sync", "uji otomatis race, mutex, dan semaphore", 0, cmd_synctest },
    { "deadlock", "sync", "deadlock [fix] uji deadlock + recovery/lock ordering", 0, cmd_deadlock },
    { "selftest", "sistem", "uji otomatis thread, sinkronisasi, deadlock, dan heap", 0, cmd_selftest },
    { "mem", "memori", "statistik heap", 0, cmd_mem },
    { "memmap", "memori", "memmap [all] peta blok heap", 0, cmd_memmap },
    { "memslots", "memori", "memslots daftar slot hasil malloc", 0, cmd_memslots },
    { "malloc", "memori", "malloc <byte> alokasi memori", 0, cmd_malloc },
    { "free", "memori", "free <slot> bebaskan memori", 0, cmd_free },
    { "memtest", "memori", "uji alokator + Out of Memory", 0, cmd_memtest },
    { "memori", "memori", "memori: total, terpakai, tersedia, progress bar (real-time)", 0, cmd_meminfo },
    { "meminfo", "memori", "meminfo: alias dari memori", 0, cmd_meminfo },
    { "tambah", "tugas", "tambah <matkul> <hari> <jam> <menit> <keterangan> tugas baru", 0, cmd_tambah },
    { "semua", "tugas", "semua antrean daftar tugas urut deadline terdekat", 0, cmd_semua },
    { "selesai", "tugas", "selesai <nomor> tandai tugas selesai, memori dibebaskan", 0, cmd_selesai },
    { "ls", "berkas", "daftar berkas", 0, cmd_ls },
    { "create", "berkas", "create <nama.txt> buat berkas kosong (.txt saja)", 0, cmd_create },
    { "write", "berkas", "write <nama.txt> <teks> tulis/ganti isi (.txt saja)", 0, cmd_write },
    { "append", "berkas", "append <nama.txt> <teks> tambah isi (.txt saja)", 0, cmd_append },
    { "cat", "berkas", "cat <nama.txt> baca berkas", 0, cmd_cat },
    { "rm", "berkas", "rm <nama.txt> hapus berkas", 0, cmd_rm },
    { "stat", "berkas", "stat <nama.txt> detail berkas", 0, cmd_stat },
    { "chmod", "berkas", "chmod <OG> <nama.txt> ubah izin", 0, cmd_chmod },
    { "chown", "berkas", "chown <user> <nama.txt> ganti pemilik", 1, cmd_chown },
    { "fstest", "berkas", "uji otomatis CRUD berkas", 0, cmd_fstest },
    { "whoami", "user", "pengguna aktif", 0, cmd_whoami },
    { "users", "user", "daftar pengguna", 0, cmd_users },
    { "su", "user", "su [user] ganti pengguna", 0, cmd_su },
    { "acltest", "user", "uji otomatis hak akses", 0, cmd_acltest },
    { "adduser", "user", "adduser <nama> [password] tambah pengguna", 1, cmd_adduser },
    { "deluser", "user", "deluser <nama> hapus pengguna", 1, cmd_deluser },
    { "rename",  "user", "rename <lama> <baru> ganti nama pengguna", 1, cmd_rename },
    { "passwd",  "user", "passwd [nama] ganti password (sendiri, atau root untuk siapa saja)", 0, cmd_passwd },
    { "reboot", "sistem", "mulai ulang", 1, cmd_reboot },
    { "halt", "sistem", "matikan sistem", 1, cmd_halt },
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
        for (c = cmds; c->name; c++) if (strcmp(c->name, argv[0]) == 0) break;
        if (!c->name) { kprintf("%s: perintah tidak dikenal. Ketik 'help'.\n", argv[0]); continue; }
        // Perintah khusus root ditolak untuk pengguna lain
        if (c->root_only && uid != AUTH_ROOT_UID) {
            kprintf("%s: izin ditolak. Perintah ini hanya untuk root (gunakan 'su').\n", c->name);
            continue;
        }
        c->fn(argc, argv, raw);
    }
}
