# Makefile for ld.so — the Solum OS dynamic linker.
#
# ld.so is a STATIC freestanding binary linked at a fixed high address
# (0x7FFFE0000000) so it never overlaps with user programs at 0x400000.
# This mirrors Linux 1.0's approach: load_elf_interp() loads an ET_EXEC
# interpreter at its own p_vaddr with MAP_FIXED, and the kernel does
# NOT process any relocations for it.

CC = x86_64-linux-gnu-gcc

# Compile with -fPIC so the code uses RIP-relative addressing instead
# of 32-bit absolute addresses. This is required because ld.so lives
# at 0x7FFFE0000000, far above the 2 GiB window that -fno-pic can
# address. We link with -no-pie so the output is ET_EXEC (not ET_DYN),
# and the linker resolves all relocations at link time — no runtime
# relocation needed, which is correct for a dynamic linker that must
# bootstrap itself.
CFLAGS = -ffreestanding -nostdlib -nostartfiles -fPIC -no-pie \
         -fno-stack-protector -O2 -w -fno-asynchronous-unwind-tables \
         -fno-builtin -Wall

LDFLAGS = -static -nostdlib -nostartfiles -no-pie -fPIC \
          -Wl,-T,linker.ld -Wl,-z,noexecstack -Wl,-z,max-page-size=0x1000 \
          -Wl,--no-relax

OBJS = crt0.o ld.o

# Colored output, paths relative to project root (initramfs/ldso/...).
A = @printf "\033[1;32m[Build]\033[0m initramfs/ldso/$@ ...\n";

all: ld.so

crt0.o: crt0.S
	$(A)$(CC) $(CFLAGS) -c $< -o $@

ld.o: ld.c
	$(A)$(CC) $(CFLAGS) -c $< -o $@

ld.so: $(OBJS) linker.ld
	$(A)$(CC) $(LDFLAGS) -o $@ $(OBJS)
	@printf "\033[1;32m[OK]\033[0m initramfs/ldso/ld.so: %s bytes\n" "$$(stat -c%s ld.so)"

clean:
	@printf "\033[1;32m[Clean]\033[0m initramfs/ldso ...\n"
	@rm -f ld.so $(OBJS)
	@printf "\033[1;32m[OK]\033[0m initramfs/ldso cleaned\n"

.PHONY: all clean
