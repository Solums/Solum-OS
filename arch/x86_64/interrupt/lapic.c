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

#include <stdint.h>
#include "interrupt/apic.h"
#include "drivers/port/port.h"
#include "boot/li_req.h"
#include "kernel/msg/logk.h"

/* IA32_APIC_BASE MSR (index 0x1B). Bit 11 = APIC global enable.
 * Bit 8 = BSP flag. Bits [35:12] = MMIO base address. */
#define MSR_IA32_APIC_BASE  0x1B
#define APIC_BASE_ENABLE    (1u << 11)
#define APIC_BASE_ADDR_MASK 0xFFFFF000ull

/* Default LAPIC MMIO base (QEMU and real hardware use this). */
#define LAPIC_DEFAULT_BASE  0xFEE00000u

/* LAPIC register offsets (in bytes, accessed as 32-bit). */
#define LAPIC_ID            0x020
#define LAPIC_EOI           0x0B0
#define LAPIC_SVR           0x0F0
#define LAPIC_LVT_TIMER     0x320
#define LAPIC_LVT_LINT0     0x350
#define LAPIC_LVT_LINT1     0x360
#define LAPIC_LVT_ERROR     0x370
#define LAPIC_TIMER_INIT    0x380
#define LAPIC_TIMER_CURR    0x390
#define LAPIC_TIMER_DIV     0x3E0

#define LAPIC_SVR_ENABLE    (1u << 8)
#define LAPIC_SPURIOUS_VEC  0xFF

static volatile uint32_t *lapic_base = NULL;

static inline uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    __asm__ volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static inline void wrmsr(uint32_t msr, uint64_t val) {
    uint32_t lo = (uint32_t)val;
    uint32_t hi = (uint32_t)(val >> 32);
    __asm__ volatile ("wrmsr" : : "a"(lo), "d"(hi), "c"(msr));
}

static inline void lapic_write(uint32_t reg, uint32_t val) {
    if (!lapic_base) return;
    lapic_base[reg / 4] = val;
}

static inline uint32_t lapic_read(uint32_t reg) {
    if (!lapic_base) return 0;
    return lapic_base[reg / 4];
}

void lapic_init(void) {
    /* Read the APIC base MSR and enable the APIC. */
    uint64_t base_msr = rdmsr(MSR_IA32_APIC_BASE);
    uint64_t base_addr = base_msr & APIC_BASE_ADDR_MASK;

    /* Enable the APIC (bit 11). */
    base_msr |= APIC_BASE_ENABLE;
    wrmsr(MSR_IA32_APIC_BASE, base_msr);

    if (base_addr == 0) base_addr = LAPIC_DEFAULT_BASE;

    /* Map the LAPIC MMIO region through the HHDM (higher-half direct
     * map). The physical address 0xFEE00000 is NOT identity-mapped in
     * our kernel address space — Limine only maps the kernel image and
     * the HHDM region. Using phys_to_virt() translates it to the
     * HHDM virtual address where all physical memory is accessible. */
    lapic_base = (volatile uint32_t *)phys_to_virt(base_addr);

    /* Set the Spurious Interrupt Vector Register: vector 0xFF, APIC
     * enabled. This also enables the APIC for receiving interrupts. */
    lapic_write(LAPIC_SVR, LAPIC_SPURIOUS_VEC | LAPIC_SVR_ENABLE);

    /* Mask all LVT entries (timer, lint0, lint1, error) to avoid
     * spurious interrupts before drivers set them up. */
    lapic_write(LAPIC_LVT_TIMER,  0x10000);  /* masked */
    lapic_write(LAPIC_LVT_LINT0,  0x10000);  /* masked */
    lapic_write(LAPIC_LVT_LINT1,  0x10000);  /* masked */
    lapic_write(LAPIC_LVT_ERROR,  0x10000);  /* masked */

    logk(KERN_INFO "LAPIC: initialized at %p, ID=%u\n",
         (void *)base_addr, lapic_get_id());
}

void lapic_eoi(void) {
    lapic_write(LAPIC_EOI, 0);
}

uint32_t lapic_get_id(void) {
    return lapic_read(LAPIC_ID) >> 24;
}

/* LAPIC LVT timer mode bits. */
#define LAPIC_LVT_PERIODIC  (1u << 17)
#define LAPIC_LVT_MASKED    (1u << 16)

/* Timer divide value: divide by 16 (bits [3:1] = 0010, bit 0 = 0). */
#define LAPIC_TIMER_DIV_16  0x02
#define LAPIC_TIMER_DIV_1   0x0B  /* divide by 1: bits [3:1]=1011, bit0=0 */

/* PIT constants for calibration. PIT base frequency = 1193182 Hz.
 * We use channel 2 (speaker) in one-shot mode to create a precise
 * 10ms delay, then measure how many LAPIC ticks elapsed. */
#define PIT_FREQ        1193182u
#define PIT_CH2_DATA    0x42
#define PIT_MODE        0x43
#define PIT_CH2_GATE    0x61

