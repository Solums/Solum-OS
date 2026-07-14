# Makefile for libc — the Solum OS user-space C library.
#
# Multi-arch: build artifacts go to build/$(ARCH)/. Library names stay
# the same across all architectures (libc.a, libc.so, etc.).
#
# Builds:
#   libc.a      — static library (tcc -static links this)
#   libc.so     — shared library (placed in /System/Library)
#   libtcc1.a   — TCC runtime helper library
#   crt1.o      — C runtime startup (_start, from crt0.c)
#   crti.o      — C runtime init stub
#   crtn.o      — C runtime fini stub

ARCH ?= x86_64
CC ?= x86_64-linux-gnu-gcc
AR ?= $(patsubst %gcc,%ar,$(CC))

INCDIR = -Iinclude
CFLAGS_STATIC = -static -ffreestanding -nostdlib -nostartfiles -fno-pic -no-pie \
	        -fno-stack-protector -O2 -w $(INCDIR)
CFLAGS_SHARED = -ffreestanding -nostdlib -nostartfiles -fPIC -fno-stack-protector \
	        -O2 -w $(INCDIR)
CFLAGS_CRT = -ffreestanding -nostdlib -nostartfiles -fno-pic -no-pie \
	     -fno-stack-protector -O2 -w $(INCDIR)

BUILD_DIR = build/$(ARCH)

LIB_STATIC = $(BUILD_DIR)/libc.a
LIB_SHARED = $(BUILD_DIR)/libc.so
LIBTCC1 = $(BUILD_DIR)/libtcc1.a
CRT_OBJS = $(BUILD_DIR)/crt1.o $(BUILD_DIR)/crti.o $(BUILD_DIR)/crtn.o

SRCS = libc/string.c libc/stdlib.c libc/stdio.c libc/unistd.c \
       libc/setjmp.c libc/time.c libc/math.c libc/fcntl.c \
       libc/mman.c libc/signal.c libc/dlfcn.c

OBJS_STATIC = $(patsubst %.c,$(BUILD_DIR)/%.o,$(SRCS))
OBJS_SHARED = $(patsubst %.c,$(BUILD_DIR)/%.so.o,$(SRCS))

A = @printf "\033[1;32m[Build]\033[0m initramfs/userlib/$@ ...\n";

# all builds the real artifacts AND the root-level symlinks so the
# parent Makefile's dependency rules (userlib/libc.a etc.) resolve.
all: $(LIB_STATIC) $(LIB_SHARED) $(LIBTCC1) $(CRT_OBJS) \
     libc.a libc.so libtcc1.a crt1.o crti.o crtn.o

$(LIB_STATIC): $(OBJS_STATIC)
	$(A)$(AR) rcs $@ $^

$(LIB_SHARED): $(OBJS_SHARED)
	$(A)$(CC) -shared -nostdlib -o $@ $^

$(LIBTCC1): $(BUILD_DIR)/libtcc1.o
	$(A)$(AR) rcs $@ $^

$(BUILD_DIR)/libtcc1.o: libtcc1.c
	@mkdir -p $(dir $@)
	$(A)$(CC) $(CFLAGS_CRT) -c $< -o $@

# CRT objects
$(BUILD_DIR)/crt1.o: crt0.c
	@mkdir -p $(dir $@)
	$(A)$(CC) $(CFLAGS_CRT) -c $< -o $@

$(BUILD_DIR)/crti.o: crti.c
	@mkdir -p $(dir $@)
	$(A)$(CC) $(CFLAGS_CRT) -c $< -o $@

$(BUILD_DIR)/crtn.o: crtn.c
	@mkdir -p $(dir $@)
	$(A)$(CC) $(CFLAGS_CRT) -c $< -o $@

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(A)$(CC) $(CFLAGS_STATIC) -c $< -o $@

$(BUILD_DIR)/%.so.o: %.c
	@mkdir -p $(dir $@)
	$(A)$(CC) $(CFLAGS_SHARED) -c $< -o $@

# Convenience symlinks at the userlib/ root so the parent Makefile's
# dependency rules (userlib/libc.a etc.) still resolve. These point
# into build/$(ARCH)/.
libc.a: $(LIB_STATIC)
	@ln -sf $(LIB_STATIC) libc.a
libc.so: $(LIB_SHARED)
	@ln -sf $(LIB_SHARED) libc.so
libtcc1.a: $(LIBTCC1)
	@ln -sf $(LIBTCC1) libtcc1.a
crt1.o: $(BUILD_DIR)/crt1.o
	@ln -sf $(BUILD_DIR)/crt1.o crt1.o
crti.o: $(BUILD_DIR)/crti.o
	@ln -sf $(BUILD_DIR)/crti.o crti.o
crtn.o: $(BUILD_DIR)/crtn.o
	@ln -sf $(BUILD_DIR)/crtn.o crtn.o

clean:
	@printf "\033[1;32m[Clean]\033[0m initramfs/userlib ...\n"
	@rm -rf build libc.a libc.so libtcc1.a crt1.o crti.o crtn.o
	@printf "\033[1;32m[OK]\033[0m initramfs/userlib cleaned\n"

.PHONY: all clean
