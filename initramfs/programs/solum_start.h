/*
 * Solum OS user program startup code.
 *
 * The kernel sets up the user stack as:
 *   [rsp]    = argc (uint64_t)
 *   [rsp+8]  = argv[0] (pointer)
 *   [rsp+16] = argv[1] (pointer)
 *   ...
 *   [rsp+8+8*argc] = NULL
 *   [rsp+8+8*(argc+1)] = 0 (dummy return address)
 *
 * This _start reads argc and argv from the stack, aligns RSP to
 * 16 bytes (SysV ABI), and calls main(argc, argv).
 *
 * User programs define: int main(int argc, char **argv)
 */

#ifndef SOLUM_START_H
#define SOLUM_START_H

/* This is the actual entry point. It reads argc/argv from the stack
 * and calls main(). */
__asm__(
    ".global _start\n"
    "_start:\n"
    "    movq (%rsp), %rdi        /* argc */\n"
    "    leaq 8(%rsp), %rsi       /* argv */\n"
    "    andq $-16, %rsp          /* align stack */\n"
    "    call main\n"
    "    movq %rax, %rdi          /* exit code */\n"
    "    movq $3, %rax            /* SYS_EXIT */\n"
    "    syscall\n"
    "    hlt\n"
);

#endif /* SOLUM_START_H */
