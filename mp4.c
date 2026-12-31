/* ============================================================
   mp4.c — разбор MP4 (ISO/IEC 14496-12): дерево "коробок".
   Нужное: moov/trak/mdia (mdhd, hdlr, minf/stbl: stsd, stts,
   ctts, stsc, stsz, stco/co64, stss). Получаем для каждого кадра:
   где он лежит в файле, размер и время.
   ============================================================ */
#include "mp4.h"
#if __STDC_HOSTED__
#include <string.h>                 /* на Mac (проверка) */
#else
#include "runix.h"                  /* в Runix */
#endif

static unsigned be32(const unsigned char *p) { return ((unsigned)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
static unsigned be16(const unsigned char *p) { return (p[0] << 8) | p[1]; }
static int is(const unsigned char *p, const char *t) { return p[0] == t[0] && p[1] == t[1] && p[2] == t[2] && p[3] == t[3]; }

struct pool { unsigned char *p; unsigned used, size; };
static void *take(struct pool *pl, unsigned n)
{
    n = (n + 7) & ~7u;
    if (n > pl->size - pl->used) return 0;
    void *r = pl->p + pl->used; pl->used += n; return r;
}

struct tk {                                     /* сырые таблицы, пока читаем trak */
    unsigned id;
    const unsigned char *stts, *ctts, *stsc, *stsz, *stco, *stss; int co64;
    unsigned stts_len, stsc_len, stsz_len, stco_len, stss_len;   /* (4.5) длины таблиц: число строк — из файла, верить ему нельзя */
    const unsigned char *stsd; unsigned stsd_len;
    unsigned timescale, duration; int handler;
};

static void walk(const unsigned char *p, const unsigned char *e, struct tk *t, int depth)
{
    if (depth > 8) return;
    while (e - p >= 8) {
        unsigned sz = be32(p), hdr = 8;
        if (sz == 1 && e - p >= 16) { sz = be32(p + 12); hdr = 16; }        /* 64 бит: берём младшие 32 */
        if (sz == 0) sz = e - p;
        if (sz < hdr || sz > (unsigned)(e - p)) return;   /* не p + sz > e: в 32 битах сумма переполняется */
        const unsigned char *b = p + hdr, *be = p + sz, *ty = p + 4;
        unsigned bl = sz - hdr;
        if (is(ty, "mdia") || is(ty, "minf") || is(ty, "stbl")) walk(b, be, t, depth + 1);
        else if (bl < 8) ;                          /* пустая коробка — пропустить */
        else if (is(ty, "tkhd")) { if (bl >= 24) t->id = b[0] == 1 ? be32(b + 20) : be32(b + 12); }
        else if (is(ty, "mdhd")) {
            if (bl < 20 || (b[0] == 1 && bl < 32)) return;
            if (b[0] == 1) { t->timescale = be32(b + 20); t->duration = be32(b + 28); }
            else { t->timescale = be32(b + 12); t->duration = be32(b + 16); }
        }
        else if (is(ty, "hdlr")) t->handler = bl < 12 ? 0 : is(b + 8, "vide") ? 'v' : is(b + 8, "soun") ? 'a' : 0;
        else if (is(ty, "stsd")) { t->stsd = b; t->stsd_len = be - b; }
        else if (is(ty, "stts")) { t->stts = b; t->stts_len = bl; }
        else if (is(ty, "ctts")) t->ctts = b;
        else if (is(ty, "stsc")) { t->stsc = b; t->stsc_len = bl; }
        else if (is(ty, "stsz")) { t->stsz = b; t->stsz_len = bl; }
        else if (is(ty, "stco")) { t->stco = b; t->co64 = 0; t->stco_len = bl; }
        else if (is(ty, "co64")) { t->stco = b; t->co64 = 1; t->stco_len = bl; }
        else if (is(ty, "stss")) { t->stss = b; t->stss_len = bl; }
        p += sz;
    }
}

/* esds: найти AudioSpecificConfig (дескриптор 5) */
static int esds_cfg(const unsigned char *p, const unsigned char *e, unsigned char *out)
{
    p += 4;                                     /* версия и флаги */
    while (p < e) {
        int tag = *p++; unsigned len = 0;
        for (int i = 0; i < 4 && p < e; i++) { int c = *p++; len = (len << 7) | (c & 0x7F); if (!(c & 0x80)) break; }
        if (e - p < 13 && tag != 5) return 0;
        if (tag == 3) { int fl = p[2]; p += 3; if (fl & 0x80) p += 2; if (fl & 0x40) p += 1 + *p; if (fl & 0x20) p += 2; continue; }
        if (tag == 4) { p += 13; continue; }
        if (tag == 5) { if (len > 64) len = 64; if (len > (unsigned)(e - p)) return 0; memcpy(out, p, len); return len; }
        if (len > (unsigned)(e - p)) return 0;
        p += len;
    }
    return 0;
}

static int fill(struct mp4_track *T, struct tk *t, struct pool *pl)
{
    if (!t->stsz || !t->stco || !t->stsc || !t->stts || !t->stsd) return -1;
    if (t->stsd_len < 16 || t->stsz_len < 12 || t->stco_len < 8 || t->stsc_len < 8) return -1;
    T->kind = t->handler; T->timescale = t->timescale; T->duration = t->duration; T->id = t->id;
    /* описание кодека */
    const unsigned char *d = t->stsd + 8;           /* версия+флаги+число записей */
    unsigned dl = t->stsd_len - 8;
    if (be32(d) < dl) dl = be32(d);
    if (dl < (T->kind == 'v' ? 86 : 36)) return -1;
    memcpy(T->codec, d + 4, 4); T->codec[4] = 0;
    if (T->kind == 'v') {
        T->width = be16(d + 32); T->height = be16(d + 34);
        const unsigned char *q = d + 86, *qe = d + dl;
        while (qe - q >= 8) {
            unsigned s = be32(q);
            if (s < 8 || s > (unsigned)(qe - q)) break;
            if (is(q + 4, "avcC") && s >= 8 + 7 && s - 8 <= sizeof(T->cfg)) { memcpy(T->cfg, q + 8, s - 8); T->cfg_len = s - 8; T->nal_len = (q[8 + 4] & 3) + 1; }
            q += s;
        }
    } else if (T->kind == 'a') {
        T->channels = be16(d + 24); T->rate = be16(d + 32);
        int ver = be16(d + 16);
        const unsigned char *q = d + 36 + (ver == 1 ? 16 : ver == 2 ? 36 : 0), *qe = d + dl;
        while (qe - q >= 8) {
            unsigned s = be32(q);
            if (s < 8 || s > (unsigned)(qe - q)) break;
            if (is(q + 4, "esds") && s > 12) T->cfg_len = esds_cfg(q + 8, q + s, T->cfg);
            q += s;
        }
    }
    /* размеры */
    unsigned fixed = be32(t->stsz + 4), n = be32(t->stsz + 8);
    if (n > 0x1000000 || (!fixed && n > (t->stsz_len - 12) / 4)) return -1;   /* (4.5) кадров больше, чем строк в таблице; n * 4 не переполнится */
    T->n = n;
    T->off = take(pl, n * 4); T->size = take(pl, n * 4); T->key = take(pl, n);   /* время кадров не храним: 9 байт на кадр */
    T->dts = 0; T->cts = 0;
    if (!T->off || !T->size || !T->key) return -2;
    for (unsigned i = 0; i < n; i++) T->size[i] = fixed ? fixed : be32(t->stsz + 12 + i * 4);
    /* куски (chunks) -> смещения */
    unsigned nsc = be32(t->stsc + 4), nco = be32(t->stco + 4), s = 0, k0 = 0;
    if (nsc > (t->stsc_len - 8) / 12) nsc = (t->stsc_len - 8) / 12;
    if (nco > (t->stco_len - 8) / (t->co64 ? 8 : 4)) nco = (t->stco_len - 8) / (t->co64 ? 8 : 4);
    for (unsigned i = 0; i < n; i++) T->off[i] = 0;
    for (unsigned c = 0; c < nco && s < n; c++) {
        unsigned per = 1;
        while (k0 + 1 < nsc && be32(t->stsc + 8 + (k0 + 1) * 12) <= c + 1) k0++;   /* строки идут по порядку: каждый раз с начала не ищем */
        if (nsc && be32(t->stsc + 8 + k0 * 12) <= c + 1) per = be32(t->stsc + 8 + k0 * 12 + 4);
        unsigned o = t->co64 ? be32(t->stco + 8 + c * 8 + 4) : be32(t->stco + 8 + c * 4);
        for (unsigned k = 0; k < per && s < n; k++) { T->off[s] = o; o += T->size[s]; s++; }
    }
    if (t->stss) {
        for (unsigned i = 0; i < n; i++) T->key[i] = 0;
        unsigned nk = t->stss_len < 8 ? 0 : be32(t->stss + 4);
        if (nk > (t->stss_len - 8) / 4) nk = t->stss_len < 8 ? 0 : (t->stss_len - 8) / 4;
        for (unsigned k = 0; k < nk; k++) { unsigned i = be32(t->stss + 8 + k * 4); if (i >= 1 && i <= n) T->key[i - 1] = 1; }
    } else for (unsigned i = 0; i < n; i++) T->key[i] = 1;
    return 0;
}

int mp4_parse(struct mp4 *m, const unsigned char *buf, unsigned len, void *mem, unsigned memsize)
{
    struct pool pl = { (unsigned char *)mem, 0, memsize };
    memset(m, 0, sizeof(*m));
    const unsigned char *p = buf, *e = buf + len;
    while (p + 8 <= e) {                            /* верхний уровень: ищем moov */
        unsigned sz = be32(p), hdr = 8;
        if (sz == 1 && e - p < 16) break;
        if (sz == 1) { if (be32(p + 8)) { m->err = "file too big"; return -1; } sz = be32(p + 12); hdr = 16; }
        if (sz == 0) sz = e - p;
        if (sz < hdr) break;
        if (is(p + 4, "moov")) {
            if (sz > (unsigned)(e - p)) { m->err = "moov cut"; return -1; }
            const unsigned char *q = p + hdr, *qe = p + sz;
            while (qe - q >= 8) {
                unsigned s2 = be32(q);
                if (s2 < 8 || s2 > (unsigned)(qe - q)) break;
                if (is(q + 4, "mvex")) {                /* фрагменты: значения по умолчанию для дорожек */
                    for (const unsigned char *x = q + 8; q + s2 - x >= 32; x += be32(x) >= 8 && be32(x) <= (unsigned)(q + s2 - x) ? be32(x) : 32)
                        if (is(x + 4, "trex")) {
                            unsigned id = be32(x + 12);
                            struct mp4_track *T = m->v.id == id ? &m->v : m->a.id == id ? &m->a : 0;
                            if (T) { T->trex_dur = be32(x + 20); T->trex_size = be32(x + 24); T->trex_flags = be32(x + 28); }
                        }
                }
                if (is(q + 4, "trak")) {
                    struct tk t; memset(&t, 0, sizeof(t));
                    walk(q + 8, q + s2, &t, 0);
                    struct mp4_track *T = t.handler == 'v' && !m->v.kind ? &m->v : t.handler == 'a' && !m->a.kind ? &m->a : 0;
                    if (T) { int fr = fill(T, &t, &pl); if (fr < 0) { T->kind = 0; T->n = 0; if (fr == -2) { m->err = "out of memory"; return -1; } } }
                }
                q += s2;
            }
            if (!m->v.kind && !m->a.kind) { m->err = "no tracks"; return -1; }
            return 0;
        }
        if ((unsigned)(e - p) < sz) break;
        p += sz;
    }
    m->err = "no moov";
    return -1;
}

int mp4_find_moov(const unsigned char *buf, unsigned len, unsigned *off, unsigned *size)
{
    unsigned o = 0;
    while (o < len && len - o >= 16) {              /* (4.6) o + 16 переполнялось: чтение мимо файла */
        unsigned sz = be32(buf + o), hdr = 8;
        if (sz == 1) { if (be32(buf + o + 8)) return 0; sz = be32(buf + o + 12); hdr = 16; }
        if (sz < hdr || o + sz < o) return 0;           /* o + sz переполнилось — иначе вечный цикл */
        if (is(buf + o + 4, "moov")) { *off = o; *size = sz; return 1; }
        o += sz;
    }
    *off = o;                                       /* дальше этих байтов: moov где-то после */
    return 0;
}

/* ---------- фрагментированный MP4 ----------
   В HLS (PeerTube) кадры описаны не в moov, а кусками: moof (traf: tfhd, tfdt, trun) + mdat.
   Таблицы готовим сразу на весь ролик (сколько кадров — по длительности), а места
   заполняем, когда приходит moof: номер первого кадра = время начала (tfdt) / длительность кадра.
   Так фрагменты можно разбирать в любом порядке (перемотка в середину). */
int mp4_frag_tables(struct mp4 *m, int vcap, int acap, void *mem, unsigned memsize)
{
    struct pool pl = { (unsigned char *)mem, 0, memsize };
    struct mp4_track *T[2] = { &m->v, &m->a };
    int cap[2] = { vcap, acap };
    for (int k = 0; k < 2; k++) {
        if (!T[k]->kind) continue;
        int n = cap[k];
        T[k]->off = take(&pl, n * 4); T[k]->size = take(&pl, n * 4); T[k]->key = take(&pl, n);
        if (!T[k]->off || !T[k]->size || !T[k]->key) return -1;
        memset(T[k]->size, 0, n * 4); memset(T[k]->key, 0, n);
        T[k]->cap = n; T[k]->n = n;
    }
    return 0;
}
int mp4_parse_moof(struct mp4 *m, const unsigned char *moof, unsigned len, unsigned moof_off)
{
    if (len < 16 || !is(moof + 4, "moof")) return -1;
    unsigned msz = be32(moof);
    if (msz > len || msz < 8) return -1;
    for (const unsigned char *t = moof + 8; moof + msz - t >= 8; ) {
        unsigned tsz = be32(t);
        if (tsz < 8 || tsz > (unsigned)(moof + msz - t)) break;
        if (is(t + 4, "traf")) {
            struct mp4_track *T = 0;
            unsigned long long base = moof_off;
            unsigned dur = 0, size = 0, flags = 0, tid = 0;
            unsigned long long tdt = 0; int have_tdt = 0;
            unsigned pos = 0; int have_pos = 0;          /* куда класть следующий кадр */
            for (const unsigned char *x = t + 8; t + tsz - x >= 8; ) {
                unsigned xs = be32(x);
                if (xs < 8 || xs > (unsigned)(t + tsz - x)) break;
                const unsigned char *b = x + 8, *xe = x + xs;
                if (is(x + 4, "tfhd")) {
                    if (xs < 16) return -1;
                    unsigned fl = be32(b) & 0xFFFFFF; const unsigned char *p = b + 8;
                    if (xe - p < (fl & 1 ? 8 : 0) + (fl & 2 ? 4 : 0) + (fl & 8 ? 4 : 0) + (fl & 0x10 ? 4 : 0) + (fl & 0x20 ? 4 : 0)) return -1;
                    tid = be32(b + 4);
                    T = m->v.id == tid ? &m->v : m->a.id == tid ? &m->a : 0;
                    if (!T) break;
                    dur = T->trex_dur; size = T->trex_size; flags = T->trex_flags;
                    if (fl & 1) { base = ((unsigned long long)be32(p) << 32) | be32(p + 4); p += 8; }
                    if (fl & 2) p += 4;
                    if (fl & 8) { dur = be32(p); p += 4; }
                    if (fl & 0x10) { size = be32(p); p += 4; }
                    if (fl & 0x20) { flags = be32(p); p += 4; }
                } else if (is(x + 4, "tfdt")) {
                    if (xs < (b[0] == 1 ? 20 : 16)) return -1;
                    tdt = b[0] == 1 ? ((unsigned long long)be32(b + 4) << 32) | be32(b + 8) : be32(b + 4);
                    have_tdt = 1;
                } else if (is(x + 4, "trun") && T) {
                    if (xs < 16) return -1;
                    unsigned fl = be32(b) & 0xFFFFFF, cnt = be32(b + 4);
                    unsigned row = (fl & 0x100 ? 4 : 0) + (fl & 0x200 ? 4 : 0) + (fl & 0x400 ? 4 : 0) + (fl & 0x800 ? 4 : 0), hd = (fl & 1 ? 4 : 0) + (fl & 4 ? 4 : 0);
                    if (cnt > 100000 || xs < 16 + hd + cnt * row) return -1;   /* (4.5) строк больше, чем места в коробке */
                    const unsigned char *p = b + 8;
                    unsigned off = (unsigned)base;
                    if (fl & 1) { off = (unsigned)base + (int)be32(p); p += 4; }
                    else if (have_pos) off = pos;
                    unsigned first_flags = flags; int has_first = 0;
                    if (fl & 4) { first_flags = be32(p); p += 4; has_first = 1; }
                    unsigned d0 = dur;
                    if ((fl & 0x100) && cnt) d0 = be32(p);                 /* длительность кадра: по первому */
                    if (!T->frag_dur && d0) T->frag_dur = d0;
                    unsigned fd = T->frag_dur ? T->frag_dur : 1;
                    if (!have_pos) {                             /* место первого кадра — по времени */
                        unsigned idx = !have_tdt ? 0 : (tdt >> 32) ? 0xFFFFFFFFu : ((unsigned)tdt + fd / 2) / fd;   /* 32 бита: в Runix нет 64-битного деления */
                        pos = 0; have_pos = 1;
                        T->frag_first = idx;
                    }
                    for (unsigned i = 0; i < cnt; i++) {
                        unsigned sd = dur, ss = size, sf = (i == 0 && has_first) ? first_flags : flags;
                        if (fl & 0x100) { sd = be32(p); p += 4; }
                        if (fl & 0x200) { ss = be32(p); p += 4; }
                        if (fl & 0x400) { sf = be32(p); p += 4; }
                        if (fl & 0x800) p += 4;
                        if (p > t + tsz) return -1;
                        (void)sd;
                        unsigned k = T->frag_first++;
                        if (k < (unsigned)T->cap) {
                            T->off[k] = off; T->size[k] = ss ? ss : 1;
                            T->key[k] = T->kind == 'a' ? 1 : !((sf >> 16) & 1);
                        }
                        off += ss;
                    }
                    pos = off;
                }
                x += xs;
            }
        }
        t += tsz;
    }
    return 0;
}
