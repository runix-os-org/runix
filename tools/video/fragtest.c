/* fragtest — фрагментированный MP4 (HLS/PeerTube): таблицы из moof -> H.264 и AAC против эталона macOS */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../h264.h"
#include "../../mp4.h"
#include "../../aac.h"
static unsigned be32(const unsigned char *p) { return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *buf = malloc(n); fread(buf, 1, n, f); fclose(f);
    static unsigned char tab[8 << 20], tab2[8 << 20];
    struct mp4 m;
    if (mp4_parse(&m, buf, n, tab, sizeof(tab)) < 0) { printf("init: %s\n", m.err); return 1; }
    printf("tracks: v id %u ts %u trex dur %u, a id %u ts %u\n", m.v.id, m.v.timescale, m.v.trex_dur, m.a.id, m.a.timescale);
    if (mp4_frag_tables(&m, 100000, 200000, tab2, sizeof(tab2)) < 0) { printf("tables\n"); return 1; }
    int nm = 0;
    for (unsigned o = 0; o + 8 <= (unsigned)n; ) {
        unsigned s = be32(buf + o);
        if (s < 8) break;
        if (!memcmp(buf + o + 4, "moof", 4)) { if (mp4_parse_moof(&m, buf + o, s, o) < 0) printf("moof err at %u\n", o); nm++; }
        o += s;
    }
    int vn = 0, an = 0, keys = 0;
    while (vn < m.v.cap && m.v.size[vn]) { keys += m.v.key[vn]; vn++; }
    while (an < m.a.cap && m.a.size[an]) an++;
    printf("moofs %d, video frames %d (keys %d, dur %u), audio frames %d (dur %u)\n", nm, vn, keys, m.v.frag_dur, an, m.a.frag_dur);
    /* картинка */
    int msize = 96 << 20;
    struct h264 *d = h264_open(malloc(msize), msize);
    const unsigned char *c = m.v.cfg; int ns = c[5] & 31, o = 6;
    for (int i = 0; i < ns; i++) { int l = c[o] << 8 | c[o + 1]; h264_nal(d, c + o + 2, l); o += 2 + l; }
    int np = c[o++]; for (int i = 0; i < np; i++) { int l = c[o] << 8 | c[o + 1]; h264_nal(d, c + o + 2, l); o += 2 + l; }
    FILE *rf = fopen(argv[2], "rb");
    int good = 0, total = 0, bad_shown = 0;
    for (int s = 0; s <= vn; s++) {
        if (s < vn) {
            const unsigned char *p = buf + m.v.off[s], *e = p + m.v.size[s];
            while (p < e) { unsigned l = 0; for (int k = 0; k < m.v.nal_len; k++) l = l << 8 | *p++; if (h264_nal(d, p, l) < 0) { printf("frame %d: %s\n", s, h264_error(d)); return 1; } p += l; }
        } else h264_flush(d);
        struct h264_frame *fr;
        while ((fr = h264_out(d))) {
            int w, h, st, cx, cy; h264_size(d, &w, &h, &st, &cx, &cy);
            int rw = argc > 3 ? atoi(argv[3]) : w, fsz = rw * h + 2 * (rw / 2) * (h / 2);
            static unsigned char *all; static long alln;
            if (!all) { fseek(rf, 0, SEEK_END); alln = ftell(rf) / fsz; fseek(rf, 0, SEEK_SET); all = malloc(alln * fsz); fread(all, fsz, alln, rf); }
            int bestd = 99, bad = -1;
            for (int dd = -3; dd <= 3; dd++) {
                long k = total + dd; if (k < 0 || k >= alln) continue;
                const unsigned char *ref = all + k * fsz; int b = 0;
                for (int y = 0; y < h; y++) for (int x = 0; x < (w < rw ? w : rw); x++) if (fr->y[(y + cy) * st + x + cx] != ref[y * rw + x]) b++;
                if (bad < 0 || b < bad) { bad = b; bestd = dd; }
            }
            total++; if (!bad) good++; if (bad_shown++ < 4 || bad) { if (bad && bad_shown < 12) printf("out %d: best offset %d, luma diff %d\n", total - 1, bestd, bad); }
            h264_done(d, fr);
        }
    }
    printf("video: %d frames, exact (luma) %d\n", total, good);
    /* звук */
    struct aac a; if (aac_init(&a, m.a.cfg, m.a.cfg_len) < 0) { printf("aac: %s\n", a.err); return 1; }
    short *pcm = malloc((size_t)an * 4096 + 16); int tot = 0;
    for (int i = 0; i < an; i++) { int r = aac_decode(&a, buf + m.a.off[i], m.a.size[i], pcm + tot * 2); if (r < 0) { printf("aac frame %d: %s\n", i, a.err); return 1; } tot += r; }
    FILE *pf = fopen(argv[3 + (argc > 4)], "rb");
    if (argc > 4) pf = fopen(argv[4], "rb"); else pf = 0;
    if (pf) {
        fseek(pf, 0, SEEK_END); long rn = ftell(pf) / 4; fseek(pf, 0, SEEK_SET);
        short *ref = malloc(rn * 4); fread(ref, 4, rn, pf);
        int best = 0; double bs = -1e9;
        for (int dly = 0; dly <= 4096; dly++) { double s = 0, e = 0; for (int i = 20000; i < 60000 && i + dly < tot && i < rn; i++) for (int k = 0; k < 2; k++) { double x = ref[i * 2 + k], y = pcm[(i + dly) * 2 + k]; s += x * x; e += (x - y) * (x - y); } double snr = 10 * log10(s / (e + 1e-9)); if (snr > bs) { bs = snr; best = dly; } }
        double s = 0, e = 0; for (long i = 0; i < rn && i + best < tot; i++) for (int k = 0; k < 2; k++) { double x = ref[i * 2 + k], y = pcm[(i + best) * 2 + k]; s += x * x; e += (x - y) * (x - y); }
        printf("audio: %d samples, delay %d, SNR %.1f dB\n", tot, best, 10 * log10(s / (e + 1e-9)));
    }
    return 0;
}
