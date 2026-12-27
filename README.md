# Mehta OS

Mehta OS is a hobby 32-bit x86 operating system. A Multiboot kernel written in C and assembly boots in QEMU, runs a preemptive scheduler, and exposes a small filesystem plus an in-kernel integer inference engine. A Python standard-library bridge talks to the kernel over serial and serves a browser desktop.

This is an educational project. It is not a production operating system.

![Mehta OS browser desktop with AI Studio and the kernel terminal](docs/mehta-os-desktop.png)

The kernel itself draws an 80×25 VGA text console. The graphical desktop in the screenshot runs in a web browser. `frontend/server.py` boots the kernel in QEMU, speaks a newline-delimited JSON protocol (ABI v1.3) over the serial port, and serves the UI at `http://127.0.0.1:8080`.

## What is included

- Multiboot v1 kernel for i386, with GDT, IDT, PIC, PIT, and 16 MiB identity paging
- Preemptive round-robin scheduler for kernel threads
- 256 KiB kernel heap
- MehtaFS: a small filesystem that persists to an ATA PIO disk when one is attached, and falls back to RAM otherwise
- In-kernel int32 / Q8 inference with three tiny demonstration models
- Interactive `mehta>` shell on VGA and COM1
- Browser desktop with Terminal, Files, System Monitor, ABI Inspector, and AI Studio

The three models (`tiny-mlp-xor`, `tiny-linear-classifier`, and `tiny-bigram-lm`) are built-in demonstrations with a handful to a few hundred parameters. They are not general-purpose AI.

## Prerequisites

Developed and tested on Ubuntu with:

- `gcc` with 32-bit support (`gcc-multilib` on Ubuntu)
- GNU binutils (`as`, `ld`)
- `make`
- `qemu-system-i386` (from `qemu-system-x86` on Ubuntu)
- Python 3 (standard library only; no pip packages)

On Ubuntu 24.04:

```bash
sudo apt-get update
sudo apt-get install -y gcc-multilib qemu-system-x86 python3 make binutils
```

## Build

```bash
make
```

This produces `build/mehta-os.elf`.

## Run the kernel

Graphical QEMU window with VGA text mode, serial on the host terminal, and no disk (RAM filesystem):

```bash
make run
```

Headless serial console, no disk:

```bash
make run-headless
```

Headless serial console with a 1 MiB ATA disk image at `build/mehta-disk.img`:

```bash
make run-disk
```

In the shell, type `help`. Useful commands include `uname`, `mem`, `ps`, `ls`, `selftest`, `ai status`, and `abi status`. Type `halt` to power off the QEMU guest.

## Run the browser desktop

Build the kernel first, then start the bridge:

```bash
make
python3 frontend/server.py
```

Open [http://127.0.0.1:8080](http://127.0.0.1:8080). The server listens on localhost, starts `qemu-system-i386`, and attaches `build/mehta-disk.img` (creating a 1 MiB image if needed). Use `--no-disk` to boot with the RAM filesystem, or `--port` to change the HTTP port.

`qemu-system-i386` must be on `PATH`. The bridge does not open a browser for you.

## Tests

All of these commands were run successfully on a clean Ubuntu 24.04 checkout after `make`:

```bash
make test-unit       # host C unit tests
make test-qemu       # headless QEMU boot and shell checks
make test-ata        # ATA / MehtaFS persistence, reboot, and corruption recovery
make test-sched      # preemptive scheduler checks in QEMU
make test-abi        # ABI v1.3 contract and fuzz checks in QEMU
make test-frontend   # desktop HTTP bridge end-to-end checks
make test            # all of the above
```

Equivalent direct invocations:

```bash
python3 tests/test_qemu_boot.py
python3 tests/test_ata_persistence.py
python3 tests/test_preemptive_sched.py
python3 tests/test_abi_v11_fuzz.py --mode qemu --require-v11
python3 tests/test_frontend_e2e.py
```

`make test` is the full headless suite. Graphical `make run` and interactive browser use are separate from that suite.

## Architecture

```
Browser desktop  -->  frontend/server.py  -->  QEMU serial  -->  kernel ABI v1.3
                                                              |
VGA / COM1 shell  --------------------------------------------+
                                                              |
                     scheduler, heap, MehtaFS, AI engine, drivers
```

- `arch/x86/` — Multiboot entry, GDT/IDT, PIT, paging
- `drivers/` — VGA text, COM1 serial, PS/2 keyboard, ATA PIO
- `kernel/` — console, heap, processes, VFS/MehtaFS, AI engine, ABI, shell
- `frontend/` — HTTP bridge and browser UI
- `tests/` — host unit tests and headless QEMU / HTTP suites

More detail:

- [Architecture](docs/ARCHITECTURE.md)
- [Front-end ABI and HTTP contract](docs/FRONTEND_CONTRACT.md)

## Limitations

- Hobby kernel aimed at QEMU. It is not a daily-driver OS and has no security boundary suitable for untrusted workloads.
- 32-bit x86 only. There is no user mode, no libc userspace, and no networking stack in the kernel.
- The kernel display is 80×25 VGA text. Windows, the dock, and AI Studio exist only in the browser UI.
- The desktop talks to one kernel over a serialized serial link. Concurrent HTTP requests wait on that lock.
- MehtaFS holds at most 48 nodes. File contents are limited to 1023 bytes. Paths are short and reject `.` / `..`.
- Persistence uses primary-master ATA PIO. Without a disk, the filesystem is RAM-only and is lost on reboot.
- The AI models are tiny integer demonstrations with built-in weights. Benchmarks in the UI measure this kernel engine only; they are not comparable to host ML frameworks.
- QEMU is the supported machine. Other hypervisors and real hardware are untested.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Please run `make test` before sending changes.

## License

MIT. See [LICENSE](LICENSE). Copyright 2026 Zubin Mehta.
