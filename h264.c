/* ============================================================
   h264.c — свой декодер видео H.264 (AVC) для Runix.
   Всё по стандарту ITU-T H.264, без чужого кода:
     - разбор потока: NAL, SPS, PPS, заголовок среза;
     - CAVLC и CABAC (арифметическое кодирование) — профили
       Baseline, Main и High (4:2:0, 8 бит, кадры без полей);
     - I, P и B кадры: прямое предсказание (spatial и temporal),
       взвешенное (явное и неявное) предсказание;
     - внутри кадра: 4x4, 8x8 (с фильтром соседей), 16x16, цвет;
     - движение: медиана векторов, четверть точки (фильтр из
       6 точек), восьмая точки для цвета;
     - преобразования 4x4 и 8x8, DC Адамара, матрицы масштаба;
     - фильтр блочности; опорные кадры (скользящее окно, MMCO);
       порядок показа по POC.
   Таблицы — tools/video/h264_tab.inc и h264_cabac_tab.inc (числа
   стандарта). Проверка: tools/video/h264test сравнивает кадры с
   декодером macOS бит в бит.
   ============================================================ */
#include "h264.h"
#if __STDC_HOSTED__
#include <string.h>                 /* на Mac (проверка) */
#else
#include "runix.h"                  /* в Runix */
#endif
#include "tools/video/h264_tab.inc"
#include "tools/video/h264_cabac_tab.inc"
#ifdef H264_DEBUG
#include <stdio.h>
#define DBG(...) fprintf(stderr, __VA_ARGS__)
#else
#define DBG(...)
#endif

#define MAXW_MB 120                  /* до 1920 точек */
#define MAXH_MB 68                   /* до 1088 */

enum { MB_I4 = 1, MB_I8, MB_I16, MB_PCM, MB_INTER, MB_PSKIP, MB_BSKIP, MB_BDIRECT };
#define IS_INTRA(t) ((t) >= MB_I4 && (t) <= MB_PCM)
#define IS_SKIP(t) ((t) == MB_PSKIP || (t) == MB_BSKIP)

static inline int clip255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static inline int clip3(int lo, int hi, int v) { return v < lo ? lo : v > hi ? hi : v; }
static inline int absi(int v) { return v < 0 ? -v : v; }

/* ---------- биты ---------- */
struct bits { const hu8 *p; int pos, size, stop; };
static hu32 peek(struct bits *b, int n)              /* n <= 25 */
{
    if (b->pos >= b->size) return 0;                 /* (4.6) данные кончились: дальше — нули (в конце rbsp 8 запасных байт) */
    int o = b->pos >> 3;
    hu32 v = ((hu32)b->p[o] << 24) | ((hu32)b->p[o + 1] << 16) | ((hu32)b->p[o + 2] << 8) | b->p[o + 3];
    return (v << (b->pos & 7)) >> (32 - n);
}
static hu32 getb(struct bits *b, int n)
{
    if (n == 0) return 0;
    if (n > 24) { hu32 hi = getb(b, n - 16); return (hi << 16) | getb(b, 16); }
    hu32 v = peek(b, n); b->pos += n; return v;
}
static int get1(struct bits *b) { if (b->pos >= b->size) { b->pos = b->size + 1; return 0; } int v = (b->p[b->pos >> 3] >> (7 - (b->pos & 7))) & 1; b->pos++; return v; }
static hu32 ue(struct bits *b)
{
    int z = 0;
    while (!get1(b)) { if (++z > 31 || b->pos > b->size) return 0; }
    return z ? ((1u << z) - 1 + getb(b, z)) : 0;
}
/* (4.6) число не больше max; больше — max + 1 (вызывающий проверит). Раньше огромные числа из файла становились отрицательными и проходили проверки */
static int uem(struct bits *b, int max) { hu32 v = ue(b); return v > (hu32)max ? max + 1 : (int)v; }
static int se(struct bits *b) { hu32 k = ue(b); return (k & 1) ? (int)((k + 1) >> 1) : -(int)(k >> 1); }
static int more_rbsp(struct bits *b) { return b->pos < b->stop; }

/* ---------- коды CAVLC ---------- */
struct vlc { hu16 code; hu8 len, val; };
struct vtab { struct vlc e[70]; int n; };
static struct vtab vt_token[4], vt_token_cdc, vt_tz[15], vt_tz_cdc[3], vt_run[7];
static int vlc_ready;
static void vt_add(struct vtab *t, int len, int code, int val) { if (len) { t->e[t->n].len = len; t->e[t->n].code = code; t->e[t->n].val = val; t->n++; } }
static void vt_sort(struct vtab *t)
{
    for (int i = 0; i < t->n; i++) for (int j = i + 1; j < t->n; j++)
        if (t->e[j].len < t->e[i].len) { struct vlc x = t->e[i]; t->e[i] = t->e[j]; t->e[j] = x; }
}
static int vt_read(struct bits *b, struct vtab *t)
{
    for (int i = 0; i < t->n; i++) {
        hu32 v = peek(b, t->e[i].len);
        if (v == t->e[i].code) { b->pos += t->e[i].len; return t->e[i].val; }
    }
    return -1;
}
static void vlc_init(void)
{
    if (vlc_ready) return;
    for (int k = 0; k < 4; k++) {
        for (int tc = 0; tc <= 16; tc++) for (int t1 = 0; t1 < 4; t1++)
            vt_add(&vt_token[k], t_coeff_token_len[k * 68 + tc * 4 + t1], t_coeff_token_bits[k * 68 + tc * 4 + t1], tc * 4 + t1);
        vt_sort(&vt_token[k]);
    }
    for (int tc = 0; tc <= 4; tc++) for (int t1 = 0; t1 < 4; t1++)
        vt_add(&vt_token_cdc, t_chroma_dc_coeff_token_len[tc * 4 + t1], t_chroma_dc_coeff_token_bits[tc * 4 + t1], tc * 4 + t1);
    vt_sort(&vt_token_cdc);
    for (int tc = 1; tc <= 15; tc++) { for (int z = 0; z <= 16 - tc; z++) vt_add(&vt_tz[tc - 1], t_total_zeros_len[(tc - 1) * 16 + z], t_total_zeros_bits[(tc - 1) * 16 + z], z); vt_sort(&vt_tz[tc - 1]); }
    for (int tc = 1; tc <= 3; tc++) { for (int z = 0; z <= 4 - tc; z++) vt_add(&vt_tz_cdc[tc - 1], t_chroma_dc_total_zeros_len[(tc - 1) * 4 + z], t_chroma_dc_total_zeros_bits[(tc - 1) * 4 + z], z); vt_sort(&vt_tz_cdc[tc - 1]); }
    for (int zl = 1; zl <= 7; zl++) { for (int r = 0; r < 16; r++) vt_add(&vt_run[zl - 1], t_run_len[(zl - 1) * 16 + r], t_run_bits[(zl - 1) * 16 + r], r); vt_sort(&vt_run[zl - 1]); }
    vlc_ready = 1;
}

/* ---------- CABAC: арифметический декодер (9.3.3.2) ---------- */
struct cabac { const hu8 *p, *end; hu32 range, offset; hu8 st[1024]; int bits_left; };
static int cab_bit(struct cabac *c) { if (c->p >= c->end) { c->p++; return 0; } int b = (*c->p >> (c->bits_left - 1)) & 1; if (--c->bits_left == 0) { c->p++; c->bits_left = 8; } return b; }
static void cab_start(struct cabac *c, const hu8 *p, const hu8 *end)
{
    c->p = p; c->end = end; c->bits_left = 8; c->range = 510; c->offset = 0;
    for (int i = 0; i < 9; i++) c->offset = (c->offset << 1) | cab_bit(c);
}
static void cab_init_ctx(struct cabac *c, int tab, int qp)
{
    for (int i = 0; i < 436; i++) {                    /* нужны 0..435 (кадры 4:2:0) */
        int m = cab_init[tab][i][0], n = cab_init[tab][i][1];
        int pre = clip3(1, 126, ((m * clip3(0, 51, qp)) >> 4) + n);
        c->st[i] = pre <= 63 ? (63 - pre) << 1 : ((pre - 64) << 1) | 1;   /* состояние*2 + MPS */
    }
}
static int cab_dec(struct cabac *c, int ctx)
{
    int s = c->st[ctx] >> 1, mps = c->st[ctx] & 1, bin;
    hu32 lps = cab_lps[s][(c->range >> 6) & 3];
    c->range -= lps;
    if (c->offset >= c->range) {
        bin = !mps; c->offset -= c->range; c->range = lps;
        if (s == 0) mps = !mps;
        s = cab_tlps[s];
    } else { bin = mps; if (s < 62) s++; }
    c->st[ctx] = (s << 1) | mps;
    while (c->range < 256) { c->range <<= 1; c->offset = (c->offset << 1) | cab_bit(c); }
    return bin;
}
static int cab_bypass(struct cabac *c)
{
    c->offset = (c->offset << 1) | cab_bit(c);
    if (c->offset >= c->range) { c->offset -= c->range; return 1; }
    return 0;
}
static int cab_term(struct cabac *c)
{
    c->range -= 2;
    if (c->offset >= c->range) return 1;
    while (c->range < 256) { c->range <<= 1; c->offset = (c->offset << 1) | cab_bit(c); }
    return 0;
}

/* ---------- состояние ---------- */
struct wtab { int llog, clog; short w[2][32][3], o[2][32][3]; };

struct slice {
    int type;                        /* 0 P, 1 B, 2 I */
    int first_mb, pps_id, frame_num, idr, nal_ref, idr_id;
    int poc_lsb, delta_poc_bottom, delta_poc[2];
    int num_ref[2], qp, dis_deblock, alpha_off, beta_off, direct_spatial, cabac_idc;
    int mmco5, long_term_ref, adaptive, n_mmco, mmco[66][3];
    struct h264_frame *list[2][33];
    int wmode;                       /* 0 нет, 1 явные веса, 2 неявные (B) */
    struct wtab wt;
};

struct h264 {
    hu8 *mem; int msize, mused;
    hu8 *mem2; int msize2, mused2;      /* второй кусок памяти (видео 720p: на время берём память браузера) */
    int bpm;                            /* блоков движения на МБ в сохранённых кадрах: 4 (углы, direct_8x8) или 16 */
    struct h264_sps sps[32];
    struct h264_pps pps[256];
    struct h264_sps *s; struct h264_pps *p;
    struct h264_frame fr[H264_MAX_FRAMES];
    struct h264_frame *cur;
    struct slice sl;
    int mbw, mbh, nmb, stride, cstride, nfr, oom;   /* oom: памяти не хватило — дальше не пытаться */
    int pic_started, slice_num;
    struct cabac cab; int use_cabac, last_dqp;
    /* о макроблоках */
    hu8 *mb_type, *mb_qp, *mb_qpc0, *mb_qpc1, *mb_t8, *mb_dis, *mb_cbp, *mb_cmode;
    signed char *mb_aoff, *mb_boff;
    hu16 *mb_slice, *nzm;
    hu32 *cbf;                       /* CABAC coded_block_flag: 0-15 яркость 4x4, 16 DC яркости, 17-18 DC цвета, 19-26 AC цвета */
    hu8 (*nz)[24];                   /* CAVLC: число коэффициентов 16 яркости + 4 Cb + 4 Cr */
    hu8 (*im)[16];                   /* режимы предсказания 4x4 / 8x8 (растр 4x4) */
    hs16 (*mv[2])[16][2];
    signed char (*ref[2])[16];
    hs16 (*rid[2])[16];              /* какой кадр (id): для фильтра блочности */
    hu8 (*mvd[2])[16][2];            /* |mvd| (до 127) для контекстов CABAC */
    hu8 (*refc[2])[16];              /* ref_idx > 0 для контекстов CABAC */
    /* POC */
    int prev_poc_msb, prev_poc_lsb, prev_frame_num_off, prev_frame_num, max_long_idx;
    /* показ */
    struct h264_frame *outq[H264_MAX_FRAMES]; int outn;
    int frame_ids;
    const char *err;
    hu8 rbsp[(1 << 18) + 16];        /* NAL без байтов-заглушек 0x03 (до 256 КБ) */
};

static void *alloc(struct h264 *d, int n)
{
    n = (n + 15) & ~15;
    void *p;
    if (d->mused + n <= d->msize) { p = d->mem + d->mused; d->mused += n; }
    else if (d->mem2 && d->mused2 + n <= d->msize2) { p = d->mem2 + d->mused2; d->mused2 += n; }
    else { d->err = "out of memory"; return 0; }
    memset(p, 0, n);
    return p;
}
int h264_peek_size(struct h264 *d, int *w, int *h)   /* размер кадра из SPS (ещё до кадров); 0 — SPS нет */
{
    for (int i = 0; i < 32; i++) if (d->sps[i].ok) { *w = d->sps[i].mbw * 16; *h = d->sps[i].mbh * 16; return 1; }
    return 0;
}
void h264_add_mem(struct h264 *d, void *mem, int size) { d->mem2 = (hu8 *)mem; d->msize2 = size; d->mused2 = 0; }
static int mem_left(struct h264 *d) { return d->msize - d->mused + (d->mem2 ? d->msize2 - d->mused2 : 0); }

/* (4.6) разбор заголовков — коротким кодом: скорость тут не нужна, а место в модуле кончается */
#ifdef __clang__
#define COLD __attribute__((minsize, noinline))
#else
#define COLD
#endif
COLD struct h264 *h264_open(void *mem, int size)
{
    if (size < (int)sizeof(struct h264)) return 0;
    struct h264 *d = (struct h264 *)mem;
    memset(d, 0, sizeof(*d));
    d->mem = (hu8 *)mem; d->msize = size; d->mused = (sizeof(*d) + 15) & ~15;
    vlc_init();
    return d;
}
const char *h264_error(struct h264 *d) { return d->err ? d->err : ""; }

/* ---------- SPS / PPS ---------- */
static const hu8 zz4[16] = { 0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15 };
static const hu8 zz8[64] = { 0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
                             35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63 };
static void scaling_list(struct bits *b, hu8 *l, int n, int *use_default)
{
    int last = 8, next = 8;
    *use_default = 0;
    for (int j = 0; j < n; j++) {
        if (next) { int delta = se(b); next = (last + delta + 256) % 256; if (j == 0 && next == 0) { *use_default = 1; return; } }
        int v = next ? next : last;
        l[n == 16 ? zz4[j] : zz8[j]] = v;
        last = v;
    }
}
static const hu8 def4[2][16] = {
    { 6, 13, 13, 20, 20, 20, 28, 28, 28, 28, 32, 32, 32, 37, 37, 42 },
    { 10, 14, 14, 20, 20, 20, 24, 24, 24, 24, 27, 27, 27, 30, 30, 34 } };
static const hu8 def8[2][64] = {
    { 6, 10, 10, 13, 11, 13, 16, 16, 16, 16, 18, 18, 18, 18, 18, 23, 23, 23, 23, 23, 23, 25, 25, 25, 25, 25, 25, 25, 27, 27, 27, 27,
      27, 27, 27, 27, 29, 29, 29, 29, 29, 29, 29, 31, 31, 31, 31, 31, 31, 33, 33, 33, 33, 33, 36, 36, 36, 36, 38, 38, 38, 40, 40, 42 },
    { 9, 13, 13, 15, 13, 15, 17, 17, 17, 17, 19, 19, 19, 19, 19, 21, 21, 21, 21, 21, 21, 22, 22, 22, 22, 22, 22, 22, 24, 24, 24, 24,
      24, 24, 24, 24, 25, 25, 25, 25, 25, 25, 25, 27, 27, 27, 27, 27, 27, 28, 28, 28, 28, 28, 30, 30, 30, 30, 32, 32, 32, 33, 33, 35 } };
