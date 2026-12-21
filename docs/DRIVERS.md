# Writing a driver / Как написать драйвер

## English

1. Find the PCI id of the card: `lspci -nn` on Linux, or Device Manager on Windows.
2. Copy `driver-template/mynet.c` to the main folder, for example as `sis900.c`, and rename the functions.
   `make.sh` compiles every `*.c` file there by itself.
3. Declare the four functions in `runix.h` next to `pcnet_init`.
4. In `net.c` add the card to `raw_init`, `net_card_name`, `net_raw_send`, `net_raw_recv`, `nic_send` and `nic_receive`. Use the next free `nic` number.
5. Add the PCI id to `hwinfo.c`, so the system says that the card has a driver.
6. Run `./make.sh`, then `./run.sh`. QEMU emulates several old cards: `qemu-system-x86_64 -nic model=help` lists them.

Rules of the kernel:

- No C library. What exists is in `runix.h`: `kprintf`, `klog`, `memcpy`, `sleep_ms`, `inb`/`outb`, `pci_read`.
- Network drivers poll: no interrupts are needed.
- Physical and virtual addresses are the same. Memory-mapped registers must be mapped with `paging_map_4mb_nc`.
- The kernel stack is small. Do not put big arrays in functions, make them `static`.
- The kernel image is limited to 357376 bytes. If the driver is big, add its file to `EXT_SRC` in `make.sh`:
  it then goes to the module, and its functions are called through `ext.c` and `ext_api.c` (see `rtl.c`).
- A 64-bit build must work too: use `unsigned long` for addresses kept in variables.

Wi-Fi: `wlan.c` does scanning and WPA2 itself. A card driver only gives `struct wradio`: send a raw 802.11 frame,
receive one, switch the channel. See `ath9/glue9.c`.

## По-русски

1. Узнайте код PCI карты: `lspci -nn` в Linux или «Диспетчер устройств» в Windows.
2. Скопируйте `driver-template/mynet.c` в главную папку, например как `sis900.c`, и переименуйте функции.
   `make.sh` сам собирает все файлы `*.c` оттуда.
3. Объявите четыре функции в `runix.h` рядом с `pcnet_init`.
4. В `net.c` добавьте карту в `raw_init`, `net_card_name`, `net_raw_send`, `net_raw_recv`, `nic_send` и `nic_receive` со следующим свободным номером `nic`.
5. Добавьте код PCI в `hwinfo.c`, чтобы система писала, что драйвер есть.
6. Запустите `./make.sh`, потом `./run.sh`.

Главное о ядре:

- Библиотеки C нет, всё нужное объявлено в `runix.h`.
- Сетевые драйверы работают опросом, прерывания не нужны.
- Физический адрес равен обычному. Регистры в памяти подключает `paging_map_4mb_nc`.
- Стек маленький: большие массивы делайте `static`.
- Ядро не больше 357376 байт. Большой драйвер добавьте в `EXT_SRC` в `make.sh`, тогда он попадёт в модуль (пример: `rtl.c`, `ext.c`, `ext_api.c`).
- 64-битная сборка тоже должна работать: адреса храните в `unsigned long`.

Wi-Fi: поиск сетей и WPA2 уже есть в `wlan.c`. Драйвер карты даёт только `struct wradio`: отправить кадр, принять кадр, сменить канал. Пример — `ath9/glue9.c`.
