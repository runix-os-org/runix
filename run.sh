#!/bin/bash
# run.sh — запустить собранный Runix в QEMU / run the built floppy in QEMU
cd "$(dirname "$0")"
exec qemu-system-x86_64 -m 512 -fda runix32.img -boot a -nic user,model=pcnet "$@"
