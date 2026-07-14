/*
 * ld.so — Solum OS dynamic linker / program interpreter.
 *
 * Design references:
 *   - linux-1.0/fs/binfmt_elf.c :: load_elf_interp()
 *   - The ELF64 ABI specification (TIS Committee, 1995)
 *
 * The kernel loads this image at INTERP_LOAD_BASE (defined in the
 * kernel's elfload.h) and starts it with the user stack set up as:
 *
 *   [rsp]      argc
 *   [rsp+8]    argv[0..argc-1]
 *   ...        NULL
 *   ...        envp[0..]
 *   ...        NULL
 *   ...        auxv pairs
 *   ...        AT_NULL, 0
 *
 * The auxv contains (set by the kernel):
 *   AT_PHDR   — vaddr of the main program's program-header table
 *   AT_PHENT  — sizeof(Elf64_Phdr)
 *   AT_PHNUM  — number of program headers
 *   AT_PAGESZ — page size (4096)
 *   AT_BASE   — our own load base (this interpreter's)
 *   AT_ENTRY  — the main program's entry point
 *
 * Our job:
 *   1. Read auxv to find AT_PHDR/AT_PHNUM/AT_ENTRY.
 *   2. Walk the main program's phdrs to find PT_DYNAMIC.
 *   3. From PT_DYNAMIC, read DT_STRTAB, DT_SYMTAB, DT_RELA, DT_RELASZ,
 *      DT_JMPREL, DT_PLTRELSZ, DT_PLTREL, DT_NEEDED, DT_INIT.
 *   4. For each DT_NEEDED, open the named .so from /System/Library/, read it
 *      into a heap buffer, "map" it (just memcpy the PT_LOAD segments
 *      into freshly-allocated heap memory — we don't have a real mmap
 *      that returns specific addresses yet), and process ITS dynamic
 *      segment recursively.
 *   5. Process all R_X86_64_RELATIVE, R_X86_64_GLOB_DAT,
 *      R_X86_64_JUMP_SLOT, R_X86_64_64 relocations in the main
 *      program and every loaded library.
 *   6. Call DT_INIT of every library and of the main program (if any).
 *   7. Jump to AT_ENTRY (the main program's entry point).
 *
 * This file is compiled as a STATIC freestanding binary (no libc) so
 * it can run before any library is available. It uses raw syscalls
 * for I/O and a tiny built-in allocator for heap. We can't use the
 * program's brk() because that belongs to the program; we use a
 * private static buffer + sbrk() extension.
 */

#include <stdint.h>
#include <stddef.h>

/* -------- Syscall numbers (must match kernel) -------- */
#define SYS_WRITE  1
#define SYS_READ   2
#define SYS_EXIT   3
#define SYS_OPEN   6
#define SYS_CLOSE  7
#define SYS_LSEEK  8
#define SYS_BRK   14
#define SYS_SBRK  46
#define SYS_MAP_AT 47

#define O_RDONLY 0
#define SEEK_SET 0
#define SEEK_END 2

/* -------- ELF constants (subset we need) -------- */
#define EI_MAG0  0
#define EI_MAG1  1
#define EI_MAG2  2
#define EI_MAG3  3
#define ELFMAG0  0x7F
#define ELFMAG1  'E'
#define ELFMAG2  'L'
#define ELFMAG3  'F'

#define EI_CLASS   4
#define EI_DATA    5
#define ELFCLASS64 2
#define ELFDATA2LSB 1

#define ET_EXEC 2
#define ET_DYN  3

#define PT_LOAD    1
#define PT_DYNAMIC 2
#define PT_INTERP  3
#define PT_PHDR    6

#define PF_R 4
#define PF_W 2
#define PF_X 1

/* d_tag values */
#define DT_NULL         0
#define DT_NEEDED       1
#define DT_PLTRELSZ     2
#define DT_PLTGOT       3
#define DT_HASH         4
#define DT_STRTAB       5
#define DT_SYMTAB       6
#define DT_RELA         7
#define DT_RELASZ       8
#define DT_RELAENT      9
#define DT_STRSZ        10
#define DT_SYMENT       11
#define DT_INIT         12
#define DT_FINI         13
#define DT_SONAME       14
#define DT_RPATH        15
#define DT_SYMBOLIC     16
#define DT_REL          17
#define DT_RELSZ        18
#define DT_RELENT       19
#define DT_PLTREL       20
#define DT_DEBUG        21
#define DT_TEXTREL      22
#define DT_JMPREL       23
#define DT_BIND_NOW     24

