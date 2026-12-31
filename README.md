# Runix

A small operating system with its own kernel in C, written from scratch. Site: https://runix-os.org

Version / Версия: **4.6-NV** (New Year edition, новогодняя), 31.12.2026

Небольшая операционная система со своим ядром на C, написанным с нуля.

**[Make your own OS from Runix / Сделай свою ОС на базе Runix](docs/MAKE-YOUR-OS.md)**

<img src="docs/runix.png" width="49%" alt="Runix"> <img src="docs/playbox.png" width="49%" alt="PlayBox, a system made from Runix / система на базе Runix">

## What is inside / Что внутри

- Own kernel in C, 32 and 64 bit, BIOS and UEFI / Своё ядро на C, 32 и 64 бита, BIOS и UEFI
- Desktop with windows, settings, files and 40 languages / Рабочий стол, окна, настройки, файлы и 40 языков
- Browser with HTTPS and CSS, mail, network / Браузер с HTTPS и CSS, почта, сеть
- Games, BASIC, a store of programs / Игры, BASIC, Магазин программ

It is a hobby system, not a replacement for your main one. / Это система-увлечение, а не замена вашей основной.

## Your own OS in three steps / Своя ОС за три шага

1. Press **Fork** / Нажмите **Fork**.
2. Change the name and colours in `distro.conf` / Поменяйте имя и цвета в `distro.conf`.
3. Run `./make_os.sh`, or let GitHub build it: **Actions → Build → Run workflow** / Запустите `./make_os.sh` или пусть соберёт GitHub.

Details / Подробно: [docs/MAKE-YOUR-OS.md](docs/MAKE-YOUR-OS.md)

## Build / Сборка

Ubuntu, Debian:

```
sudo apt install nasm clang gcc gcc-multilib binutils xorriso openssl python3-pil ca-certificates qemu-system-x86
```

macOS, [MacPorts](https://www.macports.org):

```
sudo port install nasm i386-elf-gcc i386-elf-binutils x86_64-elf-binutils
python3 -m pip install pillow
```

Runix itself, without your name and colours / Сам Runix, без ваших имени и цветов:

```
./make.sh           # 32-bit: build/kernel.bin, runix32.img
./make64.sh         # 64-bit, after make.sh
./make_iso.sh       # Live CD, 32-bit    (./make_iso.sh 64 for 64-bit)
./run.sh            # QEMU
```

Messages "нет места" (no room) from `make.sh` are normal: not everything fits on a 1.44 MB floppy.
Your build has no official signing key, so `update` of Runix will not accept it. This is intended.
For the same reason it asks before it runs a built-in program ("not signed"). A system made with `make_os.sh` has its own key and does not ask.
Без официального ключа Runix спрашивает перед запуском встроенных программ. У системы из `make_os.sh` свой ключ, и она не спрашивает.

## Community / Сообщество

- Question, idea or your own system / Вопрос, идея или своя система: [Issues](https://github.com/runix-os-org/runix/issues/new/choose)
- A bot greets you first, then the author answers personally. It can take a long time. /
  Сначала поздоровается бот, потом автор ответит сам. Это может занять много времени.
- A place to start / С чего начать: add a card to [HARDWARE.md](HARDWARE.md), fix a translation in `tools/i18n`, make a game in `prog`.

## Help with drivers / Помочь с драйверами

- [docs/DRIVERS.md](docs/DRIVERS.md) — how to write one / как написать драйвер
- [driver-template/mynet.c](driver-template/mynet.c) — template / шаблон
- [HARDWARE.md](HARDWARE.md) — what works / что работает
- [CONTRIBUTING.md](CONTRIBUTING.md) — rules / правила

## Licence / Лицензия

GNU GPL version 2, see [LICENSE](LICENSE). Other people's code keeps its own licence: [THIRD-PARTY.md](THIRD-PARTY.md).
