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
 * Process scheduler — architecture-independent core.
 *
 * The scheduler is a simple round-robin with timer-driven preemption.
 * Tasks live in a static array (no dynamic allocation needed for the
 * PCB itself). A singly-linked run queue connects all RUNNABLE tasks.
 *
 * The idle task (PID 0) is a kernel thread that enables interrupts and
 * halts; the timer IRQ wakes it and calls schedule() to pick the next
 * task. If no other task is runnable, schedule() returns to the idle
 * task.
 *
 * Context-switch flow:
 *   1. Timer IRQ fires → ISR stub saves full trap frame → scheduler_tick()
 *   2. scheduler_tick() increments tick count, calls schedule()
 *   3. schedule() finds next RUNNABLE task, calls arch_context_switch()
 *   4. arch_context_switch saves callee-saved regs + RSP to prev,
 *      loads from next, returns into next's kernel context
 *   5. Eventually we switch back, the ISR stub's IRET restores user state
 */

#include <stdint.h>
#include "kernel/proc/proc.h"
#include "proc/proc_arch.h"
#include "kernel/mm/kmalloc.h"
#include "kernel/mm/pmm.h"
#include "kernel/mm/vmm.h"
#include "kernel/fs/vfs.h"
#include "kernel/fs/elfload.h"
#include "kernel/interrupt/interrupt.h"
#include "boot/li_req.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"
#include "libc/string.h"
#include "arch.h"

task_t *current_task = NULL;

static task_t task_table[MAX_TASKS];
static uint64_t next_pid = 1;
static uint64_t scheduler_ticks = 0;

/* Run queue: circular singly-linked list of RUNNABLE/RUNNING tasks. */
static task_t *run_queue_head = NULL;
static task_t *run_queue_tail = NULL;

/* -------- idle task -------- */

static void idle_task_main(void) {
    for (;;) {
        interrupt_enable();
        halt();
    }
}

/* -------- task table management -------- */

static task_t *task_slot_alloc(void) {
    for (int i = 0; i < MAX_TASKS; i++) {
        if (task_table[i].state == TASK_UNUSED) {
            memset(&task_table[i], 0, sizeof(task_t));
            task_table[i].pid = next_pid++;
            return &task_table[i];
        }
    }
    return NULL;
}

task_t *task_lookup(uint64_t pid) {
    for (int i = 0; i < MAX_TASKS; i++) {
        if (task_table[i].state != TASK_UNUSED && task_table[i].pid == pid) {
            return &task_table[i];
        }
    }
    return NULL;
}

/* -------- run queue -------- */

static void run_queue_push(task_t *t) {
    t->next = NULL;
    if (run_queue_tail) {
        run_queue_tail->next = t;
    } else {
        run_queue_head = t;
    }
    run_queue_tail = t;
}

static task_t *run_queue_pop(void) {
    task_t *t = run_queue_head;
    if (t) {
        run_queue_head = t->next;
        if (!run_queue_head) run_queue_tail = NULL;
        t->next = NULL;
    }
    return t;
}

/* -------- fd table -------- */

int task_alloc_fd(struct vnode *v, int flags, uint64_t offset) {
    if (!current_task) return -1;
    for (int i = 0; i < TASK_MAX_FDS; i++) {
        if (!current_task->fds[i].used) {
            current_task->fds[i].used = true;
            current_task->fds[i].vnode = v;
            current_task->fds[i].flags = flags;
            current_task->fds[i].offset = offset;
            return i;
        }
    }
    return -1;
}

void task_free_fd(int fd) {
    if (!current_task || fd < 0 || fd >= TASK_MAX_FDS) return;
    current_task->fds[fd].used = false;
    current_task->fds[fd].vnode = NULL;
}

/* -------- task creation -------- */

