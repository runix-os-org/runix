/* ============================================================
   adfilter.c — (4.3) браузер не скачивает рекламу и счётчики слежки
   (картинки и скрипты с этих адресов), как uBlock в обычных браузерах.
   Свой список — /var/adblock.txt (тот же, что у сетевой службы adblock):
   строка — адрес (example.com — и все его поддомены), # — комментарий.
   ============================================================ */
#include "runix.h"

static const char *const ad_hosts[] = {
    "doubleclick.net", "googlesyndication.com", "googleadservices.com", "google-analytics.com", "googletagmanager.com",
    "googletagservices.com", "adservice.google.com", "adnxs.com", "adsrvr.org", "taboola.com", "outbrain.com", "criteo.com",
    "criteo.net", "scorecardresearch.com", "quantserve.com", "moatads.com", "rubiconproject.com", "pubmatic.com", "openx.net",
    "casalemedia.com", "smartadserver.com", "media.net", "amazon-adsystem.com", "adform.net", "bidswitch.net", "popads.net",
    "propellerads.com", "exoclick.com", "an.yandex.ru", "mc.yandex.ru", "adfox.ru", "ads.vk.com", "top-fwz1.mail.ru",
    "hotjar.com", "mixpanel.com", "adsafeprotected.com", "2mdn.net", 0 };
static int host_is(const char *h, int hl, const char *d)  /* h — тот же адрес или его поддомен */
{
    int dl = strlen(d);
    if (hl < dl) return 0;
    for (int i = 0; i < dl; i++) { char a = h[hl - dl + i]; if (a >= 'A' && a <= 'Z') a += 32; if (a != d[i]) return 0; }
    return hl == dl || h[hl - dl - 1] == '.';
}
int web_ad_blocked(const char *u)
{
    const char *h = u; for (const char *q = u; *q && q - u < 10; q++) if (q[0] == ':' && q[1] == '/' && q[2] == '/') { h = q + 3; break; }
    int hl = 0; while (h[hl] && h[hl] != '/' && h[hl] != ':' && h[hl] != '?' && hl < 100) hl++;
    for (int i = 0; ad_hosts[i]; i++) if (host_is(h, hl, ad_hosts[i])) return 1;
    char mine[768];                                  /* свой список (короткий; переменные ядра — тесно) */
    int n = fs_read_file("/var/adblock.txt", mine, sizeof mine - 1); mine[n > 0 ? n : 0] = 0;
    for (char *l = mine; *l; ) {
        char *e = l; while (*e && *e != '\n') e++;
        char d[64]; int k = e - l; if (k > 63) k = 63; memcpy(d, l, k); d[k] = 0;
        while (k && (d[k - 1] == '\r' || d[k - 1] == ' ')) d[--k] = 0;
        if (k > 3 && d[0] != '#' && host_is(h, hl, d)) return 1;
        l = *e ? e + 1 : e;
    }
    return 0;
}
