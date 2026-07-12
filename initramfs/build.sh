#!/bin/bash
# Build all Solum OS user programs and pack into cpio initramfs.
set -e
cd "$(dirname "$0")"

CC=${CC:-x86_64-linux-gnu-gcc}
PROG_DIR="programs"
OUT_DIR="build"

mkdir -p "$OUT_DIR"

CFLAGS="-static -ffreestanding -nostdlib -nostartfiles \
        -fno-pic -no-pie -fno-stack-protector \
        -O2 -Wall -I$PROG_DIR"

PROGRAMS="sh ls cat echo clear touch"

echo "=== Building programs ==="
for prog in $PROGRAMS; do
    echo "[CC] $prog"
    $CC $CFLAGS -o "$OUT_DIR/$prog" "$PROG_DIR/$prog.c"
done

echo ""
echo "=== Creating cpio archive ==="
python3 build_cpio_multi.py "$OUT_DIR" $PROGRAMS > initramfs.cpio

echo ""
ls -lh "$OUT_DIR"/*
echo ""
ls -lh initramfs.cpio
echo "Done."