/* Relocation types (x86_64) */
#define R_X86_64_NONE     0
#define R_X86_64_64       1
#define R_X86_64_PC32     2
#define R_X86_64_GOT32    3
#define R_X86_64_PLT32    4
#define R_X86_64_COPY     5
#define R_X86_64_GLOB_DAT 6
#define R_X86_64_JUMP_SLOT 7
#define R_X86_64_RELATIVE 8
#define R_X86_64_GOTPCREL 9
#define R_X86_64_32       10
#define R_X86_64_32S      11

/* Symbol bindings */
#define STB_LOCAL  0
#define STB_GLOBAL 1
#define STB_WEAK   2

/* Symbol types */
#define STT_NOTYPE  0
#define STT_OBJECT  1
#define STT_FUNC    2
#define STT_SECTION 3
#define STT_FILE    4

/* Auxv types */
#define AT_NULL    0
#define AT_PHDR    3
#define AT_PHENT   4
#define AT_PHNUM   5
#define AT_PAGESZ  6
#define AT_BASE    7
#define AT_FLAGS   8
#define AT_ENTRY   9

/* -------- ELF64 on-disk structures -------- */
typedef uint16_t Elf64_Half;
typedef uint32_t Elf64_Word;
typedef int32_t  Elf64_Sword;
typedef uint64_t Elf64_Addr;
typedef uint64_t Elf64_Off;
typedef uint64_t Elf64_Xword;
typedef int64_t  Elf64_Sxword;

typedef struct {
    unsigned char e_ident[16];
    Elf64_Half    e_type;
    Elf64_Half    e_machine;
    Elf64_Word    e_version;
    Elf64_Addr    e_entry;
    Elf64_Off     e_phoff;
    Elf64_Off     e_shoff;
    Elf64_Word    e_flags;
    Elf64_Half    e_ehsize;
    Elf64_Half    e_phentsize;
    Elf64_Half    e_phnum;
    Elf64_Half    e_shentsize;
    Elf64_Half    e_shnum;
    Elf64_Half    e_shstrndx;
} Elf64_Ehdr;

typedef struct {
    Elf64_Word    p_type;
    Elf64_Word    p_flags;
    Elf64_Off     p_offset;
    Elf64_Addr    p_vaddr;
    Elf64_Addr    p_paddr;
    Elf64_Xword   p_filesz;
    Elf64_Xword   p_memsz;
    Elf64_Xword   p_align;
} Elf64_Phdr;

typedef struct {
    Elf64_Sxword  d_tag;
    union {
        Elf64_Xword d_val;
        Elf64_Addr  d_ptr;
    } d_un;
} Elf64_Dyn;

typedef struct {
    Elf64_Word    st_name;
    unsigned char st_info;
    unsigned char st_other;
    Elf64_Half    st_shndx;
    Elf64_Addr    st_value;
    Elf64_Xword   st_size;
} Elf64_Sym;

typedef struct {
    Elf64_Addr  r_offset;
    Elf64_Xword r_info;
    Elf64_Sxword r_addend;
} Elf64_Rela;

#define ELF64_R_SYM(i)  ((i) >> 32)
#define ELF64_R_TYPE(i) ((unsigned)((i) & 0xFFFFFFFFL))
#define ELF64_ST_BIND(i)  ((i) >> 4)
#define ELF64_ST_TYPE(i)  ((unsigned char)((i) & 0xF))

/* -------- Inline syscall wrappers (multi-arch) -------- */
#if defined(__x86_64__)
static inline long sc3(long n, long a1, long a2, long a3) {
    long ret;
    __asm__ volatile ("syscall" : "=a"(ret)
        : "a"(n), "D"(a1), "S"(a2), "d"(a3)
        : "rcx", "r11", "memory");
    return ret;
}
#elif defined(__aarch64__)
static inline long sc3(long n, long a1, long a2, long a3) {
    register long _n  __asm__("x8") = n;
    register long _a1 __asm__("x0") = a1;
    register long _a2 __asm__("x1") = a2;
    register long _a3 __asm__("x2") = a3;
    __asm__ volatile ("svc #0" : "+r"(_a1)
        : "r"(_n), "r"(_a2), "r"(_a3) : "memory");
    return _a1;
}
#elif defined(__riscv) && __riscv_xlen == 64
static inline long sc3(long n, long a1, long a2, long a3) {
    register long _a0 __asm__("a0") = a1;
    register long _a1 __asm__("a1") = a2;
    register long _a2 __asm__("a2") = a3;
    register long _a7 __asm__("a7") = n;
    __asm__ volatile ("ecall" : "+r"(_a0)
        : "r"(_a1), "r"(_a2), "r"(_a7) : "memory");
    return _a0;
}
#endif
static inline long sc1(long n, long a1) { return sc3(n, a1, 0, 0); }
static inline long sc2(long n, long a1, long a2) { return sc3(n, a1, a2, 0); }

