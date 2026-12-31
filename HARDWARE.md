# Hardware / Оборудование

Real = tested on a real computer. VM = tested only in a virtual machine. No = written, not tested on the device.
To add a line, open an issue "Hardware report". / Чтобы добавить строку, создайте issue «Hardware report».

| Device / Устройство | PCI | Driver / Драйвер | Tested / Проверено |
|---|---|---|---|
| AMD PCnet | 1022:2000 | pcnet.c | VM |
| Intel PRO/1000 | 8086:100E and others | e1000.c | VM |
| Realtek 8139 / 8169 / 8168 / 810x | 10EC:8139, 8136, 8161–8169 | rtl.c | please report |
| Broadcom BCM5906 | 14E4:1712, 1713 | bcm.c | please report |
| Atheros AR5xxx Wi-Fi | 168C:0007–001D | ath/ | experimental, please report |
| Atheros 802.11n: AR5416, AR9160, AR9280, AR9285, AR9287, AR2427, AR9300, AR9485 | 168C:0023, 0024, 0027, 0029–002E, 0030, 0032 | ath9/ | No |
| Realtek RTL8180 / RTL8185 Wi-Fi | 10EC:8180, 8185 | rtl/ | No |
| Intel Wi-Fi 3160–9260, AX200/AX210 | see iwm/, iwx/ | iwm/, iwx/ | No |
| Realtek Wi-Fi RTL8723D, 8821C, 8822B/C, 8851B, 8852A/B/C | see rtw88/, rtw89/ | rtw88/, rtw89/ | No |
| MediaTek MT7921, MT7922, MT7925 | see mwx/ | mwx/ | No |
| Broadcom BCM4350–4371, 43570, 43602 Wi-Fi | see bwfm/ | bwfm/ | No |
| Broadcom BCM4360, 4352, 43142, 4331 Wi-Fi | see wl/ | wl/ (the closed driver is downloaded by the owner) | No |
| Intel I219–I226, Realtek 2.5–10 Gbit | see lan/ | lan/ | 82574 in VM, others No |
| USB network: ECM, NCM, RNDIS, AX88179 | USB | usbnet.c | ECM and RNDIS in VM |
| USB webcams (UVC) | USB | uvc.c | No |
| I2C touchpads | ACPI PNP0C50 | i2ctp.c | No |
| Intel HD/UHD/Iris 2010–2022, Radeon 2005–2014: backlight, picture size | see igpu/, radeon/ | igpu/, radeon/ | No |

"No" for the new drivers means: tested only with simulated devices. / «No» у новых драйверов: проверены только на моделях устройств.

## Wanted / Нужны

- Testers with the Wi-Fi cards above: run `wifi scan`, then `wifi debug`, and send a photo.
