// demos.h - diagnostik dan uji otomatis komponen kernel
#ifndef DEMOS_H
#define DEMOS_H
void ps_print(int include_unused);
void mem_print(void);
int  demo_threads(void);
int  demo_race(int mode, int iters);
int  demo_sync_test(void);
int  demo_deadlock(int fix);
int  demo_selftest(void);
int  demo_memtest(void);
void demo_fstest(void);
void demo_acltest(void);
#endif
