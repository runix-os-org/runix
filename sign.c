/* ============================================================
   sign.c — (с 3.3) проверка подписи пакетов и обновлений.

   Автор Runix подписывает списки своим секретным ключом (на Mac,
   tools/sign.sh): SHA256SUMS — хеши всех пакетов Магазина,
   manifest.txt — хеши файлов обновления. Подпись — RSA-2048 +
   SHA-256. Открытый ключ зашит в систему (signkey.inc).
   Проверяем: подпись списка верна (его не меняли), а хеш
   скачанного файла совпадает со списком (файл не подменили).
   Чужой не может подделать подпись без секретного ключа.
   ============================================================ */
#include "runix.h"
#include "signkey.inc"
#ifdef DISTRO_OWN_KEY
#include "ownkey.inc"           /* own_n: ключ своей системы (tools/distro.py) */
#endif

int rsa_verify_pkcs1(const u8 *n, int nlen, const u8 *e, int elen, const u8 *sig, int slen, int hash_kind, const u8 *hash);

/* 1 — подпись data верна */
int sign_check(const void *data, int len, const u8 *sig, int slen)
{
    if (len <= 0 || slen != (int)sizeof(sign_n)) return 0;
    u8 h[32];
    sha256(data, len, h);
#ifdef DISTRO_OWN_KEY
    return rsa_verify_pkcs1(own_n, sizeof(own_n), sign_e, sizeof(sign_e), sig, slen, 1, h);
#else
    return rsa_verify_pkcs1(sign_n, sizeof(sign_n), sign_e, sizeof(sign_e), sig, slen, 1, h);
#endif
}
#ifdef DISTRO_OWN_KEY
/* пакеты Магазина: подписаны либо автором этой системы, либо автором Runix */
int sign_check_store(const void *data, int len, const u8 *sig, int slen)
{
    if (sign_check(data, len, sig, slen)) return 1;
    if (len <= 0 || slen != (int)sizeof(sign_n)) return 0;
    u8 h[32];
    sha256(data, len, h);
    return rsa_verify_pkcs1(sign_n, sizeof(sign_n), sign_e, sizeof(sign_e), sig, slen, 1, h);
}
#endif

static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static int hex32(const char *p, u8 *out)
{
    for (int i = 0; i < 32; i++) {
        int a = hexv(p[i * 2]), b = hexv(p[i * 2 + 1]);
        if (a < 0 || b < 0) return 0;
        out[i] = a << 4 | b;
    }
    return 1;
}

/* хеш файла name из списка: строки "ХЕШ  ИМЯ" (SHA256SUMS) или "sha256 ИМЯ ХЕШ" (manifest). 1 — нашли */
int sign_lookup(const char *list, int n, const char *name, u8 out[32])
{
    int nl = strlen(name);
    for (int i = 0; i < n; ) {
        int e = i;
        while (e < n && list[e] != '\n') e++;
        const char *l = list + i;
        int len = e - i;
        if (len >= 66 + nl && l[64] == ' ' && l[65] == ' ' && len - 66 == nl && !memcmp(l + 66, name, nl)) return hex32(l, out);
        if (len >= 7 + nl + 1 + 64 && !memcmp(l, "sha256 ", 7) && !memcmp(l + 7, name, nl) && l[7 + nl] == ' ') return hex32(l + 8 + nl, out);
        i = e + 1;
    }
    return 0;
}

/* файл совпал со списком? */
int sign_file_ok(const char *list, int n, const char *name, const void *data, int len)
{
    u8 want[32], got[32];
    if (!sign_lookup(list, n, name, want)) return 0;
    sha256(data, len, got);
    return !memcmp(want, got, 32);
}
