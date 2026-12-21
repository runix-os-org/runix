#!/bin/bash
# ============================================================
#  tools/sign.sh — (с 3.3) подпись пакетов и обновлений Runix.
#  Секретный ключ: ~/Runix/keys/runix-sign.pem (НИКОМУ не давать,
#  не класть на сайт; потеряете — придётся выпускать новый ключ
#  вместе с новой версией Runix). Открытый ключ — в ядре (signkey.inc).
#    tools/sign.sh sums DIR      — DIR/SHA256SUMS (+ .sig): пакеты Магазина
#    tools/sign.sh manifest DIR  — строки "sha256 ФАЙЛ ХЕШ" в DIR/manifest.txt (+ .sig): update
#    tools/sign.sh pubkey        — signkey.inc из ключа
# ============================================================
set -e
KEY="$HOME/Runix/keys/runix-sign.pem"
cd "$(dirname "$0")/.."
if [ ! -f "$KEY" ]; then echo "    ВНИМАНИЕ: нет ключа $KEY - без подписи (Runix 3.3+ не поставит такие пакеты)"; exit 0; fi
sign() { openssl dgst -sha256 -sign "$KEY" -out "$1.sig" "$1"; }
case "$1" in
sums)
    ( cd "$2"; : > SHA256SUMS.new
      for f in *; do [ -f "$f" ] || continue; case "$f" in SHA256SUMS*) continue;; esac
          echo "$(shasum -a 256 "$f" | cut -d' ' -f1)  $f" >> SHA256SUMS.new; done
      mv SHA256SUMS.new SHA256SUMS )
    sign "$2/SHA256SUMS"
    echo "    подписано: $2/SHA256SUMS ($(wc -l < "$2/SHA256SUMS" | tr -d ' ') файлов)" ;;
manifest)
    M="$2/manifest.txt"
    grep -v '^sha256 ' "$M" > "$M.new" || true
    ( cd "$2"; for f in * */*; do [ -f "$f" ] || continue; case "$f" in manifest.*) continue;; esac   # (4.3) и подпапки (bin/ИМЯ)
          echo "sha256 $f $(shasum -a 256 "$f" | cut -d' ' -f1)"; done ) >> "$M.new"
    mv "$M.new" "$M"
    sign "$M"
    echo "    подписано: $M" ;;
pubkey)
    openssl rsa -in "$KEY" -noout -modulus 2>/dev/null | cut -d= -f2 | python3 -c '
import sys; h=sys.stdin.read().strip(); b=bytes.fromhex(h)
print("/* signkey.inc — открытый ключ подписи Runix (tools/sign.sh pubkey). Секретный — только у автора. */")
print("static const u8 sign_n[%d] = {" % len(b)); print(",".join("0x%02x" % x for x in b)); print("};")
print("static const u8 sign_e[3] = { 0x01, 0x00, 0x01 };")' > signkey.inc
    echo "    signkey.inc: $(wc -c < signkey.inc) байт" ;;
esac
