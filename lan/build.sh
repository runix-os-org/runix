# (4.7) модуль /sys/lan.bin — новые проводные карты Intel и Realtek (lan/, из OpenBSD), с 0xBC00000 (LAN_BASE), до 1 МБ (дальше его память).
# Вызов: build.sh ПАПКА ПРИСТАВКА-ИНСТРУМЕНТОВ СЦЕНАРИЙ-LD; команда компилятора — в $R9CC
B=$1; T=$2; mkdir -p $B/lan; rm -f $B/lan/*.o
for f in glue lan igc; do $R9CC -std=gnu11 -w -I. -Iath -Ilan -c lan/$f.c -o $B/lan/$f.o || { echo "ОШИБКА: lan/$f.c"; exit 1; }; done
${T}nm -g --defined-only $B/lan/*.o | awk 'NF==3{print $3}' | sort -u > $B/lan/own.txt
grep -v -w -F -f $B/lan/own.txt $B/kernel_syms.ld > $B/lan/kernel_syms.ld
sed 's/0xA000000/0xBC00000/; s/ath9_header/lan_header/' $3 > $B/lan/mod.ld
${T}ld ${T9LD:-} -T $B/lan/mod.ld -T $B/lan/kernel_syms.ld -o $B/lan.elf $B/lan/*.o || { echo "ОШИБКА: lan.elf"; exit 1; }
${T}objcopy -O binary $B/lan.elf $B/lan.bin
END=$(${T}nm $B/lan.elf | awk '$3=="__ath9_bss_end"{print $1}')
[ $((16#$END)) -le $((0xBCFF000)) ] || { echo "ОШИБКА: модуль lan больше 1 МБ"; exit 1; }
python3 tools/rxl.py $B/lan.bin $B/lan.rxz || exit 1
echo "    lan.bin (проводные Intel и Realtek): $(stat -f%z $B/lan.bin) байт, сжатый $(stat -f%z $B/lan.rxz), до 0x$END"
