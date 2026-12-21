/* ruinst: 1.4 | Remote terminal: SSH server - ssh admin@runix from a Mac, Linux or Windows terminal; keys, sftp, scp */
/* rxz */
/* ============================================================
   rterm — (4.3) удалённый терминал: SSH-сервер. Пакет Магазина.

     rterm            ждать входа на порт 22
     rterm ПОРТ       другой порт (например 2222)

   С Mac (Терминал), Linux или Windows (PowerShell):
     ssh ИМЯ@АДРЕС        имя и пароль администратора Runix
   Команды выполняются как в Terminal Runix; программы, которым
   нужен экран или окно (nano, игры), по ssh не работают.

   Протокол SSH-2: обмен ключами curve25519-sha256, ключ сервера
   ecdsa-sha2-nistp256 (свой, /var/rterm.key — создаётся при первом
   запуске; его "отпечаток" показан на экране), шифр
   aes128-gcm@openssh.com. Сами шифры — в ядре (SYS_CRYPTO), здесь
   только протокол.
   ============================================================ */
#include "srv.h"

#define SYS_CRYPTO 48
static int cr(int op, u32 a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5, u32 a6, u32 a7, u32 a8)
{
    u32 a[10] = { a0, a1, a2, a3, a4, a5, a6, a7, a8, 0 };
    return sys(SYS_CRYPTO, op, (int)a, 0);
}
static void rnd_bytes(u8 *o, int n) { cr(0, (u32)o, n, 0, 0, 0, 0, 0, 0, 0); }
static void sha(const void *d, int n, u8 *o) { cr(1, (u32)d, n, (u32)o, 0, 0, 0, 0, 0, 0); }

#include "ed25519.h"
#define BUF 40000
static u8 in[BUF], out[BUF], pay[BUF];
static int in_n;                                    /* сколько байт лежит в in */
static u8 key_cs[16], key_sc[16], iv_cs[12], iv_sc[12];
static int enc;                                     /* ключи включены */
static u32 seq_in, seq_out;
static u8 host_d[32], host_x[32], host_y[32];
static char vc[256];                                /* строка версии клиента */
static const char vs[] = "SSH-2.0-Runix_4.3";
static u8 ic[4096], is_[1024];
static int ic_n, is_n;
static u8 sess[32];
static int have_sess;
static u32 peer_chan, peer_win;
static int chan_open, done, served;
static char who[24];

/* ---------- запись чисел и строк ---------- */
static int put32(u8 *p, u32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; return 4; }
static u32 get32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static int putstr(u8 *p, const void *s, int n) { put32(p, n); memcpy(p + 4, s, n); return n + 4; }
static int putcs(u8 *p, const char *s) { return putstr(p, s, slen(s)); }
static int putmpint(u8 *p, const u8 *v, int n)    /* без лишних нулей, 0 впереди при старшем бите */
{
    while (n > 0 && !v[0]) { v++; n--; }
    int pad = n && (v[0] & 0x80);
    put32(p, n + pad);
    if (pad) p[4] = 0;
    memcpy(p + 4 + pad, v, n);
    return 4 + pad + n;
}
/* чтение из пакета */
static const u8 *rp, *re;
static u32 r32(void) { if (rp + 4 > re) { rp = re; return 0; } u32 v = get32(rp); rp += 4; return v; }
static int rstr(const u8 **s) { u32 n = r32(); if (rp + n > re || n > BUF) { *s = rp; rp = re; return 0; } *s = rp; rp += n; return n; }
static int rbyte(void) { return rp < re ? *rp++ : 0; }

/* ---------- сеть ---------- */
static int fill(int need, int wait_ms)              /* дочитать, чтобы в in было need байт */
{
    int idle = 0;
    while (in_n < need) {
        int r = net_recv_wait(in + in_n, BUF - in_n);
        if (r < 0) return 0;
        if (r == 0) { idle += 200; if (idle >= wait_ms) return 0; if (want_stop()) { done = 1; return 0; } continue; }
        idle = 0; in_n += r;
    }
    return 1;
}
static void consume(int n) { memmove(in, in + n, in_n - n); in_n -= n; }
static void iv_next(u8 *iv) { for (int i = 11; i >= 4; i--) if (++iv[i]) break; }

static int send_pkt(const u8 *p, int n)
{
    int blk = enc ? 16 : 8;
    int pad = blk - ((enc ? 1 : 5) + n) % blk;      /* GCM: длина пакета не шифруется и в счёт не идёт */
    if (pad < 4) pad += blk;
    int plen = 1 + n + pad;
    put32(out, plen);
    out[4] = pad;
    memcpy(out + 5, p, n);
    rnd_bytes(out + 5 + n, pad);
    int total = 4 + plen;
    if (enc) {
        cr(4, (u32)key_sc, (u32)iv_sc, (u32)out, 4, (u32)(out + 4), (u32)(out + 4), plen, (u32)(out + 4 + plen), 1);
        iv_next(iv_sc);
        total += 16;
    }
    seq_out++;
    return send_all(out, total);
}
/* принять пакет: полезное — в pay, ответ — длина (-1 — всё) */
static int recv_pkt(int wait_ms)
{
    if (!fill(4, wait_ms)) return -1;
    u32 plen = get32(in);
    if (plen < 5 || plen > BUF - 64) return -1;
    int total = 4 + plen + (enc ? 16 : 0);
    if (!fill(total, 20000)) return -1;
    if (enc) {
        if (cr(4, (u32)key_cs, (u32)iv_cs, (u32)in, 4, (u32)(in + 4), (u32)(in + 4), plen, (u32)(in + 4 + plen), 0) != 1) return -1;
        iv_next(iv_cs);
    }
    int pad = in[4];
    int n = plen - 1 - pad;
    if (n < 0) return -1;
    memcpy(pay, in + 5, n);
    consume(total);
    seq_in++;
    return n;
}