static void dezig(const hu8 *src, hu8 *dst, int n) { for (int i = 0; i < n; i++) dst[n == 16 ? zz4[i] : zz8[i]] = src[i]; }
static void scaling_matrices(struct bits *b, hu8 sl4[6][16], hu8 sl8[6][64], int n8, const hu8 fb4[6][16], const hu8 fb8[6][64])
{
    for (int i = 0; i < 6 + n8; i++) {
        int present = get1(b), dflt = 0;
        if (i < 6) {
            if (present) { scaling_list(b, sl4[i], 16, &dflt); if (dflt) dezig(def4[i >= 3], sl4[i], 16); }
            else if (i == 0 || i == 3) memcpy(sl4[i], fb4[i], 16);
            else memcpy(sl4[i], sl4[i - 1], 16);
        } else {
            int k = i - 6;
            if (present) { scaling_list(b, sl8[k], 64, &dflt); if (dflt) dezig(def8[k & 1], sl8[k], 64); }
            else if (k < 2) memcpy(sl8[k], fb8[k], 64);
            else memcpy(sl8[k], sl8[k - 2], 64);
        }
    }
}
static void skip_hrd(struct bits *b)
{
    int n = uem(b, 31) + 1; getb(b, 4); getb(b, 4);
    for (int i = 0; i < n; i++) { ue(b); ue(b); get1(b); }
    getb(b, 20);
}
static int parse_sps(struct h264 *d, struct bits *b)
{
    struct h264_sps t;
    memset(&t, 0, sizeof(t));
    t.profile = getb(b, 8); getb(b, 8); t.level = getb(b, 8);
    unsigned id = ue(b);
    if (id >= 32) return -1;
    t.chroma_format = 1; t.bit_depth = 8;
    memset(t.sl4, 16, sizeof(t.sl4)); memset(t.sl8, 16, sizeof(t.sl8));
    if (t.profile == 100 || t.profile == 110 || t.profile == 122 || t.profile == 244 || t.profile == 44 || t.profile == 83 ||
        t.profile == 86 || t.profile == 118 || t.profile == 128 || t.profile == 138 || t.profile == 139 || t.profile == 134 || t.profile == 135) {
        t.chroma_format = uem(b, 3);
        if (t.chroma_format == 3) get1(b);
        t.bit_depth = 8 + uem(b, 6); ue(b); get1(b);
        t.scaling_present = get1(b);
        if (t.scaling_present) {
            hu8 d4[6][16], d8[6][64];
            for (int i = 0; i < 6; i++) dezig(def4[i >= 3], d4[i], 16);
            for (int i = 0; i < 6; i++) dezig(def8[i & 1], d8[i], 64);
            scaling_matrices(b, t.sl4, t.sl8, t.chroma_format == 3 ? 6 : 2, (const hu8 (*)[16])d4, (const hu8 (*)[64])d8);
        }
    }
    t.log2_max_frame_num = uem(b, 12) + 4;
    t.poc_type = uem(b, 2);
    if (t.log2_max_frame_num > 16 || t.poc_type > 2) return -1;
    if (t.poc_type == 0) { t.log2_max_poc_lsb = uem(b, 12) + 4; if (t.log2_max_poc_lsb > 16) return -1; }
    else if (t.poc_type == 1) {
        t.delta_pic_order_always_zero = get1(b); t.offset_for_non_ref_pic = se(b); t.offset_for_top_to_bottom = se(b);
        t.num_ref_frames_in_poc_cycle = uem(b, 255);
        if (t.num_ref_frames_in_poc_cycle > 255) return -1;
        for (int i = 0; i < t.num_ref_frames_in_poc_cycle; i++) t.offset_for_ref_frame[i] = se(b);
    }
    t.max_num_ref_frames = uem(b, 16); get1(b);
    if (t.max_num_ref_frames > 16) return -1;
    t.mbw = uem(b, MAXW_MB) + 1; t.mbh = uem(b, MAXH_MB) + 1;
    t.frame_mbs_only = get1(b);
    if (!t.frame_mbs_only) { t.mbaff = get1(b); t.mbh *= 2; }
    t.direct_8x8 = get1(b);
    if (get1(b)) {
        t.crop_l = uem(b, 960) * 2; t.crop_r = uem(b, 960) * 2; t.crop_t = uem(b, 544) * 2; t.crop_b = uem(b, 544) * 2;
        if (t.crop_l + t.crop_r >= t.mbw * 16 || t.crop_t + t.crop_b >= t.mbh * 16) t.crop_l = t.crop_r = t.crop_t = t.crop_b = 0;
    }
    t.reorder = t.profile == 66 ? 0 : (t.max_num_ref_frames > 0 ? t.max_num_ref_frames : 1);
    if (get1(b)) {                                   /* VUI: нужен только num_reorder_frames */
        if (get1(b)) { if (getb(b, 8) == 255) getb(b, 32); }
        if (get1(b)) get1(b);
        if (get1(b)) { getb(b, 4); if (get1(b)) getb(b, 24); }
        if (get1(b)) { ue(b); ue(b); }
        if (get1(b)) { getb(b, 32); getb(b, 32); get1(b); }
        int nal_hrd = get1(b); if (nal_hrd) skip_hrd(b);
        int vcl_hrd = get1(b); if (vcl_hrd) skip_hrd(b);
        if (nal_hrd || vcl_hrd) get1(b);
        get1(b);
        if (get1(b)) { get1(b); ue(b); ue(b); ue(b); ue(b); t.reorder = uem(b, 16); t.max_dec_buf = uem(b, 16); if (t.reorder > 16) t.reorder = 16; }
    }
    if (t.mbw > MAXW_MB || t.mbh > MAXH_MB || t.chroma_format != 1 || t.bit_depth != 8 || !t.frame_mbs_only) { d->err = "unsupported SPS"; return -1; }
    t.ok = 1;
    DBG("sps prof %d %dx%d mbs poc %d refs %d reorder %d d8 %d\n", t.profile, t.mbw, t.mbh, t.poc_type, t.max_num_ref_frames, t.reorder, t.direct_8x8);
    d->sps[id] = t;
    return 0;
}

static int parse_pps(struct h264 *d, struct bits *b)
{
    struct h264_pps t;
    memset(&t, 0, sizeof(t));
    unsigned id = ue(b);
    t.sps_id = uem(b, 31);
    if (id >= 256 || t.sps_id >= 32 || !d->sps[t.sps_id].ok) return -1;
    t.cabac = get1(b); t.bottom_field_pic_order = get1(b);
    t.slice_groups = uem(b, 7) + 1;
    if (t.slice_groups > 1) { d->err = "slice groups (FMO)"; return -1; }
    t.num_ref_idx_l0 = uem(b, 31) + 1; t.num_ref_idx_l1 = uem(b, 31) + 1;
    if (t.num_ref_idx_l0 > 32 || t.num_ref_idx_l1 > 32) return -1;
    t.weighted_pred = get1(b); t.weighted_bipred = getb(b, 2);
    t.init_qp = 26 + se(b); t.init_qs = 26 + se(b);
    t.cqp_off = se(b);
    t.deblock_ctl = get1(b); t.constrained_intra = get1(b); t.redundant_pic_cnt = get1(b);
    t.cqp_off2 = t.cqp_off;
    struct h264_sps *s = &d->sps[t.sps_id];
    memcpy(t.sl4, s->sl4, sizeof(t.sl4)); memcpy(t.sl8, s->sl8, sizeof(t.sl8));
    if (more_rbsp(b)) {
        t.transform_8x8 = get1(b);
        t.scaling_present = get1(b);
        if (t.scaling_present) {
            hu8 fb4[6][16], fb8[6][64];
            if (s->scaling_present) { memcpy(fb4, s->sl4, sizeof(fb4)); memcpy(fb8, s->sl8, sizeof(fb8)); }
            else { for (int i = 0; i < 6; i++) dezig(def4[i >= 3], fb4[i], 16); for (int i = 0; i < 6; i++) dezig(def8[i & 1], fb8[i], 64); }
            scaling_matrices(b, t.sl4, t.sl8, t.transform_8x8 ? 2 : 0, (const hu8 (*)[16])fb4, (const hu8 (*)[64])fb8);
        }
        t.cqp_off2 = se(b);
    }
    t.ok = 1;
    DBG("pps cabac %d refs %d/%d qp %d wp %d/%d t8 %d ci %d\n", t.cabac, t.num_ref_idx_l0, t.num_ref_idx_l1, t.init_qp, t.weighted_pred, t.weighted_bipred, t.transform_8x8, t.constrained_intra);
    d->pps[id] = t;
    return 0;
}

/* ---------- кадры ---------- */
static int setup_size(struct h264 *d)
{
    struct h264_sps *s = d->s;
    if (d->oom) { d->err = "out of memory"; return -1; }
    if (d->mbw == s->mbw && d->mbh == s->mbh && d->mb_type) return 0;
    if (d->mb_type) { d->err = "size change"; return -1; }
    d->mbw = s->mbw; d->mbh = s->mbh; d->nmb = d->mbw * d->mbh;
    d->stride = d->mbw * 16; d->cstride = d->mbw * 8;
    int n = d->nmb;
    d->mb_type = alloc(d, n); d->mb_qp = alloc(d, n); d->mb_qpc0 = alloc(d, n); d->mb_qpc1 = alloc(d, n);
    d->mb_t8 = alloc(d, n); d->mb_dis = alloc(d, n); d->mb_cbp = alloc(d, n); d->mb_cmode = alloc(d, n);
    d->mb_aoff = alloc(d, n); d->mb_boff = alloc(d, n);
    d->mb_slice = alloc(d, n * 2); d->nzm = alloc(d, n * 2); d->cbf = alloc(d, n * 4);
    d->nz = alloc(d, n * 24); d->im = alloc(d, n * 16);
    for (int l = 0; l < 2; l++) {
        d->mv[l] = alloc(d, n * 64); d->ref[l] = alloc(d, n * 16); d->rid[l] = alloc(d, n * 32);
        d->mvd[l] = alloc(d, n * 32); d->refc[l] = alloc(d, n * 16);
    }
    /* сколько кадров держать: размер буфера кадров по уровню (таблица A-1) + текущий + показываемый */
    static const int lv[] = { 10, 396, 11, 900, 12, 2376, 13, 2376, 20, 2376, 21, 4752, 22, 8100, 30, 8100, 31, 18000, 32, 20480,
                              40, 32768, 41, 32768, 42, 34816, 50, 110400, 51, 184320, 52, 184320, 0, 0 };
    int dpb = 16;
    for (int i = 0; lv[i]; i += 2) if (lv[i] == s->level) { dpb = lv[i + 1] / n; break; }
    if (s->max_dec_buf && s->max_dec_buf < dpb) dpb = s->max_dec_buf;
    if (dpb < s->max_num_ref_frames) dpb = s->max_num_ref_frames;
    if (dpb < s->reorder + 1) dpb = s->reorder + 1;
    if (dpb > 16) dpb = 16;
    d->nfr = dpb + 2;
    if (d->nfr > H264_MAX_FRAMES) d->nfr = H264_MAX_FRAMES;
    d->bpm = s->direct_8x8 ? 4 : 16;                  /* соседнему кадру нужны только углы 8x8 */
    int fs = d->stride * d->mbh * 16, fb = fs * 3 / 2 + n * d->bpm * 14 + n + 128;
    int minf = (s->max_num_ref_frames > s->reorder + 1 ? s->max_num_ref_frames : s->reorder + 1) + 2;
    if (d->nfr * fb > mem_left(d) - 4096) {            /* по уровню не помещается — столько, сколько точно нужно */
        int fit = (mem_left(d) - 4096) / fb;
        d->nfr = fit > minf ? fit : minf;
        if (d->nfr > H264_MAX_FRAMES) d->nfr = H264_MAX_FRAMES;
    }
    for (int i = 0; i < d->nfr; i++) {
        struct h264_frame *f = &d->fr[i];
        f->y = alloc(d, fs); f->u = alloc(d, fs / 4); f->v = alloc(d, fs / 4);
        for (int l = 0; l < 2; l++) { f->mv[l] = alloc(d, n * d->bpm * 4); f->refi[l] = alloc(d, n * d->bpm); f->rid[l] = alloc(d, n * d->bpm * 2); }
        f->intra = alloc(d, n);
    }
    if (d->err) { d->oom = 1; d->mb_type = 0; return -1; }   /* не хватило: половина массивов пустая — не пользоваться */
    return 0;
}

static struct h264_frame *new_frame(struct h264 *d)
{
    for (int i = 0; i < d->nfr; i++) {
        struct h264_frame *f = &d->fr[i];
        if (!f->used && !f->ref && !f->wait_out) { f->used = 1; f->id = ++d->frame_ids; return f; }
    }
    d->err = "no free frame";
    return 0;
}
void h264_done(struct h264 *d, struct h264_frame *f) { (void)d; f->used = 0; }

static void output_one(struct h264 *d)
{
    struct h264_frame *best = 0;
    for (int i = 0; i < H264_MAX_FRAMES; i++) {
        struct h264_frame *f = &d->fr[i];
        if (f->wait_out && (!best || f->poc < best->poc)) best = f;
    }
    if (!best) return;
    best->wait_out = 0;
    best->used = 1;                                  /* держит показ, пока не вызовут h264_done */
    if (d->outn < H264_MAX_FRAMES) d->outq[d->outn++] = best;
}
static int waiting(struct h264 *d) { int n = 0; for (int i = 0; i < H264_MAX_FRAMES; i++) n += d->fr[i].wait_out; return n; }
struct h264_frame *h264_out(struct h264 *d)
{
    if (!d->outn) return 0;
    struct h264_frame *f = d->outq[0];
    for (int i = 1; i < d->outn; i++) d->outq[i - 1] = d->outq[i];
    d->outn--;
    return f;
}

/* ---------- текущий макроблок ---------- */
struct mbctx {
    int addr, x, y, type, qp, cbp, t8, cmode, i16mode;
    int bt;                          /* сырой mb_type B (0..22) или P (0..4) */
    int sub[4];                      /* sub_mb_type */
    int refs[2][4];
    int avA, avB, avC, avD;
    hu16 done;                       /* какие блоки 4x4 готовы (растр) */
    hs16 coef[16][16];               /* яркость: блоки 4x4 (растр), коэффициенты в растре блока */
    hs16 coef8[4][64];               /* 8x8 */
    hs16 dc[16];
    hs16 cdc[2][4], cac[2][4][16];
    hu8 im[16];
    hs16 mvd[2][16][2];              /* разница векторов по блокам (знаковая) */
};

static int mb_avail(struct h264 *d, int addr) { return addr >= 0 && addr < d->nmb && d->mb_slice[addr] == d->slice_num + 1; }

/* сосед блока 4x4 (bx, by от -1 до 4): адрес МБ и блок (растр); -1 — нет */
static int nb4(struct h264 *d, struct mbctx *m, int bx, int by, int *blk)
{
    if (by >= 4 || (bx >= 4 && by >= 0)) return -1;
    if (bx >= 0 && bx < 4 && by >= 0) { *blk = by * 4 + bx; return (m->done >> *blk) & 1 ? m->addr : -1; }
    int a;
    if (by < 0) {
        if (bx < 0) { if (!m->avD) return -1; a = m->addr - d->mbw - 1; *blk = 15; }
        else if (bx < 4) { if (!m->avB) return -1; a = m->addr - d->mbw; *blk = 12 + bx; }
        else { if (!m->avC) return -1; a = m->addr - d->mbw + 1; *blk = 12; }
    } else { if (!m->avA) return -1; a = m->addr - 1; *blk = by * 4 + 3; }
    return a;
}
/* сосед для контекстов (не зависит от "done": текущий МБ всегда доступен) */
static int nbc(struct h264 *d, struct mbctx *m, int bx, int by, int *blk)
{
    if (bx >= 0 && by >= 0) { *blk = by * 4 + bx; return m->addr; }
    if (by < 0) { if (!m->avB) return -1; *blk = 12 + bx; return m->addr - d->mbw; }
    if (!m->avA) return -1;
    *blk = by * 4 + 3; return m->addr - 1;
}
static int pix_ok(struct h264 *d, struct mbctx *m, int bx, int by)
{
    int blk, a = nb4(d, m, bx, by, &blk);
    if (a < 0) return 0;
    if (a != m->addr && d->p->constrained_intra && !IS_INTRA(d->mb_type[a])) return 0;
    return 1;
}

/* ---------- внутреннее предсказание ---------- */
static void pred4x4(hu8 *dst, int st, int mode, const int *top /* -1..7 */, const int *left /* 0..3 */)
{
    int v[16];
#define L(k) ((k) < 0 ? top[-1] : left[(k)])
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
        int r = 0;
        switch (mode) {
        case 0: r = top[x]; break;
        case 1: r = left[y]; break;
        case 3: r = (x == 3 && y == 3) ? (top[6] + 3 * top[7] + 2) >> 2 : (top[x + y] + 2 * top[x + y + 1] + top[x + y + 2] + 2) >> 2; break;
        case 4:
            if (x > y) r = (top[x - y - 2] + 2 * top[x - y - 1] + top[x - y] + 2) >> 2;
            else if (x < y) r = (L(y - x - 2) + 2 * L(y - x - 1) + left[y - x] + 2) >> 2;
            else r = (top[0] + 2 * top[-1] + left[0] + 2) >> 2;
            break;
        case 5: {
            int z = 2 * x - y;
            if (z >= 0 && !(z & 1)) r = (top[x - (y >> 1) - 1] + top[x - (y >> 1)] + 1) >> 1;
            else if (z >= 0) r = (top[x - (y >> 1) - 2] + 2 * top[x - (y >> 1) - 1] + top[x - (y >> 1)] + 2) >> 2;
            else if (z == -1) r = (left[0] + 2 * top[-1] + top[0] + 2) >> 2;
            else r = (left[y - 1] + 2 * left[y - 2] + L(y - 3) + 2) >> 2;
            break; }
        case 6: {
            int z = 2 * y - x;
            if (z >= 0 && !(z & 1)) r = (L(y - (x >> 1) - 1) + L(y - (x >> 1)) + 1) >> 1;
            else if (z >= 0) r = (L(y - (x >> 1) - 2) + 2 * L(y - (x >> 1) - 1) + L(y - (x >> 1)) + 2) >> 2;
            else if (z == -1) r = (left[0] + 2 * top[-1] + top[0] + 2) >> 2;
            else r = (top[x - 1] + 2 * top[x - 2] + top[x - 3] + 2) >> 2;
            break; }
        case 7:
            r = (y & 1) ? (top[x + (y >> 1)] + 2 * top[x + (y >> 1) + 1] + top[x + (y >> 1) + 2] + 2) >> 2
                        : (top[x + (y >> 1)] + top[x + (y >> 1) + 1] + 1) >> 1;
            break;
        case 8: {
            int z = x + 2 * y;
            if (z > 5) r = left[3];
            else if (z == 5) r = (left[2] + 3 * left[3] + 2) >> 2;
            else if (!(z & 1)) r = (left[y + (x >> 1)] + left[y + (x >> 1) + 1] + 1) >> 1;
            else r = (left[y + (x >> 1)] + 2 * left[y + (x >> 1) + 1] + left[y + (x >> 1) + 2] + 2) >> 2;
            break; }
        }
        v[y * 4 + x] = r;
    }
#undef L
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) dst[y * st + x] = v[y * 4 + x];
}

/* 8x8: соседи (уже отфильтрованные) top[-1..15], left[0..7] */
static void pred8x8l(hu8 *dst, int st, int mode, const int *top, const int *left, int hasT, int hasL)
{
#define L(k) ((k) < 0 ? top[-1] : left[(k)])
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
        int r = 0;
        switch (mode) {
        case 0: r = top[x]; break;
        case 1: r = left[y]; break;
        case 2: {
            int s = 0;
            if (hasT) for (int i = 0; i < 8; i++) s += top[i];
            if (hasL) for (int i = 0; i < 8; i++) s += left[i];
            r = hasT && hasL ? (s + 8) >> 4 : (hasT || hasL) ? (s + 4) >> 3 : 128;
            break; }
        case 3: r = (x == 7 && y == 7) ? (top[14] + 3 * top[15] + 2) >> 2 : (top[x + y] + 2 * top[x + y + 1] + top[x + y + 2] + 2) >> 2; break;
        case 4:
            if (x > y) r = (top[x - y - 2] + 2 * top[x - y - 1] + top[x - y] + 2) >> 2;
            else if (x < y) r = (L(y - x - 2) + 2 * L(y - x - 1) + left[y - x] + 2) >> 2;
            else r = (top[0] + 2 * top[-1] + left[0] + 2) >> 2;
            break;
        case 5: {
            int z = 2 * x - y;
            if (z >= 0 && !(z & 1)) r = (top[x - (y >> 1) - 1] + top[x - (y >> 1)] + 1) >> 1;
            else if (z >= 0) r = (top[x - (y >> 1) - 2] + 2 * top[x - (y >> 1) - 1] + top[x - (y >> 1)] + 2) >> 2;
            else if (z == -1) r = (left[0] + 2 * top[-1] + top[0] + 2) >> 2;
            else r = (L(y - 2 * x - 1) + 2 * L(y - 2 * x - 2) + L(y - 2 * x - 3) + 2) >> 2;
            break; }
        case 6: {
            int z = 2 * y - x;
            if (z >= 0 && !(z & 1)) r = (L(y - (x >> 1) - 1) + L(y - (x >> 1)) + 1) >> 1;
            else if (z >= 0) r = (L(y - (x >> 1) - 2) + 2 * L(y - (x >> 1) - 1) + L(y - (x >> 1)) + 2) >> 2;
            else if (z == -1) r = (left[0] + 2 * top[-1] + top[0] + 2) >> 2;
            else r = (top[x - 2 * y - 1] + 2 * top[x - 2 * y - 2] + top[x - 2 * y - 3] + 2) >> 2;
            break; }
        case 7:
            r = (y & 1) ? (top[x + (y >> 1)] + 2 * top[x + (y >> 1) + 1] + top[x + (y >> 1) + 2] + 2) >> 2
                        : (top[x + (y >> 1)] + top[x + (y >> 1) + 1] + 1) >> 1;
            break;
        case 8: {
            int z = x + 2 * y;
            if (z > 13) r = left[7];
            else if (z == 13) r = (left[6] + 3 * left[7] + 2) >> 2;
            else if (!(z & 1)) r = (left[y + (x >> 1)] + left[y + (x >> 1) + 1] + 1) >> 1;
            else r = (left[y + (x >> 1)] + 2 * left[y + (x >> 1) + 1] + left[y + (x >> 1) + 2] + 2) >> 2;
            break; }
        }
        dst[y * st + x] = r;
    }
