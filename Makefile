CC      := gcc
AS      := as
LD      := ld

CFLAGS  := -m32 -std=gnu11 -ffreestanding -fno-pie -fno-stack-protector -fno-builtin \
           -nostdlib -Wall -Wextra -Werror -Wframe-larger-than=1024 -O2 -Iinclude
ASFLAGS := --32
LDFLAGS := -m elf_i386 -T linker.ld -nostdlib

HOST_CFLAGS := -Wall -Wextra -Werror -O2 -DMEHTA_HOST_TEST -Iinclude

BUILD   := build
KERNEL  := $(BUILD)/mehta-os.elf
DISK    := $(BUILD)/mehta-disk.img

ASM_SRCS := arch/x86/boot.S arch/x86/isr.S
C_SRCS   := arch/x86/gdt.c arch/x86/idt.c arch/x86/pit.c arch/x86/paging.c \
            drivers/vga.c drivers/serial.c drivers/keyboard.c drivers/ata.c \
            kernel/kstring.c kernel/console.c kernel/mm.c \
            kernel/proc.c kernel/vfs.c kernel/ai.c kernel/frontend_abi.c \
            kernel/shell.c kernel/main.c

OBJS := $(patsubst %.S,$(BUILD)/%.o,$(ASM_SRCS)) \
        $(patsubst %.c,$(BUILD)/%.o,$(C_SRCS))

.PHONY: all clean test test-unit test-qemu test-ata test-sched test-abi test-frontend \
        run run-headless run-disk desktop

all: $(KERNEL)

$(BUILD)/%.o: %.S
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(KERNEL): $(OBJS) linker.ld
	@mkdir -p $(BUILD)
	$(LD) $(LDFLAGS) -o $@ $(OBJS)
	@echo "Built $(KERNEL) successfully."

$(BUILD)/test_core: tests/test_core.c kernel/kstring.c kernel/mm.c kernel/proc.c kernel/vfs.c kernel/ai.c kernel/frontend_abi.c
	@mkdir -p $(BUILD)
	$(CC) $(HOST_CFLAGS) $^ -o $@

test-unit: $(BUILD)/test_core
	./$(BUILD)/test_core

test-qemu: $(KERNEL)
	python3 tests/test_qemu_boot.py

test-ata: $(KERNEL)
	python3 tests/test_ata_persistence.py

test-sched: $(KERNEL)
	python3 tests/test_preemptive_sched.py

test-abi: $(KERNEL)
	python3 tests/test_abi_v11_fuzz.py --mode qemu --require-v11

test-frontend: $(KERNEL)
	python3 tests/test_frontend_e2e.py

test: test-unit test-qemu test-ata test-sched test-abi test-frontend

run: $(KERNEL)
	qemu-system-i386 -kernel $(KERNEL) -m 64M -name "Mehta OS v0.2.0" -serial stdio

run-headless: $(KERNEL)
	qemu-system-i386 -kernel $(KERNEL) -m 64M -nographic -no-reboot

$(DISK):
	@mkdir -p $(BUILD)
	truncate -s 1M $(DISK)

run-disk: $(KERNEL) $(DISK)
	qemu-system-i386 -kernel $(KERNEL) -drive file=$(DISK),format=raw,index=0,media=disk -m 64M -nographic -no-reboot

desktop: $(KERNEL)
	python3 frontend/server.py

clean:
	rm -rf $(BUILD)
