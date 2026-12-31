#!/bin/bash
# загрузчик .exe -> build/exe_blob.bin (вставляется в prog/exe.c). Зовёт make.sh из ~/Runix/c
set -e
CC=i386-elf-gcc; O=build/exe; mkdir -p $O; L=prog/libc
F="-m32 -march=i686 -ffreestanding -fno-pic -fno-builtin -Os -std=gnu99 -fcommon -w -ffunction-sections -fdata-sections -mno-sse -DRX_EXE -I$L/include"
SP="-fstack-protector-strong -mstack-protector-guard=global"
nasm -f elf32 prog/exe/start.asm -o $O/start.o
nasm -f elf32 $L/setjmp.asm -o $O/setjmp.o
$CC $F $SP -c prog/exe/win.c -o $O/win.o
$CC $F -Dopen=k_open -Dread=k_read -Dwrite=k_write -Dclose=k_close -Dlseek=k_lseek -c $L/libc.c -o $O/libc.o
$CC $F $SP -c $L/stdio.c -o $O/stdio.o
$CC $F -c $L/math.c -o $O/math.o
i386-elf-ld --gc-sections -T prog/exe/exe.ld -o $O/exe.elf $O/start.o $O/win.o $O/libc.o $O/stdio.o $O/math.o $O/setjmp.o "$($CC -m32 -print-libgcc-file-name)"
i386-elf-objcopy -O binary $O/exe.elf build/exe_blob.bin
echo "    загрузчик .exe: $(stat -f%z build/exe_blob.bin) байт, память до 0x$(i386-elf-nm $O/exe.elf | awk '$3=="_end"{print $1}')"
