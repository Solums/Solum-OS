# Makefile for TinyCC on Solum OS.
#
# Builds tcc as a static executable for the target architecture.
# tcc supports x86_64 and aarch64 code generation in this port.
# On riscv64 it is skipped (not yet ported).

ARCH ?= x86_64
CC ?= x86_64-linux-gnu-gcc
LD ?= x86_64-linux-gnu-ld

LIBSOLUM = ../userlib
LIBDIR = $(LIBSOLUM)/build/$(ARCH)
INCDIR = -I. -I$(LIBSOLUM)/include -nostdinc

# Per-arch defines. The tcc binary runs ON the target arch and emits
# code FOR the same arch (native compiler).
ifeq ($(ARCH),x86_64)
TCC_TARGET = TCC_TARGET_X86_64
else ifeq ($(ARCH),aarch64)
TCC_TARGET = TCC_TARGET_ARM64
else
TCC_TARGET =
endif

CFLAGS = -static -ffreestanding -nostdlib -nostartfiles -fno-pic -no-pie \
         -fno-stack-protector -O2 -w \
         $(INCDIR) -DCONFIG_TCC_STATIC -DONE_SOURCE=1 -D$(TCC_TARGET) \
         -DPATHSEP='/' -D PATHSEP_STR=\"/\" \
         -DHAVE_VA_COPY=1

A = @printf "\033[1;32m[Build]\033[0m initramfs/tinycc/$@ ...\n";

# Only build if we have a target define (x86_64 or aarch64).
ifneq ($(TCC_TARGET),)
all: tcc
else
all:
	@printf "\033[1;33m[Skip]\033[0m tinycc not built (ARCH=$(ARCH) not supported)\n"
endif

# Depends on libc.a so userlib builds first.
tcc: tcc.c config.h tccrun_stub.c $(LIBDIR)/libc.a
	$(A)$(CC) $(CFLAGS) -c tcc.c -o tcc.o
	$(A)$(CC) $(CFLAGS) -c tccrun_stub.c -o tccrun_stub.o
	$(A)$(LD) -static -e _start -o tcc tcc.o tccrun_stub.o $(LIBDIR)/crt1.o $(LIBDIR)/libc.a
	@printf "\033[1;32m[OK]\033[0m initramfs/tinycc/tcc ($(ARCH)): %s bytes\n" "$$(stat -c%s tcc)"

clean:
	@printf "\033[1;32m[Clean]\033[0m initramfs/tinycc ...\n"
	@rm -f tcc tcc.o tccrun_stub.o
	@printf "\033[1;32m[OK]\033[0m initramfs/tinycc cleaned\n"

.PHONY: all clean
