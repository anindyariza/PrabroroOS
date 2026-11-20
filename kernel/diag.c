// diag.c - tampilan diagnostik: tabel thread (ps) dan statistik heap (mem)
#include "diag.h"
#include "thread.h"
#include "sync.h"
#include "heap.h"
#include "vfs.h"
#include "auth.h"
#include "lib.h"
#include "console.h"
#include "arch.h"

// Tabel thread (perintah ps). Ini adalah snapshot saat ini, bukan riwayat trace.
void ps_print(int include_unused) {
    uint32_t flags = irq_save();
    kprintf("Snapshot thread @ tick %u | trace %s\n", get_ticks(),
            sched_get_trace() ? "ON" : "OFF");
    kprintf("SLOT TID  NAMA         STATUS      AKTIF CPU(ms) MENUNGGU / SUMBER DAYA\n");
    kprintf("     (ID)                                     (1ms/tick)\n");
    for (int i = 0; i < MAX_THREADS; i++) {
        thread_t *t = thread_at(i);
        if (t->state == TS_UNUSED && !include_unused) continue;
        const char *active = t->state == TS_UNUSED ? "OFF" :
                             t->state == TS_TERMINATED ? "OFF" : "ON";
        if (t->state == TS_UNUSED) {
            kprintf("%-4d %-4s %-12s %-11s %-5s %-8s %s\n",
                    i, "-", "-", tstate_name(t->state), active, "-", "slot kosong");
            continue;
        }
        kprintf("%-4d %-4d %-12s %-11s %-5s %-8u ",
                i, t->tid, t->name, tstate_name(t->state), active, t->cpu_ticks);
        if (t->state == TS_WAITING) {
            switch (t->wait_kind) {
            case WAIT_SLEEP:
                kprintf("sleep sampai tick %u", t->wake_tick);
                break;
            case WAIT_JOIN: {
                thread_t *target = (thread_t *)t->wait_obj;
                kprintf("join T%d", target ? target->tid : -1);
                break;
            }
            case WAIT_MUTEX: {
                mutex_t *m = (mutex_t *)t->wait_obj;
                if (m) kprintf("mutex '%s' (owner T%d)", m->name,
                               m->owner ? m->owner->tid : -1);
                else kprintf("mutex (objek tidak valid)");
                break;
            }
            case WAIT_SEM: {
                semaphore_t *sem = (semaphore_t *)t->wait_obj;
                if (sem) kprintf("semaphore '%s' (count=%d)", sem->name, sem->count);
                else kprintf("semaphore (objek tidak valid)");
                break;
            }
            default:
                kprintf("menunggu (alasan tidak diketahui)");
                break;
            }
        } else if (t->state == TS_TERMINATED) {
            kprintf("exit=%d, stack %s", t->exit_code,
                    t->stack ? "belum bebas" : "bebas");
        } else if (t->state == TS_READY) {
            kprintf("siap di antrean scheduler");
        } else if (t->state == TS_RUNNING) {
            kprintf("sedang memakai CPU");
        } else {
            kprintf("belum dijadwalkan");
        }
        kprintf("\n");
    }
    irq_restore(flags);
}

// Statistik heap (perintah mem)
void mem_print(void) {
    heap_stats_t s;
    heap_get_stats(&s);
    kprintf("Heap kernel      : %u KB total\n", (uint32_t)(s.total / 1024));
    kprintf("  Terpakai       : %u byte (%u%%) dalam %u blok\n", (uint32_t)s.used,
            (uint32_t)(s.total ? (s.used * 100) / s.total : 0), s.blocks - s.free_blocks);
    kprintf("  Tersedia       : %u byte dalam %u blok bebas\n", (uint32_t)s.free_bytes, s.free_blocks);
    kprintf("  Blok bebas maks: %u byte\n", (uint32_t)s.largest_free);
    kprintf("  Overhead header: %u byte\n", (uint32_t)s.overhead);
    kprintf("  Statistik      : alokasi=%u, free=%u, gagal(OOM)=%u, integritas=%s\n",
            s.allocs, s.frees, s.failed, heap_check() == 0 ? "OK" : "RUSAK");
}