static inline long sys_write(int fd, const void *buf, size_t n) {
    return sc3(SYS_WRITE, fd, (long)buf, n);
}
static inline long sys_read(int fd, void *buf, size_t n) {
    return sc3(SYS_READ, fd, (long)buf, n);
}
static inline void sys_exit(int code) { sc1(SYS_EXIT, code); for(;;); }
static inline int  sys_open(const char *p, int f, int m) { return (int)sc3(SYS_OPEN, (long)p, f, m); }
static inline int  sys_close(int fd) { return (int)sc1(SYS_CLOSE, fd); }
static inline long sys_lseek(int fd, long off, int w) { return sc3(SYS_LSEEK, fd, off, w); }
static inline long sys_sbrk(long inc) { return sc1(SYS_SBRK, inc); }

/* -------- Tiny libc replacements -------- */
static size_t ld_strlen(const char *s) {
    size_t n = 0; while (s[n]) n++; return n;
}
static int ld_strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
static int ld_strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && *a == *b) { a++; b++; n--; }
    if (!n) return 0;
    return (unsigned char)*a - (unsigned char)*b;
}
static void *ld_memcpy(void *d, const void *s, size_t n) {
    unsigned char *dp = d; const unsigned char *sp = s;
    while (n--) *dp++ = *sp++;
    return d;
}
static void *ld_memset(void *d, int c, size_t n) {
    unsigned char *dp = d;
    while (n--) *dp++ = (unsigned char)c;
    return d;
}

/* -------- Debug output (writes to stderr=fd 2) -------- */
static void ld_puts(const char *s) {
    sys_write(2, s, ld_strlen(s));
}
static void ld_putx(uint64_t v) {
    char buf[17];
    for (int i = 15; i >= 0; i--) {
        int d = (v >> (i * 4)) & 0xF;
        buf[15 - i] = d < 10 ? '0' + d : 'a' + d - 10;
    }
    buf[16] = 0;
    ld_puts(buf);
}

/* -------- Tiny heap --------
 * The dynamic linker can't use the program's brk (that belongs to
 * the program). We use a private static buffer for small allocs and
 * fall back to sbrk for larger ones (sbrk grows the program break,
 * which the program inherits from us when we hand off control). */
static uint8_t ld_heap[64 * 1024] __attribute__((aligned(16)));
static size_t  ld_heap_off = 0;

static void *ld_alloc(size_t n) {
    /* 16-byte align */
    n = (n + 15) & ~15ul;
    if (ld_heap_off + n > sizeof(ld_heap)) {
        /* Fall back to sbrk. */
        long addr = sys_sbrk((long)n);
        if (addr == 0 || addr == -1) return 0;
        return (void *)addr;
    }
    void *p = &ld_heap[ld_heap_off];
    ld_heap_off += n;
    return p;
}

/* -------- Loaded object record -------- */
#define MAX_OBJECTS  16  /* main program + 15 libs */

struct loaded_obj {
    int          used;
    const char  *name;        /* "(main)" or library basename */
    uint64_t     load_base;   /* vaddr where PT_LOAD segments start */
    Elf64_Ehdr  *eh;          /* points into image_buf */
    Elf64_Phdr  *phdr;
    Elf64_Dyn   *dynamic;     /* points to PT_DYNAMIC segment in memory */
    Elf64_Sym   *symtab;
    const char  *strtab;
    size_t       strsz;
    Elf64_Rela  *rela;
    size_t       relasz;
    Elf64_Rela  *jmprel;
    size_t       pltrelsz;
    Elf64_Rela  *rel;         /* DT_REL (we don't use it on x86_64) */
    size_t       relsz;
    void       (*init_fn)(void);
    /* For shared libs, we keep the full image in a heap buffer because
     * we don't have a true mmap-into-VAs syscall yet. The "load_base"
     * is the start of that buffer. */
    void        *image_buf;
    size_t       image_size;
};

