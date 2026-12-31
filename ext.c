/* ============================================================
   ext.c — загрузка модуля ядра /sys/ext.bin.

   В ядре мало места (оно загружается с дискеты кусками), поэтому
   большие части — браузер, HTTPS, картинки, игры, установщик —
   вынесены в отдельный файл на диске. При запуске ядро читает
   его в память (с 28 МБ), проверяет, что он собран вместе с этим
   ядром (одинаковый BUILD_ID), очищает его переменные — и дальше
   вызывает его функции через таблицу (ext_api.c).
   Если модуля нет — ядро работает, просто эти функции скажут об этом.
   ============================================================ */
#include "runix.h"
int ext_loaded(void);

static const struct ext_api *E;
int ext_loaded(void) { return E != 0; }
static const char *why = "not loaded yet";

static int load_from(const char *file)
{
    u8 *base = (u8 *)EXT_BASE, *tmp = (u8 *)0xC00000;   /* 12 МБ: при загрузке свободно (потом там скачанные файлы) */
    int n = fs_read_file(file, tmp, EXT_MAX);
    if (n >= 12 && !memcmp(tmp, "RXZ1", 4)) {             /* сжатый (lzma.c): "RXZ1", размер, данные */
        u32 raw = tmp[4] | tmp[5] << 8 | tmp[6] << 16 | (u32)tmp[7] << 24;
        if (raw > EXT_MAX) { why = "/sys/ext.bin is too big"; return 0; }
        int got = rx_unpack(tmp, n, base, EXT_MAX);
        if (got != (int)raw) { why = "/sys/ext.bin is broken (can not unpack)"; return 0; }
        n = got;
    } else if (n > 0) memcpy(base, tmp, n);               /* старый, несжатый */
    if (n < (int)sizeof(struct ext_header)) { why = "the file /sys/ext.bin is missing"; return 0; }
    const struct ext_header *h = (const struct ext_header *)base;
    if (h->magic != EXT_MAGIC) { why = "/sys/ext.bin is broken"; return 0; }
    if (h->build_id != BUILD_ID) { why = "/sys/ext.bin is from another build of the kernel"; return 0; }
    if (h->bss_end > EXT_BASE + EXT_MAX || h->bss_start < EXT_BASE) { why = "/sys/ext.bin is too big"; return 0; }
    memset((void *)h->bss_start, 0, h->bss_end - h->bss_start);
    E = h->api;
    return n;
}

/* (4.7) свет пропал посреди обновления — модуль этого ядра может лежать ещё (или уже) в соседней папке (update.c) */
int ext_load(void)
{
    int n = load_from("/sys/ext.bin");
    if (!n) n = load_from("/sys/prev/ext.bin");
    if (!n) n = load_from("/sys/new/ext.bin");
    if (n) kbd_op(KBD_LOAD, 0, 0);
    return n;
}

int ext_ready(void) { return E != 0; }


static void missing(void)
{
    set_color(LIGHTRED, BLACK);
    kprintf("This part of Runix is in the module /sys/ext.bin: %s.\n", why);
    set_color(LIGHTGRAY, BLACK);
}

