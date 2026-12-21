/* stub/stub_c.c — распаковать ядро: за распаковщиком лежат u32 размер, u32 длина сжатого, сжатое (deflate) */
typedef unsigned char u8;
typedef unsigned int u32;
int inflate(const u8 *src, int len, u8 *dst, int max);
extern u8 stub_end[];
void *memcpy(void *d, const void *s, unsigned n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, unsigned n) { u8 *a = d; while (n--) *a++ = c; return d; }
#define KERNEL_AT 0x100000
u32 stub_unpack(void)
{
    u8 *p = (u8 *)(((u32)stub_end + 3) & ~3u);
    u32 raw = *(u32 *)p, clen = *(u32 *)(p + 4);
    if (raw < 1024 || raw > 0x200000 || clen > 0x58000) return 0;
    int got = inflate(p + 8, clen, (u8 *)KERNEL_AT, raw);
    return got == (int)raw ? KERNEL_AT : 0;
}
