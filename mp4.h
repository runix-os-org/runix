/* mp4.h — разбор контейнера MP4 / MOV (ISO BMFF) для Runix: где лежат кадры видео и звука */
#ifndef MP4_H
#define MP4_H
struct mp4_track {
    int kind;                         /* 'v' видео, 'a' звук, 0 — нет */
    unsigned timescale, duration;
    int width, height;                /* видео */
    int channels, rate;               /* звук */
    unsigned char codec[5];           /* "avc1", "mp4a", ... */
    unsigned char cfg[512]; int cfg_len;   /* avcC или AudioSpecificConfig */
    int nal_len;                      /* размер длины NAL (обычно 4) */
    unsigned id;                      /* номер дорожки (tkhd): им подписаны фрагменты */
    unsigned trex_dur, trex_size, trex_flags;   /* значения по умолчанию для фрагментов (mvex/trex) */
    unsigned frag_dur;                /* длительность кадра во фрагментах (единицы timescale) */
    int cap;                          /* фрагменты: сколько мест в таблицах (размер 0 — кадр ещё не известен) */
    unsigned frag_first;              /* (при разборе moof) куда следующий кадр */
    int n;                            /* число кадров (сэмплов) */
    unsigned *off, *size, *dts; int *cts;  /* для каждого сэмпла */
    unsigned char *key;               /* ключевой кадр */
};
struct mp4 { struct mp4_track v, a; const char *err; void *mem; unsigned memsize; };   /* mem — где таблицы (mp4_frag_tables в ядре, box.c) */
/* buf — весь moov (или весь файл); mem — память под таблицы */
int mp4_parse(struct mp4 *m, const unsigned char *buf, unsigned len, void *mem, unsigned memsize);
/* Фрагментированный MP4 (HLS, PeerTube): таблицы на cap кадров, пока пустые (размер 0) */
int mp4_frag_tables(struct mp4 *m, int vcap, int acap, void *mem, unsigned memsize);
/* Разобрать moof (лежит в файле по смещению moof_off): кадры — на свои места по времени (tfdt).
   0 — получилось */
int mp4_parse_moof(struct mp4 *m, const unsigned char *moof, unsigned len, unsigned moof_off);
/* Найти в начале файла место и размер moov (чтобы скачать только его). 0 — не найден в этих байтах */
int mp4_find_moov(const unsigned char *buf, unsigned len, unsigned *off, unsigned *size);
#endif
