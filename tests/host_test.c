// host_test.c - uji unit di komputer biasa: printf, heap, VFS, hak akses, dan pengguna
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "heap.h"
#include "vfs.h"
#include "auth.h"
#include "lib.h"

// Penghitung hasil uji
static int fails, total;
#define CHECK(c) do { total++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// Pengganti fungsi kernel supaya kode bisa diuji di luar OS
uint32_t get_ticks(void) { return 42; }
void console_putc(char c) { putchar(c); }

// Uji format printf
static void test_printf(void) {
    char b[64];
    ksnprintf(b, sizeof b, "%d|%5d|%-5d|%05d|%u", -42, 42, 42, 42, 4000000000u);
    CHECK(strcmp(b, "-42|   42|42   |00042|4000000000") == 0);
    ksnprintf(b, sizeof b, "%x|%X|%08x|%c|%s|%-6s|%5s|%%", 255, 255, 0xBEEF, 'Z', "hi", "ab", "cd");
    CHECK(strcmp(b, "ff|FF|0000beef|Z|hi|ab    |   cd|%") == 0);
    ksnprintf(b, sizeof b, "%d", (int)0x80000000);
    CHECK(strcmp(b, "-2147483648") == 0);
    ksnprintf(b, sizeof b, "%s", (char *)0);
    CHECK(strcmp(b, "(null)") == 0);
    int n = ksnprintf(b, 5, "abcdefgh");
    CHECK(n == 8 && strcmp(b, "abcd") == 0);
}

// Uji alokator: alokasi, free, gabung blok, Out of Memory, uji acak
static void test_heap(void) {
    size_t sz = 1 << 20;
    void *mem = aligned_alloc(16, sz);
    heap_init(mem, sz);
    heap_stats_t s0, s1;
    heap_get_stats(&s0);
    CHECK(s0.used == 0 && s0.free_blocks == 1 && s0.total == sz && heap_check() == 0);

    void *a = kmalloc(100), *b = kmalloc(200), *c = kmalloc(300);
    CHECK(a && b && c && a != b && b != c);
    memset(a, 1, 100); memset(b, 2, 200); memset(c, 3, 300);
    CHECK(((uint8_t *)a)[99] == 1 && ((uint8_t *)b)[0] == 2 && ((uint8_t *)c)[299] == 3);
    CHECK(kfree((uint8_t *)a + 8) == KFREE_INVALID); // pointer di tengah payload bukan pointer alokasi
    CHECK(heap_check() == 0);
    heap_get_stats(&s1);
    CHECK(s1.used == 104 + 200 + 304 && heap_check() == 0);

    // peta blok: berurutan tanpa celah, jumlah ukuran = total heap
    heap_block_t hb;
    uint32_t sum = 0;
    int nb = 0, nused = 0;
    for (int i = 0; heap_block_at(i, &hb) == 0; i++) { CHECK(hb.offset == sum); sum += hb.span; nb++; nused += hb.used; }
    CHECK(nb == 4 && nused == 3 && sum == sz);
    CHECK(heap_block_at(0, &hb) == 0 && hb.addr == a && hb.size == 104 && hb.used);
    CHECK(heap_block_at(4, &hb) == -1 && heap_block_at(-1, &hb) == -1);

    CHECK(kfree(b) == KFREE_OK);
    CHECK(heap_block_at(1, &hb) == 0 && !hb.used && hb.size == 200);   // lubang bebas di tengah
    void *d = kmalloc(150);
    CHECK(d == b);
    CHECK(kfree(a) == KFREE_OK && kfree(c) == KFREE_OK && kfree(d) == KFREE_OK);
    heap_get_stats(&s1);
    CHECK(s1.used == 0 && s1.free_blocks == 1 && s1.free_bytes == s0.free_bytes);

    CHECK(kfree(a) == KFREE_DOUBLE || kfree(a) == KFREE_INVALID);
    CHECK(kfree((void *)0x10) == KFREE_INVALID);
    CHECK(kfree(NULL) == KFREE_INVALID);
    CHECK(heap_check() == 0);

    void *p[64]; int n = 0;
    while (n < 64 && (p[n] = kmalloc(64 * 1024))) n++;
    CHECK(n > 0 && n < 64);
    CHECK(kmalloc(64 * 1024) == NULL);
    CHECK(kmalloc(0x7FFFFFF0u) == NULL);
    CHECK(kmalloc(0) == NULL);
    heap_get_stats(&s1);
    CHECK(s1.failed >= 2 && heap_check() == 0);
    for (int i = 1; i < n; i += 2) CHECK(kfree(p[i]) == KFREE_OK);
    CHECK(heap_check() == 0);
    for (int i = 0; i < n; i += 2) CHECK(kfree(p[i]) == KFREE_OK);
    heap_get_stats(&s1);
    CHECK(s1.used == 0 && s1.free_blocks == 1 && s1.free_bytes == s0.free_bytes);

    srand(1);
    struct { uint8_t *p; size_t n; uint8_t pat; } t[128] = {0};
    for (int it = 0; it < 20000; it++) {
        int i = rand() % 128;
        if (t[i].p) {
            for (size_t k = 0; k < t[i].n; k++) if (t[i].p[k] != t[i].pat) { CHECK(!"korupsi data"); break; }
            CHECK(kfree(t[i].p) == KFREE_OK);
            t[i].p = NULL;
        } else {
            t[i].n = 1 + (size_t)(rand() % 2000);
            t[i].p = kmalloc(t[i].n);
            if (t[i].p) { t[i].pat = (uint8_t)rand(); memset(t[i].p, t[i].pat, t[i].n); }
        }
    }
    CHECK(heap_check() == 0);
    for (int i = 0; i < 128; i++) if (t[i].p) kfree(t[i].p);
    heap_get_stats(&s1);
    CHECK(s1.used == 0 && s1.free_blocks == 1);
    free(mem);
}

