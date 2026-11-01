CC      ?= gcc
LD      ?= ld
AS      ?= as
OBJCOPY ?= objcopy
QEMU    ?= qemu-system-i386

CFLAGS  = -m32 -march=i586 -std=gnu11 -O2 -Wall -Wextra -ffreestanding -fno-pie -fno-pic \
          -fno-stack-protector -fno-asynchronous-unwind-tables -fcf-protection=none \
          -mno-sse -mno-mmx -fno-tree-loop-distribute-patterns -fno-builtin -Ikernel
ASFLAGS = -m32 -march=i586 -c
LDFLAGS = -m elf_i386 -T kernel/linker.ld -nostdlib -z noexecstack

BUILD   = build
CSRC    = $(wildcard kernel/*.c)
COBJ    = $(patsubst kernel/%.c,$(BUILD)/%.o,$(CSRC))
OBJS    = $(BUILD)/entry.o $(BUILD)/isr.o $(COBJ)
IMG     = $(BUILD)/prabroro.img

all: $(IMG)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: kernel/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: kernel/%.S | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/kernel.elf: $(OBJS) kernel/linker.ld
	$(LD) $(LDFLAGS) -o $@ $(OBJS)

$(BUILD)/kernel.bin: $(BUILD)/kernel.elf
	$(OBJCOPY) -O binary $< $@

$(BUILD)/boot.bin: boot/boot.S $(BUILD)/kernel.bin
	@N=$$(( ($$(stat -c%s $(BUILD)/kernel.bin) + 511) / 512 )); \
	echo "Kernel: $$N sektor"; \
	$(AS) --32 --defsym KSECTORS=$$N -o $(BUILD)/boot.o boot/boot.S && \
	$(LD) -m elf_i386 -Ttext 0x7C00 --oformat binary -o $@ $(BUILD)/boot.o
	@test $$(stat -c%s $@) -eq 512 || (echo "ERROR: boot sector harus tepat 512 byte"; exit 1)

$(IMG): $(BUILD)/boot.bin $(BUILD)/kernel.bin
	dd if=/dev/zero of=$@ bs=512 count=2880 2>/dev/null
	dd if=$(BUILD)/boot.bin of=$@ conv=notrunc 2>/dev/null
	dd if=$(BUILD)/kernel.bin of=$@ bs=512 seek=1 conv=notrunc 2>/dev/null
	@echo "Image siap: $@"

run: $(IMG)
	$(QEMU) -drive format=raw,file=$(IMG) -m 64 -serial stdio

run-serial: $(IMG)
	$(QEMU) -drive format=raw,file=$(IMG) -m 64 -nographic

clean:
	rm -rf $(BUILD)

.PHONY: all run run-serial clean

test:
	gcc -DHOST_TEST -O1 -g -Wall -Wextra -Ikernel -o $(BUILD)/host_test tests/host_test.c \
	    kernel/heap.c kernel/ramfs.c kernel/vfs.c kernel/auth.c kernel/lib.c
	./$(BUILD)/host_test

.PHONY: test

sim:
	$(CC) -m32 -static -nostdlib -ffreestanding -fno-pie -no-pie -O2 -march=i586 -fno-builtin \
	  -fno-stack-protector -fcf-protection=none -fno-tree-loop-distribute-patterns \
	  -DSIM_USER -DSTACK_SIZE=65536 -Ikernel -o $(BUILD)/sim tests/sim.c kernel/thread.c kernel/sync.c \
	  kernel/heap.c kernel/lib.c kernel/demos.c kernel/vfs.c kernel/ramfs.c kernel/auth.c kernel/isr.S 2>/dev/null
	./$(BUILD)/sim

.PHONY: sim

# Uji scrollback konsol (console.c asli + layar VGA palsu)
test-console:
	gcc -DHOST_TEST -O1 -g -Wall -Wextra -fsanitize=address,undefined -Ikernel -o $(BUILD)/console_test tests/console_test.c kernel/console.c
	./$(BUILD)/console_test

.PHONY: test-console

# Uji end-to-end shell asli (input dari skrip)
test-shell:
	$(CC) -m32 -static -nostdlib -ffreestanding -fno-pie -no-pie -O2 -march=i586 -fno-builtin \
	  -fno-stack-protector -fcf-protection=none -fno-tree-loop-distribute-patterns \
	  -DSIM_USER -DSTACK_SIZE=65536 -Ikernel -o $(BUILD)/shell_sim tests/shell_sim.c kernel/shell.c \
	  kernel/thread.c kernel/sync.c kernel/heap.c kernel/lib.c kernel/demos.c kernel/vfs.c \
	  kernel/ramfs.c kernel/auth.c kernel/isr.S 2>/dev/null
	./$(BUILD)/shell_sim

.PHONY: test-shell

# Uji jalur tombol scroll (handler keyboard asli)
test-kbd:
	gcc -DHOST_TEST -Wall -Wextra -Ikernel -o $(BUILD)/kbd_test tests/kbd_test.c
	./$(BUILD)/kbd_test

.PHONY: test-kbd
