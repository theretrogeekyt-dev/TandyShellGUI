#!/bin/sh
# Download the DOS files that go on the hard drive image, with their source.
set -e
cd "$(dirname "$0")/.."
mkdir -p build/dl
cd build/dl
SF=https://sourceforge.net/projects

get() {     # name, sha256, address
    if [ ! -f "$1" ]; then
        curl -fsSL -o "$1.part" "$3"
        mv "$1.part" "$1"
    fi
    echo "$2  $1" | sha256sum -c -
}

get kernel.zip f3de14bc3f2b9fa7dc3f67a60036db570e90f32ccef851fb75105609a3e65a82 \
    "$SF/freedos/files/Kernel/2042/ke2042_86f16.zip/download"
get kernel-src.zip 3a547d710e9e4cba47506229bdd308a5d40d53826871c085b273d4d49ab65937 \
    "$SF/freedos/files/Kernel/2042/ke2042s.zip/download"
get freecom.zip 37f3c8275d91ed0ef428fad9bc5f7e182959b3d76d91c742f443c0d843a9898d \
    "$SF/freedos/files/FreeCOM/0.82/com082-bin.zip/download"
get freecom-src.zip 9f6c2034c19626faae77e0254fb0e88baa80106b51414a74fb19cbd53bf5f6da \
    "$SF/freedos/files/FreeCOM/0.82/com082.zip/download"
get ctmouse.zip 4867c162bafaf25d09322832a0e5e9c0e508812a3deaa969376a7e6628c94bd0 \
    "$SF/cutemouse/files/cutemouse%20-%20stable/1.9/ctm19bin.zip/download"
get ctmouse-src.zip e20a42c02fb1babb854f1478a99370ebdb5a753669a09516d6d34935b77ad8f0 \
    "$SF/cutemouse/files/cutemouse%20-%20stable/1.9/ctm19src.zip/download"

for z in kernel kernel-src freecom ctmouse; do
    unzip -qo "$z.zip" -d "$z"
done
