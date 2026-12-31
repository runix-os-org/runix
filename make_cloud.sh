#!/bin/bash
# make_cloud.sh — диск Runix Server для облачных машин ARM (Oracle Ampere A1): runix-cloud-arm.img, после ./make_arm.sh cloud
# Раздел 1 — EFI (загрузчик с ядром внутри), раздел 2 — Runix (1 ГБ), раздел 3 — Data (FAT32, 3 ГБ, папка /data)
set -e
cd "$(dirname "$0")"
ZIG=$HOME/RunixArmTools/ziglang/zig; B=buildcloud; OUT=runix-cloud-arm.img
CF="-target aarch64-unknown-windows -ffreestanding -fno-stack-protector -mgeneral-regs-only -std=gnu99 -Wno-everything -Os"
clang $CF -c arm/cloudboot.c -o $B/cloudboot.o
(cd $B && clang -target aarch64-unknown-windows -c ../arm/cloudasm.S -o cloudasm.o)
$ZIG lld-link /subsystem:efi_application /entry:efi_main /nodefaultlib /machine:arm64 /out:$B/BOOTAA64.EFI $B/cloudboot.o $B/cloudasm.o
SPC=8 SECTORS=16384 python3 tools/mkfat.py $B/esp.img EFI/BOOT/BOOTAA64.EFI=$B/BOOTAA64.EFI >/dev/null
rm -f $OUT
python3 - $OUT $B/esp.img $B/runix-arm.img <<'PY'
import struct, sys
esp = open(sys.argv[2], 'rb').read(); d = bytearray(open(sys.argv[3], 'rb').read())
if d[51200:51208] != b'RUNIXFS1': d[51200:51712] = bytes(512); d[51200:51208] = b'RUNIXFS1'; d[51200 + 27] = 7
parts = [(0xEF, 2048, 16384), (0x7F, 20480, 1 << 21), (0x0C, 20480 + (1 << 21), 6 << 20)]
m = bytearray(512); m[440:444] = b'RNXA'; m[510:] = b'\x55\xaa'
for i, (k, st, n) in enumerate(parts): m[446 + i * 16:462 + i * 16] = b'\x00\xfe\xff\xff' + bytes([k]) + b'\xfe\xff\xff' + struct.pack('<II', st, n)
f = open(sys.argv[1], 'wb')
def at(lba, b): f.seek(lba * 512); f.write(b)
esp = bytearray(esp); esp[28:32] = struct.pack('<I', 2048)
at(0, m); at(2048, esp); at(20480 + 8, d)
_, st, n = parts[2]; spc = 8; res = 32                              # Data: пустая FAT32, кластеры 4 КБ
fz = ((n - res) // spc + 2) * 4 // 512 + 1
b = bytearray(512); b[:11] = b'\xEB\x58\x90RUNIX   '
struct.pack_into('<HBHBHHBHHHII', b, 11, 512, spc, res, 2, 0, 0, 0xF8, 0, 63, 255, st, n)
struct.pack_into('<IHHIHH', b, 36, fz, 0, 0, 2, 1, 6)
b[64:66] = b'\x80\x00'; b[66] = 0x29; b[67:71] = b'RNXD'; b[71:82] = b'DATA       '; b[82:90] = b'FAT32   '; b[510:] = b'\x55\xaa'
i = bytearray(512); i[:4] = b'RRaA'; i[484:488] = b'rrAa'; struct.pack_into('<II', i, 488, (n - res - 2 * fz) // spc - 1, 3); i[510:] = b'\x55\xaa'
at(st, b); at(st + 1, i); at(st + 6, b); at(st + 7, i)
for k in (0, 1): at(st + res + k * fz, struct.pack('<III', 0x0FFFFFF8, 0x0FFFFFFF, 0x0FFFFFFF))
f.truncate((st + n) * 512)
PY
[ "$(LC_ALL=C grep -a -c 'PRIVATE KEY' $B/BOOTAA64.EFI)" = 0 ] || { echo "ОШИБКА: ключ в образе"; exit 1; }
echo "Готово: $OUT, загрузчик $(stat -f%z $B/BOOTAA64.EFI) байт"
