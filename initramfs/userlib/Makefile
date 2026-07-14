# Makefile for libc — the Solum OS user-space C library.
#
# Builds:
#   libc.a      — static library (tcc -static links this)
#   libc.so     — shared library (placed in /System/Library)
#   libtcc1.a   — TCC runtime helper library
#   crt1.o      — C runtime startup (_start, from crt0.c)
#   crti.o      — C runtime init stub
#   crtn.o      — C runtime fini stub

CC = x86_64-linux-gnu-gcc
AR = x86_64-linux-gnu-ar

INCDIR = -Iinclude
CFLAGS_STATIC = -static -ffreestanding -nostdlib -nostartfiles -fno-pic -no-pie \
                -fno-stack-protector -O2 -w $(INCDIR)
CFLAGS_SHARED = -ffreestanding -nostdlib -nostartfiles -fPIC -fno-stack-protector \
                -O2 -w $(INCDIR)
CFLAGS_CRT = -ffreestanding -nostdlib -nostartfiles -fno-pic -no-pie \
             -fno-stack-protector -O2 -w $(INCDIR)

LIB_STATIC = libc.a
LIB_SHARED = libc.so
LIBTCC1 = libtcc1.a

# CRT objects
CRT_OBJS = crt1.o crti.o crtn.o

SRCS = libc/string.c libc/stdlib.c libc/stdio.c libc/unistd.c \
       libc/setjmp.c libc/time.c libc/math.c libc/fcntl.c \
       libc/mman.c libc/signal.c libc/dlfcn.c

OBJS_STATIC = $(SRCS:.c=.o)
OBJS_SHARED = $(SRCS:.c=.so.o)

# Colored output, paths relative to project root (initramfs/userlib/...).
A = @printf "\033[1;32m[Build]\033[0m initramfs/userlib/$@ ...\n";

all: $(LIB_STATIC) $(LIB_SHARED) $(LIBTCC1) $(CRT_OBJS)

# Static library
$(LIB_STATIC): $(OBJS_STATIC)
	$(A)$(AR) rcs $@ $^

# Shared library (position-independent code)
$(LIB_SHARED): $(OBJS_SHARED)
	$(A)$(CC) -shared -nostdlib -o $@ $^

# libtcc1.a — TCC runtime helpers
$(LIBTCC1): libtcc1.o
	$(A)$(AR) rcs $@ $^

libtcc1.o: libtcc1.c
	$(A)$(CC) $(CFLAGS_CRT) -c $< -o $@

# CRT objects
crt1.o: crt0.c
	$(A)$(CC) $(CFLAGS_CRT) -c $< -o $@

crti.o: crti.c
	$(A)$(CC) $(CFLAGS_CRT) -c $< -o $@

crtn.o: crtn.c
	$(A)$(CC) $(CFLAGS_CRT) -c $< -o $@

%.o: %.c
	$(A)$(CC) $(CFLAGS_STATIC) -c $< -o $@

%.so.o: %.c
	$(A)$(CC) $(CFLAGS_SHARED) -c $< -o $@

clean:
	@printf "\033[1;32m[Clean]\033[0m initramfs/userlib ...\n"
	@rm -f $(LIB_STATIC) $(LIB_SHARED) $(LIBTCC1) libtcc1.o \
	      $(CRT_OBJS) $(OBJS_STATIC) $(OBJS_SHARED)
	@printf "\033[1;32m[OK]\033[0m initramfs/userlib cleaned\n"

.PHONY: all clean
