.intel_syntax noprefix
.code16
.global _start
_start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    mov byte ptr [boot_drive], dl

    mov si, offset msg_boot
    call print

    mov word ptr [remaining], KSECTORS
    mov dword ptr [dap_lba], 1
    mov word ptr [dest_seg], 0x1000
.Lload:
    mov cx, word ptr [remaining]
    test cx, cx
    jz .Ldone
    cmp cx, 32
    jbe 1f
    mov cx, 32
1:  mov word ptr [dap_count], cx
    mov word ptr [dap_off], 0
    mov ax, word ptr [dest_seg]
    mov word ptr [dap_seg], ax
    mov dl, byte ptr [boot_drive]
    mov ah, 0x42
    mov si, offset dap
    int 0x13
    jc .Lerror
    mov cx, word ptr [dap_count]
    sub word ptr [remaining], cx
    movzx eax, cx
    add dword ptr [dap_lba], eax
    shl cx, 5
    add word ptr [dest_seg], cx
    jmp .Lload

.Ldone:
    mov si, offset msg_ok
    call print

    in al, 0x92
    or al, 2
    and al, 0xFE
    out 0x92, al

    cli
    lgdt [gdt_desc]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    .byte 0x66, 0xEA
    .long pm_entry
    .word 0x08

.Lerror:
    mov si, offset msg_err
    call print
2:  hlt
    jmp 2b

print:
    lodsb
    test al, al
    jz 3f
    mov ah, 0x0E
    mov bx, 7
    int 0x10
    jmp print
3:  ret

.code32
pm_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x90000
    mov eax, 0x10000
    jmp eax

.code16
boot_drive: .byte 0
remaining:  .word 0
dest_seg:   .word 0
.align 4
dap:
    .byte 0x10, 0
dap_count:  .word 0
dap_off:    .word 0
dap_seg:    .word 0
dap_lba:    .long 0
            .long 0

.align 8
gdt:
    .quad 0x0000000000000000
    .quad 0x00CF9A000000FFFF
    .quad 0x00CF92000000FFFF
gdt_desc:
    .word gdt_desc - gdt - 1
    .long gdt

msg_boot: .asciz "PrabroroOS bootloader: memuat kernel... "
msg_ok:   .asciz "OK\r\n"
msg_err:  .asciz "GAGAL membaca disk!\r\n"

.org 510
.word 0xAA55