// Uji berkas: buat, baca, ubah, hapus, batas ruang, dan izin akses
static void test_vfs(void) {
    static char buf[9000];
    vfs_init();
    auth_init();
    int root = 0, prabowo = auth_find("prabowo"), teddy = auth_find("teddy");
    vfs_stat_t st;
    CHECK(prabowo == 1000 && teddy == 1001);

    CHECK(vfs_create("a.txt", root) == VFS_OK);
    CHECK(vfs_create("a.txt", root) == VFS_EEXIST);
    CHECK(vfs_write("a.txt", "hello", 5, 0, root) == 5);
    memset(buf, 0, sizeof buf);
    CHECK(vfs_read("a.txt", buf, 100, root) == 5 && strcmp(buf, "hello") == 0);
    CHECK(vfs_write("a.txt", "WORLD!!", 7, 0, root) == 7);
    memset(buf, 0, sizeof buf);
    CHECK(vfs_read("a.txt", buf, 100, root) == 7 && strcmp(buf, "WORLD!!") == 0);
    CHECK(vfs_write("a.txt", "++", 2, 1, root) == 2);
    memset(buf, 0, sizeof buf);
    CHECK(vfs_read("a.txt", buf, 100, root) == 9 && strcmp(buf, "WORLD!!++") == 0);
    CHECK(vfs_delete("a.txt", root) == VFS_OK);
    CHECK(vfs_read("a.txt", buf, 100, root) == VFS_ENOENT);
    CHECK(vfs_delete("a.txt", root) == VFS_ENOENT);

    CHECK(vfs_create("", root) == VFS_EINVAL);
    CHECK(vfs_create("a b", root) == VFS_EINVAL);
    CHECK(vfs_create("a/b", root) == VFS_EINVAL);
    CHECK(vfs_create("namayangsangatpanjangsekalilebih.txt", root) == VFS_EINVAL);
    CHECK(vfs_create("a.pdf", root) == VFS_EEXT);
    CHECK(vfs_create("catatan.md", root) == VFS_EEXT);
    CHECK(vfs_create("gambar.png", root) == VFS_EEXT);
    CHECK(vfs_create("UPPER.TXT", root) == VFS_EEXT);
    CHECK(vfs_create(".txt", root) == VFS_EINVAL);
    CHECK(vfs_write("a.pdf", "x", 1, 0, root) == VFS_EEXT);
    CHECK(vfs_read("a.pdf", buf, sizeof(buf), root) == VFS_EEXT);
    CHECK(vfs_delete("a.pdf", root) == VFS_EEXT);
    CHECK(vfs_stat("a.pdf", &st) == VFS_EEXT);

    CHECK(vfs_create("big.txt", root) == VFS_OK);
    static char data[5000], back[5000];
    for (int i = 0; i < 5000; i++) data[i] = (char)('A' + i % 26);
    CHECK(vfs_write("big.txt", data, 5000, 0, root) == 5000);
    CHECK(vfs_read("big.txt", back, 5000, root) == 5000 && memcmp(data, back, 5000) == 0);
    CHECK(vfs_write("big.txt", data, 2000, 1, root) == 2000);
    CHECK(vfs_read("big.txt", back, 5000, root) == 5000);
    char big2[8200]; memset(big2, 'x', sizeof big2);
    CHECK(vfs_write("big.txt", big2, 8200, 0, root) == VFS_EFBIG);
    CHECK(vfs_read("big.txt", back, 5000, root) == 5000 && memcmp(data, back, 5000) == 0);
    uint32_t tot, fr, bs;
    vfs_statfs(&tot, &fr, &bs);
    CHECK(fr == tot - 14);
    CHECK(vfs_delete("big.txt", root) == VFS_OK);
    vfs_statfs(&tot, &fr, &bs);
    CHECK(fr == tot);

    char name[16]; int made = 0;
    for (int i = 0; i < 32; i++) { snprintf(name, sizeof name, "f%d.txt", i); if (vfs_create(name, root) == VFS_OK) made++; }
    CHECK(made == 32);
    CHECK(vfs_create("extra.txt", root) == VFS_ENOSPC);
    int ok_blocks = 0;
    for (int i = 0; i < 32; i++) { snprintf(name, sizeof name, "f%d.txt", i); if (vfs_write(name, data, 5000, 0, root) == 5000) ok_blocks++; else break; }
    CHECK(ok_blocks == 25);
    CHECK(vfs_write("f25.txt", data, 5000, 0, root) == VFS_ENOSPC);
    CHECK(vfs_write("f25.txt", "x", 1, 0, root) == 1);
    for (int i = 0; i < 32; i++) { snprintf(name, sizeof name, "f%d.txt", i); CHECK(vfs_delete(name, root) == VFS_OK); }
    vfs_statfs(&tot, &fr, &bs);
    CHECK(fr == tot);

    CHECK(vfs_create("pub.txt", root) == VFS_OK && vfs_write("pub.txt", "p", 1, 0, root) == 1);
    CHECK(vfs_read("pub.txt", buf, 10, prabowo) == 1);
    CHECK(vfs_write("pub.txt", "x", 1, 0, prabowo) == VFS_EACCES);
    CHECK(vfs_delete("pub.txt", prabowo) == VFS_EACCES);
    CHECK(vfs_chmod("pub.txt", 60, root) == VFS_OK);
    CHECK(vfs_read("pub.txt", buf, 10, prabowo) == VFS_EACCES);
    CHECK(vfs_read("pub.txt", buf, 10, root) == 1);
    CHECK(vfs_chmod("pub.txt", 66, prabowo) == VFS_EACCES);
    CHECK(vfs_chown("pub.txt", prabowo, prabowo) == VFS_EACCES);
    CHECK(vfs_chown("pub.txt", prabowo, root) == VFS_OK);
    CHECK(vfs_read("pub.txt", buf, 10, prabowo) == 1);
    CHECK(vfs_write("pub.txt", "y", 1, 0, prabowo) == 1);
    CHECK(vfs_read("pub.txt", buf, 10, teddy) == VFS_EACCES);
    CHECK(vfs_chmod("pub.txt", 78, prabowo) == VFS_EINVAL);
    CHECK(vfs_delete("pub.txt", teddy) == VFS_EACCES);
    CHECK(vfs_delete("pub.txt", prabowo) == VFS_OK);

    CHECK(vfs_create("g.txt", prabowo) == VFS_OK);
    CHECK(vfs_write("g.txt", "z", 1, 0, prabowo) == 1);
    CHECK(vfs_write("g.txt", "z", 1, 1, root) == 1);
    CHECK(vfs_stat("g.txt", &st) == VFS_OK && st.uid == prabowo && st.size == 2 && st.operm == 6 && st.gperm == 4);
    int cnt = 0; for (int i = 0; vfs_readdir(i, &st) == VFS_OK; i++) cnt++;
    CHECK(cnt == 1);
}

