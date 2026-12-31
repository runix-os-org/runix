#!/bin/bash
# ============================================================
#  make64.sh — 64-битное ядро Runix (x86-64) и его образы.
#  Тот же код на C, что у 32-битного (make.sh); своё — только
#  "низ": arch64/entry64.asm, ветки __x86_64__ в gdt/idt/task/paging/smp.
#  Компилятор — clang (есть на Mac), компоновщик — x86_64-elf-ld
#  (MacPorts: sudo port install x86_64-elf-binutils).
#  Программы /bin — те же 32-битные (64-битное ядро запускает их
#  в режиме совместимости). Сначала ./make.sh (он делает программы и boot.bin).
#  Результат: build64/kernel.bin, build64/ext.rxz; ./make_iso.sh 64 — образы.
# ============================================================
set -e
cd "$(dirname "$0")"
. tools/env.sh              # инструменты: macOS и Linux
EXT_SRC=$(grep '^EXT_SRC=' make.sh | cut -d'"' -f2)
EXT_SRC="${EXT_SRC/ runi.c/}"          # (4.5) Руни — в ядре: на дискете Live CD (64 бита) большему модулю нет места
BOX_SRC=$(grep '^BOX_SRC=' make.sh | cut -d'"' -f2)
FAST_SRC=$(grep '^FAST_SRC=' make.sh | cut -d'"' -f2)
BUILD_ID=$(date +%s)
LD=x86_64-elf-ld
CF="-target x86_64-unknown-none-elf -ffreestanding -fno-builtin -nostdlib -fno-pic -fno-pie -mno-red-zone -mcmodel=small -fstack-protector-strong -mstack-protector-guard=global -fno-asynchronous-unwind-tables -std=gnu99 -Wno-everything -DBUILD_ID=$BUILD_ID $CPPFLAGS_OS"
# с 2.7 ядро хранится сжатым: build/kernel.bin = распаковщик (stub/, на 0x10000) + размер + сжатое ядро (deflate)
mkstub() {    # $1 — сырое ядро, $2 — куда, $3 — папка сборки
    nasm -f elf32 $STUB_FLAGS stub/stub.asm -o $3/stub_asm.o
    i386-elf-gcc -m32 -ffreestanding -fno-pic -fno-stack-protector -nostdlib -fno-builtin -Os -fno-defer-pop -std=gnu99 -I. -c stub/stub_c.c -o $3/stub_c.o
    i386-elf-gcc -m32 -ffreestanding -fno-pic -fno-stack-protector -nostdlib -fno-builtin -Os -fno-defer-pop -std=gnu99 -I. -DLZMA_STUB -c lzma.c -o $3/stub_inflate.o
    i386-elf-ld -T stub/stub.ld -o $3/stub.elf $3/stub_asm.o $3/stub_c.o $3/stub_inflate.o
    i386-elf-objcopy -O binary $3/stub.elf $3/stub.bin
    python3 - "$3/stub.bin" "$1" "$2" <<'PY'
import sys, zlib, struct
stub = open(sys.argv[1], 'rb').read(); raw = open(sys.argv[2], 'rb').read()
stub += bytes((-len(stub)) % 4)
import sys; sys.path.insert(0, "tools"); import rxl; comp = rxl.pack(raw)   # (4.7) LZMA
open(sys.argv[3], 'wb').write(stub + struct.pack('<II', len(raw), len(comp)) + comp)
print("    ядро: %d байт -> сжатое %d + распаковщик %d" % (len(raw), len(comp), len(stub)))
PY
}
mkdir -p build64
nasm -f bin bootmenu.asm -o bootmenu.bin && python3 -c "import sys;d=open('bootmenu.bin','rb').read();open('bootmenu.inc','w').write(','.join(str(b) for b in d)+'\\n')" || exit 1   # (4.1) меню "Runix / другая система" (install, режим S)
nasm -f elf64 arch64/entry64.asm -o build64/entry.o
nasm -f bin arch64/ap64.asm -o build64/ap64.bin             # трамплин второго процессора
nasm -f elf64 arch64/ap_blob64.asm -o build64/ap_blob.o
OBJS="build64/entry.o build64/ap_blob.o"; EXT_OBJS=""
. tools/par.sh
for f in *.c; do
    case " $BOX_SRC " in *" $f "*) continue ;; esac
    case " h264.c " in *" $f "*) O=-O2 ;; *) case " $EXT_SRC runi.c shell.c desk.c clock.c saver.c apps.c users.c debsrv.c wall.c bcm.c pwin.c parental.c trash.c recovery.c hwinfo.c hwtest.c monitor.c firewall.c edit.c gallery.c vcs.c logo.c keyboard.c lang.c cyr.c kernel.c thermal.c power.c script.c backup.c selftest.c reader.c vmmdev.c ext.c usb.c mouse.c wifi.c term.c gma.c pad.c uni.c hda.c pwhash.c ata.c util.c net.c virtio.c nvme.c ahci.c log.c screen.c e1000.c pcnet.c idt.c sound.c paging.c floppy.c textwin.c smp.c fs.c prog.c tube.c tcp.c " in *" $f "*) O=-Oz ;; *) O=-Os ;; esac ;; esac   # модулю — самый короткий код (4.3: и редким частям ядра — запас места)
    par clang $CF $O -c "$f" -o "build64/${f%.c}.o"
    case " $EXT_SRC " in *" $f "*) EXT_OBJS="$EXT_OBJS build64/${f%.c}.o" ;; *) OBJS="$OBJS build64/${f%.c}.o" ;; esac
