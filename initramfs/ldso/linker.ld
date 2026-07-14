/*
 * linker.ld — link script for ld.so (Solum OS dynamic linker).
 *
 * ld.so is linked as ET_EXEC at a FIXED high address (0x7FFFE0000000)
 * so it never overlaps with user programs (which tcc places at
 * 0x400000). This mirrors Linux 1.0's approach: the interpreter is
 * loaded at its own p_vaddr with MAP_FIXED, and the kernel does not
 * process any relocations for it — all internal references in ld.so
 * must be resolved at link time (which they are, since ld.so is a
 * fully static binary).
 *
 * The address 0x7FFFE0000000 must match INTERP_LOAD_BASE in the
 * kernel's include/kernel/fs/elfload.h.
 */

OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(_start)

SECTIONS
{
    . = 0x7FFFE0000000;

    .text : {
        *(.text .text.*)
    }

    . = ALIGN(0x1000);
    .rodata : {
        *(.rodata .rodata.*)
    }

    . = ALIGN(0x1000);
    .data : {
        *(.data .data.*)
    }

    .bss : {
        *(.bss .bss.*)
        *(COMMON)
    }

    /DISCARD/ : {
        *(.comment)
        *(.note .note.*)
        *(.eh_frame .eh_frame.*)
        *(.eh_frame_hdr)
    }
}
