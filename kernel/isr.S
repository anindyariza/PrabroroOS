/* isr.S - pintu masuk interupsi dan penukar thread (switch_context) */
.code32
.section .text

/* Pintu interupsi tanpa kode error: angka 0 ditambahkan sebagai pengganti */
.macro ISR_NOERR n
isr\n:
    pushl $0
    pushl $\n
    jmp isr_common
.endm

/* Pintu interupsi yang kode errornya sudah dikirim CPU */
.macro ISR_ERR n
isr\n:
    pushl $\n
    jmp isr_common
.endm

/* Buat pintu untuk vektor 0-47 (error CPU 0-31, IRQ 32-47) */
.irp n,0,1,2,3,4,5,6,7,9,15,16,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47
    ISR_NOERR \n
.endr
.irp n,8,10,11,12,13,14,17
    ISR_ERR \n
.endr

/* Semua pintu menuju sini: simpan register, panggil isr_handler (C), lalu kembali */
isr_common:
    pusha
    cld
    pushl %esp
    call isr_handler
    addl $4, %esp
    popa
    addl $8, %esp
    iret

/* switch_context(&esp_lama, esp_baru): simpan register thread lama, ganti stack, pulihkan thread baru */
.global switch_context
switch_context:
    movl 4(%esp), %eax
    movl 8(%esp), %edx
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    movl %esp, (%eax)
    movl %edx, %esp
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret

.section .data
.align 4
/* Daftar alamat 48 pintu, dipakai arch.c untuk mengisi IDT */
.global isr_stub_table
isr_stub_table:
.irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47
    .long isr\n
.endr
