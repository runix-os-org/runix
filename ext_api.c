/* ============================================================
   ext_api.c — "паспорт" модуля /sys/ext.bin: что в нём есть.
   Ядро загружает модуль в память (ext.c), проверяет заголовок и
   дальше вызывает функции модуля через эту таблицу.
   В модуле: браузер, HTTPS (шифрование и сертификаты), картинки
   PNG/JPEG, консольные игры и установщик.
   ============================================================ */
#include "runix.h"

extern char __ext_bss_start[], __ext_bss_end[];

static const struct ext_api api = {
    cmd_get, cmd_install, cmd_tlscheck,
    game_blocks, game_guess, game_paddle, game_piano, game_snake, game_xo,
    image_decode,
    tls_connect, tls_read, tls_write, tls_close,
    web_browser, web_set_url, webw_draw, webw_click, webw_key,
    weather_draw, weather_click, weather_key,
    screenshot_save,
    image_gif_frames,
    cmd_usbdisk,
    usbfs_mounted, usbfs_list, usbfs_stat, usbfs_read, usbfs_read_at, usbfs_append, usbfs_write, usbfs_mkdir, usbfs_remove, usbfs_error,
    ehci_init, ehci_disk_present, ehci_disk_sectors, ehci_disk_read, ehci_disk_write, ehci_info,
    xhci_init, xhci_disk_present, xhci_disk_sectors, xhci_disk_read, xhci_disk_write, xhci_info, xhci_hid_count,
    player_draw, player_click, player_key, player_busy, wav_open, wav_play, cmd_wav,
    notepad_open, notepad_draw, notepad_click, notepad_drag, notepad_key, notepad_ask_close,
    png_save,
    cmd_update,
    macfs_available, macfs_list, macfs_stat, macfs_read, macfs_write, macfs_read_at, macfs_write_at, macfs_mkdir, macfs_remove, macfs_error,
    notepad_path,
    fatfs_select,
    sheet_open, sheet_draw, sheet_click, sheet_key, sheet_modified,
    cmd_pdf, pdf_open,
    composer_draw, composer_click, composer_key,
    mail_draw, mail_click, mail_key,
    web_fetch_big, update_check,
    webw_hover,
    webw_animating,
    notepad_tick,
    weather_widget_refresh, weather_widget_draw,
    macclip_get, macclip_put,
    web_tick,
    cmd_ruinst, store_draw, store_click, store_key,
    calc_draw, calc_click, calc_key, calc_eval, calc_get_degrees, calc_set_degrees,
    cmd_httpd, cmd_pack, cmd_unpack, pak_create, pak_default_dest, pak_error, pak_extract,
    cmd_radio,
    cmdr_open, cmdr_draw, cmdr_click, cmdr_key,
    extra_widgets_refresh, extra_widget_draw, extra_widgets_ok,
    gifrec_start, gifrec_frame, gifrec_stop, gifrec_active, gifrec_full,
    paint_click, paint_drag, paint_draw, paint_key, paint_open, paint_pen, paint_release, paint_set_file,
    picture_copy, picture_decode, picture_sniff, picture_thumb,
    viewer_animating, viewer_click, viewer_draw, viewer_key, viewer_open, viewer_path,
    video_open, video_draw, video_click, video_key, video_animating,
    video_open_url,
    tube_open, tube_draw, tube_click, tube_key,
    tls_connect_retry,
    tls_error,
    video_closed,
    video_inline_on,
    video_inline_stop,
    gifrec_set_mp4,
    web_mem_lend,
    web_mem_lent_get,
    cmd_git,
    cmd_print,
    cmd_wpatest,
    wlan_cmd,
    bt_cmd, bt_boot,
    cmd_voice, voice_hotkey,
    cmd_server, server_boot,
    update_get,
    home_xts, cmd_homelock, home_unlock, home_rewrap,
    crypto_op,
    wav_listen_start, wav_listen_poll, wav_listen_stop,
    cmd_zip, cmd_unzip, zip_extract, zip_create1, zip_skipped, zip_default_dest,
    rtl_init, rtl_mac, rtl_send, rtl_receive, rtl_name,
    wlan_ui,
    cmd_runi, runi_try, runi_installed, runi_path, runi_open, runi_win_open, runi_draw, runi_click, runi_key,
};

__attribute__((section(".ext_header"), used))
const struct ext_header ext_header = {
    EXT_MAGIC, BUILD_ID, (unsigned long)__ext_bss_start, (unsigned long)__ext_bss_end, &api,
};
