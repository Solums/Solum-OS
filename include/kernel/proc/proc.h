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

#define MAX_TASKS        64
#define KERNEL_STACK_SIZE 65536   /* 64 KB per-task kernel stack */
#define USER_STACK_PAGES 16       /* 64 KB user stack */
#define USER_STACK_TOP   0x7FFFFFE00000ull  /* top of user stack VA */

/* Task states. */
typedef enum {
    TASK_UNUSED   = 0,
    TASK_RUNNABLE,
    TASK_RUNNING,
    TASK_BLOCKED,
    TASK_ZOMBIE,
} task_state_t;

/* Per-task file-descriptor table. fds[0]=stdin, [1]=stdout, [2]=stderr. */
#define TASK_MAX_FDS 16

/* Per-task file descriptor. Each task owns its own array; no global
 * fd table is used for user syscalls. */
struct task_fd {
    bool           used;
    struct vnode  *vnode;
    int            flags;
    uint64_t       offset;
};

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

    /* Current working directory (absolute path, NUL-terminated). */
    char           cwd[256];
} task_t;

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

#endif /* PROC_H */
