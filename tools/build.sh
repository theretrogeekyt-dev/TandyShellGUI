#!/bin/sh
# Build build/DESK.EXE. Needs NASM, Python 3 and Open Watcom with WATCOM set to its folder.
set -e
cd "$(dirname "$0")/.."
: "${WATCOM:?Set WATCOM to the Open Watcom folder}"
PATH="$WATCOM/binl64:$PATH"
INCLUDE="$WATCOM/h"
export WATCOM PATH INCLUDE
mkdir -p build
ICONS=src/icons.txt
[ ! -f src/icons.local.txt ] || ICONS=src/icons.local.txt
python3 tools/icons.py $ICONS build/icons.h
nasm -f obj -o build/video.obj src/video.asm
# -0: 8086 instructions only, -ms: small model, -os: small code, -s: no stack checks
wcc -q -bt=dos -0 -ms -os -s -wx -we -i=build -fo=build/desk.obj src/desk.c
wlink option quiet,map=build/desk.map,stack=2048 system dos \
      name build/DESK.EXE file build/desk.obj,build/video.obj
ls -l build/DESK.EXE
