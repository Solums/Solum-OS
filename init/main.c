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

/* -------- Timer IRQ handler for preemption -------- */
static int timer_irq_handler(void *ctx) {
    (void)ctx;
    scheduler_tick();
    return IRQ_HANDLED;
}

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

    printk("========================================\n");
    printk("   Solum OS " VER_FUL "\n");
    printk("========================================\n\n");

    /* Interrupt subsystem first so page faults are caught. */
    interrupt_init();

    /* Memory management. */
    pmm_init();
    vmm_init();
    kmalloc_init();

    /* VFS. */
    vfs_init();

#ifdef __x86_64__
    /* Timer — configured but IRQ masked for now. Preemptive scheduling
     * from IRQ context needs a deferred-switch mechanism. */
    interrupt_register(32, timer_irq_handler, NULL);
    pit_init(100);
    logk(KERN_INFO "TIMER: PIT initialised at 100 Hz (IRQ masked)\n");

    /* Keyboard — IRQ1 (vector 33). Unmasked so the shell can read input. */
    keyboard_init();
    /* Unmask IRQ1 on the PIC (bit 1 of port 0x21). */
    outb(0x21, inb(0x21) & ~0x02u);
#endif

    /* Process scheduler + syscall layer. */
    proc_init();
    arch_syscall_init();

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

    /* Idle loop. The first call to schedule() switches to PID 1
     * (shell). When shell yields or exits, schedule() returns here
     * if no other task is runnable. We just halt and wait. */
    schedule();
    for (;;) {
        halt();
    }
}
