// heap.h - alokator memori dinamis
#ifndef HEAP_H
#define HEAP_H
#include <stddef.h>
#include <stdint.h>

// Angka statistik untuk perintah mem
typedef struct {
    size_t   total;
    size_t   used;
    size_t   free_bytes;
    size_t   overhead;
    size_t   largest_free;
    uint32_t base;           // alamat awal heap
    uint32_t blocks, free_blocks;
    uint32_t allocs, frees, failed;
} heap_stats_t;

// Fungsi alokator
// Info satu blok untuk perintah memmap
typedef struct {
    void    *addr;           // alamat data (setelah header)
    uint32_t size;           // ukuran data
    uint32_t offset;         // letak awal blok (termasuk header) dari awal heap
    uint32_t span;           // ukuran blok termasuk header
    int      used;           // 1 = terpakai, 0 = bebas
} heap_block_t;

void  heap_init(void *base, size_t size);
void *kmalloc(size_t size);
int   kfree(void *ptr);
void  heap_get_stats(heap_stats_t *st);
int   heap_block_at(int index, heap_block_t *out);   // 0 = ada, -1 = habis
int   heap_check(void);

// Hasil kfree
#define KFREE_OK       0
#define KFREE_INVALID -1
#define KFREE_DOUBLE  -2
#endif
