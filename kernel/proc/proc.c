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
 * Process scheduler -- architecture-independent core.
 *
 * The scheduler is a round-robin with timer-driven preemption.
 * Tasks live in a static array (no dynamic allocation needed for the
 * PCB itself). A singly-linked run queue connects all RUNNABLE tasks.
 *
 * The idle task (PID 0) is a kernel thread that enables interrupts and
 * halts; the timer IRQ wakes it and calls schedule() to pick the next
 * task. If no other task is runnable, schedule() returns to the idle
 * task.
 *
 * Context-switch flow:
 *   1. Timer IRQ fires -> ISR stub saves full trap frame -> scheduler_tick()
 *   2. scheduler_tick() increments tick count, may call schedule()
 *   3. schedule() finds next RUNNABLE task, calls arch_context_switch()
 *   4. arch_context_switch saves callee-saved regs + RSP to prev,
 *      loads from next, returns into next's kernel context
 *   5. Eventually we switch back, the ISR stub's IRET restores user state
 */

#include <stdint.h>
#include "kernel/proc/proc.h"
#include "kernel/syscall/syscall.h"
#include "proc/proc_arch.h"
#include "kernel/mm/kmalloc.h"
#include "kernel/mm/pmm.h"
#include "kernel/mm/vmm.h"
#include "kernel/fs/vfs.h"
#include "drivers/tty.h"
#include "kernel/fs/elfload.h"
#include "kernel/interrupt/interrupt.h"
#include "boot/li_req.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"
#include "libc/string.h"
#include "arch.h"

task_t *current_task = NULL;

task_t task_table[MAX_TASKS];
static uint64_t next_pid = 1;
uint64_t scheduler_ticks = 0;

/* Run queue: circular singly-linked list of RUNNABLE/RUNNING tasks. */
static task_t *run_queue_head = NULL;
static task_t *run_queue_tail = NULL;

/* Preemption: every TIME_SLICE_TICKS we force a reschedule if a
 * runnable task is waiting. 100 Hz timer / 4 = 25 Hz preemption. */
