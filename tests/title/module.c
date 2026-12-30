// SPDX-License-Identifier: MIT
// Relocatable module: exports a function and a variable, imports one function.
#include <stdint.h>
extern uint32_t _sys_strlen(const char *);
uint32_t module_counter;
static uint64_t base;
static uint32_t ten(void) { return 10; }
static uint32_t twenty(void) { return 20; }
static uint32_t (*const functions[])(void)={ten,twenty};
static const char *const names[]={"PS3","NX2","ABC"};
int start_body(uint32_t args,const uint32_t *argp) {
    module_counter=args+(argp?*argp:0)+1;
    for (unsigned i=0;i<2;i++) base+=functions[i]();
    return 0;
}
int stop_body(void) { return 7; }
uint64_t mix_body(uint64_t a,uint64_t b) {
    uint64_t n=base;
    for (unsigned i=0;i<3;i++) n+=_sys_strlen(names[i]);
    return a+b+n;
}
