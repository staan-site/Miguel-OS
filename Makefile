CC      := gcc
AS      := nasm
LD      := ld

CFLAGS  := -m64 -mcmodel=small -ffreestanding -O2 -Wall -Wextra -Werror \
           -std=gnu11 -mno-red-zone -mno-mmx -mno-sse -mno-sse2 \
           -fno-stack-protector -fno-pic -fno-pie -nostdlib -Isrc/include
ASFLAGS := -f elf64
LDFLAGS := -m elf_x86_64 -nostdlib -no-pie -z max-page-size=0x1000 -T linker.ld

BUILD_DIR := build
ISO_DIR   := $(BUILD_DIR)/isodir
KERNEL    := $(BUILD_DIR)/miguel-kernel.elf
ISO       := $(BUILD_DIR)/miguel-os.iso

ASM_SRCS := $(wildcard src/arch/x86_64/*.asm)
C_SRCS   := $(wildcard src/arch/x86_64/*.c) \
            $(wildcard src/lib/*.c) \
            $(wildcard src/mm/*.c) \
            $(wildcard src/drivers/*.c) \
            $(wildcard src/net/*.c) \
            $(wildcard src/fs/*.c) \
            $(wildcard src/kernel/*.c) \
            $(wildcard src/gfx/*.c) \
            $(wildcard src/desktop/*.c)

ASM_OBJS := $(patsubst %.asm,$(BUILD_DIR)/%.o,$(ASM_SRCS))
C_OBJS   := $(patsubst %.c,$(BUILD_DIR)/%.o,$(C_SRCS))
OBJS     := $(BUILD_DIR)/src/arch/x86_64/boot.o $(filter-out $(BUILD_DIR)/src/arch/x86_64/boot.o,$(ASM_OBJS)) $(C_OBJS)

OVMF_FW  := $(firstword $(wildcard /usr/share/ovmf/OVMF.fd /usr/share/OVMF/OVMF_CODE.fd /usr/share/OVMF/OVMF_CODE_4M.fd))

.PHONY: all kernel iso run run-uefi test clean

all: iso

$(BUILD_DIR)/%.o: %.asm
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

kernel: $(KERNEL)

$(KERNEL): $(OBJS) linker.ld
	@mkdir -p $(BUILD_DIR)
	$(LD) $(LDFLAGS) $(OBJS) -o $@
	grub-file --is-x86-multiboot2 $@
	@echo "[OK] Multiboot2 kernel built: $@"

iso: $(ISO)

$(ISO): $(KERNEL) iso/boot/grub/grub.cfg
	@rm -rf $(ISO_DIR)
	@mkdir -p $(ISO_DIR)/boot/grub
	cp $(KERNEL) $(ISO_DIR)/boot/miguel-kernel.elf
	cp iso/boot/grub/grub.cfg $(ISO_DIR)/boot/grub/grub.cfg
	grub-mkrescue -o $@ $(ISO_DIR)
	@echo "[OK] Bootable hybrid BIOS+UEFI ISO built: $@"

run: $(ISO)
	qemu-system-x86_64 -cdrom $(ISO) -m 256M -vga std -netdev user,id=net0 -device e1000,netdev=net0 -serial stdio -no-reboot

run-uefi: $(ISO)
	@test -n "$(OVMF_FW)" || (echo "OVMF firmware not found; install ovmf package." && exit 1)
	qemu-system-x86_64 -bios $(OVMF_FW) -cdrom $(ISO) -m 256M -vga std -netdev user,id=net0 -device e1000,netdev=net0 -serial stdio -no-reboot

test: $(ISO)
	python3 scripts/test_boot.py

clean:
	rm -rf $(BUILD_DIR)
