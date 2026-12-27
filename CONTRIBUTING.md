# Contributing

Mehta OS is a hobby kernel. Small, focused changes are easier to review than broad rewrites.

## Setup

Install the packages listed in the README, then:

```bash
make
make test
```

`make test` builds the kernel, runs the host unit tests, and runs the headless QEMU and desktop-bridge suites.

## Guidelines

- Keep the kernel freestanding: no host libc in kernel objects.
- If you change the serial ABI, update `docs/FRONTEND_CONTRACT.md` and the tests that cover that command.
- If you change boot, persistence, scheduling, or the desktop bridge, update `docs/ARCHITECTURE.md` and the README where the user-facing commands change.
- Do not commit `build/`, disk images, or Python cache files.
- Describe what you tested. Headless `make test` is the expected check; graphical QEMU and the browser UI need a display.

## Pull requests

Open a pull request against `main`. Include the commands you ran and any QEMU or browser checks that `make test` does not cover.