// Uji login dan password
static void test_auth(void) {
    auth_init();
    CHECK(auth_uid() == 0);
    CHECK(auth_login("prabowo", "") == 0 && auth_uid() == 1000);
    CHECK(auth_login("root", "salah") == -1 && auth_uid() == 1000);
    CHECK(auth_login("root", "root123") == 0 && auth_uid() == 0);
    auth_set_uid(1000);
    CHECK(auth_login("teddy", "prabowo") == -1);
    CHECK(auth_login("teddy", "teddy") == 0 && auth_uid() == 1001);
    CHECK(auth_login("tidakada", "x") == -1);
    CHECK(auth_find("tidakada") == -1 && auth_name(1000) && strcmp(auth_name(1000), "prabowo") == 0);
}

// Uji tambah, hapus, ganti nama, dan ganti password pengguna
static void test_auth_manage(void) {
    auth_init();
    CHECK(auth_user_count() == 3);
    int u = auth_add("dina", "rahasia");
    CHECK(u == 1002 && auth_find("dina") == 1002 && auth_user_count() == 4);
    CHECK(auth_add("dina", "x") == AUTH_EEXIST);
    CHECK(auth_add("teddy", "x") == AUTH_EEXIST);
    CHECK(auth_add("", "x") == AUTH_EINVAL);
    CHECK(auth_add("a b", "x") == AUTH_EINVAL);
    CHECK(auth_add("a/b", "x") == AUTH_EINVAL);
    CHECK(auth_add("namayangsangatpanjang", "x") == AUTH_EINVAL);
    CHECK(auth_add("ok_1-x", "") == AUTH_EINVAL);
    CHECK(auth_add("ok_1-x", "123456789012345678901234567890123") == AUTH_EINVAL);
    CHECK(auth_login("dina", "salah") == 0);
    CHECK(auth_uid() == 1002);
    CHECK(auth_login("root", "root123") == 0 && auth_uid() == 0);
    auth_set_uid(1000);
    CHECK(auth_login("dina", "salah") == -1);
    CHECK(auth_login("dina", "rahasia") == 0 && auth_uid() == 1002);
    CHECK(auth_check_password("dina", "rahasia") == 1 && auth_check_password("dina", "x") == 0);

    CHECK(auth_set_password("dina", "baru123") == AUTH_OK);
    CHECK(auth_check_password("dina", "rahasia") == 0 && auth_check_password("dina", "baru123") == 1);
    CHECK(auth_set_password("tidakada", "x") == AUTH_ENOENT);
    CHECK(auth_set_password("dina", "") == AUTH_EINVAL);

    CHECK(auth_rename("dina", "dini") == AUTH_OK);
    CHECK(auth_find("dina") == -1 && auth_find("dini") == 1002 && strcmp(auth_name(1002), "dini") == 0);
    CHECK(auth_check_password("dini", "baru123") == 1);
    CHECK(auth_rename("dini", "teddy") == AUTH_EEXIST);
    CHECK(auth_rename("dini", "bad name") == AUTH_EINVAL);
    CHECK(auth_rename("root", "admin") == AUTH_EPERM);
    CHECK(auth_rename("xyz", "abc") == AUTH_ENOENT);

    CHECK(auth_del("dini") == AUTH_EPERM);
    auth_set_uid(0);
    CHECK(auth_del("root") == AUTH_EPERM);
    CHECK(auth_del("tidakada") == AUTH_ENOENT);
    CHECK(auth_del("dini") == AUTH_OK && auth_user_count() == 3 && auth_find("dini") == -1);
    CHECK(auth_name(1002) == NULL);
    int u2 = auth_add("eka", "pw");
    CHECK(u2 == 1003);

    int made = 0;
    for (int i = 0; i < 10; i++) { char n[16]; snprintf(n, sizeof n, "u%d", i); if (auth_add(n, "p") > 0) made++; else break; }
    CHECK(auth_user_count() == AUTH_MAX && made == AUTH_MAX - 4);
    CHECK(auth_add("lagi", "p") == AUTH_EFULL);
    CHECK(auth_user_at(AUTH_MAX, NULL) == NULL && auth_user_at(0, NULL) != NULL);
    for (int i = 0; i < 10; i++) { char n[16]; snprintf(n, sizeof n, "u%d", i); auth_del(n); }
    CHECK(auth_user_count() == 4);
    auth_init();
    CHECK(auth_user_count() == 3 && auth_find("eka") == -1 && auth_find("prabowo") == 1000);
}

// Jalankan semua uji
int main(void) {
    test_printf(); test_heap(); test_vfs(); test_auth(); test_auth_manage();
    printf("%d pengecekan, %d gagal -> %s\n", total, fails, fails ? "GAGAL" : "SEMUA LULUS");
    return fails != 0;
}
