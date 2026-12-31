/* igpu.h — (4.7) igpu.c для glue.c и проверок на Mac */
#ifdef IGPU_SIM
u32 sim_rd(u32 r); void sim_wr(u32 r, u32 v); void sim_us(u32 n);
#define RD(r) sim_rd(r)
#define WR(r, v) sim_wr(r, v)
#define US(n) sim_us(n)
#else
extern volatile u32 *ig_io;
#define RD(r) (ig_io[(r) / 4])
#define WR(r, v) (ig_io[(r) / 4] = (v))
#define US(n) udelay(n)
#endif
#define MS(n) sleep_ms(n)
const char *ig_family(int dev);                      /* семейство по номеру карты или 0 */
int ig_start(int dev, int isa, int w, int h);        /* w, h — картинка, которую включил загрузчик; 0 — карту не знаем */
int ig_size(int w, int h);                           /* растянуть картинку w x h на экран; w = 0 — вернуть как было */
int ig_can(int w, int h);                            /* такой размер можно? */
int ig_native(void);                                 /* настоящий размер экрана: w << 16 | h */
int ig_light(int pct);                               /* подсветка 5..100; 0 — не получается */
int ig_light_get(void);                              /* сколько сейчас, -1 — не знаем */
int ig_panel(int on);                                /* погасить / зажечь подсветку */
int ig_monitor(void);                                /* монитор HDMI/DVI: 1 вставлен, 0 нет, -1 этой карте не умеем */
int ig_clone(int on);                                /* показать на нём то же самое */
int ig_cloned(void);
void ig_info(void);