#define TIME_SLICE_TICKS 4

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

    /* Default signal handlers: SIG_DFL_ (zero) for all. */
    for (int i = 0; i <= SIG_MAX; i++) {
        t->signal_handlers[i] = SIG_DFL_;
    }
    t->signal_pending = 0;
    t->signal_mask = 0;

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

    /* Load the main ELF binary into the user address space. This fills
     * `info` with the entry point, phdr vaddr, phnum, and (if present)
     * the PT_INTERP path that names the dynamic linker. */
    struct elf_load_info info;
    if (!elf_load_program(elf_image, elf_size, t->page_table_root, &info)) {
        kfree(t->kernel_stack);
        t->state = TASK_UNUSED;
        return NULL;
    }

    /* If the binary references a dynamic linker (PT_INTERP), load it
     * at INTERP_LOAD_BASE. The actual user entry point becomes the
     * interpreter's entry; the program's own entry is exported to the
     * interpreter through AT_ENTRY in the auxv. */
    uint64_t user_entry = info.entry;
    uint64_t interp_base = 0;
    if (info.interp_path[0]) {
        /* Resolve and read the interpreter file from the VFS. */
        int ifd = vfs_open(info.interp_path, O_RDONLY, 0);
        if (ifd < 0) {
            logk(KERN_ERR "PROC: interpreter '%s' not found\n",
                 info.interp_path);
            arch_task_free_address_space(t->page_table_root);
            kfree(t->kernel_stack);
            t->state = TASK_UNUSED;
            return NULL;
        }
        off_t isz = vfs_lseek(ifd, 0, SEEK_END);
        vfs_lseek(ifd, 0, SEEK_SET);
        if (isz <= 0) {
            vfs_close(ifd);
            arch_task_free_address_space(t->page_table_root);
            kfree(t->kernel_stack);
            t->state = TASK_UNUSED;
            return NULL;
        }
        uint8_t *ibuf = (uint8_t *)kmalloc((size_t)isz);
        if (!ibuf) {
            vfs_close(ifd);
            arch_task_free_address_space(t->page_table_root);
            kfree(t->kernel_stack);
            t->state = TASK_UNUSED;
            return NULL;
        }
        ssize_t in = vfs_read(ifd, ibuf, (size_t)isz);
        vfs_close(ifd);
        if (in <= 0) {
            kfree(ibuf);
            arch_task_free_address_space(t->page_table_root);
            kfree(t->kernel_stack);
            t->state = TASK_UNUSED;
            return NULL;
        }

        struct elf_load_info iinfo;
        if (!elf_load_interp(ibuf, (size_t)in, t->page_table_root,
                              INTERP_LOAD_BASE, &iinfo)) {
            logk(KERN_ERR "PROC: failed to load interpreter '%s'\n",
                 info.interp_path);
            kfree(ibuf);
            arch_task_free_address_space(t->page_table_root);
            kfree(t->kernel_stack);
            t->state = TASK_UNUSED;
            return NULL;
        }
        kfree(ibuf);

        user_entry  = iinfo.entry;
        interp_base = iinfo.load_base;
    }

    t->user_rip = user_entry;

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
    /* Build the initial user stack. The SysV x86-64 ABI requires the
     * following layout at process entry (low -> high address):
     *
     *   [rsp]      argc           (uint64)
     *   [rsp+8]    argv[0..argc-1] (uint64 each)
     *   [rsp+8+8*argc]  NULL      (argv terminator)
     *   ...        envp[0..envc-1] (uint64 each)
     *   ...        NULL            (envp terminator)
     *   ...        auxv pairs      (16 bytes each: type, value)
     *   ...        AT_NULL, 0      (auxv terminator)
     *   ...        (string data pointed to by argv/envp entries)
     *
     * This matches what Linux 1.0's create_elf_tables() builds. The
     * auxv carries the program-header info the dynamic linker needs
     * to relocate the main program.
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

    /* Align to 16 bytes (x86-64 SysV ABI requires RSP to be 16-byte
     * aligned at process entry so SSE movaps in libc prologues work).
     * We must also leave room for the auxv + envp NULL + argv NULL
     * below the string area; the alignment happens AFTER all those
     * are pushed. So we first compute the size of (auxv + envp_NULL +
     * argv_NULL + argv[] + argc), then align pos down so the final
     * RSP is 16-byte aligned. */
    /* auxv: AT_PHDR, AT_PHENT, AT_PHNUM, AT_PAGESZ, AT_BASE, AT_FLAGS,
     *       AT_ENTRY, AT_NULL  => 8 entries * 16 bytes = 128 bytes. */
    int auxv_entries = 8;
    int envc = 0;  /* no envp for now */
    uint64_t bytes_below_strings =
        8 +                            /* argc */
        (uint64_t)argc * 8 +           /* argv[] */
        8 +                            /* argv NULL */
        (uint64_t)envc * 8 +           /* envp[] */
        8 +                            /* envp NULL */
        (uint64_t)auxv_entries * 16;   /* auxv + AT_NULL */
    /* Align pos so that pos - bytes_below_strings is 16-byte aligned. */
    uint64_t aligned_rsp = (pos - bytes_below_strings) & ~15ull;
    /* The gap between aligned_rsp+bytes_below_strings and pos is the
     * padding. Just reset pos to aligned_rsp and start pushing. */
    pos = aligned_rsp;

    /* Push auxv (high -> low). */
    /* AT_NULL (must be last). */
    pos -= 16;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 0) = AT_NULL;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 8) = 0;
    /* AT_ENTRY */
    pos -= 16;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 0) = AT_ENTRY;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 8) = info.entry;
    /* AT_FLAGS */
    pos -= 16;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 0) = AT_FLAGS;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 8) = 0;
    /* AT_BASE (interpreter load base, 0 if no interpreter) */
    pos -= 16;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 0) = AT_BASE;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 8) = interp_base;
    /* AT_PAGESZ */
    pos -= 16;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 0) = AT_PAGESZ;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 8) = PMM_PAGE_SIZE;
    /* AT_PHNUM */
    pos -= 16;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 0) = AT_PHNUM;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 8) = info.phnum;
    /* AT_PHENT */
    pos -= 16;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 0) = AT_PHENT;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 8) = info.phent;
    /* AT_PHDR */
    pos -= 16;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 0) = AT_PHDR;
    *(uint64_t *)(stack_base + (pos - stack_bottom) + 8) = info.phdr_vaddr;

    /* envp NULL terminator (no envp entries for now). */
    pos -= 8;
    *(uint64_t *)(stack_base + (pos - stack_bottom)) = 0;

    /* argv NULL terminator. */
    pos -= 8;
    *(uint64_t *)(stack_base + (pos - stack_bottom)) = 0;

    /* argv[argc-1] .. argv[0]. */
    for (int i = argc - 1; i >= 0; i--) {
        pos -= 8;
        *(uint64_t *)(stack_base + (pos - stack_bottom)) = argv_ptrs[i];
    }

    /* argc. */
    pos -= 8;
    *(uint64_t *)(stack_base + (pos - stack_bottom)) = (uint64_t)argc;

    t->user_rsp = pos;

    /* Set up kernel stack for arch_task_enter_user. The context switch
     * will "return" into arch_task_enter_user, which IRETs to user mode.
     *
     * arch_context_switch pops in this order: r15, r14, r13, r12, rbx,
     * rbp, then ret (pops return address). So the stack layout from
     * RSP upward must be: r15, r14, r13, r12, rbx, rbp, ret_addr.
     * We build it with *--sp (high addr -> low addr), so push the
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
        /* Init task -- open tty for stdin/stdout/stderr. */
        struct vnode *tty_v = vfs_resolve("/System/Device/tty");
        if (tty_v) {
            t->fds[0].used = true; t->fds[0].vnode = tty_v; t->fds[0].flags = O_RDONLY; t->fds[0].offset = 0;
            t->fds[1].used = true; t->fds[1].vnode = tty_v; t->fds[1].flags = O_WRONLY; t->fds[1].offset = 0;
            t->fds[2].used = true; t->fds[2].vnode = tty_v; t->fds[2].flags = O_WRONLY; t->fds[2].offset = 0;
            tty_v->refcount += 2;  /* we just took 3 refs total */
        }
    }

    t->state = TASK_RUNNABLE;
    t->entered_user = false;
    strcpy(t->cwd, "/");

    /* Initialise brk to just above the user stack top. The ELF loader
     * will call task_brk_init() to set the real base once it knows
     * the highest PT_LOAD segment. */
    t->brk_base = info.brk_base;
    t->brk_cur = info.brk_base;
    t->brk_pages_mapped = 0;

    if (!arch_task_setup(t)) {
        kfree(t->kernel_stack);
        t->state = TASK_UNUSED;
        return NULL;
    }

    run_queue_push(t);
    return t;
}