/* ---------- ключ сервера ---------- */
static int host_blob(u8 *p)
{
    int k = putcs(p, "ecdsa-sha2-nistp256");
    k += putcs(p + k, "nistp256");
    u8 q[65]; q[0] = 4; memcpy(q + 1, host_x, 32); memcpy(q + 33, host_y, 32);
    k += putstr(p + k, q, 65);
    return k;
}
static void load_key(void)
{
    if (read_file("/var/rterm.key", host_d, 32) != 32) {
        rnd_bytes(host_d, 32);
        host_d[0] &= 0x7F; host_d[0] |= 1;
        write_file("/var/rterm.key", host_d, 32);
    }
    cr(5, (u32)host_d, (u32)host_x, (u32)host_y, 0, 0, 0, 0, 0, 0);
}
static void fingerprint(char *o)                    /* SHA256:... — как пишет ssh при первом входе */
{
    u8 b[200], h[32]; char t[60];
    int n = host_blob(b);
    sha(b, n, h);
    b64_encode(h, 32, t);
    int l = slen(t); while (l && t[l - 1] == '=') t[--l] = 0;
    fmt(o, 80, "SHA256:%s", t);
}

/* ---------- обмен ключами ---------- */
static int kexinit_send(void)
{
    u8 *p = is_;
    int k = 0;
    p[k++] = 20;
    rnd_bytes(p + k, 16); k += 16;
    k += putcs(p + k, "curve25519-sha256,curve25519-sha256@libssh.org");
    k += putcs(p + k, "ecdsa-sha2-nistp256");
    k += putcs(p + k, "aes128-gcm@openssh.com");
    k += putcs(p + k, "aes128-gcm@openssh.com");
    k += putcs(p + k, "hmac-sha2-256");
    k += putcs(p + k, "hmac-sha2-256");
    k += putcs(p + k, "none");
    k += putcs(p + k, "none");
    k += putcs(p + k, ""); k += putcs(p + k, "");
    p[k++] = 0; k += put32(p + k, 0);
    is_n = k;
    return send_pkt(p, k);
}
static void derive(u8 letter, const u8 *kmp, int kn, const u8 *h, u8 *o, int need)
{
    u8 b[200], t[32];
    memcpy(b, kmp, kn); memcpy(b + kn, h, 32); b[kn + 32] = letter; memcpy(b + kn + 33, sess, 32);
    sha(b, kn + 65, t);
    memcpy(o, t, need);
}
static int do_kex(void)
{
    /* KEXINIT клиента уже в ic; ждём KEX_ECDH_INIT (30) */
    int n;
    for (;;) {
        n = recv_pkt(10000);
        if (n < 0) return 0;
        if (pay[0] == 30) break;
        if (pay[0] == 2 || pay[0] == 4) continue;  /* ignore, debug */
        return 0;
    }
    rp = pay + 1; re = pay + n;
    const u8 *qc; int qcl = rstr(&qc);
    if (qcl != 32) return 0;
    u8 qcb[32]; memcpy(qcb, qc, 32);
    u8 eph[32], qs[32], kk[32];
    rnd_bytes(eph, 32);
    cr(3, (u32)qs, (u32)eph, 0, 0, 0, 0, 0, 0, 0);
    cr(3, (u32)kk, (u32)eph, (u32)qcb, 0, 0, 0, 0, 0, 0);
    u8 kmp[40]; int kn = putmpint(kmp, kk, 32);
    /* H = SHA256(V_C, V_S, I_C, I_S, K_S, Q_C, Q_S, K) */
    static u8 hb[6000];
    u8 blob[200]; int bl = host_blob(blob);
    int k = 0;
    k += putcs(hb + k, vc); k += putcs(hb + k, vs);
    k += putstr(hb + k, ic, ic_n); k += putstr(hb + k, is_, is_n);
    k += putstr(hb + k, blob, bl);
    k += putstr(hb + k, qcb, 32); k += putstr(hb + k, qs, 32);
    memcpy(hb + k, kmp, kn); k += kn;
    u8 h[32], hh[32], r[32], s[32];
    sha(hb, k, h);
    if (!have_sess) { memcpy(sess, h, 32); have_sess = 1; }
    sha(h, 32, hh);                                    /* ecdsa-sha2-nistp256 подписывает SHA-256 от H */
    cr(6, (u32)host_d, (u32)hh, (u32)r, (u32)s, 0, 0, 0, 0, 0);
    u8 sig[200], sb[100];
    int sl = putmpint(sb, r, 32); sl += putmpint(sb + sl, s, 32);
    int gl = putcs(sig, "ecdsa-sha2-nistp256"); gl += putstr(sig + gl, sb, sl);
    u8 m[600]; int mk = 0;
    m[mk++] = 31;
    mk += putstr(m + mk, blob, bl);
    mk += putstr(m + mk, qs, 32);
    mk += putstr(m + mk, sig, gl);
    if (!send_pkt(m, mk)) return 0;
    u8 nk = 21;
    if (!send_pkt(&nk, 1)) return 0;
    for (;;) {                                         /* NEWKEYS клиента */
        n = recv_pkt(10000);
        if (n < 0) return 0;
        if (pay[0] == 21) break;
        if (pay[0] == 2 || pay[0] == 4) continue;
        return 0;
    }
    derive('A', kmp, kn, h, iv_cs, 12); derive('B', kmp, kn, h, iv_sc, 12);
    derive('C', kmp, kn, h, key_cs, 16); derive('D', kmp, kn, h, key_sc, 16);
    enc = 1;
    return 1;
}

