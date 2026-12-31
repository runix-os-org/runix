#!/bin/bash
# ============================================================
#  make_usb.sh — образ флешки Runix (runix-usb.img): грузится и на
#  старых компьютерах (BIOS), и на новых (UEFI).
#
#    раздел 1 (тип 7E, секторы 1..2879) — вся система, как дискета:
#             BIOS грузит boot.asm, ядро копирует систему в память;
#    раздел 2 (тип EF, FAT) — \EFI\BOOT\BOOTX64.EFI (efi/bootx64.asm)
#             и RUNIX.IMG: UEFI запускает загрузчик, он — систему.
#
#  Сначала ./make.sh и ./make_iso.sh (он делает чистую дискету и efiboot.img).
#  Записать на флешку: dd if=runix-usb.img of=/dev/diskN bs=1m (осторожно!)
# ============================================================
set -e
cd "$(dirname "$0")"
. tools/env.sh              # инструменты: macOS и Linux
# ./make_usb.sh — 32 бита; ./make_usb.sh 64 — 64-битный Runix (после ./make_iso.sh 64)
# ./make_usb.sh test — флешка "Runix Test" (64 бита): при загрузке сама проверяет компьютер (selftest)
# ./make_usb.sh vcs  — флешка "Runix VCS" (64 бита) для приставки Atari VCS: только консоль, меню для джойстика (vcs.c)
TEST=0; [ "$1" = "test" ] && { TEST=1; set -- 64; }
[ "$1" = "vcs" ] && { TEST=2; set -- 64; }
[ "$1" = "server" ] && { TEST=3; set -- 64; }
[ "$1" = "kids" ] && { TEST=4; set -- 64; }        # (3.6) ./make_usb.sh kids  — флешка "Runix Kids" (после ./make_iso.sh kids)
[ "$1" = "retro" ] && { TEST=5; set --; }          # (3.6) ./make_usb.sh retro — флешка "Runix Retro" (после ./make_iso.sh retro)      # ./make_usb.sh server — флешка "Runix Server" (64 бита, server.c)
if [ "$1" = "64" ]; then CLEAN=runix64-clean.img; EFIIMG=build/iso64/efiboot.img; OUT=runix64-usb.img
else CLEAN=runix-clean.img; EFIIMG=build/iso/efiboot.img; OUT=runix-usb.img; fi
[ -f $CLEAN ] && [ -f $EFIIMG ] || { echo "Сначала ./make_iso.sh $1"; exit 1; }
if [ $TEST = 4 ] || [ $TEST = 5 ]; then         # Kids / Retro: готовый образ системы из make_iso.sh
    [ $TEST = 4 ] && F=kids || F=retro
    [ -f runix-$F-clean.img ] && [ -f build/iso$F/efiboot.img ] || { echo "Сначала ./make_iso.sh $F"; exit 1; }
    CLEAN=runix-$F-clean.img; EFIIMG=build/iso$F/efiboot.img; OUT=runix-$F-usb.img
elif [ $TEST != 0 ]; then                      # копия системы с отметкой (и для BIOS, и внутри UEFI-раздела)
    if [ $TEST = 1 ]; then MARK=selftest.on; NAME=runix-test; elif [ $TEST = 3 ]; then MARK=server.on; NAME=runix-server; else MARK=vcs.on; NAME=runix-vcs; fi
    cp $CLEAN build/$NAME.img
    printf 'on\n' > build/$MARK
    [ $TEST = 3 ] && for g in kolobok tanks chess jump race checkers battle invaders; do python3 tools/fsput.py build/$NAME.img /bin/$g.rux - >/dev/null 2>&1 || true; done   # (4.7) серверу игры не нужны, а место нужно
    python3 tools/fsput.py build/$NAME.img /$MARK build/$MARK >/dev/null
    python3 -c "
f=open('build/$NAME.img','r+b'); f.seek(100*512); s=bytearray(f.read(512))
if s[:8]!=b'RUNIXFS1': s=bytearray(512); s[:8]=b'RUNIXFS1'
s[27]=7; s[30]=1; s[55]=1   # цвет текста, без окна приветствия, сразу консоль (проверка / меню VCS начинается сама)
if '$MARK'=='vcs.on': s[42]=1   # Runix VCS — по-русски
f.seek(100*512); f.write(s); f.close()" 
    python3 tools/mkfat.py build/efiboot-$NAME.img EFI/BOOT/BOOTX64.EFI=build/BOOTX64.EFI RUNIX.IMG=build/$NAME.img STARTUP.NSH=efi/startup.nsh RUNIX.TXT=efi/runix.txt >/dev/null
    CLEAN=build/$NAME.img; EFIIMG=build/efiboot-$NAME.img; OUT=$NAME-usb.img
