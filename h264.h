/* h264.h — свой декодер видео H.264 (AVC) для Runix.
   Ничего чужого: только стандарт ITU-T H.264. Пишется отдельно от ядра,
   чтобы проверять его на Mac (tools/video) бит в бит против macOS. */
#ifndef H264_H
#define H264_H

typedef unsigned char  hu8;
typedef signed short   hs16;
typedef unsigned short hu16;
typedef int            hs32;
typedef unsigned int   hu32;

#define H264_MAX_REFS 16
#define H264_MAX_FRAMES 18          /* кадры в памяти: опорные + текущий + ждущие показа */

struct h264_frame {
    hu8 *y, *u, *v;                  /* плоскости 4:2:0, ширина строк = ширина в МБ * 16 (и *8) */
    int used;                        /* занят: 1 */
    int ref;                         /* 0 нет, 1 короткая ссылка, 2 длинная */
    int frame_num, frame_num_wrap, long_idx;
    int poc;
    int wait_out;                    /* ещё не показан */
    hs16 *mv[2];                     /* векторы по блокам 4x4, списки 0 и 1 (для B direct) */
    signed char *refi[2];            /* номер ссылки по блокам 4x4 (-1 — нет) */
    hs16 *rid[2];                    /* на какой кадр (id) ссылался блок */
    hu8 *intra;                      /* макроблок внутри-кадровый */
    int id;
};

struct h264_sps {
    int ok, profile, level, chroma_format, bit_depth;
    int scaling_present; hu8 sl4[6][16], sl8[6][64];
    int log2_max_frame_num, poc_type, log2_max_poc_lsb;
    int delta_pic_order_always_zero, offset_for_non_ref_pic, offset_for_top_to_bottom, num_ref_frames_in_poc_cycle;
    int offset_for_ref_frame[256];
    int max_num_ref_frames, mbw, mbh, frame_mbs_only, mbaff, direct_8x8;
    int crop_l, crop_r, crop_t, crop_b;
    int reorder, max_dec_buf;        /* сколько кадров может идти не по порядку, размер буфера (VUI) */
};

struct h264_pps {
    int ok, sps_id, cabac, bottom_field_pic_order, num_ref_idx_l0, num_ref_idx_l1;
    int weighted_pred, weighted_bipred, init_qp, init_qs, cqp_off, cqp_off2;
    int deblock_ctl, constrained_intra, redundant_pic_cnt, transform_8x8;
    int scaling_present; hu8 sl4[6][16], sl8[6][64];
    int slice_groups;
};

struct h264;
/* Память — один кусок, который даёт вызывающий (в Runix — фиксированная область RAM) */
struct h264 *h264_open(void *mem, int size);
/* Один NAL-блок (без префикса длины / стартового кода). Возвращает <0 при ошибке */
int  h264_nal(struct h264 *d, const hu8 *nal, int len);
/* Конец потока: отдать оставшиеся кадры */
void h264_flush(struct h264 *d);
/* Готовый кадр для показа (по порядку показа); 0 — нет. После показа — h264_done(). */
struct h264_frame *h264_out(struct h264 *d);
void h264_done(struct h264 *d, struct h264_frame *f);
/* Размеры: видимые (с обрезкой) и полные строки */
void h264_size(struct h264 *d, int *w, int *h, int *stride, int *crop_x, int *crop_y);
const char *h264_error(struct h264 *d);
int h264_mem_used(struct h264 *d);       /* сколько памяти занято */
int h264_oom(struct h264 *d);            /* 1 — кадр не поместился в память */
void h264_add_mem(struct h264 *d, void *mem, int size);   /* ещё кусок памяти (до первого кадра) */
int h264_peek_size(struct h264 *d, int *w, int *h);       /* размер кадра из SPS */

#endif
