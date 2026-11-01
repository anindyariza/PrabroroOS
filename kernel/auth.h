/* PrabroroOS - auth.h : pengguna & kontrol hak akses */
#ifndef AUTH_H
#define AUTH_H
#define AUTH_ROOT_UID 0
#define AUTH_MAX      8          /* jumlah pengguna maksimum */
#define AUTH_NAME_MAX 15         /* panjang nama maksimum */
#define AUTH_PW_MAX   31

#define AUTH_OK       0
#define AUTH_EEXIST  -1          /* nama sudah dipakai */
#define AUTH_ENOENT  -2          /* pengguna tidak ada */
#define AUTH_EINVAL  -3          /* nama/password tidak valid */
#define AUTH_EFULL   -4          /* tabel pengguna penuh */
#define AUTH_EPERM   -5          /* dilindungi (root / pengguna aktif) */

void auth_init(void);
int  auth_uid(void);
void auth_set_uid(int uid);                 /* dipakai internal (self-test) */
const char *auth_name(int uid);             /* NULL jika uid tidak dikenal */
int  auth_find(const char *name);           /* uid, atau -1 */
int  auth_login(const char *name, const char *password);   /* 0 ok, -1 gagal */
int  auth_need_password(const char *name);  /* 1 jika perlu password dari pengguna saat ini */
int  auth_user_count(void);
const char *auth_user_at(int i, int *uid);

/* manajemen pengguna (hak akses root diperiksa oleh pemanggil / shell) */
int  auth_add(const char *name, const char *password);      /* uid baru (>0) atau kode error (<0) */
int  auth_del(const char *name);
int  auth_rename(const char *old_name, const char *new_name);
int  auth_set_password(const char *name, const char *password);
int  auth_check_password(const char *name, const char *password);   /* 1 = cocok */
const char *auth_strerror(int err);
#endif