static struct loaded_obj objects[MAX_OBJECTS];
static int n_objects = 0;

/* Find a free slot and return its index. */
static int obj_alloc_slot(void) {
    for (int i = 0; i < MAX_OBJECTS; i++) {
        if (!objects[i].used) return i;
    }
    return -1;
}

/* Convert a "vaddr as it appears in the ELF file" to "actual memory
 * address in our process" by adding the object's load_base. */
static inline void *obj_vaddr(struct loaded_obj *o, uint64_t vaddr) {
    return (void *)(o->load_base + vaddr);
}

/* -------- Parse the dynamic section of an object -------- */
static void parse_dynamic(struct loaded_obj *o) {
    if (!o->dynamic) return;
    Elf64_Dyn *d = o->dynamic;
    for (; d->d_tag != DT_NULL; d++) {
        switch (d->d_tag) {
        case DT_STRTAB:    o->strtab    = (const char *)obj_vaddr(o, d->d_un.d_ptr); break;
        case DT_SYMTAB:    o->symtab    = (Elf64_Sym *)obj_vaddr(o, d->d_un.d_ptr);  break;
        case DT_STRSZ:     o->strsz     = (size_t)d->d_un.d_val;                     break;
        case DT_RELA:      o->rela      = (Elf64_Rela *)obj_vaddr(o, d->d_un.d_ptr); break;
        case DT_RELASZ:    o->relasz    = (size_t)d->d_un.d_val;                     break;
        case DT_JMPREL:    o->jmprel    = (Elf64_Rela *)obj_vaddr(o, d->d_un.d_ptr); break;
        case DT_PLTRELSZ:  o->pltrelsz  = (size_t)d->d_un.d_val;                     break;
        case DT_REL:       o->rel       = (Elf64_Rela *)obj_vaddr(o, d->d_un.d_ptr); break;
        case DT_RELSZ:     o->relsz     = (size_t)d->d_un.d_val;                     break;
        case DT_INIT:      o->init_fn   = (void (*)(void))obj_vaddr(o, d->d_un.d_ptr); break;
        /* Others ignored for now. */
        default: break;
        }
    }
}

