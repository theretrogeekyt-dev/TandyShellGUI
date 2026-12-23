#!/bin/sh
# Make build/TandyShellGUI.zip, ready to run on Windows. Run image.sh first.
set -e
cd "$(dirname "$0")/../build"
OUT=TandyShellGUI
rm -rf "$OUT" "$OUT.zip"
mkdir -p "$OUT/licenses"
cp tandy.img ../dosbox/* "$OUT/"
cp dl/kernel/docs/copying "$OUT/licenses/COPYING.TXT"
cp dl/kernel-src.zip dl/freecom-src.zip dl/ctmouse-src.zip "$OUT/licenses/"
zip -qr "$OUT.zip" "$OUT"
ls -l "$OUT.zip"
