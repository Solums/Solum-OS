/* crt0.c — C runtime startup code.
 *
 * The kernel sets up the user stack as:
 *   [rsp]    = argc (uint64_t)
 *   [rsp+8]  = argv[0] (pointer)
 *   ...
 *   [rsp+8*argc+8] = NULL
 *
 * This _start reads argc/argv, aligns RSP to 16 bytes, calls main(),
 * and passes the return value to exit().
 */
#include <stdlib.h>

__asm__(
    ".global _start\n"
    "_start:\n"
    "    movq (%rsp), %rdi        /* argc */\n"
    "    leaq 8(%rsp), %rsi       /* argv */\n"
    "    andq $-16, %rsp          /* align stack */\n"
    "    call main\n"
    "    movl %eax, %edi          /* exit code */\n"
    "    call exit\n"
    "    hlt\n"
);
