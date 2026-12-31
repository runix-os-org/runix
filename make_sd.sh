#!/bin/bash
# make_sd.sh — образ SD-карты Runix для Raspberry Pi (runix-rpi.img), после ./make_arm.sh
# FAT32 с официальной прошивкой Raspberry Pi (~/RunixArmTools/firmware) и kernel8.img
set -e
cd "$(dirname "$0")"
FW=$HOME/RunixArmTools/firmware; T=buildarm/sd; OUT=runix-rpi.img
[ -f buildarm/kernel8.img ] && [ -f buildarm32/kernel.img ] || { echo "Сначала ./make_arm.sh и ./make_arm.sh 32"; exit 1; }
rm -rf $T buildarm/sd.dmg; mkdir -p $T
cp -R $FW/. $T/; cp buildarm/kernel8.img arm/config.txt $T/; cp buildarm32/kernel.img $T/; cp buildarm32/kernel.img $T/kernel7.img   # одно ядро для Pi 1/Zero и Pi 2
hdiutil create -size 64m -fs "MS-DOS FAT32" -volname RUNIX -layout MBRSPUD buildarm/sd.dmg >/dev/null
M=$(hdiutil attach -nobrowse buildarm/sd.dmg | tail -1 | awk -F'\t' '{print $NF}')
COPYFILE_DISABLE=1 cp -RX $T/. "$M/"
rm -rf "$M/.fseventsd" "$M/.Spotlight-V100" "$M"/._* "$M"/overlays/._* 2>/dev/null || true
for f in kernel8.img kernel.img kernel7.img config.txt start.elf start4.elf bootcode.bin; do cmp "$T/$f" "$M/$f"; done
hdiutil detach "$M" >/dev/null
mv buildarm/sd.dmg $OUT
# раздел 2 (вид 7D, 128 МБ) — Runix для старых Pi (32 бита), раздел 3 (вид 7F) — для Pi 3, 4, 5: у каждого свои программы.
# Карта размечена на 1 ГБ, в образе — только начало раздела 3
python3 - $OUT buildarm32/runix-arm.img buildarm/runix-arm.img <<'PY'
import struct, sys
f = open(sys.argv[1], 'r+b'); m = bytearray(f.read(512))
st, n = struct.unpack('<II', m[446+8:446+16]); assert m[510:] == b'\x55\xaa' and m[446+4] in (0x0B, 0x0C), m[446:462].hex()
at = (st + n + 2047) // 2048 * 2048
for k, (path, kind, size) in enumerate(((sys.argv[2], 0x7D, 128 * 2048), (sys.argv[3], 0x7F, 0))):
    d = bytearray(open(path, 'rb').read()); size = size or 1024 * 2048 - at
    if d[51200:51208] != b'RUNIXFS1': d[51200:51712] = bytes(512); d[51200:51208] = b'RUNIXFS1'; d[51200 + 27] = 7   # сектор настроек (как fs_init)
    o = 446 + 16 * (k + 1)
    m[o:o+16] = b'\x00\xfe\xff\xff' + bytes([kind]) + b'\xfe\xff\xff' + struct.pack('<II', at, size)
    f.seek((at + 8) * 512); f.write(d); end = f.tell(); at += size
f.seek(0); f.write(m); f.truncate((end + 4194303) // 4194304 * 4194304)
PY
echo "Готово: $OUT ($(stat -f%z $OUT) байт)"
