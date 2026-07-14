#!/bin/bash
# Build all Solum OS user programs, userlib (static + shared), ld.so
# (dynamic linker), tinycc, and pack into the initramfs cpio archive.
set -e
cd "$(dirname "$0")"

CC=${CC:-x86_64-linux-gnu-gcc}
PROG_DIR="programs"
OUT_DIR="build"

mkdir -p "$OUT_DIR"

CFLAGS="-static -ffreestanding -nostdlib -nostartfiles \
        -fno-pic -no-pie -fno-stack-protector \
        -O2 -Wall -I$PROG_DIR"

PROGRAMS="sh ls cat echo clear touch pwd rm rmdir cp mv mkdir date uname ps kill sleep free env wc hostname whoami yes head soluminfo tree"

echo "=== Building userlib (static + shared) ==="
make -C userlib clean
make -C userlib

echo ""
echo "=== Building ld.so (dynamic linker) ==="
make -C ldso clean
make -C ldso

echo ""
echo "=== Building programs ==="
for prog in $PROGRAMS; do
    echo "[CC] $prog"
    $CC $CFLAGS -o "$OUT_DIR/$prog" "$PROG_DIR/$prog.c"
done

echo ""
echo "=== Building tinycc ==="
make -C tinycc clean
make -C tinycc
cp tinycc/tcc "$OUT_DIR/tcc"

echo ""
echo "=== Creating initramfs ==="
# The cpio archive layout (see build_cpio_multi.py):
#   System/Tool/         — user programs (sh, ls, tcc, ...)
#   System/Tool/tcc/     — tcc-private: libc.a, libtcc1.a, crt*.o, include/
#   System/Library/      — runtime: ld.so, libc.so (loaded by ld.so)
cp hello.c "$OUT_DIR/hello.c"
python3 build_cpio_multi.py "$OUT_DIR" $PROGRAMS tcc \
    userlib/libc.so userlib/libc.a userlib/libtcc1.a \
    userlib/crt1.o userlib/crti.o userlib/crtn.o \
    ldso/ld.so \
    userlib/include hello.c > initramfs

# Copy to assets for the ISO build
cp initramfs ../assets/initramfs

echo ""
ls -lh "$OUT_DIR"/*
echo ""
ls -lh initramfs
echo "Done."
