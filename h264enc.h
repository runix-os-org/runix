/* h264enc.h — свой кодировщик H.264 (Baseline, CAVLC) и упаковка в MP4 — для записи экрана */
#ifndef H264ENC_H
#define H264ENC_H
struct h264e {
    int w, h, mbw, mbh, stride, qp;
    unsigned char *y, *u, *v;            /* восстановленный кадр (как у декодера) */
    unsigned char *nzy, *nzc[2];         /* число коэффициентов в блоках 4x4 (для выбора таблиц) */
    int frame_num, idr_id, frames;
    int inter;                           /* (4.1) 1 — P-макроблоки с движением (видеоредактор) */
    unsigned char *ry, *ru, *rv;         /* прошлый кадр (опорный) */
    short *mvs; signed char *mbref;      /* вектор каждого макроблока (четверти пикселя) и 0 — с движением, -1 — внутренний */
    int stat_skip, stat_inter, stat_intra;
};
/* mem: stride*h16*1.5 + немного. 0 — получилось */
int h264e_init(struct h264e *e, int w, int h, int qp, void *mem, unsigned memsize);
/* (4.1) включить поиск движения: память под опорный кадр и векторы (stride*h16*1.5 + 5 байт на макроблок) */
int h264e_inter(struct h264e *e, void *mem, unsigned memsize);
/* SPS, PPS, кадр: NAL с длиной в 4 байта спереди; возвращают размер вместе с длиной или -1 */
int h264e_sps(struct h264e *e, unsigned char *out, int max);
int h264e_pps(struct h264e *e, unsigned char *out, int max);
int h264e_frame(struct h264e *e, const unsigned char *y, const unsigned char *u, const unsigned char *v,
                const unsigned char *changed, int idr, unsigned char *out, int max);
#define MP4_HEAD 40                      /* ftyp (32) + заголовок mdat (8): кадры кладутся сразу после */
int mp4_write(unsigned char *out, unsigned max, unsigned data_len, int w, int h,
              const unsigned char *sps, int sps_len, const unsigned char *pps, int pps_len,
              const unsigned *sizes, const unsigned *durs, int n, const unsigned *syncs, int nsync);
#endif
