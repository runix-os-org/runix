#!/bin/bash
# ============================================================
#  make.sh — собрать 32-битный Runix
#
#  ./make.sh       собрать
#  ./make.sh import  то же, но сначала скопировать файлы (RunixFS,
#                    секторы 100..263) с дискеты Runix v0.8 (../runix.img)
#
#  Дискета runix32.img:
#    сектор 0         загрузчик (boot.asm)
#    сектор 100       настройки (имя, пароль, тема...)
#    секторы 400..699 ядро (kernel.bin), первые 150 КБ
#    секторы 264..399 продолжение ядра (ещё 68 КБ)
#    секторы 1..99    ещё кусок ядра (49 КБ)
#    секторы 101..263 конец ядра (ещё 81 КБ, всего до 349 КБ)
#
#  Старая версия на ассемблере собирается ../make.sh —
#  каждый скрипт вставляет в машину свою дискету.
# ============================================================

set -e
cd "$(dirname "$0")"
. tools/env.sh              # инструменты: macOS и Linux

CC=i386-elf-gcc
LD=i386-elf-ld
OBJCOPY=i386-elf-objcopy
BUILD_ID=$(date +%s)        # ядро и модуль /sys/ext.bin должны быть из одной сборки
CFLAGS="-m32 -ffreestanding -fno-pic -fstack-protector-strong -mstack-protector-guard=global -nostdlib \
        -fno-builtin -O2 -fno-defer-pop -Wall -Wextra -std=gnu99 -DBUILD_ID=$BUILD_ID $CPPFLAGS_OS"
# -fno-defer-pop (4.5): без него GCC 12 в цикле заставки "Матрица" забывал убирать параметры из стека —
# 32 байта на кадр, через 4 минуты стек ядра портил переменные (паника). Проверка: tests/espflow.py
# эти части ядра живут в модуле /sys/ext.bin (в ядре для них только заглушки — ext.c)
BOX_SRC="image.c webp.c webpl.c svg.c mp3.c flac.c mime.c crl.c pdftext.c h264.c mp4.c aac.c"   # (4.6) разборщики чужих файлов: отдельным куском, работают в кольце 3 (box.c, box/)
EXT_SRC="uvc.c i2ctp.c usbnet.c gnome.c ailogo.c comfort.c extras.c smile.c ocr.c idedma.c raid.c panelfit.c server.c tlss.c voice.c sign.c bt.c wpa.c wlan.c print.c kguard.c linux.c git.c office.c web.c tls.c crypto.c pubkey.c x509.c box.c games.c install.c weather.c shot.c usbdisk.c sdhci.c ehci.c uhci.c xhci.c rtl.c bcm.c lanmod.c igpumod.c wav.c space.c hex.c rights.c notepad.c update.c macfs.c sheet.c pdf.c composer.c mail.c brotli.c ruinst.c calc.c httpd.c archive.c gifrec.c h264enc.c paint.c viewer.c radio.c cmdr.c video.c tube.c homelock.c kbdlay.c runi.c ext_api.c"

FAST_SRC="tls.c crypto.c pubkey.c x509.c image.c webp.c webpl.c brotli.c ehci.c xhci.c mp3.c h264.c aac.c h264enc.c"
mkdir -p build

echo "--- 1. загрузчик ---"
nasm -f bin bootmenu.asm -o bootmenu.bin && python3 -c "import sys;d=open('bootmenu.bin','rb').read();open('bootmenu.inc','w').write(','.join(str(b) for b in d)+'\\n')" || exit 1   # (4.1) меню "Runix / другая система" (install, режим S)
nasm -f bin boot.asm -o build/boot.bin

echo "--- 2. ядро: ассемблерная часть ---"
nasm -f elf32 entry.asm -o build/entry.o
nasm -f bin ap.asm -o build/ap.bin            # трамплин для других процессоров (smp.c)
nasm -f elf32 ap_blob.asm -o build/ap_blob.o