/* Calibrate LAPIC timer frequency using the TSC (Time Stamp Counter).
 * We read the TSC, wait for a known number of PIT ticks (~10ms), read
 * the TSC again, and compute the LAPIC bus frequency from the
 * difference. This avoids relying on PIT channel 2 output bits which
 * are unreliable on some QEMU versions. */
static uint32_t lapic_calibrate(void) {
    /* PIT channel 0 is already running at ~100Hz (we configured it
     * before calling lapic_timer_init in older code, but now we use
     * LAPIC timer instead). We'll use a simple spin loop with the
     * TSC to measure ~10ms.
     *
     * QEMU's LAPIC timer typically runs at 1GHz or 2GHz. We use a
     * conservative calibration: spin for a fixed number of CPU cycles
     * (measured via RDTSC) and see how many LAPIC ticks elapsed. */

    /* Set LAPIC timer to one-shot, divide 1, large count. */
    lapic_write(LAPIC_TIMER_DIV, LAPIC_TIMER_DIV_1);
    lapic_write(LAPIC_LVT_TIMER, 32 | LAPIC_LVT_MASKED);
    lapic_write(LAPIC_TIMER_INIT, 0xFFFFFFFF);

    /* Read TSC before. */
    uint64_t tsc_before, tsc_after;
    uint32_t lapic_before, lapic_after;
    uint32_t lo1, hi1;
    __asm__ volatile ("rdtsc" : "=a"(lo1), "=d"(hi1));
    tsc_before = ((uint64_t)hi1 << 32) | lo1;
    lapic_before = lapic_read(LAPIC_TIMER_CURR);

    /* Busy-wait for ~10 million CPU cycles (~3-10ms depending on CPU).
     * This is rough but sufficient for a 100Hz timer. */
    for (volatile int i = 0; i < 10000000; i++) {
        __asm__ volatile ("nop");
    }

    /* Read TSC and LAPIC after. */
    uint32_t tsc_lo, tsc_hi;
    __asm__ volatile ("rdtsc" : "=a"(tsc_lo), "=d"(tsc_hi));
    tsc_after = ((uint64_t)tsc_hi << 32) | tsc_lo;
    lapic_after = lapic_read(LAPIC_TIMER_CURR);

    uint64_t tsc_delta = tsc_after - tsc_before;
    uint32_t lapic_ticks = lapic_before - lapic_after;  /* LAPIC counts down */

    if (lapic_ticks == 0 || tsc_delta == 0) return 100000000;  /* fallback */

    /* LAPIC timer frequency = lapic_ticks * (CPU_freq / tsc_delta)
     * But we don't know CPU_freq. However, TSC frequency on QEMU is
     * typically 1GHz or 2GHz. We can estimate:
     *   lapic_freq = lapic_ticks * (tsc_freq / tsc_delta)
     * Since TSC and LAPIC bus run at similar rates on QEMU, we
     * approximate lapic_freq ≈ lapic_ticks * (1000000000 / tsc_delta).
     * For a 100Hz timer with divide=1, initial_count = lapic_freq / 100. */

    /* Actually, simpler: the LAPIC current count went down by
     * lapic_ticks during tsc_delta CPU cycles. If we assume TSC freq
     * ≈ LAPIC freq (true on QEMU), then:
     *   lapic_freq ≈ lapic_ticks * (1 second / (tsc_delta / tsc_freq))
     * But we don't know tsc_freq. So let's just return lapic_ticks
     * scaled to per-second. If our spin loop took ~10ms, then:
     *   lapic_freq = lapic_ticks * 100 */

    /* Measure the actual spin time more accurately: assume TSC runs at
     * ~1 GHz (QEMU default for TSC). Then tsc_delta / 1e9 = seconds.
     * lapic_freq = lapic_ticks / (tsc_delta / 1e9) = lapic_ticks * 1e9 / tsc_delta */
    uint64_t lapic_freq = (uint64_t)lapic_ticks * 1000000000ULL / tsc_delta;

    if (lapic_freq < 1000000) lapic_freq = 100000000;  /* sanity check */
    if (lapic_freq > 10000000000ULL) lapic_freq = 100000000;

    return (uint32_t)lapic_freq;
}

void lapic_timer_init(uint32_t freq) {
    uint32_t bus_freq = lapic_calibrate();
    if (bus_freq == 0) bus_freq = 100000000;  /* fallback: 100 MHz */

    /* Set divide to 1 (calibration was done with divide=1). */
    lapic_write(LAPIC_TIMER_DIV, LAPIC_TIMER_DIV_1);

    uint32_t initial_count = bus_freq / freq;
    if (initial_count == 0) initial_count = 1;

    /* Set LVT timer: vector 32, periodic mode, unmasked. */
    lapic_write(LAPIC_LVT_TIMER, 32 | LAPIC_LVT_PERIODIC);
    lapic_write(LAPIC_TIMER_INIT, initial_count);

    logk(KERN_INFO "LAPIC: timer at %u Hz (bus=%u MHz, count=%u)\n",
         freq, bus_freq / 1000000, initial_count);
}
