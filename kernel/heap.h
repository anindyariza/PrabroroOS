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
    uint32_t blocks, free_blocks;
    uint32_t allocs, frees, failed;
} heap_stats_t;

// Fungsi alokator
void  heap_init(void *base, size_t size);
void *kmalloc(size_t size);
int   kfree(void *ptr);
void  heap_get_stats(heap_stats_t *st);
int   heap_check(void);

// Hasil kfree
#define KFREE_OK       0
#define KFREE_INVALID -1
#define KFREE_DOUBLE  -2
#endif
