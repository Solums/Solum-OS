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
 * Small asm helpers used by the x86_64 GDT/IDT setup. They are kept in
 * a separate translation unit because GAS and the C compiler disagree
 * on the syntax for lgdt/lidt/ltr.
 */

.intel_syntax noprefix
.text

/* void x86_load_gdt(uint64_t gdtr_ptr) */
.global x86_load_gdt
x86_load_gdt:
    lgdt [rdi]
    ret

/* void x86_load_idt(uint64_t idtr_ptr) */
.global x86_load_idt
x86_load_idt:
    lidt [rdi]
    ret

/* void x86_load_tr(uint16_t sel) */
.global x86_load_tr
x86_load_tr:
    ltr  di
    ret

/* void io_wait(void) */
.global io_wait
io_wait:
    out  0x80, al
    ret

/* void interrupt_enable(void) */
.global interrupt_enable
interrupt_enable:
    sti
    ret

/* void interrupt_disable(void) */
.global interrupt_disable
interrupt_disable:
    cli
    ret

/* bool interrupt_are_enabled(void) */
.global interrupt_are_enabled
interrupt_are_enabled:
    pushfq
    pop  rax
    and  rax, 0x200
    shr  rax, 9
    ret

/* uint64_t read_cr2(void) — page fault address */
.global read_cr2
read_cr2:
    mov  rax, cr2
    ret

/* uint64_t read_cr3(void) — current PML4 physical base */
.global read_cr3
read_cr3:
    mov  rax, cr3
    ret
