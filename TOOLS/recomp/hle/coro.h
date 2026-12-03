/* coro.h — perpindahan konteks host untuk fiber: ucontext (Linux) atau coro_aarch64.S (Switch). */
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef __SWITCH__
#include <malloc.h>
#include <string.h>
#define CORO_STACK (1u << 20)
typedef struct { uint64_t reg[21]; void *stack; } coro_ctx;   /* [10]=x29 [11]=x30 [12]=sp */
void coro_switch(coro_ctx *from, coro_ctx *to);
static inline void coro_make(coro_ctx *c, void (*fn)(void)) {
    uint8_t *stk = memalign(16, CORO_STACK);
    if (!stk) { fprintf(stderr, "fiber: memori stack habis\n"); abort(); }
    memset(c, 0, sizeof *c);
    c->stack = stk;
    c->reg[11] = (uint64_t)(uintptr_t)fn;
    c->reg[12] = (uint64_t)(uintptr_t)(stk + CORO_STACK);
}
static inline void coro_free(coro_ctx *c) { free(c->stack); }
#else
#include <ucontext.h>
#include <sys/mman.h>
#define CORO_STACK (8u << 20)
typedef ucontext_t coro_ctx;
static inline void coro_switch(coro_ctx *from, coro_ctx *to) { swapcontext(from, to); }
static inline void coro_make(coro_ctx *c, void (*fn)(void)) {
    getcontext(c);
    void *stk = mmap(NULL, CORO_STACK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    c->uc_stack.ss_sp = stk; c->uc_stack.ss_size = CORO_STACK; c->uc_link = NULL;
    makecontext(c, fn, 0);
}
static inline void coro_free(coro_ctx *c) { munmap(c->uc_stack.ss_sp, CORO_STACK); }
#endif
