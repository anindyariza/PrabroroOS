/* PrabroroOS - auth.c : daftar pengguna (dinamis, di RAM), login (su), dan uid aktif.
 * Password disimpan sebagai hash djb2 (hanya untuk demonstrasi, bukan kriptografi).
 * UID tidak pernah dipakai ulang: berkas milik pengguna yang dihapus tidak "diwariskan"
 * ke pengguna baru. Daftar pengguna kembali ke bawaan setelah reboot (tidak disimpan ke disk). */
#include "auth.h"
#include "lib.h"

typedef struct { char name[AUTH_NAME_MAX + 1]; int uid; uint32_t hash; } user_t;

static user_t users[AUTH_MAX];
static int nusers;
static int next_uid;
static int cur_uid;

static const struct { const char *name; int uid; const char *pw; } defaults[] = {
    { "root",    0,    "root123" },
    { "prabowo", 1000, "prabowo" },
    { "teddy",   1001, "teddy"   },
};

static uint32_t djb2(const char *s) {
    uint32_t h = 5381;
    while (*s) h = h * 33 + (uint8_t)*s++;
    return h;
}

static int idx_of(const char *name) {
    for (int i = 0; i < nusers; i++) if (strcmp(users[i].name, name) == 0) return i;
    return -1;
}

static int valid_name(const char *n) {
    size_t len = strlen(n);
    if (len == 0 || len > AUTH_NAME_MAX) return 0;
    for (size_t i = 0; i < len; i++) {
        char c = n[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return 0;
    }
    return 1;
}

static int valid_pw(const char *p) {
    size_t len = strlen(p);
    return len >= 1 && len <= AUTH_PW_MAX;
}

void auth_init(void) {
    nusers = 0;
    for (unsigned i = 0; i < sizeof(defaults) / sizeof(defaults[0]); i++) {
        strncpy(users[nusers].name, defaults[i].name, AUTH_NAME_MAX);
        users[nusers].name[AUTH_NAME_MAX] = 0;
        users[nusers].uid = defaults[i].uid;
        users[nusers].hash = djb2(defaults[i].pw);
        nusers++;
    }
    next_uid = 1002;
    cur_uid = AUTH_ROOT_UID;                       /* boot sebagai root */
}

int auth_uid(void) { return cur_uid; }
void auth_set_uid(int uid) { cur_uid = uid; }

const char *auth_name(int uid) {
    for (int i = 0; i < nusers; i++) if (users[i].uid == uid) return users[i].name;
    return NULL;
}
int auth_find(const char *name) {
    int i = idx_of(name);
    return i < 0 ? -1 : users[i].uid;
}
int auth_need_password(const char *name) {
    (void)name;
    return cur_uid != AUTH_ROOT_UID;               /* root boleh pindah ke siapa saja tanpa password */
}
int auth_check_password(const char *name, const char *password) {
    int i = idx_of(name);
    return i >= 0 && djb2(password) == users[i].hash;
}
int auth_login(const char *name, const char *password) {
    int i = idx_of(name);
    if (i < 0) return -1;
    if (auth_need_password(name) && djb2(password) != users[i].hash) return -1;
    cur_uid = users[i].uid;
    return 0;
}
int auth_user_count(void) { return nusers; }
const char *auth_user_at(int i, int *uid) {
    if (i < 0 || i >= nusers) return NULL;
    if (uid) *uid = users[i].uid;
    return users[i].name;
}

int auth_add(const char *name, const char *password) {
    if (!valid_name(name) || !valid_pw(password)) return AUTH_EINVAL;
    if (idx_of(name) >= 0) return AUTH_EEXIST;
    if (nusers >= AUTH_MAX) return AUTH_EFULL;
    user_t *u = &users[nusers++];
    strncpy(u->name, name, AUTH_NAME_MAX);
    u->name[AUTH_NAME_MAX] = 0;
    u->uid = next_uid++;
    u->hash = djb2(password);
    return u->uid;
}

int auth_del(const char *name) {
    int i = idx_of(name);
    if (i < 0) return AUTH_ENOENT;
    if (users[i].uid == AUTH_ROOT_UID || users[i].uid == cur_uid) return AUTH_EPERM;
    for (int k = i; k < nusers - 1; k++) users[k] = users[k + 1];
    nusers--;
    return AUTH_OK;
}

int auth_rename(const char *old_name, const char *new_name) {
    int i = idx_of(old_name);
    if (i < 0) return AUTH_ENOENT;
    if (users[i].uid == AUTH_ROOT_UID) return AUTH_EPERM;
    if (!valid_name(new_name)) return AUTH_EINVAL;
    if (idx_of(new_name) >= 0) return AUTH_EEXIST;
    strncpy(users[i].name, new_name, AUTH_NAME_MAX);
    users[i].name[AUTH_NAME_MAX] = 0;
    return AUTH_OK;
}

int auth_set_password(const char *name, const char *password) {
    int i = idx_of(name);
    if (i < 0) return AUTH_ENOENT;
    if (!valid_pw(password)) return AUTH_EINVAL;
    users[i].hash = djb2(password);
    return AUTH_OK;
}

const char *auth_strerror(int e) {
    switch (e) {
    case AUTH_OK:     return "OK";
    case AUTH_EEXIST: return "nama pengguna sudah dipakai";
    case AUTH_ENOENT: return "pengguna tidak ditemukan";
    case AUTH_EINVAL: return "nama/password tidak valid (nama: huruf, angka, _ atau -, maks 15; password 1-31 karakter)";
    case AUTH_EFULL:  return "daftar pengguna penuh (maks 8)";
    case AUTH_EPERM:  return "dilindungi: root dan pengguna yang sedang aktif tidak boleh diubah/dihapus";
    default:          return "kesalahan tidak dikenal";
    }
}
