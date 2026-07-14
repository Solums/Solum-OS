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
 * Process / task subsystem.
 *
 * Solum OS uses a simple round-robin scheduler with timer-driven
 * preemption. Each task has:
 *
 *   - A PID (1-indexed; PID 0 is the idle/kernel task).
 *   - A kernel stack used for syscalls and interrupt handling.
 *   - Its own address space (per-arch page-table root).
 *   - A per-task file-descriptor table (struct file * entries).
 *   - A saved kernel RSP for context switching.
 *
 * Task lifecycle:
 *
 *   task_alloc() -> [RUNNABLE] -> schedule() picks it -> [RUNNING]
 *     -> task_exit() -> [ZOMBIE] -> reaped by parent (or scavenged)
 *
 * The idle task (PID 0) is created at init time and never exits. It
 * runs with interrupts enabled and halts; the timer IRQ wakes it and
 * switches to the next runnable task.
 *
 * Context switch is per-arch: arch_context_switch(prev, next) saves
 * callee-saved registers to prev's kernel stack, updates prev->kernel_rsp,
 * loads next->kernel_rsp, and restores callee-saved registers.
 */

#ifndef PROC_H
#define PROC_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* Forward decl from VFS. */
struct file;

#define MAX_TASKS        256
#define KERNEL_STACK_SIZE 65536   /* 64 KB per-task kernel stack */
#define USER_STACK_PAGES 16       /* 64 KB user stack */
#define USER_STACK_TOP   0x7FFFFFE00000ull  /* top of user stack VA */

/* Heap (brk) region: starts right above the highest PT_LOAD segment.
 * The ELF loader records the brk base; brk() grows it upward. */
#define USER_HEAP_MAX    (256u * 1024u * 1024)   /* 256 MiB */   /* 16 MiB heap cap */

/* Task states. */
typedef enum {
    TASK_UNUSED   = 0,
    TASK_RUNNABLE,
    TASK_RUNNING,
    TASK_BLOCKED,
    TASK_ZOMBIE,
} task_state_t;

/* Per-task file-descriptor table. fds[0]=stdin, [1]=stdout, [2]=stderr. */
#define TASK_MAX_FDS 128

/* Per-task file descriptor. Each task owns its own array; no global
 * fd table is used for user syscalls. */
struct task_fd {
    bool           used;
    struct vnode  *vnode;
    int            flags;
    uint64_t       offset;
};

/* Signal numbers (POSIX subset). */
#define SIG_MIN     1
#define SIG_MAX     31
#define SIGHUP      1
#define SIGINT      2
#define SIGQUIT     3
#define SIGILL      4
#define SIGTRAP     5
#define SIGABRT     6
#define SIGFPE      8
#define SIGKILL     9
#define SIGUSR1     10
#define SIGSEGV     11
#define SIGUSR2     12
#define SIGPIPE     13
#define SIGALRM     14
#define SIGTERM     15
#define SIGCHLD     17
#define SIGSTOP     19
#define SIGCONT     18
#define SIGTSTP     20

/* Signal handler dispositions. */
#define SIG_DFL_   ((uint64_t)0)   /* default action */
#define SIG_IGN_   ((uint64_t)1)   /* ignore */

