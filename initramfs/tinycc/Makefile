# Makefile for TinyCC on Solum OS.
#
# Builds tcc as a static x86_64 ELF executable. The output is named
# "tcc" (the standard name expected by users). The binary is always
# x86_64 because:
#   - CC is x86_64-linux-gnu-gcc (cross-compiler targeting x86_64)
#   - -DTCC_TARGET_X86_64 makes tcc emit x86_64 code
#   - -no-pie -fno-pic produces a non-PIE ET_EXEC

CC = x86_64-linux-gnu-gcc
LD = x86_64-linux-gnu-ld

LIBSOLUM = ../userlib
INCDIR = -I. -I$(LIBSOLUM)/include -nostdinc
CFLAGS = -static -ffreestanding -nostdlib -nostartfiles -fno-pic -no-pie \
         -fno-stack-protector -O2 -w \
         $(INCDIR) -DCONFIG_TCC_STATIC -DONE_SOURCE=1 -DTCC_TARGET_X86_64 \
         -DPATHSEP='/' -D PATHSEP_STR=\"/\" \
         -DHAVE_VA_COPY=1

# Colored output, paths relative to project root (initramfs/tinycc/...).
A = @printf "\033[1;32m[Build]\033[0m initramfs/tinycc/$@ ...\n";

all: tcc

tcc: tcc.c config.h tccrun_stub.c
	$(A)$(CC) $(CFLAGS) -c tcc.c -o tcc.o
	$(A)$(CC) $(CFLAGS) -c tccrun_stub.c -o tccrun_stub.o
	$(A)$(LD) -static -e _start -o tcc tcc.o tccrun_stub.o $(LIBSOLUM)/crt1.o $(LIBSOLUM)/libc.a
	@printf "\033[1;32m[OK]\033[0m initramfs/tinycc/tcc (x86_64): %s bytes\n" "$$(stat -c%s tcc)"

clean:
	@printf "\033[1;32m[Clean]\033[0m initramfs/tinycc ...\n"
	@rm -f tcc tcc.o tccrun_stub.o
	@printf "\033[1;32m[OK]\033[0m initramfs/tinycc cleaned\n"

.PHONY: all clean