/* -------- exit / yield / schedule -------- */

void task_exit(int status) {
    if (!current_task) {
        halt();
    }
    /* Disable interrupts for the entire teardown. We're about to
     * release fds, mark ourselves ZOMBIE, and context-switch -- none
     * of that can be interrupted by a timer IRQ that would re-enter
     * schedule() on a half-torn-down task. */
    interrupt_disable();
    current_task->exit_status = status;
    current_task->state = TASK_ZOMBIE;

    /* Close all open fds (release vnodes). */
    for (int i = 0; i < TASK_MAX_FDS; i++) {
        if (current_task->fds[i].used && current_task->fds[i].vnode) {
            vfs_release(current_task->fds[i].vnode);
            current_task->fds[i].used = false;
            current_task->fds[i].vnode = NULL;
        }
    }

    /* Free the user address space (page tables + all user physical
     * pages). This is critical -- without it every process exit leaks
     * megabytes of physical memory. Skip the idle task (PID 0) which
     * shares the kernel PML4. */
    if (current_task->pid != 0 && current_task->page_table_root != 0) {
        uint64_t kern_root = arch_read_page_table_root();
        if (current_task->page_table_root != kern_root) {
            arch_task_free_address_space(current_task->page_table_root);
        }
        current_task->page_table_root = 0;
    }

    /* Free environment variables (avoids info leak on slot reuse). */
    task_env_free(current_task);

    /* If this task has a parent, send SIGCHLD and wake it if blocked. */
    if (current_task->parent) {
        task_t *parent = current_task->parent;
        task_kill(parent->pid, SIGCHLD);
        if (parent->state == TASK_BLOCKED) {
            parent->state = TASK_RUNNABLE;
            run_queue_push(parent);
        }
    }

    /* Reparent any children to PID 1 (init) so they can be reaped.
     * If PID 1 doesn't exist or is us, leave them orphaned. */
    task_t *init_task = task_lookup(1);
    if (init_task == current_task) init_task = NULL;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (task_table[i].state != TASK_UNUSED &&
            task_table[i].parent == current_task) {
            task_table[i].parent = init_task;
        }
    }

    current_task->next = NULL;

    /* Try to switch to another task. */
    schedule();

    /* If schedule() returned, no other task to run -- halt forever. */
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

/* Wake a blocked task: set it RUNNABLE and push it onto the run queue.
 * Called from IRQ handlers (e.g. tty_input_push) to wake a task that
 * is blocked in tty_input_read. */
