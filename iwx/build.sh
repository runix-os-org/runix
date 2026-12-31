# (4.7) модуль /sys/iwx.bin — Wi-Fi 6 Intel (iwx/, из OpenBSD), с 0xB000000 (RTW89_BASE), до 1 МБ (дальше его память).
# Вызов: build.sh ПАПКА ПРИСТАВКА-ИНСТРУМЕНТОВ СЦЕНАРИЙ-LD; команда компилятора — в $R9CC
B=$1; T=$2; mkdir -p $B/iwx; rm -f $B/iwx/*.o
for f in glue iwx; do $R9CC -std=gnu11 -w -I. -Iath -Iiwx -c iwx/$f.c -o $B/iwx/$f.o || { echo "ОШИБКА: iwx/$f.c"; exit 1; }; done
${T}nm -g --defined-only $B/iwx/*.o | awk 'NF==3{print $3}' | sort -u > $B/iwx/own.txt
grep -v -w -F -f $B/iwx/own.txt $B/kernel_syms.ld > $B/iwx/kernel_syms.ld
sed 's/0xA000000/0xB000000/; s/ath9_header/iwx_header/' $3 > $B/iwx/mod.ld
${T}ld ${T9LD:-} -T $B/iwx/mod.ld -T $B/iwx/kernel_syms.ld -o $B/iwx.elf $B/iwx/*.o || { echo "ОШИБКА: iwx.elf"; exit 1; }
${T}objcopy -O binary $B/iwx.elf $B/iwx.bin
END=$(${T}nm $B/iwx.elf | awk '$3=="__ath9_bss_end"{print $1}')
[ $((16#$END)) -le $((0xB0FF000)) ] || { echo "ОШИБКА: модуль iwx больше 1 МБ"; exit 1; }
python3 tools/rxl.py $B/iwx.bin $B/iwx.rxz || exit 1
echo "    iwx.bin (Wi-Fi 6 Intel): $(stat -f%z $B/iwx.bin) байт, сжатый $(stat -f%z $B/iwx.rxz), до 0x$END"
