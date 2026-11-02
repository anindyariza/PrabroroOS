// ramfs.c - penyimpanan berkas di RAM (RAMDisk 128 KB, maksimal 32 berkas)
#include "vfs.h"
#include "lib.h"

#ifdef HOST_TEST
extern uint32_t get_ticks(void);
#else
#include "thread.h"
#endif

// Ukuran: 32 berkas, 256 blok x 512 byte, maksimal 16 blok per berkas
#define RFS_MAX_FILES 32
#define RFS_BLKSZ     512
#define RFS_NBLK      256
#define RFS_FILE_BLKS 16

// Catatan satu berkas: nama, pemilik, izin, ukuran, daftar blok
typedef struct {
    char     name[VFS_NAME_MAX];
    uint8_t  used, operm, gperm;
    int      uid;
    uint32_t size, mtime;
    int16_t  blk[RFS_FILE_BLKS];
} rinode_t;

// Tabel berkas, isi disk, dan penanda blok terpakai
static rinode_t inodes[RFS_MAX_FILES];
static uint8_t  disk[RFS_NBLK][RFS_BLKSZ];
static uint8_t  bitmap[RFS_NBLK];

// Cari berkas menurut nama
static int find(const char *name) {
    for (int i = 0; i < RFS_MAX_FILES; i++)
        if (inodes[i].used && strcmp(inodes[i].name, name) == 0) return i;
    return -1;
}
// Berapa blok yang dibutuhkan untuk ukuran sekian
static uint32_t nblocks_for(uint32_t size) { return (size + RFS_BLKSZ - 1) / RFS_BLKSZ; }
// Hitung blok kosong
static uint32_t free_blocks(void) {
    uint32_t n = 0;
    for (int i = 0; i < RFS_NBLK; i++) if (!bitmap[i]) n++;
    return n;
}
// Ambil satu blok kosong
static int alloc_block(void) {
    for (int i = 0; i < RFS_NBLK; i++) if (!bitmap[i]) { bitmap[i] = 1; memset(disk[i], 0, RFS_BLKSZ); return i; }
    return -1;
}
// Kembalikan blok milik berkas
static void release_blocks(rinode_t *in) {
    uint32_t n = nblocks_for(in->size);
    for (uint32_t k = 0; k < n; k++) { bitmap[in->blk[k]] = 0; in->blk[k] = -1; }
}
// Isi info berkas dari catatan berkas
static void fill_stat(const rinode_t *in, vfs_stat_t *st) {
    strncpy(st->name, in->name, VFS_NAME_MAX);
    st->uid = in->uid; st->operm = in->operm; st->gperm = in->gperm;
    st->size = in->size; st->blocks = nblocks_for(in->size); st->mtime = in->mtime;
}

// Kosongkan semua berkas
static void r_init(void) { memset(inodes, 0, sizeof(inodes)); memset(bitmap, 0, sizeof(bitmap)); }

// Cari berkas dan ambil infonya
static int r_lookup(const char *name, vfs_stat_t *st) {
    int i = find(name);
    if (i < 0) return VFS_ENOENT;
    if (st) fill_stat(&inodes[i], st);
    return VFS_OK;
}

// Buat berkas di slot yang kosong
static int r_create(const char *name, int uid, uint8_t operm, uint8_t gperm) {
    if (find(name) >= 0) return VFS_EEXIST;
    for (int i = 0; i < RFS_MAX_FILES; i++) {
        if (!inodes[i].used) {
            memset(&inodes[i], 0, sizeof(rinode_t));
            inodes[i].used = 1;
            strncpy(inodes[i].name, name, VFS_NAME_MAX - 1);
            inodes[i].uid = uid; inodes[i].operm = operm; inodes[i].gperm = gperm;
            for (int k = 0; k < RFS_FILE_BLKS; k++) inodes[i].blk[k] = -1;
            inodes[i].mtime = get_ticks();
            return VFS_OK;
        }
    }
    return VFS_ENOSPC;
}

// Tulis atau tambah isi; ruang dicek dulu agar data lama aman jika gagal
static int r_write(const char *name, const void *data, uint32_t len, int append) {
    int idx = find(name);
    if (idx < 0) return VFS_ENOENT;
    rinode_t *in = &inodes[idx];
    uint32_t base = append ? in->size : 0;
    uint32_t newsize = base + len;
    if (newsize > RFS_FILE_BLKS * RFS_BLKSZ) return VFS_EFBIG;
    uint32_t have = nblocks_for(in->size), need = nblocks_for(newsize);
    if (append) { if (need > have && need - have > free_blocks()) return VFS_ENOSPC; }
    else {
        if (need > free_blocks() + have) return VFS_ENOSPC;
        release_blocks(in);
        in->size = 0;
        have = 0;
    }
    for (uint32_t k = have; k < need; k++) in->blk[k] = (int16_t)alloc_block();
    const uint8_t *src = data;
    for (uint32_t i = 0; i < len; i++) {
        uint32_t pos = base + i;
        disk[in->blk[pos / RFS_BLKSZ]][pos % RFS_BLKSZ] = src[i];
    }
    in->size = newsize;
    in->mtime = get_ticks();
    return (int)len;
}

// Baca isi berkas
static int r_read(const char *name, void *buf, uint32_t max) {
    int idx = find(name);
    if (idx < 0) return VFS_ENOENT;
    rinode_t *in = &inodes[idx];
    uint32_t n = in->size < max ? in->size : max;
    uint8_t *dst = buf;
    for (uint32_t i = 0; i < n; i++) dst[i] = disk[in->blk[i / RFS_BLKSZ]][i % RFS_BLKSZ];
    return (int)n;
}

// Hapus berkas dan kembalikan bloknya
static int r_unlink(const char *name) {
    int idx = find(name);
    if (idx < 0) return VFS_ENOENT;
    release_blocks(&inodes[idx]);
    memset(&inodes[idx], 0, sizeof(rinode_t));
    return VFS_OK;
}

// Ubah pemilik atau izin (-1 berarti tidak diubah)
static int r_setmeta(const char *name, int uid, int operm, int gperm) {
    int idx = find(name);
    if (idx < 0) return VFS_ENOENT;
    if (uid >= 0) inodes[idx].uid = uid;
    if (operm >= 0) inodes[idx].operm = (uint8_t)operm;
    if (gperm >= 0) inodes[idx].gperm = (uint8_t)gperm;
    return VFS_OK;
}

// Ambil berkas ke-index untuk perintah ls
static int r_readdir(int index, vfs_stat_t *st) {
    int seen = 0;
    for (int i = 0; i < RFS_MAX_FILES; i++) {
        if (!inodes[i].used) continue;
        if (seen == index) { fill_stat(&inodes[i], st); return VFS_OK; }
        seen++;
    }
    return VFS_ENOENT;
}

// Info ruang penyimpanan
static void r_statfs(uint32_t *total, uint32_t *freeb, uint32_t *bs) {
    if (total) *total = RFS_NBLK;
    if (freeb) *freeb = free_blocks();
    if (bs) *bs = RFS_BLKSZ;
}

// Daftar fungsi yang diberikan ke VFS
const vfs_ops_t ramfs_ops = {
    r_init, r_lookup, r_create, r_write, r_read, r_unlink, r_setmeta, r_readdir, r_statfs
};