/* Заглушки: зовут модуль, если он есть */
void cmd_get(char *a)       { if (E) E->cmd_get(a); else missing(); }
void cmd_install(char *a)   { if (E) E->cmd_install(a); else missing(); }
void cmd_tlscheck(char *a)  { if (E) E->cmd_tlscheck(a); else missing(); }
void game_blocks(void)      { if (E) E->game_blocks(); else missing(); }
void game_guess(void)       { if (E) E->game_guess(); else missing(); }
void game_paddle(void)      { if (E) E->game_paddle(); else missing(); }
void game_piano(void)       { if (E) E->game_piano(); else missing(); }
void game_snake(void)       { if (E) E->game_snake(); else missing(); }
void game_xo(void)          { if (E) E->game_xo(); else missing(); }
int  image_decode(const u8 *d, int len, u8 **rgb, int *w, int *h, const char **err)
{
    if (E) return E->image_decode(d, len, rgb, w, h, err);
    *err = "the picture module /sys/ext.bin is not loaded";
    return 0;
}
int  tls_connect(const char *host)                     { return E ? E->tls_connect(host) : 0; }
int  tls_connect_retry(const char *h, int (*rc)(void)) { return E ? E->tls_connect_retry(h, rc) : 0; }
const char *tls_error(void)                            { return E ? E->tls_error() : "no module"; }
int  tls_read(u8 *b, int max, int t)                   { return E ? E->tls_read(b, max, t) : -1; }
int  tls_write(const void *d, int n)                   { return E ? E->tls_write(d, n) : 0; }
void tls_close(void)                                   { if (E) E->tls_close(); }
void web_browser(void)                                 { if (E) E->web_browser(); else missing(); }
void web_set_url(const char *u)                        { if (E) E->web_set_url(u); }
void webw_draw(int x, int y, int w, int h)
{
    if (E) { E->webw_draw(x, y, w, h); return; }
    gfx_text(x + 6, y + 6, "The browser is in /sys/ext.bin:", RED);
    gfx_text(x + 6, y + 18, why, RED);
}
void webw_click(int x, int y)                          { if (E) E->webw_click(x, y); }
void webw_hover(int x, int y)                          { if (E) E->webw_hover(x, y); }
int  webw_animating(void)                              { return E ? E->webw_animating() : 0; }
void notepad_tick(void)                                { if (E) E->notepad_tick(); }
int  clock_auto(void)                                  { return E ? E->clock_auto() : 0; }
void weather_widget_refresh(void)                      { if (E) E->weather_widget_refresh(); }
int  weather_widget_draw(int x, int y, int w)          { return E ? E->weather_widget_draw(x, y, w) : 0; }
int  macclip_get(char *out, int max)                   { return E ? E->macclip_get(out, max) : -1; }
int  macclip_put(const char *t, int len)               { return E ? E->macclip_put(t, len) : 0; }
void web_tick(void)                                    { if (E) E->web_tick(); }
/* перенесены из ядра в модуль */
void cmd_ruinst(char *a)                               { if (E) E->cmd_ruinst(a); else missing(); }
void cmd_git(char *a)                                  { if (E) E->cmd_git(a); else missing(); }
void cmd_wpatest(char *a)                              { if (E) E->cmd_wpatest(a); else missing(); }
void wlan_cmd(char *a)                                 { if (E) E->wlan_cmd(a); else missing(); }
int wlan_ui(int op, int x, int y, int w)               { return E ? E->wlan_ui(op, x, y, w) : 0; }
void bt_cmd(char *a)                                   { if (E) E->bt_cmd(a); else missing(); }
void bt_boot(void)                                     { if (E) E->bt_boot(); }
void cmd_server(char *a)                               { if (E) E->cmd_server(a); else missing(); }   /* (3.5) */
void server_boot(void)                                 { if (E) E->server_boot(); }
int  update_get(const char *n, u8 **d)                 { return E ? E->update_get(n, d) : -1; }   /* (3.6) */
void home_xts(const u8 *k, u16 f, u32 i, u8 *d, int e)  { if (E) E->home_xts(k, f, i, d, e); }      /* (4.1) */
void cmd_homelock(char *a)                             { if (E) E->cmd_homelock(a); else kprintf("Needs /sys/ext.bin\n"); }
void home_unlock(const char *n, const char *p)                                       /* при входе модуля может ещё не быть */
{
    if (!n) return;
    if (!E) ext_load();
    if (E) E->home_unlock(n, p);
}
void home_rewrap(const char *n, const char *p)         { if (E) E->home_rewrap(n, p); }
void cmd_voice(char *a)                                { if (E) E->cmd_voice(a); else missing(); }   /* (3.4) */
void voice_hotkey(void)                                { if (E) E->voice_hotkey(); else notify("Voice is in /sys/ext.bin"); }
void wifi_draw_bars(int x, int y, int rssi, int known) { if (E) E->wifi_fan(x, y, known ? wifi_bars(rssi) : 0); }   /* (4.5) */
void cmd_fan(char *a)                                  { if (E) E->cmd_fan(a); else missing(); }   /* (4.5) */
void cmd_print(char *a)                                { if (E) E->cmd_print(a); else missing(); }
void store_draw(int x, int y, int w, int h)            { if (E) E->store_draw(x, y, w, h); else gfx_text(x + 6, y + 6, "Needs /sys/ext.bin", RED); }
void store_click(int x, int y)                         { if (E) E->store_click(x, y); }
int  store_key(int k)                                  { return E ? E->store_key(k) : 0; }
void calc_draw(int x, int y, int w, int h)             { if (E) E->calc_draw(x, y, w, h); else gfx_text(x + 6, y + 6, "Needs /sys/ext.bin", RED); }
void calc_click(int x, int y)                          { if (E) E->calc_click(x, y); }
int  calc_key(int k)                                   { return E ? E->calc_key(k) : 0; }
int  calc_eval(const char *s, char *out, const char **err)
{
    if (E) return E->calc_eval(s, out, err);
    *err = "the calculator is in /sys/ext.bin";
    return 0;
}
int  calc_get_degrees(void)                            { return E ? E->calc_get_degrees() : 0; }
void calc_set_degrees(int on)                          { if (E) E->calc_set_degrees(on); }
void cmd_httpd(char *a)                                { if (E) E->cmd_httpd(a); else missing(); }
void cmd_pack(char *a)                                 { if (E) E->cmd_pack(a); else missing(); }
void cmd_unpack(char *a)                               { if (E) E->cmd_unpack(a); else missing(); }
void cmd_zip(char *a)                                  { if (E) E->cmd_zip(a); else missing(); }     /* (4.4) */
void cmd_unzip(char *a)                                { if (E) E->cmd_unzip(a); else missing(); }
int  zip_extract(const char *a, const char *d, int l, int v) { return E ? E->zip_extract(a, d, l, v) : -1; }
int  zip_create1(const char *a, const char *p)         { return E ? E->zip_create1(a, p) : -1; }
int  zip_skipped(void)                                 { return E ? E->zip_skipped() : 0; }
void zip_default_dest(const char *a, char *d)          { if (E) E->zip_default_dest(a, d); else { ksprintf(d, "%s_files", a); } }
int  pak_create(const char *a, const char *p)          { return E ? E->pak_create(a, p) : -1; }
void pak_default_dest(const char *a, char *d)          { if (E) E->pak_default_dest(a, d); else d[0] = 0; }
const char *pak_error(void)                            { return E ? E->pak_error() : "needs /sys/ext.bin"; }
int  pak_extract(const char *a, const char *d, int l, int v) { return E ? E->pak_extract(a, d, l, v) : -1; }
void video_open(const char *p)                         { if (E) E->video_open(p); }
void video_open_url(const char *u)                     { if (E) E->video_open_url(u); }
void video_closed(void)                                { if (E) E->video_closed(); }
int  video_inline_on(void)                             { return E ? E->video_inline_on() : 0; }
void video_inline_stop(void)                           { if (E) E->video_inline_stop(); }
void gifrec_set_mp4(int on)                            { if (E) E->gifrec_set_mp4(on); }
void web_mem_lend(int on)                              { if (E) E->web_mem_lend(on); }
int  web_mem_lent_get(void)                            { return E ? E->web_mem_lent_get() : 0; }
void tube_open(void)                                   { if (E) E->tube_open(); }
void tube_draw(int x, int y, int w, int h)             { if (E) E->tube_draw(x, y, w, h); else gfx_text(x + 6, y + 6, "Needs /sys/ext.bin", RED); }
void tube_click(int x, int y)                          { if (E) E->tube_click(x, y); }
int  tube_key(int k)                                   { return E ? E->tube_key(k) : 0; }
void video_draw(int x, int y, int w, int h)            { if (E) E->video_draw(x, y, w, h); else gfx_text(x + 6, y + 6, "Needs /sys/ext.bin", RED); }
void video_click(int x, int y)                         { if (E) E->video_click(x, y); }
int  video_key(int k)                                  { return E ? E->video_key(k) : 0; }
int  video_animating(void)                             { return E ? E->video_animating() : 0; }
void cmdr_open(void)                                   { if (E) E->cmdr_open(); }
void cmdr_draw(int x, int y, int w, int h)             { if (E) E->cmdr_draw(x, y, w, h); else gfx_text(x + 6, y + 6, "Needs /sys/ext.bin", RED); }
void cmdr_click(int x, int y)                          { if (E) E->cmdr_click(x, y); }
int  cmdr_key(int k)                                   { return E ? E->cmdr_key(k) : 0; }
void cmd_radio(char *a)                                { if (E) E->cmd_radio(a); else missing(); }
void extra_widgets_refresh(void)                       { if (E) E->extra_widgets_refresh(); }
int  extra_widget_draw(int k, int x, int y, int w)     { return E ? E->extra_widget_draw(k, x, y, w) : 0; }
int  extra_widgets_ok(void)                             { return E ? E->extra_widgets_ok() : 0; }
int  gifrec_start(int w, int h)                        { return E ? E->gifrec_start(w, h) : 0; }
void gifrec_frame(const u16 *b, int w, int h)          { if (E) E->gifrec_frame(b, w, h); }
int  gifrec_stop(const char *p, char *e)               { if (E) return E->gifrec_stop(p, e); ksprintf(e, "needs /sys/ext.bin"); return 0; }
int  gifrec_active(void)                               { return E ? E->gifrec_active() : 0; }
int  gifrec_full(void)                                 { return E ? E->gifrec_full() : 0; }
/* Paint и Просмотр (в модуле) */
void paint_click(int x, int y)                         { if (E) E->paint_click(x, y); }
void paint_drag(int x, int y)                          { if (E) E->paint_drag(x, y); }
void paint_draw(int x, int y, int w, int h)            { if (E) E->paint_draw(x, y, w, h); else gfx_text(x + 6, y + 6, "Needs /sys/ext.bin", RED); }
int  paint_key(int k)                                  { return E ? E->paint_key(k) : 0; }
void paint_open(void)                                  { if (E) E->paint_open(); }
int  paint_pen(void)                                   { return E ? E->paint_pen() : 0; }
void paint_release(void)                               { if (E) E->paint_release(); }
void paint_set_file(const char *p)                     { if (E) E->paint_set_file(p); }
int  picture_copy(const char *p, u16 *d, int m, int *w, int *h) { return E ? E->picture_copy(p, d, m, w, h) : 0; }
int  picture_decode(const u8 *d, int n, u16 *o, int mw, int mh, int *w, int *h, const char **e)
{
    if (E) return E->picture_decode(d, n, o, mw, mh, w, h, e);
    *e = "the picture module /sys/ext.bin is not loaded";
    return 0;
}
int  picture_sniff(const u8 *d, int n)                 { return E ? E->picture_sniff(d, n) : 0; }
int  picture_thumb(const char *p, u16 *d, int tw, int th, int *w, int *h) { return E ? E->picture_thumb(p, d, tw, th, w, h) : 0; }
int  viewer_animating(void)                            { return E ? E->viewer_animating() : 0; }
void viewer_click(int x, int y)                        { if (E) E->viewer_click(x, y); }
void viewer_draw(int x, int y, int w, int h)           { if (E) E->viewer_draw(x, y, w, h); else gfx_text(x + 6, y + 6, "Needs /sys/ext.bin", RED); }
int  viewer_key(int k)                                 { return E ? E->viewer_key(k) : 0; }
void viewer_open(const char *p)                        { if (E) E->viewer_open(p); }
const char *viewer_path(void)                          { return E ? E->viewer_path() : ""; }
int  webw_key(int k)                                   { return E ? E->webw_key(k) : 0; }
void weather_draw(int x, int y, int w, int h)
{
    if (E) { E->weather_draw(x, y, w, h); return; }
    gfx_text(x + 6, y + 6, "Weather is in /sys/ext.bin:", RED);
    gfx_text(x + 6, y + 18, why, RED);
}
void weather_click(int x, int y)                       { if (E) E->weather_click(x, y); }
int  weather_key(int k)                                { return E ? E->weather_key(k) : 0; }
int  screenshot_save(const char *path)                  { return E ? E->screenshot_save(path) : 0; }
void cmd_usbdisk(char *arg)                            { if (E) E->cmd_usbdisk(arg); else missing(); }
int  usbfs_mounted(void)                                { return E ? E->usbfs_mounted() : 0; }
int  usbfs_list(const char *p, struct fs_item *it, int m) { return E ? E->usbfs_list(p, it, m) : -1; }
int  usbfs_stat(const char *p, u32 *sz)                 { return E ? E->usbfs_stat(p, sz) : 0; }
int  usbfs_read(const char *p, void *b, int m)          { return E ? E->usbfs_read(p, b, m) : -1; }
int  usbfs_read_at(const char *p, u32 o, void *b, int n) { return E ? E->usbfs_read_at(p, o, b, n) : -1; }
int  usbfs_append(const char *p, const void *b, int n, int c) { return E ? E->usbfs_append(p, b, n, c) : 0; }
int  usbfs_write(const char *p, const void *b, int n)   { return E ? E->usbfs_write(p, b, n) : 0; }
int  usbfs_mkdir(const char *p)                         { return E ? E->usbfs_mkdir(p) : 0; }
int  usbfs_remove(const char *p)                        { return E ? E->usbfs_remove(p) : 0; }
const char *usbfs_error(void)                           { return E ? E->usbfs_error() : "no module"; }
int  ehci_init(void)                                    { return E ? E->ehci_init() : 0; }
int  ehci_disk_present(void)                            { return E ? E->ehci_disk_present() : 0; }
u32  ehci_disk_sectors(void)                            { return E ? E->ehci_disk_sectors() : 0; }
int  ehci_disk_read(u32 l, int c, void *b)              { return E ? E->ehci_disk_read(l, c, b) : 0; }
int  ehci_disk_write(u32 l, int c, const void *b)       { return E ? E->ehci_disk_write(l, c, b) : 0; }
const char *ehci_info(void)                             { return E ? E->ehci_info() : ""; }
int  xhci_init(void)                                    { return E ? E->xhci_init() : 0; }
int  xhci_disk_present(void)                            { return E ? E->xhci_disk_present() : 0; }
u32  xhci_disk_sectors(void)                            { return E ? E->xhci_disk_sectors() : 0; }
int  xhci_disk_read(u32 l, int c, void *b)              { return E ? E->xhci_disk_read(l, c, b) : 0; }
int  xhci_disk_write(u32 l, int c, const void *b)       { return E ? E->xhci_disk_write(l, c, b) : 0; }
const char *xhci_info(void)                             { return E ? E->xhci_info() : ""; }
int  xhci_hid_count(void)                               { return E ? E->xhci_hid_count() : 0; }
void player_draw(int x, int y, int w, int h)            { if (E) E->player_draw(x, y, w, h); else gfx_text(x + 6, y + 6, "The player is in /sys/ext.bin", RED); }
void player_click(int x, int y)                         { if (E) E->player_click(x, y); }
int  player_key(int k)                                  { return E ? E->player_key(k) : 0; }
int  player_busy(void)                                  { return E ? E->player_busy() : 0; }
int  wav_open(const char *p)                            { return E ? E->wav_open(p) : 0; }
int  wav_play(void)                                     { return E ? E->wav_play() : 0; }
void cmd_wav(char *arg)                                 { if (E) E->cmd_wav(arg); else missing(); }
void notepad_open(const char *p)                        { if (E) E->notepad_open(p); }
void notepad_draw(int x, int y, int w, int h)           { if (E) E->notepad_draw(x, y, w, h); else gfx_text(x + 6, y + 6, "Notepad is in /sys/ext.bin", RED); }
void notepad_click(int x, int y)                        { if (E) E->notepad_click(x, y); }
void notepad_drag(int x, int y)                         { if (E) E->notepad_drag(x, y); }
int  notepad_key(int k)                                 { return E ? E->notepad_key(k) : 0; }
int  notepad_ask_close(void)                            { return E ? E->notepad_ask_close() : 0; }
int  png_save(const char *p, const u16 *px, int w, int h) { return E ? E->png_save(p, px, w, h) : 0; }
void cmd_update(char *arg)                              { if (E) E->cmd_update(arg); else missing(); }
int  macfs_available(void)                              { return E ? E->macfs_available() : 0; }
int  macfs_list(const char *p, struct fs_item *it, int m) { return E ? E->macfs_list(p, it, m) : -1; }
int  macfs_stat(const char *p, u32 *sz)                 { return E ? E->macfs_stat(p, sz) : 0; }
int  macfs_read(const char *p, void *b, int m)          { return E ? E->macfs_read(p, b, m) : -1; }
int  macfs_read_at(const char *p, u32 o, void *b, int n) { return E ? E->macfs_read_at(p, o, b, n) : -1; }
int  macfs_write_at(const char *p, u32 o, const void *b, int n, int c) { return E ? E->macfs_write_at(p, o, b, n, c) : 0; }
int  macfs_write(const char *p, const void *b, int n)   { return E ? E->macfs_write(p, b, n) : 0; }
int  macfs_mkdir(const char *p)                         { return E ? E->macfs_mkdir(p) : 0; }
int  macfs_remove(const char *p)                        { return E ? E->macfs_remove(p) : 0; }
const char *macfs_error(void)                           { return E ? E->macfs_error() : "no module"; }
const char *notepad_path(void)                          { return E ? E->notepad_path() : ""; }
void fatfs_select(int d)                                { if (E) E->fatfs_select(d); }
int  crypto_op(int op, u32 *a)                          { return E ? E->crypto_op(op, a) : -1; }
int  wav_listen_start(void)                              { return E ? E->wav_listen_start() : 0; }
int  wav_listen_poll(void)                               { return E ? E->wav_listen_poll() : 0; }
const u8 *wav_listen_stop(int *n)                        { if (E) return E->wav_listen_stop(n); *n = 0; return 0; }
void sheet_open(const char *p)                          { if (E) E->sheet_open(p); }
void sheet_draw(int x, int y, int w, int h)             { if (E) E->sheet_draw(x, y, w, h); else gfx_text(x + 6, y + 6, "Table is in /sys/ext.bin", RED); }
void sheet_click(int x, int y)                          { if (E) E->sheet_click(x, y); }
int  sheet_key(int k)                                   { return E ? E->sheet_key(k) : 0; }
int  sheet_modified(void)                               { return E ? E->sheet_modified() : 0; }
void cmd_pdf(char *arg)                                 { if (E) E->cmd_pdf(arg); else missing(); }
void pdf_open(const char *p)                            { if (E) E->pdf_open(p); }
void composer_draw(int x, int y, int w, int h)          { if (E) E->composer_draw(x, y, w, h); else gfx_text(x + 6, y + 6, "Composer is in /sys/ext.bin", RED); }
void composer_click(int x, int y)                       { if (E) E->composer_click(x, y); }
int  composer_key(int k)                                { return E ? E->composer_key(k) : 0; }
void mail_draw(int x, int y, int w, int h)              { if (E) E->mail_draw(x, y, w, h); else gfx_text(x + 6, y + 6, "Mail is in /sys/ext.bin", RED); }
void mail_click(int x, int y)                           { if (E) E->mail_click(x, y); }
int  mail_key(int k)                                    { return E ? E->mail_key(k) : 0; }
int  web_fetch_big(const char *u, u8 **d)               { return E ? E->web_fetch_big(u, d) : -1; }
int  update_check(char *v)                              { return E ? E->update_check(v) : 0; }
int  image_gif_frames(const u8 *d, int n, int (*cb)(const u8 *, int, int, int), const char **err)
{
    if (E) return E->image_gif_frames(d, n, cb, err);
    *err = "the picture module /sys/ext.bin is not loaded";
    return 0;
}

