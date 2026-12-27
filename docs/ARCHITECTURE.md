# Mehta OS Architecture

Mehta OS is a 32-bit x86 Multiboot kernel plus a userspace-hosted desktop. The kernel boots in QEMU. The browser UI is not drawn by the kernel; it is served by `frontend/server.py`, which talks to the live kernel over COM1 using ABI v1.3.

Portable core code can be compiled on the host with `-DMEHTA_HOST_TEST` and exercised by `tests/test_core.c`. Hardware paths are exercised by booting `build/mehta-os.elf` in QEMU.

## Layers

```
+------------------------------------------------------------------+
| Browser desktop (frontend/)                                      |
|   server.py HTTP bridge  <->  NDJSON ABI v1.3 over serial        |
+------------------------------------------------------------------+
| Interactive shell (kernel/shell.c) and Front-End ABI (v1.3)      |
+------------------------------------------------------------------+
| Core subsystems                                                  |
|   Heap allocator          kernel/mm.c                            |
|   Preemptive scheduler    kernel/proc.c                          |
|   VFS / MehtaFS           kernel/vfs.c                           |
|   Integer inference       kernel/ai.c                            |
|   Freestanding strings    kernel/kstring.c                       |
+------------------------------------------------------------------+
| Unified console (kernel/console.c)                               |
+------------------------------------------------------------------+
| Drivers                                                          |
|   VGA 80x25 text          drivers/vga.c                          |
|   Serial COM1             drivers/serial.c                       |
|   PS/2 keyboard           drivers/keyboard.c                     |
|   ATA PIO primary master  drivers/ata.c                          |
+------------------------------------------------------------------+
| x86-32                                                           |
|   Multiboot entry         arch/x86/boot.S                        |
|   GDT / IDT / PIC / ISR   arch/x86/gdt.c, idt.c, isr.S           |
|   PIT 100 Hz              arch/x86/pit.c                         |
|   Identity paging         arch/x86/paging.c                      |
+------------------------------------------------------------------+
```

## Boot

1. QEMU loads the Multiboot ELF at 1 MiB (`linker.ld`).
2. `boot.S` sets a 16 KiB stack and calls `kernel_main`.
3. The kernel initializes the console, GDT/IDT/PIC, paging, heap, process table, ATA/VFS, AI engine, PIT, keyboard, and ABI.
4. Preemptive scheduling is enabled, interrupts are turned on, and the `mehta>` shell runs.

The boot checklist is printed on both VGA and serial. A successful boot ends with `Mehta OS booted cleanly`.

## Memory

- Kernel load address: `0x00100000`.
- Paging identity-maps 16 MiB and leaves page 0 unmapped so NULL dereferences fault.
- The kernel heap is a 256 KiB free-list with 16-byte alignment, splitting, coalescing, magic guards, and double-free / interior-pointer rejection.
- The AI engine uses a separate 64 KiB bump arena.

## Scheduler

`kernel/proc.c` keeps a table of up to 16 kernel tasks. PID 1 (`init`) and PID 2 (`shell`) are protected. After boot, `sysmon` and any spawned workers run as kernel threads.

The PIT fires at 100 Hz. IRQ0 accounts ticks and can preempt the current thread with round-robin scheduling (`PROC_QUANTUM_TICKS` is 1). Preemption can be nested-disabled around short critical sections such as inference and disk sync.

This is a kernel-thread scheduler. There is no user mode and no process isolation.

## Filesystem and persistence

The VFS is a flat table of up to 48 nodes. Paths are absolute, at most 63 characters, and reject `.`, `..`, and empty components. File payloads are at most 1023 bytes (`VFS_DATA_MAX` is 1024 including the terminator).

Default seed entries include `/`, `/etc`, `/home`, `/tmp`, `/etc/motd`, and `/etc/version`. The AI engine also creates `/models` manifests when those names are free.

If QEMU presents a primary-master ATA disk with enough sectors, `ata_init()` succeeds and MehtaFS v1 is used:

| Region | Contents |
| --- | --- |
| LBA 0 | 512-byte superblock (`MFS1`, version 1, generation, CRCs) |
| LBA 1 + 3·i | Node slot `i` (3 sectors / 1536 bytes) |

The on-disk image uses 145 sectors. Mutations write through to disk. `abi sync` rewrites the full snapshot and bumps the generation. A blank or corrupt disk is reformatted from the default tree. If no usable disk is present, the same VFS runs in RAM (`backend=ramfs`, `persistent=false`) and `sync` is a no-op.

`frontend/server.py` attaches `build/mehta-disk.img` by default. `make run` and `make run-headless` do not attach a disk unless you use `make run-disk`.

## AI subsystem

`kernel/ai.c` implements saturating int32 tensor helpers (`matmul`, add, ReLU, argmax) and three built-in demonstration models:

| Model | Kind | Params | Input | Output |
| --- | --- | --- | --- | --- |
| `tiny-mlp-xor` | MLP, int32 | 9 | two binary values | XOR bit |
| `tiny-linear-classifier` | linear, Q8 | 15 | four integers | `low` / `normal` / `high` |
| `tiny-bigram-lm` | bigram LM, Q8 | 256 | short text | greedy completion |

Weights live in the kernel. Manifests under `/models` describe the models; they are not loaded from disk as trained checkpoints. Inference is synchronous. `ai bench` runs a 16×16 int32 matmul loop inside the kernel and reports the measured MAC count and latency for that run.

These models exist to show the ABI and the desktop AI Studio. They are not a general ML runtime.

## Front-end ABI

ABI v1.3 is a line-oriented command language. The shell command `abi <request>` prints one NDJSON object. The same commands can be typed on the serial console. See [FRONTEND_CONTRACT.md](FRONTEND_CONTRACT.md).

Capabilities advertised by `abi status`: `spawn`, `kill`, `write_unescape`, `cat_1024`, `storage`, `sync`, `ai`.

## Desktop bridge

`frontend/server.py` uses only the Python 3 standard library. It:

1. Starts `qemu-system-i386` with the serial port on a pipe
2. Serializes kernel commands behind a lock
3. Serves static files from `frontend/`
4. Maps `/api/*` routes onto ABI or shell commands

The kernel VGA console remains 80×25 text. The macOS-style desktop, including AI Studio, exists only in the browser.

## Tests

| Target | What it covers |
| --- | --- |
| `make test-unit` | Host builds of mm, proc, vfs, persistence, scheduler helpers, ABI, AI |
| `make test-qemu` | Boot checklist, shell, VFS, selftest, ABI smoke, halt |
| `make test-ata` | Disk format, reboot, power-loss, CRC recovery, RAM fallback |
| `make test-sched` | Preemptive ticks for shell, sysmon, and spawned threads |
| `make test-abi` | ABI envelopes, fuzz cases, v1.1–v1.3 fields |
| `make test-frontend` | Desktop HTML/assets and live HTTP API against QEMU |
