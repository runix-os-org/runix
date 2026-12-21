/* Проверка voice.c на Mac: cc -DVOICE_HOST -O2 -I. voice.c tools/voice_test.c -o voice_test
   ./voice_test ПАПКА  (в ней tr_NN_a.wav, tr_NN_b.wav — обучение; te_NN_X.wav — проверка) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned char u8;
#define V_NB 18
#define VF_MAX 200
typedef signed char vfeat[V_NB];
int voice_features(const u8 *pcm, int n, vfeat *out);
int voice_dist(const vfeat *a, int na, const vfeat *b, int nb);

static unsigned rnd = 1;
static int noise_amp = 2;
static int load(const char *path, u8 *out, int max)       /* WAV 16 бит 11025 -> 8 бит, + тишина с шумом */
{
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    static unsigned char b[400000]; int n = fread(b, 1, sizeof b, f); fclose(f);
    int p = 12, data = 0, len = 0;
    while (p + 8 <= n) { int sz = b[p+4] | b[p+5]<<8 | b[p+6]<<16 | b[p+7]<<24; if (!memcmp(b+p, "data", 4)) { data = p + 8; len = sz; break; } p += 8 + sz; }
    int k = 0;
    for (int i = 0; i < 4000 && k < max; i++) { rnd = rnd * 1103515245 + 12345; out[k++] = 128 + (int)((rnd >> 16) % (2 * noise_amp + 1)) - noise_amp; }
    for (int i = 0; i + 1 < len && data + i + 1 < n && k < max; i += 2) { short s = b[data+i] | b[data+i+1] << 8; rnd = rnd * 1103515245 + 12345; int v = s / 256 + 128 + (int)((rnd >> 16) % (2 * noise_amp + 1)) - noise_amp; out[k++] = v < 0 ? 0 : v > 255 ? 255 : v; }
    for (int i = 0; i < 5000 && k < max; i++) { rnd = rnd * 1103515245 + 12345; out[k++] = 128 + (int)((rnd >> 16) % (2 * noise_amp + 1)) - noise_amp; }
    return k;
}
int main(int argc, char **argv)
{
    const char *dir = argv[1];
    if (argc > 2) noise_amp = atoi(argv[2]);
    static vfeat T[40][VF_MAX]; int TN[40];
    static u8 pcm[60000];
    char path[512];
    for (int c = 0; c < 20; c++) for (int r = 0; r < 2; r++) {
        sprintf(path, "%s/tr_%02d_%c.wav", dir, c + 1, "ab"[r]);
        int n = load(path, pcm, sizeof pcm);
        TN[c * 2 + r] = voice_features(pcm, n, T[c * 2 + r]);
        if (!TN[c * 2 + r]) printf("no speech in %s\n", path);
    }
    int intra[20]; for (int c = 0; c < 20; c++) intra[c] = voice_dist(T[c*2], TN[c*2], T[c*2+1], TN[c*2+1]);
    int sorted[20]; memcpy(sorted, intra, sizeof sorted);
    for (int i = 0; i < 20; i++) for (int j = i + 1; j < 20; j++) if (sorted[j] < sorted[i]) { int t = sorted[i]; sorted[i] = sorted[j]; sorted[j] = t; }
    printf("intra: min %d median %d max %d\n", sorted[0], sorted[10], sorted[19]);
    int thr = sorted[10] * 3; if (thr < 60) thr = 60; if (thr > 220) thr = 220;
    printf("threshold %d\n", thr);
    const char *kinds = "msy";
    for (int ki = 0; kinds[ki]; ki++) {
        int ok = 0, wrong = 0, rej = 0;
        for (int c = 0; c < 20; c++) {
            sprintf(path, "%s/te_%02d_%c.wav", dir, c + 1, kinds[ki]);
            static vfeat X[VF_MAX];
            int n = load(path, pcm, sizeof pcm), nx = voice_features(pcm, n, X);
            int best = 1 << 30, bc = -1, second = 1 << 30;
            int per[20]; for (int i = 0; i < 20; i++) per[i] = 1 << 30;
            for (int t = 0; t < 40; t++) { int d = voice_dist(X, nx, T[t], TN[t]); if (d < per[t / 2]) per[t / 2] = d; }
            for (int i = 0; i < 20; i++) { if (per[i] < best) { second = best; best = per[i]; bc = i; } else if (per[i] < second) second = per[i]; }
            int accept = best < thr && (long)second * 100 >= (long)best * 140;
            printf("%c %02d -> %02d  best %4d second %4d %s\n", kinds[ki], c + 1, bc + 1, best, second, !accept ? "  (not sure)" : bc == c ? "" : "  <-- WRONG");
            if (!accept) rej++; else if (bc == c) ok++; else wrong++;
        }
        printf("== %c: %d right, %d wrong, %d \"not sure\"\n", kinds[ki], ok, wrong, rej);
    }
    int fa = 0;
    for (int x = 1; x <= 8; x++) {                     /* фразы не из списка: должно быть "не понял" */
        sprintf(path, "%s/x_%d.wav", dir, x);
        static vfeat X[VF_MAX];
        int n = load(path, pcm, sizeof pcm), nx = voice_features(pcm, n, X);
        if (!n) continue;
        int per[20]; for (int i = 0; i < 20; i++) per[i] = 1 << 30;
        for (int t = 0; t < 40; t++) { int d = voice_dist(X, nx, T[t], TN[t]); if (d < per[t / 2]) per[t / 2] = d; }
        int best = 1 << 30, bc = -1, second = 1 << 30;
        for (int i = 0; i < 20; i++) { if (per[i] < best) { second = best; best = per[i]; bc = i; } else if (per[i] < second) second = per[i]; }
        int accept = best < thr && (long)second * 100 >= (long)best * 140;
        printf("x%d -> %02d best %d second %d %s\n", x, bc + 1, best, second, accept ? "<-- ACCEPTED (bad)" : "rejected");
        fa += accept;
    }
    printf("== other phrases accepted: %d of 8\n", fa);
    return 0;
}
