/* train.c — учит нейросеть Руни на data.txt (из gen.py), пишет ../../runi_net.inc
   Сеть: RUNI_IN признаков -> H скрытых (ReLU) -> K желаний.
   Веса сохраняются целыми (int8), как их считает ядро — проверяем и такую.
   cc -O2 train.c -o train -lm && ./train */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../runi_feat.h"

#ifndef H
#define H 40          /* 40 нейронов (с 3.3 Руни — пакет в Магазине, не на дискете) */
#endif
#define MAXN 40000
static int nf[MAXN], lab[MAXN], *feat[MAXN];
static char *text[MAXN];
static float W1[RUNI_IN][H], b1[H], W2[64][H], b2[64];
static int K, N;

static float frand(void) { return (float)rand() / RAND_MAX * 2 - 1; }

static int predict_f(int i, float *out)
{
    float h[H];
    for (int j = 0; j < H; j++) h[j] = b1[j];
    for (int a = 0; a < nf[i]; a++) for (int j = 0; j < H; j++) h[j] += W1[feat[i][a]][j];
    for (int j = 0; j < H; j++) if (h[j] < 0) h[j] = 0;
    int best = 0;
    for (int k = 0; k < K; k++) {
        float s = b2[k];
        for (int j = 0; j < H; j++) s += W2[k][j] * h[j];
        out[k] = s;
        if (s > out[best]) best = k;
    }
    return best;
}