/* ---------- канал: терминал ---------- */
static void chan_send(const char *d, int n)
{
    static u8 m[9000];
    while (n > 0) {
        int c = n > 8000 ? 8000 : n;
        int k = 0;
        m[k++] = 94; k += put32(m + k, peer_chan); k += putstr(m + k, d, c);
        send_pkt(m, k);
        d += c; n -= c;
        peer_win -= c;
    }
}
static void chan_s(const char *s) { chan_send(s, slen(s)); }
static void chan_text(const char *codes, int n)    /* наши коды -> UTF-8, \n -> \r\n */
{
    static char u[12000];
    int k = 0;
    if (!cp_of[0]) charmap_init();
    for (int i = 0; i < n; i++) {
        u8 c = (u8)codes[i];
        if (c == '\n') { u[k++] = '\r'; u[k++] = '\n'; }
        else if (c >= 128) { u32 cp = cp_of[c - 128]; if (cp < 0x800) { u[k++] = 0xC0 | cp >> 6; u[k++] = 0x80 | (cp & 63); } else { u[k++] = 0xE0 | cp >> 12; u[k++] = 0x80 | (cp >> 6 & 63); u[k++] = 0x80 | (cp & 63); } }
        else if (c == 27 || c >= ' ' || c == '\t' || c == '\b') u[k++] = c;
        if (k > (int)sizeof u - 8) { chan_send(u, k); k = 0; }
    }
    if (k) chan_send(u, k);
}
static char cwd[200] = "/";
/* (4.3) вход по ключу: строка ключа есть в /home/ИМЯ/.ssh/authorized_keys (как в Debian).
   Типы: ssh-ed25519 (обычный у ssh-keygen) и ecdsa-sha2-nistp256. */