task_t *task_alloc(const char *name) {
    task_t *t = task_slot_alloc();
    if (!t) {
        printk("PROC: task table full\n");
        return NULL;
    }
    t->state = TASK_UNUSED;
    strncpy(t->name, name ? name : "?", sizeof(t->name) - 1);

    /* Allocate kernel stack. */
    t->kernel_stack = kmalloc(KERNEL_STACK_SIZE);
    if (!t->kernel_stack) {
        t->state = TASK_UNUSED;
        return NULL;
    }
    t->kernel_stack_top = (uint8_t *)t->kernel_stack + KERNEL_STACK_SIZE;
    t->kernel_rsp = (uint64_t)t->kernel_stack_top;

    /* Default user RFLAGS: interrupts enabled, reserved bit 1 set. */
    t->user_rflags = 0x202;

    return t;
}

/* Kernel thread entry trampoline. arch_context_switch "returns" into
 * this. The entry function pointer is stored in r12 (a callee-saved
 * register set up in the fake stack frame). We read it from r12 and
 * call it, then exit if it returns. */
static void kernel_thread_trampoline(void) {
    void (*entry_fn)(void);
    __asm__ volatile ("mov %%r12, %0" : "=r"(entry_fn));
    entry_fn();
    task_exit(0);
}

task_t *task_create_kernel(const char *name, void (*entry)(void), uint64_t arg) {
    task_t *t = task_alloc(name);
    if (!t) return NULL;

    /* Build a fake kernel stack frame so arch_context_switch "returns"
     * into kernel_thread_trampoline. We push:
     *   - callee-saved regs (rbp, rbx, r12-r15) = 0
     *   - return address = trampoline
     * But the trampoline takes arguments (entry, arg). We pass them via
     * rdi (entry) and rsi (arg). So we set up r12=entry, r13=arg, and
     * the trampoline reads them from there.
     *
     * Simpler: just push the trampoline address and set up a standard
     * call frame. The trampoline itself takes no args; we store entry
     * and arg in the task struct and the trampoline reads them.
     */
    /* Build the kernel stack frame so arch_context_switch "returns"
     * into kernel_thread_trampoline. arch_context_switch pops:
     *   r15, r14, r13, r12, rbx, rbp, then ret (return address).
     * So from RSP upward the layout must be: r15, r14, r13, r12, rbx,
     * rbp, ret_addr. We push in reverse order (ret_addr first, r15 last)
     * so r15 ends up at the lowest address (popped first). */
    uint64_t *sp = (uint64_t *)t->kernel_stack_top;
    *--sp = (uint64_t)kernel_thread_trampoline;  /* return address (highest, popped by ret) */
    *--sp = 0;                                   /* rbp */
    *--sp = 0;                                   /* rbx */
    *--sp = (uint64_t)entry;                     /* r12 = entry function (trampoline reads r12) */
    *--sp = 0;                                   /* r13 */
    *--sp = 0;                                   /* r14 */
    *--sp = 0;                                   /* r15 (lowest, popped first) */
    t->kernel_rsp = (uint64_t)sp;

    t->page_table_root = arch_read_page_table_root();  /* share kernel space */
    t->state = TASK_RUNNABLE;
    t->entered_user = false;

    /* Arch-specific setup (TSS, etc.). */
    if (!arch_task_setup(t)) {
        kfree(t->kernel_stack);
        t->state = TASK_UNUSED;
        return NULL;
    }

    run_queue_push(t);
    logk(KERN_INFO "PROC: created kernel task %s pid=%llu\n", t->name, t->pid);
    return t;
}