#undef L
}

static void intra16(struct h264 *d, struct mbctx *m, int mode)
{
    int W = d->stride;
    hu8 *dst = d->cur->y + m->y * 16 * W + m->x * 16;
    int hasT = pix_ok(d, m, 0, -1), hasL = pix_ok(d, m, -1, 0);
    if (mode == 0) { for (int y = 0; y < 16; y++) memcpy(dst + y * W, dst - W, 16); }
    else if (mode == 1) { for (int y = 0; y < 16; y++) memset(dst + y * W, dst[y * W - 1], 16); }
    else if (mode == 2) {
        int s = 0, v;
        if (hasT) for (int i = 0; i < 16; i++) s += dst[-W + i];
        if (hasL) for (int i = 0; i < 16; i++) s += dst[i * W - 1];
        v = hasT && hasL ? (s + 16) >> 5 : (hasT || hasL) ? (s + 8) >> 4 : 128;
        for (int y = 0; y < 16; y++) memset(dst + y * W, v, 16);
    } else {
        int H = 0, V = 0;
        for (int i = 0; i < 8; i++) {
            H += (i + 1) * (dst[-W + 8 + i] - dst[-W + 6 - i]);
            V += (i + 1) * (dst[(8 + i) * W - 1] - dst[(6 - i) * W - 1]);
        }
        int a = 16 * (dst[15 * W - 1] + dst[-W + 15]), b = (5 * H + 32) >> 6, c = (5 * V + 32) >> 6;
        for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) dst[y * W + x] = clip255((a + b * (x - 7) + c * (y - 7) + 16) >> 5);
    }
}

static void intra_chroma(struct h264 *d, struct mbctx *m, hu8 *dst, int mode)
{
    int W = d->cstride;
    int hasT = pix_ok(d, m, 0, -1), hasL = pix_ok(d, m, -1, 0);
    if (mode == 0) {
        for (int by = 0; by < 2; by++) for (int bx = 0; bx < 2; bx++) {
            int st = 0, sl = 0, v;
            for (int i = 0; i < 4; i++) { if (hasT) st += dst[-W + bx * 4 + i]; if (hasL) sl += dst[(by * 4 + i) * W - 1]; }
            if ((bx == 0 && by == 0) || (bx && by)) v = hasT && hasL ? (st + sl + 4) >> 3 : hasL ? (sl + 2) >> 2 : hasT ? (st + 2) >> 2 : 128;
            else if (bx) v = hasT ? (st + 2) >> 2 : hasL ? (sl + 2) >> 2 : 128;
            else v = hasL ? (sl + 2) >> 2 : hasT ? (st + 2) >> 2 : 128;
            for (int y = 0; y < 4; y++) memset(dst + (by * 4 + y) * W + bx * 4, v, 4);
        }
    } else if (mode == 1) { for (int y = 0; y < 8; y++) memset(dst + y * W, dst[y * W - 1], 8); }
    else if (mode == 2) { for (int y = 0; y < 8; y++) memcpy(dst + y * W, dst - W, 8); }
    else {
        int H = 0, V = 0;
        for (int i = 0; i < 4; i++) { H += (i + 1) * (dst[-W + 4 + i] - dst[-W + 2 - i]); V += (i + 1) * (dst[(4 + i) * W - 1] - dst[(2 - i) * W - 1]); }
        int a = 16 * (dst[7 * W - 1] + dst[-W + 7]), b = (34 * H + 32) >> 6, c = (34 * V + 32) >> 6;
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) dst[y * W + x] = clip255((a + b * (x - 3) + c * (y - 3) + 16) >> 5);
    }
}

/* ---------- преобразования ---------- */
static const hu8 ls4[6][3] = { { 10, 13, 16 }, { 11, 14, 18 }, { 13, 16, 20 }, { 14, 18, 23 }, { 16, 20, 25 }, { 18, 23, 29 } };
static const hu8 ls8[6][6] = { { 20, 18, 32, 19, 25, 24 }, { 22, 19, 35, 21, 28, 26 }, { 26, 23, 42, 24, 33, 31 },
                               { 28, 25, 45, 26, 35, 33 }, { 32, 28, 51, 30, 40, 38 }, { 36, 32, 58, 34, 46, 43 } };
static int lscale(int m, int pos) { int x = pos & 3, y = pos >> 2; return (x & 1) || (y & 1) ? ((x & 1) && (y & 1) ? ls4[m][2] : ls4[m][1]) : ls4[m][0]; }
static int lscale8(int m, int pos)
{
    int i = pos & 7, j = pos >> 3, k;
    if (!(i & 3) && !(j & 3)) k = 0;
    else if ((i & 1) && (j & 1)) k = 1;
    else if ((i & 3) == 2 && (j & 3) == 2) k = 2;
    else if ((!(i & 3) && (j & 1)) || ((i & 1) && !(j & 3))) k = 3;
    else if ((!(i & 3) && (j & 3) == 2) || ((i & 3) == 2 && !(j & 3))) k = 4;
    else k = 5;
    return ls8[m][k];
}

static void idct4_add(hu8 *dst, int st, hs16 *c)
{
    int t[16];
    for (int i = 0; i < 4; i++) {
        int a = c[i * 4], b = c[i * 4 + 1], cc = c[i * 4 + 2], dd = c[i * 4 + 3];
        int e = a + cc, f = a - cc, g = (b >> 1) - dd, h = b + (dd >> 1);
        t[i * 4] = e + h; t[i * 4 + 1] = f + g; t[i * 4 + 2] = f - g; t[i * 4 + 3] = e - h;
    }
    for (int i = 0; i < 4; i++) {
        int a = t[i], b = t[4 + i], cc = t[8 + i], dd = t[12 + i];
        int e = a + cc, f = a - cc, g = (b >> 1) - dd, h = b + (dd >> 1);
        dst[i] = clip255(dst[i] + ((e + h + 32) >> 6));
        dst[st + i] = clip255(dst[st + i] + ((f + g + 32) >> 6));
        dst[2 * st + i] = clip255(dst[2 * st + i] + ((f - g + 32) >> 6));
        dst[3 * st + i] = clip255(dst[3 * st + i] + ((e - h + 32) >> 6));
    }
}
static void idct8_1d(int *d, int s)
{
    int d0 = d[0], d1 = d[s], d2 = d[2 * s], d3 = d[3 * s], d4 = d[4 * s], d5 = d[5 * s], d6 = d[6 * s], d7 = d[7 * s];
    int a0 = d0 + d4, a4 = d0 - d4, a2 = (d2 >> 1) - d6, a6 = d2 + (d6 >> 1);
    int b0 = a0 + a6, b2 = a4 + a2, b4 = a4 - a2, b6 = a0 - a6;
    int a1 = -d3 + d5 - d7 - (d7 >> 1), a3 = d1 + d7 - d3 - (d3 >> 1), a5 = -d1 + d7 + d5 + (d5 >> 1), a7 = d3 + d5 + d1 + (d1 >> 1);
    int b1 = a1 + (a7 >> 2), b7 = a7 - (a1 >> 2), b3 = a3 + (a5 >> 2), b5 = (a3 >> 2) - a5;
    d[0] = b0 + b7; d[s] = b2 + b5; d[2 * s] = b4 + b3; d[3 * s] = b6 + b1;
    d[4 * s] = b6 - b1; d[5 * s] = b4 - b3; d[6 * s] = b2 - b5; d[7 * s] = b0 - b7;
}
static void idct8_add(hu8 *dst, int st, hs16 *c)
{
    int t[64];
    for (int i = 0; i < 64; i++) t[i] = c[i];
    for (int i = 0; i < 8; i++) idct8_1d(t + i * 8, 1);
    for (int i = 0; i < 8; i++) idct8_1d(t + i, 8);
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) dst[y * st + x] = clip255(dst[y * st + x] + ((t[y * 8 + x] + 32) >> 6));
}
static void dequant4(hs16 *c, int qp, const hu8 *w, int skip_dc)
{
    int m = qp % 6, s = qp / 6;
    for (int i = skip_dc; i < 16; i++) {
        if (!c[i]) continue;
        int ls = w[i] * lscale(m, i);
        c[i] = qp >= 24 ? (c[i] * ls) << (s - 4) : (c[i] * ls + (1 << (3 - s))) >> (4 - s);
    }
}
static void dequant8(hs16 *c, int qp, const hu8 *w)
{
    int m = qp % 6, s = qp / 6;
    for (int i = 0; i < 64; i++) {
        if (!c[i]) continue;
        int ls = w[i] * lscale8(m, i);
        c[i] = qp >= 36 ? (c[i] * ls) << (s - 6) : (c[i] * ls + (1 << (5 - s))) >> (6 - s);
    }
}

/* ---------- CAVLC: блок коэффициентов ---------- */
static int residual_block(struct bits *b, hs16 *out, int start, int end, int maxn, int nC)
{
    int tok;
    if (nC == -1) tok = vt_read(b, &vt_token_cdc);
    else tok = vt_read(b, &vt_token[nC < 2 ? 0 : nC < 4 ? 1 : nC < 8 ? 2 : 3]);
    if (tok < 0) return -1;
    int tc = tok >> 2, t1 = tok & 3;
    if (!tc) return 0;
    if (tc > end - start + 1) return -1;             /* (4.6) чисел больше, чем мест */
    int level[16], run[16];
    int suf = (tc > 10 && t1 < 3) ? 1 : 0;
    for (int i = 0; i < tc; i++) {
        if (i < t1) { level[i] = get1(b) ? -1 : 1; continue; }
        int prefix = 0;
        while (!get1(b)) { if (++prefix > 32) return -1; }
        int code = (prefix < 15 ? prefix : 15) << suf;
        int ssize = suf;
        if (prefix == 14 && suf == 0) ssize = 4;
        if (prefix >= 15) ssize = prefix - 3;
        if (ssize) code += getb(b, ssize);
        if (prefix >= 15 && suf == 0) code += 15;
        if (prefix >= 16) code += (1 << (prefix - 3)) - 4096;
        if (i == t1 && t1 < 3) code += 2;
        level[i] = (code & 1) ? (-code - 1) >> 1 : (code + 2) >> 1;
        if (suf == 0) suf = 1;
        if (absi(level[i]) > (3 << (suf - 1)) && suf < 6) suf++;
    }
    int zeros = 0;
    if (tc < end - start + 1) {
        zeros = maxn == 4 ? vt_read(b, &vt_tz_cdc[tc - 1]) : vt_read(b, &vt_tz[tc - 1]);
        if (zeros < 0) return -1;
    }
    for (int i = 0; i < tc - 1; i++) {
        if (zeros > 0) { run[i] = vt_read(b, &vt_run[(zeros > 7 ? 7 : zeros) - 1]); if (run[i] < 0 || run[i] > zeros) return -1; zeros -= run[i]; }
        else run[i] = 0;
    }
    run[tc - 1] = zeros;
    int k = -1;
    for (int i = tc - 1; i >= 0; i--) {
        k += run[i] + 1;
        if (start + k > end) return -1;
        out[start + k] = level[i];
    }
    return tc;
}
static int nc_luma(struct h264 *d, struct mbctx *m, int bx, int by)
{
    int ba, bb, a = nb4(d, m, bx - 1, by, &ba), b2 = nb4(d, m, bx, by - 1, &bb);
    int na = a < 0 ? 0 : d->nz[a][ba], nb = b2 < 0 ? 0 : d->nz[b2][bb];
    if (a >= 0 && b2 >= 0) return (na + nb + 1) >> 1;
    return a >= 0 ? na : b2 >= 0 ? nb : 0;
}
static int nc_chroma(struct h264 *d, struct mbctx *m, int c, int bx, int by)
{
    int na = 0, nb = 0, ha = 0, hb = 0;
    if (bx > 0) { na = d->nz[m->addr][16 + c * 4 + by * 2 + bx - 1]; ha = 1; }
    else if (m->avA) { na = d->nz[m->addr - 1][16 + c * 4 + by * 2 + 1]; ha = 1; }
    if (by > 0) { nb = d->nz[m->addr][16 + c * 4 + bx]; hb = 1; }
    else if (m->avB) { nb = d->nz[m->addr - d->mbw][16 + c * 4 + 2 + bx]; hb = 1; }
    if (ha && hb) return (na + nb + 1) >> 1;
    return ha ? na : hb ? nb : 0;
}

/* ---------- CABAC: элементы синтаксиса ---------- */
static int availA(struct mbctx *m, struct h264 *d) { return m->avA ? m->addr - 1 : -1; }
static int availB(struct mbctx *m, struct h264 *d) { return m->avB ? m->addr - d->mbw : -1; }

