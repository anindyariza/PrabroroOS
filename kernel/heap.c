// heap.c - alokator memori: first-fit, pecah blok, gabung blok bebas
#include "heap.h"
#include "arch.h"
#include "lib.h"

// Penanda blok terpakai dan bebas (juga untuk mendeteksi kerusakan)
#define MAGIC_USED 0xA110C8EDu
#define MAGIC_FREE 0xF4EEB10Cu
#define ALIGN8(x) (((x) + 7u) & ~(size_t)7u)

// Kepala di depan setiap blok memori
typedef struct block {
    uint32_t magic;
    uint32_t size;
    struct block *next, *prev;
} block_t;

#define HDR ALIGN8(sizeof(block_t))
#define MIN_PAYLOAD 16

// Blok pertama dan catatan statistik
static block_t *first;
static size_t heap_total;
static uint8_t *heap_lo, *heap_hi;
static uint32_t n_allocs, n_frees, n_failed;

// Awali heap sebagai satu blok bebas besar
void heap_init(void *base, size_t size) {
    uintptr_t raw = (uintptr_t)base;
    uintptr_t b = ALIGN8(raw);
    size_t skip = (size_t)(b - raw);
    if (!base || size <= skip + HDR) {
        first = NULL;
        heap_total = 0;
        heap_lo = heap_hi = NULL;
        n_allocs = n_frees = n_failed = 0;
        return;
    }
    size -= skip;
    size &= ~(size_t)7;
    first = (block_t *)b;
    first->magic = MAGIC_FREE;
    first->size = (uint32_t)(size - HDR);
    first->next = first->prev = NULL;
    heap_total = size;
    heap_lo = (uint8_t *)b;
    heap_hi = heap_lo + size;
    n_allocs = n_frees = n_failed = 0;
}

// Alokasi: cari blok bebas pertama yang cukup; NULL jika memori habis.
// Pada kernel satu CPU, irq_save membuat perubahan linked-list heap atomik
// terhadap preemption timer; proteksi ini menjaga metadata allocator, bukan
// menggantikan mutex untuk data payload yang dibagi antarthread.
void *kmalloc(size_t size) {
    if (size == 0) return NULL;
    uint32_t f = irq_save();
    if (!first || size > heap_total || size > (size_t)-8) {
        n_failed++;
        irq_restore(f);
        return NULL;
    }
    size = ALIGN8(size);
    for (block_t *b = first; b; b = b->next) {
        if (b->magic != MAGIC_FREE && b->magic != MAGIC_USED) { n_failed++; irq_restore(f); return NULL; }
        if (b->magic != MAGIC_FREE || b->size < size) continue;
        // Blok terlalu besar: pecah, sisanya tetap bebas
        if (b->size >= size + HDR + MIN_PAYLOAD) {
            block_t *n = (block_t *)((uint8_t *)b + HDR + size);
            n->magic = MAGIC_FREE;
            n->size = (uint32_t)(b->size - size - HDR);
            n->next = b->next;
            n->prev = b;
            if (b->next) b->next->prev = n;
            b->next = n;
            b->size = (uint32_t)size;
        }
        b->magic = MAGIC_USED;
        n_allocs++;
        irq_restore(f);
        return (uint8_t *)b + HDR;
    }
    n_failed++;
    irq_restore(f);
    return NULL;
}

