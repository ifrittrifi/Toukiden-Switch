#pragma once
#include <stdint.h>
#include <pthread.h>
typedef struct GHeap { uint32_t base, end, free_head, used; pthread_mutex_t lock; } GHeap;
void gheap_init(GHeap *h, uint32_t base, uint32_t size);
uint32_t gheap_malloc(GHeap *h, uint32_t size);
uint32_t gheap_memalign(GHeap *h, uint32_t align, uint32_t size);
void gheap_free(GHeap *h, uint32_t p);
uint32_t gheap_usable(GHeap *h, uint32_t p);
void gheap_each_used(GHeap *h, void (*fn)(uint32_t user, uint32_t size, void *arg), void *arg);

/* Tata letak ruang alamat guest (pilihan runtime, bukan dari Vita):
   0x81000000–0x81CF8BE8  image eboot (kode, rodata, data, bss; versi lama berakhir di 0x81C6C5E8)
   0x8F000000–0x8F0FFFFF  variabel import HLE (lihat recomp_vars.h)
   0x90000000–0xCFFFFFFF  heap utama malloc/new + blok memori kernel
   0xE0000000–0xEFFFFFFF  stack thread guest */
#define GUEST_HEAP_BASE  0x90000000u
#ifdef __SWITCH__
/* Switch: seluruh ruang guest = satu blok host [GUEST_WINDOW_BASE, GUEST_STACK_END) → heap 512 MB, stack 128 MB */
#define GUEST_WINDOW_BASE 0x80000000u
#define GUEST_HEAP_SIZE  0x20000000u
#define GUEST_STACK_BASE 0xB0000000u
#define GUEST_STACK_END  0xB8000000u
#else
#define GUEST_HEAP_SIZE  0x40000000u
#define GUEST_STACK_BASE 0xE0000000u
#define GUEST_STACK_END  0xF0000000u
#endif
extern GHeap g_heap;
