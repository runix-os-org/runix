/* lan.h — (4.7) lan.c для glue.c и проверок на Mac */
int lan_mem(void);                                   /* сколько памяти нужно, выровнять на 4 КБ */
int lan_start(u32 pa, int ven, int dev, unsigned long regs, unsigned long flash, void *mem);
int lan_again(void);
const u8 *lan_addr(void);
const char *lan_title(void);
int lan_tx(const u8 *f, int len);
int lan_rx(u8 *f, int max);                          /* 0 — пусто, -1 — испорченный пакет, иначе длина */
void lan_show(void);
