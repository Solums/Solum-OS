#ifndef _SYS_UCONTEXT_H
#define _SYS_UCONTEXT_H
typedef struct ucontext {
    unsigned long uc_flags;
    struct ucontext *uc_link;
    void *uc_stack;
    void *uc_mcontext;
} ucontext_t;
#endif
