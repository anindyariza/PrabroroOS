/* linker.ld - peta memori kernel: dimuat di 0x10000, urutan kode, data, lalu bss */
ENTRY(_start)
SECTIONS
{
    /* Kernel mulai di sini; entry.S harus paling depan */
    . = 0x10000;
    .text   : { *(.text.entry) *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data   : { *(.data .data.*) }
    . = ALIGN(4);
    /* Variabel yang awalnya nol ditaruh di akhir */
    __bss_start = .;
    .bss    : { *(.bss .bss.*) *(COMMON) }
    __bss_end = .;
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) }
    /* Build gagal jika kernel menabrak stack di 0x70000 */
    ASSERT(__bss_end < 0x70000, "Kernel terlalu besar: bertabrakan dengan stack utama")
}
