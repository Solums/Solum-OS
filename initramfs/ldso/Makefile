# Makefile for ld.so — the Solum OS dynamic linker.
#
# ld.so is a STATIC freestanding binary linked at a fixed high address
# (0x7FFFE0000000) so it never overlaps with user programs at 0x400000.
# This mirrors Linux 1.0: load_elf_interp() loads an ET_EXEC interpreter
# at its own p_vaddr with MAP_FIXED, no runtime relocations.
#
# Multi-arch: each architecture has its own linker script (linker-*.ld).
# Build artifacts go to build/$(ARCH)/.

ARCH ?= x86_64
CC ?= x86_64-linux-gnu-gcc

CFLAGS = -ffreestanding -nostdlib -nostartfiles -fPIC -no-pie \
	 -fno-stack-protector -O2 -w -fno-asynchronous-unwind-tables \
	 -fno-builtin -Wall

LDFLAGS = -static -nostdlib -nostartfiles -no-pie -fPIC \
	  -Wl,-T,linker-$(ARCH).ld -Wl,-z,noexecstack -Wl,-z,max-page-size=0x1000 \
	  -Wl,--no-relax

BUILD_DIR = build/$(ARCH)
OBJS = $(BUILD_DIR)/crt0.o $(BUILD_DIR)/ld.o
TARGET = $(BUILD_DIR)/ld.so

# Convenience symlink at ldso/ root so parent Makefile finds ldso/ld.so.
ROOT_LINK = ld.so

A = @printf "\033[1;32m[Build]\033[0m initramfs/ldso/$@ ...\n";

all: $(TARGET) $(ROOT_LINK)

$(BUILD_DIR)/crt0.o: crt0.S
	@mkdir -p $(dir $@)
	$(A)$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/ld.o: ld.c
	@mkdir -p $(dir $@)
	$(A)$(CC) $(CFLAGS) -c $< -o $@

$(TARGET): $(OBJS) linker-$(ARCH).ld
	$(A)$(CC) $(LDFLAGS) -o $@ $(OBJS)
	@printf "\033[1;32m[OK]\033[0m initramfs/ldso/ld.so ($(ARCH)): %s bytes\n" "$$(stat -c%s $(TARGET))"

$(ROOT_LINK): $(TARGET)
	@ln -sf $(TARGET) $(ROOT_LINK)

clean:
	@printf "\033[1;32m[Clean]\033[0m initramfs/ldso ...\n"
	@rm -rf build ld.so
	@printf "\033[1;32m[OK]\033[0m initramfs/ldso cleaned\n"

.PHONY: all clean