echo "--- 3. ядро: C ---"
OBJS="build/entry.o build/ap_blob.o"
EXT_OBJS=""
python3 tools/mkcities.py tools/countries.txt cities.inc >/dev/null   # 193 страны ООН -> таблица городов (clock.c)
python3 tools/mklang.py > /dev/null                            # lang_uk/de/fr/es.txt из tools/lang/*.txt
mkdir -p build/lang                                            # (с 3.0) переводы и шрифт Юникода — сжатые (лёгкость: дискета 1.44 МБ)
python3 -I tools/mkfont.py build/lang/uni.raw uni_ar.inc > /dev/null
python3 tools/rxz.py build/lang/uni.raw build/lang/uni.fnt
for f in lang_*.txt; do l=${f#lang_}; python3 tools/rxz.py $f build/lang/${l%.txt}.txt; done
. tools/par.sh
for f in *.c; do     # (только ядро; программы — ниже)
    case " $BOX_SRC " in *" $f "*) continue ;; esac
    echo "    $f"
    case " $FAST_SRC " in        # быстрому коду (шифрование, картинки) нужен -O2, остальному модулю — меньший размер: на дискете тесно
        *" $f "*) par $CC $CFLAGS -c "$f" -o "build/${f%.c}.o" ;;
        *" "*)    case " $EXT_SRC " in
                      *" $f "*) par $CC ${CFLAGS/-O2/-Os} -c "$f" -o "build/${f%.c}.o" ;;
                      *)        case " recovery.c script.c backup.c selftest.c reader.c vmmdev.c hwinfo.c hwtest.c parental.c trash.c users.c " in   # (4.5) редкие части ядра — короче: запас места
                                    *" $f "*) par $CC ${CFLAGS/-O2/-Os} -c "$f" -o "build/${f%.c}.o" ;;
                                    *)        par $CC $CFLAGS -c "$f" -o "build/${f%.c}.o" ;;
                                esac ;;
                  esac ;;
    esac
    case " $EXT_SRC " in
        *" $f "*) EXT_OBJS="$EXT_OBJS build/${f%.c}.o" ;;
        *)        OBJS="$OBJS build/${f%.c}.o" ;;
    esac
done
par_wait

# с 2.7 ядро хранится сжатым: build/kernel.bin = распаковщик (stub/, на 0x10000) + размер + сжатое ядро (LZMA)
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
echo "--- 3б. коробка: разборщики файлов ---"
mkdir -p build/box; BOX_OBJS=""
for f in box/main.c $BOX_SRC inflate.c; do
    o="build/box/$(basename "${f%.c}").o"; BO=-Os; case " $FAST_SRC " in *" $f "*) BO=-O2 ;; esac
    $CC ${CFLAGS/-O2/$BO} -DIN_BOX -I. -c "$f" -o "$o" || exit 1; BOX_OBJS="$BOX_OBJS $o"
done
$LD --no-check-sections -T box/box.ld -o build/box/box.elf $BOX_OBJS || exit 1
$OBJCOPY -O binary -j .text build/box/box.elf build/box/box.bin
nasm -f elf32 -Ibuild/box/ box/blob.asm -o build/box/blob.o || exit 1; EXT_OBJS="$EXT_OBJS build/box/blob.o"
echo "    коробка: $(stat -f%z build/box/box.bin) байт"
echo "--- 4. компоновка ---"
$LD -T link.ld -o build/kernel.elf $OBJS
mkdir -p elf-archive; cp build/kernel.elf elf-archive/kernel-$BUILD_ID-32.elf   # (4.4) по фото паники (build N, EIP) найти функцию
$OBJCOPY -O binary build/kernel.elf build/kernel_raw.bin
mkstub build/kernel_raw.bin build/kernel.bin build
tools/ksign.sh build/kernel.bin build/runix-kernel.sig     # (4.5) подпись ядра для замка (kguard.c)
# модуль: компонуем по адресу 29 МБ, функции ядра берём по их адресам из kernel.elf
#   (кроме заглушек из ext.c: у модуля свои настоящие функции с теми же именами)
i386-elf-nm -g --defined-only build/ext.o | awk '{print $3}' > build/ext_stubs.txt
i386-elf-nm -g --defined-only build/kernel.elf | awk '{print $3" = 0x"$1";"}' | \
    grep -v -w -F -f build/ext_stubs.txt > build/kernel_syms.ld