fi
if [ "$OUT" = runix64-usb.img ]; then              # (4.7) раздел 10 МБ, а не 4: чтобы на саму флешку влез файл драйвера Wi-Fi Broadcom (2,9 МБ, wl/setup.inc) и его копия
    SPC=8 SECTORS=20480 python3 tools/mkfat.py build/efiboot-usb64.img EFI/BOOT/BOOTX64.EFI=build/BOOTX64.EFI RUNIX.IMG=$CLEAN STARTUP.NSH=efi/startup.nsh RUNIX.TXT=efi/runix.txt $EXTRA_USB >/dev/null   # (4.7) EXTRA_USB="BIN/NEWYEAR=файл RUNI.NET=файл" — ещё файлы на саму флешку (/usb)
    EFIIMG=build/efiboot-usb64.img
fi
ESP_START=4096
A9F=build64/ath9.rxz; { [ "$1" = 64 ] || [ $TEST = 4 ]; } || A9F=build/ath9.rxz   # (4.5) драйвер Wi-Fi ath9k — в пустое место между разделами
J2F=${A9F/ath9/ext2}   # (4.7) модуль JavaScript — там же, с сектора 2880+320
ESP_SECT=$(( $(stat -f%z $EFIIMG) / 512 ))
TOTAL=$(( ESP_START + ESP_SECT ))
dd if=/dev/zero of=$OUT bs=512 count=$TOTAL 2>/dev/null
dd if=$CLEAN of=$OUT bs=512 count=2880 conv=notrunc 2>/dev/null
dd if=$EFIIMG of=$OUT bs=512 seek=$ESP_START conv=notrunc 2>/dev/null
python3 - $OUT $ESP_START $ESP_SECT $A9F $J2F <<'PY'
import sys, struct
f = open(sys.argv[1], 'r+b'); s = bytearray(f.read(512))
es, en = int(sys.argv[2]), int(sys.argv[3])
s[446:462] = bytes([0x80, 0, 2, 0, 0x7E, 0xFE, 0xFF, 0xFF]) + struct.pack('<II', 1, 2879)
s[462:478] = bytes([0x00, 0xFE, 0xFF, 0xFF, 0xEF, 0xFE, 0xFF, 0xFF]) + struct.pack('<II', es, en)
s[510:512] = b'\x55\xAA'
f.seek(0); f.write(s)
import re
z = open(sys.argv[4], 'rb').read(); m = open(sys.argv[4].replace('.rxz', '.bin'), 'rb').read()
assert len(z) + 512 <= 320 * 512, 'ath9.bin не помещается между разделами'
f.seek(2880 * 512); f.write((b'RATH9BIN' + struct.pack('<I', len(z)) + m[4:8]).ljust(512, b'\0') + z)
z = open(sys.argv[5], 'rb').read(); m = open(sys.argv[5].replace('.rxz', '.bin'), 'rb').read()
assert len(z) + 512 <= (es - 3200) * 512, 'ext2.bin не помещается между разделами'
f.seek(3200 * 512); f.write((b'RJS2-BIN' + struct.pack('<I', len(z)) + m[4:8]).ljust(512, b'\0') + z); f.close()   # wlan.c: ath9_load
PY
if [ $TEST = 0 ] || [ $TEST = 4 ]; then             # (4.7) прошивки и модули Wi-Fi — после раздела EFI (wlan.c: wfw_read)
    W=$(dirname $A9F); python3 tools/mkfw.py area $W/wifi-fw.bin $(python3 -c "import struct,sys;print(struct.unpack('<I',open(sys.argv[1],'rb').read()[4:8])[0])" $W/ath9.bin) wifi-fw rtw88.bin=$W/rtw88.rxz rtw89a.bin=$W/rtw89a.rxz rtw89b.bin=$W/rtw89b.rxz rtw89c.bin=$W/rtw89c.rxz iwx.bin=$W/iwx.rxz mwx.bin=$W/mwx.rxz bwfm.bin=$W/bwfm.rxz $([ -f $W/wl.rxz ] && echo wl.bin=$W/wl.rxz) lan.bin=$W/lan.rxz igpu.bin=$W/igpu.rxz radeon.bin=$W/radeon.rxz && cat $W/wifi-fw.bin >> $OUT
fi
echo "Готово: $OUT ($(stat -f%z $OUT) байт): BIOS и UEFI"
