/* entry.S - titik masuk kernel: siapkan segmen dan stack, lalu panggil kmain */
.code32
.section .text.entry, "ax"
.global _start
/* Awal kernel (dimuat di 0x10000) */
_start:
    cli
    /* Pakai tabel segmen (GDT) milik kernel */
    lgdt gdt_descriptor
    ljmp $0x08, $1f
1:
    /* Semua segmen data memakai entri 0x10 */
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    /* Stack shell berada di 0x70000-0x90000 */
    movl $0x90000, %esp
    cld
    /* Nolkan .bss karena tidak ada di berkas kernel */
    movl $__bss_start, %edi
    movl $__bss_end, %ecx
    subl %edi, %ecx
    xorl %eax, %eax
    rep stosb
    xorl %ebp, %ebp
    /* Masuk ke program C */
    call kmain
2:  cli
    hlt
    jmp 2b

.section .data
.align 8
/* GDT: kosong, kode ring 0, data ring 0 (datar 4 GB) */
gdt:
    .quad 0x0000000000000000
    .quad 0x00CF9A000000FFFF
    .quad 0x00CF92000000FFFF
gdt_descriptor:
    .word gdt_descriptor - gdt - 1
    .long gdt
