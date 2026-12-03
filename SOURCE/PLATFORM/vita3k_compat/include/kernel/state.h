// kernel/state.h (compat port Senran) — ThreadState/KernelState minimal di atas runtime rekompilasi.
#pragma once
#include <kernel/types.h>
#include <mem/ptr.h>
#include <kernel/object_store.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <initializer_list>
#include <map>
#include <string>

struct MemState;
// alokasi sementara di stack guest thread yang sedang berjalan (dipakai callback memori GXM)
struct ThreadCpu {
    Address stack_alloc(uint32_t n);
    void stack_free(uint32_t n);
};
struct ThreadState {
    ThreadCpu cpu_obj;
    ThreadCpu *cpu = &cpu_obj;
    SceUID id;
    std::string name;
    Address entry = 0;
    uint32_t stack_top = 0;
    void remove() {}
    std::optional<uint32_t> call_guest(Address fn, std::initializer_list<uint32_t> args);
    uint32_t call_and_wait(Address arg);
    struct WaitTarget {};
    class HostWait {
    public:
        explicit HostWait(ThreadState &, std::optional<WaitTarget> = WaitTarget{}) {}
    };
};
using ThreadStateRef = std::shared_ptr<ThreadState>;
struct KernelState {
    ObjectStore obj_store;
    // rentang UID terpisah dari objek HLE di hle_kernel.c dan thread buatan create_thread
    std::atomic<SceUID> next_uid{ 0x60000001 };
    SceUID get_next_uid() { return next_uid++; }
    std::mutex mutex;
    std::map<SceUID, ThreadStateRef> threads;
    ThreadStateRef get_thread(SceUID id);
    ThreadStateRef create_thread(MemState &mem, const char *name, Ptr<const void> entry, int prio, int affinity, int stack_size, const void *option);
};
