/* libc/setjmp.c — setjmp/longjmp for x86_64.
 *
 * The jmp_buf layout (8 uint64_t slots) stores:
 *   [0] = rbx, [1] = rbp, [2] = r12, [3] = r13,
 *   [4] = r14, [5] = r15, [6] = rsp, [7] = rip
 *
 * setjmp saves these 8 registers and returns 0.
 * longjmp restores them and returns `val` (or 1 if val==0). */

#include <setjmp.h>

int setjmp(jmp_buf env) {
    void *fp = env;
    __asm__ volatile (
        "mov %%rbx, 0(%0)\n"
        "mov %%rbp, 8(%0)\n"
        "mov %%r12, 16(%0)\n"
        "mov %%r13, 24(%0)\n"
        "mov %%r14, 32(%0)\n"
        "mov %%r15, 40(%0)\n"
        "lea 8(%%rsp), %%rax\n"   /* rsp after return (past return addr) */
        "mov %%rax, 48(%0)\n"
        "mov (%%rsp), %%rax\n"    /* return address */
        "mov %%rax, 56(%0)\n"
        : : "r"(fp) : "rax", "memory"
    );
    return 0;
}

void longjmp(jmp_buf env, int val) {
    if (val == 0) val = 1;
    void *fp = env;
    __asm__ volatile (
        "mov 0(%0), %%rbx\n"
        "mov 8(%0), %%rbp\n"
        "mov 16(%0), %%r12\n"
        "mov 24(%0), %%r13\n"
        "mov 32(%0), %%r14\n"
        "mov 40(%0), %%r15\n"
        "mov 48(%0), %%rsp\n"
        "mov 56(%0), %%rax\n"   /* restore rip into rax */
        "mov %1, %%rdx\n"       /* return value */
        "jmp *%%rax\n"
        : : "r"(fp), "r"((long)val) : "rax", "rdx", "memory"
    );
    for(;;);
}

int sigsetjmp(sigjmp_buf env, int savesigs) {
    (void)savesigs;
    return setjmp(env);
}

void siglongjmp(sigjmp_buf env, int val) {
    longjmp(env, val);
}
