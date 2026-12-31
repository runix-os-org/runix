/* ============================================================
   ext_api.c — "паспорт" модуля /sys/ext.bin: что в нём есть.
   Ядро загружает модуль в память (ext.c), проверяет заголовок и
   дальше вызывает функции модуля через эту таблицу.
   В модуле: браузер, HTTPS (шифрование и сертификаты), картинки
   PNG/JPEG, консольные игры и установщик.
   ============================================================ */
#include "runix.h"

extern char __ext_bss_start[], __ext_bss_end[];

/* (4.5) кто управляет вентилятором (acpi_mode — power.c, при входе включает thermal.c) */
extern int fan_set;
void cmd_fan(char *arg)
{
    if (!strncmp(arg, "test", 4)) { cmd_acpi("fan"); return; }           /* сравнить режимы: ath/aml.c, fan_study */
    if (!strncmp(arg, "wake", 4)) {                                       /* режим ACPI + _WAK: и вентилятор, и Wi-Fi (Acer 5315) */
        cmd_acpi("wake"); fan_set = 1;
        fs_write_file("/etc/fan.cfg", "w", 1);
        kprintf("ACPI mode, and the laptop thinks it woke up. Saved.\n");
        arg = "";
    }
    int want = !strncmp(arg, "bios", 4) ? 0 : !strncmp(arg, "acpi", 4) ? 1 : -1, m = acpi_mode(want), t = cpu_temp();
    fan_set = 1;
    if (want >= 0 && m == want) {
        if (want) fs_remove("/etc/fan.cfg");
        else if (!fs_write_file("/etc/fan.cfg", "b", 1)) kprintf("The choice is not saved: it works until reboot.\n");
    }
    if (want == 0 && m == 0 && wifi_connected && !machine_is_virtual()) ath_call(9, 0, 0);   /* BIOS мог погасить радио Wi-Fi: зажечь снова */
    if (m < 0) kprintf("This computer can not switch the fan control.\n");
    else kprintf("Fan: %s\n", m ? "ACPI mode (if the laptop gets hot, try: fan bios)" : "controlled by the BIOS (back: fan acpi)");
    if (want >= 0 && m >= 0 && m != want) kprintf("The BIOS did not switch the mode.\n");
    if (t > 0) kprintf("Processor: %d C\n", t);
    u32 i0 = task_idle_ticks(), t0 = timer_ticks();
    sleep_ms(1000);
    u32 dt = timer_ticks() - t0, di = task_idle_ticks() - i0;
    kprintf("The processor rests %u%% of the time\n", dt ? di * 100 / dt : 0);
}

/* (4.5) значок Wi-Fi: точка и три дуги веером, 13 x 10. Горят зелёным по силе сигнала (1..4); 0 — нет связи: серый, зачёркнут */
static void wifi_fan(int x, int y, int level)
{
    static const short si[5] = { -181, -98, 0, 98, 181 }, co[5] = { 181, 237, 256, 237, 181 };   /* sin и cos от -45 до 45 градусов, x256 */
    u16 off = rgb_color(150, 156, 172);                 /* видно и на тёмной панели, и на белом окне */
    int cx = x * 256 + 1600, cy = y * 256 + 2176;
    gfx_aa_disc(cx, cy, 300, level > 0 ? GREEN : off);
    for (int a = 0; a < 3; a++) {
        int r = 860 + a * 640;
        for (int k = 0; k < 4; k++)
            gfx_aa_line(cx + si[k] * r / 256, cy - co[k] * r / 256, cx + si[k + 1] * r / 256, cy - co[k + 1] * r / 256, 150, level > a + 1 ? GREEN : off);
    }
    if (!level) gfx_aa_line(x * 256 + 500, y * 256 + 300, x * 256 + 2700, y * 256 + 2400, 170, RED);
}
void wifi_draw_bars(int x, int y, int rssi, int known) { wifi_fan(x, y, known ? wifi_bars(rssi) : 0); }   /* для wlan.c (в ядре — ext.c) */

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
    weather_widget_refresh, clock_auto, weather_widget_draw,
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
    cmd_print, cmd_fan, wifi_fan,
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
    bcm_init, bcm_mac, bcm_send, bcm_receive, bcm_stats,
    usb_rescan, unet_init, unet_mac, unet_send, unet_receive, unet_name, unet_info,
    lan_init, lan_mac, lan_send, lan_receive, lan_name, lan_info,
    wlan_ui,
    cmd_runi, runi_try, runi_installed, runi_path, runi_open, runi_win_open, runi_draw, runi_click, runi_key,
    kbd_do,
    runi_reply,
};

__attribute__((section(".ext_header"), used))
const struct ext_header ext_header = {
    EXT_MAGIC, BUILD_ID, (unsigned long)__ext_bss_start, (unsigned long)__ext_bss_end, &api,
};
