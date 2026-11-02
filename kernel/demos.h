// demos.h - skenario demo dan uji otomatis yang dipanggil dari shell
#ifndef DEMOS_H
#define DEMOS_H
void ps_print(void);
void mem_print(void);
void demo_threads(void);
void demo_race(int mode, int iters);
void demo_deadlock(int fix);
void demo_memtest(void);
void demo_fstest(void);
void demo_acltest(void);
#endif