static signed char Q1[RUNI_IN][H], Q2[64][H];
static int qb1[H], qb2[64];
static int predict_q(int i, int *margin)
{
    int h[H];
    for (int j = 0; j < H; j++) h[j] = qb1[j];
    for (int a = 0; a < nf[i]; a++) for (int j = 0; j < H; j++) h[j] += Q1[feat[i][a]][j];
    int best = 0, second = -1, L[64];
    for (int k = 0; k < K; k++) {
        int s = qb2[k];
        for (int j = 0; j < H; j++) s += Q2[k][j] * (h[j] > 0 ? h[j] : 0);
        L[k] = s;
        if (s > L[best]) best = k;
    }
    for (int k = 0; k < K; k++) if (k != best && (second < 0 || L[k] > L[second])) second = k;
    *margin = L[best] - L[second];
    return best;
}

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
        text[N] = strdup(t);
        N++;
    }
    int NT = N * 9 / 10;                       /* последние 10% — проверка, на них не учим */
    srand(1);
    for (int i = 0; i < RUNI_IN; i++) for (int j = 0; j < H; j++) W1[i][j] = frand() * 0.1f;
    for (int k = 0; k < K; k++) for (int j = 0; j < H; j++) W2[k][j] = frand() * 0.2f;
    int *ord = malloc(sizeof(int) * NT);
    for (int i = 0; i < NT; i++) ord[i] = i;
    for (int ep = 0; ep < 40; ep++) {
        float lr = 0.05f * (1 - ep / 45.0f);
        for (int i = NT - 1; i > 0; i--) { int r = rand() % (i + 1), t = ord[i]; ord[i] = ord[r]; ord[r] = t; }
        double loss = 0;
        for (int q = 0; q < NT; q++) {
            int i = ord[q];
            float h[H], p[64], dh[H];
            for (int j = 0; j < H; j++) h[j] = b1[j];
            for (int a = 0; a < nf[i]; a++) for (int j = 0; j < H; j++) h[j] += W1[feat[i][a]][j];
            for (int j = 0; j < H; j++) if (h[j] < 0) h[j] = 0;
            float mx = -1e9, sum = 0;
            for (int k = 0; k < K; k++) { float s = b2[k]; for (int j = 0; j < H; j++) s += W2[k][j] * h[j]; p[k] = s; if (s > mx) mx = s; }
            for (int k = 0; k < K; k++) { p[k] = expf(p[k] - mx); sum += p[k]; }
            for (int k = 0; k < K; k++) p[k] /= sum;
            loss -= log(p[lab[i]] + 1e-9);
            memset(dh, 0, sizeof dh);
            for (int k = 0; k < K; k++) {
                float g = p[k] - (k == lab[i]);
                for (int j = 0; j < H; j++) { dh[j] += g * W2[k][j]; W2[k][j] -= lr * (g * h[j] + 1e-5f * W2[k][j]); }
                b2[k] -= lr * g;
            }
            for (int j = 0; j < H; j++) {
                if (h[j] <= 0) continue;
                for (int a = 0; a < nf[i]; a++) W1[feat[i][a]][j] -= lr * dh[j];
                b1[j] -= lr * dh[j];
            }
        }
        if (ep % 5 == 4 || ep == 39) {
            int ok = 0; float o[64];
            for (int i = NT; i < N; i++) ok += predict_f(i, o) == lab[i];
            fprintf(stderr, "epoch %2d  loss %.3f  check %.1f%%\n", ep + 1, loss / NT, 100.0 * ok / (N - NT));
        }
    }
    /* в целые: W1 со шкалой s1, W2 со шкалой s2 */
    float m1 = 0, m2 = 0;
    for (int i = 0; i < RUNI_IN; i++) for (int j = 0; j < H; j++) if (fabsf(W1[i][j]) > m1) m1 = fabsf(W1[i][j]);
    for (int k = 0; k < K; k++) for (int j = 0; j < H; j++) if (fabsf(W2[k][j]) > m2) m2 = fabsf(W2[k][j]);
    float s1 = m1 / 127, s2 = m2 / 127;
    for (int i = 0; i < RUNI_IN; i++) for (int j = 0; j < H; j++) Q1[i][j] = (signed char)lrintf(W1[i][j] / s1);
    for (int k = 0; k < K; k++) for (int j = 0; j < H; j++) Q2[k][j] = (signed char)lrintf(W2[k][j] / s2);
    for (int j = 0; j < H; j++) qb1[j] = lrintf(b1[j] / s1);
    for (int k = 0; k < K; k++) qb2[k] = lrintf(b2[k] / (s1 * s2));
    int one = lrintf(1 / (s1 * s2));
    int ok = 0, okall = 0, mg;
    for (int i = 0; i < N; i++) { int p = predict_q(i, &mg); okall += p == lab[i]; if (i >= NT) ok += p == lab[i]; }
    fprintf(stderr, "int8: check %.1f%%, all %.1f%%  (1.0 = %d)\n", 100.0 * ok / (N - NT), 100.0 * okall / N, one);
    for (int i = NT, shown = 0; i < N && shown < 12; i++) { int p = predict_q(i, &mg); if (p != lab[i]) { fprintf(stderr, "  miss: %d->%d  %s\n", lab[i], p, text[i]); shown++; } }

    FILE *o = fopen("runi_net.inc", "w");
    fprintf(o, "/* runi_net.inc — веса нейросети Руни (делает tools/runi/train.c, не править руками) */\n");
    fprintf(o, "#define RUNI_H %d\n#define RUNI_OUT %d\n#define RUNI_ONE %d   /* столько в логите = 1.0 */\n", H, K, one);
    fprintf(o, "static const signed char runi_w1[RUNI_IN * RUNI_H] = {");
    for (int i = 0; i < RUNI_IN; i++) for (int j = 0; j < H; j++) fprintf(o, "%s%d,", (i * H + j) % 32 ? "" : "\n", Q1[i][j]);
    fprintf(o, "\n};\nstatic const signed char runi_w2[RUNI_OUT * RUNI_H] = {");
    for (int k = 0; k < K; k++) for (int j = 0; j < H; j++) fprintf(o, "%s%d,", (k * H + j) % 32 ? "" : "\n", Q2[k][j]);
    fprintf(o, "\n};\nstatic const short runi_b1[RUNI_H] = {");
    for (int j = 0; j < H; j++) fprintf(o, "%d,", qb1[j]);
    fprintf(o, "};\nstatic const int runi_b2[RUNI_OUT] = {");
    for (int k = 0; k < K; k++) fprintf(o, "%d,", qb2[k]);
    fprintf(o, "};\n");
    fclose(o);
    /* то же — файлом /sys/runi.net (ядро читает его, а не .inc: в ядре 32 бит тесно) */
    o = fopen("runi.raw", "wb");
    int hdr[4] = { 0x494E5552 /* "RUNI" */, H, K, one };
    fwrite(hdr, 4, 4, o);
    fwrite(Q1, 1, RUNI_IN * H, o);
    for (int k = 0; k < K; k++) fwrite(Q2[k], 1, H, o);
    for (int j = 0; j < H; j++) { short v = qb1[j]; fwrite(&v, 2, 1, o); }
    fwrite(qb2, 4, K, o);
    fclose(o);
    /* сжать как остальные файлы /sys: "RXZ1", размер, zlib */
    return system("python3 -c \"import zlib,struct; d=open('runi.raw','rb').read(); "
                  "open('../../runi.net','wb').write(b'RXZ1'+struct.pack('<I',len(d))+zlib.compress(d,9))\"");
}
