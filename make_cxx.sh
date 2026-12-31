#!/bin/bash
# ============================================================
#  make_cxx.sh — C++ и Rust для Runix (4.7).
#  Библиотека C++ — настоящая, LLVM libc++ 14 (../drivers-src/llvm14), поверх rlibc.
#    ./make_cxx.sh lib              собрать библиотеку (build/cxx/32, build/cxx/64)
#    ./make_cxx.sh ИМЯ файл.cpp...  собрать программу: build/ports/ИМЯ.bin и build/ports64/ИМЯ.bin
#    ./make_cxx.sh ИМЯ папка-с-Cargo.toml   то же для Rust (только 64 бита)
# ============================================================
set -e; set -o pipefail
cd "$(dirname "$0")"; L=../drivers-src/llvm14; O=build/cxx; J=3
RES=$(clang -print-resource-dir)/include
flags() {   # разрядность -> общие флаги
    local t="-target x86_64-unknown-none-elf -mcmodel=small"; [ $1 = 32 ] && t="-target i386-unknown-none-elf -march=i686 -mstackrealign"
    B="$t -D__ELF__=1 -fno-pic -fno-pie -fno-stack-protector -femulated-tls -ffunction-sections -fdata-sections -Wno-everything -D__runix__ -D_GNU_SOURCE -nostdinc"
    CINC="-isystem $O/cinc -isystem $O/cinc2 -isystem $RES"
    XX="-std=c++17 -fexceptions -frtti -nostdinc++ -isystem $O/include"
    LD=x86_64-elf-ld; AR=x86_64-elf-ar; OC=x86_64-elf-objcopy; LG=""; [ $1 = 32 ] && { LD=i386-elf-ld; AR=i386-elf-ar; OC=i386-elf-objcopy; LG=$(i386-elf-gcc -print-libgcc-file-name); } || true
}
lib() {
    [ -d $L/libcxx ] || { echo "Нет исходников LLVM в $L (libcxx, libcxxabi, libunwind 14.0.6)"; exit 1; }
    [ "$1" = more ] || rm -rf $O; mkdir -p $O/include; cp -R $L/libcxx/include/. $O/include/; cp $L/libcxxabi/include/*.h prog/cxx/__config_site $O/include/; cp prog/cxx/xlocale.h $O/include/__support/musl/xlocale.h
    python3 prog/cxx/wrap.py prog/cxx/c prog/libc/include $O/cinc $O/cinc2
    for b in ${ONLY:-32 64}; do
        flags $b; D=$O/$b; mkdir -p $D
        X="-std=c++20 -Os -fexceptions -frtti -nostdinc++ -isystem $O/include -I$L/libcxx/src -I$L/libcxxabi/include -I$L/libcxxabi/src -I$L/libunwind/include -D_LIBCPP_BUILDING_LIBRARY -D_LIBCXXABI_BUILDING_LIBRARY -DLIBCXX_BUILDING_LIBCXXABI -DNDEBUG"
        U="-Os -I$L/libunwind/include -I$L/libunwind/src -D_LIBUNWIND_IS_BAREMETAL -D_LIBUNWIND_HAS_NO_THREADS -DNDEBUG -funwind-tables"
        {
        for f in algorithm any atomic barrier bind charconv chrono condition_variable condition_variable_destructor exception format functional future hash ios ios.instantiations iostream locale memory mutex mutex_destructor new optional random random_shuffle regex shared_mutex stdexcept string strstream system_error thread typeinfo utility valarray variant vector ryu/d2fixed ryu/d2s ryu/f2s; do echo "clang++ $B $X $CINC -c $L/libcxx/src/$f.cpp -o $D/x_${f//\//_}.o"; done
        for f in abort_message cxa_aux_runtime cxa_default_handlers cxa_demangle cxa_exception cxa_exception_storage cxa_guard cxa_handlers cxa_personality cxa_thread_atexit cxa_vector cxa_virtual fallback_malloc private_typeinfo stdlib_exception stdlib_new_delete stdlib_stdexcept stdlib_typeinfo; do echo "clang++ $B $X $CINC -c $L/libcxxabi/src/$f.cpp -o $D/a_$f.o"; done
        echo "clang++ $B $U -std=c++17 -fno-exceptions -fno-rtti -nostdinc++ -isystem $O/include $CINC -c $L/libunwind/src/libunwind.cpp -o $D/u_main.o"
        for f in UnwindLevel1.c UnwindLevel1-gcc-ext.c UnwindRegistersRestore.S UnwindRegistersSave.S; do echo "clang $B $U $CINC -c $L/libunwind/src/$f -o $D/u_${f%.*}.o"; done
        for f in libc stdio math net thread proc; do echo "clang $B -ffreestanding -O2 -std=gnu99 -fno-builtin -funwind-tables -isystem $RES -Iprog/libc/include -c prog/libc/$f.c -o $D/c_$f.o"; done
        echo "clang $B -ffreestanding -O2 -std=gnu11 -fno-builtin -funwind-tables $CINC -Iprog/cxx -c prog/cxx/cxxrt.c -o $D/c_cxxrt.o"
        echo "nasm -f elf$b prog/cxx/crt$b.asm -o $D/crt.o"
        s=64; [ $b = 32 ] && s=; echo "nasm -f elf$b prog/libc/setjmp$s.asm -o $D/c_setjmp.o"
        } | while IFS= read -r c; do o=${c##* -o }; [ "$MORE" = 1 ] && [ -s "$o" ] || echo "$c"; done | tr '\n' '\0' | xargs -0 -P $J -n 1 sh -c 'sh -c "$0" || { echo "ОШИБКА: ${0##* -c }" >&2; exit 1; }'
        $AR rcs $D/libcxx.a $D/[xauc]_*.o; echo "    библиотека C++ ($b): $(($(stat -f%z $D/libcxx.a) / 1024)) КБ"
    done
}
link() {    # разрядность, имя, объектные файлы
    local b=$1 n=$2; shift 2; local P=build/ports64; [ $b = 32 ] && P=build/ports; mkdir -p $P
    $LD --gc-sections -u main --eh-frame-hdr -z max-page-size=16 -T prog/cxx/progcxx.ld -o $P/$n.elf $O/$b/crt.o "$@" --start-group $O/$b/libcxx.a $LG --end-group
    $OC -O binary $P/$n.elf $P/$n.bin; echo "    $n ($b): $(stat -f%z $P/$n.bin) байт"
}
[ "$1" = lib ] && { [ "$2" = more ] && MORE=1; lib $2; exit; }   # lib more — доделать только недостающее
[ -n "$2" ] || { sed -n 3,9p "$0"; exit 1; }
[ -f $O/64/libcxx.a ] || lib
n=$1; shift
if [ -f "$1/Cargo.toml" ]; then
    R=$PWD/../tools-rust; export RUSTUP_HOME=$R/rustup CARGO_HOME=$R/cargo; flags 64
    (cd "$1" && $R/cargo/bin/cargo build --release --target x86_64-unknown-none -q --target-dir "$OLDPWD/build/rust")
    a=$(ls build/rust/x86_64-unknown-none/release/*.a | grep "lib$n.a"); link 64 $n $a; exit
fi
for b in ${ONLY:-32 64}; do flags $b; objs="${EXTRA:+$O/$b/$EXTRA}"; for f in "$@"; do o=$O/$b/p_$n-$(basename "${f%.*}").o; clang++ $B $XX -O2 $CINC $CXXFLAGS -c "$f" -o $o; objs="$objs $o"; done; link $b $n $objs; done