static int cab_skip(struct h264 *d, struct mbctx *m)
{
    int a = availA(m, d), b = availB(m, d);
    int inc = (a >= 0 && !IS_SKIP(d->mb_type[a])) + (b >= 0 && !IS_SKIP(d->mb_type[b]));
    return cab_dec(&d->cab, (d->sl.type == 1 ? 24 : 11) + inc);
}
static int cab_intra_type(struct h264 *d, struct mbctx *m, int off, int in_i)
{
    struct cabac *c = &d->cab;
    int b0;
    if (in_i) {
        int a = availA(m, d), b = availB(m, d);
        int inc = (a >= 0 && d->mb_type[a] != MB_I4 && d->mb_type[a] != MB_I8) + (b >= 0 && d->mb_type[b] != MB_I4 && d->mb_type[b] != MB_I8);
        b0 = cab_dec(c, off + inc);
    } else b0 = cab_dec(c, off);
    if (!b0) return 0;
    if (cab_term(c)) return 25;
    /* контексты остальных бинов (таблица 9-39): в I-срезе 3,4,5,6,7; суффикс в P/B — 1,2,2,3,3 */
    int t = 1 + 12 * cab_dec(c, off + (in_i ? 3 : 1));
    if (cab_dec(c, off + (in_i ? 4 : 2))) t += 4 + 4 * cab_dec(c, off + (in_i ? 5 : 2));
    t += 2 * cab_dec(c, off + (in_i ? 6 : 3));
    t += cab_dec(c, off + (in_i ? 7 : 3));
    return t;
}
static int cab_cmode(struct h264 *d, struct mbctx *m)
{
    int a = availA(m, d), b = availB(m, d);
    int inc = (a >= 0 && IS_INTRA(d->mb_type[a]) && d->mb_type[a] != MB_PCM && d->mb_cmode[a]) +
              (b >= 0 && IS_INTRA(d->mb_type[b]) && d->mb_type[b] != MB_PCM && d->mb_cmode[b]);
    if (!cab_dec(&d->cab, 64 + inc)) return 0;
    if (!cab_dec(&d->cab, 67)) return 1;
    return cab_dec(&d->cab, 67) ? 3 : 2;
}
static int cab_cbp(struct h264 *d, struct mbctx *m)
{
    int cbp = 0;
    for (int b8 = 0; b8 < 4; b8++) {
        int ca, cb, bx = b8 & 1, by = b8 >> 1;
        /* слева */
        if (bx) ca = !((cbp >> (b8 - 1)) & 1);
        else { int a = availA(m, d); ca = a < 0 || d->mb_type[a] == MB_PCM ? 0 : IS_SKIP(d->mb_type[a]) ? 1 : !((d->mb_cbp[a] >> (b8 + 1)) & 1); }
        if (by) cb = !((cbp >> (b8 - 2)) & 1);
        else { int b = availB(m, d); cb = b < 0 || d->mb_type[b] == MB_PCM ? 0 : IS_SKIP(d->mb_type[b]) ? 1 : !((d->mb_cbp[b] >> (b8 + 2)) & 1); }
        if (cab_dec(&d->cab, 73 + ca + 2 * cb)) cbp |= 1 << b8;
    }
    int a = availA(m, d), b = availB(m, d);
    int ca = a >= 0 && (d->mb_type[a] == MB_PCM || (!IS_SKIP(d->mb_type[a]) && (d->mb_cbp[a] >> 4)));
    int cb = b >= 0 && (d->mb_type[b] == MB_PCM || (!IS_SKIP(d->mb_type[b]) && (d->mb_cbp[b] >> 4)));
    if (cab_dec(&d->cab, 77 + ca + 2 * cb)) {
        ca = a >= 0 && (d->mb_type[a] == MB_PCM || (!IS_SKIP(d->mb_type[a]) && (d->mb_cbp[a] >> 4) == 2));
        cb = b >= 0 && (d->mb_type[b] == MB_PCM || (!IS_SKIP(d->mb_type[b]) && (d->mb_cbp[b] >> 4) == 2));
        cbp |= cab_dec(&d->cab, 77 + 4 + ca + 2 * cb) ? 0x20 : 0x10;
    }
    return cbp;
}
static int cab_dqp(struct h264 *d)
{
    struct cabac *c = &d->cab;
    int k = 0;
    if (cab_dec(c, 60 + (d->last_dqp != 0))) {
        k = 1;
        if (cab_dec(c, 62)) { k = 2; while (cab_dec(c, 63)) { if (++k > 104) break; } }
    }
    return (k & 1) ? (k + 1) / 2 : -(k / 2);
}
static int cab_ref(struct h264 *d, struct mbctx *m, int l, int bx, int by)
{
    int ba, bb, a = nbc(d, m, bx - 1, by, &ba), b = nbc(d, m, bx, by - 1, &bb);
    int inc = (a >= 0 && d->refc[l][a][ba]) + 2 * (b >= 0 && d->refc[l][b][bb]);
    int r = 0;
    if (cab_dec(&d->cab, 54 + inc)) {
        r = 1;
        if (cab_dec(&d->cab, 58)) { r = 2; while (cab_dec(&d->cab, 59)) { if (++r > 32) break; } }
    }
    return r;
}
static int cab_mvd(struct h264 *d, struct mbctx *m, int l, int comp, int bx, int by)
{
    struct cabac *c = &d->cab;
    int ba, bb, a = nbc(d, m, bx - 1, by, &ba), b = nbc(d, m, bx, by - 1, &bb);
    int sum = (a >= 0 ? d->mvd[l][a][ba][comp] : 0) + (b >= 0 ? d->mvd[l][b][bb][comp] : 0);
    int base = comp ? 47 : 40, inc = sum < 3 ? 0 : sum <= 32 ? 1 : 2;
    if (!cab_dec(c, base + inc)) return 0;
    int v = 1, ctx = 3;
    while (v < 9 && cab_dec(c, base + ctx)) { v++; if (ctx < 6) ctx++; }
    if (v >= 9) {                                        /* суффикс: Exp-Golomb порядка 3 */
        int k = 3;
        while (cab_bypass(c)) { v += 1 << k; if (++k > 24) break; }
        while (k--) v += cab_bypass(c) << k;
    }
    return cab_bypass(c) ? -v : v;
}
static int cab_t8(struct h264 *d, struct mbctx *m)
{
    int a = availA(m, d), b = availB(m, d);
    return cab_dec(&d->cab, 399 + (a >= 0 && d->mb_t8[a]) + (b >= 0 && d->mb_t8[b]));
}
static int cab_p_sub(struct h264 *d)
{
    struct cabac *c = &d->cab;
    if (cab_dec(c, 21)) return 0;
    if (!cab_dec(c, 22)) return 1;
    return cab_dec(c, 23) ? 2 : 3;
}
static int cab_b_sub(struct h264 *d)
{
    struct cabac *c = &d->cab;
    if (!cab_dec(c, 36)) return 0;
    if (!cab_dec(c, 37)) return 1 + cab_dec(c, 39);
    int t = 3;
    if (cab_dec(c, 38)) {
        if (cab_dec(c, 39)) return 11 + cab_dec(c, 39);
        t += 4;
    }
    t += 2 * cab_dec(c, 39);
    t += cab_dec(c, 39);
    return t;
}
/* coded_block_flag соседнего блока яркости 4x4 (9.3.3.1.1.9) */
static int cbf_luma_nb(struct h264 *d, struct mbctx *m, int a, int blk, int intra)
{
    if (a < 0) return intra;
    int t = a == m->addr ? m->type : d->mb_type[a];
    if (t == MB_PCM) return 1;
    if (IS_SKIP(t)) return 0;
    int cbp = a == m->addr ? m->cbp : d->mb_cbp[a];
    if (!((cbp >> ((blk >> 3) * 2 + ((blk & 3) >> 1))) & 1)) return 0;
    if (a == m->addr ? m->t8 : d->mb_t8[a]) return 1;          /* блок 8x8: флаг не передаётся и равен 1 */
    return (d->cbf[a] >> blk) & 1;
}
static int cab_residual(struct h264 *d, struct mbctx *m, hs16 *out, int cat, int maxn, int blk_x, int blk_y, int c, const hu8 *scan, int has_cbf)
{
    struct cabac *cb = &d->cab;
    int intra = IS_INTRA(m->type);
    if (has_cbf) {
        int ca, cbb;
        if (cat == 0 || cat == 3) {
            int a = availA(m, d), b = availB(m, d);
            if (cat == 0) {
                ca = a < 0 ? intra : d->mb_type[a] == MB_PCM ? 1 : d->mb_type[a] == MB_I16 ? (d->cbf[a] >> 16) & 1 : 0;
                cbb = b < 0 ? intra : d->mb_type[b] == MB_PCM ? 1 : d->mb_type[b] == MB_I16 ? (d->cbf[b] >> 16) & 1 : 0;
            } else {
                ca = a < 0 ? intra : d->mb_type[a] == MB_PCM ? 1 : (!IS_SKIP(d->mb_type[a]) && (d->mb_cbp[a] >> 4)) ? (d->cbf[a] >> (17 + c)) & 1 : 0;
                cbb = b < 0 ? intra : d->mb_type[b] == MB_PCM ? 1 : (!IS_SKIP(d->mb_type[b]) && (d->mb_cbp[b] >> 4)) ? (d->cbf[b] >> (17 + c)) & 1 : 0;
            }
        } else if (cat <= 2) {
            int ba, bb, a = nbc(d, m, blk_x - 1, blk_y, &ba), b = nbc(d, m, blk_x, blk_y - 1, &bb);
            ca = cbf_luma_nb(d, m, a, ba, intra);
            cbb = cbf_luma_nb(d, m, b, bb, intra);
        } else {                                         /* AC цвета: блоки 2x2 */
            int bx = blk_x, by = blk_y, a, b, ba, bb2;
            if (bx) { a = m->addr; ba = by * 2 + bx - 1; } else { a = availA(m, d); ba = by * 2 + 1; }
            if (by) { b = m->addr; bb2 = bx; } else { b = availB(m, d); bb2 = 2 + bx; }
            ca = a < 0 ? intra : (a != m->addr && d->mb_type[a] == MB_PCM) ? 1 : (a != m->addr && (IS_SKIP(d->mb_type[a]) || (d->mb_cbp[a] >> 4) != 2)) ? 0 : (d->cbf[a] >> (19 + c * 4 + ba)) & 1;
            cbb = b < 0 ? intra : (b != m->addr && d->mb_type[b] == MB_PCM) ? 1 : (b != m->addr && (IS_SKIP(d->mb_type[b]) || (d->mb_cbp[b] >> 4) != 2)) ? 0 : (d->cbf[b] >> (19 + c * 4 + bb2)) & 1;
        }
        static const int cbf_off[5] = { 0, 4, 8, 12, 16 };
        if (!cab_dec(cb, 85 + cbf_off[cat] + ca + 2 * cbb)) return 0;
    }
    /* значимые коэффициенты */
    static const int sig_off[6] = { 0, 15, 29, 44, 47, 0 }, abs_off[6] = { 0, 10, 20, 30, 39, 0 };
    int sig_base = cat == 5 ? 402 : 105 + sig_off[cat], last_base = cat == 5 ? 417 : 166 + sig_off[cat];
    int abs_base = cat == 5 ? 426 : 227 + abs_off[cat];
    int pos[64], n = 0, i;
    for (i = 0; i < maxn - 1; i++) {
        int inc = cat == 5 ? cab_sig8[i] : cat == 3 ? (i < 2 ? i : 2) : i;
        if (cab_dec(cb, sig_base + inc)) {
            pos[n++] = i;
            int linc = cat == 5 ? cab_last8[i] : cat == 3 ? (i < 2 ? i : 2) : i;
            if (cab_dec(cb, last_base + linc)) break;
        }
    }
    if (i == maxn - 1) pos[n++] = maxn - 1;
    int eq1 = 0, gt1 = 0;
    for (int k = n - 1; k >= 0; k--) {
        int inc0 = gt1 ? 0 : (eq1 + 1 < 4 ? eq1 + 1 : 4);
        int v;
        if (!cab_dec(cb, abs_base + inc0)) v = 1;
        else {
            int incn = 5 + (gt1 < (4 - (cat == 3)) ? gt1 : (4 - (cat == 3)));
            v = 2;
            while (v < 15 && cab_dec(cb, abs_base + incn)) v++;
            if (v >= 15) {                               /* суффикс: Exp-Golomb порядка 0 */
                int k2 = 0;
                while (cab_bypass(cb)) { v += 1 << k2; if (++k2 > 24) break; }
                while (k2--) v += cab_bypass(cb) << k2;
            }
        }
        if (v == 1) eq1++; else gt1++;
        out[scan ? scan[pos[k]] : pos[k]] = cab_bypass(cb) ? -v : v;
    }
    return n;
}

/* ---------- движение ---------- */
static void get_mvp(struct h264 *d, struct mbctx *m, int l, int bx, int by, int w4, int ref, int shape, int *px, int *py)
{
    int ba, bb, bc;
    int a = nb4(d, m, bx - 1, by, &ba), b = nb4(d, m, bx, by - 1, &bb), c = nb4(d, m, bx + w4, by - 1, &bc);
    if (c < 0) c = nb4(d, m, bx - 1, by - 1, &bc);
    int ra = -1, rb = -1, rc = -1, ax = 0, ay = 0, bxv = 0, byv = 0, cx = 0, cy = 0;
    if (a >= 0) { ra = d->ref[l][a][ba]; if (ra >= 0) { ax = d->mv[l][a][ba][0]; ay = d->mv[l][a][ba][1]; } }
    if (b >= 0) { rb = d->ref[l][b][bb]; if (rb >= 0) { bxv = d->mv[l][b][bb][0]; byv = d->mv[l][b][bb][1]; } }
    if (c >= 0) { rc = d->ref[l][c][bc]; if (rc >= 0) { cx = d->mv[l][c][bc][0]; cy = d->mv[l][c][bc][1]; } }
    if (shape == 1 && rb == ref) { *px = bxv; *py = byv; return; }
    if (shape == 2 && ra == ref) { *px = ax; *py = ay; return; }
    if (shape == 3 && ra == ref) { *px = ax; *py = ay; return; }
    if (shape == 4 && rc == ref) { *px = cx; *py = cy; return; }
    if (b < 0 && c < 0 && a >= 0) { *px = ax; *py = ay; return; }
    int n = (ra == ref) + (rb == ref) + (rc == ref);
    if (n == 1) {
        if (ra == ref) { *px = ax; *py = ay; } else if (rb == ref) { *px = bxv; *py = byv; } else { *px = cx; *py = cy; }
        return;
    }
#define MED(p, q, r) ((p) > (q) ? ((q) > (r) ? (q) : (p) > (r) ? (r) : (p)) : ((p) > (r) ? (p) : (q) > (r) ? (r) : (q)))
    *px = MED(ax, bxv, cx); *py = MED(ay, byv, cy);
#undef MED
}
static void set_mv(struct h264 *d, struct mbctx *m, int l, int bx, int by, int w4, int h4, int ref, int mx, int my)
{
    struct h264_frame *rf = ref >= 0 ? d->sl.list[l][ref] : 0;
    for (int y = by; y < by + h4; y++) for (int x = bx; x < bx + w4; x++) {
        int k = y * 4 + x;
        d->mv[l][m->addr][k][0] = mx; d->mv[l][m->addr][k][1] = my;
        d->ref[l][m->addr][k] = ref; d->rid[l][m->addr][k] = rf ? rf->id : -1;
    }
}
static void mark_done(struct mbctx *m, int bx, int by, int w4, int h4)
{
    for (int y = by; y < by + h4; y++) for (int x = bx; x < bx + w4; x++) m->done |= 1 << (y * 4 + x);
}

/* яркость: четверть точки, фильтр (1,-5,20,20,-5,1) -> dst (шаг 16).
   Полуточки считаем один раз на блок: горизонтальные (b) по строкам -2..h+2, вертикальные (h)
   по столбцам 0..w, центральные (j) — из сырых горизонтальных; дальше только средние. */
static void mc_luma(struct h264 *d, struct h264_frame *rf, hu8 *dst, int x, int y, int w, int h, int mx, int my)
{
    int W = d->stride, H = d->mbh * 16;
    int x0 = x + (mx >> 2), y0 = y + (my >> 2), fx = mx & 3, fy = my & 3;
    static hu8 s[21 * 21];                           /* окно (w+5)x(h+5) с краями */
    for (int j = 0; j < h + 5; j++) {
        int yy = clip3(0, H - 1, y0 - 2 + j);
        const hu8 *row = rf->y + yy * W;
        if (x0 - 2 >= 0 && x0 + w + 3 <= W) memcpy(s + j * 21, row + x0 - 2, w + 5);
        else for (int i = 0; i < w + 5; i++) s[j * 21 + i] = row[clip3(0, W - 1, x0 - 2 + i)];
    }
#define S(i, j) s[((j) + 2) * 21 + (i) + 2]
    if (!fx && !fy) { for (int j = 0; j < h; j++) memcpy(dst + j * 16, &S(0, j), w); return; }
#define TAP(a, b, c, dd, e, f) ((a) - 5 * (b) + 20 * (c) + 20 * (dd) - 5 * (e) + (f))
    static int braw[21 * 16];                       /* горизонтальная полуточка (сырая) в строках -2..h+2: [(j+2)*16 + i] */
    static hu8 bh[17 * 16], hv[16 * 17], jj[16 * 16];
    int needb = fx != 0 || fy == 2, needh = fy != 0 || fx == 2, needj = (fx == 2 && fy) || (fy == 2 && fx);
    if (needb || needj) {
        int j0 = needj ? -2 : 0, j1 = needj ? h + 3 : h + 1;     /* для s (строка ниже) нужна ещё одна */
        for (int j = j0; j < j1; j++) for (int i = 0; i < w; i++)
            braw[(j + 2) * 16 + i] = TAP(S(i - 2, j), S(i - 1, j), S(i, j), S(i + 1, j), S(i + 2, j), S(i + 3, j));
        for (int j = 0; j <= h && j < 17; j++) for (int i = 0; i < w; i++) bh[j * 16 + i] = clip255((braw[(j + 2) * 16 + i] + 16) >> 5);
    }
    if (needh) for (int j = 0; j < h; j++) for (int i = 0; i <= w; i++)
        hv[j * 17 + i] = clip255((TAP(S(i, j - 2), S(i, j - 1), S(i, j), S(i, j + 1), S(i, j + 2), S(i, j + 3)) + 16) >> 5);
    if (needj) for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        const int *c = braw + (j + 2) * 16 + i;
        jj[j * 16 + i] = clip255((TAP(c[-32], c[-16], c[0], c[16], c[32], c[48]) + 512) >> 10);
    }
    int sel = fy * 4 + fx;
    for (int j = 0; j < h; j++) {
        hu8 *o = dst + j * 16;
        const hu8 *B = bh + j * 16, *Bn = bh + (j + 1) * 16, *Hh = hv + j * 17, *J = jj + j * 16;
        for (int i = 0; i < w; i++) {
            int v;
            switch (sel) {
            case 1: v = (S(i, j) + B[i] + 1) >> 1; break;
            case 2: v = B[i]; break;
            case 3: v = (B[i] + S(i + 1, j) + 1) >> 1; break;
            case 4: v = (S(i, j) + Hh[i] + 1) >> 1; break;
            case 8: v = Hh[i]; break;
            case 12: v = (Hh[i] + S(i, j + 1) + 1) >> 1; break;
            case 5: v = (B[i] + Hh[i] + 1) >> 1; break;
            case 7: v = (B[i] + Hh[i + 1] + 1) >> 1; break;
            case 13: v = (Hh[i] + Bn[i] + 1) >> 1; break;
            case 15: v = (Hh[i + 1] + Bn[i] + 1) >> 1; break;
            case 10: v = J[i]; break;
            case 6: v = (B[i] + J[i] + 1) >> 1; break;
            case 14: v = (J[i] + Bn[i] + 1) >> 1; break;
            case 9: v = (Hh[i] + J[i] + 1) >> 1; break;
            default: v = (J[i] + Hh[i + 1] + 1) >> 1; break;   /* 11 */
            }
            o[i] = v;
        }
    }
#undef S
#undef TAP
}
static void mc_chroma(hu8 *src, hu8 *dst, int W, int H, int x, int y, int w, int h, int mx, int my)
{
    int x0 = x + (mx >> 3), y0 = y + (my >> 3), fx = mx & 7, fy = my & 7;
    int A = (8 - fx) * (8 - fy), B = fx * (8 - fy), C = (8 - fx) * fy, D = fx * fy;
    static hu8 win[9 * 9];                            /* окно (w+1)x(h+1) с краями — один раз */
    for (int j = 0; j <= h; j++) {
        const hu8 *row = src + clip3(0, H - 1, y0 + j) * W;
        if (x0 >= 0 && x0 + w < W) memcpy(win + j * 9, row + x0, w + 1);
        else for (int i = 0; i <= w; i++) win[j * 9 + i] = row[clip3(0, W - 1, x0 + i)];
    }
    for (int j = 0; j < h; j++) {
        const hu8 *r0 = win + j * 9, *r1 = r0 + 9;
        for (int i = 0; i < w; i++) dst[j * 16 + i] = (A * r0[i] + B * r0[i + 1] + C * r1[i] + D * r1[i + 1] + 32) >> 6;
    }
}

/* неявные веса B (8.4.2.3.1) */
static void implicit_w(struct h264 *d, int r0, int r1, int *w0, int *w1)
{
    struct h264_frame *f0 = d->sl.list[0][r0], *f1 = d->sl.list[1][r1];
    *w0 = *w1 = 32;
    if (!f0 || !f1 || f0->ref == 2 || f1->ref == 2) return;
    int tb = clip3(-128, 127, d->cur->poc - f0->poc), td = clip3(-128, 127, f1->poc - f0->poc);
    if (!td) return;
    int tx = (16384 + absi(td / 2)) / td;
    int dsf = clip3(-1024, 1023, (tb * tx + 32) >> 6);
    if ((dsf >> 2) < -64 || (dsf >> 2) > 128) return;
    *w0 = 64 - (dsf >> 2); *w1 = dsf >> 2;
}

