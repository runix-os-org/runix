/* h264test — проверка декодера Runix на Mac: file.mp4 ref.yuv -> сколько кадров совпало бит в бит */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../h264.h"
#include "../../mp4.h"
#include <sys/time.h>

int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb");
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *buf = malloc(n); fread(buf, 1, n, f); fclose(f);
    static unsigned char tabmem[8 << 20];
    struct mp4 m;
    if (mp4_parse(&m, buf, n, tabmem, sizeof(tabmem)) < 0) { printf("mp4: %s\n", m.err); return 1; }
    printf("video %s %dx%d %d frames, audio %s %d ch %d Hz %d frames\n", m.v.codec, m.v.width, m.v.height, m.v.n, m.a.codec, m.a.channels, m.a.rate, m.a.n);
    int msize = 96 << 20;
    struct h264 *d = h264_open(malloc(msize), msize);
    const unsigned char *c = m.v.cfg;                  /* avcC: SPS и PPS */
    int nsps = c[5] & 31, o = 6;
    for (int i = 0; i < nsps; i++) { int l = (c[o] << 8) | c[o + 1]; if (h264_nal(d, c + o + 2, l) < 0) printf("sps err %s\n", h264_error(d)); o += 2 + l; }
    int npps = c[o++];
    for (int i = 0; i < npps; i++) { int l = (c[o] << 8) | c[o + 1]; if (h264_nal(d, c + o + 2, l) < 0) printf("pps err %s\n", h264_error(d)); o += 2 + l; }
    FILE *rf = argc > 2 ? fopen(argv[2], "rb") : 0;
    FILE *outf = argc > 3 ? fopen(argv[3], "wb") : 0;
    int good = 0, total = 0, shown = 0;
    struct timeval t0, t1; gettimeofday(&t0, 0);
    for (int s = 0; s <= m.v.n; s++) {
        if (s < m.v.n) {
            const unsigned char *p = buf + m.v.off[s], *e = p + m.v.size[s];
            while (p < e) {
                unsigned l = 0;
                for (int k = 0; k < m.v.nal_len; k++) l = (l << 8) | *p++;
                if (h264_nal(d, p, l) < 0) { printf("frame %d: error %s\n", s, h264_error(d)); return 1; }
                p += l;
            }
        } else h264_flush(d);
        struct h264_frame *fr;
        while ((fr = h264_out(d))) {
            int w, h, st, cx, cy;
            h264_size(d, &w, &h, &st, &cx, &cy);
            unsigned char *ref = malloc(w * h * 3 / 2);
            int ok = rf && fread(ref, 1, w * h * 3 / 2, rf) == (size_t)(w * h * 3 / 2), bad = 0, first = -1;
            for (int y = 0; y < h && ok; y++) for (int x = 0; x < w; x++) if (fr->y[(y + cy) * st + x + cx] != ref[y * w + x]) { bad++; if (first < 0) first = y * w + x; }
            int cbad = 0;
            for (int y = 0; y < h / 2 && ok; y++) for (int x = 0; x < w / 2; x++) {
                if (fr->u[(y + cy / 2) * (st / 2) + x + cx / 2] != ref[w * h + y * (w / 2) + x]) cbad++;
                if (fr->v[(y + cy / 2) * (st / 2) + x + cx / 2] != ref[w * h * 5 / 4 + y * (w / 2) + x]) cbad++;
            }
            if (outf) { for (int y = 0; y < h; y++) fwrite(fr->y + (y + cy) * st + cx, 1, w, outf);
                        for (int y = 0; y < h / 2; y++) fwrite(fr->u + (y + cy / 2) * st / 2 + cx / 2, 1, w / 2, outf);
                        for (int y = 0; y < h / 2; y++) fwrite(fr->v + (y + cy / 2) * st / 2 + cx / 2, 1, w / 2, outf); }
            total++;
            if (ok && !bad && !cbad) good++;
            else if (shown++ < 5) printf("out %d (poc %d): luma diff %d (first at %d,%d) chroma diff %d\n", total - 1, fr->poc, bad, first % (w ? w : 1), first / (w ? w : 1), cbad);
            free(ref);
            h264_done(d, fr);
        }
    }
    gettimeofday(&t1, 0);
    double ms = (t1.tv_sec - t0.tv_sec) * 1000.0 + (t1.tv_usec - t0.tv_usec) / 1000.0;
    printf("frames %d, exact %d, %.1f ms (%.1f fps), memory %d KB\n", total, good, ms, total * 1000.0 / ms, h264_mem_used(d) / 1024);
    return good == total ? 0 : 2;
}
