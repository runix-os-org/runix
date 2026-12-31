# (4.7) модуль /sys/wl.bin — прослойка к закрытому драйверу Broadcom (wl/), только 64 бита, с 0xB000000 (RTW89_BASE), до 1 МБ (дальше его память).
# Вызов: build.sh ПАПКА ПРИСТАВКА-ИНСТРУМЕНТОВ СЦЕНАРИЙ-LD; команда компилятора — в $R9CC
B=$1; T=$2; mkdir -p $B/wl; rm -f $B/wl/*.o
for f in glue wl; do $R9CC -std=gnu11 -w -I. -Iath -Ibwfm -c wl/$f.c -o $B/wl/$f.o || { echo "ОШИБКА: wl/$f.c"; exit 1; }; done
${T}nm -g --defined-only $B/wl/*.o | awk 'NF==3{print $3}' | sort -u > $B/wl/own.txt
grep -v -w -F -f $B/wl/own.txt $B/kernel_syms.ld > $B/wl/kernel_syms.ld
sed 's/0xA000000/0xB000000/; s/ath9_header/wl_header/' $3 > $B/wl/mod.ld
${T}ld ${T9LD:-} -T $B/wl/mod.ld -T $B/wl/kernel_syms.ld -o $B/wl.elf $B/wl/*.o || { echo "ОШИБКА: wl.elf"; exit 1; }
${T}objcopy -O binary $B/wl.elf $B/wl.bin
END=$(${T}nm $B/wl.elf | awk '$3=="__ath9_bss_end"{print $1}')
[ $((16#$END)) -le $((0xB0FF000)) ] || { echo "ОШИБКА: модуль wl больше 1 МБ"; exit 1; }
python3 tools/rxl.py $B/wl.bin $B/wl.rxz || exit 1
echo "    wl.bin (Wi-Fi Broadcom): $(stat -f%z $B/wl.bin) байт, сжатый $(stat -f%z $B/wl.rxz), до 0x$END"