/* предсказание блока (bx, by, w4 x h4) по уже найденным векторам */
static void mc_block(struct h264 *d, struct mbctx *m, int bx, int by, int w4, int h4)
{
    int k = by * 4 + bx, a = m->addr;
    int r0 = d->ref[0][a][k], r1 = d->ref[1][a][k];
    hu8 p[2][3][256];
    int x = m->x * 16 + bx * 4, y = m->y * 16 + by * 4, w = w4 * 4, h = h4 * 4;
    int CW = d->cstride, CH = d->mbh * 8;
    for (int l = 0; l < 2; l++) {
        int r = l ? r1 : r0;
        if (r < 0) continue;
        struct h264_frame *rf = d->sl.list[l][r];
        if (!rf) rf = d->cur;
        int mx = d->mv[l][a][k][0], my = d->mv[l][a][k][1];
        mc_luma(d, rf, p[l][0], x, y, w, h, mx, my);
        mc_chroma(rf->u, p[l][1], CW, CH, x / 2, y / 2, w / 2, h / 2, mx, my);
        mc_chroma(rf->v, p[l][2], CW, CH, x / 2, y / 2, w / 2, h / 2, mx, my);
    }
    int iw0 = 32, iw1 = 32;
    if (r0 >= 0 && r1 >= 0 && d->sl.wmode == 2) implicit_w(d, r0, r1, &iw0, &iw1);   /* веса — один раз на блок */
    for (int c = 0; c < 3; c++) {
        int ww = c ? w / 2 : w, hh = c ? h / 2 : h, st = c ? CW : d->stride;
        hu8 *dst = c == 0 ? d->cur->y + y * st + x : (c == 1 ? d->cur->u : d->cur->v) + (y / 2) * st + x / 2;
        int logwd = c ? d->sl.wt.clog : d->sl.wt.llog;
        if (r0 >= 0 && r1 >= 0) {
            const hu8 *a0 = p[0][c], *a1 = p[1][c];
            if (d->sl.wmode == 0) {
                for (int j = 0; j < hh; j++, dst += st, a0 += 16, a1 += 16)
                    for (int i = 0; i < ww; i++) dst[i] = (a0[i] + a1[i] + 1) >> 1;
            } else if (d->sl.wmode == 2) {
                for (int j = 0; j < hh; j++, dst += st, a0 += 16, a1 += 16)
                    for (int i = 0; i < ww; i++) dst[i] = clip255((a0[i] * iw0 + a1[i] * iw1 + 32) >> 6);
            } else {
                int w0 = d->sl.wt.w[0][r0][c], w1 = d->sl.wt.w[1][r1][c], o = (d->sl.wt.o[0][r0][c] + d->sl.wt.o[1][r1][c] + 1) >> 1;
                for (int j = 0; j < hh; j++, dst += st, a0 += 16, a1 += 16)
                    for (int i = 0; i < ww; i++) dst[i] = clip255(((a0[i] * w0 + a1[i] * w1 + (1 << logwd)) >> (logwd + 1)) + o);
            }
        } else {
            int l = r0 >= 0 ? 0 : 1, r = l ? r1 : r0;
            const hu8 *a0 = p[l][c];
            if (d->sl.wmode != 1) { for (int j = 0; j < hh; j++, dst += st, a0 += 16) memcpy(dst, a0, ww); }
            else {
                int wt = d->sl.wt.w[l][r][c], o = d->sl.wt.o[l][r][c];
                for (int j = 0; j < hh; j++, dst += st, a0 += 16)
                    for (int i = 0; i < ww; i++)
                        dst[i] = clip255(logwd >= 1 ? ((a0[i] * wt + (1 << (logwd - 1))) >> logwd) + o : a0[i] * wt + o);
            }
        }
    }
}

/* где в сохранённом кадре блок cb макроблока a (углы — если хранятся только они) */
static int colidx(struct h264 *d, int a, int cb) { return d->bpm == 16 ? a * 16 + cb : a * 4 + (cb == 0 ? 0 : cb == 3 ? 1 : cb == 12 ? 2 : 3); }

/* прямое предсказание B (8.4.1.2) для блоков 4x4 части q8 (0..3) или всего МБ (q8 = -1) */
static void direct_pred(struct h264 *d, struct mbctx *m, int q8)
{
    struct h264_frame *col = d->sl.list[1][0];
    int a = m->addr;
    int q0 = q8 < 0 ? 0 : q8, q1 = q8 < 0 ? 3 : q8;
    if (d->sl.direct_spatial) {
        /* ссылки и векторы — как для 16x16 по соседям МБ */
        int refl[2], mvl[2][2];
        hu16 save = m->done; m->done = 0;
        for (int l = 0; l < 2; l++) {
            int ba, bb, bc, r[3];
            int na = nb4(d, m, -1, 0, &ba), nb = nb4(d, m, 0, -1, &bb), nc = nb4(d, m, 4, -1, &bc);
            if (nc < 0) nc = nb4(d, m, -1, -1, &bc);
            r[0] = na >= 0 ? d->ref[l][na][ba] : -1; r[1] = nb >= 0 ? d->ref[l][nb][bb] : -1; r[2] = nc >= 0 ? d->ref[l][nc][bc] : -1;
            int mp = -1;
            for (int i = 0; i < 3; i++) if (r[i] >= 0 && (mp < 0 || r[i] < mp)) mp = r[i];
            refl[l] = mp;
        }
        int zero_all = refl[0] < 0 && refl[1] < 0;
        if (zero_all) refl[0] = refl[1] = 0;
        for (int l = 0; l < 2; l++) {
            mvl[l][0] = mvl[l][1] = 0;
            if (!zero_all && refl[l] >= 0) get_mvp(d, m, l, 0, 0, 4, refl[l], 0, &mvl[l][0], &mvl[l][1]);
        }
        m->done = save;
        for (int q = q0; q <= q1; q++)
            for (int s = 0; s < 4; s++) {
                int bx = (q & 1) * 2 + (s & 1), by = (q >> 1) * 2 + (s >> 1);
                int cb = d->s->direct_8x8 ? ((q >> 1) * 3) * 4 + (q & 1) * 3 : by * 4 + bx;   /* какой блок "соседнего" кадра */
                int colzero = 0;
                if (col && col->ref == 1 && !col->intra[a]) {
                    int ci = colidx(d, a, cb);
                    int l = col->refi[0][ci] >= 0 ? 0 : 1;
                    int rc = col->refi[l][ci];
                    int cx = col->mv[l][ci * 2], cy = col->mv[l][ci * 2 + 1];
                    colzero = rc == 0 && cx >= -1 && cx <= 1 && cy >= -1 && cy <= 1;
                }
                for (int l = 0; l < 2; l++) {
                    int mx = mvl[l][0], my = mvl[l][1];
                    if (refl[l] < 0 || zero_all || (refl[l] == 0 && colzero)) { mx = 0; my = 0; }
                    set_mv(d, m, l, bx, by, 1, 1, refl[l], mx, my);
                }
            }
    } else {
        for (int q = q0; q <= q1; q++)
            for (int s = 0; s < 4; s++) {
                int bx = (q & 1) * 2 + (s & 1), by = (q >> 1) * 2 + (s >> 1);
                int cb = d->s->direct_8x8 ? ((q >> 1) * 3) * 4 + (q & 1) * 3 : by * 4 + bx;
                int mvc[2] = { 0, 0 }, r0 = 0;
                if (col && !col->intra[a]) {
                    int ci = colidx(d, a, cb);
                    int l = col->refi[0][ci] >= 0 ? 0 : 1;
                    int id = col->rid[l][ci];
                    mvc[0] = col->mv[l][ci * 2]; mvc[1] = col->mv[l][ci * 2 + 1];
                    r0 = 0;
                    for (int i = 0; i < d->sl.num_ref[0]; i++) if (d->sl.list[0][i] && d->sl.list[0][i]->id == id) { r0 = i; break; }
                }
                struct h264_frame *f0 = d->sl.list[0][r0];
                int m0x = mvc[0], m0y = mvc[1], m1x = 0, m1y = 0;
                int tb = clip3(-128, 127, d->cur->poc - (f0 ? f0->poc : 0)), td = clip3(-128, 127, (col ? col->poc : 0) - (f0 ? f0->poc : 0));
                if (!(f0 && f0->ref == 2) && td) {
                    int tx = (16384 + absi(td / 2)) / td;
                    int dsf = clip3(-1024, 1023, (tb * tx + 32) >> 6);
                    m0x = (dsf * mvc[0] + 128) >> 8; m0y = (dsf * mvc[1] + 128) >> 8;
                    m1x = m0x - mvc[0]; m1y = m0y - mvc[1];
                }
                set_mv(d, m, 0, bx, by, 1, 1, r0, m0x, m0y);
                set_mv(d, m, 1, bx, by, 1, 1, 0, m1x, m1y);
            }
    }
    for (int q = q0; q <= q1; q++) {
        int bx = (q & 1) * 2, by = (q >> 1) * 2;
        mark_done(m, bx, by, 2, 2);
        for (int s = 0; s < 4; s++) {
            int k = (by + (s >> 1)) * 4 + bx + (s & 1);
            for (int l = 0; l < 2; l++) { d->mvd[l][a][k][0] = d->mvd[l][a][k][1] = 0; d->refc[l][a][k] = 0; }
        }
    }
}

/* ---------- один макроблок ---------- */
static int read_te(struct bits *b, int range) { return range == 1 ? !get1(b) : uem(b, 32); }

static void mb_begin(struct h264 *d, struct mbctx *m, int addr)
{
    m->addr = addr; m->x = addr % d->mbw; m->y = addr / d->mbw;
    m->done = 0; m->t8 = 0; m->cbp = 0; m->type = 0; m->cmode = 0; m->bt = 0;
    d->mb_slice[addr] = d->slice_num + 1;
    m->avA = m->x > 0 && mb_avail(d, addr - 1);
    m->avB = m->y > 0 && mb_avail(d, addr - d->mbw);
    m->avC = m->y > 0 && m->x < d->mbw - 1 && mb_avail(d, addr - d->mbw + 1);
    m->avD = m->y > 0 && m->x > 0 && mb_avail(d, addr - d->mbw - 1);
    d->mb_dis[addr] = d->sl.dis_deblock; d->mb_aoff[addr] = d->sl.alpha_off; d->mb_boff[addr] = d->sl.beta_off;
    d->mb_t8[addr] = 0; d->mb_cbp[addr] = 0; d->mb_cmode[addr] = 0; d->cbf[addr] = 0; d->nzm[addr] = 0;
    memset(d->nz[addr], 0, 24);
    for (int l = 0; l < 2; l++) {
        memset(d->mvd[l][addr], 0, 32); memset(d->refc[l][addr], 0, 16);
        memset(d->ref[l][addr], -1, 16); memset(d->mv[l][addr], 0, 64);
        for (int k = 0; k < 16; k++) d->rid[l][addr][k] = -1;
    }
}

static void store_qp(struct h264 *d, struct mbctx *m)
{
    int a = m->addr, q = m->type == MB_PCM ? 0 : m->qp;
    d->mb_qp[a] = q;
    d->mb_qpc0[a] = t_chroma_qp[clip3(0, 51, q + d->p->cqp_off)]; d->mb_qpc1[a] = t_chroma_qp[clip3(0, 51, q + d->p->cqp_off2)];
}

/* B: какие списки у частей (1 L0, 2 L1, 3 оба) */
static const hu8 b_part_pred[23][2] = {
    { 0, 0 }, { 1, 0 }, { 2, 0 }, { 3, 0 },
    { 1, 1 }, { 1, 1 }, { 2, 2 }, { 2, 2 }, { 1, 2 }, { 1, 2 }, { 2, 1 }, { 2, 1 },
    { 1, 3 }, { 1, 3 }, { 2, 3 }, { 2, 3 }, { 3, 1 }, { 3, 1 }, { 3, 2 }, { 3, 2 }, { 3, 3 }, { 3, 3 }, { 0, 0 } };
static const hu8 b_sub_pred[13] = { 0, 1, 2, 3, 1, 1, 2, 2, 3, 3, 1, 2, 3 };
static const hu8 b_sub_shape[13] = { 0, 0, 0, 0, 1, 2, 1, 2, 1, 2, 3, 3, 3 };  /* 0 8x8, 1 8x4, 2 4x8, 3 4x4 */

/* резидуал: CAVLC */
static int residual_cavlc(struct h264 *d, struct bits *b, struct mbctx *m)
{
    int a = m->addr;
    m->done = 0;
    if (m->type == MB_I16) {
        hs16 tmp[16]; memset(tmp, 0, sizeof(tmp));
        if (residual_block(b, tmp, 0, 15, 16, nc_luma(d, m, 0, 0)) < 0) return -1;
        for (int i = 0; i < 16; i++) m->dc[zz4[i]] = tmp[i];
    }
    for (int i8 = 0; i8 < 4; i8++)
        for (int i4 = 0; i4 < 4; i4++) {
            int bx = (i8 & 1) * 2 + (i4 & 1), by = (i8 >> 1) * 2 + (i4 >> 1), k = by * 4 + bx;
            if (!(m->cbp & (1 << i8))) { m->done |= 1 << k; continue; }
            hs16 tmp[16]; memset(tmp, 0, sizeof(tmp));
            int n;
            if (m->type == MB_I16) n = residual_block(b, tmp, 0, 14, 15, nc_luma(d, m, bx, by));
            else n = residual_block(b, tmp, 0, 15, 16, nc_luma(d, m, bx, by));
            if (n < 0) return -1;
            d->nz[a][k] = n;
            m->done |= 1 << k;
            if (m->t8) { for (int i = 0; i < 16; i++) m->coef8[i8][zz8[4 * i + i4]] = tmp[i]; }
            else if (m->type == MB_I16) for (int i = 0; i < 15; i++) m->coef[k][zz4[i + 1]] = tmp[i];
            else for (int i = 0; i < 16; i++) m->coef[k][zz4[i]] = tmp[i];
        }
    if (m->cbp & 0x30)
        for (int c = 0; c < 2; c++) if (residual_block(b, m->cdc[c], 0, 3, 4, -1) < 0) return -1;
    if (m->cbp & 0x20)
        for (int c = 0; c < 2; c++) for (int i = 0; i < 4; i++) {
            hs16 tmp[16]; memset(tmp, 0, sizeof(tmp));
            int n = residual_block(b, tmp, 0, 14, 15, nc_chroma(d, m, c, i & 1, i >> 1));
            if (n < 0) return -1;
            d->nz[a][16 + c * 4 + i] = n;
            for (int k = 0; k < 15; k++) m->cac[c][i][zz4[k + 1]] = tmp[k];
        }
    return 0;
}

/* резидуал: CABAC */
static void residual_cabac(struct h264 *d, struct mbctx *m)
{
    int a = m->addr;
    static const hu8 zz4r[16] = { 0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15 };
    static hu8 zz4ac[15];
    static const hu8 zzc[4] = { 0, 1, 2, 3 };
    for (int i = 0; i < 15; i++) zz4ac[i] = zz4r[i + 1];
    if (m->type == MB_I16) {
        if (cab_residual(d, m, m->dc, 0, 16, 0, 0, 0, zz4r, 1)) d->cbf[a] |= 1 << 16;
    }
    for (int i8 = 0; i8 < 4; i8++) {
        if (!(m->cbp & (1 << i8))) continue;
        if (m->t8) {
            cab_residual(d, m, m->coef8[i8], 5, 64, 0, 0, 0, zz8, 0);
            for (int i4 = 0; i4 < 4; i4++) { int bx = (i8 & 1) * 2 + (i4 & 1), by = (i8 >> 1) * 2 + (i4 >> 1); d->cbf[a] |= 1u << (by * 4 + bx); }
            continue;
        }
        for (int i4 = 0; i4 < 4; i4++) {
            int bx = (i8 & 1) * 2 + (i4 & 1), by = (i8 >> 1) * 2 + (i4 >> 1), k = by * 4 + bx;
            int n = m->type == MB_I16 ? cab_residual(d, m, m->coef[k], 1, 15, bx, by, 0, zz4ac, 1)
                                      : cab_residual(d, m, m->coef[k], 2, 16, bx, by, 0, zz4r, 1);
            if (n) d->cbf[a] |= 1u << k;
        }
    }
    if (m->cbp & 0x30)
        for (int c = 0; c < 2; c++) if (cab_residual(d, m, m->cdc[c], 3, 4, 0, 0, c, zzc, 1)) d->cbf[a] |= 1u << (17 + c);
    if (m->cbp & 0x20)
        for (int c = 0; c < 2; c++) for (int i = 0; i < 4; i++)
            if (cab_residual(d, m, m->cac[c][i], 4, 15, i & 1, i >> 1, c, zz4ac, 1)) d->cbf[a] |= 1u << (19 + c * 4 + i);
}

static void luma_dc_i16(struct h264 *d, struct mbctx *m)
{
    hs16 *c = m->dc;
    int t[16];
    for (int i = 0; i < 4; i++) {
        int a = c[i * 4], b = c[i * 4 + 1], cc = c[i * 4 + 2], dd = c[i * 4 + 3];
        t[i * 4] = a + b + cc + dd; t[i * 4 + 1] = a + b - cc - dd; t[i * 4 + 2] = a - b - cc + dd; t[i * 4 + 3] = a - b + cc - dd;
    }
    int qp = m->qp, ls = d->p->sl4[0][0] * ls4[qp % 6][0];
    for (int i = 0; i < 4; i++) {
        int a = t[i], b = t[4 + i], cc = t[8 + i], dd = t[12 + i];
        int f[4] = { a + b + cc + dd, a + b - cc - dd, a - b - cc + dd, a - b + cc - dd };
        for (int j = 0; j < 4; j++) {
            int v = f[j];
            c[j * 4 + i] = qp >= 36 ? (v * ls) << (qp / 6 - 6) : (v * ls + (1 << (5 - qp / 6))) >> (6 - qp / 6);
        }
    }
}
static void add_luma4(struct h264 *d, struct mbctx *m, int k)
{
    hs16 *c = m->coef[k];
    int any = 0;
    for (int i = 0; i < 16; i++) if (c[i]) { any = 1; break; }
    if (any) d->nzm[m->addr] |= 1 << k;
    if (!any && !(m->type == MB_I16 && m->dc[k])) return;
    const hu8 *w = d->p->sl4[IS_INTRA(m->type) ? 0 : 3];
    dequant4(c, m->qp, w, m->type == MB_I16);
    if (m->type == MB_I16) c[0] = m->dc[k];
    int x = m->x * 16 + (k & 3) * 4, y = m->y * 16 + (k >> 2) * 4;
    idct4_add(d->cur->y + y * d->stride + x, d->stride, c);
}
static void add_luma8(struct h264 *d, struct mbctx *m, int q)
{
    hs16 *c = m->coef8[q];
    int any = 0;
    for (int i = 0; i < 64; i++) if (c[i]) { any = 1; break; }
    if (!any) return;
    int bx = (q & 1) * 2, by = (q >> 1) * 2;
    d->nzm[m->addr] |= (3 << (by * 4 + bx)) | (3 << ((by + 1) * 4 + bx));
    dequant8(c, m->qp, d->p->sl8[IS_INTRA(m->type) ? 0 : 1]);
    int x = m->x * 16 + (q & 1) * 8, y = m->y * 16 + (q >> 1) * 8;
    idct8_add(d->cur->y + y * d->stride + x, d->stride, c);
}
static void chroma_residual(struct h264 *d, struct mbctx *m)
{
    for (int c = 0; c < 2; c++) {
        int qpc = c ? d->mb_qpc1[m->addr] : d->mb_qpc0[m->addr];
        const hu8 *w = d->p->sl4[(IS_INTRA(m->type) ? 1 : 4) + c];
        hs16 *dc = m->cdc[c];
        int any = dc[0] | dc[1] | dc[2] | dc[3];
        int f0 = dc[0] + dc[1] + dc[2] + dc[3], f1 = dc[0] - dc[1] + dc[2] - dc[3];
        int f2 = dc[0] + dc[1] - dc[2] - dc[3], f3 = dc[0] - dc[1] - dc[2] + dc[3];
        int ls = w[0] * ls4[qpc % 6][0];
        int dcs[4] = { ((f0 * ls) << (qpc / 6)) >> 5, ((f1 * ls) << (qpc / 6)) >> 5, ((f2 * ls) << (qpc / 6)) >> 5, ((f3 * ls) << (qpc / 6)) >> 5 };
        hu8 *base = (c ? d->cur->v : d->cur->u) + m->y * 8 * d->cstride + m->x * 8;
        for (int i = 0; i < 4; i++) {
            hs16 *ac = m->cac[c][i];
            int has = any && dcs[i];
            for (int k = 1; k < 16 && !has; k++) if (ac[k]) has = 1;
            if (!has) continue;
            dequant4(ac, qpc, w, 1);
            ac[0] = dcs[i];
            idct4_add(base + (i >> 1) * 4 * d->cstride + (i & 1) * 4, d->cstride, ac);
        }
    }
}

