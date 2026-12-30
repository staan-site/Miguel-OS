# Miguel OS 1.0

An open-source, 64-bit (`x86_64`) computer operating system coded in freestanding C11 with its own custom kernel (**MiguelKernel**), a true-color double-buffered graphical desktop environment (**Miguel Desktop Environment / MDE**), 7 built-in GUI applications, and a hybrid Legacy BIOS + UEFI bootable ISO.

Licensed under the [Apache License, Version 2.0](LICENSE).

---

## Highlights

- **Custom x86_64 Kernel (`MiguelKernel 1.0.0`)** — boots via GRUB2 Multiboot2 into 64-bit Long Mode with 4 GiB identity paging and dynamic high-MMIO mapping for UEFI GOP framebuffers.
- **Core OS Architecture** — 64-bit GDT/TSS, 256-entry IDT, exception panic screen, 8259A PIC (with spurious IRQ handling), 100 Hz PIT timer, CMOS RTC, CPUID detection, PCI bus 0 enumeration, COM1 serial logging, and ACPI/PS2 power control.
- **Memory Management** — 4 KiB physical frame bitmap allocator (`PMM`), 2 MiB MMIO mapper (`VMM`), and a doubly-linked coalescing kernel heap (`kmalloc`/`kcalloc`/`krealloc`/`kfree`).
- **Cooperative Multitasking & Syscalls** — real stack-switched kernel threads (`kernel/idle`, `mde/compositor`, `sys/telemetry`, `sys/vfsd`) plus `int 0x80` syscall dispatch.
- **In-Memory Virtual File System (RamFS)** — full path normalization (`/`, `.`, `..`), directories, dynamic files, and pre-populated system documentation.
- **Miguel Desktop Environment (MDE)** — cached true-color wallpaper themes (`Midnight Ocean`, `Aurora Emerald`, `Crimson Sunset`, `Graphite Pro`), Dark/Light chrome, clipped window manager with drop shadows and drag/minimize/maximize/close, taskbar with live RAM & CPU sparkline & RTC clock, Start Menu, desktop icons, and keyboard shortcuts.
- **7 Built-in GUI Apps** — **Terminal** (`msh`, 20+ commands), **Files**, **Notes**, **Calculator** (fixed-point, zero SSE/FPU), **System Monitor**, **Paint Canvas**, and **Settings**.
- **Hybrid Bootable ISO (`build/miguel-os.iso`)** — boots under both Legacy BIOS and UEFI (OVMF / real PCs / VirtualBox / VMware / QEMU).

---

## Architecture

```
GRUB2 Multiboot2 (BIOS El Torito / UEFI)
            │
            ▼
  src/arch/x86_64/boot.asm  ──► 4 GiB identity map + PAE + Long Mode
            │
            ▼
  MiguelKernel (src/kernel/main.c)
    ├── GDT / TSS / IDT / Exceptions / int 0x80 Syscalls
    ├── PMM (4 KiB bitmap) / VMM (>4 GiB MMIO) / Coalescing Heap
    ├── Drivers: Serial, PIC, PIT (100 Hz), RTC, PCI, PS/2 Kbd & Mouse, FB
    ├── RamFS VFS + Cooperative Kernel Tasks (switch.asm)
    └── Miguel Desktop Environment (MDE)
          ├── Clipped 2D Graphics Engine + 8x16 Font
          ├── Window Manager, Taskbar, Themes, Start Menu
          └── Apps: Terminal | Files | Notes | Calc | SysMon | Paint | Settings
```

---

## Quick Start (Build & Run on Ubuntu / Debian)

### 1. Install dependencies
```bash
sudo apt-get update
sudo apt-get install -y build-essential nasm grub-pc-bin grub-efi-amd64-bin grub-common xorriso mtools qemu-system-x86 ovmf python3
```

### 2. Build the bootable ISO
```bash
make
```
This compiles `build/miguel-kernel.elf`, verifies its Multiboot2 header via `grub-file`, and packages the hybrid BIOS + UEFI bootable image at `build/miguel-os.iso`.

### 3. Run in QEMU
```bash
make run        # Boot via Legacy BIOS
make run-uefi   # Boot via UEFI (OVMF)
```

### 4. Run automated boot & verification tests
```bash
make test
```

### Using `build/miguel-os.iso` on Real Hardware or VMs
- **VirtualBox / VMware**: Attach `build/miguel-os.iso` as an optical CD/DVD image and enable `PS/2 Mouse` + `64-bit Other` guest OS with >= 256 MiB RAM.
- **USB Flash Drive**: Write the hybrid ISO directly (replace `/dev/sdX` carefully):
  ```bash
  sudo dd if=build/miguel-os.iso of=/dev/sdX bs=4M status=progress conv=fsync
  ```

---

## Keyboard Shortcuts

| Shortcut | Action |
|---|---|
| `Ctrl+Alt+T` | Open / focus Terminal |
| `Alt+Tab` | Cycle open windows |
| `Alt+F4` | Close focused window |
| `Ctrl+S` (Notes) | Save file to RamFS |
| `Ctrl+L` (Terminal) | Clear screen |
| `Up` / `Down` (Terminal) | Navigate command history |

---

## Repository Structure

```
src/arch/x86_64/   Bootstrap, GDT/TSS, IDT/ISR, context switch, CPUID, power
src/drivers/       COM1 serial, PIC, PIT, RTC, PCI, PS/2 kbd/mouse, framebuffer
src/mm/            Physical bitmap PMM, high-MMIO VMM, coalescing heap
src/fs/            Tree-based RamFS virtual filesystem
src/kernel/        kernel_main, cooperative task scheduler, int 0x80 syscalls
src/gfx/           Clipped 2D graphics primitives, vector icons, 8x16 font
src/desktop/       MDE compositor, window manager, and 7 built-in GUI apps
src/lib/           Freestanding string, memory, and snprintf runtime
src/include/       Kernel and subsystem headers
iso/boot/grub/     GRUB2 Multiboot2 menu configuration
scripts/           Automated QEMU BIOS/UEFI boot test harness
```

---

## Contributing & License

Contributions are welcome! Please read [CONTRIBUTING.md](CONTRIBUTING.md) and our [Code of Conduct](CODE_OF_CONDUCT.md).

Miguel OS is open-source software licensed under the **Apache License, Version 2.0**. See [LICENSE](LICENSE) for details.