task_t *task_create_user(const char *name, const void *elf_image, size_t elf_size,
                         const char *const argv[]) {
    task_t *t = task_alloc(name);
    if (!t) return NULL;

    /* Create a fresh address space. */
    t->page_table_root = arch_task_clone_page_table();
    if (!t->page_table_root) {
        kfree(t->kernel_stack);
        t->state = TASK_UNUSED;
        return NULL;
    }

    /* Load the ELF binary into the user address space. */
    uint64_t entry_rip = elf_load(elf_image, elf_size, t->page_table_root);
    if (entry_rip == 0) {
        printk("PROC: ELF load failed for %s\n", name);
        kfree(t->kernel_stack);
        t->state = TASK_UNUSED;
        return NULL;
    }
    t->user_rip = entry_rip;

    /* Allocate user stack. */
    uint64_t stack_paddr = pmm_alloc_range(USER_STACK_PAGES);
    if (stack_paddr == PMM_INVALID_PAGE) {
        kfree(t->kernel_stack);
        t->state = TASK_UNUSED;
        return NULL;
    }
    uint64_t stack_vaddr = USER_STACK_TOP - USER_STACK_PAGES * PMM_PAGE_SIZE;
    if (!arch_task_map_user(t->page_table_root, stack_vaddr, stack_paddr,
                            USER_STACK_PAGES, VMM_MAP_READ | VMM_MAP_WRITE | VMM_MAP_USER)) {
        kfree(t->kernel_stack);
        t->state = TASK_UNUSED;
        return NULL;
    }
    /* Push argv onto the user stack. The kernel writes directly to the
     * user stack page via phys_to_virt. The layout at user_rsp is:
     *   [rsp]      = argc
     *   [rsp+8]    = argv[0]
     *   ...
     *   [rsp+8*argc+8] = NULL
     *   ... string data (pointed to by argv entries) ...
     */
    uint8_t *stack_base = (uint8_t *)phys_to_virt(stack_paddr);
    uint64_t stack_size = USER_STACK_PAGES * PMM_PAGE_SIZE;
    uint64_t stack_top = USER_STACK_TOP;
    uint64_t stack_bottom = stack_top - stack_size;

    /* Count argc. */
    int argc = 0;
    if (argv) {
        while (argv[argc]) argc++;
    }

    /* Write string data at top of stack, growing down. */
    uint64_t pos = stack_top;
    uint64_t argv_ptrs[32];
    for (int i = argc - 1; i >= 0; i--) {
        size_t slen = strlen(argv[i]) + 1;
        pos -= slen;
        memcpy((void *)(stack_base + (pos - stack_bottom)), argv[i], slen);
        argv_ptrs[i] = pos;
    }

    /* Align to 8 bytes. */
    pos &= ~7ull;

    /* Write: NULL terminator, argv[argc-1]..argv[0], argc. */
    pos -= 8;  /* NULL terminator */
    *(uint64_t *)(stack_base + (pos - stack_bottom)) = 0;
    for (int i = argc - 1; i >= 0; i--) {
        pos -= 8;
        *(uint64_t *)(stack_base + (pos - stack_bottom)) = argv_ptrs[i];
    }
    pos -= 8;  /* argc */
    *(uint64_t *)(stack_base + (pos - stack_bottom)) = (uint64_t)argc;

    t->user_rsp = pos;

    /* Set up kernel stack for arch_task_enter_user. The context switch
     * will "return" into arch_task_enter_user, which IRETs to user mode.
     *
     * arch_context_switch pops in this order: r15, r14, r13, r12, rbx,
     * rbp, then ret (pops return address). So the stack layout from
     * RSP upward must be: r15, r14, r13, r12, rbx, rbp, ret_addr.
     * We build it with *--sp (high addr → low addr), so push the
     * return address FIRST (it ends up at the highest address = last
     * popped by ret), then push regs in REVERSE pop order (r15 ends
     * up at the lowest address = first popped). */
    uint64_t *sp = (uint64_t *)t->kernel_stack_top;
    *--sp = (uint64_t)arch_task_enter_user;  /* return address (highest, popped by ret) */
    *--sp = 0;  /* rbp (popped by pop rbp) */
    *--sp = 0;  /* rbx (popped by pop rbx) */
    *--sp = 0;  /* r12 */
    *--sp = 0;  /* r13 */
    *--sp = 0;  /* r14 */
    *--sp = 0;  /* r15 (lowest, popped by pop r15) */
    t->kernel_rsp = (uint64_t)sp;

    /* Set up stdin/stdout/stderr.
     * For the init task (PID 1), open /System/Device/tty directly.
     * For child tasks, task_exec will inherit fds. */
    if (current_task == &task_table[0]) {
        /* Init task — open tty for stdin/stdout/stderr. */
        struct vnode *tty_v = vfs_resolve("/System/Device/tty");
        if (tty_v) {
            t->fds[0].used = true; t->fds[0].vnode = tty_v; t->fds[0].flags = O_RDONLY; t->fds[0].offset = 0;
            t->fds[1].used = true; t->fds[1].vnode = tty_v; t->fds[1].flags = O_WRONLY; t->fds[1].offset = 0;
            t->fds[2].used = true; t->fds[2].vnode = tty_v; t->fds[2].flags = O_WRONLY; t->fds[2].offset = 0;
        }
    }

    t->state = TASK_RUNNABLE;
    t->entered_user = false;
    strcpy(t->cwd, "/");

    if (!arch_task_setup(t)) {
        kfree(t->kernel_stack);
        t->state = TASK_UNUSED;
        return NULL;
    }

    run_queue_push(t);
    (void)argv;  /* TODO: push argv onto user stack */
    logk(KERN_INFO "PROC: created user task %s pid=%llu entry=%lX\n",
         t->name, t->pid, t->user_rip);
    return t;
}