typedef struct task {
    uint64_t       pid;
    task_state_t   state;
    char           name[32];

    /* Context-switch state. */
    uint64_t       kernel_rsp;        /* saved RSP for arch_context_switch */
    void          *kernel_stack;      /* bottom of kernel stack (kmalloc'd) */
    void          *kernel_stack_top;  /* top, i.e. initial RSP */

    /* Address space. Per-arch page-table root (physical address). */
    uint64_t       page_table_root;

    /* User-mode entry frame. Used by arch_task_enter_user() on first run. */
    uint64_t       user_rip;
    uint64_t       user_rsp;
    uint64_t       user_rflags;

    /* Per-task fd table (owned, not pointers into a global table). */
    struct task_fd fds[TASK_MAX_FDS];

    /* Exit status (valid when state == TASK_ZOMBIE). */
    int            exit_status;

    /* Scheduler linked list (run queue). */
    struct task   *next;

    /* Whether this task has ever run in user mode. */
    bool           entered_user;

    /* Parent task (for exec/wait). When this task exits, the parent
     * (if blocked in task_exec_wait) is woken. */
    struct task   *parent;
    struct task   *child;             /* first child task */
    struct task   *next_sibling;      /* siblings of the same parent */

    /* Current working directory (absolute path, NUL-terminated). */
    char           cwd[256];

    /* --- New in 1.0-beta.1 --- */

    /* User heap (brk). brk_base is the first byte above the ELF;
     * brk_cur is the current program break (top of heap, exclusive).
     * brk_pages tracks how many pages are currently mapped so we
     * can grow on demand. */
    uint64_t       brk_base;
    uint64_t       brk_cur;
    uint64_t       brk_pages_mapped;

    /* Saved user-mode register snapshot for fork(). Only meaningful
     * between sys_fork() filling it in and the child's first run. */
    uint64_t       fork_saved_rax;
    uint64_t       fork_saved_rbx;
    uint64_t       fork_saved_rcx;   /* user RIP */
    uint64_t       fork_saved_rdx;
    uint64_t       fork_saved_rbp;
    uint64_t       fork_saved_rsi;
    uint64_t       fork_saved_rdi;
    uint64_t       fork_saved_r8;
    uint64_t       fork_saved_r9;
    uint64_t       fork_saved_r10;
    uint64_t       fork_saved_r11;   /* user RFLAGS */
    uint64_t       fork_saved_r12;
    uint64_t       fork_saved_r13;
    uint64_t       fork_saved_r14;
    uint64_t       fork_saved_r15;
    uint64_t       fork_saved_rsp;

    /* Signal handling. handlers[sig] is either SIG_DFL_, SIG_IGN_,
     * or a user function pointer. pending is a bitmask of signals
     * that have been raised but not yet delivered. */
    uint64_t       signal_handlers[SIG_MAX + 1];
    uint32_t       signal_pending;
    uint32_t       signal_mask;          /* 1 = blocked */

    /* Wait-queue link: when this task is blocked on a wait queue,
     * `wq_next` points to the next waiter in that queue (or NULL).
     * This avoids allocating memory in IRQ context. */
    struct task   *wq_next;

    /* FPU/SSE state buffer. 512 bytes is enough for FXSAVE (the
     * legacy 512-byte format). We use FXSAVE/FXRSTOR (not XSAVE)
     * for simplicity and broad CPU compatibility. The buffer must
     * be 16-byte aligned (FXSAVE requirement). */
    uint8_t        fpu_state[512] __attribute__((aligned(16)));
    bool           fpu_used;        /* has this task ever used FP? */
} task_t;

/* -------- Wait queues -------- *
 *
 * A wait queue is a singly-linked list of tasks blocked on the same
 * resource (e.g. tty input, pipe data). Multiple tasks can wait
 * simultaneously; wake_all wakes every waiter. This replaces the
 * fragile single-waiter pointer pattern.
 *
 * Usage:
 *   struct waitq wq = WAITQ_INIT;
 *   waitq_wait(&wq);          // block current task on wq
 *   waitq_wake_all(&wq);      // wake all tasks on wq
 */
struct waitq {
    struct task *head;
};
#define WAITQ_INIT ((struct waitq){ .head = NULL })

/* Block the current task on q. Sets state to BLOCKED, links the task
 * into the queue, and calls schedule(). When schedule() returns, the
 * task has been woken (or a spurious wake occurred). */
void waitq_wait(struct waitq *q);

/* Wake all tasks waiting on q: set each to RUNNABLE, push to the run
 * queue, and clear the queue. Safe to call from IRQ context. */
void waitq_wake_all(struct waitq *q);

/* Wake exactly one task (the head). Returns true if a task was woken. */
bool waitq_wake_one(struct waitq *q);

/* -------- Public API -------- */

/* Initialise the scheduler and create the idle task (PID 0). */
void proc_init(void);

/* Allocate a new task struct and PID. Returns NULL if the table is full. */
task_t *task_alloc(const char *name);

/* Create a kernel-thread task. entry() is called on first schedule. */
task_t *task_create_kernel(const char *name, void (*entry)(void), uint64_t arg);

/* Create a user-mode task from an ELF binary. The ELF image is loaded
 * into a fresh address space, a user stack is allocated, and the task
 * is marked RUNNABLE. Returns NULL on failure. */
