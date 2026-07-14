<div align="center"><img title="" src="icon.jpeg" width="35%"></div>

## <div align="center"> Solum OS </div>

>*A General,Stable,Compatible,Next Generation Solum Operating System*

## Project Overview

Solum OS is an x86_64 aarch64 longarch64 RISCV64 operating system project based on Limine. The x86_64 target is now at **1.0-beta.1** parity with classic Unix / early Linux, featuring preemptive multitasking, fork/exec/wait, pipes, signals, a full syscall surface, and a built-in scripting language (SolumScript).

## What's New in 1.0-beta.1

### Kernel
- **`fork()`** — full address-space deep-copy (page-table walk + per-page duplication), fd-table inheritance, parent/child linkage. Child resumes at the same user RIP with RAX=0 via a dedicated `arch_fork_child_return` IRET trampoline.
- **`wait()` / `waitpid()`** — zombie reaping with `WNOHANG` support; children reparented on parent exit.
- **`brk()` / `sbrk()`** — user-space heap with on-demand page mapping. ELF loader now records the brk base above the highest PT_LOAD segment.
- **Preemptive scheduling** — timer IRQ (PIT at 100 Hz) now unmasked; `scheduler_tick()` calls `schedule()` every 4 ticks (25 Hz preemption). Safe because `SYSCALL` clears IF.
- **`pipe()`** — new `pipefs` with a 4 KiB ring buffer, blocking reads/writes via `task_yield()`, automatic cleanup when both ends close.
- **Signals** — `kill()`, `signal()`, `alarm()` (stub). Default actions for SIGINT/SIGTERM/SIGKILL/SIGSEGV/etc. terminate; SIGCHLD/SIGALRM ignored by default. User handlers can be installed (delivery trampoline TODO).
- **Filesystem** — `stat()`/`fstat()`, `unlink()`, `chmod()`, `dup()`, `readdir()` improvements.
- **System info** — `uname()`, `time()`, `gettimeofday()`, `hostname()` get/set, `getuid/setuid/getgid/setgid` (stubs).
- **Environment variables** — per-task env store via `env_get()`/`env_set()` syscalls.
- **`reboot()`** — triple-fault reset.
- **procfs enhancements** — `/System/Process/self` symlink, `PPid:` field in status files.

### Syscall surface (46 total, up from 14)
```
write read exit getpid yield open close lseek
fork wait brk mmap munmap flush exec getcwd chdir
readdir mkdir dup2 unlink stat fstat uname time
gettimeofday pipe dup getuid setuid getgid setgid kill
signal alarm waitpid chmod hostname env_get env_set
reboot getppid sbrk
```

### User-space (26 programs, up from 6)
New: `pwd rm rmdir cp mv mkdir date uname ps kill sleep free env wc hostname whoami yes head soluminfo tree`

### Shell
- **Pipelines**: `cmd1 | cmd2 | cmd3` (temp-file backed until fork+exec lands)
- **Redirections**: `>`, `>>`, `<`
- **Multi-command**: `cmd1 ; cmd2`
- **Env var expansion**: `$NAME` in command lines
- **Colored prompt**: `root@solum:/path % `
- **Built-ins**: `cd pwd export help script exit`

### SolumScript (unique feature)
A tiny line-oriented scripting language built into the shell. Run with `script FILE.solum`:
```
# comment
let NAME = VALUE
echo TEXT              # $VAR expanded
exec CMD ARGS...       # run external command
if OP L R              # OP: eq ne lt gt le ge
  ...block...
end
while OP L R
  ...block...
end
for VAR in w1 w2 ...
  ...block...
end
break / continue
```
See `/System/Tool/hello.solum` for a demo.

### soluminfo (unique feature)
A neofetch-style system information banner. Reads `/System/Process/self/status`, `meminfo`, `uptime`, and `uname` to print an ASCII logo alongside an OS/Kernel/Host/Shell/Memory table with ANSI colors.

### tree (unique feature)
Visualises the process tree by scanning `/System/Process/*/status` and following parent links.

## Build Instructions

### Dependencies
- git
- make
- xorriso
- GCC Toolchain (gcc-x86-64-linux-gnu gcc-aarch64-linux-gnu ...)
- QEMU (qemu-system-x86_64 qemu-system-aarch64 ...)

### Build Commands

```bash
make help                  # Show Help
make prep                  # Run it before build
make iso                   # Build ISO (default x86_64)
make iso ARCH=aarch64      # Build ISO (aarch64)
# ARCH parameter is allowed (placed at the end)
make run_b                 # Build and boot QEMU using BIOS (only x86_64)
make run                   # Build and boot QEMU using UEFI
make clean                 # Clean build files
```

### Rebuilding the initramfs
```bash
cd initramfs
./build.sh                 # Rebuilds all user programs + cpio
```

## Contributing
Welcome to submit Issues and Pull Requests to help improve Solum OS!

## License
This project uses GPL 3.0 License. And used some source from some other open source projects.

## Open source projects referenced or used

- Uinxed-Kernel: [https://github.com/ViudiraTech/Uinxed-Kernel](https://github.com/ViudiraTech/Uinxed-Kernel) (Apache 2.0)
- CoolPotOS: [https://github.com/plos-clan/CoolPotOS](https://github.com/plos-clan/CoolPotOS) (MIT License)
- NeoAetherOS: [https://github.com/aether-os-studio/naos](https://github.com/aether-os-studio/naos) (GPL 3.0)
  
>*Solum OS - Building the Next Generation General Purpose Operating System*