static int key_listed(const char *user, const u8 *blob, int bl)
{
    static char ak[8000], b64[1200];
    char p[120]; fmt(p, sizeof p, "/home/%s/.ssh/authorized_keys", user);
    int n = read_file(p, ak, sizeof ak - 1);
    if (n <= 0 || bl > 800) return 0;
    ak[n] = 0;
    b64_encode(blob, bl, b64);
    int l = slen(b64);
    for (char *q = ak; *q; ) {
        char *e = q; while (*e && *e != '\n') e++;
        char *f = q; while (f < e && *f != ' ') f++;
        while (f < e && *f == ' ') f++;
        if (*q != '#' && e - f >= l && !memcmp(f, b64, l) && (f + l == e || f[l] == ' ' || f[l] == '\r')) return 1;
        q = *e ? e + 1 : e;
    }
    return 0;
}
static int key_sig_ok(const char *alg, const u8 *blob, int bl, const u8 *sig, int sgl, const u8 *data, int dl)
{
    const u8 *srp = rp, *sre = re; int ok = 0;
    rp = blob; re = blob + bl;
    const u8 *t, *a, *b; int tl = rstr(&t);
    if (!sncmp(alg, "ssh-ed25519", 12) && tl == 11) {
        int pl = rstr(&a);
        rp = sig; re = sig + sgl; rstr(&t); int sl = rstr(&b);
        if (pl == 32 && sl == 64) ok = ed_verify(b, data, dl, a);
    } else if (!sncmp(alg, "ecdsa-sha2-nistp256", 20) && tl == 19) {
        rstr(&t); int ql = rstr(&a);
        rp = sig; re = sig + sgl; rstr(&t); const u8 *in; int il = rstr(&in);
        rp = in; re = in + il;
        const u8 *r, *s2; int rl = rstr(&r), sl = rstr(&s2);
        u8 h[32]; sha(data, dl, h);
        if (ql == 65 && a[0] == 4 && rl && sl) ok = cr(7, (u32)(a + 1), (u32)(a + 33), (u32)r, rl, (u32)s2, sl, (u32)h, 0, 0) == 1;
    }
    rp = srp; re = sre;
    return ok;
}
static void prompt(void)
{
    char p[300];
    fmt(p, sizeof p, "\x1b[32m%s@runix\x1b[0m:\x1b[34m%s\x1b[0m> ", who, cwd);
    chan_text(p, slen(p));
}
#define OUTF "/tmp/.rterm.out"
static char outbuf[60000];
static int run(const char *line)                    /* команда -> вывод клиенту; 0 — выйти */
{
    while (*line == ' ') line++;
    if (!*line) return 1;
    if (!sncmp(line, "exit", 5) || !sncmp(line, "logout", 7)) return 0;
    char cmd[400];
    if (!sncmp(line, "cd", 2) && (line[2] == ' ' || !line[2])) {   /* cd — у каждого входа свой */
        const char *d = line + 2; while (*d == ' ') d++;
        char nw[200];
        if (!*d) fmt(nw, sizeof nw, "/home/%s", who);
        else if (*d == '/') scpy(nw, d, sizeof nw);
        else if (!sncmp(d, "..", 3)) { scpy(nw, cwd, sizeof nw); int l = slen(nw); while (l > 1 && nw[l - 1] != '/') l--; if (l > 1) l--; nw[l] = 0; }
        else fmt(nw, sizeof nw, "%s%s%s", cwd, cwd[slen(cwd) - 1] == '/' ? "" : "/", d);
        u32 sz;
        if (f_stat(nw, &sz) == 2) scpy(cwd, nw, sizeof cwd);
        else chan_s("cd: no such folder\r\n");
        return 1;
    }
    f_unlink(OUTF);
    int redir = 0;
    for (const char *q = line; *q; q++) if (*q == '>') redir = 1;
    if (redir) fmt(cmd, sizeof cmd, "cd %s; %s", cwd, line);      /* сам пишет в файл */
    else fmt(cmd, sizeof cmd, "cd %s; %s > %s", cwd, line, OUTF);
    spawn(cmd);
    int n = read_file(OUTF, outbuf, sizeof outbuf - 1);
    if (n > 0) chan_text(outbuf, n);
    f_unlink(OUTF);
    return 1;
}
static char line[400];
static int ln, esc;
static int on_input(const u8 *d, int n)             /* нажатия клавиш с той стороны */
{
    static u8 utf[4]; static int un, uneed;
    for (int i = 0; i < n; i++) {
        u8 c = d[i];
        if (esc) { if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '~') esc = 0; continue; }   /* стрелки — пропускаем */
        if (c == 27) { esc = 1; continue; }
        if (uneed) { utf[un++] = c; if (un == uneed) { utf[un] = 0; char cc[4]; from_utf8((char *)utf, cc, 4); if (ln < 398 && cc[0]) { line[ln++] = cc[0]; chan_send((char *)utf, un); } uneed = 0; } continue; }
        if (c >= 0xC0) { utf[0] = c; un = 1; uneed = c >= 0xE0 ? 3 : 2; continue; }
        if (c == '\r' || c == '\n') {
            if (c == '\n' && i && d[i - 1] == '\r') continue;
            chan_s("\r\n");
            line[ln] = 0;
            int go = run(line);
            ln = 0;
            if (!go) return 0;
            prompt();
        } else if (c == 127 || c == 8) { if (ln) { ln--; if ((u8)line[ln] >= 128) {} chan_s("\b \b"); } }
        else if (c == 3) { ln = 0; chan_s("^C\r\n"); prompt(); }
        else if (c == 4) { if (!ln) return 0; }
        else if (c >= ' ' && ln < 398) { line[ln++] = c; chan_send((char *)&c, 1); }
    }
    return 1;
}
/* ---------- (4.3) SFTP (версия 3): sftp, scp, FileZilla, WinSCP ---------- */
static int sftp;                                    /* канал — SFTP, а не терминал */
static u8 sb[80000]; static int sbn;               /* собираем пакеты */
static u8 so[40000];
static struct { char path[200]; int dir, fd, wr; u32 wpos; char list[6000]; int lpos; } hd[4];
static void s_send(u8 *p, int n) { put32(p, n - 4); chan_send((char *)p, n); }
static void s_status(u32 id, u32 code, const char *msg) { int k = 4; so[k++] = 101; k += put32(so + k, id); k += put32(so + k, code); k += putcs(so + k, msg); k += putcs(so + k, ""); s_send(so, k); }
static void s_path(const u8 *s, int l, char *out)  /* относительный путь — от домашней папки; «..» убираем */
{
    char t[200]; int i; for (i = 0; i < l && i < 199; i++) t[i] = s[i]; t[i] = 0;
    char u[200]; from_utf8(t, u, sizeof u);
    char a[400];
    if (u[0] == '/') scpy(a, u, sizeof a); else fmt(a, sizeof a, "%s/%s", cwd, u);
    int o = 0; out[0] = 0;
    for (char *p = a; *p; ) {
        while (*p == '/') p++;
        char *e = p; while (*e && *e != '/') e++;
        int n = e - p;
        if (n == 0 || (n == 1 && p[0] == '.')) {}
        else if (n == 2 && p[0] == '.' && p[1] == '.') { while (o > 0 && out[o - 1] != '/') o--; if (o > 0) o--; }
        else if (o + n + 2 < 199) { out[o++] = '/'; memcpy(out + o, p, n); o += n; }
        out[o] = 0;
        p = e;
    }
    if (!o) { out[0] = '/'; out[1] = 0; }
}
static int s_attrs(u8 *p, const char *path)
{
    u32 sz = 0; int t = f_stat(path, &sz);
    int k = put32(p, 1 | 4 | 8);
    k += put32(p + k, 0); k += put32(p + k, t == 1 ? sz : 0);
    k += put32(p + k, t == 2 ? 040755 : 0100644);
    u32 now = now_unix(); k += put32(p + k, now); k += put32(p + k, now);
    return k;
}
static int s_newh(void) { for (int i = 0; i < 4; i++) if (!hd[i].path[0]) return i; return -1; }
static int s_geth(void) { const u8 *h; int l = rstr(&h); if (l != 1 || h[0] < '0' || h[0] > '3' || !hd[h[0] - '0'].path[0]) return -1; return h[0] - '0'; }
static void s_handle(u32 id, int i) { int k = 4; so[k++] = 102; k += put32(so + k, id); char c = '0' + i; k += putstr(so + k, &c, 1); s_send(so, k); }
static void s_name1(u32 id, const char *name, const char *full)
{
    int k = 4; so[k++] = 104; k += put32(so + k, id); k += put32(so + k, 1);
    char u8n[400]; to_utf8(name, u8n, sizeof u8n);
    k += putcs(so + k, u8n); k += putcs(so + k, u8n); k += s_attrs(so + k, full); s_send(so, k);
}
static void sftp_packet(const u8 *p, int n)
{
    rp = p + 1; re = p + n;
    int type = p[0];
    if (type == 1) { int k = 4; so[k++] = 2; k += put32(so + k, 3); s_send(so, k); return; }   /* INIT -> VERSION 3 */
    u32 id = r32();
    char path[200], p2[200]; const u8 *s; int l, h, k = 4; u32 z;
    switch (type) {
    case 16: l = rstr(&s); s_path(s, l, path); s_name1(id, path, path); return;   /* REALPATH */
    case 7: case 17: l = rstr(&s); s_path(s, l, path);                          /* LSTAT, STAT */
        if (!f_stat(path, &z)) { s_status(id, 2, "no such file"); return; }
        so[k++] = 105; k += put32(so + k, id); k += s_attrs(so + k, path); s_send(so, k); return;
    case 8: if ((h = s_geth()) < 0) { s_status(id, 4, "bad handle"); return; }   /* FSTAT */
        so[k++] = 105; k += put32(so + k, id); k += s_attrs(so + k, hd[h].path); s_send(so, k); return;
    case 9: case 10: s_status(id, 0, "ok"); return;                             /* SETSTAT — права и время не меняем */
    case 11: l = rstr(&s); s_path(s, l, path);                                  /* OPENDIR */
        if (f_stat(path, &z) != 2 || (h = s_newh()) < 0) { s_status(id, 2, "no such folder"); return; }
        scpy(hd[h].path, path, 200); hd[h].dir = 1; hd[h].lpos = 0;
        { int ln = f_list(path, hd[h].list, sizeof hd[h].list - 1); if (ln < 0) ln = 0; hd[h].list[ln] = 0; }
        s_handle(id, h); return;
    case 12: {                                                                  /* READDIR */
        if ((h = s_geth()) < 0 || !hd[h].dir) { s_status(id, 4, "bad handle"); return; }
        char *q = hd[h].list + hd[h].lpos;
        if (!*q) { s_status(id, 1, "end"); return; }
        so[k++] = 104; k += put32(so + k, id); int cnt_at = k; k += 4; int cnt = 0;
        while (*q && cnt < 40 && k < 30000) {
            char *e = q; while (*e && *e != '\n') e++;
            char nm[64]; int nl = e - q; if (nl > 63) nl = 63; memcpy(nm, q, nl); nm[nl] = 0;
            if (nl && nm[nl - 1] == '/') nm[--nl] = 0;
            q = *e ? e + 1 : e;
            if (!nl) continue;
            char full[300]; fmt(full, sizeof full, "%s%s%s", hd[h].path, hd[h].path[1] ? "/" : "", nm);
            u32 sz = 0; int t = f_stat(full, &sz);
            char un[200], ln_[300]; to_utf8(nm, un, sizeof un);
            fmt(ln_, sizeof ln_, "%s 1 runix runix %u Jan 1 00:00 %s", t == 2 ? "drwxr-xr-x" : "-rw-r--r--", t == 1 ? sz : 0, un);
            k += putcs(so + k, un); k += putcs(so + k, ln_); k += s_attrs(so + k, full); cnt++;
        }
        hd[h].lpos = q - hd[h].list;
        put32(so + cnt_at, cnt);
        s_send(so, k); return;
    }
    case 3: {                                                                   /* OPEN */
        l = rstr(&s); s_path(s, l, path); u32 fl = r32();
        if ((h = s_newh()) < 0) { s_status(id, 4, "too many open files"); return; }
        int t = f_stat(path, &z);
        if (fl & 2) {                                                           /* запись */
            if (t == 2) { s_status(id, 4, "it is a folder"); return; }
            if (t == 0 && !(fl & 8)) { s_status(id, 2, "no such file"); return; }
            if (t == 0 || (fl & 0x10)) { if (write_file(path, "", 0) < 0) { s_status(id, 3, "permission denied"); return; } z = 0; }
            hd[h].wr = 1; hd[h].wpos = z; hd[h].fd = -1;
        } else {
            if (t != 1) { s_status(id, 2, "no such file"); return; }
            hd[h].fd = f_open(path); hd[h].wr = 0;
            if (hd[h].fd < 0) { s_status(id, 3, "permission denied"); return; }
        }
        scpy(hd[h].path, path, 200); hd[h].dir = 0;
        s_handle(id, h); return;
    }
    case 4: if ((h = s_geth()) >= 0) { if (!hd[h].dir && !hd[h].wr && hd[h].fd >= 0) f_close(hd[h].fd); hd[h].path[0] = 0; } s_status(id, 0, "ok"); return;   /* CLOSE */
    case 5: {                                                                   /* READ */
        if ((h = s_geth()) < 0 || hd[h].wr || hd[h].dir) { s_status(id, 4, "bad handle"); return; }
        u32 hi = r32(), off = r32(), len = r32(); (void)hi;
        if (len > 32000) len = 32000;
        f_seek(hd[h].fd, off);
        so[k++] = 103; k += put32(so + k, id);
        int got = f_read(hd[h].fd, so + k + 4, len);
        if (got <= 0) { s_status(id, 1, "end"); return; }
        k += put32(so + k, got) + got; s_send(so, k); return;
    }
    case 6: {                                                                   /* WRITE: по порядку (scp, sftp put так и пишут) */
        if ((h = s_geth()) < 0 || !hd[h].wr) { s_status(id, 4, "bad handle"); return; }
        u32 hi = r32(), off = r32(); (void)hi;
        const u8 *d; int dl = rstr(&d);
        if (off != hd[h].wpos) { s_status(id, 4, "only in order"); return; }
        if (dl && !file_append(hd[h].path, d, dl, 0)) { s_status(id, 4, "disk full or denied"); return; }
        hd[h].wpos += dl; s_status(id, 0, "ok"); return;
    }
    case 13: l = rstr(&s); s_path(s, l, path); s_status(id, f_unlink(path) ? 0 : 4, "remove"); return;   /* REMOVE */
    case 14: l = rstr(&s); s_path(s, l, path); s_status(id, f_mkdir(path) ? 0 : 4, "mkdir"); return;     /* MKDIR */
    case 15: l = rstr(&s); s_path(s, l, path); s_status(id, f_unlink(path) ? 0 : 4, "rmdir"); return;    /* RMDIR */
    case 18: l = rstr(&s); s_path(s, l, path); l = rstr(&s); s_path(s, l, p2); s_status(id, f_rename(path, p2) ? 0 : 4, "rename"); return;
    }
    s_status(id, 8, "not supported");
}
static void sftp_input(const u8 *d, int n)
{
    if (sbn + n > (int)sizeof sb) { sbn = 0; return; }
    memcpy(sb + sbn, d, n); sbn += n;
    while (sbn >= 4) {
        u32 l = get32(sb);
        if (l > sizeof sb - 4) { sbn = 0; return; }
        if (sbn < (int)l + 4) return;
        sftp_packet(sb + 4, l);
        memmove(sb, sb + 4 + l, sbn - 4 - l); sbn -= 4 + l;
    }
}
/* ---------- (4.3) старый протокол scp (OpenSSH до 9.0: scp -t / scp -f) ---------- */
static int scpm;                                    /* 1 — принимаем файл (-t), 2 — отдаём (-f) */
static char scp_path[200], scp_name[200];
static u32 scp_left; static int scp_st;     /* st: 0 — ждём строку C, 1 — данные, 2 — ждём \0 после данных */
static char scp_line[300]; static int scp_ln;
static void chan_close(int status);
static void scp_ok(void) { char z = 0; chan_send(&z, 1); }
static void scp_err(const char *m) { char b[200]; int n = fmt(b, sizeof b, "\001scp: %s\n", m); chan_send(b, n); }
static void scp_start(const char *cmd)             /* «scp [-v] [-r] [-p] [-d] -t|-f ПУТЬ» */
{
    int dir_t = 0, to = 0; const char *p = cmd + 3;
    for (;;) {
        while (*p == ' ') p++;
        if (*p != '-') break;
        if (p[1] == 't') to = 1; else if (p[1] == 'f') to = 2; else if (p[1] == 'd') dir_t = 1;
        while (*p && *p != ' ') p++;
    }
    (void)dir_t;
    char u[200]; int i = 0; while (*p && i < 199) u[i++] = *p++; u[i] = 0;
    while (i > 0 && u[i - 1] == ' ') u[--i] = 0;
    s_path((const u8 *)u, slen(u), scp_path);
    scpm = to; scp_st = 0; scp_ln = 0;
    if (to == 1) { scp_ok(); return; }               /* готовы принять */
    if (to == 2) { scp_st = 0; return; }             /* ждём \0 от клиента */
    chan_close(1);
}
static void scp_send_file(void)
{
    u32 z; if (f_stat(scp_path, &z) != 1) { scp_err("no such file"); chan_close(1); scpm = 0; return; }
    const char *nm = scp_path; for (const char *q = scp_path; *q; q++) if (*q == '/') nm = q + 1;
    char u8n[200]; to_utf8(nm, u8n, sizeof u8n);
    char h[260]; int n = fmt(h, sizeof h, "C0644 %u %s\n", z, u8n);
    chan_send(h, n);
    scp_left = z; scp_st = 1;
}
static void scp_input(const u8 *d, int n)
{
    if (scpm == 2) {                                   /* отдаём: клиент шлёт \0 — «дальше» */
        for (int i = 0; i < n; i++) {
            if (d[i] != 0) { scpm = 0; chan_close(1); return; }
            if (scp_st == 0) scp_send_file();
            else if (scp_st == 1) {                     /* клиент принял заголовок: данные */
                int fd = f_open(scp_path); static u8 b[16384];
                for (u32 off = 0; fd >= 0 && off < scp_left; ) { int r = f_read(fd, b, sizeof b); if (r <= 0) break; chan_send((char *)b, r); off += r; }
                if (fd >= 0) f_close(fd);
                scp_ok(); scp_st = 2;
            } else { scpm = 0; chan_close(0); return; }   /* клиент принял файл — всё */
        }
        return;
    }
    for (int i = 0; i < n; ) {                          /* принимаем */
        if (scp_st == 1) {
            int k = n - i; if ((u32)k > scp_left) k = scp_left;
            if (k && !file_append(scp_name, d + i, k, 0)) { scp_err("can not write (disk full or no rights)"); chan_close(1); scpm = 0; return; }
            scp_left -= k; i += k;
            if (!scp_left) scp_st = 2;
            continue;
        }
        if (scp_st == 2) { i++; scp_ok(); scp_st = 0; continue; }   /* \0 после данных */
        char c = d[i++];
        if (c != '\n') { if (scp_ln < 299) scp_line[scp_ln++] = c; continue; }
        scp_line[scp_ln] = 0; scp_ln = 0;
        if (scp_line[0] == 'T') { scp_ok(); continue; }                   /* время файла — пропустить */
        if (scp_line[0] == 'E') { scp_ok(); continue; }
        if (scp_line[0] == 'D') { scp_err("folders: use sftp"); continue; }
        if (scp_line[0] != 'C') { scp_err("bad command"); chan_close(1); scpm = 0; return; }
        const char *q = scp_line + 1; while (*q && *q != ' ') q++; while (*q == ' ') q++;
        u32 sz = 0; while (*q >= '0' && *q <= '9') sz = sz * 10 + *q++ - '0'; while (*q == ' ') q++;
        char nm[200]; from_utf8(q, nm, sizeof nm);
        u32 z; if (f_stat(scp_path, &z) == 2) fmt(scp_name, sizeof scp_name, "%s%s%s", scp_path, scp_path[1] ? "/" : "", nm);
        else scpy(scp_name, scp_path, sizeof scp_name);
        if (write_file(scp_name, "", 0) < 0) { scp_err("permission denied"); continue; }
        scp_left = sz; scp_st = sz ? 1 : 2;
        scp_ok();
    }
}
static void chan_close(int status)
{
    u8 m[100]; int k = 0;
    m[k++] = 98; k += put32(m + k, peer_chan); k += putcs(m + k, "exit-status"); m[k++] = 0; k += put32(m + k, status);
    send_pkt(m, k);
    k = 0; m[k++] = 96; k += put32(m + k, peer_chan); send_pkt(m, k);
    k = 0; m[k++] = 97; k += put32(m + k, peer_chan); send_pkt(m, k);
    chan_open = 0;
}

