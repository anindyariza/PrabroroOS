// vfs.c - lapisan VFS: cek nama dan izin akses, lalu teruskan ke penyimpanan
#include "vfs.h"
#include "lib.h"
#include "auth.h"

// Penyimpanan yang dipakai (ramfs)
static const vfs_ops_t *fs;

// Pasang penyimpanan ramfs
void vfs_init(void) {
    fs = &ramfs_ops;
    fs->init();
}

// Nama berkas: 1-19 karakter + ekstensi .txt (maksimum 23 karakter total).
// Pemeriksaan dilakukan di VFS agar semua pemanggil tunduk pada aturan yang sama.
static int check_name(const char *n) {
    if (!n) return VFS_EINVAL;
    size_t len = strlen(n);
    if (len < 5 || len >= VFS_NAME_MAX) return VFS_EINVAL;
    for (size_t i = 0; i < len; i++)
        if (n[i] == '/' || n[i] == ' ' || (unsigned char)n[i] < 33) return VFS_EINVAL;
    if (strcmp(n + len - 4, ".txt") != 0) return VFS_EEXT;
    return VFS_OK;
}

// Boleh akses? Root selalu boleh; pemilik dan lainnya memakai izinnya masing-masing
static int may(const vfs_stat_t *st, int uid, int want) {
    if (uid == AUTH_ROOT_UID) return 1;
    int p = (uid == st->uid) ? st->operm : st->gperm;
    return (p & want) == want;
}

// Buat berkas baru dengan izin bawaan rw-r--
int vfs_create(const char *name, int uid) {
    int check = check_name(name);
    if (check < 0) return check;
    return fs->create(name, uid, PERM_R | PERM_W, PERM_R);
}

// Tulis berkas (butuh izin w)
int vfs_write(const char *name, const void *data, uint32_t len, int append, int uid) {
    int check = check_name(name);
    if (check < 0) return check;
    vfs_stat_t st;
    int r = fs->lookup(name, &st);
    if (r < 0) return r;
    if (!may(&st, uid, PERM_W)) return VFS_EACCES;
    return fs->write(name, data, len, append);
}

// Baca berkas (butuh izin r)
int vfs_read(const char *name, void *buf, uint32_t max, int uid) {
    int check = check_name(name);
    if (check < 0) return check;
    vfs_stat_t st;
    int r = fs->lookup(name, &st);
    if (r < 0) return r;
    if (!may(&st, uid, PERM_R)) return VFS_EACCES;
    return fs->read(name, buf, max);
}

// Hapus berkas: hanya pemilik atau root
int vfs_delete(const char *name, int uid) {
    int check = check_name(name);
    if (check < 0) return check;
    vfs_stat_t st;
    int r = fs->lookup(name, &st);
    if (r < 0) return r;
    if (uid != AUTH_ROOT_UID && uid != st.uid) return VFS_EACCES;
    return fs->unlink(name);
}

// Ubah izin: hanya pemilik atau root
int vfs_chmod(const char *name, int perm, int uid) {
    int check = check_name(name);
    if (check < 0) return check;
    vfs_stat_t st;
    int r = fs->lookup(name, &st);
    if (r < 0) return r;
    if (uid != AUTH_ROOT_UID && uid != st.uid) return VFS_EACCES;
    int o = perm / 10, g = perm % 10;
    if (perm < 0 || o > 7 || g > 7) return VFS_EINVAL;
    return fs->setmeta(name, -1, o, g);
}

// Ganti pemilik: hanya root
int vfs_chown(const char *name, int newuid, int uid) {
    int check = check_name(name);
    if (check < 0) return check;
    vfs_stat_t st;
    int r = fs->lookup(name, &st);
    if (r < 0) return r;
    if (uid != AUTH_ROOT_UID) return VFS_EACCES;
    return fs->setmeta(name, newuid, -1, -1);
}

// Ambil info berkas
int vfs_stat(const char *name, vfs_stat_t *st) {
    int check = check_name(name);
    if (check < 0) return check;
    return fs->lookup(name, st);
}
// Ambil berkas ke-index untuk daftar berkas
int vfs_readdir(int index, vfs_stat_t *st) { return fs->readdir(index, st); }
// Info ruang penyimpanan
void vfs_statfs(uint32_t *t, uint32_t *f, uint32_t *b) { fs->statfs(t, f, b); }

// Teks pesan untuk kode error
const char *vfs_strerror(int e) {
    switch (e) {
    case VFS_OK: return "OK";
    case VFS_ENOENT: return "berkas tidak ditemukan";
    case VFS_EEXIST: return "berkas sudah ada";
    case VFS_EACCES: return "izin ditolak (permission denied)";
    case VFS_ENOSPC: return "ruang penyimpanan penuh";
    case VFS_EINVAL: return "argumen atau nama berkas tidak valid";
    case VFS_EEXT: return "format berkas ditolak (hanya .txt, contoh: catatan.txt)";
    case VFS_EFBIG:  return "berkas terlalu besar";
    default: return "kesalahan tidak dikenal";
    }
}

// Ubah izin angka menjadi tulisan seperti rw-r--
void vfs_perm_string(uint8_t o, uint8_t g, char out[8]) {
    out[0] = (o & 4) ? 'r' : '-'; out[1] = (o & 2) ? 'w' : '-'; out[2] = (o & 1) ? 'x' : '-';
    out[3] = (g & 4) ? 'r' : '-'; out[4] = (g & 2) ? 'w' : '-'; out[5] = (g & 1) ? 'x' : '-';
    out[6] = 0;
}
