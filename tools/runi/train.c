/* train.c — учит нейросеть Руни на data.txt (из gen.py), пишет ../../runi.net
   Сеть: RUNI_IN признаков -> H скрытых (ReLU) -> K желаний.
   (4.7) 5760 нейронов (просьба пользователя; было 360). Веса первого слоя — только -1, 0 и +1 (два бита), у каждого нейрона своя шкала
   (её забирает второй слой, int8). Вторая половина учёбы — уже с такими весами: сеть привыкает к округлению.
   Файл "RUN4" разбит на куски по ROWS признаков, каждый сжат отдельно: ядру не нужно место на всю сеть сразу.
   Учим с "забывчивостью" (dropout): часть признаков и нейронов случайно молчит — сеть не зубрит фразы.
   cc -O3 -march=native -ffast-math train.c -o train -lm && ./train   (потом pack.py) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../runi_feat.h"
#ifndef H
#define H 5760
#endif
#ifndef EPOCHS
#define EPOCHS 12
#endif
#define MAXN 120000
#ifndef ROWS
#define ROWS 32
#endif
#ifndef ZERO
#define ZERO 1.7f                 /* веса меньше ZERO * среднего — ноль: чем больше, тем меньше файл */
#endif
#ifndef RAW
#define RAW "runi.raw"
#endif
#ifndef LR
#define LR 0.008f
#endif
#ifndef OUT
#define OUT "../../runi2.net"
#endif
static int nf[MAXN], lab[MAXN], *feat[MAXN];
static float W1[RUNI_IN][H], V[RUNI_IN][H], b1[H], W2[64][H], b2[64], sc[H];
static int K, N;
static unsigned long long rs = 88172645463325252ULL;
static unsigned rn(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs >> 16; }
static float frand(void) { return (rn() & 0xFFFFFF) / 8388608.0f - 1; }

static float th[H];
static void scales(void)                                 /* порог нуля и шкала нейрона */
{
    static float m[H]; static int c[H];
    memset(m, 0, sizeof m);
    for (int i = 0; i < RUNI_IN; i++) for (int j = 0; j < H; j++) m[j] += fabsf(W1[i][j]);
    for (int j = 0; j < H; j++) { th[j] = ZERO * m[j] / RUNI_IN; sc[j] = 0; c[j] = 0; }
    for (int i = 0; i < RUNI_IN; i++) for (int j = 0; j < H; j++) if (fabsf(W1[i][j]) > th[j]) { sc[j] += fabsf(W1[i][j]); c[j]++; }
    for (int j = 0; j < H; j++) sc[j] = c[j] ? sc[j] / c[j] : 1e-6f;
}
static int q3(float w, int j) { return w > th[j] ? 1 : w < -th[j] ? -1 : 0; }
static void quant_row(int i) { for (int j = 0; j < H; j++) { float w = W1[i][j]; V[i][j] = w > th[j] ? sc[j] : w < -th[j] ? -sc[j] : 0; } }

