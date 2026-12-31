#!/bin/bash
# ============================================================
#  tools/updinfo.sh ПАПКА — (4.7) файл upd.txt для окна обновления:
#  "что нового" (whatsnew.txt: строки "ru ..." и "en ...") и размеры
#  файлов (полоска загрузки). Запускать до tools/sign.sh manifest.
# ============================================================
set -e
cd "$(dirname "$0")/.."
( grep -E '^(ru|en) ' whatsnew.txt
  cd "$1"
  for f in * */*; do [ -f "$f" ] || continue; case "$f" in manifest.*|upd.txt) continue;; esac
      echo "size $f $(stat -f %z "$f")"; done ) > "$1/upd.txt.new"
mv "$1/upd.txt.new" "$1/upd.txt"
[ "$(stat -f %z "$1/upd.txt")" -lt 4096 ] || { echo "ОШИБКА: upd.txt больше 4 КБ"; exit 1; }