void task_wake(task_t *t) {
    if (!t || t->state != TASK_BLOCKED) return;
    t->state = TASK_RUNNABLE;
    run_queue_push(t);
}

/* -------- Wait queues -------- *
 *
 * A wait queue is a singly-linked list of tasks blocked on the same
 * resource. The link field is task_t::wq_next, so no allocation is
 * needed in IRQ context. waitq_wait adds the current task to the
 * queue tail and blocks; waitq_wake_all moves every waiter to the
 * run queue and clears the queue.
 */

void waitq_wait(struct waitq *q) {
    if (!current_task || !q) return;
    /* Link current_task onto the tail of the queue. */
    current_task->wq_next = NULL;
    if (!q->head) {
        q->head = current_task;
    } else {
        task_t *t = q->head;
        while (t->wq_next) t = t->wq_next;
        t->wq_next = current_task;
    }
    current_task->state = TASK_BLOCKED;
    schedule();
    /* When schedule() returns, we've been woken (or spuriously). The
     * waker has already removed us from the queue. */
}

void waitq_wake_all(struct waitq *q) {
    if (!q) return;
    task_t *t = q->head;
    q->head = NULL;
    while (t) {
        task_t *next = t->wq_next;
        t->wq_next = NULL;
        if (t->state == TASK_BLOCKED) {
            t->state = TASK_RUNNABLE;
            run_queue_push(t);
        }
        t = next;
    }
}

bool waitq_wake_one(struct waitq *q) {
    if (!q || !q->head) return false;
    task_t *t = q->head;
    q->head = t->wq_next;
    t->wq_next = NULL;
    if (t->state == TASK_BLOCKED) {
        t->state = TASK_RUNNABLE;
        run_queue_push(t);
    }
    return true;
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
            /* Current task is blocked or zombie -- nothing to run.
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
    /* Preemptive scheduling: if the current task has used its time
     * slice and another task is waiting, switch. The timer IRQ fires
     * in user mode (interrupts are disabled during syscalls), so it's
     * safe to context-switch from here. */
    if (current_task && current_task->pid != 0 &&
        (scheduler_ticks % TIME_SLICE_TICKS) == 0 &&
        run_queue_head != NULL) {
        schedule();
    }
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

}

/* -------- init spawning -------- */

void proc_spawn_init(const void *initramfs, size_t size) {
    if (!initramfs || size == 0) {
        return;
    }

    /* Mount initramfs. */
    extern void initramfs_mount(const void *data, size_t size);
    initramfs_mount(initramfs, size);

    /* Load the shell from /System/Tool/sh. */
    int fd = vfs_open("/System/Tool/sh", O_RDONLY, 0);
    if (fd < 0) {
        return;
    }

    /* Read the entire file into a dynamically-allocated kernel buffer.
     * The buffer must be large enough for the biggest ELF (e.g. tcc at
     * ~400 KB). We determine the file size by seeking to the end. */
    off_t file_size = vfs_lseek(fd, 0, SEEK_END);
    vfs_lseek(fd, 0, SEEK_SET);
    if (file_size <= 0) {
        vfs_close(fd);
        return;
    }
    uint8_t *elf_buf = (uint8_t *)kmalloc((size_t)file_size);
    if (!elf_buf) {
        vfs_close(fd);
        return;
    }
    ssize_t n = vfs_read(fd, elf_buf, (size_t)file_size);
    vfs_close(fd);
    if (n <= 0) {
        kfree(elf_buf);
        return;
    }

    /* Create PID 1. */
    const char *argv[] = { "shell", NULL };
    task_t *init = task_create_user("shell", elf_buf, (size_t)n, argv);
    kfree(elf_buf);
    if (!init) {
        return;
    }

}

/* -------- task_exec: run an external program -------- */

/* Resolve a relative path against cwd into an absolute path. */
static int exec_resolve_path(const char *path, char *out, size_t outsz) {
    if (!path || !out || outsz == 0) return -1;
    if (path[0] == '/') {
        size_t l = strlen(path);
        if (l >= outsz) l = outsz - 1;
        memcpy(out, path, l);
        out[l] = '\0';
        return 0;
    }
    if (!current_task || !current_task->cwd) return -1;
    size_t cl = strlen(current_task->cwd);
    size_t pl = strlen(path);
    if (cl + 1 + pl + 1 > outsz) return -1;
    memcpy(out, current_task->cwd, cl);
    if (cl > 0 && out[cl - 1] != '/') out[cl++] = '/';
    memcpy(out + cl, path, pl + 1);
    return 0;
}