// Bebaskan blok; tolak pointer tidak valid dan double free.
// Seluruh pencarian dan perubahan metadata tetap berada di critical section.
int kfree(void *ptr) {
    if (!ptr || !first || !heap_lo || !heap_hi) return KFREE_INVALID;
    uint8_t *p = ptr;
    if (p < heap_lo + HDR || p >= heap_hi || ((uintptr_t)p & 7)) return KFREE_INVALID;
    uint32_t f = irq_save();
    /* Jangan menafsirkan byte payload sebagai header. Pointer harus tepat
       menunjuk awal payload dari salah satu blok yang dikenal allocator. */
    block_t *b = NULL;
    for (block_t *cur = first; cur; cur = cur->next) {
        if ((uint8_t *)cur + HDR == p) { b = cur; break; }
        if (cur->magic != MAGIC_USED && cur->magic != MAGIC_FREE) {
            irq_restore(f);
            return KFREE_INVALID;
        }
    }
    if (!b) { irq_restore(f); return KFREE_INVALID; }
    if (b->magic == MAGIC_FREE) { irq_restore(f); return KFREE_DOUBLE; }
    if (b->magic != MAGIC_USED) { irq_restore(f); return KFREE_INVALID; }
    b->magic = MAGIC_FREE;
    n_frees++;
    // Gabung dengan blok bebas di sebelahnya agar tidak terfragmentasi
    if (b->next && b->next->magic == MAGIC_FREE) {
        block_t *n = b->next;
        b->size += (uint32_t)(HDR + n->size);
        b->next = n->next;
        if (n->next) n->next->prev = b;
        n->magic = 0;
    }
    if (b->prev && b->prev->magic == MAGIC_FREE) {
        block_t *pv = b->prev;
        pv->size += (uint32_t)(HDR + b->size);
        pv->next = b->next;
        if (b->next) b->next->prev = pv;
        b->magic = 0;
    }
    irq_restore(f);
    return KFREE_OK;
}

// Hitung statistik untuk perintah mem
void heap_get_stats(heap_stats_t *st) {
    uint32_t f = irq_save();
    memset(st, 0, sizeof(*st));
    st->total = heap_total;
    st->base = (uint32_t)(uintptr_t)heap_lo;
    for (block_t *b = first; b; b = b->next) {
        st->blocks++;
        st->overhead += HDR;
        if (b->magic == MAGIC_USED) st->used += b->size;
        else {
            st->free_blocks++;
            st->free_bytes += b->size;
            if (b->size > st->largest_free) st->largest_free = b->size;
        }
    }
    st->allocs = n_allocs; st->frees = n_frees; st->failed = n_failed;
    irq_restore(f);
}

// Ambil blok ke-index (urut alamat) untuk perintah memmap
int heap_block_at(int index, heap_block_t *out) {
    uint32_t f = irq_save();
    int i = 0;
    for (block_t *b = first; b; b = b->next, i++) {
        if (i != index) continue;
        out->addr = (uint8_t *)b + HDR;
        out->size = b->size;
        out->offset = (uint32_t)((uint8_t *)b - heap_lo);
        out->span = (uint32_t)(HDR + b->size);
        out->used = (b->magic == MAGIC_USED);
        irq_restore(f);
        return 0;
    }
    irq_restore(f);
    return -1;
}

// Periksa keutuhan semua blok (0 = baik)
int heap_check(void) {
    uint32_t f = irq_save();
    if (!first) {
        int result = heap_total == 0 ? 0 : -3;
        irq_restore(f);
        return result;
    }
    size_t sum = 0;
    block_t *prev = NULL;
    for (block_t *b = first; b; b = b->next) {
        uintptr_t addr = (uintptr_t)b;
        if (addr < (uintptr_t)heap_lo || addr + HDR > (uintptr_t)heap_hi || (addr & 7)) {
            irq_restore(f);
            return -4;
        }
        if (b->magic != MAGIC_USED && b->magic != MAGIC_FREE) {
            irq_restore(f);
            return -1;
        }
        if (b->prev != prev || (size_t)(heap_hi - (uint8_t *)b) < HDR + b->size) {
            irq_restore(f);
            return -5;
        }
        if (b->next && (uint8_t *)b + HDR + b->size != (uint8_t *)b->next) {
            irq_restore(f);
            return -2;
        }
        sum += HDR + b->size;
        if (sum > heap_total) {
            irq_restore(f);
            return -3;
        }
        prev = b;
    }
    int result = sum == heap_total ? 0 : -3;
    irq_restore(f);
    return result;
}