static int session(void)
{
    int authed = 0;
    for (;;) {
        int n = recv_pkt(authed ? 600000 : 60000);     /* 10 минут тишины — выходим; (4.3) до входа — минута */
        if (n < 0 || done) return 0;
        rp = pay + 1; re = pay + n;
        u8 m[600]; int k = 0;
        switch (pay[0]) {
        case 1: return 0;                              /* DISCONNECT */
        case 2: case 4: case 3: break;                 /* IGNORE, DEBUG, UNIMPLEMENTED */
        case 20:                                       /* новый обмен ключами (раз в гигабайт) */
            if (n > (int)sizeof ic) return 0;
            memcpy(ic, pay, n); ic_n = n;
            enc = 1;
            if (!kexinit_send() || !do_kex()) return 0;
            break;
        case 5: {                                      /* SERVICE_REQUEST */
            const u8 *s; int l = rstr(&s);
            m[k++] = 6; k += putstr(m + k, s, l);
            send_pkt(m, k);
            break;
        }
        case 50: {                                     /* USERAUTH_REQUEST */
            const u8 *u, *sv, *meth; int ul = rstr(&u), sl = rstr(&sv), ml = rstr(&meth);
            (void)sl;
            char uname[64], meth_s[32];
            int i; for (i = 0; i < ul && i < 63; i++) uname[i] = u[i]; uname[i] = 0;
            for (i = 0; i < ml && i < 31; i++) meth_s[i] = meth[i]; meth_s[i] = 0;
            if (!sncmp(meth_s, "publickey", 10)) {      /* (4.3) вход по ключу */
                int has_sig = rbyte();
                const u8 *al, *bl, *sg = 0; int all = rstr(&al), bll = rstr(&bl), sgl = has_sig ? rstr(&sg) : 0;
                char alg[40], cu[64]; for (i = 0; i < all && i < 39; i++) alg[i] = al[i]; alg[i] = 0;
                from_utf8(uname, cu, 64);
                int known = (sys(SYS_NET, 15, (int)cu, 0) == 1 || sys(SYS_NET, 23, (int)cu, 0) == 1) && key_listed(cu, bl, bll);
                if (known && !has_sig) {                /* «такой ключ подойдёт?» — да */
                    m[k++] = 60; k += putstr(m + k, al, all);
                    if (k + 4 + bll < (int)sizeof m) { k += putstr(m + k, bl, bll); send_pkt(m, k); break; }
                    k = 0;
                }
                if (known && has_sig) {
                    static u8 sd[4096]; int dl = 0;
                    if (all + bll + ul + 120 < (int)sizeof sd) {
                        dl += putstr(sd + dl, sess, 32); sd[dl++] = 50; dl += putstr(sd + dl, u, ul); dl += putcs(sd + dl, "ssh-connection");
                        dl += putcs(sd + dl, "publickey"); sd[dl++] = 1; dl += putstr(sd + dl, al, all); dl += putstr(sd + dl, bl, bll);
                        if (key_sig_ok(alg, bl, bll, sg, sgl, sd, dl)) {
                            authed = 1; scpy(who, cu, sizeof who); sys(SYS_NET, 24, (int)who, 0);   /* (4.3) дальше — с правами вошедшего */
                            m[k++] = 52; send_pkt(m, k);
                            char msg[100]; fmt(msg, sizeof msg, "%s %s", who, T("вошёл по ключу", "signed in with a key")); status_add(msg);
                            fmt(cwd, sizeof cwd, "/home/%s", who);
                            u32 sz; if (f_stat(cwd, &sz) != 2) scpy(cwd, "/", sizeof cwd);
                            break;
                        }
                    }
                    char msg[100]; fmt(msg, sizeof msg, "%s: %s", T("неверная подпись ключа", "bad key signature"), cu); status_add(msg);
                }
            }
            if (!sncmp(meth_s, "password", 9)) {
                rbyte();
                const u8 *pw; int pl = rstr(&pw);
                char pass[128], pu[64], cu[64]; for (i = 0; i < pl && i < 127; i++) { pass[i] = pw[i]; } pass[i] = 0;
                from_utf8(pass, pu, 64); from_utf8(uname, cu, 64);
                if (sys(SYS_NET, 14, (int)cu, (int)pu) == 1) {   /* (4.3) любой пользователь: права — его собственные */
                    authed = 1; scpy(who, cu, sizeof who); sys(SYS_NET, 24, (int)who, 0);   /* (4.3) дальше — с правами вошедшего */
                    m[k++] = 52; send_pkt(m, k);
                    char msg[100]; fmt(msg, sizeof msg, "%s %s", who, T("вошёл", "signed in")); status_add(msg);
                    fmt(cwd, sizeof cwd, "/home/%s", who);
                    u32 sz; if (f_stat(cwd, &sz) != 2) scpy(cwd, "/", sizeof cwd);
                    break;
                }
                char msg[100]; fmt(msg, sizeof msg, "%s: %s", T("неверный пароль", "wrong password"), cu); status_add(msg);
                sleep_ms(1500);                        /* подбирать пароль — медленно */
            }
            k = 0; m[k++] = 51; k += putcs(m + k, "publickey,password"); m[k++] = 0;
            send_pkt(m, k);
            break;
        }
        case 80: {                                     /* GLOBAL_REQUEST: keepalive и прочее */
            const u8 *s; rstr(&s);
            if (rbyte()) { m[0] = 82; send_pkt(m, 1); }
            break;
        }
        case 90: {                                     /* CHANNEL_OPEN */
            const u8 *t; int tl = rstr(&t);
            u32 sender = r32(), win = r32(); r32();
            if (!authed || tl != 7 || sncmp((const char *)t, "session", 7) || chan_open) {
                m[k++] = 92; k += put32(m + k, sender); k += put32(m + k, 1); k += putcs(m + k, "only one session"); k += putcs(m + k, "");
                send_pkt(m, k);
                break;
            }
            peer_chan = sender; peer_win = win; chan_open = 1;
            m[k++] = 91; k += put32(m + k, peer_chan); k += put32(m + k, 0); k += put32(m + k, 0x100000); k += put32(m + k, 32768);
            send_pkt(m, k);
            break;
        }
        case 98: {                                     /* CHANNEL_REQUEST */
            r32();
            const u8 *t; int tl = rstr(&t);
            int want = rbyte();
            char typ[32]; int i; for (i = 0; i < tl && i < 31; i++) typ[i] = t[i]; typ[i] = 0;
            int ok = !sncmp(typ, "pty-req", 8) || !sncmp(typ, "shell", 6) || !sncmp(typ, "env", 4) || !sncmp(typ, "exec", 5) || !sncmp(typ, "window-change", 14) || !sncmp(typ, "subsystem", 10);
            if (want) { m[k++] = ok ? 99 : 100; k += put32(m + k, peer_chan); send_pkt(m, k); }
            if (!sncmp(typ, "shell", 6)) {
                char b[300];
                fmt(b, sizeof b, "%s %s.\n%s\n\n", T("Runix: удалённый терминал. Здравствуйте,", "Runix remote terminal. Hello,"), who,
                    T("exit — выйти. Программы с окном здесь не работают.", "exit - leave. Programs with a window do not work here."));
                chan_text(b, slen(b));
                prompt();
            }
            if (!sncmp(typ, "subsystem", 10)) { const u8 *c; int cl = rstr(&c); if (cl == 4 && !sncmp((const char *)c, "sftp", 4)) { sftp = 1; sbn = 0; } }
            if (!sncmp(typ, "exec", 5)) {              /* ssh АДРЕС команда */
                const u8 *c; int cl = rstr(&c);
                char cmd[400], cc[400]; for (i = 0; i < cl && i < 399; i++) cmd[i] = c[i]; cmd[i] = 0;
                from_utf8(cmd, cc, sizeof cc);
                if (!sncmp(cc, "scp ", 4)) { scp_start(cc); break; }   /* (4.3) старый scp: дальше — по данным канала */
                run(cc);
                chan_close(0);
            }
            break;
        }
        case 93: r32(); peer_win += r32(); break;      /* WINDOW_ADJUST */
        case 94: {                                     /* CHANNEL_DATA */
            r32();
            const u8 *d; int dl = rstr(&d);
            static u32 got;
            got += dl;
            if (got > 0x80000) { m[k++] = 93; k += put32(m + k, peer_chan); k += put32(m + k, got); send_pkt(m, k); got = 0; }
            if (scpm) scp_input(d, dl);
            else if (sftp) sftp_input(d, dl);
            else if (!on_input(d, dl)) { chan_s("logout\r\n"); chan_close(0); }
            break;
        }
        case 96: if ((sftp || scpm) && chan_open) { scpm = 0; chan_close(0); } break;   /* EOF: (4.3) у sftp — закрыть канал, клиент этого ждёт */
        case 97: if (chan_open) chan_close(0); return 1;   /* CLOSE */
        default: {
            m[k++] = 3; k += put32(m + k, seq_in - 1);  /* UNIMPLEMENTED */
            send_pkt(m, k);
        }
        }
        if (!chan_open && authed && pay[0] == 97) return 1;
    }
}

