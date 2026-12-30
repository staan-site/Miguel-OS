# Miguel OS 1.0

An open-source, Unix-compatible 64-bit (`x86_64`) computer operating system coded in freestanding C11 with its own custom kernel (**MiguelKernel**), real hardware TCP/IP internet networking (**e1000 / RTL8139**), a live **HTTP/1.1 Web Browser**, a double-buffered graphical desktop environment (**Miguel Desktop Environment / MDE**), and a hybrid Legacy BIOS + UEFI bootable ISO.

Licensed under the [Apache License, Version 2.0](LICENSE).

---

## Highlights

- **Custom x86_64 Kernel (`MiguelKernel 1.0.0`)** — boots via GRUB2 Multiboot2 into 64-bit Long Mode with 4 GiB identity paging and multi-slot high-MMIO mapping (`vmm_map_mmio_2m`) for UEFI GOP framebuffers and PCIe 64-bit BARs.
- **Real Internet Networking (uses your actual internet)** —
  - Hardware NIC drivers: **Intel PRO/1000 (`e1000` family)** and **Realtek RTL8139** (`src/drivers/e1000.c`, `src/drivers/rtl8139.c`).
  - Complete TCP/IP stack written from scratch in C: **Ethernet II**, **ARP**, **IPv4**, **ICMP (`ping`)**, **UDP**, **DHCP client** (auto-configures IP/netmask/gateway/DNS and `/etc/resolv.conf` at boot), **DNS A-record resolver** (`/etc/hosts` + cache + compression pointers), **TCP** (RFC 793, 64 KiB RX ring, retransmissions, combined `PSH+FIN` handling), and **HTTP/1.1 client** (redirects + chunked decoding).
  - GUI **Miguel Browser** with `miguel://home`, live HTML rendering, clickable links, bookmarks, address bar, scrolling, and history.
  - CLI networking tools: `ifconfig`/`ip`, `dhcp`, `arp`, `ping`, `nslookup`, `curl [-I] [-o file]`, `wget`, `netstat`.
  - *Note*: Plain HTTP/1.1 is supported; TLS/HTTPS is planned for a future release.
- **Unix / POSIX Compatibility Layer** —
  - Full Unix FHS directory tree (`/bin`, `/sbin`, `/etc`, `/dev`, `/proc`, `/tmp`, `/usr/bin`, `/var/log`, `/home/miguel`, `/root`).
  - Dynamic virtual devices & procfs: `/dev/null`, `/dev/zero`, `/dev/urandom`, `/dev/tty`, `/proc/version`, `/proc/cpuinfo`, `/proc/meminfo`, `/proc/uptime`, `/proc/net`.
  - Unified 32-slot POSIX FD table (files, console, pipes, TCP/UDP sockets), environment variables, real RTC Unix epoch time, ELF64 binary header inspector + `#!/bin/sh` shebang script runner.
  - POSIX-numbered `int 0x80` syscalls (`read`, `write`, `open`, `close`, `stat`, `lseek`, `pipe`, `dup2`, `getpid`, `socket`, `connect`, `send`, `recv`, `uname`, `getcwd`, `chdir`, `mkdir`, `unlink`, `chmod`, `getuid`, `getgid`, `time`).
  - Upgraded Unix shell (`msh`): pipelines (`|`), redirection (`>`, `>>`, `<`), chaining (`;`, `&&`), quotes, `$VAR`/`~` expansion, `posix-test`, and standard utilities (`ls -la`, `cat`, `head`, `tail`, `grep`, `wc`, `cp`, `mv`, `rm`, `chmod`, `stat`, `find`, `env`, `export`, `unset`, `id`, `whoami`, `hostname`, `which`, `file`, `df`, `sh`).
- **Miguel Desktop Environment (MDE)** — 4 live cached wallpaper themes, Dark/Light chrome, clipped window manager with drop shadows and drag/minimize/maximize/close, taskbar with clickable `NET`/`OFF` status pill, CPU sparkline, RAM readout, RTC clock, Start Menu, and 8 built-in GUI apps.
- **8 Built-in GUI Apps** — **Terminal** (`msh`), **Browser**, **Files**, **Notes**, **Calculator**, **System Monitor**, **Paint Canvas**, and **Settings**.
- **Hybrid Bootable ISO (`miguel-os.iso`)** — boots under Legacy BIOS and UEFI (OVMF / VirtualBox / VMware / real PCs).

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
    ├── GDT / TSS / IDT / Exceptions / POSIX int 0x80 Syscalls
    ├── PMM (4 KiB bitmap) / VMM (multi-slot MMIO) / Coalescing Heap
    ├── Unix FHS RamFS + /dev + /proc + FDs + Pipes + Sockets + ELF64
    ├── Drivers: Serial, PIC, PIT (100 Hz), RTC, PCI, PS/2, FB, e1000, RTL8139
    ├── TCP/IP Stack: Eth -> ARP -> IPv4 -> ICMP / UDP / DHCP / DNS / TCP / HTTP/1.1
    └── Miguel Desktop Environment (MDE)
          └── Terminal | Browser | Files | Notes | Calc | SysMon | Paint | Settings
```

---

## Quick Start (Build & Run with Real Internet)

### 1. Install dependencies (Ubuntu / Debian)
```bash
sudo apt-get update
sudo apt-get install -y build-essential nasm grub-pc-bin grub-efi-amd64-bin grub-common xorriso mtools qemu-system-x86 ovmf python3
```

### 2. Build the bootable ISO
```bash
make clean && make iso
```

### 3. Boot in QEMU (bridged directly to your host internet!)
```bash
make run        # Legacy BIOS + e1000 user-mode internet
make run-uefi   # UEFI (OVMF) + e1000 user-mode internet
```

### 4. Run automated BIOS + UEFI + Live Internet + Unix tests
```bash
make test
```

### Using `miguel-os.iso` in VirtualBox / VMware / Real Hardware
- **VirtualBox / VMware**: Attach [miguel-os.iso](miguel-os.iso), configure `64-bit Other`, >= 256 MiB RAM, `PS/2 Mouse`, and **Intel PRO/1000 MT Desktop (`82540EM`)** in NAT or Bridged mode for real internet access.
- **USB Flash Drive**:
  ```bash
  sudo dd if=miguel-os.iso of=/dev/sdX bs=4M status=progress conv=fsync
  ```
  *(Real hardware using a supported Intel `e1000` or Realtek `RTL8139` Ethernet NIC gets DHCP internet automatically.)*

---

## Keyboard Shortcuts

| Shortcut | Action |
|---|---|
| `Ctrl+Alt+T` | Open / focus Terminal |
| `Alt+Tab` | Cycle open windows |
| `Alt+F4` | Close focused window |
| `Ctrl+L` (Browser) | Focus URL bar |
| `Ctrl+S` (Notes) | Save file to VFS |
| `Ctrl+L` (Terminal) | Clear screen |
| `Up` / `Down` | Command history (Terminal) / scroll (Browser) |

---

## Contributing & License

See [CONTRIBUTING.md](CONTRIBUTING.md) and [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md).

Miguel OS is open-source software licensed under the **Apache License, Version 2.0**. See [LICENSE](LICENSE) for details.
