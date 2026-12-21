#!/bin/sh
cd "$(dirname "$0")" && clang -DJS_HOST $EXTRA $OPT -g -fno-builtin -w -I.. -o jst main.c ../js.c ../jsparse.c ../jseval.c ../jslib.c ../jsre.c ../jsrun.c ../jsdom.c ../jswin.c ../jsgen.c ../jsta.c 2>&1 | grep -E "error|Undefined|_js|ld:" 
true