/* -------- Load a shared library from /System/Library/<name> -------- */
static int load_library(const char *name) {
    /* Check if already loaded (by name). */
    for (int i = 0; i < MAX_OBJECTS; i++) {
        if (objects[i].used && objects[i].name &&
            ld_strcmp(objects[i].name, name) == 0) {
            return i;
        }
    }

    /* Build "/System/Library/<name>" path. */
    char path[256];
    const char *prefix = "/System/Library/";
    size_t pl = ld_strlen(prefix);
    size_t nl = ld_strlen(name);
    if (pl + nl + 1 > sizeof(path)) return -1;
    ld_memcpy(path, prefix, pl);
    ld_memcpy(path + pl, name, nl + 1);

    int fd = sys_open(path, O_RDONLY, 0);
    if (fd < 0) {
        ld_puts("ld: cannot open ");
        ld_puts(path);
        ld_puts("\n");
        return -1;
    }
    long sz = sys_lseek(fd, 0, SEEK_END);
    sys_lseek(fd, 0, SEEK_SET);
    if (sz <= 0) { sys_close(fd); return -1; }

    /* Read the ELF image into a temporary heap buffer first. */
    void *file_buf = ld_alloc((size_t)sz);
    if (!file_buf) { sys_close(fd); return -1; }
    long n = sys_read(fd, file_buf, (size_t)sz);
    sys_close(fd);
    if (n != sz) return -1;

    /* Validate the ELF header. */
    Elf64_Ehdr *eh = (Elf64_Ehdr *)file_buf;
    if (eh->e_ident[EI_MAG0] != ELFMAG0 || eh->e_ident[EI_MAG1] != ELFMAG1 ||
        eh->e_ident[EI_MAG2] != ELFMAG2 || eh->e_ident[EI_MAG3] != ELFMAG3 ||
        eh->e_ident[EI_CLASS] != ELFCLASS64 ||
        eh->e_ident[EI_DATA] != ELFDATA2LSB ||
        (eh->e_type != ET_DYN && eh->e_type != ET_EXEC)) {
        ld_puts("ld: not a valid ELF shared library: ");
        ld_puts(path);
        ld_puts("\n");
        return -1;
    }

    /* Find the highest PT_LOAD end to know how many pages to map. */
    Elf64_Phdr *phdr = (Elf64_Phdr *)((uint8_t *)file_buf + eh->e_phoff);
    uint64_t highest = 0;
    for (int i = 0; i < eh->e_phnum; i++) {
        if (phdr[i].p_type == PT_LOAD) {
            uint64_t end = phdr[i].p_vaddr + phdr[i].p_memsz;
            if (end > highest) highest = end;
        }
    }
    uint64_t num_pages = (highest + 0xFFF) / 0x1000;
    if (num_pages == 0) { ld_puts("ld: no PT_LOAD segments\n"); return -1; }

    /* Choose a load base for this library. We use a simple incrementing
     * allocator starting at 0x700000000000 (well below ld.so's own
     * 0x7FFFE0000000 and well above the main program's 0x400000). */
    static uint64_t next_lib_base = 0x700000000000ULL;
    uint64_t lib_base = next_lib_base;
    next_lib_base += num_pages * 0x1000;
    /* Align to 4 KiB (already is). */
    next_lib_base = (next_lib_base + 0xFFF) & ~0xFFFULL;

    /* Map the pages at lib_base via SYS_MAP_AT. */
    long mapped = sc3(SYS_MAP_AT, (long)lib_base, (long)num_pages, 7 /* RWX */);
    if (mapped != (long)lib_base) {
        ld_puts("ld: sys_map_at failed for ");
        ld_puts(path);
        ld_puts("\n");
        return -1;
    }

    /* Copy PT_LOAD segments from file_buf into the mapped region. */
    for (int i = 0; i < eh->e_phnum; i++) {
        if (phdr[i].p_type != PT_LOAD) continue;
        uint8_t *dst = (uint8_t *)(lib_base + phdr[i].p_vaddr);
        uint8_t *src = (uint8_t *)file_buf + phdr[i].p_offset;
        ld_memcpy(dst, src, phdr[i].p_filesz);
        /* BSS (memsz - filesz) is already zeroed by sys_map_at. */
    }

    /* Allocate a slot. */
    int slot = obj_alloc_slot();
    if (slot < 0) return -1;
    struct loaded_obj *o = &objects[slot];
    ld_memset(o, 0, sizeof(*o));
    o->used = 1;
    o->name = name;
    o->image_buf  = (void *)lib_base;
    o->image_size = num_pages * 0x1000;
    o->eh    = eh;
    o->phdr  = phdr;
    o->load_base = lib_base;

    /* Walk the phdrs to find PT_DYNAMIC. */
    for (int i = 0; i < eh->e_phnum; i++) {
        if (phdr[i].p_type == PT_DYNAMIC) {
            o->dynamic = (Elf64_Dyn *)(lib_base + phdr[i].p_vaddr);
            break;
        }
    }

    parse_dynamic(o);

    /* Recursively load DT_NEEDED libraries. We do a second pass after
     * parse_dynamic so we know the strtab. */
    if (o->dynamic && o->strtab) {
        Elf64_Dyn *d = o->dynamic;
        for (; d->d_tag != DT_NULL; d++) {
            if (d->d_tag == DT_NEEDED) {
                const char *dep = o->strtab + d->d_un.d_val;
                load_library(dep);
            }
        }
    }

    n_objects++;
    return slot;
}

/* -------- Symbol resolution -------- */
/* Look up a symbol by name in a specific object. Returns the symbol's
 * vaddr (already adjusted by load_base) or 0 if not found. */
static uint64_t obj_lookup_local(struct loaded_obj *o, const char *name) {
    if (!o->symtab || !o->strtab) return 0;
    /* We don't have DT_SYMTAB size, so iterate until we hit something
     * that looks invalid. This is not ideal but works for tcc/gcc
     * output where the symtab is followed by other well-formed data.
     * A proper implementation would use DT_HASH or DT_GNU_HASH to
     * bound the search. We cap at 65536 entries to avoid runaway. */
    for (int i = 0; i < 65536; i++) {
        Elf64_Sym *s = &o->symtab[i];
        if (s->st_name == 0 && s->st_value == 0 && s->st_size == 0) {
            /* Likely past the end. Heuristic: stop on first all-zero
             * entry — but only if we've already seen real entries. */
            if (i > 0) break;
            continue;
        }
        if (s->st_name == 0) continue;
        const char *sym_name = o->strtab + s->st_name;
        if (ld_strcmp(sym_name, name) != 0) continue;
        /* Found. Must be a definition (st_value != 0 in a non-undef
         * shndx, OR a weak symbol we'll take as a last resort). */
        if (s->st_shndx == 0 /* SHN_UNDEF */) continue;
        if (s->st_value == 0) continue;
        return (uint64_t)obj_vaddr(o, s->st_value);
    }
    return 0;
}