/* режим предсказания 4x4/8x8: предсказанный по соседям блока (bx, by) */
static int pred_mode(struct h264 *d, struct mbctx *m, int bx, int by)
{
    int ba, bb, A = nb4(d, m, bx - 1, by, &ba), B = nb4(d, m, bx, by - 1, &bb);
    int ci = d->p->constrained_intra;
    if (A < 0 || B < 0 || (ci && A != m->addr && !IS_INTRA(d->mb_type[A])) || (ci && B != m->addr && !IS_INTRA(d->mb_type[B]))) return 2;
    int ma = A == m->addr ? m->im[ba] : (d->mb_type[A] == MB_I4 || d->mb_type[A] == MB_I8) ? d->im[A][ba] : 2;
    int mb2 = B == m->addr ? m->im[bb] : (d->mb_type[B] == MB_I4 || d->mb_type[B] == MB_I8) ? d->im[B][bb] : 2;
    return ma < mb2 ? ma : mb2;
}

/* восстановление 8x8 внутри кадра */
static void intra8_block(struct h264 *d, struct mbctx *m, int q)
{
    int W = d->stride, bx = (q & 1) * 2, by = (q >> 1) * 2;
    hu8 *dst = d->cur->y + (m->y * 16 + by * 4) * W + m->x * 16 + bx * 4;
    int hasT = pix_ok(d, m, bx, by - 1), hasL = pix_ok(d, m, bx - 1, by);
    int hasTR = pix_ok(d, m, bx + 2, by - 1), hasD = pix_ok(d, m, bx - 1, by - 1);
    int t[17], *top = t + 1, left[8], ft[17], *ftop = ft + 1, fl[8];
    for (int x = 0; x < 8; x++) top[x] = hasT ? dst[-W + x] : 128;
    for (int x = 8; x < 16; x++) top[x] = hasTR ? dst[-W + x] : top[7];
    top[-1] = hasD ? dst[-W - 1] : 128;
    for (int y = 0; y < 8; y++) left[y] = hasL ? dst[y * W - 1] : 128;
    /* фильтр соседей (8.3.2.2.1) */
    if (hasT) {
        ftop[0] = hasD ? (top[-1] + 2 * top[0] + top[1] + 2) >> 2 : (3 * top[0] + top[1] + 2) >> 2;
        for (int x = 1; x < 15; x++) ftop[x] = (top[x - 1] + 2 * top[x] + top[x + 1] + 2) >> 2;
        ftop[15] = (top[14] + 3 * top[15] + 2) >> 2;
    } else for (int x = 0; x < 16; x++) ftop[x] = top[x];
    if (hasD) {
        if (!hasT || !hasL) ftop[-1] = hasT ? (3 * top[-1] + top[0] + 2) >> 2 : hasL ? (3 * top[-1] + left[0] + 2) >> 2 : top[-1];
        else ftop[-1] = (top[0] + 2 * top[-1] + left[0] + 2) >> 2;
    } else ftop[-1] = top[-1];
    if (hasL) {
        fl[0] = hasD ? (top[-1] + 2 * left[0] + left[1] + 2) >> 2 : (3 * left[0] + left[1] + 2) >> 2;
        for (int y = 1; y < 7; y++) fl[y] = (left[y - 1] + 2 * left[y] + left[y + 1] + 2) >> 2;
        fl[7] = (left[6] + 3 * left[7] + 2) >> 2;
    } else for (int y = 0; y < 8; y++) fl[y] = left[y];
    pred8x8l(dst, W, m->im[by * 4 + bx], ftop, fl, hasT, hasL);
    add_luma8(d, m, q);
    mark_done(m, bx, by, 2, 2);
}

static int decode_mb(struct h264 *d, struct bits *b, int addr, int *qp)
{
    struct mbctx mm, *m = &mm;
    int cab = d->use_cabac, st = d->sl.type;
    mb_begin(d, m, addr);
    memset(m->coef, 0, sizeof(m->coef)); memset(m->coef8, 0, sizeof(m->coef8)); memset(m->dc, 0, sizeof(m->dc));
    memset(m->cdc, 0, sizeof(m->cdc)); memset(m->cac, 0, sizeof(m->cac));
    int t, intra_t = -1;
    /* тип макроблока */
    if (cab) {
        if (st == 2) intra_t = cab_intra_type(d, m, 3, 1);
        else if (st == 0) {
            struct cabac *c = &d->cab;
            if (!cab_dec(c, 14)) {
                if (!cab_dec(c, 15)) t = cab_dec(c, 16) ? 3 : 0;
                else t = cab_dec(c, 17) ? 1 : 2;
                m->bt = t;
            } else intra_t = cab_intra_type(d, m, 17, 0);
        } else {
            struct cabac *c = &d->cab;
            int A = availA(m, d), B = availB(m, d);
            int inc = (A >= 0 && d->mb_type[A] != MB_BSKIP && d->mb_type[A] != MB_BDIRECT) + (B >= 0 && d->mb_type[B] != MB_BSKIP && d->mb_type[B] != MB_BDIRECT);
            if (!cab_dec(c, 27 + inc)) m->bt = 0;
            else if (!cab_dec(c, 27 + 3)) m->bt = 1 + cab_dec(c, 27 + 5);
            else {
                int bits = cab_dec(c, 27 + 4) << 3;
                bits |= cab_dec(c, 27 + 5) << 2; bits |= cab_dec(c, 27 + 5) << 1; bits |= cab_dec(c, 27 + 5);
                if (bits < 8) m->bt = bits + 3;
                else if (bits == 13) intra_t = cab_intra_type(d, m, 32, 0);
                else if (bits == 14) m->bt = 11;
                else if (bits == 15) m->bt = 22;
                else m->bt = ((bits << 1) | cab_dec(c, 27 + 5)) - 4;
            }
        }
    } else {
        t = uem(b, 63);
        if (st == 2) intra_t = t;
        else if (st == 0) { if (t < 5) m->bt = t; else intra_t = t - 5; }
        else { if (t < 23) m->bt = t; else intra_t = t - 23; }
    }
    if (intra_t >= 0) {
        if (intra_t == 0) m->type = MB_I4;
        else if (intra_t <= 24) { m->type = MB_I16; m->i16mode = (intra_t - 1) % 4; m->cbp = (((intra_t - 1) / 4) % 3) << 4 | (intra_t >= 13 ? 15 : 0); }
        else if (intra_t == 25) m->type = MB_PCM;
        else { d->err = "bad mb_type"; return -1; }
    } else m->type = (st == 1 && m->bt == 0) ? MB_BDIRECT : MB_INTER;
    d->mb_type[addr] = m->type;
    m->qp = *qp;
    DBG("mb %d type %d bt %d intra %d\n", addr, m->type, m->bt, intra_t);

    if (m->type == MB_PCM) {
        const hu8 *src;
        int W = d->stride, CW = d->cstride;
        hu8 pcm[384];
        if (cab) {
            /* в CABAC: после mb_type декодер "съел" 9 бит вперёд; PCM начинается с байта, где сейчас указатель (9.3.1.2) */
            src = d->cab.p;                                /* после terminate=1 позиция = конец кода; дальше — до байта */
            if (d->cab.bits_left != 8) src++;
            if (d->cab.end - src < 384) { d->err = "PCM cut"; return -1; }   /* (4.6) */
            memcpy(pcm, src, 384);
            cab_start(&d->cab, src + 384, d->cab.end);
        } else {
            b->pos = (b->pos + 7) & ~7;
            for (int i = 0; i < 384; i++) pcm[i] = getb(b, 8);
        }
        for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) d->cur->y[(m->y * 16 + y) * W + m->x * 16 + x] = pcm[y * 16 + x];
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) d->cur->u[(m->y * 8 + y) * CW + m->x * 8 + x] = pcm[256 + y * 8 + x];
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) d->cur->v[(m->y * 8 + y) * CW + m->x * 8 + x] = pcm[320 + y * 8 + x];
        memset(d->nz[addr], 16, 24);
        memset(d->im[addr], 2, 16);
        d->mb_cbp[addr] = 0x2F; d->cbf[addr] = 0xFFFFFFFF; d->nzm[addr] = 0xFFFF;
        store_qp(d, m);
        d->last_dqp = 0;
        return 0;
    }

    int nref0 = d->sl.num_ref[0], nref1 = d->sl.num_ref[1];
    int partpred[4] = { 0, 0, 0, 0 }, nparts = 0, shape = 0;    /* shape: 0 16x16, 1 16x8, 2 8x16, 3 8x8 */
    if (IS_INTRA(m->type)) {
        if (m->type == MB_I4) {
            if (d->p->transform_8x8) m->t8 = cab ? cab_t8(d, m) : get1(b);
            if (m->t8) m->type = MB_I8, d->mb_type[addr] = MB_I8;
            for (int i = 0; i < (m->t8 ? 4 : 16); i++) {
                int bx, by;
                if (m->t8) { bx = (i & 1) * 2; by = (i >> 1) * 2; }
                else { bx = ((i >> 2) & 1) * 2 + (i & 1); by = (i >> 3) * 2 + ((i >> 1) & 1); }
                int pred = pred_mode(d, m, bx, by), mode;
                int flag = cab ? cab_dec(&d->cab, 68) : get1(b);
                if (flag) mode = pred;
                else {
                    int r;
                    if (cab) { r = cab_dec(&d->cab, 69); r |= cab_dec(&d->cab, 69) << 1; r |= cab_dec(&d->cab, 69) << 2; }
                    else r = getb(b, 3);
                    mode = r < pred ? r : r + 1;
                }
                if (m->t8) { for (int y = 0; y < 2; y++) for (int x = 0; x < 2; x++) m->im[(by + y) * 4 + bx + x] = mode; mark_done(m, bx, by, 2, 2); }
                else { m->im[by * 4 + bx] = mode; m->done |= 1 << (by * 4 + bx); }
            }
            memcpy(d->im[addr], m->im, 16);
        } else memset(d->im[addr], 2, 16);
        m->cmode = cab ? cab_cmode(d, m) : uem(b, 3);
        if (m->cmode > 3) { d->err = "bad chroma mode"; return -1; }
        d->mb_cmode[addr] = m->cmode;
    } else {
        memset(d->im[addr], 2, 16);
        if (st == 0) {
            shape = m->bt == 0 ? 0 : m->bt == 1 ? 1 : m->bt == 2 ? 2 : 3;
            nparts = shape == 0 ? 1 : shape == 3 ? 4 : 2;
            for (int i = 0; i < 4; i++) partpred[i] = 1;
        } else if (m->type == MB_INTER) {
            int bt = m->bt;
            if (bt == 22) { shape = 3; nparts = 4; }
            else if (bt <= 3) { shape = 0; nparts = 1; partpred[0] = b_part_pred[bt][0]; }
            else { shape = (bt & 1) ? 2 : 1; nparts = 2; partpred[0] = b_part_pred[bt][0]; partpred[1] = b_part_pred[bt][1]; }
        }
        if (m->type == MB_BDIRECT) {
            direct_pred(d, m, -1);
        } else if (shape == 3) {
            for (int i = 0; i < 4; i++) {
                if (st == 0) m->sub[i] = cab ? cab_p_sub(d) : uem(b, 12);
                else m->sub[i] = cab ? cab_b_sub(d) : uem(b, 12);
                if ((st == 0 && m->sub[i] > 3) || m->sub[i] > 12) { d->err = "bad sub_mb_type"; return -1; }
                partpred[i] = st == 0 ? 1 : b_sub_pred[m->sub[i]];
            }
            int ref0 = st == 0 && m->bt == 4;
            for (int l = 0; l < 2; l++)
                for (int i = 0; i < 4; i++) {
                    m->refs[l][i] = (partpred[i] >> l) & 1 ? 0 : -1;
                    if (!((partpred[i] >> l) & 1)) continue;
                    int n = l ? nref1 : nref0;
                    if (n > 1 && !ref0) m->refs[l][i] = cab ? cab_ref(d, m, l, (i & 1) * 2, (i >> 1) * 2) : read_te(b, n - 1);
                    if (m->refs[l][i] >= n) { d->err = "bad ref"; return -1; }
                    for (int y = 0; y < 2; y++) for (int x = 0; x < 2; x++) d->refc[l][addr][((i >> 1) * 2 + y) * 4 + (i & 1) * 2 + x] = m->refs[l][i] > 0;
                }
            for (int l = 0; l < 2; l++)
                for (int i = 0; i < 4; i++) {
                    if (!((partpred[i] >> l) & 1)) continue;
                    int sh = st == 0 ? m->sub[i] : b_sub_shape[m->sub[i]];
                    int w4 = sh == 0 || sh == 1 ? 2 : 1, h4 = sh == 0 || sh == 2 ? 2 : 1;
                    int x8 = (i & 1) * 2, y8 = (i >> 1) * 2;
                    for (int y = 0; y < 2; y += h4) for (int x = 0; x < 2; x += w4) {
                        int dx = cab ? cab_mvd(d, m, l, 0, x8 + x, y8 + y) : se(b);
                        int dy = cab ? cab_mvd(d, m, l, 1, x8 + x, y8 + y) : se(b);
                        for (int yy = 0; yy < h4; yy++) for (int xx = 0; xx < w4; xx++) {
                            int k = (y8 + y + yy) * 4 + x8 + x + xx;
                            m->mvd[l][k][0] = dx; m->mvd[l][k][1] = dy;
                            d->mvd[l][addr][k][0] = absi(dx) > 127 ? 127 : absi(dx); d->mvd[l][addr][k][1] = absi(dy) > 127 ? 127 : absi(dy);
                        }
                    }
                }
            /* векторы: по частям, в порядке */
            for (int i = 0; i < 4; i++) {
                int x8 = (i & 1) * 2, y8 = (i >> 1) * 2;
                if (st == 1 && m->sub[i] == 0) { direct_pred(d, m, i); continue; }
                int sh = st == 0 ? m->sub[i] : b_sub_shape[m->sub[i]];
                int w4 = sh == 0 || sh == 1 ? 2 : 1, h4 = sh == 0 || sh == 2 ? 2 : 1;
                for (int y = 0; y < 2; y += h4) for (int x = 0; x < 2; x += w4) {
                    for (int l = 0; l < 2; l++) {
                        if (!((partpred[i] >> l) & 1)) continue;
                        int px, py, k = (y8 + y) * 4 + x8 + x;
                        get_mvp(d, m, l, x8 + x, y8 + y, w4, m->refs[l][i], 0, &px, &py);
                        set_mv(d, m, l, x8 + x, y8 + y, w4, h4, m->refs[l][i], px + m->mvd[l][k][0], py + m->mvd[l][k][1]);
                    }
                    mark_done(m, x8 + x, y8 + y, w4, h4);
                }
            }
        } else {
            for (int l = 0; l < 2; l++)
                for (int i = 0; i < nparts; i++) {
                    m->refs[l][i] = -1;
                    if (!((partpred[i] >> l) & 1)) continue;
                    int n = l ? nref1 : nref0, bx = shape == 2 ? i * 2 : 0, by = shape == 1 ? i * 2 : 0;
                    m->refs[l][i] = n > 1 ? (cab ? cab_ref(d, m, l, bx, by) : read_te(b, n - 1)) : 0;
                    if (m->refs[l][i] >= n) { d->err = "bad ref"; return -1; }
                    int w4 = shape == 2 ? 2 : 4, h4 = shape == 1 ? 2 : 4;
                    for (int y = by; y < by + h4; y++) for (int x = bx; x < bx + w4; x++) d->refc[l][addr][y * 4 + x] = m->refs[l][i] > 0;
                }
            for (int l = 0; l < 2; l++)
                for (int i = 0; i < nparts; i++) {
                    if (!((partpred[i] >> l) & 1)) continue;
                    int bx = shape == 2 ? i * 2 : 0, by = shape == 1 ? i * 2 : 0, w4 = shape == 2 ? 2 : 4, h4 = shape == 1 ? 2 : 4;
                    int dx = cab ? cab_mvd(d, m, l, 0, bx, by) : se(b);
                    int dy = cab ? cab_mvd(d, m, l, 1, bx, by) : se(b);
                    for (int y = by; y < by + h4; y++) for (int x = bx; x < bx + w4; x++) {
                        m->mvd[l][y * 4 + x][0] = dx; m->mvd[l][y * 4 + x][1] = dy;
                        d->mvd[l][addr][y * 4 + x][0] = absi(dx) > 127 ? 127 : absi(dx); d->mvd[l][addr][y * 4 + x][1] = absi(dy) > 127 ? 127 : absi(dy);
                    }
                }
            for (int i = 0; i < nparts; i++) {
                int bx = shape == 2 ? i * 2 : 0, by = shape == 1 ? i * 2 : 0, w4 = shape == 2 ? 2 : 4, h4 = shape == 1 ? 2 : 4;
                int sh = shape == 1 ? 1 + i : shape == 2 ? 3 + i : 0;
                for (int l = 0; l < 2; l++) {
                    if (!((partpred[i] >> l) & 1)) continue;
                    int px, py;
                    get_mvp(d, m, l, bx, by, w4, m->refs[l][i], sh, &px, &py);
                    set_mv(d, m, l, bx, by, w4, h4, m->refs[l][i], px + m->mvd[l][by * 4 + bx][0], py + m->mvd[l][by * 4 + bx][1]);
                }
                mark_done(m, bx, by, w4, h4);
            }
        }
    }
    /* coded_block_pattern */
    if (m->type != MB_I16) {
        if (cab) m->cbp = cab_cbp(d, m);
        else {
            unsigned c = ue(b);
            if (c > 47) { d->err = "bad cbp"; return -1; }
            m->cbp = IS_INTRA(m->type) ? t_intra_cbp[c] : t_inter_cbp[c];
        }
        if ((m->cbp & 15) && d->p->transform_8x8 && !IS_INTRA(m->type)) {
            int ok = 1;
            if (m->type == MB_BDIRECT) ok = d->s->direct_8x8;
            else if (shape == 3) for (int i = 0; i < 4; i++) {
                if (st == 0 && m->sub[i]) ok = 0;
                if (st == 1 && m->sub[i] == 0 && !d->s->direct_8x8) ok = 0;
                if (st == 1 && m->sub[i] > 3) ok = 0;
            }
            if (ok) m->t8 = cab ? cab_t8(d, m) : get1(b);
        }
    }
    d->mb_cbp[addr] = m->cbp;
    d->mb_t8[addr] = m->t8;
    if (m->cbp || m->type == MB_I16) {
        int dq = cab ? cab_dqp(d) : se(b);
        if (dq < -26 || dq > 25) { d->err = "bad qp delta"; return -1; }
        *qp = (*qp + dq + 52) % 52;
        m->qp = *qp;
        d->last_dqp = dq;
    } else d->last_dqp = 0;
    store_qp(d, m);
    if (cab) residual_cabac(d, m);
    else if (residual_cavlc(d, b, m) < 0) { if (!d->err) d->err = "bad residual"; return -1; }
    if (cab) { for (int k = 0; k < 16; k++) d->nz[addr][k] = (d->cbf[addr] >> k) & 1; }

    /* восстановление */
    if (!IS_INTRA(m->type)) {
        if (m->type == MB_BDIRECT || shape == 3) {
            for (int q = 0; q < 4; q++) {
                int x8 = (q & 1) * 2, y8 = (q >> 1) * 2;
                int direct = m->type == MB_BDIRECT || (st == 1 && m->sub[q] == 0);
                if (direct && !d->s->direct_8x8) { for (int s = 0; s < 4; s++) mc_block(d, m, x8 + (s & 1), y8 + (s >> 1), 1, 1); continue; }
                int sh = direct ? 0 : st == 0 ? m->sub[q] : b_sub_shape[m->sub[q]];
                int w4 = sh == 0 || sh == 1 ? 2 : 1, h4 = sh == 0 || sh == 2 ? 2 : 1;
                for (int y = 0; y < 2; y += h4) for (int x = 0; x < 2; x += w4) mc_block(d, m, x8 + x, y8 + y, w4, h4);
            }
        } else for (int i = 0; i < nparts; i++) {
            int bx = shape == 2 ? i * 2 : 0, by = shape == 1 ? i * 2 : 0, w4 = shape == 2 ? 2 : 4, h4 = shape == 1 ? 2 : 4;
            mc_block(d, m, bx, by, w4, h4);
        }
    }
    m->done = 0;
    if (m->type == MB_I4) {
        int W = d->stride;
        for (int i = 0; i < 16; i++) {
            int bx = ((i >> 2) & 1) * 2 + (i & 1), by = (i >> 3) * 2 + ((i >> 1) & 1), k = by * 4 + bx;
            hu8 *dst = d->cur->y + (m->y * 16 + by * 4) * W + m->x * 16 + bx * 4;
            int topv[9], left[4], *top = topv + 1;
            int hasT = pix_ok(d, m, bx, by - 1), hasL = pix_ok(d, m, bx - 1, by);
            int hasTR = pix_ok(d, m, bx + 1, by - 1), hasD = pix_ok(d, m, bx - 1, by - 1);
            for (int x = 0; x < 4; x++) top[x] = hasT ? dst[-W + x] : 128;
            for (int x = 4; x < 8; x++) top[x] = hasTR ? dst[-W + x] : top[3];
            top[-1] = hasD ? dst[-W - 1] : 128;
            for (int y = 0; y < 4; y++) left[y] = hasL ? dst[y * W - 1] : 128;
            int mode = m->im[k];
            if (mode == 2) {
                int s = 0, v;
                if (hasT) for (int x = 0; x < 4; x++) s += top[x];
                if (hasL) for (int y = 0; y < 4; y++) s += left[y];
                v = hasT && hasL ? (s + 4) >> 3 : (hasT || hasL) ? (s + 2) >> 2 : 128;
                for (int y = 0; y < 4; y++) memset(dst + y * W, v, 4);
            } else pred4x4(dst, W, mode, top, left);
            add_luma4(d, m, k);
            m->done |= 1 << k;
        }
    } else if (m->type == MB_I8) {
        for (int q = 0; q < 4; q++) intra8_block(d, m, q);
    } else {
        if (m->type == MB_I16) { intra16(d, m, m->i16mode); luma_dc_i16(d, m); }
        if (m->t8) for (int q = 0; q < 4; q++) add_luma8(d, m, q);
        else for (int k = 0; k < 16; k++) add_luma4(d, m, k);
    }
    m->done = 0xFFFF;
    if (IS_INTRA(m->type)) {
        intra_chroma(d, m, d->cur->u + m->y * 8 * d->cstride + m->x * 8, m->cmode);
        intra_chroma(d, m, d->cur->v + m->y * 8 * d->cstride + m->x * 8, m->cmode);
    }
    chroma_residual(d, m);
    return 0;
}