int task_exec(const char *path, const char *const argv[]) {
    if (!path || !current_task) return -1;

    /* Resolve relative paths against cwd. */
    char abs_path[VFS_MAX_PATH];
    if (exec_resolve_path(path, abs_path, sizeof(abs_path)) != 0) return -1;

    /* Open the ELF file. */
    int fd = vfs_open(abs_path, O_RDONLY, 0);
    if (fd < 0) {
        return -1;
    }

    /* Read the entire file into a dynamically-allocated buffer.
     * Supports large ELFs (e.g. tcc at ~400 KB). */
    off_t file_size = vfs_lseek(fd, 0, SEEK_END);
    vfs_lseek(fd, 0, SEEK_SET);
    if (file_size <= 0) {
        vfs_close(fd);
        return -1;
    }
    uint8_t *elf_buf = (uint8_t *)kmalloc((size_t)file_size);
    if (!elf_buf) {
        vfs_close(fd);
        return -1;
    }
    ssize_t n = vfs_read(fd, elf_buf, (size_t)file_size);
    vfs_close(fd);
    if (n <= 0) {
        kfree(elf_buf);
        return -1;
    }

    /* Create a new user task as a child of the current task. */
    task_t *child = task_create_user(path, elf_buf, (size_t)n, argv);
    kfree(elf_buf);
    if (!child) {
        return -1;
    }
    child->parent = current_task;
    if (current_task->child) {
        child->next_sibling = current_task->child;
    }
    current_task->child = child;

    /* Inherit stdin/stdout/stderr from parent. */
    for (int i = 0; i < 3; i++) {
        child->fds[i] = current_task->fds[i];
        if (child->fds[i].vnode) {
            child->fds[i].vnode->refcount++;
        }
    }

    /* Inherit cwd. */
    strcpy(child->cwd, current_task->cwd);

    /* Set the child as the foreground terminal task so ^C is delivered
     * to it (not the blocked shell). */
    tty_set_foreground(child->pid);

    /* Block the current task until the child exits. */
    current_task->state = TASK_BLOCKED;

    /* Switch to the child. */
    schedule();

    /* When we get here, the child has exited and woke us up.
     * Clear the foreground PID so ^C goes back to the shell. */
    tty_set_foreground(0);

    /* Find the child's exit status. */
    int status = child->exit_status;

    /* Reap the child task slot. */
    if (child->kernel_stack) {
        kfree(child->kernel_stack);
    }
    child->state = TASK_UNUSED;
    child->parent = NULL;

    return status;
}

/* ====== fork / wait / signals / brk ====== */

/* -------- fork -------- */

