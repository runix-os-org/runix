#!/bin/bash
# ============================================================
#  make_os.sh — собрать СВОЮ систему на базе Runix / build YOUR OWN system.
#    ./make_os.sh                      настройки из distro.conf, 32 и 64 бита
#    ./make_os.sh distros/retro.conf   другой файл настроек
#    ./make_os.sh distro.conf 32       только 32 бита (или 64)
#  Результат / result: out/ИМЯ-32.iso, out/ИМЯ-64.iso и образы флешки *-usb.img
# ============================================================
set -e
cd "$(dirname "$0")"
CONF=${1:-distro.conf}; BITS=${2:-all}
[ -f "$CONF" ] || { echo "Нет файла / no such file: $CONF"; exit 1; }
case $BITS in all|32|64) ;; *) echo "32, 64 или / or all"; exit 1 ;; esac
. tools/env.sh
SLUG=$(sed -n 's/^NAME *= *//p' "$CONF" | tail -1 | sed 's/ *$//' | tr 'A-Z ' 'a-z-')
[ -n "$SLUG" ] || { echo "$CONF: NAME?"; exit 1; }
export RUNIX_KEY="${RUNIX_KEY:-$PWD/keys/$SLUG.pem}"
STAGE="$PWD/build-os/$SLUG"; OUT="$PWD/out"
mkdir -p "$OUT" build-os
python3 tools/distro.py stage "$CONF" "$STAGE"
cd "$STAGE"
export CPPFLAGS_OS="-DDISTRO"
LOG="$OUT/$SLUG.log"; : > "$LOG"
run() { echo "  $*"; "$@" >> "$LOG" 2>&1 || { echo "ОШИБКА / ERROR. Конец журнала / end of the log ($LOG):"; tail -15 "$LOG"; exit 1; }; }
run ./make.sh
[ $BITS = 32 ] || run ./make64.sh
if [ $BITS != 64 ]; then run ./make_iso.sh; run ./make_usb.sh; mv runix.iso "$OUT/$SLUG-32.iso"; mv runix-usb.img "$OUT/$SLUG-32-usb.img"; fi
if [ $BITS != 32 ]; then run ./make_iso.sh 64; run ./make_usb.sh 64; mv runix64.iso "$OUT/$SLUG-64.iso"; mv runix64-usb.img "$OUT/$SLUG-64-usb.img"; fi
echo "Готово / Done:"; ls -lh "$OUT/$SLUG"-*
[ $BITS = 32 ] && B=32 || B=64
echo "Запуск / run: ./run.sh out/$SLUG-$B.iso"
