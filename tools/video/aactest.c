/* aactest — проверка AAC на Mac: 1) IMDCT против прямой формулы; 2) звук MP4 против эталона macOS (сигнал/шум) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../aac.c"
#include "../../mp4.h"
int main(int argc, char **argv)
{
    tables();
    extern int aac_dbg_notns; aac_dbg_notns = getenv("NOTNS") != 0;
    for (int n = 256; n <= 2048; n *= 8) {             /* IMDCT */
        static float in[1024], out[2048];
        for (int k = 0; k < n / 2; k++) in[k] = (float)((k * 7919) % 200 - 100) / 10;
        imdct(in, out, n);
        double maxd = 0, maxv = 0, ratio = 0, so = 0, ss = 0; static double ref[2048];
        for (int i = 0; i < n; i++) {
            double t = 0, n0 = (n / 2 + 1) / 2.0;
            for (int k = 0; k < n / 2; k++) t += in[k] * cos(2 * M_PI / n * (i + n0) * (k + 0.5));
            ref[i] = t; so += out[i] * t; ss += t * t; if (fabs(t) > maxv) maxv = fabs(t);
        }
        ratio = so / ss;
        for (int i = 0; i < n; i++) maxd = fmax(maxd, fabs(out[i] / ratio - ref[i]));
        printf("imdct %d: ratio %.6f, max diff %.6f of %.1f\n", n, ratio, maxd, maxv);
    }
    if (argc < 2) return 0;
    FILE *f = fopen(argv[1], "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *buf = malloc(n); fread(buf, 1, n, f); fclose(f);
    static unsigned char tab[8 << 20];
    struct mp4 m;
    if (mp4_parse(&m, buf, n, tab, sizeof(tab)) < 0 || m.a.kind != 'a') { printf("no audio\n"); return 1; }
    struct aac a;
    if (aac_init(&a, m.a.cfg, m.a.cfg_len) < 0) { printf("init: %s\n", a.err); return 1; }
    printf("aac %d Hz %d ch, %d frames\n", a.rate, a.chans, m.a.n);
    short *pcm = malloc(m.a.n * 1024 * 4 + 16);
    int total = 0;
    static int seqs[100000], tnss[100000], pul[100000], mq[100000], shp[100000]; extern int aac_dbg_pulse, aac_dbg_maxq, aac_dbg_shape[2], aac_dbg_pns, aac_dbg_is; static int pn[100000], is_[100000];
    for (int i = 0; i < m.a.n; i++) {
        int r = aac_decode(&a, buf + m.a.off[i], m.a.size[i], pcm + total * 2);
        pul[i] = aac_dbg_pulse; mq[i] = aac_dbg_maxq; shp[i] = aac_dbg_shape[0]; pn[i] = aac_dbg_pns; is_[i] = aac_dbg_is; aac_dbg_pulse = aac_dbg_maxq = aac_dbg_pns = aac_dbg_is = 0;
        seqs[i] = aac_dbg_seq[0] * 10 + aac_dbg_seq[1]; tnss[i] = aac_dbg_tns[0] * 10 + aac_dbg_tns[1];
        if (r < 0) { printf("frame %d: %s\n", i, a.err); return 1; }
        total += r;
    }
    if (argc > 3) { FILE *o = fopen(argv[3], "wb"); fwrite(pcm, 4, total, o); fclose(o); }
    FILE *rf = fopen(argv[2], "rb"); fseek(rf, 0, SEEK_END); long rsz = ftell(rf); fseek(rf, 0, SEEK_SET);
    unsigned char *rb = malloc(rsz); fread(rb, 1, rsz, rf); fclose(rf);
    short *ref = (short *)rb; long rn = rsz / 4; int rch = 2;
    if (!memcmp(rb, "RIFF", 4)) {                       /* WAV: найти fmt и data */
        for (long o = 12; o + 8 < rsz; ) {
            unsigned l = rb[o + 4] | rb[o + 5] << 8 | rb[o + 6] << 16 | rb[o + 7] << 24;
            if (!memcmp(rb + o, "fmt ", 4)) rch = rb[o + 10];
            if (!memcmp(rb + o, "data", 4)) { ref = (short *)(rb + o + 8); rn = l / (2 * rch); break; }
            o += 8 + l;
        }
    }
    if (rch == 1) { short *st = malloc(rn * 4); for (long i = 0; i < rn; i++) st[2 * i] = st[2 * i + 1] = ref[i]; ref = st; }
    printf("ref: %d ch, %ld samples\n", rch, rn);
    int best = 0; double bestsnr = -1e9;
    for (int d = 0; d <= 4096; d++) {                  /* задержка кодера: где совпадает лучше */
        double s = 0, e = 0;
        for (int i = 10000; i < 30000 && i + d < total && i < rn; i++)
            for (int c = 0; c < 2; c++) { double x = ref[i * 2 + c], y = pcm[(i + d) * 2 + c]; s += x * x; e += (x - y) * (x - y); }
        double snr = 10 * log10(s / (e + 1e-9));
        if (snr > bestsnr) { bestsnr = snr; best = d; }
    }
    double s = 0, e = 0; int maxd = 0;
    for (long i = 0; i < rn && i + best < total; i++)
        for (int c = 0; c < 2; c++) { int x = ref[i * 2 + c], y = pcm[(i + best) * 2 + c]; s += (double)x * x; e += (double)(x - y) * (x - y); if (abs(x - y) > maxd) maxd = abs(x - y); }
    for (int fr = 0, shown = 0; fr < m.a.n && shown < 40; fr++) {   /* кадры с ошибкой */
        double s2 = 0, e2 = 0;
        for (int i = fr * 1024 - best; i < fr * 1024 - best + 1024; i++) {
            if (i < 0 || i >= rn) continue;
            for (int c = 0; c < 2; c++) { double x = ref[i * 2 + c], y = pcm[(i + best) * 2 + c]; s2 += x * x; e2 += (x - y) * (x - y); }
        }
        double snr = 10 * log10((s2 + 1) / (e2 + 1));
        if (snr < 40) { printf("  frame %d: SNR %.1f, windows %02d, tns %02d pulse %d maxq %d shape %02d pns %d is %d\n", fr, snr, seqs[fr], tnss[fr], pul[fr], mq[fr], shp[fr], pn[fr], is_[fr]); shown++; }
    }
    printf("decoded %d samples, ref %ld, delay %d, SNR %.1f dB, max diff %d\n", total, rn, best, 10 * log10(s / (e + 1e-9)), maxd);
    return 0;
}
