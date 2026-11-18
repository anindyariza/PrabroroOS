# Program yang dipakai (bisa diganti, misalnya make CC=i686-elf-gcc)
CC      ?= gcc
LD      ?= ld
AS      ?= as
OBJCOPY ?= objcopy
QEMU    ?= qemu-system-i386

# Opsi kompilasi kernel: 32-bit, tanpa libc, tanpa fitur CPU khusus
CFLAGS  = -m32 -march=i586 -std=gnu11 -O2 -Wall -Wextra -ffreestanding -fno-pie -fno-pic \
          -fno-stack-protector -fno-asynchronous-unwind-tables -fcf-protection=none \
          -mno-sse -mno-mmx -fno-tree-loop-distribute-patterns -fno-builtin -Ikernel
ASFLAGS = -m32 -march=i586 -c
# Opsi linker: pakai peta memori kernel/linker.ld
LDFLAGS = -m elf_i386 -T kernel/linker.ld -nostdlib -z noexecstack

# Daftar berkas yang dikompilasi dan hasil akhirnya
BUILD   = build
CSRC    = $(wildcard kernel/*.c)
COBJ    = $(patsubst kernel/%.c,$(BUILD)/%.o,$(CSRC))
OBJS    = $(BUILD)/entry.o $(BUILD)/isr.o $(COBJ)
IMG     = $(BUILD)/prabroro.img

# make: bangun image disk
all: $(IMG)

$(BUILD):
	mkdir -p $(BUILD)

# Kompilasi tiap berkas C dan assembly menjadi berkas objek
$(BUILD)/%.o: kernel/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: kernel/%.S | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

# Gabungkan semua objek menjadi kernel
$(BUILD)/kernel.elf: $(OBJS) kernel/linker.ld
	$(LD) $(LDFLAGS) -o $@ $(OBJS)

# Ubah kernel menjadi biner polos
$(BUILD)/kernel.bin: $(BUILD)/kernel.elf
	$(OBJCOPY) -O binary $< $@

# Rakit bootloader (512 byte); jumlah sektor kernel dihitung otomatis
$(BUILD)/boot.bin: boot/boot.S $(BUILD)/kernel.bin
	@N=$$(( ($$(stat -c%s $(BUILD)/kernel.bin) + 511) / 512 )); \
	echo "Kernel: $$N sektor"; \
	$(AS) --32 --defsym KSECTORS=$$N -o $(BUILD)/boot.o boot/boot.S && \
	$(LD) -m elf_i386 -Ttext 0x7C00 --oformat binary -o $@ $(BUILD)/boot.o
	@test $$(stat -c%s $@) -eq 512 || (echo "ERROR: boot sector harus tepat 512 byte"; exit 1)

# Tempel bootloader dan kernel menjadi satu image disk 1,44 MB
$(IMG): $(BUILD)/boot.bin $(BUILD)/kernel.bin
	dd if=/dev/zero of=$@ bs=512 count=2880 2>/dev/null
	dd if=$(BUILD)/boot.bin of=$@ conv=notrunc 2>/dev/null
	dd if=$(BUILD)/kernel.bin of=$@ bs=512 seek=1 conv=notrunc 2>/dev/null
	@echo "Image siap: $@"

# Jalankan di QEMU dengan jendela (serial ke terminal)
run: $(IMG)
	$(QEMU) -drive format=raw,file=$(IMG) -m 64 -serial stdio

# Jalankan di QEMU tanpa jendela (keluar: Ctrl+A lalu X)
run-serial: $(IMG)
	$(QEMU) -drive format=raw,file=$(IMG) -m 64 -nographic

# Jalankan di QEMU sebagai disket (jalur boot CHS)
run-floppy: $(IMG)
	$(QEMU) -fda $(IMG) -m 64 -serial stdio

# Hapus hasil build
clean:
	rm -rf $(BUILD)

.PHONY: all run run-serial run-floppy clean

# Uji unit di komputer: heap, VFS, izin, printf
test: | $(BUILD)
	gcc -DHOST_TEST -O1 -g -Wall -Wextra -Ikernel -o $(BUILD)/host_test tests/host_test.c \
	    kernel/heap.c kernel/ramfs.c kernel/vfs.c kernel/auth.c kernel/lib.c
	./$(BUILD)/host_test

.PHONY: test

# Jalankan scheduler dan demo asli sebagai program Linux 32-bit
sim: | $(BUILD)
	$(CC) -m32 -static -nostdlib -ffreestanding -fno-pie -no-pie -O2 -march=i586 -fno-builtin \
	  -fno-stack-protector -fcf-protection=none -fno-tree-loop-distribute-patterns \
	  -DSIM_USER -DSTACK_SIZE=65536 -Ikernel -o $(BUILD)/sim tests/sim.c kernel/thread.c kernel/sync.c \
	  kernel/heap.c kernel/lib.c kernel/demos.c kernel/vfs.c kernel/ramfs.c kernel/auth.c kernel/isr.S 2>/dev/null
	./$(BUILD)/sim

.PHONY: sim

# Uji scroll layar
test-console: | $(BUILD)
	gcc -DHOST_TEST -O1 -g -Wall -Wextra -fsanitize=address,undefined -Ikernel -o $(BUILD)/console_test tests/console_test.c kernel/console.c
	./$(BUILD)/console_test

.PHONY: test-console

# Uji shell dengan input otomatis
test-shell: | $(BUILD)
	$(CC) -m32 -static -nostdlib -ffreestanding -fno-pie -no-pie -O2 -march=i586 -fno-builtin \
	  -fno-stack-protector -fcf-protection=none -fno-tree-loop-distribute-patterns \
	  -DSIM_USER -DSTACK_SIZE=65536 -Ikernel -o $(BUILD)/shell_sim tests/shell_sim.c kernel/shell.c \
	  kernel/thread.c kernel/sync.c kernel/heap.c kernel/lib.c kernel/demos.c kernel/vfs.c \
	  kernel/ramfs.c kernel/auth.c kernel/taskq.c kernel/isr.S 2>/dev/null
	./$(BUILD)/shell_sim

.PHONY: test-shell

# Uji tombol PageUp, PageDown, dan panah
test-kbd: | $(BUILD)
	gcc -DHOST_TEST -Wall -Wextra -Ikernel -o $(BUILD)/kbd_test tests/kbd_test.c
	./$(BUILD)/kbd_test

.PHONY: test-kbd

# Uji tampilan boot (kmain asli + layar VGA tiruan): logo harus muat di layar 80x25
test-boot: | $(BUILD)
	gcc -DHOST_TEST -O1 -g -Wall -Wextra -Ikernel -o $(BUILD)/boot_test tests/boot_test.c kernel/kernel.c kernel/console.c kernel/lib.c
	./$(BUILD)/boot_test

.PHONY: test-boot

# Uji bootloader di QEMU: jalur disket (CHS) dan disk keras (LBA), isi memori dibandingkan byte demi byte
test-bootloader: $(IMG)
	python3 tests/bootloader_test.py

.PHONY: test-bootloader
