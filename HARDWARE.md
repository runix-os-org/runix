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
| Atheros 802.11n: AR5416, AR9160, AR9280, AR9285, AR9287, AR2427 | 168C:0023, 0024, 0027, 0029–002E | ath9/ | No |
| Realtek RTL8180 / RTL8185 Wi-Fi | 10EC:8180, 8185 | rtl/ | No |

## Wanted / Нужны

- Atheros AR9300 and AR9485 (168C:0030, 0032): the receive path of these chips (EDMA) is missing in `ath9/`.
- Testers with the Wi-Fi cards above: run `wifi scan`, then `wifi debug`, and send a photo.
- Intel and Broadcom Wi-Fi need closed firmware or have only closed drivers.
