/* config.h — Solum OS configuration for TinyCC.
 *
 * This file is included by tcc.h and defines the build-time options
 * for running TinyCC on Solum OS. */

#ifndef CONFIG_H
#define CONFIG_H

/* TinyCC version. */
#define TCC_VERSION "0.9.27-solum"

/* Target architecture: x86_64. */
#define TCC_TARGET_X86_64 1

/* Output format: ELF (not COFF, not PE). */
#define TCC_TARGET_ELF 1

/* Solum OS now supports both static and dynamic linking.
 *
 * Filesystem layout (Linux FHS-inspired):
 *
 *   /System/Tool/         — user programs (sh, ls, tcc, ...)
 *   /System/Tool/tcc/     — tcc-private build resources
 *     libc.a                 static C library (tcc -static)
 *     libtcc1.a              tcc runtime helpers
 *     crt1.o, crti.o, crtn.o C runtime startup objects
 *     include/               C standard headers
 *   /System/Library/      — RUNTIME files (loaded by ld.so at exec)
 *     ld.so                  dynamic linker (PT_INTERP target)
 *     libc.so                shared C library
 *
 * The tcc-private files live under /System/Tool/tcc/ because only tcc
 * uses them. This keeps /System/Library clean (only .so files that
 * ld.so actually loads at runtime) and colocates tcc's resources with
 * tcc itself.
 *
 * Default behaviour:
 *   - tcc hello.c -o hello
 *       Produces a dynamic executable with
 *       PT_INTERP="/System/Library/ld.so". The kernel loads ld.so,
 *       which processes DT_NEEDED (libc.so) and relocations, then
 *       jumps to the program's entry.
 *
 *   - tcc -static hello.c -o hello
 *       Produces a fully static ET_EXEC (no PT_INTERP, no PT_DYNAMIC).
 *       All relocations are resolved at link time by tcc itself. */
#define CONFIG_USE_STATIC 1

/* One-source build: tcc.c includes libtcc.c etc. via ONE_SOURCE. */
#define ONE_SOURCE 1

/* No assembly support for now (simplifies the port). */
/* #define CONFIG_TCC_ASM 1 */

/* No BOUNDS_CHECKING (not needed for a simple port). */
/* #define CONFIG_TCC_BCHECK 1 */

/* We have va_copy. */
#define HAVE_VA_COPY 1

/* We have memalign (via our malloc). */
#define HAVE_MEMALIGN 0

/* No long double support in our libc. */
#define CONFIG_TCC_LONGDOUBLE 0

/* Path separator. */
#define PATHSEP '/'
#define PATHSEP_STR "/"

/* Solum OS paths.
 *
 * {B} = CONFIG_TCCDIR, substituted in include/lib path macros.
 * tcc's build-time dependencies live under /System/Library/tcc/:
 *   /System/Library/tcc/lib/     — crt objects + static libs
 *   /System/Library/tcc/include/ — C headers
 *
 * (tcc's binary is /System/Tool/tcc; its resources are in
 *  /System/Library/tcc/ — like /usr/bin/tcc + /usr/lib/tcc/ on Linux.)
 */
#define CONFIG_SYSROOT ""

/* tcc's own directory: where it looks for headers (via {B}/include).
 * The crt objects and static libs are in {B}/lib (see CRTPREFIX/LIBPATHS). */
#define CONFIG_TCCDIR "/System/Library/tcc"

/* Path to find crt1.o, crti.o, crtn.o (C runtime startup objects). */
#define CONFIG_TCC_CRTPREFIX "/System/Library/tcc/lib"

/* System include paths: {B}/include = /System/Library/tcc/include */
#define CONFIG_TCC_SYSINCLUDEPATHS "{B}/include"

/* Library search paths: /System/Library/tcc/lib (where libc.a lives) */
#define CONFIG_TCC_LIBPATHS "/System/Library/tcc/lib"

/* Dynamic linker directory: ld.so lives in /System/Library. */
#define CONFIG_TCC_LDDIR "/System/Library"

/* The ELF interpreter (PT_INTERP) that tcc embeds in dynamic
 * executables. Must match what the kernel's elf_load_program() will
 * look up via vfs_open() at exec time. */
#define CONFIG_TCC_ELFINTERP "/System/Library/ld.so"

/* ELF object format. */
#define TCC_OBJECT_FORMAT_ELF 1

/* PIE is supported on Solum OS. tccelf.c uses `#ifdef CONFIG_TCC_PIE`
 * (not `#if`) to gate whether TCC_OUTPUT_EXE becomes TCC_OUTPUT_DYN.
 *
 * NOTE: When CONFIG_TCC_PIE is defined, tcc emits ET_DYN executables.
 * That works on Solum OS as long as the executable has a PT_INTERP —
 * the kernel's elf_load_program() handles ET_DYN by computing a
 * load_base (defaulting to 0x400000 for PIE).
 *
 * To stay conservative and match the existing static-binary tooling,
 * we leave CONFIG_TCC_PIE undefined so tcc emits ET_EXEC by default.
 * The kernel accepts both ET_EXEC and ET_DYN-with-PT_INTERP. */
#undef CONFIG_TCC_PIE

#endif /* CONFIG_H */
