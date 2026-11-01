#include "vfs.h"
#include "lib.h"
#include "auth.h"

static const vfs_ops_t *fs;

void vfs_init(void) {
    fs = &ramfs_ops;
    fs->init();
}

static int valid_name(const char *n) {
    size_t len = strlen(n);
    if (len == 0 || len >= VFS_NAME_MAX) return 0;
    for (size_t i = 0; i < len; i++)
        if (n[i] == '/' || n[i] == ' ' || (unsigned char)n[i] < 33) return 0;
    return 1;
}

static int may(const vfs_stat_t *st, int uid, int want) {
    if (uid == AUTH_ROOT_UID) return 1;
    int p = (uid == st->uid) ? st->operm : st->gperm;
    return (p & want) == want;
}

int vfs_create(const char *name, int uid) {
    if (!valid_name(name)) return VFS_EINVAL;
    return fs->create(name, uid, PERM_R | PERM_W, PERM_R);
}

int vfs_write(const char *name, const void *data, uint32_t len, int append, int uid) {
    vfs_stat_t st;
    int r = fs->lookup(name, &st);
    if (r < 0) return r;
    if (!may(&st, uid, PERM_W)) return VFS_EACCES;
    return fs->write(name, data, len, append);
}

int vfs_read(const char *name, void *buf, uint32_t max, int uid) {
    vfs_stat_t st;
    int r = fs->lookup(name, &st);
    if (r < 0) return r;
    if (!may(&st, uid, PERM_R)) return VFS_EACCES;
    return fs->read(name, buf, max);
}

int vfs_delete(const char *name, int uid) {
    vfs_stat_t st;
    int r = fs->lookup(name, &st);
    if (r < 0) return r;
    if (uid != AUTH_ROOT_UID && uid != st.uid) return VFS_EACCES;
    return fs->unlink(name);
}

int vfs_chmod(const char *name, int perm, int uid) {
    vfs_stat_t st;
    int r = fs->lookup(name, &st);
    if (r < 0) return r;
    if (uid != AUTH_ROOT_UID && uid != st.uid) return VFS_EACCES;
    int o = perm / 10, g = perm % 10;
    if (perm < 0 || o > 7 || g > 7) return VFS_EINVAL;
    return fs->setmeta(name, -1, o, g);
}

int vfs_chown(const char *name, int newuid, int uid) {
    vfs_stat_t st;
    int r = fs->lookup(name, &st);
    if (r < 0) return r;
    if (uid != AUTH_ROOT_UID) return VFS_EACCES;
    return fs->setmeta(name, newuid, -1, -1);
}

int vfs_stat(const char *name, vfs_stat_t *st) { return fs->lookup(name, st); }
int vfs_readdir(int index, vfs_stat_t *st) { return fs->readdir(index, st); }
void vfs_statfs(uint32_t *t, uint32_t *f, uint32_t *b) { fs->statfs(t, f, b); }

const char *vfs_strerror(int e) {
    switch (e) {
    case VFS_OK: return "OK";
    case VFS_ENOENT: return "berkas tidak ditemukan";
    case VFS_EEXIST: return "berkas sudah ada";
    case VFS_EACCES: return "izin ditolak (permission denied)";
    case VFS_ENOSPC: return "ruang penyimpanan penuh";
    case VFS_EINVAL: return "argumen/nama tidak valid";
    case VFS_EFBIG:  return "berkas terlalu besar";
    default: return "kesalahan tidak dikenal";
    }
}

void vfs_perm_string(uint8_t o, uint8_t g, char out[8]) {
    out[0] = (o & 4) ? 'r' : '-'; out[1] = (o & 2) ? 'w' : '-'; out[2] = (o & 1) ? 'x' : '-';
    out[3] = (g & 4) ? 'r' : '-'; out[4] = (g & 2) ? 'w' : '-'; out[5] = (g & 1) ? 'x' : '-';
    out[6] = 0;
}
