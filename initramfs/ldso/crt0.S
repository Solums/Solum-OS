/* crt0.S — entry stub for ld.so.
 *
 * The kernel sets up the user stack as:
 *   [rsp]      argc
 *   [rsp+8]    argv[0..argc-1]
 *   ...        NULL
 *   ...        envp[0..]
 *   ...        NULL
 *   ...        auxv pairs
 *
 * We save the original RSP into a global (ld_initial_rsp) so that
 * ld_main can restore it just before jumping to the main program's
 * entry. Without this, the main program's _start would read [rsp]
 * and get a return address pushed by ld.so's call chain instead of
 * argc.
 *
 * We then call ld_main(argc, argv, envp, auxv):
 *   rdi = argc (read from [rsp])
 *   rsi = argv (rsp + 8)
 *   rdx = envp (skip argv + NULL)
 *   rcx = auxv (skip envp + NULL)
 */
    .text
    .intel_syntax noprefix
    .global _start
_start:
    /* Save the original RSP (pointing at argc) for later restoration. */
    mov     [rip + ld_initial_rsp], rsp

    mov     rdi, [rsp]            /* argc */
    lea     rsi, [rsp + 8]        /* argv */
    /* envp = argv + 8 + argc*8 (skip argv[], NULL) */
    mov     rax, rdi
    shl     rax, 3                /* argc * 8 */
    lea     rdx, [rsi + 8 + rax]  /* envp = argv + 8 + argc*8 */
    /* Find envp end (NULL terminator) → auxv */
    mov     rcx, rdx
.Lfind_env_end:
    cmp     qword ptr [rcx], 0
    je      .Lenv_end
    add     rcx, 8
    jmp     .Lfind_env_end
.Lenv_end:
    add     rcx, 8                /* skip the NULL, now auxv */
    call    ld_main
    /* ld_main should not return, but if it does, exit(0). */
    mov     rax, 3                /* SYS_EXIT */
    xor     rdi, rdi
    syscall
    hlt
    jmp     $

/* Global holding the original RSP at ld.so entry. ld_main reads this
 * before jumping to the main program. */
    .data
    .global ld_initial_rsp
ld_initial_rsp:
    .quad 0