/* Look up a symbol across all loaded objects (main program first,
 * then libraries in load order). Returns the vaddr or 0. */
static uint64_t lookup_global(const char *name) {
    for (int i = 0; i < MAX_OBJECTS; i++) {
        if (!objects[i].used) continue;
        uint64_t a = obj_lookup_local(&objects[i], name);
        if (a) return a;
    }
    return 0;
}

/* -------- Relocation processing -------- */
static int apply_rela(struct loaded_obj *o, Elf64_Rela *rela, size_t sz) {
    if (!rela || sz == 0) return 0;
    size_t n = sz / sizeof(Elf64_Rela);
    for (size_t i = 0; i < n; i++) {
        Elf64_Rela *r = &rela[i];
        unsigned type = ELF64_R_TYPE(r->r_info);
        unsigned sym  = ELF64_R_SYM(r->r_info);
        uint64_t *loc = (uint64_t *)obj_vaddr(o, r->r_offset);
        if (!loc) continue;

        switch (type) {
        case R_X86_64_NONE:
            break;
        case R_X86_64_RELATIVE:
            /* B + A */
            *loc = (uint64_t)obj_vaddr(o, 0) + (uint64_t)r->r_addend;
            /* Actually, RELATIVE means *loc = base + addend. The
             * "base" is load_base, "addend" is r_addend. obj_vaddr
             * computes load_base + vaddr, so we want load_base + addend. */
            *loc = o->load_base + (uint64_t)r->r_addend;
            break;
        case R_X86_64_64: {
            /* S + A */
            if (sym == 0) { *loc = (uint64_t)r->r_addend; break; }
            Elf64_Sym *s = &o->symtab[sym];
            const char *nm = o->strtab + s->st_name;
            uint64_t addr = lookup_global(nm);
            if (!addr) {
                /* Weak undefined → 0. */
                if (ELF64_ST_BIND(s->st_info) == STB_WEAK) {
                    *loc = 0;
                    break;
                }
                ld_puts("ld: unresolved R_X86_64_64: ");
                ld_puts(nm);
                ld_puts(" in ");
                ld_puts(o->name);
                ld_puts("\n");
                return -1;
            }
            *loc = addr + (uint64_t)r->r_addend;
            break;
        }
        case R_X86_64_GLOB_DAT: {
            /* S (set GOT entry to symbol value) */
            if (sym == 0) { *loc = 0; break; }
            Elf64_Sym *s = &o->symtab[sym];
            const char *nm = o->strtab + s->st_name;
            uint64_t addr = lookup_global(nm);
            if (!addr) {
                if (ELF64_ST_BIND(s->st_info) == STB_WEAK) {
                    *loc = 0;
                    break;
                }
                ld_puts("ld: unresolved GLOB_DAT: ");
                ld_puts(nm);
                ld_puts(" in ");
                ld_puts(o->name);
                ld_puts("\n");
                return -1;
            }
            *loc = addr;
            break;
        }
        case R_X86_64_JUMP_SLOT: {
            /* S (lazy-binding: we resolve eagerly for simplicity) */
            if (sym == 0) { *loc = 0; break; }
            Elf64_Sym *s = &o->symtab[sym];
            const char *nm = o->strtab + s->st_name;
            uint64_t addr = lookup_global(nm);
            if (!addr) {
                if (ELF64_ST_BIND(s->st_info) == STB_WEAK) {
                    *loc = 0;
                    break;
                }
                ld_puts("ld: unresolved JUMP_SLOT: ");
                ld_puts(nm);
                ld_puts(" in ");
                ld_puts(o->name);
                ld_puts("\n");
                return -1;
            }
            *loc = addr;
            break;
        }
        case R_X86_64_PC32: {
            /* S + A - P */
            if (sym == 0) {
                *(uint32_t *)loc = (uint32_t)((int64_t)r->r_addend -
                    (int64_t)(uint64_t)loc);
                break;
            }
            Elf64_Sym *s = &o->symtab[sym];
            const char *nm = o->strtab + s->st_name;
            uint64_t addr = lookup_global(nm);
            if (!addr) {
                if (ELF64_ST_BIND(s->st_info) == STB_WEAK) addr = 0;
                else {
                    ld_puts("ld: unresolved PC32: ");
                    ld_puts(nm);
                    ld_puts("\n");
                    return -1;
                }
            }
            *(uint32_t *)loc = (uint32_t)((int64_t)addr + (int64_t)r->r_addend -
                (int64_t)(uint64_t)loc);
            break;
        }
        case R_X86_64_32: {
            /* S + A (zero-extended) */
            if (sym == 0) { *(uint32_t *)loc = (uint32_t)r->r_addend; break; }
            Elf64_Sym *s = &o->symtab[sym];
            const char *nm = o->strtab + s->st_name;
            uint64_t addr = lookup_global(nm);
            if (!addr) {
                if (ELF64_ST_BIND(s->st_info) == STB_WEAK) addr = 0;
                else return -1;
            }
            *(uint32_t *)loc = (uint32_t)(addr + (uint64_t)r->r_addend);
            break;
        }
        case R_X86_64_32S: {
            /* S + A (sign-extended) */
            if (sym == 0) { *(int32_t *)loc = (int32_t)r->r_addend; break; }
            Elf64_Sym *s = &o->symtab[sym];
            const char *nm = o->strtab + s->st_name;
            uint64_t addr = lookup_global(nm);
            if (!addr) {
                if (ELF64_ST_BIND(s->st_info) == STB_WEAK) addr = 0;
                else return -1;
            }
            *(int32_t *)loc = (int32_t)(addr + (uint64_t)r->r_addend);
            break;
        }
        default:
            /* Unknown relocation type — log and skip. */
            break;
        }
    }
    return 0;
}