static void connection(void)
{
    in_n = 0; enc = 0; seq_in = seq_out = 0; have_sess = 0; chan_open = 0; ln = 0; esc = 0; sftp = 0; scpm = 0;
    for (int i = 0; i < 4; i++) { if (hd[i].path[0] && !hd[i].dir && !hd[i].wr && hd[i].fd >= 0) f_close(hd[i].fd); hd[i].path[0] = 0; }
    char v[40]; int n = fmt(v, sizeof v, "%s\r\n", vs);
    send_all(v, n);
    /* строка версии клиента */
    for (int tries = 0; tries < 50; tries++) {
        int e = -1;
        for (int i = 0; i < in_n; i++) if (in[i] == '\n') { e = i; break; }
        if (e < 0) { if (!fill(in_n + 1, 10000)) return; continue; }
        int l = e; if (l && in[l - 1] == '\r') l--;
        if (l > 255) l = 255;
        memcpy(vc, in, l); vc[l] = 0;
        consume(e + 1);
        if (!sncmp(vc, "SSH-", 4)) break;
        vc[0] = 0;
    }
    if (sncmp(vc, "SSH-2.0", 7)) return;
    if (!kexinit_send()) return;
    for (;;) {
        n = recv_pkt(10000);
        if (n < 0) return;
        if (pay[0] == 20) break;
    }
    if (n > (int)sizeof ic) return;
    memcpy(ic, pay, n); ic_n = n;
    if (!do_kex()) return;
    served++;
    session();
    sys(SYS_NET, 24, 0, 0);                        /* снова как служба */
    if (who[0]) { char m[60]; fmt(m, sizeof m, "%s %s", who, T("вышел", "left")); status_add(m); }
    who[0] = 0;
}

