# Runix

A small operating system with its own kernel in C, written from scratch. Site: https://runix-os.org

Небольшая операционная система со своим ядром на C, написанным с нуля.

## Build / Сборка

You need / нужны: `nasm`, `python3`, `i386-elf-gcc`, `i386-elf-binutils`; for 64-bit also `clang` and `x86_64-elf-binutils`.
Tested on macOS only. The scripts use macOS `stat -f` and `sed -i ''`, so on Linux they need small changes.
Проверено только на macOS. На Linux скрипты нужно немного поправить (`stat -f`, `sed -i ''`).

```
./make.sh           # 32-bit: build/kernel.bin, runix32.img
./make64.sh         # 64-bit, after make.sh
./make_iso.sh       # Live CD, 32-bit    (./make_iso.sh 64 for 64-bit)
./run.sh            # QEMU
```

Messages "нет места" (no room) are normal: not everything fits on a 1.44 MB floppy.
Your build has no signing key, so `update` will not accept it as an official update. This is intended.

## Help with drivers / Помочь с драйверами

- [docs/DRIVERS.md](docs/DRIVERS.md) — how to write one / как написать драйвер
- [driver-template/mynet.c](driver-template/mynet.c) — template / шаблон
- [HARDWARE.md](HARDWARE.md) — what works / что работает
- [CONTRIBUTING.md](CONTRIBUTING.md) — rules / правила

## Licence / Лицензия

GNU GPL version 2, see [LICENSE](LICENSE). Other people's code keeps its own licence: [THIRD-PARTY.md](THIRD-PARTY.md).
