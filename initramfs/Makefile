# initramfs/Makefile — build all Solum OS user-space components.
#
# The resulting initramfs layout (see build_cpio_multi.py):
#   System/Tool/              — user programs (sh, ls, tcc, ...)
#   System/Library/           — runtime: ld.so, libc.so
#   System/Library/tcc/       — tcc build resources: lib/ (crt, libc.a), include/

CC    = x86_64-linux-gnu-gcc
PROG_DIR = programs
OUT_DIR  = build

CFLAGS = -static -ffreestanding -nostdlib -nostartfiles \
	 -fno-pic -no-pie -fno-stack-protector \
	 -O2 -Wall -I$(PROG_DIR)

PROGRAMS = sh ls cat echo clear touch pwd rm rmdir cp mv mkdir date uname ps \
	   kill sleep free env wc hostname whoami yes head soluminfo tree

PROG_BINS = $(addprefix $(OUT_DIR)/,$(PROGRAMS))
INITRAMFS_OUT = initramfs

A = @printf "\033[1;32m[Build]\033[0m initramfs/$@ ...\n";

.PHONY: all clean

all: $(INITRAMFS_OUT)

# Delegate to sub-Makefiles — they handle their own incremental logic.
userlib/libc.a userlib/libc.so userlib/libtcc1.a \
userlib/crt1.o userlib/crti.o userlib/crtn.o:
	@make --no-print-directory -C userlib

ldso/ld.so:
	@make --no-print-directory -C ldso

tinycc/tcc:
	@make --no-print-directory -C tinycc

# Copy tcc into the build directory so build_cpio_multi.py finds it.
$(OUT_DIR)/tcc: tinycc/tcc
	@mkdir -p $(OUT_DIR)
	@cp tinycc/tcc $@

# Programs: static pattern rule for incremental builds.
$(PROG_BINS): $(OUT_DIR)/%: $(PROG_DIR)/%.c | userlib/libc.a
	@mkdir -p $(OUT_DIR)
	@printf "\033[1;32m[Build]\033[0m initramfs/$@ ...\n"
	@$(CC) $(CFLAGS) -o $@ $<

# Final cpio archive — only rebuilt if any dependency changed.
$(INITRAMFS_OUT): userlib/libc.a userlib/libc.so userlib/libtcc1.a \
	           userlib/crt1.o userlib/crti.o userlib/crtn.o \
	           ldso/ld.so $(OUT_DIR)/tcc $(PROG_BINS) \
	           hello.c build_cpio_multi.py
	$(A)cp hello.c $(OUT_DIR)/hello.c
	@python3 build_cpio_multi.py $(OUT_DIR) $(PROGRAMS) tcc \
	    userlib/libc.so userlib/libc.a userlib/libtcc1.a \
	    userlib/crt1.o userlib/crti.o userlib/crtn.o \
	    ldso/ld.so \
	    userlib/include hello.c > initramfs
	@cp initramfs ../assets/initramfs
	@printf "\033[1;32m[OK]\033[0m initramfs: %s bytes\n" "$$(stat -c%s initramfs)"

clean:
	@printf "\033[1;32m[Clean]\033[0m initramfs ...\n"
	@rm -rf $(OUT_DIR) initramfs
	@make --no-print-directory -C userlib clean
	@make --no-print-directory -C ldso clean
	@make --no-print-directory -C tinycc clean
	@printf "\033[1;32m[OK]\033[0m initramfs cleaned\n"
