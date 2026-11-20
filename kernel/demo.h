// demo.h - skenario demo race condition dan deadlock terpisah
#ifndef DEMO_H
#define DEMO_H
#include <stdint.h>
void demo_race(int pakai_kunci, uint32_t n);
void demo_deadlock(int fix);
#endif
