#!/bin/bash
# asound.c -> ../lxsnd.inc. Имена функций-заглушек: build.sh СПИСОК (строки имя@версия, из readelf --dyn-syms chrome) обновит stubs.h
cd "$(dirname "$0")"; T=$(mktemp -d)
[ -n "$1" ] && sed 's/@.*//' "$1" > "$T/names" && awk -F@ '{v[$NF]=v[$NF] " " $1 ";"} END {for (k in v) print k " { global:" v[k] (k=="ALSA_0.9" ? " local: *;" : "") " };"}' "$1" | sort > versions.map
[ -n "$1" ] && while read -r f; do grep -q "[ *]$f(" asound.c || case $f in *_sizeof) echo "EXP int $f(void) { return 256; }";; *_free) echo "EXP int $f(void) { return 0; }";; *) echo "EXP int $f(void) { return -2; }";; esac; done < "$T/names" > stubs.h
clang -target x86_64-unknown-elf -Os -fPIC -ffreestanding -fvisibility=hidden -fno-stack-protector -fno-asynchronous-unwind-tables -Wall -c asound.c -o "$T/a.o" || exit 1
x86_64-elf-ld -shared -s -soname libasound.so.2 --hash-style=gnu --version-script=versions.map -z max-page-size=4096 -z noexecstack -o "$T/a.so" "$T/a.o" || exit 1
python3 - "$T/a.so" <<'P'
import sys
b=open(sys.argv[1],'rb').read()
o='/* сделано ext2/lxsnd/build.sh */\nstatic const unsigned char ci_snd[] = {\n'
for i in range(0,len(b),32): o+=','.join(map(str,b[i:i+32]))+',\n'
open('../lxsnd.inc','w').write(o+'};\n'); print('libasound',len(b))
P
rm -r "$T"
