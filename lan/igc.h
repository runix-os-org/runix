/* igc.h — (4.7) Intel I225 и I226: igc.c для lan.c */
struct igc_rings { u8 *rxd, *txd, *rxb, *txb; int n, size; };      /* кольца (места по 16 байт) и буферы: n штук по size */
int igc_start_card(int dev, unsigned long regs, const struct igc_rings *r, u8 *mac);
int igc_up(void);
int igc_look(int *speed);
int igc_send(const u8 *f, int len);
int igc_recv(u8 *f, int max);
