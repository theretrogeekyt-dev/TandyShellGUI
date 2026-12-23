#!/bin/sh
# Make build/tandy.img, a 10 MB hard drive image that starts the desktop.
# Needs NASM and mtools. Run fetch.sh and build.sh first.
set -e
cd "$(dirname "$0")/.."
DL=build/dl
IMG=build/tandy.img

# 20 cylinders, 16 heads, 63 sectors. The one partition starts at sector 63.
SECTORS=20160
START=63
SIZE=$((SECTORS - START))

nasm -f bin -o build/mbr.bin src/mbr.asm
nasm -f bin -DISFAT16 -o build/boot.bin "$DL/kernel-src/SOURCE/ke2042/boot/boot.asm"

rm -f "$IMG"
truncate -s $((SECTORS * 512)) "$IMG"
dd if=build/mbr.bin of="$IMG" conv=notrunc status=none
# Active, start 0/1/1, type 04 (FAT16 under 32 MB), end 19/15/63, start, size
python3 - "$IMG" $START $SIZE <<'PY'
import struct, sys
with open(sys.argv[1], "r+b") as f:
    f.seek(0x1BE)
    f.write(struct.pack("<8BII", 0x80, 1, 1, 0, 4, 15, 63, 19,
                        int(sys.argv[2]), int(sys.argv[3])))
PY

FS="$IMG@@$((START * 512))"
export MTOOLS_SKIP_CHECK=1
mformat -i "$FS" -T $SIZE -h 16 -s 63 -H $START -c 4 -m 0xF8 -v TANDYSHELL \
        -B build/boot.bin ::
# The boot sector reads its drive number from offset 24h.
printf '\200' | dd of="$IMG" bs=1 seek=$((START * 512 + 36)) conv=notrunc status=none

mcopy -i "$FS" "$DL/kernel/bin/KERNEL.SYS" ::KERNEL.SYS
mcopy -i "$FS" "$DL/freecom/command.com" ::COMMAND.COM
mcopy -i "$FS" image/CONFIG.SYS ::
mmd -i "$FS" ::DOS ::DESK
mcopy -i "$FS" "$DL/ctmouse/CTMOUSE.EXE" ::DOS/CTMOUSE.EXE
mcopy -i "$FS" build/DESK.EXE ::DESK/DESK.EXE
mdir -i "$FS" -/ ::
