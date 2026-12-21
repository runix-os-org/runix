/* aac.h — свой декодер звука AAC-LC (звук в роликах MP4) для Runix */
#ifndef AAC_H
#define AAC_H
struct aac {
    int ok, rate, chans, sfi, aot;
    float overlap[2][1024];
    int prev_shape[2];
    const char *err;
};
/* cfg — AudioSpecificConfig из MP4 (esds). 0 — получилось */
int aac_init(struct aac *a, const unsigned char *cfg, int len);
/* один кадр AAC -> 1024 пары (левый, правый) 16 бит; возвращает число пар или <0 */
int aac_decode(struct aac *a, const unsigned char *frame, int len, short *out);
#endif
