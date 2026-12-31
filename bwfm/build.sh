# (4.7) модуль /sys/bwfm.bin — Wi-Fi Broadcom (bwfm/, из OpenBSD), с 0xB000000 (RTW89_BASE), до 1 МБ (дальше его память).
# Вызов: build.sh ПАПКА ПРИСТАВКА-ИНСТРУМЕНТОВ СЦЕНАРИЙ-LD; команда компилятора — в $R9CC
B=$1; T=$2; mkdir -p $B/bwfm; rm -f $B/bwfm/*.o
for f in glue bwfm; do $R9CC -std=gnu11 -w -I. -Iath -Ibwfm -c bwfm/$f.c -o $B/bwfm/$f.o || { echo "ОШИБКА: bwfm/$f.c"; exit 1; }; done
${T}nm -g --defined-only $B/bwfm/*.o | awk 'NF==3{print $3}' | sort -u > $B/bwfm/own.txt
grep -v -w -F -f $B/bwfm/own.txt $B/kernel_syms.ld > $B/bwfm/kernel_syms.ld
sed 's/0xA000000/0xB000000/; s/ath9_header/bwfm_header/' $3 > $B/bwfm/mod.ld
${T}ld ${T9LD:-} -T $B/bwfm/mod.ld -T $B/bwfm/kernel_syms.ld -o $B/bwfm.elf $B/bwfm/*.o || { echo "ОШИБКА: bwfm.elf"; exit 1; }
${T}objcopy -O binary $B/bwfm.elf $B/bwfm.bin
END=$(${T}nm $B/bwfm.elf | awk '$3=="__ath9_bss_end"{print $1}')
[ $((16#$END)) -le $((0xB0FF000)) ] || { echo "ОШИБКА: модуль bwfm больше 1 МБ"; exit 1; }
python3 tools/rxl.py $B/bwfm.bin $B/bwfm.rxz || exit 1
echo "    bwfm.bin (Wi-Fi Broadcom): $(stat -f%z $B/bwfm.bin) байт, сжатый $(stat -f%z $B/bwfm.rxz), до 0x$END"
