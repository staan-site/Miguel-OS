# Contributing to Miguel OS

Thank you for helping build Miguel OS!

## Development Setup

On Ubuntu 24.04 (or Debian equivalent):
```bash
sudo apt-get update
sudo apt-get install -y build-essential nasm grub-pc-bin grub-efi-amd64-bin grub-common xorriso mtools qemu-system-x86 ovmf python3
```

## Build & Verify

Every pull request must compile with **zero warnings** (`-Wall -Wextra -Werror`) and pass both BIOS and UEFI boot verification:

```bash
make clean && make
make test
```

## Coding Guidelines

- Freestanding C11 (`-std=gnu11 -ffreestanding -mno-red-zone -mno-sse -mno-sse2`).
- Avoid floating-point math inside the kernel and GUI apps; use integer or scaled fixed-point arithmetic.
- Keep headers in `src/include/` cleanly self-contained with `#ifndef MIGUEL_*_H` include guards.
- Log subsystem milestones to COM1 serial using `klog("[TAG] ...")`.
- Never commit generated build artifacts (`build/`, `*.iso`, `*.elf`, `*.o`).

## License

By contributing, you agree that your contributions will be licensed under the Apache License, Version 2.0.