int64_t task_fork(void *regs_ptr) {
    if (!current_task || !regs_ptr) return -1;

    struct x86_syscall_regs *regs = (struct x86_syscall_regs *)regs_ptr;

    task_t *child = task_alloc(current_task->name);
    if (!child) return -1;

    /* Clone the parent's user address space. */
    child->page_table_root = arch_task_fork_clone_address_space(current_task->page_table_root);
    if (!child->page_table_root) {
        kfree(child->kernel_stack);
        child->state = TASK_UNUSED;
        return -1;
    }

    /* Save the parent's user-mode register snapshot. The child will
     * IRET to the same instruction (fork_saved_rcx = user RIP) with
     * RAX forced to 0. */
    child->fork_saved_rax = 0;                  /* child returns 0 */
    child->fork_saved_rbx = regs->rbx;
    child->fork_saved_rcx = regs->rcx;          /* user RIP */
    child->fork_saved_rdx = regs->rdx;
    child->fork_saved_rbp = regs->rbp;
    child->fork_saved_rsi = regs->rsi;
    child->fork_saved_rdi = regs->rdi;
    child->fork_saved_r8  = regs->r8;
    child->fork_saved_r9  = regs->r9;
    child->fork_saved_r10 = regs->r10;
    child->fork_saved_r11 = regs->r11;          /* user RFLAGS */
    child->fork_saved_r12 = regs->r12;
    child->fork_saved_r13 = regs->r13;
    child->fork_saved_r14 = regs->r14;
    child->fork_saved_r15 = regs->r15;
    child->fork_saved_rsp = regs->user_rsp;

    /* Set up the child's kernel stack so arch_context_switch "returns"
     * into arch_fork_child_return. */
    uint64_t *sp = (uint64_t *)child->kernel_stack_top;
    *--sp = (uint64_t)arch_fork_child_return;  /* return address */
    *--sp = 0;  /* rbp */
    *--sp = 0;  /* rbx */
    *--sp = 0;  /* r12 */
    *--sp = 0;  /* r13 */
    *--sp = 0;  /* r14 */
    *--sp = 0;  /* r15 */
    child->kernel_rsp = (uint64_t)sp;

    /* Inherit fd table (share vnodes, increment refcounts). */
    for (int i = 0; i < TASK_MAX_FDS; i++) {
        if (current_task->fds[i].used && current_task->fds[i].vnode) {
            child->fds[i] = current_task->fds[i];
            child->fds[i].vnode->refcount++;
        }
    }

    /* Inherit cwd, brk state, signal handlers. */
    strcpy(child->cwd, current_task->cwd);
    child->brk_base = current_task->brk_base;
    child->brk_cur  = current_task->brk_cur;
    child->brk_pages_mapped = current_task->brk_pages_mapped;
    for (int i = 0; i <= SIG_MAX; i++) {
        child->signal_handlers[i] = current_task->signal_handlers[i];
    }
    child->signal_pending = 0;
    child->signal_mask = current_task->signal_mask;

    /* Link into the family tree. */
    child->parent = current_task;
    if (current_task->child) {
        child->next_sibling = current_task->child;
    }
    current_task->child = child;

    child->state = TASK_RUNNABLE;
    child->entered_user = false;

    if (!arch_task_setup(child)) {
        kfree(child->kernel_stack);
        child->state = TASK_UNUSED;
        return -1;
    }

    run_queue_push(child);
    return (int64_t)child->pid;
}

/* -------- wait / waitpid -------- */

int64_t task_wait(int64_t pid, int *status_out, int options) {
    if (!current_task) return -1;

    for (;;) {
        /* Scan for a zombie child matching the criteria. */
        task_t *zombie = NULL;
        task_t *any_child = NULL;
        for (int i = 0; i < MAX_TASKS; i++) {
            task_t *t = &task_table[i];
            if (t->state == TASK_UNUSED) continue;
            if (t->parent != current_task) continue;
            any_child = t;
            if (pid > 0 && (int64_t)t->pid != pid) continue;
            if (t->state == TASK_ZOMBIE) {
                zombie = t;
                break;
            }
        }

        if (zombie) {
            /* Reap it. */
            int status = zombie->exit_status;
            if (status_out) *status_out = status;
            uint64_t reaped_pid = zombie->pid;
            if (zombie->kernel_stack) kfree(zombie->kernel_stack);
            zombie->state = TASK_UNUSED;
            zombie->parent = NULL;
            return (int64_t)reaped_pid;
        }

        if (!any_child) {
            /* No children at all. */
            return -1;
        }

        if (options & WNOHANG) {
            return 0;
        }

        /* Block until a child exits. The exit path will wake us.
         *
         * TOCTOU fix: set BLOCKED BEFORE re-scanning. The child's exit
         * path checks `if (parent->state == TASK_BLOCKED) wake()`, so
         * if a child exits between our scan and our state change, we
         * must already be BLOCKED to catch the wake. We re-scan after
         * setting BLOCKED; if a zombie appeared, we reap it and un-
         * block ourselves. */
        current_task->state = TASK_BLOCKED;
        /* Re-scan for a zombie that may have appeared during the gap. */
        task_t *late_zombie = NULL;
        for (int i = 0; i < MAX_TASKS; i++) {
            task_t *t = &task_table[i];
            if (t->state == TASK_UNUSED) continue;
            if (t->parent != current_task) continue;
            if (pid > 0 && (int64_t)t->pid != pid) continue;
            if (t->state == TASK_ZOMBIE) { late_zombie = t; break; }
        }
        if (late_zombie) {
            /* A child exited while we were setting BLOCKED. Reap it
             * without sleeping. Restore our state first. */
            current_task->state = TASK_RUNNING;
            int status = late_zombie->exit_status;
            if (status_out) *status_out = status;
            uint64_t reaped_pid = late_zombie->pid;
            if (late_zombie->kernel_stack) kfree(late_zombie->kernel_stack);
            late_zombie->state = TASK_UNUSED;
            late_zombie->parent = NULL;
            return (int64_t)reaped_pid;
        }
        /* No zombie yet — sleep until a child exits. */
        schedule();
        /* When schedule() returns, a child may have exited. Loop. */
    }
}

