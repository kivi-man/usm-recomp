// The queues of the city's lanes: 64 of 0x5C bytes at 0x00518908, each how many (+0, 16 bits), 20 entities' handles (+4), the
// lane (+0x54), 1 a lane or 2 a crossing (+0x58, 16 bits). The game puts a car in without looking whether that is possible:
//  - traffic::pass_car_in_front puts the one that overtakes at the place of the one it overtakes (traffic +0x170). That is -1
//    when that one is in no queue, and then its handle goes over how many there are;
//  - the 21st goes over the lane, the 23rd over how many the next queue has.
// The next one taken out of such a queue moves everything behind it up by a word, tens of thousands of words long, right
// through the game's variables. It fell at the first of them that mattered, the C library's table of what to do at the end
// (0x00522E10, which became the 1 after it). With 30 cars that was rare; there are 50 now (crowd.cpp).
#include "core/agent.h"
#include "core/log.h"
#include "cpu/x86_ops.h"

X86_EXTERN_FUNC(__imp__sub_00190A40);
X86_EXTERN_FUNC(__imp__sub_00190AB0);
X86_EXTERN_FUNC(__imp__sub_00190B30);

namespace {
constexpr uint32_t kPlaces = 20;
bool Off() { return agent::On() && agent::Knob("noqueuefix") > 0; }
void Say(const char* what, int32_t place, uint32_t cars) {
    static int said = 0;
    if (said++ < 50) LOGW("traffic: %s, place %d of %u", what, place, cars);
}
}  // namespace

X86_FUNC(sub_00190A40) {  // the queue in edi (the entity): at its end. Gives its place, -1 for one that cannot be in it
    if (X86_MEM16(ctx.edi) >= kPlaces && !Off()) {
        Say("a lane's queue is full", int32_t(X86_MEM16(ctx.edi)), X86_MEM16(ctx.edi));
        ctx.eax = ~0u;
        ctx.esp += 8;
        return;
    }
    __imp__sub_00190A40(ctx, base);
}

X86_FUNC(sub_00190B30) {  // the queue in ebx (the entity, its place): before those from there on
    const uint32_t cars = X86_MEM16(ctx.ebx);
    const int32_t place = int32_t(X86_MEM32(ctx.esp + 8));
    if (Off() || (cars < kPlaces && place >= 0 && place <= int32_t(cars))) return __imp__sub_00190B30(ctx, base);
    Say("a car goes where no place is", place, cars);
    if (cars >= kPlaces) {
        ctx.eax = ~0u;
        ctx.esp += 12;
        return;
    }
    // the one it goes before is not there: behind all that are
    X86_MEM32(ctx.esp + 8) = cars;
    __imp__sub_00190B30(ctx, base);
    const uint32_t eax = ctx.eax;
    ctx.esp -= 4;
    X86_MEM32(ctx.esp) = 0;
    __imp__sub_00190AB0(ctx, base);  // tells each its place
    ctx.eax = eax;
}

// agent knob "queuetest", each new value, from frame to frame: 1 the last car of the first queue is put in again at place -1, as
// an overtaking does it, and taken out; 2 thirty times at the end. With "noqueuefix 1" as the game does it
X86_EXTERN_FUNC(__imp__sub_00190C10);
void QueueTest(X86Context& ctx, uint8_t* base) {
    static double done = 0;
    if (!agent::On() || agent::Knob("queuetest") == done) return;
    done = agent::Knob("queuetest");
    const int what = int(done) % 10;
    if (!what) return;
    for (uint32_t q = 0x00518908; q < 0x0051A008; q += 0x5C) {
        const uint32_t cars = X86_MEM16(q);
        if (X86_MEM16(q + 0x58) != 1 || !cars || cars > kPlaces) continue;
        const uint32_t car = X86_MEM32(q + 4 * cars), next = X86_MEM16(q + 0x5C), lane = X86_MEM32(q + 0x54);
        const X86Context kept = ctx;
        const auto call = [&](auto f, uint32_t a, uint32_t b) {
            ctx.esp = ((kept.esp - 0x100) & ~15u) - 4;
            X86_MEM32(ctx.esp) = 0, X86_MEM32(ctx.esp + 4) = a, X86_MEM32(ctx.esp + 8) = b;
            ctx.edi = ctx.ebx = q;
            f(ctx, base);
        };
        for (int i = 0; i < (what == 1 ? 1 : 30); i++)
            if (what == 1) call(sub_00190B30, car, ~0u);
            else call(sub_00190A40, car, 0);
        agent::Out("queue %u: %u cars, then %u, the next one's %u then %u, lane %X then %X", (q - 0x00518908) / 0x5C, cars, X86_MEM16(q), next, X86_MEM16(q + 0x5C), lane, X86_MEM32(q + 0x54));
        call(__imp__sub_00190C10, car, 0);
        agent::Out("queue: %u left, the table at the end %X, the mark %X", X86_MEM16(q), X86_MEM32(0x00522E10), X86_MEM32(0x00520AC0));
        ctx = kept;
        return;
    }
    agent::Out("queue: none in use");
}