/* Process all relocations for an object. Returns 0 on success. */
static int relocate_object(struct loaded_obj *o) {
    /* DT_RELA (non-PLT) */
    if (apply_rela(o, o->rela, o->relasz) != 0) return -1;
    /* DT_JMPREL (PLT). DT_PLTREL tells whether it's DT_REL or DT_RELA;
     * on x86_64 it's always DT_RELA. */
    if (apply_rela(o, o->jmprel, o->pltrelsz) != 0) return -1;
    return 0;
}

/* -------- Entry point -------- */

/* ld_start is called from _start with argc/argv/envp/auxv already on
 * the stack. We parse the auxv to find the main program's phdrs and
 * entry point, then perform all dynamic linking, then jump to the
 * main program's entry. */
typedef void (*entry_fn_t)(void);

void ld_main(long argc, char **argv, char **envp, uint64_t *auxv) {
    (void)argc; (void)argv; (void)envp;

    /* Walk auxv. */
    uint64_t main_phdr    = 0;
    uint64_t main_phnum   = 0;
    uint64_t main_phent   = 0;
    uint64_t main_entry   = 0;
    uint64_t my_base      = 0;  /* AT_BASE: our own load base */
    for (uint64_t *a = auxv; a[0] != AT_NULL; a += 2) {
        switch (a[0]) {
        case AT_PHDR:   main_phdr  = a[1]; break;
        case AT_PHNUM:  main_phnum  = a[1]; break;
        case AT_PHENT:  main_phent  = a[1]; break;
        case AT_ENTRY:  main_entry  = a[1]; break;
        case AT_BASE:   my_base     = a[1]; break;
        default: break;
        }
    }

    if (!main_phdr || !main_entry) {
        ld_puts("ld: missing AT_PHDR/AT_ENTRY in auxv\n");
        sys_exit(127);
    }

    /* Build the "main program" object record. The kernel already
     * mapped it; we just walk its phdrs to find PT_DYNAMIC. */
    int main_slot = obj_alloc_slot();
    if (main_slot < 0) { ld_puts("ld: object table full\n"); sys_exit(127); }
    struct loaded_obj *main_obj = &objects[main_slot];
    ld_memset(main_obj, 0, sizeof(*main_obj));
    main_obj->used = 1;
    main_obj->name = "(main)";
    /* The main program's load_base is 0 for ET_EXEC, or the load_base
     * computed by the kernel for ET_DYN/PIE. We don't know which here,
     * but PT_PHDR's p_vaddr - p_offset gives us the base of segment 0.
     * For simplicity, set load_base so that (load_base + p_vaddr)
     * equals (the actual VA where the kernel mapped the segment).
     * Since AT_PHDR is the VA of the phdr table, and p_vaddr of the
     * PT_PHDR segment equals (e_phoff) in PIE, the load_base equals
     * AT_PHDR - phdr_offset_within_segment. We can compute it by
     * finding the PT_PHDR or PT_LOAD covering AT_PHDR. */
    main_obj->load_base = 0;  /* will be computed below */

    Elf64_Phdr *mph = (Elf64_Phdr *)main_phdr;
    /* Find a PT_LOAD segment whose (vaddr, vaddr+filesz) contains
     * the phdr table vaddr (= AT_PHDR adjusted). For ET_EXEC, the
     * p_vaddrs are absolute, so load_base = 0. For ET_DYN, p_vaddrs
     * start at 0 and the kernel applied a load_base; we need to
     * recover it. */
    for (uint64_t i = 0; i < main_phnum; i++) {
        if (mph[i].p_type == PT_PHDR) {
            /* PT_PHDR's p_vaddr is the link-time VA of the phdr table.
             * The runtime VA is `main_phdr`. So:
             *   load_base = main_phdr - mph[i].p_vaddr */
            main_obj->load_base = main_phdr - mph[i].p_vaddr;
            break;
        }
    }
    /* If no PT_PHDR (rare), assume ET_EXEC with load_base=0. */

    /* Find PT_DYNAMIC in the main program. */
    for (uint64_t i = 0; i < main_phnum; i++) {
        if (mph[i].p_type == PT_DYNAMIC) {
            main_obj->dynamic = (Elf64_Dyn *)(main_obj->load_base + mph[i].p_vaddr);
            break;
        }
    }

    /* We need a fake Ehdr pointer for obj_vaddr consistency, but we
     * don't actually use it for the main object. */
    main_obj->eh = NULL;
    main_obj->phdr = mph;

    parse_dynamic(main_obj);
    n_objects++;

    /* Recursively load DT_NEEDED libraries. */
    if (main_obj->dynamic && main_obj->strtab) {
        Elf64_Dyn *d = main_obj->dynamic;
        for (; d->d_tag != DT_NULL; d++) {
            if (d->d_tag == DT_NEEDED) {
                const char *dep = main_obj->strtab + d->d_un.d_val;
                load_library(dep);
            }
        }
    }

    /* Relocate every object. The main program first (so its symbols
     * are available to libraries via lookup_global), then libraries. */
    if (relocate_object(main_obj) != 0) {
        ld_puts("ld: failed to relocate main program\n");
        sys_exit(127);
    }
    for (int i = 0; i < MAX_OBJECTS; i++) {
        if (!objects[i].used) continue;
        if (i == main_slot) continue;
        if (relocate_object(&objects[i]) != 0) {
            ld_puts("ld: failed to relocate ");
            ld_puts(objects[i].name);
            ld_puts("\n");
            sys_exit(127);
        }
    }

    /* Call DT_INIT of every library (in load order), then DT_INIT of
     * the main program (last). */
    for (int i = 0; i < MAX_OBJECTS; i++) {
        if (!objects[i].used) continue;
        if (i == main_slot) continue;
        if (objects[i].init_fn) objects[i].init_fn();
    }
    if (main_obj->init_fn) main_obj->init_fn();

    /* Jump to the main program's entry point.
     *
     * CRITICAL: restore the original stack pointer (saved in
     * ld_initial_rsp by crt0.S) before jumping. The main program's
     * _start expects argc at [sp], but ld.so's call chain has pushed
     * return addresses since then. */
    {
        uint64_t target = main_entry;
        extern volatile uint64_t ld_initial_rsp;
        uint64_t saved_sp = ld_initial_rsp;
#if defined(__x86_64__)
        __asm__ volatile (
            "movq %0, %%rsp\n\t"
            "jmpq *%1\n\t"
            :
            : "r"(saved_sp), "r"(target)
            : "memory"
        );
#elif defined(__aarch64__)
        __asm__ volatile (
            "mov sp, %0\n\t"
            "br %1\n\t"
            :
            : "r"(saved_sp), "r"(target)
            : "memory"
        );
#elif defined(__riscv) && __riscv_xlen == 64
        __asm__ volatile (
            "mv sp, %0\n\t"
            "jr %1\n\t"
            :
            : "r"(saved_sp), "r"(target)
            : "memory"
        );
#endif
        __builtin_unreachable();
    }
}
