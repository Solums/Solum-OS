/* crt0.S — entry stub for ld.so.
 *
 * Saves the original RSP (pointing at argc) into a global for ld_main
 * to restore before jumping to the main program. Then calls ld_main.
 */

#if defined(__x86_64__)
    .text
    .intel_syntax noprefix
    .global _start
_start:
    mov     [rip + ld_initial_rsp], rsp
    mov     rdi, [rsp]
    lea     rsi, [rsp + 8]
    mov     rax, rdi
    shl     rax, 3
    lea     rdx, [rsi + 8 + rax]
    mov     rcx, rdx
1:
    cmp     qword ptr [rcx], 0
    je      2f
    add     rcx, 8
    jmp     1b
2:
    add     rcx, 8
    call    ld_main
    mov     rax, 3
    xor     rdi, rdi
    syscall
    hlt
    jmp     $

    .data
    .global ld_initial_rsp
ld_initial_rsp:
    .quad 0

#elif defined(__aarch64__)
    .text
    .global _start
_start:
    /* x0 = argc (from [sp]), save sp to ld_initial_rsp */
    mov     x9, sp
    adrp    x10, ld_initial_rsp
    str     x9, [x10, :lo12:ld_initial_rsp]
    ldr     x0, [sp]                /* argc */
    add     x1, sp, #8              /* argv */
    /* envp = argv + 8 + argc*8 */
    lsl     x2, x0, #3
    add     x2, x1, #8
    add     x2, x2, x2              /* x2 = argv + 8 + argc*8 ... wrong */
    /* recompute: envp = argv + 8 + argc*8 */
    add     x2, x1, #8
    add     x2, x2, x2, lsl #2      /* x2 += argc*8 ... no */
    /* simpler: envp = x1 + 8 + (x0 * 8) */
    add     x2, x1, #8
    madd    x2, x0, xzr, x2         /* x2 = x0*0 + x2 ... no */
    /* use: envp = argv + 8; envp += argc * 8 */
    add     x2, x1, #8              /* x2 = argv + 8 */
    lsl     x3, x0, #3              /* x3 = argc * 8 */
    add     x2, x2, x3              /* x2 = argv + 8 + argc*8 = envp */
    /* find envp end (NULL) → auxv in x3 */
    mov     x3, x2
1:
    ldr     x4, [x3]
    cbz     x4, 2f
    add     x3, x3, #8
    b       1b
2:
    add     x3, x3, #8              /* skip NULL, x3 = auxv */
    bl      ld_main
    mov     x0, #0
    mov     x8, #93                 /* exit */
    svc     #0
    b       .

    .data
    .global ld_initial_rsp
ld_initial_rsp:
    .quad 0

#elif defined(__riscv) && __riscv_xlen == 64
    .text
    .global _start
_start:
    /* a0 = argc (from [sp]), save sp to ld_initial_rsp */
    la      t0, ld_initial_rsp
    sd      sp, 0(t0)
    ld      a0, 0(sp)               /* argc */
    addi    a1, sp, 8               /* argv */
    /* envp = argv + 8 + argc*8 */
    slli    t1, a0, 3               /* t1 = argc * 8 */
    add     a2, a1, 8               /* a2 = argv + 8 */
    add     a2, a2, t1              /* a2 = argv + 8 + argc*8 = envp */
    /* find envp end (NULL) → auxv in a3 */
    mv      a3, a2
1:
    ld      t2, 0(a3)
    beqz    t2, 2f
    addi    a3, a3, 8
    j       1b
2:
    addi    a3, a3, 8               /* skip NULL, a3 = auxv */
    call    ld_main
    li      a0, 0
    li      a7, 93                  /* exit */
    ecall
    j       .

    .data
    .global ld_initial_rsp
ld_initial_rsp:
    .quad 0

#endif
