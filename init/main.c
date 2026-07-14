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
#include <stddef.h>
#include <stdbool.h>

#include "boot/limine.h"
#include "solum.h"
#include "boot/li_req.h"
#include "libc/stdlib.h"
#include "libc/string.h"

#include "arch.h"
#include "drivers/tty.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"
#include "kernel/msg/panic.h"
#include "drivers/port/serial.h"
#ifdef __x86_64__
#include "drivers/port/port.h"
#include "interrupt/idt.h"
#include "drivers/input/keyboard.h"
#include "drivers/video/screen.h"
#endif
#if defined(__aarch64__) || (defined(__riscv) && __riscv_xlen == 64)
#include "interrupt/cache.h"
#endif

#include "kernel/devtree/fdt.h"
#include "kernel/devtree/platdev.h"
#include "kernel/interrupt/interrupt.h"
#include "kernel/mm/pmm.h"
#include "kernel/mm/vmm.h"
#include "kernel/mm/kmalloc.h"
#include "kernel/fs/vfs.h"
#include "kernel/proc/proc.h"
#include "kernel/syscall/syscall.h"
#include "proc/proc_arch.h"

/* -------- Timer IRQ handler for preemption + cursor blink -------- */
static int timer_irq_handler(void *ctx) {
    (void)ctx;
    scheduler_tick();
#ifdef __x86_64__
    /* Blink the cursor on the framebuffer. */
    screen_blink_tick();
#endif
    return IRQ_HANDLED;
}

#ifdef __x86_64__
/* -------- #NM handler (Device Not Available, vector 7) --------
 *
 * Fires when a task executes an FP/SSE instruction and CR0.TS is set.
 * With eager FPU save (fxsave/fxrstor on every context switch), TS is
 * always clear, so this handler should never fire. If it does, we
 * initialise the FPU for the current task and mark it as having used
 * FP, so future context switches will save/restore its state. */
static int nm_handler(void *ctx) {
    (void)ctx;
    /* Clear TS so FP instructions work. */
    __asm__ volatile ("clts");
    if (current_task && !current_task->fpu_used) {
        /* Initialise the FPU state to a clean slate. fninit zeroes
         * the x87 registers; ldmxcsr with a default MXCSR handles SSE. */
        __asm__ volatile ("fninit");
        static const uint8_t default_mxcsr[4] = {0x80, 0x1F, 0x00, 0x00}; /* 0x1F80 */
        __asm__ volatile ("ldmxcsr %0" : : "m"(default_mxcsr));
        current_task->fpu_used = true;
    }
    return IRQ_HANDLED;
}
#endif

#ifdef __x86_64__
/* -------- Serial input IRQ handler (COM1, IRQ4) -------- */
static int serial_irq_handler(void *ctx) {
    (void)ctx;
    /* Read all available bytes from the UART and push them into the
     * unified TTY input ring. The 8250 UART raises IRQ4 when the
     * data-available bit (LSR bit 0) is set. */
    for (int i = 0; i < 64; i++) {  /* bounded loop to prevent stall */
        uint8_t lsr = inb(SERIAL_COM1 + 5);
        if (!(lsr & 0x01)) break;  /* no data ready */
        char c = inb(SERIAL_COM1);
        tty_input_push(c);
    }
    return IRQ_HANDLED;
}

/* Enable received-data interrupts on COM1. */
static void serial_enable_rx_irq(void) {
    /* Read IER (Interrupt Enable Register) at offset 1.
     * DLAB must be 0 (it is, after serial_init sets LCR=0x03). */
    uint8_t ier = inb(SERIAL_COM1 + 1);
    /* Set bit 0 (Received Data Available Interrupt Enable). */
    ier |= 0x01;
    outb(SERIAL_COM1 + 1, ier);
}
#endif

#ifdef __x86_64__
static void pit_init(uint32_t freq) {
    uint32_t divisor = 1193182 / freq;
    if (divisor == 0) divisor = 1;
    outb(0x43, 0x36);
    outb(0x40, (uint8_t)(divisor & 0xFF));
    outb(0x40, (uint8_t)((divisor >> 8) & 0xFF));
}
#endif

void kernel_main(void) {
#if defined(__aarch64__) || (defined(__riscv) && __riscv_xlen == 64)
    fdt_init(get_dtb());
    plat_dev_init();
#  if defined(__riscv) && __riscv_xlen == 64
    cache_init();
#  endif
#endif

    tty_init();

    /* Interrupt subsystem first so page faults are caught. */
    interrupt_init();

    /* Memory management. */
    pmm_init();
    vmm_init();
    kmalloc_init();

    /* VFS. */
    vfs_init();

#ifdef __x86_64__
    /* Timer at 100 Hz, driving preemptive scheduling + cursor blink.
     * from IRQ context needs a deferred-switch mechanism. */
    interrupt_register(32, timer_irq_handler, NULL);

    /* #NM (Device Not Available, vector 7) — handles lazy FPU init. */
    interrupt_register(7, nm_handler, NULL);
    pit_init(100);
    logk(KERN_INFO "TIMER: PIT initialised at 100 Hz (preemptive)\n");

    /* Keyboard — IRQ1 (vector 33). */
    keyboard_init();

    /* Serial input — IRQ4 (vector 36). Enable RX interrupts on COM1
     * so keystrokes from the serial console (e.g. QEMU -serial stdio)
     * reach the unified TTY input ring. */
    interrupt_register(36, serial_irq_handler, NULL);
    serial_enable_rx_irq();

    /* Unmask IRQ0 (timer), IRQ1 (keyboard), and IRQ4 (serial) on the
     * master PIC. IRQ4 is bit 4 of the mask register. */
    outb(0x21, inb(0x21) & ~0x13u);  /* bits 0,1,4 = IRQ0,1,4 */
#endif

    /* Process scheduler + syscall layer. */
    proc_init();
    arch_syscall_init();

    /* Load initialization configuration. */

    /* Find the initramfs module and spawn PID 1. */
    {
        const void *initramfs_data = NULL;
        size_t initramfs_size = 0;
        if (module_request.response) {
            struct limine_module_response *mods = module_request.response;
            for (uint64_t i = 0; i < mods->module_count; i++) {
                struct limine_file *f = mods->modules[i];
                if (f->cmdline && strstr(f->cmdline, "initramfs")) {
                    initramfs_data = f->address;
                    initramfs_size = f->size;
                    break;
                }
            }
        }
        if (initramfs_data) {
            logk(KERN_INFO "INITRAMFS: found module (%u bytes)\n",
                 (unsigned)initramfs_size);
            proc_spawn_init(initramfs_data, initramfs_size);
        } else {
            logk(KERN_WARN "INITRAMFS: no initramfs module found\n");
        }
    }

    logk(KERN_INFO "KERNEL: enabling interrupts, entering idle loop\n");
    interrupt_enable();

    printk("\nWelcome to Solum OS "VER_USR"\n");

    /* Start recording kernel logs to /System/Log/kernel.log. From this
     * point on, all logk() messages (any level) are appended to the
     * log file; only level <= KERN_ERR still goes to the TTY. */
    logk_init();

    schedule();
    for (;;) {
        halt();
    }
}