/* -------- exit / yield / schedule -------- */

void task_exit(int status) {
    if (!current_task) {
        halt();
    }
    current_task->exit_status = status;
    current_task->state = TASK_ZOMBIE;
    logk(KERN_INFO "PROC: task %s pid=%llu exited with status %d\n",
         current_task->name, current_task->pid, status);

    /* Close all open fds (release vnodes). */
    for (int i = 0; i < TASK_MAX_FDS; i++) {
        if (current_task->fds[i].used && current_task->fds[i].vnode) {
            vfs_release(current_task->fds[i].vnode);
            current_task->fds[i].used = false;
            current_task->fds[i].vnode = NULL;
        }
    }

    /* If this task has a parent that is blocked waiting for it,
     * wake the parent up. */
    if (current_task->parent && current_task->parent->state == TASK_BLOCKED) {
        current_task->parent->state = TASK_RUNNABLE;
        run_queue_push(current_task->parent);
    }

    current_task->next = NULL;

    /* Try to switch to another task. */
    schedule();

    /* If schedule() returned, no other task to run — halt forever. */
    logk(KERN_INFO "PROC: no more tasks, halting\n");
    for (;;) {
        halt();
    }

    halt();
    __builtin_unreachable();
}

void task_yield(void) {
    if (!current_task) return;
    schedule();
}

void schedule(void) {
    if (!current_task) return;

    task_t *prev = current_task;

    /* If the current task is still running and is NOT the idle task,
     * put it back on the queue. */
    if (prev->pid != 0 && prev->state == TASK_RUNNING) {
        prev->state = TASK_RUNNABLE;
        run_queue_push(prev);
    }

    /* Find the next runnable task. */
    task_t *next = NULL;
    while (1) {
        next = run_queue_pop();
        if (!next) {
            /* No runnable task in the queue. If the current task is
             * still runnable (not blocked), keep running it. */
            if (prev->state == TASK_RUNNABLE || prev->state == TASK_RUNNING) {
                prev->state = TASK_RUNNING;
                return;
            }
            /* Current task is blocked or zombie — nothing to run.
             * Halt and wait for an interrupt to wake a task. */
            interrupt_enable();
            halt();
            interrupt_disable();
            /* After waking, retry scheduling. */
            continue;
        }
        if (next->state == TASK_RUNNABLE) break;
        /* Skip zombie/blocked tasks. */
    }

    if (next == prev) {
        prev->state = TASK_RUNNING;
        return;
    }

    next->state = TASK_RUNNING;
    current_task = next;

    /* Arch-specific context switch. */
    arch_context_switch(prev, next);
}

void scheduler_tick(void) {
    scheduler_ticks++;
    /* Preemptive scheduling from IRQ context is disabled until the
     * IRQ return path properly handles deferred context switches.
     * For now we run cooperatively — tasks yield explicitly via
     * SYS_YIELD, and the timer just keeps scheduler_ticks counting. */
}

/* -------- init -------- */

