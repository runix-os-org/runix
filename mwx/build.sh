# (4.7) модуль /sys/mwx.bin — Wi-Fi 6 и 7 MediaTek (mwx/, из OpenBSD), с 0xB000000 (RTW89_BASE), до 1 МБ (дальше его память).
# Вызов: build.sh ПАПКА ПРИСТАВКА-ИНСТРУМЕНТОВ СЦЕНАРИЙ-LD; команда компилятора — в $R9CC
B=$1; T=$2; mkdir -p $B/mwx; rm -f $B/mwx/*.o
for f in glue mwx; do $R9CC -std=gnu11 -w -I. -Iath -Imwx -c mwx/$f.c -o $B/mwx/$f.o || { echo "ОШИБКА: mwx/$f.c"; exit 1; }; done
${T}nm -g --defined-only $B/mwx/*.o | awk 'NF==3{print $3}' | sort -u > $B/mwx/own.txt
grep -v -w -F -f $B/mwx/own.txt $B/kernel_syms.ld > $B/mwx/kernel_syms.ld
sed 's/0xA000000/0xB000000/; s/ath9_header/mwx_header/' $3 > $B/mwx/mod.ld
${T}ld ${T9LD:-} -T $B/mwx/mod.ld -T $B/mwx/kernel_syms.ld -o $B/mwx.elf $B/mwx/*.o || { echo "ОШИБКА: mwx.elf"; exit 1; }
${T}objcopy -O binary $B/mwx.elf $B/mwx.bin
END=$(${T}nm $B/mwx.elf | awk '$3=="__ath9_bss_end"{print $1}')
[ $((16#$END)) -le $((0xB0FF000)) ] || { echo "ОШИБКА: модуль mwx больше 1 МБ"; exit 1; }
python3 tools/rxl.py $B/mwx.bin $B/mwx.rxz || exit 1
echo "    mwx.bin (Wi-Fi 6 и 7 MediaTek): $(stat -f%z $B/mwx.bin) байт, сжатый $(stat -f%z $B/mwx.rxz), до 0x$END"