/* -------- signals -------- */

int task_kill(uint64_t pid, int sig) {
    if (sig < SIG_MIN || sig > SIG_MAX) return -1;
    if (pid == 0) return -1;

    task_t *t = task_lookup(pid);
    if (!t || t->state == TASK_UNUSED) return -1;

    /* SIGKILL cannot be caught or ignored. */
    if (sig == SIGKILL) {
        /* Force the task to exit. If we're killing ourself, just exit. */
        if (t == current_task) {
            task_exit(128 + sig);
        }
        /* Otherwise mark it for termination and wake it if blocked. */
        t->signal_pending |= (1u << sig);
        if (t->state == TASK_BLOCKED) {
            t->state = TASK_RUNNABLE;
            run_queue_push(t);
        }
        return 0;
    }

    /* If the task is ignoring this signal, no-op. */
    if (t->signal_handlers[sig] == SIG_IGN_) {
        return 0;
    }

    /* Otherwise mark it pending. */
    t->signal_pending |= (1u << sig);

    /* Wake the task if blocked so it can process the signal. */
    if (t->state == TASK_BLOCKED) {
        t->state = TASK_RUNNABLE;
        run_queue_push(t);
    }
    return 0;
}

uint64_t task_signal(int sig, uint64_t handler) {
    if (!current_task) return (uint64_t)-1;
    if (sig < SIG_MIN || sig > SIG_MAX) return (uint64_t)-1;
    if (sig == SIGKILL || sig == SIGSTOP) {
        /* Cannot install handlers for these. */
        return (uint64_t)-1;
    }
    uint64_t prev = current_task->signal_handlers[sig];
    current_task->signal_handlers[sig] = handler;
    return prev;
}

/* Check pending signals and take default action for unhandled ones.
 * Full signal delivery (invoking user handlers) requires setting up a
 * trampoline frame on the user stack, which we don't yet support.
 * For now we apply default actions: SIGINT/SIGTERM/SIGKILL/SIGSEGV
 * terminate the task; SIGCHLD/SIGALRM/SIGUSR1/SIGUSR2 are ignored
 * by default. */
void task_check_signals(void) {
    if (!current_task) return;
    if (current_task->signal_pending == 0) return;

    for (int sig = SIG_MIN; sig <= SIG_MAX; sig++) {
        uint32_t mask = (1u << sig);
        if (!(current_task->signal_pending & mask)) continue;
        if (current_task->signal_mask & mask) continue;

        uint64_t h = current_task->signal_handlers[sig];
        if (h == SIG_IGN_) {
            current_task->signal_pending &= ~mask;
            continue;
        }
        /* If a user handler is installed we'd invoke it here. For now,
         * if not SIG_DFL_, just clear pending (no-op delivery) so
         * well-behaved programs don't spin. */
        if (h != SIG_DFL_) {
            /* TODO: set up signal frame and IRET to handler. */
            current_task->signal_pending &= ~mask;
            continue;
        }

        /* Default action. */
        current_task->signal_pending &= ~mask;
        switch (sig) {
            case SIGINT:
            case SIGTERM:
            case SIGKILL:
            case SIGQUIT:
            case SIGSEGV:
            case SIGABRT:
            case SIGFPE:
            case SIGILL:
            case SIGHUP:
                logk(KERN_INFO "PROC: pid %llu terminated by signal %d\n",
                     current_task->pid, sig);
                task_exit(128 + sig);
                break;
            default:
                /* Ignore by default (SIGCHLD, SIGALRM, SIGUSR1/2, ...). */
                break;
        }
    }
}

/* -------- brk / sbrk -------- */

void task_brk_init(uint64_t base) {
    if (!current_task) return;
    /* Round up to a page boundary. */
    base = (base + PMM_PAGE_SIZE - 1) & ~((uint64_t)PMM_PAGE_SIZE - 1);
    current_task->brk_base = base;
    current_task->brk_cur = base;
    current_task->brk_pages_mapped = 0;
}

