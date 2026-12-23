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
sed -n 's/^#define ICON_CREDIT[12] "\(.*\)"/\1/p' icons.h > icon-credit.txt
if [ -s icon-credit.txt ]; then
    { echo "The icons in this version:"; cat icon-credit.txt; } |
        sed 's/$/\r/' > "$OUT/licenses/ICONS.TXT"
fi
zip -qr "$OUT.zip" "$OUT"
ls -l "$OUT.zip"
