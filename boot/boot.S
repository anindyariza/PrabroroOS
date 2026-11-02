/* boot.S - bootloader 512 byte: muat kernel dari disk, masuk mode 32-bit, lompat ke kernel */
.intel_syntax noprefix
.code16
.global _start
/* BIOS memuat sektor ini di 0x7C00 (mode 16-bit) */
_start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    /* Ingat nomor disk tempat boot */
    mov byte ptr [boot_drive], dl

    mov si, offset msg_boot
    call print

    /* Baca kernel mulai sektor 1 ke alamat 0x10000 */
    mov word ptr [remaining], KSECTORS
    mov dword ptr [dap_lba], 1
    mov word ptr [dest_seg], 0x1000
/* Baca maksimal 32 sektor per putaran lewat BIOS INT 13h */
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
    /* Satu sektor = 32 paragraf: majukan alamat tujuan */
    shl cx, 5
    add word ptr [dest_seg], cx
    jmp .Lload

.Ldone:
    mov si, offset msg_ok
    call print

    /* Buka jalur A20 agar memori di atas 1 MB bisa dipakai */
    in al, 0x92
    or al, 2
    and al, 0xFE
    out 0x92, al

    cli
    /* Masuk mode protected 32-bit */
    lgdt [gdt_desc]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    /* Lompat jauh ke pm_entry sambil pindah ke kode 32-bit */
    .byte 0x66, 0xEA
    .long pm_entry
    .word 0x08

/* Gagal membaca disk: tampilkan pesan lalu berhenti */
.Lerror:
    mov si, offset msg_err
    call print
2:  hlt
    jmp 2b

/* Cetak teks (alamat di SI) lewat BIOS */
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
/* Sudah 32-bit: atur segmen dan stack, lalu lompat ke kernel */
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
/* Variabel dan paket perintah baca disk (DAP) untuk INT 13h */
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
/* GDT sementara untuk masuk mode 32-bit */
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

/* Tanda boot 0xAA55 di akhir sektor */
.org 510
.word 0xAA55