uint64_t task_brk(uint64_t new_brk) {
    if (!current_task || current_task->brk_base == 0) {
        /* brk not initialised -- just return 0. */
        return 0;
    }

    if (new_brk == 0) {
        /* Query. */
        return current_task->brk_cur;
    }

    /* Don't shrink below the base. */
    if (new_brk < current_task->brk_base) {
        return current_task->brk_cur;
    }

    /* Cap at USER_HEAP_MAX above base. */
    if (new_brk > current_task->brk_base + USER_HEAP_MAX) {
        return current_task->brk_cur;
    }

    uint64_t old_brk = current_task->brk_cur;
    uint64_t old_top_page = (old_brk + PMM_PAGE_SIZE - 1) / PMM_PAGE_SIZE;
    uint64_t new_top_page = (new_brk + PMM_PAGE_SIZE - 1) / PMM_PAGE_SIZE;

    if (new_top_page > old_top_page) {
        /* Grow: map new pages from old_brk up to new_brk. */
        uint64_t map_start = old_top_page * PMM_PAGE_SIZE;
        uint64_t pages_needed = new_top_page - old_top_page;
        if (pages_needed > 0) {
            uint64_t phys = pmm_alloc_range((size_t)pages_needed);
            if (phys == PMM_INVALID_PAGE) {
                return current_task->brk_cur;
            }
            if (!arch_task_map_user(current_task->page_table_root,
                                    map_start, phys, (size_t)pages_needed,
                                    VMM_MAP_READ | VMM_MAP_WRITE | VMM_MAP_USER)) {
                pmm_free_range(phys, (size_t)pages_needed);
                return current_task->brk_cur;
            }
            current_task->brk_pages_mapped += pages_needed;
        }
    } else if (new_top_page < old_top_page) {
        /* Shrink: unmap pages. We don't reclaim physical pages here
         * (the PMM free would need to track them); just leave them
         * mapped for simplicity. The brk_cur pointer moves down so
         * the user sees the smaller heap. */
    }

    current_task->brk_cur = new_brk;
    return current_task->brk_cur;
}

/* -------- environment variables (per-task) -------- */

struct env_var {
    bool   used;
    char   name[ENV_NAME_MAX];
    char   value[ENV_VALUE_MAX];
};

/* Per-task env table pointers, indexed by task slot. Freed in
 * task_exit / task_env_free to avoid leaks and info-leak on reuse. */
static struct env_var *env_ptrs[MAX_TASKS];

static int task_env_slot(task_t *t) {
    for (int i = 0; i < MAX_TASKS; i++) {
        if (&task_table[i] == t) return i;
    }
    return -1;
}

static struct env_var *task_env_table(void) {
    int slot = task_env_slot(current_task);
    if (slot < 0) return NULL;
    if (!env_ptrs[slot]) {
        env_ptrs[slot] = (struct env_var *)kmalloc(sizeof(struct env_var) * ENV_MAX_VARS);
        if (!env_ptrs[slot]) return NULL;
        memset(env_ptrs[slot], 0, sizeof(struct env_var) * ENV_MAX_VARS);
    }
    return env_ptrs[slot];
}

/* Free the env table for a task. Called from task_exit. */
void task_env_free(task_t *t) {
    int slot = task_env_slot(t);
    if (slot < 0) return;
    if (env_ptrs[slot]) {
        kfree(env_ptrs[slot]);
        env_ptrs[slot] = NULL;
    }
}

int task_env_get(const char *name, char *out, size_t outsz) {
    if (!name || !out || outsz == 0) return -1;
    struct env_var *tbl = task_env_table();
    if (!tbl) return -1;
    for (int i = 0; i < ENV_MAX_VARS; i++) {
        if (tbl[i].used && strcmp(tbl[i].name, name) == 0) {
            size_t l = strlen(tbl[i].value);
            if (l >= outsz) l = outsz - 1;
            memcpy(out, tbl[i].value, l);
            out[l] = '\0';
            return 0;
        }
    }
    return -1;
}

int task_env_set(const char *name, const char *value) {
    if (!name || !value) return -1;
    size_t nl = strlen(name);
    size_t vl = strlen(value);
    if (nl == 0 || nl >= ENV_NAME_MAX || vl >= ENV_VALUE_MAX) return -1;
    struct env_var *tbl = task_env_table();
    if (!tbl) return -1;
    /* Find existing slot. */
    int free_slot = -1;
    for (int i = 0; i < ENV_MAX_VARS; i++) {
        if (tbl[i].used && strcmp(tbl[i].name, name) == 0) {
            strcpy(tbl[i].value, value);
            return 0;
        }
        if (!tbl[i].used && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) return -1;
    tbl[free_slot].used = true;
    strcpy(tbl[free_slot].name, name);
    strcpy(tbl[free_slot].value, value);
    return 0;
}