task_t *task_create_user(const char *name, const void *elf_image, size_t elf_size,
                         const char *const argv[]);

/* Mark the current task as exited. The task becomes a ZOMBIE until
 * reaped. Does not return. */
void task_exit(int status) __attribute__((noreturn));

/* Yield the CPU to the next runnable task. */
void task_yield(void);

/* Wake a blocked task (set RUNNABLE + push to run queue). Called from
 * IRQ handlers to wake tasks blocked in read/wait. */
void task_wake(task_t *t);

/* The timer-tick hook called by the interrupt subsystem. May trigger
 * a context switch. */
void scheduler_tick(void);

/* The core scheduler: pick next runnable task and switch to it. */
void schedule(void);

/* Pointer to the currently-running task. NULL before proc_init(). */
extern task_t *current_task;

/* Find a task by PID. */
task_t *task_lookup(uint64_t pid);

/* Task table (for procfs iteration). */
extern task_t task_table[MAX_TASKS];

/* Allocate / free a file descriptor in the current task's fd table. */
int  task_alloc_fd(struct vnode *v, int flags, uint64_t offset);
void task_free_fd(int fd);

/* Bootstrap PID 1 from the initramfs. Called from kernel_main. */
void proc_spawn_init(const void *initramfs, size_t size);

/* Run a user program from `path` as a child of the current task.
 * `argv` is a NULL-terminated array of string pointers (may be NULL).
 * Blocks the current task until the child exits. Returns the child's
 * exit status, or -1 on error. */
int task_exec(const char *path, const char *const argv[]);

/* --- fork / wait --- */

/* Clone the current task: copy the user address space and fd table,
 * create a child task that resumes at the same user RIP with RAX=0.
 * The parent gets the child's PID. `regs` is the parent's saved
 * syscall register frame (arch-specific layout; on x86_64 it points
 * to a struct x86_syscall_regs as defined in kernel/syscall/syscall.h).
 * Returns the child PID to the parent, or -1 on failure. */
int64_t task_fork(void *regs);

/* Wait for any child to exit (or for `pid` specifically if > 0).
 * If `status_out` is non-NULL, the child's exit status is written
 * there. Returns the reaped child's PID, or -1 if there are no
 * children / the specific child does not exist. If WNOHANG (0x1)
 * is set in options and no child has exited, returns 0. */
#define WNOHANG 0x1
int64_t task_wait(int64_t pid, int *status_out, int options);

/* --- signals --- */

/* Deliver a signal to a task. If the task has a handler installed,
 * it will be invoked on return to user mode; otherwise the default
 * action is taken (terminate for SIGINT/SIGTERM/SIGKILL, ignore for
 * SIGCHLD). Returns 0 on success, -1 if pid or sig is invalid. */
int task_kill(uint64_t pid, int sig);

/* Install a signal handler for the current task. `sig` is 1..SIG_MAX.
 * `handler` is SIG_DFL_, SIG_IGN_, or a user function pointer.
 * Returns the previous handler value, or (uint64_t)-1 on error. */
uint64_t task_signal(int sig, uint64_t handler);

/* Check pending signals on the current task and, if any are unblocked,
 * arrange for them to be delivered before returning to user mode. */
void task_check_signals(void);

/* --- brk --- */

/* Set / query the program break. If `new_brk` is 0, returns the
 * current break. Otherwise attempts to grow/shrink the heap to
 * `new_brk`. Returns the new break on success (which may be the
 * old break if the request was invalid). */
uint64_t task_brk(uint64_t new_brk);

/* Set the initial brk base for the current task. Called by the ELF
 * loader after segments are mapped. */
void task_brk_init(uint64_t base);

/* --- per-task env vars (simple in-kernel store) --- */

#define ENV_MAX_VARS  32
#define ENV_NAME_MAX  32
#define ENV_VALUE_MAX 128

/* Get an env var by name. Returns 0 on success, -1 if not found. */
int task_env_get(const char *name, char *out, size_t outsz);

/* Set an env var (overwrites if present). Returns 0 / -1. */
int task_env_set(const char *name, const char *value);

/* Free the env table for a task. Called from task_exit. */
void task_env_free(task_t *t);

#endif /* PROC_H */
