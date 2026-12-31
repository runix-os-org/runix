# tools/env.sh — общее для make*.sh: размер файла, работа в несколько потоков, компиляторы.
#   macOS: i386-elf-gcc, i386-elf-binutils, x86_64-elf-binutils (MacPorts или Homebrew).
#   Linux: если их нет, берём обычные gcc -m32 и binutils — делаем для них обёртки в build/bin.
fsize() { echo $(($(wc -c < "$1"))); }
JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}
each() {                    # each ФУНКЦИЯ файлы... — выполнить для каждого файла, до JOBS сразу; ошибка останавливает сборку
    local fn=$1 k=0 f p pids=""; shift
    for f in "$@"; do
        { "$fn" "$f" || { echo "ОШИБКА / ERROR: $f"; exit 1; }; } &
        pids="$pids $!"; k=$((k + 1))
        if [ $k -ge $JOBS ]; then for p in $pids; do wait $p || exit 1; done; pids=""; k=0; fi
    done
    for p in $pids; do wait $p || exit 1; done
}
mkdir -p build
wrap() {                    # wrap ИМЯ команда... — обёртка, если такой программы нет
    local n=$1; shift
    command -v $n >/dev/null && return 0
    mkdir -p build/bin; printf '#!/bin/sh\nexec %s "$@"\n' "$*" > build/bin/$n; chmod +x build/bin/$n
}
if [ "$(uname)" = Linux ]; then
    export PATH="$PWD/build/bin:$PATH"
    mkdir -p build/bin                       # stat -f%z и sed -i '' из macOS — на Linux по-своему
    printf '#!/bin/sh\ncase "$1" in -f%%z) shift;; -f) shift 2;; *) exec /usr/bin/stat "$@";; esac\nfor f; do echo $(($(wc -c < "$f"))); done\n' > build/bin/stat
    printf '#!/bin/sh\nif [ "$1" = -i ] && [ -z "$2" ]; then shift 2; exec /bin/sed -i "$@"; fi\nexec /bin/sed "$@"\n' > build/bin/sed
    chmod +x build/bin/stat build/bin/sed
    lg() { [ -f "$1" ] && echo "$1"; }        # новые gcc сами зовут мелочи из libgcc (__ctzdi2): берём только то, чего не хватило
    wrap_ld() { command -v $1 >/dev/null || { mkdir -p build/bin; printf '#!/bin/sh\nexec ld -m %s "$@" %s\n' "$2" "$3" > build/bin/$1; chmod +x build/bin/$1; }; }
    wrap i386-elf-gcc gcc -m32 -fno-pie -fcf-protection=none -fno-asynchronous-unwind-tables
    wrap_ld i386-elf-ld elf_i386 "$(lg "$(gcc -m32 -print-libgcc-file-name)")"
    wrap i386-elf-objcopy objcopy
    wrap i386-elf-nm nm
    wrap i386-elf-ar ar
    wrap_ld x86_64-elf-ld elf_x86_64 "$(lg "$(gcc -print-libgcc-file-name)")"
    wrap x86_64-elf-objcopy objcopy
    wrap x86_64-elf-nm nm
    wrap x86_64-elf-ar ar
fi
for t in nasm python3 openssl clang i386-elf-gcc i386-elf-ld x86_64-elf-ld; do
    command -v $t >/dev/null || { echo "Нет программы / missing tool: $t  (см. README)"; exit 1; }
done
python3 -c 'import PIL' 2>/dev/null || { echo "Нет Pillow / missing Pillow: python3 -m pip install pillow"; exit 1; }
