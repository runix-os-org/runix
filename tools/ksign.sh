#!/bin/bash
# (4.5) tools/ksign.sh ЯДРО ВЫХОД — подпись ядра для замка (kguard.c):
#   строка "runix-kernel ДЛИНА SHA256\n" + подпись RSA-2048 этой строки (256 байт).
#   Ключ — тот же, что у обновлений (keys/sign.pem или $RUNIX_KEY); без ключа подписи нет (ядро "not signed").
KEY="${RUNIX_KEY:-keys/sign.pem}"
rm -f "$2"
[ -f "$KEY" ] || { echo "    ВНИМАНИЕ: нет ключа — ядро без подписи"; exit 0; }
L="$2.line"
printf 'runix-kernel %d %s\n' "$(($(wc -c < "$1")))" "$(shasum -a 256 "$1" | cut -d' ' -f1)" > "$L"
openssl dgst -sha256 -sign "$KEY" -out "$L.sig" "$L" || exit 1
cat "$L" "$L.sig" > "$2"; rm -f "$L" "$L.sig"
echo "    ядро подписано: $2"