static void skip_mb(struct h264 *d, int addr, int qp)
{
    struct mbctx mm, *m = &mm;
    mb_begin(d, m, addr);
    m->qp = qp;
    memset(d->im[addr], 2, 16);
    if (d->sl.type == 1) {
        m->type = MB_BSKIP; d->mb_type[addr] = MB_BSKIP;
        store_qp(d, m);
        direct_pred(d, m, -1);
        if (d->s->direct_8x8) for (int q = 0; q < 4; q++) mc_block(d, m, (q & 1) * 2, (q >> 1) * 2, 2, 2);
        else for (int k = 0; k < 16; k++) mc_block(d, m, k & 3, k >> 2, 1, 1);
    } else {
        m->type = MB_PSKIP; d->mb_type[addr] = MB_PSKIP;
        store_qp(d, m);
        int ba, bb;
        int a = nb4(d, m, -1, 0, &ba), b = nb4(d, m, 0, -1, &bb);
        int mx = 0, my = 0;
        int zero = a < 0 || b < 0 ||
                   (d->ref[0][a][ba] == 0 && !d->mv[0][a][ba][0] && !d->mv[0][a][ba][1]) ||
                   (d->ref[0][b][bb] == 0 && !d->mv[0][b][bb][0] && !d->mv[0][b][bb][1]);
        if (!zero) get_mvp(d, m, 0, 0, 0, 4, 0, 0, &mx, &my);
        set_mv(d, m, 0, 0, 0, 4, 4, 0, mx, my);
        mc_block(d, m, 0, 0, 4, 4);
    }
    d->last_dqp = 0;
}

/* ---------- фильтр блочности ---------- */
static void filter_edge(hu8 *q, int across, int along, int n, const int *bs, int qpav, int aoff, int boff, int chroma)
{
    int ia = clip3(0, 51, qpav + aoff), ib = clip3(0, 51, qpav + boff);
    int alpha = t_alpha[ia], beta = t_beta[ib];
    if (!alpha || !beta) return;
    for (int i = 0; i < n; i++) {
        int s = bs[chroma ? i / 2 : i / 4];
        if (!s) continue;
        hu8 *Q = q + i * along;
        int p0 = Q[-across], p1 = Q[-2 * across], q0 = Q[0], q1 = Q[across];
        if (absi(p0 - q0) >= alpha || absi(p1 - p0) >= beta || absi(q1 - q0) >= beta) continue;
        if (s < 4) {
            int tc0 = t_tc0[ia * 4 + s], tc;
            if (chroma) tc = tc0 + 1;
            else {
                int p2 = Q[-3 * across], q2 = Q[2 * across];
                int ap = absi(p2 - p0), aq = absi(q2 - q0);
                tc = tc0 + (ap < beta) + (aq < beta);
                if (ap < beta) Q[-2 * across] = p1 + clip3(-tc0, tc0, (p2 + ((p0 + q0 + 1) >> 1) - (p1 << 1)) >> 1);
                if (aq < beta) Q[across] = q1 + clip3(-tc0, tc0, (q2 + ((p0 + q0 + 1) >> 1) - (q1 << 1)) >> 1);
            }
            int delta = clip3(-tc, tc, (((q0 - p0) << 2) + (p1 - q1) + 4) >> 3);
            Q[-across] = clip255(p0 + delta);
            Q[0] = clip255(q0 - delta);
        } else if (chroma) {
            Q[-across] = (2 * p1 + p0 + q1 + 2) >> 2;
            Q[0] = (2 * q1 + q0 + p1 + 2) >> 2;
        } else {
            int p2 = Q[-3 * across], q2 = Q[2 * across], p3 = Q[-4 * across], q3 = Q[3 * across];
            int ap = absi(p2 - p0), aq = absi(q2 - q0), small = absi(p0 - q0) < ((alpha >> 2) + 2);
            if (ap < beta && small) {
                Q[-across] = (p2 + 2 * p1 + 2 * p0 + 2 * q0 + q1 + 4) >> 3;
                Q[-2 * across] = (p2 + p1 + p0 + q0 + 2) >> 2;
                Q[-3 * across] = (2 * p3 + 3 * p2 + p1 + p0 + q0 + 4) >> 3;
            } else Q[-across] = (2 * p1 + p0 + q1 + 2) >> 2;
            if (aq < beta && small) {
                Q[0] = (p1 + 2 * p0 + 2 * q0 + 2 * q1 + q2 + 4) >> 3;
                Q[across] = (p0 + q0 + q1 + q2 + 2) >> 2;
                Q[2 * across] = (2 * q3 + 3 * q2 + q1 + q0 + p0 + 4) >> 3;
            } else Q[0] = (2 * q1 + q0 + p1 + 2) >> 2;
        }
    }
}

static int mvdiff(struct h264 *d, int l1, int pa, int pk, int l2, int qa, int qk)
{
    return absi(d->mv[l1][pa][pk][0] - d->mv[l2][qa][qk][0]) >= 4 || absi(d->mv[l1][pa][pk][1] - d->mv[l2][qa][qk][1]) >= 4;
}
static int bs_of(struct h264 *d, int pa, int pk, int qa, int qk, int mbedge)
{
    if (IS_INTRA(d->mb_type[pa]) || IS_INTRA(d->mb_type[qa])) return mbedge ? 4 : 3;
    if (((d->nzm[pa] >> pk) & 1) || ((d->nzm[qa] >> qk) & 1)) return 2;
    int p0 = d->rid[0][pa][pk], p1 = d->rid[1][pa][pk], q0 = d->rid[0][qa][qk], q1 = d->rid[1][qa][qk];
    int np = (p0 >= 0) + (p1 >= 0), nq = (q0 >= 0) + (q1 >= 0);
    if (np != nq) return 1;
    if (np == 1) {
        int pr = p0 >= 0 ? p0 : p1, qr = q0 >= 0 ? q0 : q1, pl = p0 >= 0 ? 0 : 1, ql = q0 >= 0 ? 0 : 1;
        if (pr != qr) return 1;
        return mvdiff(d, pl, pa, pk, ql, qa, qk);
    }
    if (!((p0 == q0 && p1 == q1) || (p0 == q1 && p1 == q0))) return 1;
    if (p0 != p1) {
        if (p0 == q0) return mvdiff(d, 0, pa, pk, 0, qa, qk) || mvdiff(d, 1, pa, pk, 1, qa, qk);
        return mvdiff(d, 0, pa, pk, 1, qa, qk) || mvdiff(d, 1, pa, pk, 0, qa, qk);
    }
    return (mvdiff(d, 0, pa, pk, 0, qa, qk) || mvdiff(d, 1, pa, pk, 1, qa, qk)) &&
           (mvdiff(d, 0, pa, pk, 1, qa, qk) || mvdiff(d, 1, pa, pk, 0, qa, qk));
}

static void deblock(struct h264 *d)
{
    int W = d->stride, CW = d->cstride;
    for (int a = 0; a < d->nmb; a++) {
        if (d->mb_dis[a] == 1) continue;
        int mx = a % d->mbw, my = a / d->mbw;
        int left = mx > 0 && (d->mb_dis[a] != 2 || d->mb_slice[a - 1] == d->mb_slice[a]);
        int top = my > 0 && (d->mb_dis[a] != 2 || d->mb_slice[a - d->mbw] == d->mb_slice[a]);
        int ao = d->mb_aoff[a], bo = d->mb_boff[a];
        int t8 = d->mb_t8[a];
        hu8 *Y = d->cur->y + my * 16 * W + mx * 16, *U = d->cur->u + my * 8 * CW + mx * 8, *V = d->cur->v + my * 8 * CW + mx * 8;
        for (int dir = 0; dir < 2; dir++) {
            int bsv[4][4];
            for (int e = 0; e < 4; e++) {
                int skip = (e == 0 && !(dir ? top : left)) || (t8 && (e & 1));
                for (int i = 0; i < 4; i++) {
                    if (skip) { bsv[e][i] = 0; continue; }
                    int qk = dir ? e * 4 + i : i * 4 + e, pa = a, pk;
                    if (e == 0) { pa = dir ? a - d->mbw : a - 1; pk = dir ? 12 + i : i * 4 + 3; }
                    else pk = dir ? (e - 1) * 4 + i : i * 4 + e - 1;
                    bsv[e][i] = bs_of(d, pa, pk, a, qk, e == 0);
                }
                if (skip) continue;
                int pa = e == 0 ? (dir ? a - d->mbw : a - 1) : a;
                int qpav = (d->mb_qp[pa] + d->mb_qp[a] + 1) >> 1;
                hu8 *q = dir ? Y + e * 4 * W : Y + e * 4;
                filter_edge(q, dir ? W : 1, dir ? 1 : W, 16, bsv[e], qpav, ao, bo, 0);
            }
            for (int e = 0; e < 2; e++) {
                int le = e * 2;
                if (le == 0 && !(dir ? top : left)) continue;
                if (le == 2 && t8 && 0) continue;
                int pa = le == 0 ? (dir ? a - d->mbw : a - 1) : a;
                int q0 = (d->mb_qpc0[pa] + d->mb_qpc0[a] + 1) >> 1, q1 = (d->mb_qpc1[pa] + d->mb_qpc1[a] + 1) >> 1;
                filter_edge(dir ? U + e * 4 * CW : U + e * 4, dir ? CW : 1, dir ? 1 : CW, 8, bsv[le], q0, ao, bo, 1);
                filter_edge(dir ? V + e * 4 * CW : V + e * 4, dir ? CW : 1, dir ? 1 : CW, 8, bsv[le], q1, ao, bo, 1);
            }
        }
    }
}

/* ---------- опорные кадры ---------- */
static int max_frame_num(struct h264 *d) { return 1 << d->s->log2_max_frame_num; }
static void sort_frames(struct h264_frame **a, int n, int key, int desc)
{
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) {
        int ki = key == 0 ? a[i]->frame_num_wrap : key == 1 ? a[i]->long_idx : a[i]->poc;
        int kj = key == 0 ? a[j]->frame_num_wrap : key == 1 ? a[j]->long_idx : a[j]->poc;
        if (desc ? kj > ki : kj < ki) { struct h264_frame *x = a[i]; a[i] = a[j]; a[j] = x; }
    }
}
static void build_lists(struct h264 *d)
{
    struct h264_frame *st[H264_MAX_FRAMES], *lt[H264_MAX_FRAMES];
    int ns = 0, nl = 0, mf = max_frame_num(d);
    for (int i = 0; i < H264_MAX_FRAMES; i++) {
        struct h264_frame *f = &d->fr[i];
        if (f == d->cur) continue;
        if (f->ref == 1) { f->frame_num_wrap = f->frame_num > d->sl.frame_num ? f->frame_num - mf : f->frame_num; st[ns++] = f; }
        else if (f->ref == 2) lt[nl++] = f;
    }
    sort_frames(lt, nl, 1, 0);
    for (int l = 0; l < 2; l++) {
        struct h264_frame **L = d->sl.list[l];
        int n = 0;
        if (d->sl.type == 0) {
            sort_frames(st, ns, 0, 1);
            for (int i = 0; i < ns; i++) L[n++] = st[i];
        } else {
            struct h264_frame *before[H264_MAX_FRAMES], *after[H264_MAX_FRAMES];
            int nb = 0, na = 0;
            for (int i = 0; i < ns; i++) { if (st[i]->poc < d->cur->poc) before[nb++] = st[i]; else after[na++] = st[i]; }
            sort_frames(before, nb, 2, 1); sort_frames(after, na, 2, 0);
            if (l == 0) { for (int i = 0; i < nb; i++) L[n++] = before[i]; for (int i = 0; i < na; i++) L[n++] = after[i]; }
            else { for (int i = 0; i < na; i++) L[n++] = after[i]; for (int i = 0; i < nb; i++) L[n++] = before[i]; }
        }
        for (int i = 0; i < nl && n < 32; i++) L[n++] = lt[i];
        if (l == 1 && n > 1) {                         /* список 1 совпал со списком 0 — поменять первые два */
            int same = 1;
            for (int i = 0; i < n; i++) if (L[i] != d->sl.list[0][i]) { same = 0; break; }
            if (same) { struct h264_frame *x = L[0]; L[0] = L[1]; L[1] = x; }
        }
        for (int i = n; i < 33; i++) L[i] = n ? L[0] : 0;
        if (d->sl.type == 0) break;
    }
}
static int modify_list(struct h264 *d, struct bits *b, int li)
{
    if (!get1(b)) return 0;
    int mf = max_frame_num(d), pred = d->sl.frame_num, idx = 0, nact = d->sl.num_ref[li];
    struct h264_frame **L = d->sl.list[li];
    for (int guard = 0; guard < 64; guard++) {
        int op = ue(b);
        if (op == 3) return 0;
        struct h264_frame *pic = 0;
        if (op == 0 || op == 1) {
            int diff = ue(b) + 1;
            int nowrap = op == 0 ? pred - diff : pred + diff;
            if (nowrap < 0) nowrap += mf;
            if (nowrap >= mf) nowrap -= mf;
            pred = nowrap;
            int pn = nowrap > d->sl.frame_num ? nowrap - mf : nowrap;
            for (int i = 0; i < H264_MAX_FRAMES; i++) {
                struct h264_frame *f = &d->fr[i];
                if (f != d->cur && f->ref == 1 && (f->frame_num > d->sl.frame_num ? f->frame_num - mf : f->frame_num) == pn) pic = f;
            }
        } else if (op == 2) {
            int lp = ue(b);
            for (int i = 0; i < H264_MAX_FRAMES; i++) if (&d->fr[i] != d->cur && d->fr[i].ref == 2 && d->fr[i].long_idx == lp) pic = &d->fr[i];
        } else { d->err = "bad list op"; return -1; }
        if (!pic || idx >= 32) continue;
        for (int c = nact; c > idx; c--) L[c] = L[c - 1];
        L[idx++] = pic;
        int n = idx;
        for (int c = idx; c <= nact; c++) if (L[c] != pic) L[n++] = L[c];
    }
    return 0;
}