done
par_wait
mkdir -p build64/box; BOX_OBJS=""                          # (4.6) коробка: разборщики чужих файлов (box.c, box/)
for f in box/main.c $BOX_SRC inflate.c; do
    o="build64/box/$(basename "${f%.c}").o"
    case $f in h264.c) BO=-O2 ;; image.c|webp.c|webpl.c|mp3.c|flac.c) BO=-Os ;; *) BO=-Oz ;; esac   # (4.7) остальным скорость не нужна, а место на Live CD нужно
    clang $CF $BO -DIN_BOX -I. -c "$f" -o "$o" || { echo "ОШИБКА: $f"; exit 1; }; BOX_OBJS="$BOX_OBJS $o"
done
$LD --no-check-sections -T box/box.ld -o build64/box/box.elf $BOX_OBJS || { echo "ОШИБКА: коробка"; exit 1; }
x86_64-elf-objcopy -O binary -j .text build64/box/box.elf build64/box/box.bin
nasm -f elf64 -Ibuild64/box/ box/blob.asm -o build64/box/blob.o || exit 1; EXT_OBJS="$EXT_OBJS build64/box/blob.o"
$LD -T arch64/link64.ld -o build64/kernel.elf $OBJS
mkdir -p elf-archive; cp build64/kernel.elf elf-archive/kernel-$BUILD_ID-64.elf   # (4.4) по фото паники найти функцию
x86_64-elf-objcopy -O binary build64/kernel.elf build64/kernel_raw.bin
mkstub build64/kernel_raw.bin build64/kernel.bin build64
tools/ksign.sh build64/kernel.bin build64/runix-kernel.sig   # (4.5) подпись ядра для замка (kguard.c)
x86_64-elf-nm -g --defined-only build64/ext.o | awk '{print $3}' > build64/ext_stubs.txt
x86_64-elf-nm -g --defined-only build64/kernel.elf | awk '{print $3" = 0x"$1";"}' | grep -v -w -F -f build64/ext_stubs.txt > build64/kernel_syms.ld
$LD -T arch64/ext64.ld -T build64/kernel_syms.ld -o build64/ext.elf $EXT_OBJS
x86_64-elf-objcopy -O binary build64/ext.elf build64/ext.bin
python3 tools/rxl.py build64/ext.bin build64/ext.rxz
# (3.6) модуль JavaScript /sys/ext2.bin (64 бита)
EXT2_OBJS=""
for f in ext2/*.c; do
    o="build64/e2_$(basename "${f%.c}").o"
    case "$f" in ext2/venc.c|ext2/vedit.c|ext2/tr.c|ext2/lxbig.c|ext2/chrome.c|ext2/lan.c|ext2/learn.c|ext2/duel.c|ext2/apps2.c|ext2/jswin.c|ext2/jsdom.c) EO=-Os ;; *) EO=-O2 ;; esac   # (4.1) видеоредактор — покороче: модулю 4 МБ
    par clang $CF $EO -c "$f" -o "$o"
    EXT2_OBJS="$EXT2_OBJS $o"
done
par_wait
x86_64-elf-nm -g --defined-only $EXT2_OBJS | awk 'NF==3{print $3}' | sort -u > build64/ext2_own.txt
grep -v -w -F -f build64/ext2_own.txt build64/kernel_syms.ld > build64/e2_kernel_syms.ld
x86_64-elf-nm -g --defined-only build64/ext.elf | awk '$2 ~ /^[TDBRtdbr]$/ {print $3" = 0x"$1";"}' | grep -v -w -F -f build64/ext2_own.txt > build64/e2_ext_syms.ld
$LD -T ext2/ext2_64.ld -T build64/e2_kernel_syms.ld -T build64/e2_ext_syms.ld -o build64/ext2.elf $EXT2_OBJS
x86_64-elf-objcopy -O binary build64/ext2.elf build64/ext2.bin
E2_END=$(x86_64-elf-nm build64/ext2.elf | awk '$3=="__e2_bss_end"{print $1}')
[ $((16#$E2_END)) -le $((0x8400000)) ] || { echo "ОШИБКА: модуль JavaScript больше 4 МБ"; exit 1; }
python3 tools/rxl.py build64/ext2.bin build64/ext2.rxz
echo "    64: ext2.bin (JavaScript) $(stat -f%z build64/ext2.bin), сжатый $(stat -f%z build64/ext2.rxz)"
# (4.4) модуль /sys/ath.bin — Wi-Fi Atheros (ath/*.c: ath5k из iPXE), с 0x4F40000, до 128 КБ
ATH_OBJS=""
for f in ath/*.c; do
    o="build64/ath_$(basename "${f%.c}").o"
    clang $CF -Oz -c "$f" -o "$o" || { echo "ОШИБКА: $f"; exit 1; }
    ATH_OBJS="$ATH_OBJS $o"
done
x86_64-elf-nm -g --defined-only $ATH_OBJS | awk 'NF==3{print $3}' | sort -u > build64/ath_own.txt
grep -v -w -F -f build64/ath_own.txt build64/kernel_syms.ld > build64/ath_kernel_syms.ld
$LD -T ath/ath_64.ld -T build64/ath_kernel_syms.ld -o build64/ath.elf $ATH_OBJS || { echo "ОШИБКА: ath.elf"; exit 1; }
x86_64-elf-objcopy -O binary build64/ath.elf build64/ath.bin
ATH_END=$(x86_64-elf-nm build64/ath.elf | awk '$3=="__ath_bss_end"{print $1}')
[ $((16#$ATH_END)) -le $((0x4F60000)) ] || { echo "ОШИБКА: модуль Wi-Fi больше 128 КБ (до 0x$ATH_END)"; exit 1; }
python3 tools/rxl.py build64/ath.bin build64/ath.rxz
echo "    64: ath.bin (Wi-Fi Atheros) $(stat -f%z build64/ath.bin), сжатый $(stat -f%z build64/ath.rxz), до 0x$ATH_END"
# (4.5) модуль /sys/ath9.bin — Wi-Fi Atheros 802.11n и Realtek (ath9/, rtl/: ath9k и rtl818x из iPXE), с 0xA000000, до 512 КБ
mkdir -p build64/a9; rm -f build64/a9/*
ls ath9/*.c ath9/core/*.c rtl/*.c iwm/*.c | A9CC="clang $CF -Oz -I. -Iath -Iath9 -Iath9/core" xargs -P3 -n1 sh -c '$A9CC -c "$0" -o build64/a9/$(basename "${0%.c}").o || { echo "ОШИБКА: $0"; touch build64/a9/fail; }'
[ -f build64/a9/fail ] && exit 1
x86_64-elf-nm -g --defined-only build64/a9/*.o | awk 'NF==3{print $3}' | sort -u > build64/a9/own.txt
grep -v -w -F -f build64/a9/own.txt build64/kernel_syms.ld > build64/a9/kernel_syms.ld
$LD -T ath9/ath9_64.ld -T build64/a9/kernel_syms.ld -o build64/ath9.elf build64/a9/*.o || { echo "ОШИБКА: ath9.elf"; exit 1; }
x86_64-elf-objcopy -O binary build64/ath9.elf build64/ath9.bin
A9_END=$(x86_64-elf-nm build64/ath9.elf | awk '$3=="__ath9_bss_end"{print $1}')
[ $((16#$A9_END)) -le $((0xA080000)) ] || { echo "ОШИБКА: модуль ath9 больше 512 КБ"; exit 1; }
python3 tools/rxl.py build64/ath9.bin build64/ath9.rxz
# (4.7) модуль /sys/rtw88.bin — Wi-Fi Realtek 802.11ac (rtw88/, из Linux по лицензии BSD), на том же месте, до 1 МБ
mkdir -p build64/r88; rm -f build64/r88/*
ls rtw88/*.c | A9CC="clang $CF -Oz -std=gnu11 -w -Irtw88/inc -Irtw88 -include rtw88/shim.h" xargs -P3 -n1 sh -c '$A9CC -c "$0" -o build64/r88/$(basename "${0%.c}").o || { echo "ОШИБКА: $0"; touch build64/r88/fail; }'
[ -f build64/r88/fail ] && exit 1
x86_64-elf-nm -g --defined-only build64/r88/*.o | awk 'NF==3{print $3}' | sort -u > build64/r88/own.txt
grep -v -w -F -f build64/r88/own.txt build64/kernel_syms.ld > build64/r88/kernel_syms.ld
$LD -T ath9/ath9_64.ld -T build64/r88/kernel_syms.ld -e rtw88_header -o build64/rtw88.elf build64/r88/*.o || { echo "ОШИБКА: rtw88.elf"; exit 1; }
x86_64-elf-objcopy -O binary build64/rtw88.elf build64/rtw88.bin
R8_END=$(x86_64-elf-nm build64/rtw88.elf | awk '$3=="__ath9_bss_end"{print $1}')
[ $((16#$R8_END)) -le $((0xA100000)) ] || { echo "ОШИБКА: модуль rtw88 больше 1 МБ"; exit 1; }
python3 tools/rxl.py build64/rtw88.bin build64/rtw88.rxz
R9CC="clang $CF -Oz" bash rtw89/build.sh build64 x86_64-elf- ath9/ath9_64.ld || exit 1
R9CC="clang $CF -Oz" bash iwx/build.sh build64 x86_64-elf- ath9/ath9_64.ld || exit 1
R9CC="clang $CF -Oz" bash mwx/build.sh build64 x86_64-elf- ath9/ath9_64.ld || exit 1
R9CC="clang $CF -Oz" bash bwfm/build.sh build64 x86_64-elf- ath9/ath9_64.ld || exit 1
R9CC="clang $CF -Oz" bash wl/build.sh build64 x86_64-elf- ath9/ath9_64.ld || exit 1
R9CC="clang $CF -Oz" bash lan/build.sh build64 x86_64-elf- ath9/ath9_64.ld || exit 1
R9CC="clang $CF -Oz" bash igpu/build.sh build64 x86_64-elf- ath9/ath9_64.ld || exit 1
R9CC="clang $CF -Oz" bash radeon/build.sh build64 x86_64-elf- ath9/ath9_64.ld || exit 1
echo "    rtw88.bin (Wi-Fi Realtek 802.11ac): $(stat -f%z build64/rtw88.bin) байт, сжатый $(stat -f%z build64/rtw88.rxz), до 0x$R8_END"
echo "    ath9.bin (Wi-Fi Atheros 802.11n): $(stat -f%z build64/ath9.bin) байт, сжатый $(stat -f%z build64/ath9.rxz), до 0x$A9_END"
SIZE=$(stat -f%z build64/kernel.bin)
EXT_END=$(x86_64-elf-nm build64/ext.elf | awk '$3=="__ext_bss_end"{print $1}')
BSS_END=$(x86_64-elf-nm build64/kernel.elf | awk '$3=="__bss_end"{print $1}')
echo "    64: kernel.bin $SIZE байт (можно 357376), ext.bin $(fsize build64/ext.bin) (сжатый $(fsize build64/ext.rxz)), bss ядра до 0x$BSS_END, модуль до 0x$EXT_END"
[ "$SIZE" -le 357376 ] || { echo "ОШИБКА: 64-битное ядро больше 349 КБ"; exit 1; }
[ $((16#$BSS_END)) -le $((0x3F0000)) ] || { echo "ОШИБКА: переменные ядра залезают в стек"; exit 1; }
[ $((16#$EXT_END)) -le $((0x1E00000)) ] || { echo "ОШИБКА: модуль больше 2 МБ"; exit 1; }
echo "Готово: 64-битное ядро"

# обновление для 64-битных систем (команда update): как repo/update, но своё ядро и модуль
if [ -d repo/update ] && [ -z "$NO_UPDATE" ]; then
    rm -rf repo/update64; cp -R repo/update repo/update64
    cp build64/kernel.bin repo/update64/kernel4.bin
    [ -f build64/runix-kernel.sig ] && cp build64/runix-kernel.sig repo/update64/runix-kernel.sig
    cp build64/ext.rxz repo/update64/ext.bin
    cp build64/ext2.rxz repo/update64/ext2.bin
    cp build64/ath.rxz repo/update64/ath.bin
    cp build64/ath9.rxz repo/update64/ath9.bin
    cp build64/lan.rxz repo/update64/lan.bin
    cp build64/igpu.rxz repo/update64/igpu.bin
    cp build64/radeon.rxz repo/update64/radeon.bin
    sed -i '' "s/^build .*/build $BUILD_ID/" repo/update64/manifest.txt
    tools/updinfo.sh repo/update64
    tools/sign.sh manifest repo/update64          # (3.3) свои хеши (ядро и модуль другие) + подпись
    echo "    обновление 64: repo/update64"
fi
