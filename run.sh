#!/bin/bash
# run.sh — запустить в QEMU / run in QEMU:  ./run.sh   или / or   ./run.sh out/myos-64.iso
Q=${QEMU:-qemu-system-x86_64}
case "$1" in
    *.iso) I=$1; shift; exec "$Q" -m 512 -cdrom "$I" -boot d -vga std -nic user,model=pcnet "$@" ;;
    *.img) I=$1; shift; exec "$Q" -m 512 -drive file="$I",format=raw -vga std -nic user,model=pcnet "$@" ;;
esac
cd "$(dirname "$0")"
exec "$Q" -m 512 -fda runix32.img -boot a -nic user,model=pcnet "$@"
