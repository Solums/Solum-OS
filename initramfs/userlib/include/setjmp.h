/* setjmp.h — non-local jumps */
#ifndef _SETJMP_H
#define _SETJMP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* x86_64 jmp_buf: saves rbx, rbp, r12, r13, r14, r15, rsp, rip.
 * 8 registers * 8 bytes = 64 bytes. */
typedef uint64_t jmp_buf[8];

int  setjmp(jmp_buf env) __attribute__((returns_twice));
void longjmp(jmp_buf env, int val) __attribute__((noreturn));

typedef uint64_t sigjmp_buf[8];
int  sigsetjmp(sigjmp_buf env, int savesigs) __attribute__((returns_twice));
void siglongjmp(sigjmp_buf env, int val) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif

#endif /* _SETJMP_H */
