/* aac.h — свой декодер звука AAC-LC (звук в роликах MP4) для Runix */
#ifndef AAC_H
#define AAC_H
struct aac {
    int ok, rate, chans, sfi, aot;
    const char *err;
#if !__STDC_HOSTED__ && !defined(IN_BOX) && (defined(__x86_64__) || defined(__i386__))
    unsigned char cfg[64]; int cfg_len;                /* (4.7) в ядре: само состояние — в коробке (box.c) */
#else
    float overlap[2][1024];
    int prev_shape[2];
#endif
};
/* cfg — AudioSpecificConfig из MP4 (esds). 0 — получилось */
int aac_init(struct aac *a, const unsigned char *cfg, int len);
/* один кадр AAC -> 1024 пары (левый, правый) 16 бит; возвращает число пар или <0 */
int aac_decode(struct aac *a, const unsigned char *frame, int len, short *out);
#endif
