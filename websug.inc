/* ============================================================
   websug.inc — подсказки в адресной строке.
   Набираешь "wiki" — под строкой появляются адреса из закладок
   и из истории, где есть эти буквы. Стрелки вверх/вниз выбирают,
   Enter или щелчок — открыть.
   История хранится в файле history.txt (последние 100 адресов).
   ============================================================ */
#define SUG_MAX 6
#define HIST_FILE_MAX (wc_ram_ok() ? 12288 : 2048)   /* (4.3) 12 КБ — в свободной памяти 0x6F3CC00 (за превью YouTube): модулю не хватало места */
static char sug_url[SUG_MAX][200], sug_title[SUG_MAX][48];
static int nsug, gsel = -1;
static char sug_bm[4096], sug_hist_small[2048];
#define sug_hist (wc_ram_ok() ? (char *)0x6F3CC00 : sug_hist_small)          /* закладки и история: читаем раз — когда начали набирать */
static int sug_bm_n, sug_hist_n;

static void hist_file_save(const char *u)                    /* дописать адрес в history.txt (не больше 100 строк) */
{
    char f[FS_PATH_MAX];
    user_dir(f, "history.txt");
    int n = fs_read_file(f, sug_hist, HIST_FILE_MAX - 260);
    if (n < 0) n = 0;
    int lines = 0;
    for (int i = 0; i < n; i++) if (sug_hist[i] == '\n') lines++;
    int from = 0;
    while (lines >= 100 && from < n) { while (from < n && sug_hist[from] != '\n') from++; from++; lines--; }
    if (from) { memmove(sug_hist, sug_hist + from, n - from); n -= from; }
    int l = strlen(u);
    if (l > 199) l = 199;
    memcpy(sug_hist + n, u, l); n += l;
    sug_hist[n++] = '\n';
    fs_write_file(f, sug_hist, n);
    sug_hist_n = 0;                                          /* прочитаем заново, когда понадобится */
}

static void sug_load(void)
{
    char f[FS_PATH_MAX];
    user_dir(f, "bookmarks.txt");
    sug_bm_n = fs_read_file(f, sug_bm, sizeof(sug_bm) - 1);
    if (sug_bm_n < 0) sug_bm_n = 0;
    sug_bm[sug_bm_n] = 0;
    user_dir(f, "history.txt");
    sug_hist_n = fs_read_file(f, sug_hist, HIST_FILE_MAX - 1);
    if (sug_hist_n < 0) sug_hist_n = 0;
    sug_hist[sug_hist_n] = 0;
    nsug = 0; gsel = -1;
}

static int has_ci(const char *s, int sl, const char *q)      /* в s (длина sl) есть q без учёта регистра */
{
    int ql = strlen(q);
    if (!ql) return 0;
    for (int i = 0; i + ql <= sl; i++) {
        int k = 0;
        while (k < ql && lower(s[i + k]) == lower(q[k])) k++;
        if (k == ql) return 1;
    }
    return 0;
}

static void sug_add(const char *u, int ul, const char *t, int tl)
{
    if (nsug >= SUG_MAX || ul <= 0 || ul > 199) return;
    for (int i = 0; i < nsug; i++) if ((int)strlen(sug_url[i]) == ul && !memcmp(sug_url[i], u, ul)) return;
    memcpy(sug_url[nsug], u, ul); sug_url[nsug][ul] = 0;
    if (tl > 47) tl = 47;
    if (tl > 0) { char raw[48]; memcpy(raw, t, tl); raw[tl] = 0; utf8_to_codes(raw, sug_title[nsug], 48); }
    else sug_title[nsug][0] = 0;
    nsug++;
}

static void sug_update(void)                                  /* набранное изменилось — новые подсказки */
{
    nsug = 0; gsel = -1;
    if (strlen(gaddr) < 2) return;
    for (char *l = sug_bm; *l && nsug < SUG_MAX; ) {           /* закладки: "адрес|название" */
        char *e = l;
        while (*e && *e != '\n') e++;
        char *bar = l;
        while (bar < e && *bar != '|') bar++;
        char *te = bar < e ? bar + 1 : e;                       /* название — до следующей "|" (дальше папка) */
        while (te < e && *te != '|') te++;
        if (bar < e && (has_ci(l, bar - l, gaddr) || has_ci(bar + 1, te - bar - 1, gaddr))) sug_add(l, bar - l, bar + 1, te - bar - 1);
        l = *e ? e + 1 : e;
    }
    for (int i = nvisited - 1; i >= 0 && nsug < SUG_MAX; i--)  /* сегодняшние */
        if (has_ci(visited[i], strlen(visited[i]), gaddr)) sug_add(visited[i], strlen(visited[i]), 0, 0);
    int e = sug_hist_n;                                        /* history.txt: новые — в конце */
    while (e > 0 && nsug < SUG_MAX) {
        int b = e - 1;
        while (b > 0 && sug_hist[b - 1] != '\n') b--;
        int len = e - b;
        if (len > 0 && sug_hist[b + len - 1] == '\n') len--;
        if (len > 0 && has_ci(sug_hist + b, len, gaddr)) sug_add(sug_hist + b, len, 0, 0);
        e = b;
    }
}

static void sug_draw(int x, int y, int w)                     /* список под адресной строкой */
{
    if (!gtyping || !nsug) return;
    int bw = w - 150, cols = (bw - 8) / 8;
    gfx_rect(x, y, bw, nsug * 13 + 4, WHITE);
    gfx_frame(x, y, bw, nsug * 13 + 4, DARKGRAY);
    for (int i = 0; i < nsug; i++) {
        int ry = y + 2 + i * 13;
        if (i == gsel) gfx_rect(x + 1, ry, bw - 2, 13, LIGHTBLUE);
        char line[160];
        if (sug_title[i][0]) ksprintf(line, "%s - %s", sug_title[i], sug_url[i]);
        else ksprintf(line, "%s", sug_url[i]);
        if ((int)strlen(line) > cols) line[cols > 0 ? cols : 0] = 0;
        gfx_text(x + 4, ry + 3, line, i == gsel ? WHITE : sug_title[i][0] ? BLUE : DARKGRAY);
    }
}