void proc_init(void) {
    memset(task_table, 0, sizeof(task_table));
    run_queue_head = run_queue_tail = NULL;

    /* Create the idle task (PID 0). */
    task_t *idle = &task_table[0];
    memset(idle, 0, sizeof(*idle));
    idle->pid = 0;
    idle->state = TASK_RUNNING;
    strcpy(idle->name, "idle");
    idle->kernel_stack = kmalloc(KERNEL_STACK_SIZE);
    idle->kernel_stack_top = (uint8_t *)idle->kernel_stack + KERNEL_STACK_SIZE;
    idle->kernel_rsp = (uint64_t)idle->kernel_stack_top;
    idle->page_table_root = arch_read_page_table_root();

    current_task = idle;
    strcpy(idle->cwd, "/");

    logk(KERN_INFO "PROC: scheduler initialised, idle task pid=0\n");
}

/* -------- init spawning -------- */

void proc_spawn_init(const void *initramfs, size_t size) {
    if (!initramfs || size == 0) {
        printk("PROC: no initramfs, skipping init\n");
        return;
    }

    /* Mount initramfs. */
    extern void initramfs_mount(const void *data, size_t size);
    initramfs_mount(initramfs, size);

    /* Look for /System/Tool/sh (the shell). */
    int fd = vfs_open("/System/Tool/sh", O_RDONLY, 0);
    if (fd < 0) {
        fd = vfs_open("/System/Tool/shell", O_RDONLY, 0);
    }
    if (fd < 0) {
        logk(KERN_ERR "PROC: no sh found in /System/Tool/\n");
        return;
    }

    /* Read the entire file into a kernel buffer. */
    static uint8_t elf_buf[65536];
    ssize_t n = vfs_read(fd, elf_buf, sizeof(elf_buf));
    vfs_close(fd);
    if (n <= 0) {
        printk("PROC: failed to read init binary\n");
        return;
    }

    /* Create PID 1. */
    const char *argv[] = { "shell", NULL };
    task_t *init = task_create_user("shell", elf_buf, (size_t)n, argv);
    if (!init) {
        printk("PROC: failed to create init task\n");
        return;
    }

    printk("PROC: spawned init (pid=%llu)\n", init->pid);
}

/* -------- task_exec: run an external program -------- */

int task_exec(const char *path, const char *const argv[]) {
    if (!path || !current_task) return -1;

    logk(KERN_DEBUG "EXEC: attempting '%s'\n", path);

    /* Open the ELF file. */
    int fd = vfs_open(path, O_RDONLY, 0);
    if (fd < 0) {
        logk(KERN_DEBUG "EXEC: '%s' not found (fd=%d)\n", path, fd);
        return -1;
    }

    /* Read into a static buffer (simplification: max 64K). */
    static uint8_t elf_buf[65536];
    vfs_lseek(fd, 0, SEEK_SET);
    ssize_t n = vfs_read(fd, elf_buf, sizeof(elf_buf));
    vfs_close(fd);
    if (n <= 0) {
        logk(KERN_DEBUG "EXEC: read failed (n=%d)\n", (int)n);
        return -1;
    }

    logk(KERN_DEBUG "EXEC: '%s' loaded %d bytes\n", path, (int)n);

    /* Create a new user task as a child of the current task. */
    task_t *child = task_create_user(path, elf_buf, (size_t)n, argv);
    if (!child) {
        logk(KERN_DEBUG "EXEC: task_create_user failed\n");
        return -1;
    }
    child->parent = current_task;

    /* Inherit stdin/stdout/stderr from parent. */
    for (int i = 0; i < 3; i++) {
        child->fds[i] = current_task->fds[i];
    }

    /* Inherit cwd. */
    strcpy(child->cwd, current_task->cwd);

    /* Block the current task until the child exits. */
    current_task->state = TASK_BLOCKED;

    /* Switch to the child. */
    schedule();

    /* When we get here, the child has exited and woke us up.
     * Find the child's exit status. */
    int status = child->exit_status;

    /* Reap the child task slot. */
    if (child->kernel_stack) {
        kfree(child->kernel_stack);
    }
    child->state = TASK_UNUSED;
    child->parent = NULL;

    return status;
}
