/* enctest — проверка кодировщика H.264 на Mac: синтетические кадры -> out.mp4 и rec.yuv
   (то, что должен показать любой декодер). Потом: refdec out.mp4 ref.yuv; cmp rec.yuv ref.yuv */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../h264enc.h"
int main(int argc, char **argv)
{
    int W = argc > 1 ? atoi(argv[1]) : 640, H = argc > 2 ? atoi(argv[2]) : 360, N = argc > 3 ? atoi(argv[3]) : 30, QP = argc > 4 ? atoi(argv[4]) : 26;
    struct h264e e;
    static unsigned char mem[16 << 20];
    if (h264e_init(&e, W, H, QP, mem, sizeof(mem))) { puts("init"); return 1; }
    int st = e.stride, sh = e.mbh * 16;
    unsigned char *y = calloc(st * sh, 1), *u = calloc(st * sh / 4, 1), *v = calloc(st * sh / 4, 1);
    unsigned char *py = calloc(st * sh, 1);
    unsigned char *out = malloc(64 << 20), *chg = malloc(e.mbw * e.mbh);
    unsigned sizes[1000], durs[1000], syncs[100]; int ns = 0;
    unsigned char sps[64], pps[64];
    int sl = h264e_sps(&e, sps, 64) - 4, pl = h264e_pps(&e, pps, 64) - 4;
    unsigned pos = MP4_HEAD;
    FILE *rf = fopen("rec.yuv", "wb");
    srand(1);
    for (int f = 0; f < N; f++) {
        for (int j = 0; j < sh; j++) for (int i = 0; i < st; i++) {
            int val = 40 + (i * 100 / st) + (j * 60 / sh);
            if (((i / 7 + j / 11) % 9) == 0 && j > 40 && j < 200) val = 230;            /* "текст" */
            if (i > 100 + f * 8 && i < 180 + f * 8 && j > 150 && j < 230) val = (i * 13 + j * 7 + f) & 255;   /* едущий шумный прямоугольник */
            if (f > 5 && i > 400 && i < 420 && j > 20 && j < 300) val = 10;
            y[j * st + i] = val;
        }
        for (int j = 0; j < sh / 2; j++) for (int i = 0; i < st / 2; i++) { u[j * st / 2 + i] = 128 + ((i + f * 4) % 60) - 30; v[j * st / 2 + i] = 100 + (j % 50); }
        for (int mb = 0; mb < e.mbw * e.mbh; mb++) {
            int mx = mb % e.mbw, my = mb / e.mbw, d = 0;
            for (int j = 0; j < 16 && !d; j++) d = memcmp(y + (my * 16 + j) * st + mx * 16, py + (my * 16 + j) * st + mx * 16, 16);
            chg[mb] = d || (f % 3 == 0);                 /* цвет тоже меняется: каждые 3 кадра — всё */
        }
        memcpy(py, y, st * sh);
        int idr = f % 10 == 0;
        int n = h264e_frame(&e, y, u, v, chg, idr, out + pos, (64 << 20) - pos - 100000);
        if (n < 0) { printf("frame %d: overflow\n", f); return 1; }
        sizes[f] = n; durs[f] = 100; pos += n;
        if (idr) syncs[ns++] = f + 1;
        for (int j = 0; j < H; j++) fwrite(e.y + j * st, 1, W, rf);
        for (int j = 0; j < H / 2; j++) fwrite(e.u + j * st / 2, 1, W / 2, rf);
        for (int j = 0; j < H / 2; j++) fwrite(e.v + j * st / 2, 1, W / 2, rf);
        printf("frame %d: %d bytes%s\n", f, n, idr ? " (IDR)" : "");
    }
    fclose(rf);
    int total = mp4_write(out, 64 << 20, pos - MP4_HEAD, W, H, sps + 4, sl, pps + 4, pl, sizes, durs, N, syncs, ns);
    FILE *o = fopen("out.mp4", "wb"); fwrite(out, 1, total, o); fclose(o);
    printf("out.mp4: %d bytes\n", total);
    return 0;
}