int main(const char *args)
{
    int port = to_int(args, 0);
    if (port <= 0 || port > 65535) port = 22;
    load_key();
    char ip[20], fp[80], info[500];
    if (!net_my_ip()) net_listen(port, 10);
    my_addr(ip);
    fingerprint(fp);
    if (port == 22) fmt(info, sizeof info, "  ssh %s@%s\n\n%s\n  %s", T("ИМЯ", "NAME"), ip, T("Отпечаток ключа сервера (ssh спросит при первом входе):", "Server key fingerprint (ssh asks about it the first time):"), fp);
    else fmt(info, sizeof info, "  ssh -p %d %s@%s\n\n%s\n  %s", port, T("ИМЯ", "NAME"), ip, T("Отпечаток ключа сервера (ssh спросит при первом входе):", "Server key fingerprint (ssh asks about it the first time):"), fp);
    int last = -1;
    for (;;) {
        if (served != last) { last = served; status_draw(T("Удалённый терминал Runix (SSH)", "Runix remote terminal (SSH)"), info); }
        if (want_stop() || done) break;
        if (net_listen(port, 400)) { connection(); net_close(); served++; }
        else sleep_ms(30);
    }
    puts(T("SSH-сервер остановлен.\n", "SSH server stopped.\n"));
    return 0;
}
