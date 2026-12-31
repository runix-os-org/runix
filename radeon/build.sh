# (4.7) модуль /sys/radeon.bin — видеокарты AMD Radeon (radeon/), с 0xBE00000 (IGPU_BASE), до 1 МБ.
# Вызов: build.sh ПАПКА ПРИСТАВКА-ИНСТРУМЕНТОВ СЦЕНАРИЙ-LD; команда компилятора — в $R9CC
B=$1; T=$2; mkdir -p $B/radeon; rm -f $B/radeon/*.o
for f in glue radeon atom; do $R9CC -std=gnu11 -w -I. -Iath -Iradeon $RDEF -c radeon/$f.c -o $B/radeon/$f.o || { echo "ОШИБКА: radeon/$f.c"; exit 1; }; done
${T}nm -g --defined-only $B/radeon/*.o | awk 'NF==3{print $3}' | sort -u > $B/radeon/own.txt
grep -v -w -F -f $B/radeon/own.txt $B/kernel_syms.ld > $B/radeon/kernel_syms.ld
sed 's/0xA000000/0xBE00000/; s/ath9_header/radeon_header/' $3 > $B/radeon/mod.ld
${T}ld ${T9LD:-} -T $B/radeon/mod.ld -T $B/radeon/kernel_syms.ld -o $B/radeon.elf $B/radeon/*.o || { echo "ОШИБКА: radeon.elf"; exit 1; }
${T}objcopy -O binary $B/radeon.elf $B/radeon.bin
END=$(${T}nm $B/radeon.elf | awk '$3=="__ath9_bss_end"{print $1}')
[ $((16#$END)) -le $((0xBE9F000)) ] || { echo "ОШИБКА: модуль radeon больше 640 КБ"; exit 1; }
python3 tools/rxl.py $B/radeon.bin $B/radeon.rxz || exit 1
echo "    radeon.bin (видеокарты AMD Radeon): $(stat -f%z $B/radeon.bin) байт, сжатый $(stat -f%z $B/radeon.rxz), до 0x$END"
