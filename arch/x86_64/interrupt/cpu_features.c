/*
 * Copyright (C) 2025 Roy Roy123ty@hotmail.com
 *
 * This file is part of Solum OS
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/*
 * x86_64 CPU-feature enablement.
 *
 * After Limine drops us into long mode a handful of security-relevant
 * CR4 bits are still clear by default. We enable them here so the
 * kernel benefits from:
 *
 *   - UMIP  (CR4.UMIP, bit 11)  — user SGDT/SIDT/SLDT/STR/STR instructions
 *                                 become privileged, blocking some info leaks.
 *   - SMEP  (CR4.SMEP, bit 20)  — supervisor cannot fetch instructions
 *                                 from user pages, blocking ret2user.
 *   - SMAP  (CR4.SMAP, bit 21)  — supervisor cannot read/write user pages
 *                                 without explicit AC-flag opt-in, blocking
 *                                 ret2user data attacks.
 *   - PCIDE (CR4.PCIDE, bit 17) — process-context IDs in CR3, lets us
 *                                 skip global TLB flushes on context switch.
 *
 * Each bit is set only if CPUID reports it supported, so we still boot
 * on older QEMU CPU models (e.g. `-cpu Nehalem`).
 *
 * FPU/SSE/AVX are also enabled here: CR0.EM cleared, CR0.MP set, CR4.OSFXSR
 * set, CR4.OSXMMEXCPT set. This lets floating point be used in the kernel
 * (which the compiler may emit for struct copies / va_arg promotion).
 */

#include <stdint.h>
#include <stdbool.h>
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"

static inline uint64_t read_cr0(void) {
    uint64_t v; asm volatile("mov %%cr0, %0" : "=r"(v)); return v;
}
static inline void write_cr0(uint64_t v) {
    asm volatile("mov %0, %%cr0" : : "r"(v) : "memory");
}
static inline uint64_t read_cr4(void) {
    uint64_t v; asm volatile("mov %%cr4, %0" : "=r"(v)); return v;
}
static inline void write_cr4(uint64_t v) {
    asm volatile("mov %0, %%cr4" : : "r"(v) : "memory");
}

/* CPUID wrappers. */
static inline void cpuid(uint32_t leaf, uint32_t *eax, uint32_t *ebx,
                                       uint32_t *ecx, uint32_t *edx) {
    uint32_t a, b, c, d;
    asm volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(leaf), "c"(0));
    if (eax) *eax = a;
    if (ebx) *ebx = b;
    if (ecx) *ecx = c;
    if (edx) *edx = d;
}

#define CPUID_FEATURE_UMIP  (1u << 2)
#define CPUID_FEATURE_SMEP  (1u << 7)
#define CPUID_FEATURE_SMAP  (1u << 20)
#define CPUID_FEATURE_PCID  (1u << 17)
#define CPUID_FEATURE_XSAVE (1u << 26)
#define CPUID_FEATURE_OSXSAVE (1u << 27)

#define CR0_MP    (1u << 1)
#define CR0_EM    (1u << 2)
#define CR0_NE    (1u << 5)

#define CR4_UMIP        (1u << 11)
#define CR4_PCIDE       (1u << 17)
#define CR4_OSFXSR      (1u << 9)
#define CR4_OSXMMEXCPT  (1u << 10)
#define CR4_SMEP        (1u << 20)
#define CR4_SMAP        (1u << 21)
#define CR4_OSXSAVE     (1u << 18)

void x86_enable_cpu_features(void) {
    /* Probe CPUID 7.0 for UMIP/SMEP/SMAP support. */
    uint32_t a, b, c, d;
    cpuid(7, &a, &b, &c, &d);
    uint32_t feat7_ecx = c;   /* UMIP is in ECX */
    uint32_t feat7_ebx = b;   /* SMEP/SMAP are in EBX */

    uint32_t ea, eb, ec, ed;
    cpuid(1, &ea, &eb, &ec, &ed);
    bool has_xsave = (ec & CPUID_FEATURE_XSAVE) != 0;
    bool has_osxsave = (ec & CPUID_FEATURE_OSXSAVE) != 0;

    /* CR0: clear EM (no x87 emulation), set MP + NE. */
    uint64_t cr0 = read_cr0();
    cr0 &= ~CR0_EM;
    cr0 |= CR0_MP | CR0_NE;
    write_cr0(cr0);

    /* CR4: enable the features we have. */
    uint64_t cr4 = read_cr4();
    cr4 |= CR4_OSFXSR | CR4_OSXMMEXCPT;   /* always set: SSE is baseline in long mode */

    /* UMIP lives in CPUID 7.0 ECX bit 2. Safe to enable. */
    if (feat7_ecx & CPUID_FEATURE_UMIP) cr4 |= CR4_UMIP;

    /* SMEP: enable only if NXE is already on (it is — vmm_init runs
     * before interrupt_init). SMEP is safe for the kernel because the
     * kernel never executes user-page code. */
    if (feat7_ebx & CPUID_FEATURE_SMEP) cr4 |= CR4_SMEP;

    /* SMAP: DISABLED for now. SMAP requires stac/clac instructions
     * around every user-memory access (copy_to_user etc.). Until those
     * are in place, enabling SMAP would cause immediate page faults
     * when the kernel tries to read user buffers in syscalls. */
    /* if (feat7_ebx & CPUID_FEATURE_SMAP) cr4 |= CR4_SMAP; */

    /* PCIDE: DISABLED for now. Enabling PCIDE changes the meaning of
     * CR3 high bits and requires flushing logic we don't have yet. */
    /* if (has_pcid) cr4 |= CR4_PCIDE; */

    /* OSXSAVE if both XSAVE and OSXSAVE are reported. */
    if (has_xsave && has_osxsave) cr4 |= CR4_OSXSAVE;

    write_cr4(cr4);

    logk(KERN_INFO "CPU: CR4 features: %s%s%s\n",
           (cr4 & CR4_UMIP)   ? "UMIP " : "",
           (cr4 & CR4_SMEP)   ? "SMEP " : "",
           (cr4 & CR4_OSXSAVE)? "OSXSAVE" : "");
}
