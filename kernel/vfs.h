// vfs.h - sistem berkas virtual (VFS) di atas penyimpanan RAMFS
#ifndef VFS_H
#define VFS_H
#include <stdint.h>
#include <stddef.h>

// Batas nama berkas dan bit izin (r=4, w=2, x=1)
#define VFS_NAME_MAX 24
#define PERM_R 4
#define PERM_W 2
#define PERM_X 1

// Kode hasil, negatif berarti gagal
#define VFS_OK       0
#define VFS_ENOENT  -1
#define VFS_EEXIST  -2
#define VFS_EACCES  -3
#define VFS_ENOSPC  -4
#define VFS_EINVAL  -5
#define VFS_EFBIG   -6
#define VFS_EEXT    -7

// Info satu berkas
typedef struct {
    char     name[VFS_NAME_MAX];
    int      uid;
    uint8_t  operm, gperm;
    uint32_t size;
    uint32_t blocks;
    uint32_t mtime;
} vfs_stat_t;

// Daftar fungsi yang harus disediakan penyimpanan
typedef struct {
    void (*init)(void);
    int  (*lookup)(const char *name, vfs_stat_t *st);
    int  (*create)(const char *name, int uid, uint8_t operm, uint8_t gperm);
    int  (*write)(const char *name, const void *data, uint32_t len, int append);
    int  (*read)(const char *name, void *buf, uint32_t max);
    int  (*unlink)(const char *name);
    int  (*setmeta)(const char *name, int uid, int operm, int gperm);
    int  (*readdir)(int index, vfs_stat_t *st);
    void (*statfs)(uint32_t *total_blocks, uint32_t *free_blocks, uint32_t *block_size);
} vfs_ops_t;

extern const vfs_ops_t ramfs_ops;

// Fungsi VFS: cek izin lalu teruskan ke penyimpanan
void vfs_init(void);
int  vfs_create(const char *name, int uid);
int  vfs_write(const char *name, const void *data, uint32_t len, int append, int uid);
int  vfs_read(const char *name, void *buf, uint32_t max, int uid);
int  vfs_delete(const char *name, int uid);
int  vfs_chmod(const char *name, int perm2digits, int uid);
int  vfs_chown(const char *name, int newuid, int uid);
int  vfs_stat(const char *name, vfs_stat_t *st);
int  vfs_readdir(int index, vfs_stat_t *st);
void vfs_statfs(uint32_t *total_blocks, uint32_t *free_blocks, uint32_t *block_size);
const char *vfs_strerror(int err);
void vfs_perm_string(uint8_t operm, uint8_t gperm, char out[8]);
#endif
