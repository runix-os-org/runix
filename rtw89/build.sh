# (4.7) модули /sys/rtw89a.bin (RTL8852AE), rtw89b.bin (RTL8851BE, RTL8852BE), rtw89c.bin (RTL8852CE) — Wi-Fi 6 Realtek из Linux (GPL-2.0 или BSD-3-Clause),
# с 0xB000000 (RTW89_BASE), до 3 МБ. Вызов: build.sh ПАПКА ПРИСТАВКА-ИНСТРУМЕНТОВ СЦЕНАРИЙ-LD; команда компилятора — в $R9CC
B=$1; T=$2; mkdir -p $B/r89; rm -f $B/r89/*.o $B/r89/fail
ls rtw89/*.c | O=$B/r89 xargs -P3 -n1 sh -c '$R9CC -std=gnu11 -w -Irtw89/inc -Irtw89 -include rtw89/shim.h -c "$0" -o $O/$(basename "${0%.c}").o || { echo "ОШИБКА: $0"; touch $O/fail; }'
[ -f $B/r89/fail ] && exit 1
${T}nm -g --defined-only $B/r89/*.o | awk 'NF==3{print $3}' | sort -u > $B/r89/own.txt
grep -v -w -F -f $B/r89/own.txt $B/kernel_syms.ld > $B/r89/kernel_syms.ld
sed 's/0xA000000/0xB000000/; s/ath9_header/rtw89_header/' $3 > $B/r89/mod.ld
COMMON=$(ls $B/r89/*.o | grep -v '/rtw88')
one() {
    M=rtw89$1; shift
    ${T}ld ${T9LD:-} -T $B/r89/mod.ld -T $B/r89/kernel_syms.ld -o $B/$M.elf $COMMON "$@" || { echo "ОШИБКА: $M.elf"; return 1; }
    ${T}objcopy -O binary $B/$M.elf $B/$M.bin
    END=$(${T}nm $B/$M.elf | awk '$3=="__ath9_bss_end"{print $1}')
    [ $((16#$END)) -le $((0xB2FC000)) ] || { echo "ОШИБКА: модуль $M больше 3 МБ"; return 1; }
    python3 tools/rxl.py $B/$M.bin $B/$M.rxz || return 1
    echo "    $M.bin (Wi-Fi 6 Realtek): $(stat -f%z $B/$M.bin) байт, сжатый $(stat -f%z $B/$M.rxz), до 0x$END"
}
one a $B/r89/rtw8852a*.o & P1=$!; one b $B/r89/rtw8851b*.o $B/r89/rtw8852b*.o & P2=$!; one c $B/r89/rtw8852c*.o & P3=$!
wait $P1 && wait $P2 && wait $P3