int  rtl_init(void)                                     { return E ? E->rtl_init() : 0; }              /* (4.4) Realtek */
void rtl_mac(u8 *m)                                     { E->rtl_mac(m); }
int  rtl_send(const void *f, int n)                     { return E->rtl_send(f, n); }
int  rtl_receive(void *f, int n)                        { return E->rtl_receive(f, n); }
const char *rtl_name(void)                              { return E->rtl_name(); }
void usb_rescan(void)                                   { if (E) E->usb_rescan(); }                      /* (4.7) сеть по USB и устройства на ходу */
int  unet_init(void)                                    { return E ? E->unet_init() : 0; }
void unet_mac(u8 *m)                                    { E->unet_mac(m); }
int  unet_send(const void *f, int n)                    { return E->unet_send(f, n); }
int  unet_receive(void *f, int n)                       { return E->unet_receive(f, n); }
const char *unet_name(void)                             { return E->unet_name(); }
void unet_info(void)                                    { if (E) E->unet_info(); }
int  lan_init(void)                                     { return E ? E->lan_init() : 0; }              /* (4.7) новые проводные */
void lan_mac(u8 *m)                                     { E->lan_mac(m); }
int  lan_send(const void *f, int n)                     { return E->lan_send(f, n); }
int  lan_receive(void *f, int n)                        { return E->lan_receive(f, n); }
const char *lan_name(void)                              { return E->lan_name(); }
void lan_info(void)                                     { if (E) E->lan_info(); }
int  bcm_init(void)                                     { return E ? E->bcm_init() : 0; }              /* (4.7) Broadcom */
void bcm_mac(u8 *m)                                     { E->bcm_mac(m); }
int  bcm_send(const void *f, int n)                     { return E->bcm_send(f, n); }
int  bcm_receive(void *f, int n)                        { return E->bcm_receive(f, n); }
void bcm_stats(char *s, int n)                          { if (E) E->bcm_stats(s, n); }
/* (4.5) Руни (runi.c) — в модуле: в 32-битном ядре освободилось ~25 КБ. У 64-битного наоборот: место есть
   в ядре, а на дискете Live CD для большего модуля его нет — там runi.c остаётся в ядре (make64.sh) */
#ifndef __x86_64__
void cmd_runi(char *a)                                 { if (E) E->cmd_runi(a); else missing(); }
int  runi_try(const char *s)                           { return E ? E->runi_try(s) : 0; }
int  runi_installed(void)                              { return E ? E->runi_installed() : 0; }
const char *runi_path(void)                            { return E ? E->runi_path() : 0; }
void runi_open(void)                                   { if (E) E->runi_open(); else missing(); }
void runi_win_open(void)                               { if (E) E->runi_win_open(); }
void runi_draw(int x, int y, int w, int h)             { if (E) E->runi_draw(x, y, w, h); else gfx_text(x + 6, y + 6, "Needs /sys/ext.bin", RED); }
void runi_click(int x, int y)                          { if (E) E->runi_click(x, y); }
int  runi_key(int k)                                   { return E ? E->runi_key(k) : 0; }
int  runi_reply(const char *q, char *o, int n)         { return E ? E->runi_reply(q, o, n) : 0; }
#endif
long kbd_op(int op, long a, long b)                     { return E ? E->kbd_do(op, a, b) : op == KBD_KEY ? -1 : 0; }   /* (4.5) раскладки: kbdlay.c */
