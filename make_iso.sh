#!/bin/bash
# ============================================================
#  make_iso.sh — загрузочный CD Runix (runix.iso / runix64.iso), чтобы отдать
#  Runix другу или записать на диск.
#
#  Собирается ЧИСТАЯ дискета (runix-clean.img): только система,
#  программы и примеры — без вашего имени, пароля и ваших файлов.
#  Потом из неё делается ISO "с эмуляцией дискеты" (El Torito):
#  компьютер грузится с CD как с дискеты, а Runix копирует всю
#  систему в память и работает оттуда (Live CD: изменения живут
#  до выключения).
#
#  Сначала ./make.sh (он собирает ядро и программы), потом ./make_iso.sh
#  В VirtualBox: Settings > Storage > оптический привод > runix.iso,
#  Settings > System > Boot Order: Optical выше Floppy.
# ============================================================
set -e
cd "$(dirname "$0")"
. tools/env.sh              # инструменты: macOS и Linux
[ -f build/kernel.bin ] && [ -f build/boot.bin ] || { echo "Сначала ./make.sh"; exit 1; }
# ./make_iso.sh — 32-битный Runix; ./make_iso.sh 64 — 64-битный (ядро и модуль из build64, ./make64.sh)
# ./make_iso.sh server — Runix Server (64 бита, после ./make64.sh): отметка /server.on, без рабочего стола (server.c)
SRV=0; [ "$1" = "server" ] && { SRV=1; set -- 64; }
# (3.6) ./make_iso.sh kids  — Runix Kids (64 бита): отметка /kids.on — крупный шрифт, "Учёба" сразу, родительский контроль включён
#       ./make_iso.sh retro — Runix Retro (32 бита): отметка /retro.on — для старых компьютеров: без модуля ext2, без анимации
FLAV=; [ "$1" = "kids" ] && { FLAV=kids; set -- 64; }; [ "$1" = "retro" ] && { FLAV=retro; set --; }
if [ "$1" = "64" ]; then K=build64/kernel.bin; EXTF=build64/ext.rxz; EXT2F=build64/ext2.rxz; ATHF=build64/ath.rxz; IMG=runix64-clean.img; ISO=runix64.iso; IDIR=build/iso64
else K=build/kernel.bin; EXTF=build/ext.rxz; EXT2F=build/ext2.rxz; ATHF=build/ath.rxz; IMG=runix-clean.img; ISO=runix.iso; IDIR=build/iso; fi
[ $SRV = 1 ] && { IMG=runix-server-clean.img; ISO=runix-server.iso; IDIR=build/isosrv; }
[ -n "$FLAV" ] && { IMG=runix-$FLAV-clean.img; ISO=runix-$FLAV.iso; IDIR=build/iso$FLAV; }
dd if=/dev/zero of=$IMG bs=512 count=2880 2>/dev/null
dd if=build/boot.bin of=$IMG conv=notrunc 2>/dev/null
dd if=$K of=$IMG bs=512 seek=400 count=300 conv=notrunc 2>/dev/null
dd if=$K of=$IMG bs=512 skip=300 seek=264 count=136 conv=notrunc 2>/dev/null
dd if=/dev/zero of=$IMG bs=512 seek=101 count=163 conv=notrunc 2>/dev/null
dd if=$K of=$IMG bs=512 skip=436 seek=1 count=99 conv=notrunc 2>/dev/null
dd if=$K of=$IMG bs=512 skip=535 seek=101 count=163 conv=notrunc 2>/dev/null
# (4.5) программы — файлами .rux (сжатые, со значком; make.sh их уже сделал)
for f in prog/*.c prog64/*.c; do
    name=$(basename "${f%.c}")
    python3 tools/fsput.py $IMG "/bin/$name.rux" "build/$name.rux"
done
[ -f build/rux.sig ] && python3 tools/fsput.py $IMG /sys/rux.sig build/rux.sig   # (4.5) подписанный список программ (клетка)
KSIG=$(dirname $K)/runix-kernel.sig; [ -f $KSIG ] && python3 tools/fsput.py $IMG /sys/runix-kernel.sig $KSIG   # (4.5) подпись ядра (замок, kguard.c)
for f in $EXTRA_BIN; do python3 tools/fsput.py $IMG "/bin/$(basename "$f")" "$f"; done   # (3.6) проверки: EXTRA_BIN="файл ..." — ещё программы в /bin
for f in examples/*.bas; do python3 tools/fsput.py $IMG "/docs/basic/$(basename "$f")" "$f"; done
for f in examples/*.bmp; do [ "$1" = "64" ] && [ $f = examples/sunset.bmp ] && continue; python3 tools/fsput.py $IMG "/docs/pictures/$(basename "$f")" "$f"; done
for f in examples/*.mus; do python3 tools/fsput.py $IMG "/docs/music/$(basename "$f")" "$f"; done
python3 tools/fsput.py $IMG /sys/ext.bin $EXTF
python3 tools/fsput.py $IMG /sys/esp.rxz build/esp.rxz        # раздел EFI для install (делает make.sh)        # сжатый модуль (его делает make.sh)
# (4.4) шрифты — сжатыми (RXZ1, sysfont.c распакует): на дискете тесно
for ff in DejaVuSans DejaVuSans-Bold DejaVuSansMono; do python3 -c "from tools import rzip;import zlib,struct,sys; d=open('fonts/'+sys.argv[1]+'.ttf','rb').read(); open('build/'+sys.argv[1]+'.rxz','wb').write(b'RXZ1'+struct.pack('<I',len(d))+rzip.compress(d,9))" $ff; done
python3 tools/fsput.py $IMG /sys/font.ttf build/DejaVuSans.rxz
python3 tools/fsput.py $IMG /sys/fontb.ttf build/DejaVuSans-Bold.rxz
python3 tools/fsput.py $IMG /sys/fontm.ttf build/DejaVuSansMono.rxz
python3 tools/fsput.py $IMG /sys/font-license.txt fonts/LICENSE-DejaVu.txt
python3 -c "from tools import rzip;import zlib; open('build/brotli.dz','wb').write(rzip.compress(open('fonts/brotli.dic','rb').read(), 9))"
for f in build/lang/*.txt build/lang/uni.fnt; do python3 tools/fsput.py $IMG /sys/$(basename $f) $f; done   # переводы (сжатые) и шрифт Юникода (make.sh)
python3 tools/fsput.py $IMG /etc/ssl/roots.bin build/roots.bin
[ "$1" = "64" ] || python3 tools/fsput.py $IMG /docs/pictures/sunset.bmp - >/dev/null 2>&1   # (4.5) 32 бита: место на Live CD — для Руни из Магазина (49 КБ)
# (4.4) Wi-Fi Atheros: если тесно (64 бита) — уступает пример-картинка
[ $SRV = 1 ] || python3 tools/fsput.py $IMG /sys/ath.bin $ATHF >/dev/null 2>&1 || { python3 tools/fsput.py $IMG /docs/pictures/sunset.bmp - >/dev/null 2>&1; python3 tools/fsput.py $IMG /sys/ath.bin $ATHF >/dev/null 2>&1 && echo "    /sys/ath.bin: место — вместо примера sunset.bmp"; } || { python3 tools/fsput.py $IMG /sys/brotli.dz - >/dev/null 2>&1; python3 tools/fsput.py $IMG /sys/ath.bin $ATHF >/dev/null 2>&1 && echo "    /sys/ath.bin: место — вместо словаря brotli.dz (браузер докачает)"; } || echo "    /sys/ath.bin (Wi-Fi Atheros) не поместился"
python3 tools/fsput.py $IMG /sys/brotli.dz build/brotli.dz >/dev/null 2>&1 || echo "    /sys/brotli.dz не поместился — браузер докачает"   # (4.7) словарь — в конце, если влезет
# (3.6) модуль JavaScript — последним и только если осталось место (иначе браузер скачает его сам, с проверкой подписи)
[ $SRV = 1 ] || [ "$FLAV" = retro ] || python3 tools/fsput.py $IMG /sys/ext2.bin $EXT2F >/dev/null 2>&1 || echo "    /sys/ext2.bin не поместился — браузер скачает его при первой странице со скриптами"
# (4.7) обои к теме Frutiger Aero: сколько поместится (32 бита — поменьше)
A=pictures/aero64.webp; [ "$1" = "64" ] || A=pictures/aero32.webp
[ $SRV = 1 ] || [ "$FLAV" = retro ] || python3 tools/fsput.py $IMG /sys/aero.web $A >/dev/null 2>&1 || echo "    /sys/aero.web не поместился — вместо него «Холмы» (обновление привезёт)"
if [ $SRV = 1 ]; then                       # Runix Server: отметка + сразу консоль, без окна приветствия (людей рядом нет)
    printf 'on\n' > build/server.on
    python3 tools/fsput.py $IMG /server.on build/server.on >/dev/null
    python3 -c "
f=open('$IMG','r+b'); f.seek(100*512); s=bytearray(f.read(512))
if s[:8]!=b'RUNIXFS1': s=bytearray(512); s[:8]=b'RUNIXFS1'
s[27]=7; s[30]=1; s[55]=1
f.seek(100*512); f.write(s); f.close()"
fi
if [ -n "$FLAV" ]; then                     # (3.6) Kids / Retro: отметка + настройки по умолчанию
    printf 'on\n' > build/$FLAV.on
    python3 tools/fsput.py $IMG /$FLAV.on build/$FLAV.on >/dev/null
    python3 -c "
f=open('$IMG','r+b'); f.seek(100*512); s=bytearray(f.read(512))
if s[:8]!=b'RUNIXFS1': s=bytearray(512); s[:8]=b'RUNIXFS1'
if '$FLAV'=='kids': s[44]=1            # крупный шрифт
else: s[45]=1; s[57]=1                 # без анимации, простые буквы 8x8 (быстрее на старом железе)
f.seek(100*512); f.write(s); f.close()"
fi

[ -f distro.h ] && python3 tools/distro.py image $IMG    # своя система: файлы из my/files и настройки по умолчанию
VOLUME=RUNIX; [ -f distro.volume ] && VOLUME=$(cat distro.volume)
rm -rf $IDIR && mkdir -p $IDIR
cp $IMG $IDIR/runix.img
# UEFI: FAT-образ с \EFI\BOOT\BOOTX64.EFI (efi/bootx64.asm) и всей системой RUNIX.IMG
nasm -f bin $STUB_FLAGS efi/bootx64.asm -o build/BOOTX64.EFI
python3 tools/mkfat.py $IDIR/efiboot.img EFI/BOOT/BOOTX64.EFI=build/BOOTX64.EFI RUNIX.IMG=$IMG STARTUP.NSH=efi/startup.nsh RUNIX.TXT=efi/runix.txt >/dev/null   # startup.nsh — если UEFI сам не запустил (диск, а не флешка), его выполнит оболочка UEFI
if [ -n "$FLAV" ]; then printf 'Runix %s Live CD (NOT FULLY TESTED)\r\nBoot from this CD. To install on a hard disk, type: install\r\n' "$FLAV" > $IDIR/README.TXT; elif [ $SRV = 1 ]; then printf 'Runix Server\r\nBoot from this CD: the server starts by itself (web site, admin page http://ADDRESS/admin).\r\nFor a real server install it on a hard disk: type install\r\n' > $IDIR/README.TXT; else
printf 'Runix Live CD\r\nBoot from this CD: Runix starts and keeps its files in memory.\r\nTo install on a hard disk, type: install\r\n' > $IDIR/README.TXT; fi
rm -f $ISO
if command -v hdiutil >/dev/null; then
    hdiutil makehybrid -iso -joliet -eltorito-boot $IDIR/runix.img -iso-volume-name "$VOLUME" -o $ISO $IDIR >/dev/null
else
    xorriso -as mkisofs -quiet -J -V "$VOLUME" -b runix.img -c boot.cat -o $ISO $IDIR
fi
# hdiutil пишет в каталоге загрузки "секторов: 0", а BIOS (VirtualBox и др.) ждёт 1 — поправим
# и второй способ загрузки — UEFI: в каталог El Torito добавляем раздел "платформа EFI" -> efiboot.img
python3 - "$ISO" <<'PY'
import sys
d = bytearray(open(sys.argv[1], 'rb').read())
cat = int.from_bytes(d[17 * 2048 + 0x47:17 * 2048 + 0x4B], 'little')
e = cat * 2048 + 32
if d[e] == 0x88 and d[e + 6] == 0 and d[e + 7] == 0:
    d[e + 6] = 1
pvd = 16 * 2048                                   # где лежит EFIBOOT.IMG: корневой каталог ISO 9660
root = int.from_bytes(d[pvd + 156 + 2:pvd + 156 + 6], 'little')
rlen = int.from_bytes(d[pvd + 156 + 10:pvd + 156 + 14], 'little')
lba = size = None
p = root * 2048
while p < root * 2048 + rlen:
    l = d[p]
    if l == 0: p = (p // 2048 + 1) * 2048; continue
    nm = bytes(d[p + 33:p + 33 + d[p + 32]]).split(b';')[0]
    if nm.upper() == b'EFIBOOT.IMG':
        lba = int.from_bytes(d[p + 2:p + 6], 'little'); size = int.from_bytes(d[p + 10:p + 14], 'little')
    p += l
assert lba, 'EFIBOOT.IMG not found in ISO'
d[e - 32 + 1] = 0                                  # проверочная запись: платформа x86 (не менять)
h = cat * 2048 + 64
d[h:h + 32] = bytes([0x91, 0xEF]) + (1).to_bytes(2, 'little') + bytes(28)
d[h + 32:h + 64] = bytes([0x88, 0, 0, 0, 0, 0]) + min(size // 512, 0xFFFF).to_bytes(2, 'little') + lba.to_bytes(4, 'little') + bytes(20)
open(sys.argv[1], 'wb').write(d)
PY
echo "Готово: $ISO ($(fsize $ISO) байт), чистая система без ваших файлов и пароля"
