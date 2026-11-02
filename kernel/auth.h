// auth.h - pengguna, login, dan hak akses
#ifndef AUTH_H
#define AUTH_H
// Batas jumlah pengguna, panjang nama dan password
#define AUTH_ROOT_UID 0
#define AUTH_MAX      8
#define AUTH_NAME_MAX 15
#define AUTH_PW_MAX   31

// Kode hasil, negatif berarti gagal
#define AUTH_OK       0
#define AUTH_EEXIST  -1
#define AUTH_ENOENT  -2
#define AUTH_EINVAL  -3
#define AUTH_EFULL   -4
#define AUTH_EPERM   -5

// Login dan info pengguna
void auth_init(void);
int  auth_uid(void);
void auth_set_uid(int uid);
const char *auth_name(int uid);
int  auth_find(const char *name);
int  auth_login(const char *name, const char *password);
int  auth_need_password(const char *name);
int  auth_user_count(void);
const char *auth_user_at(int i, int *uid);

// Kelola pengguna (izin root diperiksa di shell)
int  auth_add(const char *name, const char *password);
int  auth_del(const char *name);
int  auth_rename(const char *old_name, const char *new_name);
int  auth_set_password(const char *name, const char *password);
int  auth_check_password(const char *name, const char *password);
const char *auth_strerror(int err);
#endif
