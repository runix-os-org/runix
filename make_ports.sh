#!/bin/bash
# ============================================================
#  make_ports.sh — программы, перенесённые с Unix (Runix 2.6).
#  Библиотека C rlibc (prog/libc) + программы из ports/ДЛЯ_КАЖДОЙ.
#  Это "большие" программы: файл с подписью RUNB, живут с адреса 1 ГБ,
#  памяти 11.5 МБ (prog.c). Результат — build/ports/ИМЯ.bin
#  ./make_ports.sh            всё
#  ./make_ports.sh doom       одну
# ============================================================
set -e
cd "$(dirname "$0")"
# (с 3.1) ./make_ports.sh 64 [имя] — 64-битные версии (clang, заголовок RUB6) -> build/ports64/ИМЯ.bin
if [ "$1" = "64" ]; then
    shift
    CC="clang -target x86_64-unknown-none-elf"
    CF="-ffreestanding -fno-builtin -nostdlib -nostdinc -isystem $(clang -print-resource-dir)/include -fno-pic -fno-pie -mcmodel=small -fno-stack-protector -fno-asynchronous-unwind-tables -O2 -std=gnu99 -Iprog/libc/include -w"
    mkdir -p build/ports64 build/rlibc64
    for f in libc stdio math net thread proc; do $CC $CF -c prog/libc/$f.c -o build/rlibc64/$f.o; done
    nasm -f elf64 prog/libc/setjmp64.asm -o build/rlibc64/setjmp.o
    nasm -f elf64 prog/libc/crt0b64.asm -o build/rlibc64/crt0b.o
    rm -f build/rlibc64/rlibc.a
    x86_64-elf-ar rcs build/rlibc64/rlibc.a build/rlibc64/libc.o build/rlibc64/stdio.o build/rlibc64/math.o build/rlibc64/net.o build/rlibc64/thread.o build/rlibc64/proc.o build/rlibc64/setjmp.o
    want=${1:-all}
    for d in ports/*/; do
        n=$(basename "$d")
        [ "$want" = all ] || [ "$want" = "$n" ] || continue
        [ -x "$d/build.sh" ] && continue             # (4.7) своя сборка (C++, make_cxx.sh) — ниже, сразу для 32 и 64
        [ -f "$d/LIBS" ] && { echo "    $n: пропуск (готовая 32-битная библиотека)"; continue; }
        extra=""; [ -f "$d/CFLAGS" ] && extra=$(cat "$d/CFLAGS")
        [ -x "$d/prebuild.sh" ] && "$d/prebuild.sh"
        mkdir -p build/ports64/$n
        objs=""
        ok=1
        for c in $d*.c; do
            o=build/ports64/$n/$(basename "${c%.c}").o
            $CC $CF $extra -c "$c" -o "$o" || { ok=0; break; }
            objs="$objs $o"
        done
        [ $ok = 1 ] || { echo "    $n: ошибка компиляции"; continue; }
        if x86_64-elf-ld -T prog/libc/progb.ld -o build/ports64/$n.elf build/rlibc64/crt0b.o $objs build/rlibc64/rlibc.a 2> build/ports64/$n.lderr; then
            x86_64-elf-objcopy -O binary build/ports64/$n.elf build/ports64/$n.bin
            echo "    $n (64): $(stat -f%z build/ports64/$n.bin) байт"
        else echo "    $n: ошибка сборки ($(head -2 build/ports64/$n.lderr | tr '\n' ' '))"; fi
    done
    exit 0
fi
mkdir -p prog/ui
sed 's|#include "runix.h"|#include "rui_shim.h"|' ttf.c > prog/ui/ttf_ui.inc     # (4.3) шрифты TrueType ядра — и редакторам (rui.h)
sed -e 's|#include "runix.h"|#include "rui_shim.h"|' -e 's|#define MAX_PIXELS (2560 \* 1024)|#define MAX_PIXELS IMG_MAXPX|' -e 's|IMG_WORK + 0x800000|IMG_WORK + IMG_WORK_SIZE|' -e 's|be32(|img_be32(|g' image.c > prog/ui/image_ui.inc   # (4.3) JPEG и GIF ядра — графическому редактору
CC=i386-elf-gcc
LIBGCC=$($CC -print-libgcc-file-name)
CF="-m32 -fno-defer-pop -ffreestanding -fno-builtin -nostdlib -nostdinc -isystem $($CC -print-file-name=include) -isystem $($CC -print-file-name=include-fixed) -fno-pic -fno-stack-protector -O2 -std=gnu99 -Iprog/libc/include -w"   # только свои заголовки (и stdarg/stdint компилятора)
mkdir -p build/ports build/rlibc
for f in libc stdio math net thread proc; do $CC $CF -c prog/libc/$f.c -o build/rlibc/$f.o; done
nasm -f elf32 prog/libc/setjmp.asm -o build/rlibc/setjmp.o
nasm -f elf32 prog/libc/crt0b.asm -o build/rlibc/crt0b.o
rm -f build/rlibc/rlibc.a
i386-elf-ar rcs build/rlibc/rlibc.a build/rlibc/libc.o build/rlibc/stdio.o build/rlibc/math.o build/rlibc/net.o build/rlibc/thread.o build/rlibc/proc.o build/rlibc/setjmp.o
build_prog() {    # имя, папка с .c, доп. флаги
    local name=$1 dir=$2 extra=$3
    mkdir -p build/ports/$name
    local objs=""
    for c in $dir/*.c; do
        o=build/ports/$name/$(basename "${c%.c}").o
        $CC $CF $extra -c "$c" -o "$o"
        objs="$objs $o"
    done
    local libs=""
    [ -f "$dir/LIBS" ] && libs=$(cat "$dir/LIBS")          # готовые библиотеки (MicroPython)
    i386-elf-ld -T prog/libc/progb.ld -o build/ports/$name.elf build/rlibc/crt0b.o $objs --start-group $libs build/rlibc/rlibc.a $LIBGCC --end-group
    i386-elf-objcopy -O binary build/ports/$name.elf build/ports/$name.bin
    echo "    $name: $(stat -f%z build/ports/$name.bin) байт"
}
want=${1:-all}
for d in ports/*/; do
    n=$(basename "$d")
    [ "$want" = all ] || [ "$want" = "$n" ] || continue
    [ -x "$d/build.sh" ] && { [ -f build/cxx/32/libcxx.a ] && [ -f build/cxx/64/libcxx.a ] || ./make_cxx.sh lib; "$d/build.sh"; continue; }
    extra=""
    [ -f "$d/CFLAGS" ] && extra=$(cat "$d/CFLAGS")
    [ -x "$d/prebuild.sh" ] && "$d/prebuild.sh"
    build_prog "$n" "${d%/}" "$extra"
done
