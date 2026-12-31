# (4.7) модуль /sys/igpu.bin — видеокарты Intel HD, UHD, Iris (igpu/), с 0xBE00000 (IGPU_BASE), до 1 МБ.
# Вызов: build.sh ПАПКА ПРИСТАВКА-ИНСТРУМЕНТОВ СЦЕНАРИЙ-LD; команда компилятора — в $R9CC
B=$1; T=$2; mkdir -p $B/igpu; rm -f $B/igpu/*.o
for f in glue igpu; do $R9CC -std=gnu11 -w -I. -Iath -Iigpu -c igpu/$f.c -o $B/igpu/$f.o || { echo "ОШИБКА: igpu/$f.c"; exit 1; }; done
${T}nm -g --defined-only $B/igpu/*.o | awk 'NF==3{print $3}' | sort -u > $B/igpu/own.txt
grep -v -w -F -f $B/igpu/own.txt $B/kernel_syms.ld > $B/igpu/kernel_syms.ld
sed 's/0xA000000/0xBE00000/; s/ath9_header/igpu_header/' $3 > $B/igpu/mod.ld
${T}ld ${T9LD:-} -T $B/igpu/mod.ld -T $B/igpu/kernel_syms.ld -o $B/igpu.elf $B/igpu/*.o || { echo "ОШИБКА: igpu.elf"; exit 1; }
${T}objcopy -O binary $B/igpu.elf $B/igpu.bin
END=$(${T}nm $B/igpu.elf | awk '$3=="__ath9_bss_end"{print $1}')
[ $((16#$END)) -le $((0xBEFF000)) ] || { echo "ОШИБКА: модуль igpu больше 1 МБ"; exit 1; }
python3 tools/rxl.py $B/igpu.bin $B/igpu.rxz || exit 1
echo "    igpu.bin (видеокарты Intel): $(stat -f%z $B/igpu.bin) байт, сжатый $(stat -f%z $B/igpu.rxz), до 0x$END"