$LD -T ext.ld -T build/kernel_syms.ld -o build/ext.elf $EXT_OBJS
$OBJCOPY -O binary build/ext.elf build/ext.bin
echo "    ext.bin (модуль): $(fsize build/ext.bin) байт"
EXT_END=$(i386-elf-nm build/ext.elf | awk '$3=="__ext_bss_end"{print $1}')
if [ $((16#$EXT_END)) -gt $((0x1E00000)) ]; then     # модуль с переменными — не больше 2 МБ (28..30 МБ)
    echo "ОШИБКА: модуль с переменными больше 2 МБ (до 0x$EXT_END) — залезет в экранные буферы"
    exit 1
fi
echo "    модуль с переменными: до 0x$EXT_END (свободно $(( (0x1E00000 - 16#$EXT_END) / 1024 )) КБ)"
# (3.6) второй модуль /sys/ext2.bin — JavaScript для браузера (ext2/*.c): с 128 МБ,
#   функции ядра и первого модуля — по их адресам из kernel.elf и ext.elf
EXT2_OBJS=""
for f in ext2/*.c; do
    o="build/e2_$(basename "${f%.c}").o"
    par $CC $CFLAGS -Wno-unused-parameter -Wno-sign-compare -Wno-missing-field-initializers -c "$f" -o "$o"
    EXT2_OBJS="$EXT2_OBJS $o"
done
par_wait
i386-elf-nm -g --defined-only $EXT2_OBJS | awk 'NF==3{print $3}' | sort -u > build/ext2_own.txt
grep -v -w -F -f build/ext2_own.txt build/kernel_syms.ld > build/e2_kernel_syms.ld
i386-elf-nm -g --defined-only build/ext.elf | awk '$2 ~ /^[TDBRtdbr]$/ {print $3" = 0x"$1";"}' | grep -v -w -F -f build/ext2_own.txt > build/e2_ext_syms.ld
$LD -T ext2/ext2.ld -T build/e2_kernel_syms.ld -T build/e2_ext_syms.ld -o build/ext2.elf $EXT2_OBJS || exit 1
$OBJCOPY -O binary build/ext2.elf build/ext2.bin
E2_END=$(i386-elf-nm build/ext2.elf | awk '$3=="__e2_bss_end"{print $1}')
if [ $((16#$E2_END)) -gt $((0x8400000)) ]; then echo "ОШИБКА: модуль JavaScript больше 4 МБ (до 0x$E2_END)"; exit 1; fi
python3 tools/rxl.py build/ext2.bin build/ext2.rxz
echo "    ext2.bin (JavaScript): $(stat -f%z build/ext2.bin) байт, сжатый $(stat -f%z build/ext2.rxz), с переменными до 0x$E2_END"
# (4.4) модуль /sys/ath.bin — Wi-Fi Atheros (ath/*.c: ath5k из iPXE), с 0x4F40000, до 128 КБ
ATH_OBJS=""
for f in ath/*.c; do
    o="build/ath_$(basename "${f%.c}").o"
    $CC ${CFLAGS/-O2/-Os} -w -c "$f" -o "$o" || exit 1
    ATH_OBJS="$ATH_OBJS $o"
done
i386-elf-nm -g --defined-only $ATH_OBJS | awk 'NF==3{print $3}' | sort -u > build/ath_own.txt
grep -v -w -F -f build/ath_own.txt build/kernel_syms.ld > build/ath_kernel_syms.ld
$LD -T ath/ath.ld -T build/ath_kernel_syms.ld -o build/ath.elf $ATH_OBJS || exit 1
$OBJCOPY -O binary build/ath.elf build/ath.bin
ATH_END=$(i386-elf-nm build/ath.elf | awk '$3=="__ath_bss_end"{print $1}')
if [ $((16#$ATH_END)) -gt $((0x4F60000)) ]; then echo "ОШИБКА: модуль Wi-Fi больше 128 КБ (до 0x$ATH_END)"; exit 1; fi
python3 tools/rxl.py build/ath.bin build/ath.rxz
echo "    ath.bin (Wi-Fi Atheros): $(stat -f%z build/ath.bin) байт, сжатый $(stat -f%z build/ath.rxz), до 0x$ATH_END"
# (4.5) модуль /sys/ath9.bin — Wi-Fi Atheros 802.11n и Realtek (ath9/, rtl/: ath9k и rtl818x из iPXE), с 0xA000000, до 512 КБ
mkdir -p build/a9; rm -f build/a9/*
ls ath9/*.c ath9/core/*.c rtl/*.c iwm/*.c | A9CC="$CC ${CFLAGS/-O2/-Os} -w -I. -Iath -Iath9 -Iath9/core" xargs -P3 -n1 sh -c '$A9CC -c "$0" -o build/a9/$(basename "${0%.c}").o || { echo "ОШИБКА: $0"; touch build/a9/fail; }'
[ -f build/a9/fail ] && exit 1
i386-elf-nm -g --defined-only build/a9/*.o | awk 'NF==3{print $3}' | sort -u > build/a9/own.txt
grep -v -w -F -f build/a9/own.txt build/kernel_syms.ld > build/a9/kernel_syms.ld
$LD -T ath9/ath9.ld -T build/a9/kernel_syms.ld -o build/ath9.elf build/a9/*.o || { echo "ОШИБКА: ath9.elf"; exit 1; }
$OBJCOPY -O binary build/ath9.elf build/ath9.bin
A9_END=$(i386-elf-nm build/ath9.elf | awk '$3=="__ath9_bss_end"{print $1}')
[ $((16#$A9_END)) -le $((0xA080000)) ] || { echo "ОШИБКА: модуль ath9 больше 512 КБ"; exit 1; }
python3 tools/rxl.py build/ath9.bin build/ath9.rxz
# (4.7) модуль /sys/rtw88.bin — Wi-Fi Realtek 802.11ac (rtw88/, из Linux по лицензии BSD), на том же месте, до 1 МБ
mkdir -p build/r88; rm -f build/r88/*
ls rtw88/*.c | A9CC="$CC ${CFLAGS/-O2/-Os} -std=gnu11 -w -Irtw88/inc -Irtw88 -include rtw88/shim.h" xargs -P3 -n1 sh -c '$A9CC -c "$0" -o build/r88/$(basename "${0%.c}").o || { echo "ОШИБКА: $0"; touch build/r88/fail; }'
[ -f build/r88/fail ] && exit 1
i386-elf-nm -g --defined-only build/r88/*.o | awk 'NF==3{print $3}' | sort -u > build/r88/own.txt
grep -v -w -F -f build/r88/own.txt build/kernel_syms.ld > build/r88/kernel_syms.ld
$LD -T ath9/ath9.ld -T build/r88/kernel_syms.ld -e rtw88_header -o build/rtw88.elf build/r88/*.o || { echo "ОШИБКА: rtw88.elf"; exit 1; }
$OBJCOPY -O binary build/rtw88.elf build/rtw88.bin
R8_END=$(i386-elf-nm build/rtw88.elf | awk '$3=="__ath9_bss_end"{print $1}')
[ $((16#$R8_END)) -le $((0xA100000)) ] || { echo "ОШИБКА: модуль rtw88 больше 1 МБ"; exit 1; }
python3 tools/rxl.py build/rtw88.bin build/rtw88.rxz
R9CC="$CC ${CFLAGS/-O2/-Os}" T9LD="-m elf_i386" bash rtw89/build.sh build i386-elf- ath9/ath9.ld || exit 1
R9CC="$CC ${CFLAGS/-O2/-Os}" T9LD="-m elf_i386" bash iwx/build.sh build i386-elf- ath9/ath9.ld || exit 1
R9CC="$CC ${CFLAGS/-O2/-Os}" T9LD="-m elf_i386" bash mwx/build.sh build i386-elf- ath9/ath9.ld || exit 1
R9CC="$CC ${CFLAGS/-O2/-Os}" T9LD="-m elf_i386" bash bwfm/build.sh build i386-elf- ath9/ath9.ld || exit 1
R9CC="$CC ${CFLAGS/-O2/-Os}" T9LD="-m elf_i386" bash lan/build.sh build i386-elf- ath9/ath9.ld || exit 1
R9CC="$CC ${CFLAGS/-O2/-Os}" T9LD="-m elf_i386" bash igpu/build.sh build i386-elf- ath9/ath9.ld || exit 1
R9CC="$CC ${CFLAGS/-O2/-Os}" T9LD="-m elf_i386" bash radeon/build.sh build i386-elf- ath9/ath9.ld || exit 1
echo "    rtw88.bin (Wi-Fi Realtek 802.11ac): $(stat -f%z build/rtw88.bin) байт, сжатый $(stat -f%z build/rtw88.rxz), до 0x$R8_END"
echo "    ath9.bin (Wi-Fi Atheros 802.11n): $(stat -f%z build/ath9.bin) байт, сжатый $(stat -f%z build/ath9.rxz), до 0x$A9_END"
BSS_END=$(i386-elf-nm build/kernel.elf | awk '$3=="__bss_end"{print $1}')
if [ $((16#$BSS_END)) -gt $((0x3F0000)) ]; then     # выше — стек ядра (0x3FF000) и память программ (4 МБ)
    echo "ОШИБКА: переменные ядра до 0x$BSS_END — залезут в стек (0x3F0000 и выше). Большие буферы — в свободную память"
    exit 1
fi
echo "    переменные ядра: до 0x$BSS_END (свободно $(( (0x3F0000 - 16#$BSS_END) / 1024 )) КБ до стека)"
SIZE=$(fsize build/kernel.bin)
echo "    kernel.bin: $SIZE байт"
if [ "$SIZE" -gt 357376 ]; then
    echo "ОШИБКА: сжатое ядро больше 349 КБ — места на дискете больше нет"
    exit 1
fi

echo "--- 6. дискета runix32.img ---"
if [ ! -f runix32.img ]; then
    dd if=/dev/zero of=runix32.img bs=512 count=2880 2>/dev/null
fi
dd if=build/boot.bin of=runix32.img conv=notrunc 2>/dev/null
if [ "$1" = "import" ]; then
    echo "    копируем файлы с ../runix.img"
    dd if=../runix.img of=runix32.img bs=512 skip=100 seek=100 count=1 conv=notrunc 2>/dev/null
fi
dd if=/dev/zero of=runix32.img bs=512 seek=400 count=300 conv=notrunc 2>/dev/null
dd if=/dev/zero of=runix32.img bs=512 seek=264 count=136 conv=notrunc 2>/dev/null
dd if=build/kernel.bin of=runix32.img bs=512 seek=400 count=300 conv=notrunc 2>/dev/null
dd if=/dev/zero of=runix32.img bs=512 seek=1 count=99 conv=notrunc 2>/dev/null
dd if=build/kernel.bin of=runix32.img bs=512 skip=300 seek=264 count=136 conv=notrunc 2>/dev/null   # второй кусок
dd if=/dev/zero of=runix32.img bs=512 seek=101 count=163 conv=notrunc 2>/dev/null
dd if=build/kernel.bin of=runix32.img bs=512 skip=436 seek=1 count=99 conv=notrunc 2>/dev/null     # третий кусок
dd if=build/kernel.bin of=runix32.img bs=512 skip=535 seek=101 count=163 conv=notrunc 2>/dev/null  # четвёртый кусок

# пересборка — не авария: снять отметку "работаю" (байт 41 сектора 100), чтобы не было меню
printf '\x00' | dd of=runix32.img bs=1 seek=$((100 * 512 + 41)) conv=notrunc 2>/dev/null

echo "--- 7. программы (prog/*.c) -> /bin на дискете ---"
nasm -f elf32 prog/crt0.asm -o build/crt0.o
prog/exe/build.sh || exit 1        # (4.6) загрузчик программ Windows: build/exe_blob.bin -> prog/exe.c
for f in prog/*.c; do
    name=$(basename "${f%.c}")
    $CC $CFLAGS -c "$f" -o "build/p_$name.o"
    $LD -T prog/prog.ld -o "build/$name.elf" build/crt0.o "build/p_$name.o"
    $OBJCOPY -O binary "build/$name.elf" "build/$name.bin"
done
# (с 3.0) 64-битные программы (prog64/*.c, подпись RUN6): работают в Runix 64
nasm -f elf64 prog/crt0_64.asm -o build/crt0_64.o
for f in prog64/*.c; do
    name=$(basename "${f%.c}")
    clang -target x86_64-unknown-none-elf -ffreestanding -fno-builtin -nostdlib -fno-pic -fno-pie -mno-red-zone -mcmodel=small -fstack-protector-strong -mstack-protector-guard=global -fno-asynchronous-unwind-tables -O2 -Wno-everything -c "$f" -o "build/p64_$name.o"
    x86_64-elf-ld -T prog/prog.ld -o "build/$name.elf" build/crt0_64.o "build/p64_$name.o"
    x86_64-elf-objcopy -O binary "build/$name.elf" "build/$name.bin"
done
# (4.5) программы — файлами .rux (как .exe у Windows): заголовок, значок, сжатие, проверка (tools/mkrux.py)
python3 tools/mkrux.py --many build prog/*.c prog64/*.c || exit 1
python3 tools/ruxsign.py build/rux.sig $(for f in prog/*.c prog64/*.c; do n=$(basename "${f%.c}"); echo "build/$n.rux"; done) || exit 1   # (4.5) подписанный список (клетка, kguard.c)
[ -f build/rux.sig ] && { python3 tools/fsput.py runix32.img /sys/rux.sig build/rux.sig || echo "ВНИМАНИЕ: на тестовой дискете runix32.img нет места для /sys/rux.sig"; }
for f in prog/*.c prog64/*.c; do
    name=$(basename "${f%.c}")
    python3 tools/fsput.py runix32.img "/bin/$name" - >/dev/null 2>&1     # старая программа без .rux
    python3 tools/fsput.py runix32.img "/bin/$name.rux" "build/$name.rux" || echo "ВНИМАНИЕ: на тестовой дискете runix32.img нет места для /bin/$name.rux"
done

echo "--- 7b. примеры на BASIC (examples/*.bas) -> /docs/basic ---"
for f in examples/*.bas; do
    python3 tools/fsput.py runix32.img "/docs/basic/$(basename "$f")" "$f" || echo "    (нет места для $f — пропущено)"
done
python3 tools/fsput.py runix32.img /sys/brotli.dic -               # словарь Brotli теперь хранится сжатым (brotli.dz)
python3 -c "from tools import rzip;import zlib; open('build/brotli.dz','wb').write(rzip.compress(open('fonts/brotli.dic','rb').read(), 9))"
python3 tools/fsput.py runix32.img /sys/brotli.dz build/brotli.dz   # словарь Brotli (для шрифтов WOFF2), сжатый zlib
python3 tools/rxl.py build/ext.bin build/ext.rxz
python3 tools/fsput.py runix32.img /sys/ext.bin build/ext.rxz || {   # модуль ядра (сжатый: ядро распакует при загрузке)
    # (4.0) без нового модуля программы не работают ("Needs /sys/ext.bin"): освободить место за счёт примеров картинок
    for f in examples/*.bmp; do python3 tools/fsput.py runix32.img "/docs/pictures/$(basename "$f")" - || true; done
    python3 tools/fsput.py runix32.img /sys/ext.bin build/ext.rxz; } || {
    echo "ВНИМАНИЕ: на тестовой дискете runix32.img нет места для нового модуля — там остался старый"
    echo "          (выпускные образы make_iso.sh / make_usb.sh собираются из чистой дискеты и не страдают)"; EXT_STALE=1; }
python3 tools/fsput.py runix32.img /sys/ath.bin build/ath.rxz || echo "ВНИМАНИЕ: на runix32.img нет места для /sys/ath.bin (Wi-Fi)"
python3 tools/fsput.py runix32.img /sys/ext2.bin build/ext2.rxz || echo "ВНИМАНИЕ: на runix32.img нет места для /sys/ext2.bin (JavaScript)"
# раздел EFI для установщика (install): загрузчик UEFI в маленьком FAT12 (1 МБ), сжатый
nasm -f bin $STUB_FLAGS efi/bootx64.asm -o build/BOOTX64.EFI
SECTORS=2048 SPC=1 python3 tools/mkfat.py build/esp.img EFI/BOOT/BOOTX64.EFI=build/BOOTX64.EFI STARTUP.NSH=efi/startup.nsh RUNIX.TXT=efi/runix.txt >/dev/null
python3 -c "from tools import rzip;import zlib,struct; d=open('build/esp.img','rb').read(); open('build/esp.rxz','wb').write(b'RXZ1'+struct.pack('<I',len(d))+rzip.compress(d,9))"
python3 tools/fsput.py runix32.img /sys/esp.rxz build/esp.rxz || echo "ВНИМАНИЕ: на тестовой дискете runix32.img нет места ($(echo '/sys/esp.rxz'))"
python3 tools/fsput.py runix32.img /sys/font.ttf fonts/DejaVuSans.ttf || echo "ВНИМАНИЕ: на тестовой дискете runix32.img нет места (font.ttf)"        # системный шрифт (DejaVu Sans, только нужные буквы)
python3 tools/fsput.py runix32.img /sys/fontb.ttf fonts/DejaVuSans-Bold.ttf || echo "ВНИМАНИЕ: на тестовой дискете runix32.img нет места ($(echo '/sys/fontb.ttf'))"
python3 tools/fsput.py runix32.img /sys/fontm.ttf fonts/DejaVuSansMono.ttf || echo "ВНИМАНИЕ: на тестовой дискете runix32.img нет места ($(echo '/sys/fontm.ttf'))"
python3 tools/fsput.py runix32.img /sys/font-license.txt fonts/LICENSE-DejaVu.txt || echo "ВНИМАНИЕ: на тестовой дискете runix32.img нет места ($(echo '/sys/font-license.txt'))"
for f in build/lang/*.txt build/lang/uni.fnt; do python3 tools/fsput.py runix32.img /sys/$(basename $f) $f || echo "ВНИМАНИЕ: нет места для $(basename $f)"; done   # переводы (сжатые) и шрифт Юникода
python3 tools/make_roots.py build/roots.bin       # доверенные корни для HTTPS (из macOS)
python3 tools/fsput.py runix32.img /etc/ssl/roots.bin build/roots.bin || echo "ВНИМАНИЕ: на тестовой дискете runix32.img нет места ($(echo '/etc/ssl/roots.bin'))"
for f in examples/*.bmp; do                 # картинки для окна Viewer
    python3 tools/fsput.py runix32.img "/docs/pictures/$(basename "$f")" "$f" || echo "    (на дискете нет места для $(basename "$f") — пропущено)"
done
for f in examples/*.mus; do                 # мелодии для программы music
    python3 tools/fsput.py runix32.img "/docs/music/$(basename "$f")" "$f" || echo "    (на тестовой дискете нет места для $(basename "$f"))"
done

echo "--- 7c. обновление для команды update (repo/update, раздаёт ./repo.sh) ---"
mkdir -p repo/update/bin
rm -f repo/update/bin/* repo/update/kernel.bin
cp build/kernel.bin repo/update/kernel4.bin
rm -f repo/update/runix-kernel.sig; [ -f build/runix-kernel.sig ] && cp build/runix-kernel.sig repo/update/runix-kernel.sig
rm -f repo/update/rux.sig; [ -f build/rux.sig ] && cp build/rux.sig repo/update/rux.sig
cp build/boot.bin repo/update/boot.bin
cp build/ext.rxz repo/update/ext.bin            # сжатый модуль (новое ядро приезжает вместе с ним и умеет распаковать)
cp build/ext2.rxz repo/update/ext2.bin          # (3.6) модуль JavaScript
cp build/ath.rxz repo/update/ath.bin            # (4.4) Wi-Fi Atheros
cp build/ath9.rxz repo/update/ath9.bin          # (4.5) Wi-Fi Atheros 802.11n
cp build/lan.rxz repo/update/lan.bin            # (4.7) новые проводные карты: приезжает с обновлением, пока сеть ещё работает
cp build/igpu.rxz repo/update/igpu.bin          # (4.7) видеокарты Intel HD и новее
cp build/radeon.rxz repo/update/radeon.bin          # (4.7) видеокарты AMD Radeon
for f in build/lang/*.txt build/lang/uni.fnt; do cp $f repo/update/$(basename $f); done   # переводы (сжатые) и шрифт Юникода
cp fonts/DejaVuSans.ttf repo/update/font.ttf; cp fonts/DejaVuSans-Bold.ttf repo/update/fontb.ttf; cp fonts/DejaVuSansMono.ttf repo/update/fontm.ttf
cp build/roots.bin repo/update/roots.bin
cp build/brotli.dz repo/update/brotli.dz
cp pictures/aero-big.webp repo/update/aero.web   # (4.7) обои Frutiger: обновление привозит крупные (на образе — маленькие)
{
    echo "build $BUILD_ID"
    echo "version $(cat distro.h runix.h 2>/dev/null | grep -E 'define RUNIX_(VERSION|BASE) +"' | head -1 | cut -d'"' -f2)"
    echo "kernel kernel4.bin"
    echo "boot boot.bin"
    echo "put /sys/ext2.bin ext2.bin"
    echo "put /sys/ath.bin ath.bin"                  # (4.4) Wi-Fi Atheros, батарея, крышка
    echo "put /sys/ath9.bin ath9.bin"                # (4.5) Wi-Fi Atheros 802.11n
    echo "put /sys/lan.bin lan.bin"                  # (4.7) новые проводные карты
    echo "put /sys/igpu.bin igpu.bin"                # (4.7) видеокарты Intel HD и новее
    echo "put /sys/radeon.bin radeon.bin"                # (4.7) видеокарты AMD Radeon
    for f in build/lang/*.txt build/lang/uni.fnt; do echo "put /sys/$(basename $f) $(basename $f)"; done
    echo "put /sys/font.ttf font.ttf"
    [ -f build/runix-kernel.sig ] && echo "put /sys/runix-kernel.sig runix-kernel.sig"   # (4.5) подпись нового ядра
    [ -f build/rux.sig ] && echo "put /sys/rux.sig rux.sig"                               # (4.5) подписанный список программ
    echo "put /sys/fontb.ttf fontb.ttf"
    echo "put /sys/fontm.ttf fontm.ttf"
    echo "put /etc/ssl/roots.bin roots.bin"
    echo "put /sys/brotli.dz brotli.dz"              # (4.6) на 64-битном Live CD его нет: место занял Wi-Fi
    echo "put /sys/aero.web aero.web"
    for f in prog/*.c prog64/*.c; do
        name=$(basename "${f%.c}")
        cp "build/$name.rux" "repo/update/bin/$name.rux"
        echo "put /bin/$name.rux bin/$name.rux"
    done
    echo "put /sys/ext.bin ext.bin"                  # (4.7) последним: сразу за ним ставится ядро
} > repo/update/manifest.txt
tools/updinfo.sh repo/update                      # (4.7) upd.txt: "что нового" и размеры файлов
tools/sign.sh manifest repo/update                # (3.3) хеши файлов + подпись автора

echo "Готово / Done: runix32.img. Запуск / run: ./run.sh"
