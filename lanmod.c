/* ============================================================
   lanmod.c — (4.7) новые проводные карты: Intel (82571...I219, I210,
   I211, I225, I226) и Realtek 2,5 Гбит/с и быстрее (RTL8125, 8126, 8127).
   Драйвер — отдельный модуль /sys/lan.bin (папка lan/), грузится
   только когда такая карта есть (wifi.c lan_card). Модуля нет или
   мало памяти — net.c пробует старые драйверы (e1000.c и другие).
   ============================================================ */
#include "runix.h"
static struct lan_ops L;
static int (*lapi)(int, int, char *);

int lan_init(void)
{
    static int tried;
    u32 pa, *mark = (u32 *)LAN_BASE;
    u8 *t = (u8 *)(LAN_BASE + 0x100000);             /* сюда сжатый файл, потом тут кольца карты */
    if (!lan_card(&pa) || tried >= 3) return 0;
    tried++;
    if (!wifi_mb()) { klog("lan: the driver for this card needs 512 MB of memory"); return 0; }
    for (int f = 0; f < 3 && !lapi; f++) {           /* /sys, флешка, место на диске; из интернета нельзя: сети ещё нет */
        int n = wfw_read("lan.bin", t, 0x40000, f);
        if (n) lapi = (int (*)(int, int, char *))mod_load("lan.bin", LAN_BASE, LAN_MAX, n, t);
    }
    if (!lapi) { *mark = 0; klog("lan: no driver file lan.bin: start from the Runix flash drive once"); return 0; }
    if (deep_call(lapi, 0, (int)pa, (char *)&L) <= 0) { klog("lan: the card did not start (command: net)"); return 0; }
    return 1;
}
void lan_mac(u8 *m) { memcpy(m, L.mac, 6); }
int  lan_send(const void *f, int len) { return L.tx(f, len); }
int  lan_receive(void *f, int max) { int n; while ((n = L.rx(f, max)) < 0) { } return n; }      /* испорченные пакеты пропускаем */
const char *lan_name(void) { return L.name; }
void lan_info(void) { if (lapi) deep_call(lapi, 1, 0, 0); }      /* команда net */
