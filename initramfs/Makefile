# initramfs/Makefile — build all Solum OS user-space components.
#
# Multi-arch aware. The top-level Makefile passes ARCH, CC, LD, AS.
# Build artifacts go to build/$(ARCH)/ so multiple architectures can
# coexist without clobbering each other.
#
# Initramfs layout (see build_cpio_multi.py):
#   System/Tool/              — user programs (sh, ls, tcc, ...)
#   System/Library/           — runtime: ld.so, libc.so
#   System/Library/tcc/       — tcc build resources: lib/, include/
#
# The initramfs is copied to ../assets/initramfs for the ISO build.

ARCH ?= x86_64

PROG_DIR = programs
OUT_DIR  = build/$(ARCH)

CFLAGS = -static -ffreestanding -nostdlib -nostartfiles \
	 -fno-pic -no-pie -fno-stack-protector \
	 -O2 -Wall -I$(PROG_DIR)

PROGRAMS = sh ls cat echo clear touch pwd rm rmdir cp mv mkdir date uname ps \
	   kill sleep free env wc hostname whoami yes head soluminfo tree

PROG_BINS = $(addprefix $(OUT_DIR)/,$(PROGRAMS))
INITRAMFS_OUT = $(OUT_DIR)/initramfs

A = @printf "\033[1;32m[Build]\033[0m initramfs/$@ ...\n";

.PHONY: all clean

all: $(INITRAMFS_OUT)

# Delegate to sub-Makefiles — they handle their own incremental logic.
# Pass ARCH/CC/LD/AS down so they pick the right toolchain.
userlib/libc.a userlib/libc.so userlib/libtcc1.a \
userlib/crt1.o userlib/crti.o userlib/crtn.o:
	@make --no-print-directory -C userlib ARCH=$(ARCH) CC=$(CC) LD=$(LD) AS=$(AS)

ldso/ld.so:
	@make --no-print-directory -C ldso ARCH=$(ARCH) CC=$(CC) LD=$(LD) AS=$(AS)

tinycc/tcc:
	@make --no-print-directory -C tinycc ARCH=$(ARCH) CC=$(CC) LD=$(LD) AS=$(AS)

# Copy tcc into the build directory so build_cpio_multi.py finds it.
# tcc builds on x86_64 and aarch64; on riscv64 it is skipped.
$(OUT_DIR)/tcc: tinycc/tcc
	@mkdir -p $(OUT_DIR)
	@cp tinycc/tcc $@

# Programs: static pattern rule for incremental builds.
$(PROG_BINS): $(OUT_DIR)/%: $(PROG_DIR)/%.c | userlib/libc.a
	@mkdir -p $(OUT_DIR)
	@printf "\033[1;32m[Build]\033[0m initramfs/$@ ...\n"
	@$(CC) $(CFLAGS) -o $@ $<

# tcc builds on x86_64 and aarch64; skip on riscv64.
ifeq ($(ARCH),x86_64)
TCC_DEP = $(OUT_DIR)/tcc
else ifeq ($(ARCH),aarch64)
TCC_DEP = $(OUT_DIR)/tcc
else
TCC_DEP =
endif

$(INITRAMFS_OUT): userlib/libc.a userlib/libc.so userlib/libtcc1.a \
	           userlib/crt1.o userlib/crti.o userlib/crtn.o \
	           ldso/ld.so $(TCC_DEP) $(PROG_BINS) \
	           hello.c build_cpio_multi.py
	$(A)cp hello.c $(OUT_DIR)/hello.c
	@python3 build_cpio_multi.py $(OUT_DIR) $(PROGRAMS) tcc \
	    userlib/libc.so userlib/libc.a userlib/libtcc1.a \
	    userlib/crt1.o userlib/crti.o userlib/crtn.o \
	    ldso/ld.so \
	    userlib/include hello.c > $(INITRAMFS_OUT)
	@cp $(INITRAMFS_OUT) ../assets/initramfs
	@printf "\033[1;32m[OK]\033[0m initramfs ($(ARCH)): %s bytes\n" "$$(stat -c%s $(INITRAMFS_OUT))"

clean:
	@printf "\033[1;32m[Clean]\033[0m initramfs ...\n"
	@rm -rf build initramfs ../assets/initramfs
	@make --no-print-directory -C userlib clean
	@make --no-print-directory -C ldso clean
	@make --no-print-directory -C tinycc clean
	@printf "\033[1;32m[OK]\033[0m initramfs cleaned\n"
