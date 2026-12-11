// usm-recomp test aid (USM_LOADTRACE=1): when the asynchronous pack reads are started and finished, and from where,
// to find what paces loading by frames. Off unless the variable is set.
#include <chrono>
#include <cstdlib>
#include <thread>

#include "core/log.h"
#include "cpu/x86_ops.h"

namespace {

bool On() {
    static const bool on = std::getenv("USM_LOADTRACE") != nullptr;
    return on;
}

double Ms() {
    using namespace std::chrono;
    static const auto t0 = steady_clock::now();
    return duration<double, std::milli>(steady_clock::now() - t0).count();
}

}  // namespace

// 0x0032ED90: starts an asynchronous read (ReadFileEx with the completion routine 0x0032ED70 when its 4th argument
// is 1); the caller's return address and the stack above it say who reads
X86_EXTERN_FUNC(__imp__sub_0032ED90);
X86_FUNC(sub_0032ED90) {
    if (On()) {
        uint32_t sp = ctx.esp;
        LOGI("loadtrace: %.1f ms start read obj %08X args %08X %08X %08X %08X from %08X, stack %08X %08X %08X %08X %08X %08X",
             Ms(), ctx.eax, X86_MEM32(sp + 4), X86_MEM32(sp + 8), X86_MEM32(sp + 12), X86_MEM32(sp + 16), X86_MEM32(sp),
             X86_MEM32(sp + 20), X86_MEM32(sp + 24), X86_MEM32(sp + 28), X86_MEM32(sp + 32), X86_MEM32(sp + 36),
             X86_MEM32(sp + 40));
    }
    __imp__sub_0032ED90(ctx, base);
}

// 0x0032ED70: the read's completion routine (an APC: delivered in an alertable wait of the thread that read)
X86_EXTERN_FUNC(__imp__sub_0032ED70);
X86_FUNC(sub_0032ED70) {
    if (On()) LOGI("loadtrace: %.1f ms read done, from %08X", Ms(), X86_MEM32(ctx.esp));
    __imp__sub_0032ED70(ctx, base);
}

