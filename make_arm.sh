#!/bin/bash
# ============================================================
#  make_arm.sh — Runix для Raspberry Pi (от Pi 1 до Pi 5).
#  Исходники ПК не меняются: arm/prep.py делает их копию в buildarm/src,
#  "низ" — arm/boot.S и arm/hal.c. Компилятор — clang с Mac, компоновщик —
#  ld.lld из ~/RunixArmTools (zig). Сначала ./make.sh (программы, переводы, шрифты).
# ============================================================
set -e
cd "$(dirname "$0")"
ZIG=$HOME/RunixArmTools/ziglang/zig
LD="$ZIG ld.lld"
EXT_SRC=$(grep '^EXT_SRC=' make.sh | cut -d'"' -f2)
EXT_SRC="$EXT_SRC $(grep '^BOX_SRC=' make.sh | cut -d'"' -f2)"   # (4.6) на ARM коробки нет: разборщики — в модуле
BUILD_ID=$(( $(date +%s) / 2 * 2 )); [ "$1" = 32 ] && BUILD_ID=$((BUILD_ID + 1))   # чётный — 64 бита, нечётный — 32: чужой модуль ядро не возьмёт
# ./make_arm.sh — 64 бита (Pi 3, 4, 5); ./make_arm.sh 32 — старые (Pi 1, Zero, 2)
# ./make_arm.sh cloud — Runix Server для облака на ARM (Oracle Ampere A1), потом ./make_cloud.sh; нужен runix-server-clean.img
CLOUD=; SRCIMG=runix64-clean.img
if [ "$1" = 32 ]; then W=32; B=buildarm32; BOOT=boot32; CRT=crt32; OUT=kernel.img; CPU="-target armv6k-none-eabihf -mcpu=arm1176jzf-s -mfpu=vfpv2 -marm -fno-unwind-tables -fno-exceptions"
else W=64; B=buildarm; [ "$1" = cloud ] && { B=buildcloud; CLOUD=cloud; SRCIMG=runix-server-clean.img; }; BOOT=boot; CRT=crt0; OUT=kernel8.img; CPU="-target aarch64-unknown-none-elf -mcpu=cortex-a53"; fi
mkdir -p $B/o
python3 arm/prep.py . $B/src $W $CLOUD > $B/prep.log; if grep "НЕ ПЕРЕВЕДЕНО" $B/prep.log; then echo "ОШИБКА: незнакомый ассемблер x86"; exit 1; fi
export CF="$CPU -ffreestanding -fno-builtin -nostdlib -fno-pic -fstack-protector-strong -fno-asynchronous-unwind-tables -std=gnu99 -Wno-everything -DBUILD_ID=$BUILD_ID -I$B/src -Iarm -I. -Os"
[ -n "$CLOUD" ] && { CPU="$CPU -DARM_CLOUD"; CF="$CF -DARM_CLOUD"; }
cp arm/hal.c $B/src/hal.c
if [ -n "$CLOUD" ]; then cp arm/cloud.c $B/src/ata.c; else cp arm/sd.c $B/src/ata.c; fi                                      # SD-карта — на месте ata.c
cp arm/xhci.c $B/src/xhci.c                                  # USB Pi 4 и 5 — на месте xhci.c
cp arm/dwc2.c $B/src/ehci.c                                  # USB Pi 3 — на месте ehci.c
[ $W = 32 ] && cp arm/rt32.c $B/src/rt32.c
clang $CPU -c arm/$BOOT.S -o $B/o/boot.o
rm -f $B/fail; ls $B/src/*.c | B=$B W=$W xargs -P3 -n1 bash -c 'f=$0; S=; case $f in */hal.c) S=-fno-stack-protector; [ "$W" = 64 ] && S="$S -mstrict-align";; */rt32.c) S="-fno-stack-protector -O2";; esac; clang $CF $S -c $f -o $B/o/$(basename ${f%.c}).o 2> $B/o/$(basename ${f%.c}).err || { echo "ОШИБКА: $f"; grep "error:" $B/o/$(basename ${f%.c}).err | head -4; touch $B/fail; }'
[ -f $B/fail ] && exit 1
OBJS="$B/o/boot.o"; EXT_OBJS=
for f in $B/src/*.c; do n=$(basename $f); case " $EXT_SRC " in *" $n "*) EXT_OBJS="$EXT_OBJS $B/o/${n%.c}.o";; *) OBJS="$OBJS $B/o/${n%.c}.o";; esac; done
[ $W = 32 ] && EXT_OBJS="$EXT_OBJS $B/o/rt32.o"
$LD -T arm/link.ld --no-warn-mismatch -o $B/kernel.elf $OBJS
nmz() { x86_64-elf-nm "$@"; }
nmz -g --defined-only $B/o/ext.o | awk '{print $3}' > $B/ext_stubs.txt
nmz -g --defined-only $B/kernel.elf | awk '{print $3" = 0x"$1";"}' | grep -v -w -F -f $B/ext_stubs.txt | grep -v '__aeabi_\|^rt_' > $B/kernel_syms.ld
$LD -T arm/ext.ld $B/kernel_syms.ld -o $B/ext.elf $EXT_OBJS
$ZIG objcopy -O binary $B/kernel.elf $B/kernel_raw.bin
$ZIG objcopy -O binary $B/ext.elf $B/ext.bin
sym() { nmz $1 | awk -v s=$2 '$3==s{print $1}'; }
echo "    ядро: файл $(stat -f%z $B/kernel_raw.bin), переменные до 0x$(sym $B/kernel.elf __bss_end); модуль до 0x$(sym $B/ext.elf __ext_bss_end)"
[ $((16#$(sym $B/kernel.elf __bss_end))) -le $((0x3F0000)) ] || { echo "ОШИБКА: ядро залезает в стек (0x3F0000)"; exit 1; }

echo "--- программы для ARM $W бита ---"
mkdir -p $B/prog $B/psrc; cp smiles.inc $B/; rm -f $B/prog/* $B/psrc/exe.c
PCF="$CPU -ffreestanding -fno-builtin -nostdlib -fno-pic -fstack-protector-strong -fno-asynchronous-unwind-tables -Os -Wno-everything -I$B/psrc"
python3 - $B/psrc $W <<'PY'
import glob, os, re, sys
for p in glob.glob('prog/*.c') + glob.glob('prog/*.h'):
    if p.endswith('/exe.c'): continue                       # (4.6) программы Windows — только для процессоров x86
    s = open(p, encoding='utf-8').read()
    s = s.replace('__asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");',
                  ('register long w0 __asm__("x0") = n, w1 __asm__("x1") = a, w2 __asm__("x2") = b, w3 __asm__("x3") = c; __asm__ volatile("svc #0x80" : "+r"(w0) : "r"(w1), "r"(w2), "r"(w3) : "memory"); r = (int)w0;').replace('"x', '"r' if sys.argv[2] == '32' else '"x'))
    if 'int $0x80' in s: sys.exit('ОШИБКА: системный вызов x86 в ' + p)
    open(os.path.join(sys.argv[1], os.path.basename(p)), 'w', encoding='utf-8').write(s)
PY
clang $CPU -c arm/$CRT.S -o $B/crt0.o; RT=; [ $W = 32 ] && RT=$B/o/rt32.o
for f in $B/psrc/*.c; do n=$(basename ${f%.c}); clang $PCF -c $f -o $B/prog/$n.o; $LD -T prog/prog.ld -o $B/prog/$n.elf $B/crt0.o $B/prog/$n.o $RT; $ZIG objcopy -O binary $B/prog/$n.elf $B/prog/$n.bin; done
echo "    программ: $(ls $B/prog/*.bin | wc -l | tr -d ' ')"

echo "--- образ диска и $OUT ---"
IMG=$B/runix-arm.img
cp $SRCIMG $IMG                                      # чистая система (make_iso.sh 64): переводы, шрифты, примеры
# (4.6) программы ПК (.rux) здесь не запустятся; сети на Pi пока нет — корни сертификатов и словарь Brotli не нужны, а место на диске нужно
for n in $(python3 tools/fsls.py $IMG 9999 | awk '$2 ~ /^\/bin\/.*\.rux$/ {print $2}') /sys/rux.sig $([ -z "$CLOUD" ] && echo /etc/ssl/roots.bin) /sys/brotli.dz; do python3 tools/fsput.py $IMG $n - >/dev/null 2>&1 || true; done
for n in /sys/ext.bin /sys/ext2.bin /sys/ath.bin /sys/esp.rxz /bin/hello64; do python3 tools/fsput.py $IMG $n - >/dev/null 2>&1 || true; done
python3 - $B/prog/*.bin <<'PY'
import sys, struct; sys.path.insert(0, 'tools'); import rzip                                        # сжать программы (RXZ1)
for p in sys.argv[1:]:
    d = open(p, 'rb').read(); z = b'RXZ1' + struct.pack('<I', len(d)) + rzip.compress(d, 9)
    m = b'@@RUNIX-WINDOW-APP@@\0'                                # метку окна ядро ищет прямо в файле: дописать после сжатого
    if m in d: z += m
    if len(z) < len(d): open(p, 'wb').write(z)
PY
for f in $B/prog/*.bin; do python3 tools/fsput.py $IMG /bin/$(basename ${f%.bin}) $f >/dev/null; done
python3 tools/rxl.py $B/ext.bin $B/ext.rxz
python3 tools/fsput.py $IMG /sys/ext.bin $B/ext.rxz
[ -z "$CLOUD" ] || python3 tools/fsput.py $IMG /sys/brotli.dz build/brotli.dz >/dev/null 2>&1 || echo "    /sys/brotli.dz не поместился"
python3 - $B $((16#$(sym $B/kernel.elf __load_size))) $OUT <<'PY'
import sys
b, n = sys.argv[1], int(sys.argv[2]); k = open(b + '/kernel_raw.bin', 'rb').read(); d = open(b + '/runix-arm.img', 'rb').read()
assert len(k) <= n and n % 16 == 0 and len(d) == 1474560, (len(k), n, len(d))
open(b + '/' + sys.argv[3], 'wb').write(k + bytes(n - len(k)) + d)
PY
[ "$(LC_ALL=C grep -a -c 'PRIVATE KEY' $B/$OUT)" = 0 ] || { echo "ОШИБКА: ключ в образе"; exit 1; }
echo "Готово: $B/$OUT ($(stat -f%z $B/$OUT) байт)"