static void mark_refs(struct h264 *d)
{
    struct h264_frame *c = d->cur;
    int mf = max_frame_num(d);
    if (d->sl.idr) {
        for (int i = 0; i < H264_MAX_FRAMES; i++) if (&d->fr[i] != c) d->fr[i].ref = 0;
        if (d->sl.long_term_ref) { c->ref = 2; c->long_idx = 0; d->max_long_idx = 0; }
        else { c->ref = 1; d->max_long_idx = -1; }
        return;
    }
    int cur_long = 0;
    if (d->sl.adaptive) {
        for (int k = 0; k < d->sl.n_mmco; k++) {
            int op = d->sl.mmco[k][0], v1 = d->sl.mmco[k][1], v2 = d->sl.mmco[k][2];
            if (op == 1 || op == 3) {
                int pn = d->sl.frame_num - (v1 + 1);
                for (int i = 0; i < H264_MAX_FRAMES; i++) {
                    struct h264_frame *f = &d->fr[i];
                    if (f == c || f->ref != 1) continue;
                    int w = f->frame_num > d->sl.frame_num ? f->frame_num - mf : f->frame_num;
                    if (w != pn) continue;
                    if (op == 1) f->ref = 0;
                    else {
                        for (int j = 0; j < H264_MAX_FRAMES; j++) if (d->fr[j].ref == 2 && d->fr[j].long_idx == v2) d->fr[j].ref = 0;
                        f->ref = 2; f->long_idx = v2;
                    }
                }
            } else if (op == 2) {
                for (int i = 0; i < H264_MAX_FRAMES; i++) if (&d->fr[i] != c && d->fr[i].ref == 2 && d->fr[i].long_idx == v1) d->fr[i].ref = 0;
            } else if (op == 4) {
                d->max_long_idx = v1 - 1;
                for (int i = 0; i < H264_MAX_FRAMES; i++) if (d->fr[i].ref == 2 && d->fr[i].long_idx > d->max_long_idx) d->fr[i].ref = 0;
            } else if (op == 5) {
                for (int i = 0; i < H264_MAX_FRAMES; i++) if (&d->fr[i] != c) d->fr[i].ref = 0;
                d->max_long_idx = -1;
            } else if (op == 6) {
                for (int j = 0; j < H264_MAX_FRAMES; j++) if (&d->fr[j] != c && d->fr[j].ref == 2 && d->fr[j].long_idx == v1) d->fr[j].ref = 0;
                c->ref = 2; c->long_idx = v1; cur_long = 1;
            }
        }
    } else {
        int ns = 0, nl = 0;
        for (int i = 0; i < H264_MAX_FRAMES; i++) { if (&d->fr[i] == c) continue; ns += d->fr[i].ref == 1; nl += d->fr[i].ref == 2; }
        int maxr = d->s->max_num_ref_frames ? d->s->max_num_ref_frames : 1;
        if (ns + nl >= maxr && ns > 0) {
            struct h264_frame *old = 0; int ow = 0;
            for (int i = 0; i < H264_MAX_FRAMES; i++) {
                struct h264_frame *f = &d->fr[i];
                if (f == c || f->ref != 1) continue;
                int w = f->frame_num > d->sl.frame_num ? f->frame_num - mf : f->frame_num;
                if (!old || w < ow) { old = f; ow = w; }
            }
            if (old) old->ref = 0;
        }
    }
    if (!cur_long) c->ref = 1;
}

static void compute_poc(struct h264 *d)
{
    struct h264_sps *s = d->s;
    struct slice *sl = &d->sl;
    int poc = 0;
    if (s->poc_type == 0) {
        if (sl->idr) { d->prev_poc_msb = 0; d->prev_poc_lsb = 0; }
        int maxl = 1 << s->log2_max_poc_lsb, msb;
        if (sl->poc_lsb < d->prev_poc_lsb && d->prev_poc_lsb - sl->poc_lsb >= maxl / 2) msb = d->prev_poc_msb + maxl;
        else if (sl->poc_lsb > d->prev_poc_lsb && sl->poc_lsb - d->prev_poc_lsb > maxl / 2) msb = d->prev_poc_msb - maxl;
        else msb = d->prev_poc_msb;
        int top = msb + sl->poc_lsb, bot = top + sl->delta_poc_bottom;
        poc = top < bot ? top : bot;
        d->cur->poc = poc;
        if (sl->nal_ref) { d->prev_poc_msb = msb; d->prev_poc_lsb = sl->poc_lsb; }
    } else {
        int mf = max_frame_num(d), off;
        if (sl->idr) off = 0;
        else if (d->prev_frame_num > sl->frame_num) off = d->prev_frame_num_off + mf;
        else off = d->prev_frame_num_off;
        if (s->poc_type == 2) poc = sl->idr ? 0 : !sl->nal_ref ? 2 * (off + sl->frame_num) - 1 : 2 * (off + sl->frame_num);
        else {
            int absn = s->num_ref_frames_in_poc_cycle ? off + sl->frame_num : 0;
            if (!sl->nal_ref && absn > 0) absn--;
            int exp = 0, delta_cycle = 0;
            for (int i = 0; i < s->num_ref_frames_in_poc_cycle; i++) delta_cycle += s->offset_for_ref_frame[i];
            if (absn > 0) {
                int cyc = (absn - 1) / s->num_ref_frames_in_poc_cycle, inc = (absn - 1) % s->num_ref_frames_in_poc_cycle;
                exp = cyc * delta_cycle;
                for (int i = 0; i <= inc; i++) exp += s->offset_for_ref_frame[i];
            }
            if (!sl->nal_ref) exp += s->offset_for_non_ref_pic;
            int top = exp + sl->delta_poc[0], bot = top + s->offset_for_top_to_bottom + sl->delta_poc[1];
            poc = top < bot ? top : bot;
        }
        d->cur->poc = poc;
        d->prev_frame_num_off = off;
    }
    d->prev_frame_num = sl->frame_num;
}

static void finish_picture(struct h264 *d)
{
    if (!d->pic_started) return;
    d->pic_started = 0;
    deblock(d);
    struct h264_frame *c = d->cur;
    for (int l = 0; l < 2; l++) {
        if (d->bpm == 16) { memcpy(c->mv[l], d->mv[l], d->nmb * 64); memcpy(c->refi[l], d->ref[l], d->nmb * 16); memcpy(c->rid[l], d->rid[l], d->nmb * 32); }
        else for (int a = 0; a < d->nmb; a++)            /* только угловые блоки */
            for (int q = 0; q < 4; q++) {
                int cb = q == 0 ? 0 : q == 1 ? 3 : q == 2 ? 12 : 15, ci = a * 4 + q;
                c->mv[l][ci * 2] = d->mv[l][a][cb][0]; c->mv[l][ci * 2 + 1] = d->mv[l][a][cb][1];
                c->refi[l][ci] = d->ref[l][a][cb]; c->rid[l][ci] = d->rid[l][a][cb];
            }
    }
    for (int a = 0; a < d->nmb; a++) c->intra[a] = IS_INTRA(d->mb_type[a]);
    if (d->sl.idr || d->sl.mmco5) while (waiting(d)) output_one(d);
    if (d->sl.nal_ref) mark_refs(d);
    if (d->sl.mmco5) {
        c->frame_num = 0; c->poc = 0;
        d->prev_poc_msb = 0; d->prev_poc_lsb = 0; d->prev_frame_num_off = 0; d->prev_frame_num = 0;
    }
    c->used = 0;
    c->wait_out = 1;
    while (waiting(d) > d->s->reorder) output_one(d);
    d->cur = 0;
}

void h264_flush(struct h264 *d)
{
    finish_picture(d);
    while (waiting(d)) output_one(d);
}

/* ---------- срез ---------- */
COLD static int slice(struct h264 *d, struct bits *b, int nal_type, int nal_ref)
{
    struct slice t;
    memset(&t, 0, sizeof(t));
    t.first_mb = uem(b, MAXW_MB * MAXH_MB);
    int st = ue(b) % 5;
    if (st == 3) st = 0;
    if (st == 4) { d->err = "SI slices"; return -1; }
    t.type = st;
    t.pps_id = uem(b, 255);
    if (t.pps_id >= 256 || !d->pps[t.pps_id].ok) { d->err = "no PPS"; return -1; }
    struct h264_pps *p = &d->pps[t.pps_id];
    struct h264_sps *s = &d->sps[p->sps_id];
    if (!s->ok) { d->err = "no SPS"; return -1; }
    t.idr = nal_type == 5; t.nal_ref = nal_ref;
    t.frame_num = getb(b, s->log2_max_frame_num);
    if (t.idr) t.idr_id = ue(b);
    if (s->poc_type == 0) { t.poc_lsb = getb(b, s->log2_max_poc_lsb); if (p->bottom_field_pic_order) t.delta_poc_bottom = se(b); }
    if (s->poc_type == 1 && !s->delta_pic_order_always_zero) { t.delta_poc[0] = se(b); if (p->bottom_field_pic_order) t.delta_poc[1] = se(b); }
    if (p->redundant_pic_cnt && ue(b)) return 0;

    if (t.first_mb == 0 || !d->pic_started) {
        finish_picture(d);
        d->s = s; d->p = p;
        if (setup_size(d) < 0) return -1;
        d->cur = new_frame(d);
        if (!d->cur) {
            output_one(d);
            d->cur = new_frame(d);
            if (!d->cur) return -1;
        }
        d->cur->frame_num = t.frame_num;
        d->pic_started = 1;
        d->slice_num = 0;
        memset(d->mb_slice, 0, d->nmb * 2);
        d->sl = t;
        compute_poc(d);
    } else d->slice_num++;
    d->s = s; d->p = p;

    struct slice *sl = &d->sl;
    sl->type = st; sl->first_mb = t.first_mb;
    if (st == 1) sl->direct_spatial = get1(b);
    sl->num_ref[0] = p->num_ref_idx_l0; sl->num_ref[1] = p->num_ref_idx_l1;
    if (st == 0 || st == 1) {
        if (get1(b)) { sl->num_ref[0] = uem(b, 32) + 1; if (st == 1) sl->num_ref[1] = uem(b, 32) + 1; }
        if (sl->num_ref[0] > 32 || sl->num_ref[1] > 32) { d->err = "too many refs"; return -1; }
    }
    sl->frame_num = t.frame_num;
    if (st != 2) {
        build_lists(d);
        if (modify_list(d, b, 0) < 0) return -1;
        if (st == 1 && modify_list(d, b, 1) < 0) return -1;
    }
    sl->wmode = 0;
    if ((p->weighted_pred && st == 0) || (p->weighted_bipred == 1 && st == 1)) {
        sl->wmode = 1;
        sl->wt.llog = uem(b, 7); sl->wt.clog = uem(b, 7);
        if (sl->wt.llog > 7 || sl->wt.clog > 7) { d->err = "bad weights"; return -1; }
        for (int l = 0; l < (st == 1 ? 2 : 1); l++)
            for (int i = 0; i < sl->num_ref[l]; i++) {
                sl->wt.w[l][i][0] = 1 << sl->wt.llog; sl->wt.o[l][i][0] = 0;
                sl->wt.w[l][i][1] = sl->wt.w[l][i][2] = 1 << sl->wt.clog; sl->wt.o[l][i][1] = sl->wt.o[l][i][2] = 0;
                if (get1(b)) { sl->wt.w[l][i][0] = se(b); sl->wt.o[l][i][0] = se(b); }
                if (get1(b)) for (int c = 1; c < 3; c++) { sl->wt.w[l][i][c] = se(b); sl->wt.o[l][i][c] = se(b); }
            }
    } else if (p->weighted_bipred == 2 && st == 1) sl->wmode = 2;
    if (nal_ref) {
        if (t.idr) { get1(b); sl->long_term_ref = get1(b); sl->adaptive = 0; }
        else if ((sl->adaptive = get1(b))) {
            int n = 0;
            for (;;) {
                int op = ue(b);
                if (op == 0 || n >= 66) break;
                int v1 = 0, v2 = 0;
                if (op == 1 || op == 2 || op == 3 || op == 4 || op == 6) v1 = ue(b);
                if (op == 3) v2 = ue(b);
                if (op == 5) sl->mmco5 = 1;
                sl->mmco[n][0] = op; sl->mmco[n][1] = v1; sl->mmco[n][2] = v2; n++;
            }
            sl->n_mmco = n;
        }
    }
    if (p->cabac && st != 2) { sl->cabac_idc = uem(b, 2); if (sl->cabac_idc > 2) { d->err = "bad cabac_init_idc"; return -1; } }
    int qp = p->init_qp + se(b);
    if (qp < 0 || qp > 51) { d->err = "bad slice qp"; return -1; }
    sl->dis_deblock = 0; sl->alpha_off = sl->beta_off = 0;
    if (p->deblock_ctl) {
        sl->dis_deblock = uem(b, 2);
        if (sl->dis_deblock != 1) { sl->alpha_off = se(b) * 2; sl->beta_off = se(b) * 2; }
    }
    DBG("slice type %d first %d frame_num %d poc %d qp %d refs %d/%d cabac %d ds %d wm %d\n", st, t.first_mb, t.frame_num, d->cur->poc, qp, sl->num_ref[0], sl->num_ref[1], p->cabac, sl->direct_spatial, sl->wmode);
    d->last_dqp = 0;
    d->use_cabac = p->cabac;

    int addr = t.first_mb;
    if (addr >= d->nmb) { d->err = "bad first_mb"; return -1; }
    if (p->cabac) {
        int pos = (b->pos + 7) >> 3;                    /* cabac_alignment_one_bit */
        cab_init_ctx(&d->cab, st == 2 ? 0 : 1 + sl->cabac_idc, qp);
        cab_start(&d->cab, b->p + pos, b->p + (b->size >> 3));
        for (;;) {
            if (st != 2) {
                struct mbctx tmp;
                tmp.addr = addr; tmp.x = addr % d->mbw; tmp.y = addr / d->mbw;
                d->mb_slice[addr] = d->slice_num + 1;
                tmp.avA = tmp.x > 0 && mb_avail(d, addr - 1);
                tmp.avB = tmp.y > 0 && mb_avail(d, addr - d->mbw);
                if (cab_skip(d, &tmp)) {
                    skip_mb(d, addr, qp);
                    addr++;
                    if (addr >= d->nmb || cab_term(&d->cab)) break;
                    continue;
                }
            }
            if (decode_mb(d, b, addr, &qp) < 0) return -1;
            addr++;
            if (addr >= d->nmb || cab_term(&d->cab)) break;
        }
        return 0;
    }
    for (;;) {
        if (st != 2) {
            int run = uem(b, MAXW_MB * MAXH_MB);
            while (run-- > 0 && addr < d->nmb) skip_mb(d, addr++, qp);
            if (addr >= d->nmb || !more_rbsp(b)) break;
        }
        if (decode_mb(d, b, addr, &qp) < 0) return -1;
        addr++;
        if (addr >= d->nmb || !more_rbsp(b)) break;
    }
    return 0;
}

COLD int h264_nal(struct h264 *d, const hu8 *nal, int len)
{
    if (len < 1) return 0;
    int type = nal[0] & 31, ref = (nal[0] >> 5) & 3;
    if (type != 1 && type != 5 && type != 7 && type != 8) return 0;
    if (len > (int)sizeof(d->rbsp) - 8) { d->err = "NAL too big"; return -1; }
    int n = 0, zeros = 0;
    for (int i = 1; i < len; i++) {
        if (zeros >= 2 && nal[i] == 3) { zeros = 0; continue; }
        d->rbsp[n++] = nal[i];
        zeros = nal[i] ? 0 : zeros + 1;
    }
    memset(d->rbsp + n, 0, 8);
    struct bits b = { d->rbsp, 0, n * 8, 0 };
    int last = n - 1;
    while (last >= 0 && !d->rbsp[last]) last--;
    if (last < 0) return 0;
    int bit = 0;
    while (!((d->rbsp[last] >> bit) & 1)) bit++;
    b.stop = last * 8 + 7 - bit;
    d->err = 0;
    if (type == 7) return parse_sps(d, &b);
    if (type == 8) return parse_pps(d, &b);
    return slice(d, &b, type, ref);
}

void h264_size(struct h264 *d, int *w, int *h, int *stride, int *cx, int *cy)
{
    struct h264_sps *s = d->s;
    if (!s) { *w = *h = *stride = *cx = *cy = 0; return; }
    *w = s->mbw * 16 - s->crop_l - s->crop_r; *h = s->mbh * 16 - s->crop_t - s->crop_b;
    *stride = d->stride; *cx = s->crop_l; *cy = s->crop_t;
}

int h264_mem_used(struct h264 *d) { return d->mused + d->mused2; }
int h264_oom(struct h264 *d) { return d->oom; }