int main(void)
{
    FILE *f = fopen("data.txt", "r");
    if (!f) { perror("data.txt"); return 1; }
    char line[512];
    while (N < MAXN && fgets(line, sizeof line, f)) {
        char *t = strchr(line, '\t');
        if (!t) continue;
        *t++ = 0;
        t[strcspn(t, "\n")] = 0;
        lab[N] = atoi(line);
        if (lab[N] + 1 > K) K = lab[N] + 1;
        int tmp[RUNI_MAXF];
        nf[N] = runi_features(t, tmp);
        feat[N] = malloc(sizeof(int) * (nf[N] + 1));
        memcpy(feat[N], tmp, sizeof(int) * nf[N]);
        N++;
    }
    int NT = N * 19 / 20;                       /* последние 5% — проверка, на них не учим */
    for (int i = 0; i < RUNI_IN; i++) for (int j = 0; j < H; j++) W1[i][j] = frand() * 0.03f;
    for (int k = 0; k < K; k++) for (int j = 0; j < H; j++) W2[k][j] = frand() * 0.06f * sqrtf(360.0f / H);
    int *ord = malloc(sizeof(int) * NT);
    for (int i = 0; i < NT; i++) ord[i] = i;
    for (int ep = 0; ep < EPOCHS; ep++) {
        int q = ep >= EPOCHS / 3;                       /* вторая половина — с округлёнными весами */
        float lr = LR * (1 - ep / (EPOCHS + 1.0f));
        if (q) { scales(); for (int i = 0; i < RUNI_IN; i++) quant_row(i); }
        for (int i = NT - 1; i > 0; i--) { int r = rn() % (i + 1), t = ord[i]; ord[i] = ord[r]; ord[r] = t; }
        double loss = 0;
        for (int z = 0; z < NT; z++) {
            int i = ord[z], ff[RUNI_MAXF], n = 0;
            for (int a = 0; a < nf[i]; a++) if (rn() % 100 >= 12) ff[n++] = feat[i][a];
            float h[H], p[64], dh[H];
            for (int j = 0; j < H; j++) h[j] = b1[j];
            for (int a = 0; a < n; a++) { const float *w = q ? V[ff[a]] : W1[ff[a]]; for (int j = 0; j < H; j++) h[j] += w[j]; }
            for (int j = 0; j < H; j++) h[j] = h[j] > 0 && rn() % 100 >= 20 ? h[j] * 1.25f : 0;
            float mx = -1e9, sum = 0;
            for (int k = 0; k < K; k++) { float s = b2[k]; for (int j = 0; j < H; j++) s += W2[k][j] * h[j]; p[k] = s; if (s > mx) mx = s; }
            for (int k = 0; k < K; k++) { p[k] = expf(p[k] - mx); sum += p[k]; }
            loss -= logf(p[lab[i]] / sum + 1e-9f);
            memset(dh, 0, sizeof dh);
            for (int k = 0; k < K; k++) {
                float g = p[k] / sum - (k == lab[i] ? 0.97f : 0.03f / (K - 1));   /* чуть меньше самоуверенности */
                for (int j = 0; j < H; j++) { dh[j] += g * W2[k][j]; W2[k][j] -= lr * (g * h[j] + 2e-5f * W2[k][j]); }
                b2[k] -= lr * g;
            }
            for (int j = 0; j < H; j++) { dh[j] = h[j] > 0 ? lr * dh[j] * 1.25f : 0; b1[j] -= dh[j]; }
            for (int a = 0; a < n; a++) { float *w = W1[ff[a]]; for (int j = 0; j < H; j++) w[j] -= dh[j] + lr * 2e-5f * w[j]; if (q) quant_row(ff[a]); }
            if (q && z % 8000 == 7999) { scales(); for (int i2 = 0; i2 < RUNI_IN; i2++) quant_row(i2); }
        }
        if (ep % 4 == 3) fprintf(stderr, "epoch %2d  loss %.3f\n", ep + 1, loss / NT);
    }
    /* в целые: h = 16 * сумма(-1, 0, 1) + b1 * 16 / sc; второй слой забирает шкалу sc / 16 */
    scales();
    for (int j = 0; j < H; j++) sc[j] /= 16;
    static signed char Q1[RUNI_IN][H], Q2[64][H]; int qb1[H], qb2[64];
    float m2 = 0;
    for (int k = 0; k < K; k++) for (int j = 0; j < H; j++) if (fabsf(W2[k][j] * sc[j]) > m2) m2 = fabsf(W2[k][j] * sc[j]);
    float s2 = m2 / 127;
    for (int i = 0; i < RUNI_IN; i++) for (int j = 0; j < H; j++) Q1[i][j] = q3(W1[i][j], j);
    for (int k = 0; k < K; k++) for (int j = 0; j < H; j++) Q2[k][j] = lrintf(W2[k][j] * sc[j] / s2);
    for (int j = 0; j < H; j++) qb1[j] = lrintf(b1[j] / sc[j]);
    for (int k = 0; k < K; k++) qb2[k] = lrintf(b2[k] / s2);
    int one = lrintf(1 / s2), ok = 0;
    for (int i = NT; i < N; i++) {
        int h[H], best = 0, bv = -2147483647;
        for (int j = 0; j < H; j++) h[j] = qb1[j];
        for (int a = 0; a < nf[i]; a++) for (int j = 0; j < H; j++) h[j] += 16 * Q1[feat[i][a]][j];
        for (int k = 0; k < K; k++) { int s = qb2[k]; for (int j = 0; j < H; j++) if (h[j] > 0) s += Q2[k][j] * h[j]; if (s > bv) { bv = s; best = k; } }
        ok += best == lab[i];
    }
    fprintf(stderr, "%d neurons, 3 values: check %.1f%%  (1.0 = %d)\n", H, 100.0 * ok / (N - NT), one);
    FILE *o = fopen(RAW, "wb");                  /* голова: w2, b1, b2; потом w1 по 2 бита (0, 1, 2 = -1) */
    int hdr[4] = { H, K, one, ROWS };
    fwrite(hdr, 4, 4, o);
    for (int k = 0; k < K; k++) fwrite(Q2[k], 1, H, o);
    for (int j = 0; j < H; j++) { short v = qb1[j] > 32767 ? 32767 : qb1[j] < -32767 ? -32767 : qb1[j]; fwrite(&v, 2, 1, o); }
    fwrite(qb2, 4, K, o);
    for (int i = 0; i < RUNI_IN; i++) for (int j = 0; j < H; j += 4) { int v = 0; for (int b = 0; b < 4; b++) v |= (Q1[i][j + b] < 0 ? 2 : Q1[i][j + b]) << 2 * b; fputc(v, o); }
    fclose(o);
    f = fopen(RAW ".py", "w");                       /* "RXZ1", "RUN4", H, K, ONE, ROWS, длины кусков, куски (deflate): w1 по ROWS признаков, потом b1+b2, потом w2 по строке на желание */
    fputs("import zlib,struct,sys\nd=open('" RAW "','rb').read(); H,K,one,R=struct.unpack('<4i',d[:16]); w2=d[16:16+K*H]; q=16+K*H; bs=d[q:q+2*H+4*K]; w1=d[q+2*H+4*K:]\n"
          "p=[w1[i:i+R*H//4] for i in range(0,len(w1),R*H//4)]+[bs]+[w2[k*H:k*H+H] for k in range(K)]\n"
          "def c(b):\n o=zlib.compressobj(9,8,-15,9); return o.compress(b)+o.flush()\n"
          "z=[c(b) for b in p]; n=len(p)-K-1\n"
          "o=b'RXZ1RUN4'+d[:16]+struct.pack('<%dI'%len(z),*map(len,z))+b''.join(z); open(sys.argv[1],'wb').write(o)\n"
          "nz=sum(bin(x).count('1') for x in w1); print('file',len(o),'w1',sum(map(len,z[:n])),'w2',sum(map(len,z[n+1:])),'links %.1f%%'%(100*nz/(len(w1)*4)))\n", f);
    fclose(f);
    int r = system("python3 " RAW ".py " OUT);
    remove(RAW ".py");
    return r;
}
