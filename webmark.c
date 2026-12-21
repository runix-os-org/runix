/* ============================================================
   webmark.c — (4.3) морской ёж: файл, скачанный с http-сайта
   (без замка, без шифрования) и не с надёжного сайта, получает
   пометку в файловой системе (fs_web_mark). Тогда:
     - вместо значка файла — морской ёж (desk.c);
     - при открытии — предупреждение ОК / Отмена (apps.c);
     - пометку снять нельзя; при переименовании и переносе
       она остаётся, при копировании — переходит на копию.
   Надёжные сайты — проверенные и популярные (Slackware, Debian…):
   у их зеркал часто только http, но файлы там проверяют.
   ============================================================ */
#include "runix.h"

static const char *trusted[] = {
    "slackware.com", "slackware.org", "debian.org", "ubuntu.com", "kernel.org", "gnu.org", "archlinux.org",
    "linuxmint.com", "fedoraproject.org", "opensuse.org", "freebsd.org", "openbsd.org", "netbsd.org",
    "mozilla.org", "mozilla.net", "github.com", "githubusercontent.com", "gitlab.com", "sourceforge.net",
    "python.org", "apache.org", "videolan.org", "libreoffice.org", "gnome.org", "kde.org", "wikipedia.org",
    "wikimedia.org", "archive.org", "microsoft.com", "apple.com", "google.com", "runix-os.org", 0 };

static int low(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int host_is(const char *h, int hl, const char *d)          /* h — это d или его поддомен */
{
    int dl = strlen(d);
    if (hl < dl) return 0;
    for (int i = 0; i < dl; i++) if (low(h[hl - dl + i]) != d[i]) return 0;
    return hl == dl || h[hl - dl - 1] == '.';
}

/* 1 — файл с этого адреса нужно пометить ежом */
int web_url_unsafe(const char *u)
{
    static const char hp[] = "http://";
    for (int i = 0; i < 7; i++) if (low(u[i]) != hp[i]) return 0;     /* https, file:// и прочее — без ежа */
    const char *h = u + 7;
    int hl = 0;
    while (h[hl] && h[hl] != '/' && h[hl] != ':' && h[hl] != '?' && h[hl] != '#') hl++;
    if ((hl == 3 && !memcmp(h, "mac", 3)) || (hl == 9 && !memcmp(h, "localhost", 9)) || (hl == 8 && !memcmp(h, "10.0.2.2", 8))) return 0;   /* свой Mac (помощник Runix) */
    for (int i = 0; trusted[i]; i++) if (host_is(h, hl, trusted[i])) return 0;
    return 1;
}

/* скачали u в path: пометить, если сайт ненадёжный */
void web_mark_download(const char *path, const char *u)
{
    if (u && web_url_unsafe(u)) fs_web_mark(path);
}
