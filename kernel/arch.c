// arch.c - interupsi (IDT), PIC, timer PIT, dan penanganan error CPU
#include "arch.h"
#include "lib.h"
#include "console.h"

// Satu entri tabel interupsi (IDT)
struct idt_entry { uint16_t lo; uint16_t sel; uint8_t zero; uint8_t flags; uint16_t hi; } __attribute__((packed));
struct idt_ptr   { uint16_t limit; uint32_t base; } __attribute__((packed));

static struct idt_entry idt[256];
static struct idt_ptr idtp;
extern uint32_t isr_stub_table[48];
// Fungsi yang dipanggil untuk tiap IRQ
static irq_handler_t irq_handlers[16];

// Nama error CPU untuk pesan panic
static const char *exc_name[32] = {
    "Divide Error", "Debug", "NMI", "Breakpoint", "Overflow", "BOUND Range", "Invalid Opcode",
    "Device Not Available", "Double Fault", "Coprocessor Overrun", "Invalid TSS", "Segment Not Present",
    "Stack Fault", "General Protection Fault", "Page Fault", "Reserved", "x87 FPU Error",
    "Alignment Check", "Machine Check", "SIMD Exception", "Virtualization", "Reserved", "Reserved",
    "Reserved", "Reserved", "Reserved", "Reserved", "Reserved", "Reserved", "Reserved", "Security", "Reserved"
};

// Isi IDT dengan 48 pintu masuk interupsi
void idt_init(void) {
    for (int i = 0; i < 48; i++) {
        uint32_t a = isr_stub_table[i];
        idt[i].lo = (uint16_t)(a & 0xFFFF);
        idt[i].sel = 0x08;
        idt[i].zero = 0;
        idt[i].flags = 0x8E;
        idt[i].hi = (uint16_t)(a >> 16);
    }
    idtp.limit = sizeof(idt) - 1;
    idtp.base = (uint32_t)(uintptr_t)idt;
    __asm__ volatile("lidt %0" : : "m"(idtp));
}

// Geser nomor IRQ ke 32-47 agar tidak bentrok dengan error CPU
void pic_init(void) {
    outb(0x20, 0x11); outb(0xA0, 0x11);
    outb(0x21, 0x20); outb(0xA1, 0x28);
    outb(0x21, 0x04); outb(0xA1, 0x02);
    outb(0x21, 0x01); outb(0xA1, 0x01);
    outb(0x21, 0xFC);
    outb(0xA1, 0xFF);
}

// Atur timer agar berdetak hz kali per detik
void pit_init(uint32_t hz) {
    uint32_t div = 1193182 / hz;
    outb(0x43, 0x36);
    outb(0x40, (uint8_t)(div & 0xFF));
    outb(0x40, (uint8_t)(div >> 8));
}

// Baca detik dari RTC (CMOS). Jam RTC mengikuti waktu nyata, tidak bergantung pada interupsi timer.
int rtc_detik(void) {
    for (int i = 0; i < 1000; i++) {           // tunggu bila RTC sedang memperbarui registernya
        outb(0x70, 0x0A);
        if (!(inb(0x71) & 0x80)) break;
    }
    outb(0x70, 0x00);
    uint8_t s = inb(0x71);
    outb(0x70, 0x0B);
    uint8_t b = inb(0x71);
    if (!(b & 0x04)) s = (uint8_t)(((s >> 4) * 10) + (s & 0x0F));   // BCD ke biner
    return s < 60 ? (int)s : -1;
}

// Pasang fungsi penangan untuk satu IRQ
void irq_install(int irq, irq_handler_t h) { irq_handlers[irq] = h; }

// Hentikan sistem dengan pesan error
void panic(const char *msg) {
    __asm__ volatile("cli");
    console_setcolor(C_WHITE, C_RED);
    kprintf("\n*** KERNEL PANIC: %s ***\n", msg);
    for (;;) __asm__ volatile("hlt");
}

// Error CPU: tampilkan register lalu berhenti
static void exception_panic(regs_t *r) {
    uint32_t cr2;
    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    console_setcolor(C_WHITE, C_RED);
    kprintf("\n*** KERNEL PANIC: exception %u (%s) err=%x ***\n", r->int_no,
            r->int_no < 32 ? exc_name[r->int_no] : "?", r->err_code);
    kprintf("EIP=%p CS=%x EFLAGS=%x CR2=%p\n", (void *)r->eip, r->cs, r->eflags, (void *)cr2);
    kprintf("EAX=%x EBX=%x ECX=%x EDX=%x ESI=%x EDI=%x EBP=%x\n",
            r->eax, r->ebx, r->ecx, r->edx, r->esi, r->edi, r->ebp);
    kprintf("Sistem dihentikan.\n");
    for (;;) __asm__ volatile("cli; hlt");
}

// Pintu masuk semua interupsi (dipanggil dari isr.S)
void isr_handler(regs_t *r) {
    if (r->int_no >= 32) {
        int irq = (int)r->int_no - 32;

        // Kirim EOI sebelum handler, karena timer bisa pindah thread di tengah handler
        if (irq >= 8) outb(0xA0, 0x20);
        outb(0x20, 0x20);
        if (irq_handlers[irq]) irq_handlers[irq](r);
        return;
    }
    exception_panic(r);
}
