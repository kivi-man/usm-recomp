// How torn Spider-Man's suit is (gpu/suit_damage.h draws it): from his health, each step of the game's time.
//
// The hero ([world +0x230]) has his damage_interface at +0x68: health +0x200, its least +0x204 and most +0x208. The
// hero's type is at [hero +0x8C] +0x420 (1 Spider-Man, 2 Venom, 3 Peter).
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

#include "core/agent.h"
#include "cpu/x86_ops.h"
#include "gpu/suit_damage.h"

#ifdef _WIN32
float MomentsSuit();  // story_moments.cpp: how torn it is now, whatever the health; under 0 as the health says
float MomentsBlood();
#else
static float MomentsSuit() { return -1; }
static float MomentsBlood() { return 0; }
#endif

namespace {

constexpr uint32_t kWorld = 0x00507490;
constexpr float kWorst = 0.12f;      // the health with the suit at its worst
constexpr float kWear = 3;           // how fast tears open and close, of the whole a second
constexpr float kRepair = 0.1f;
constexpr float kBleeding = 14;      // seconds the blood runs after the last blow

float g_level = 0, g_flow = 0, g_blood = 0, g_time = 0, g_was = 1;

void Step(float health, float step) {
    if (g_was - health > 0.004f) g_flow = 1;
    if (health - g_was > 0.5f) g_level = g_flow = g_blood = 0;  // a new start
    g_was = health;
    g_time = std::fmod(g_time + step, 1000.0f);
    const float want = std::clamp((1 - health) / (1 - kWorst), 0.0f, 1.0f);
    if (agent::On() && agent::Knob("suitdmg") != 0) return;
    g_level += std::clamp(want - g_level, -kRepair * step, kWear * step);
    g_flow = std::max(0.0f, g_flow - step / kBleeding);
    if (g_flow > 0) g_blood = std::min(1.0f, g_blood + step * 0.25f);
    if (g_level <= 0.001f) g_blood = 0;
    gpu::suit_damage::Set(g_level, g_flow, g_blood, g_time);
}

}  // namespace

// for test scripts that have to win a fight: agent knob "foehealth X" keeps everybody else's health at X of 1 or less, and
// g_foe is where the nearest of them stood lately (knob "tpfoe", far_city.cpp)
float g_foe[4] = {0, 0, 0, 1e9f};  // x y z, distance from the hero
static void TestFoe(uint8_t* base, uint32_t own, uint32_t hero) {
    if (const float most = float(agent::Knob("foehealth")); most > 0) {
        const float least = X86_MEMF32(own + 0x204), h = least + most * (X86_MEMF32(own + 0x208) - least);
        if (X86_MEMF32(own + 0x200) > h) X86_MEMF32(own + 0x200) = h;
    }
    const uint32_t body = X86_MEM32(own + 4);
    if (!body || !X86_MEM32(body + 0x14) || X86_MEM32(body + 0x68) != own) return;
    float p[3], q[3];
    std::memcpy(p, X86_HOST(X86_MEM32(body + 0x14) + 0x30), sizeof p);
    std::memcpy(q, X86_HOST(X86_MEM32(hero + 0x14) + 0x30), sizeof q);
    const float d = std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]);
    g_foe[3] += 0.05f;  // an old one goes stale
    if (d < g_foe[3]) g_foe[0] = p[0], g_foe[1] = p[1], g_foe[2] = p[2], g_foe[3] = d;
}

// peter.cpp: all but the hero who can be hurt and have bones, by their part of the game's own turn: where the head is, where it looks
struct Eyes {
    uint32_t who;
    float at[6], age;
};
static std::vector<Eyes> g_eyes;
static void NoteEyes(uint8_t* base, uint32_t own) {
    const uint32_t body = X86_MEM32(own + 4), m = body ? X86_MEM32(body + 0x14) : 0;
    if (!m || X86_MEM32(body + 0x68) != own || !X86_MEM32(body + 0x118) || X86_MEMF32(own + 0x200) <= X86_MEMF32(own + 0x204)) return;
    auto it = std::find_if(g_eyes.begin(), g_eyes.end(), [&](const Eyes& e) { return e.who == own; });
    if (it == g_eyes.end()) {
        if (g_eyes.size() > 63) return;
        g_eyes.push_back({}), it = g_eyes.end() - 1;
    }
    it->who = own, it->age = 0;
    std::memcpy(it->at, X86_HOST(m + 0x30), 12), std::memcpy(it->at + 3, X86_HOST(m + 0x20), 12);
    it->at[1] += 0.6f;
}
void OtherEyes(std::vector<float>& to) {
    for (const Eyes& e : g_eyes) to.insert(to.end(), e.at, e.at + 6);
}

X86_EXTERN_FUNC(__imp__sub_000BF420);
X86_FUNC(sub_000BF420) {  // damage_interface::frame_advance(seconds), this in ecx
    const uint32_t own = ctx.ecx;
    const float step = X86_MEMF32(ctx.esp + 4);
    __imp__sub_000BF420(ctx, base);
    const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0;
    if (hero && X86_MEM32(hero + 0x68) != own && agent::On()) TestFoe(base, own, hero);
    if (hero && X86_MEM32(hero + 0x68) != own) NoteEyes(base, own);
    if (!hero || X86_MEM32(hero + 0x68) != own) return;
    std::erase_if(g_eyes, [&](Eyes& e) { return (e.age += step) > 0.5f; });
    const uint32_t ai = X86_MEM32(hero + 0x8C);
    if (agent::On())  // agent knob "health": the hero's health, of 1
        if (static double done = 0; agent::Knob("health") != done) {
            done = agent::Knob("health");
            X86_MEMF32(own + 0x200) = X86_MEMF32(own + 0x204) + float(done) * (X86_MEMF32(own + 0x208) - X86_MEMF32(own + 0x204));
        }
    if (ai && X86_MEM32(ai + 0x420) != 1) return gpu::suit_damage::Set(0, 0, 0, 0);
    const float least = X86_MEMF32(own + 0x204), range = X86_MEMF32(own + 0x208) - least;
    if (range > 0) Step(std::clamp((X86_MEMF32(own + 0x200) - least) / range, 0.0f, 1.0f), std::clamp(step, 0.0f, 0.2f));
}

// as his health says again, at once (a moment of the story is over, perhaps because the game was paused)
void SuitDamageBack() { gpu::suit_damage::Set(g_level, g_flow, g_blood, g_time); }

// agent knobs, in the pause too: "suitdmg" 0 to 1 instead of what his health says (-1 whole), "suitflow" and "suitblood"
void SuitDamageKnobs() {
    if (const float torn = MomentsSuit(); torn >= 0) return gpu::suit_damage::Set(torn, 0, MomentsBlood(), g_time);
    if (!agent::On() || agent::Knob("suitdmg") == 0) return;
    const auto knob = [](const char* name) { return std::clamp(float(agent::Knob(name)), 0.0f, 1.0f); };
    gpu::suit_damage::Set(g_level = knob("suitdmg"), g_flow = knob("suitflow"), g_blood = knob("suitblood"), g_time);
}
