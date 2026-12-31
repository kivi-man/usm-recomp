// The night of his death: who stands in the street, how they stand and where they look, and the fire (gpu/night_fire.h).
//
// The people are the game's own (crowd.cpp draws one of its 24 looks anywhere, with bones we give it), in poses made here: their
// skeleton has 21 bones, no fingers and one bone less in the back than the hero's; a frame of their own walk says how long each is.
#include "night.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "core/agent.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "gpu/night_fire.h"
#include "xdk/d3d8.h"

float LookAlong(X86Context& ctx, uint8_t* base, const float* from, const float* to);  // web_ropes.cpp
int CrowdLooks(uint8_t* base);                             // crowd.cpp
int CrowdSex(uint8_t* base, int look);                     // 1 a woman; -1 not to be had
const float* CrowdFrame(int sex, float* up);               // 22 matrices about where one stands, that far over the ground
bool CrowdDraw(X86Context& ctx, uint8_t* base, int look, const float at[16], const float* bones);

#ifdef _WIN32
namespace {

struct V3 {
    float x = 0, y = 0, z = 0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Len(V3 a) { return std::sqrt(Dot(a, a)); }
V3 Unit(V3 a, V3 other = {0, 1, 0}) {
    const float l = Len(a);
    return l > 1e-5f ? a * (1 / l) : other;
}
V3 Mix(V3 a, V3 b, float t) { return a + (b - a) * t; }
V3 Read(uint8_t* base, uint32_t at) { return {X86_MEMF32(at), X86_MEMF32(at + 4), X86_MEMF32(at + 8)}; }

#include "rig.inl"

constexpr float kPi = 3.14159265f;
constexpr int kJoints = 21;

float Chance(uint32_t seed, uint32_t what) {
    uint32_t h = seed * 2654435761u ^ (what + 1) * 2246822519u;
    h ^= h >> 15, h *= 3266489917u, h ^= h >> 13;
    return float(h & 0xFFFFFF) / 16777216.0f;
}
float Wave(uint32_t seed, float t, float speed) {  // slow, never the same twice
    const float a = Chance(seed, 50) * 6.28f;
    return 0.6f * std::sin(t * speed + a) + 0.4f * std::sin(t * speed * 1.73f + a * 2.1f);
}

enum Pose { Stands, Films, Calls, Mouth, Holds, Lowered, Shouts };  // Holds: arms about oneself. Lowered: the phone is down
constexpr Pose kCast[] = {Stands, Films, Calls, Mouth, Lowered, Shouts, Stands, Films, Holds, Stands, Mouth, Films, Stands, Holds, Stands};
constexpr int kMost = int(std::size(kCast));

struct Person {
    V3 at;          // on the ground
    float yaw = 0;  // the way the body faces
    Pose pose = Stands;
    int look = 0, sex = 0;
    uint32_t seed = 0;
    float late = 0;  // seconds after the first until the head turns
};
std::vector<Person> g_people;
bool g_night = false, g_shown = false;
V3 g_fire, g_middle, g_hero, g_ahead, g_past;  // g_past: what they see behind him
float g_t = 0, g_turned = 0;
Rig g_rig[2];
bool g_rigs = false;
float g_up = 1;
uint32_t g_scene = 0;  // the one the hero is in
gpu::night_fire::View g_view;

// slot by slot, as the game numbers them
constexpr int kParents[kJoints] = {-1, 0, 1, 2, 3, 3, 5, 6, 7, 3, 9, 10, 11, 0, 13, 14, 15, 0, 17, 18, 19};
bool Rigs() {
    if (g_rigs) return true;
    for (int sex = 0; sex < 2; sex++) {
        const float* f = CrowdFrame(sex, &g_up);
        if (!f) return false;
        Rig& g = g_rig[sex];
        g.n = kJoints;
        for (int i = 0; i < kJoints; i++, f += 16) {
            g.parent[i] = kParents[i], g.order[i] = i;
            g.r[i] = {{f[0], f[1], f[2]}, {f[4], f[5], f[6]}, {f[8], f[9], f[10]}};
            g.r[i] = {Unit(g.r[i].x), Unit(g.r[i].y), Unit(g.r[i].z)};
            g.p[i] = {f[12], f[13], f[14]};
        }
        std::fill(std::begin(g.id), std::end(g.id), -1);
        g.id[Pelvis] = 0, g.id[Spine] = 1, g.id[Spine1] = g.id[Spine2] = 2, g.id[Neck] = 3, g.id[Head] = 4;
        for (int k = 0; k < 2; k++) {
            const int side = k * (Parts - kBody);
            g.id[Clavicle + side] = 5 + k * 4, g.id[Upper + side] = 6 + k * 4, g.id[Fore + side] = 7 + k * 4, g.id[Hand + side] = 8 + k * 4;
            g.id[Thigh + side] = 13 + k * 4, g.id[Calf + side] = 14 + k * 4, g.id[Foot + side] = 15 + k * 4, g.id[Toe + side] = 16 + k * 4;
        }
        g.bake();
    }
    return g_rigs = true;
}

// the body about its own place, facing +z, the ground at y = -g_up; `to`: where the eyes go, in the same axes
struct Phone { bool there = false; V3 at, screen, up; };
void Stand(Rig& g, const Person& p, V3 to, float turned, Phone& phone) {
    g = g_rig[p.sex];
    const float t = g_t, ground = -g_up, k0 = Chance(p.seed, 1), k1 = Chance(p.seed, 2), breath = std::sin(t * (1.5f + k0) + k1 * 6);
    const float fright = turned * (0.7f + 0.6f * k1), give = Wave(p.seed, t, 0.7f);
    const Axes straight{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    // the feet: a little apart, one before the other; at the end the weight goes back
    const float legs = Len(g.t[g.of(Calf)]) + Len(g.t[g.of(Foot)]), ankle = 0.035f - g.t[g.of(Toe)].x;
    const float wide = (p.sex ? 0.115f : 0.12f) + 0.03f * k1, step = 0.05f + 0.10f * k0;
    const V3 foot[2] = {{-wide, ground, step * (k1 < 0.5f ? 1.0f : -0.3f)}, {wide, ground, step * (k1 < 0.5f ? -0.3f : 1.0f)}};
    const V3 hips{0.018f * give, ground + ankle + legs * (0.975f - 0.03f * fright), -0.02f - 0.10f * fright};
    const V3 eyes = Unit(to - (hips + V3{0, 0.62f, 0}));
    const float yaw = std::clamp(std::atan2(eyes.x, eyes.z), -1.35f, 1.35f), pitch = -std::asin(std::clamp(eyes.y, -1.0f, 1.0f));
    const Axes pelvis = straight.turned(0, 0.02f * give, yaw * 0.12f);
    const float stoop = p.pose == Holds ? 0.10f : p.pose == Mouth ? 0.07f : 0.02f;
    const Axes top = straight.turned(stoop + 0.008f * breath - 0.17f * fright, -0.015f * give, yaw * 0.36f);
    const Axes head = Level({std::sin(yaw), 0, std::cos(yaw)}).turned(std::clamp(pitch, -0.7f, 0.6f) + 0.02f * Wave(p.seed + 9, t, 1.1f), 0.05f * (k0 - 0.5f) + 0.03f * give, 0);
    const float raise = 0.02f + 0.02f * breath + 0.16f * fright;
    g.trunk(hips, pelvis, top, head, raise, raise);
    for (int k = 0; k < 2; k++) {
        const float out = k ? 1.0f : -1.0f, turn = out * (0.18f + 0.2f * k0);
        g.step(k, foot[k], {std::sin(turn), 0, std::cos(turn)}, 0, V3{out * 0.15f, 0, 1});
    }
    // the arms
    const V3 face = g.pos(Head) + head.u * 0.05f + head.f * 0.10f;
    auto arm = [&](int k, V3 wrist, V3 fingers, V3 palm, V3 elbow) {
        g.arm(k, wrist, elbow);
        if (Len(fingers) > 0) g.hand(k, fingers, palm);
        else g.relaxed(k);
    };
    auto hangs = [&](int k) {
        const float out = k ? 1.0f : -1.0f, reach = Len(g.t[g.of(Fore, k)]) + Len(g.t[g.of(Hand, k)]);
        const V3 from = g.pos(Upper, k);
        const V3 down = from + V3{0, -reach * 0.965f, 0} + top.s * (out * (0.09f + 0.02f * k1)) + top.f * (0.05f + 0.05f * k0 + 0.015f * give);
        // at the end the hands come up before the body
        const V3 up = from + V3{0, -0.20f - 0.08f * k0, 0} + top.s * (out * 0.10f) + top.f * (0.30f + 0.06f * k1);
        const float w = Smooth(fright * 1.1f) * (Chance(p.seed, 7 + uint32_t(k)) < 0.6f ? 1.0f : 0.25f);
        arm(k, Mix(down, up, w), w > 0.3f ? Unit(V3{0, 1, 0} + top.f * 0.2f) : V3{0, 0, 0}, top.f, Unit(top.s * out * 0.5f - top.f * 0.8f - top.u * 0.3f * w));
    };
    const int main = Chance(p.seed, 3) < 0.8f ? 1 : 0, other = 1 - main;
    const float mout = main ? 1.0f : -1.0f;
    switch (p.pose) {
        case Films: {  // before the face and a little to its side; it sinks when there is something else to look at
            const V3 at = g.pos(Head) + Level({std::sin(yaw * 0.7f), 0, std::cos(yaw * 0.7f)}).f * 0.40f + V3{0, 0.02f - 0.16f * fright + 0.006f * breath, 0} + top.s * (mout * 0.09f);
            const V3 back = Unit(g.pos(Head) - at), wrist = at - V3{0, 0.105f, 0} + back * 0.02f + top.s * (mout * 0.03f);
            arm(main, wrist, {-0.15f * mout, 1, 0}, Unit(top.s * -mout + back * 0.35f), Unit(top.s * mout * 0.55f - top.u));
            if (k0 < 0.45f) arm(other, wrist + top.s * (-mout * 0.10f) + V3{0, 0.01f, 0}, {0.2f * mout, 1, 0}, Unit(top.s * mout + back * 0.2f), Unit(top.s * -mout * 0.55f - top.u));
            else hangs(other);
            phone = {true, at, back, {0, 1, 0}};
            break;
        }
        case Calls: {
            const V3 ear = g.pos(Head) + head.s * (mout * 0.095f) + head.u * 0.045f + head.f * 0.02f;
            const V3 up = Unit(head.u * 0.85f - head.f * 0.5f), wrist = ear - up * 0.10f + head.s * (mout * 0.035f) + head.f * 0.03f;
            arm(main, wrist, up, head.s * -mout, Unit(top.s * mout * 0.8f - top.u * 0.7f + top.f * 0.25f));
            if (k0 < 0.6f) {
                const V3 chest = g.pos(Neck) - top.u * 0.16f + top.f * 0.17f;
                arm(other, chest - top.s * (mout * 0.05f), Unit(top.s * mout + top.u * 0.35f), top.f * -1, Unit(top.s * -mout * 0.7f - top.u));
            } else hangs(other);
            phone = {true, ear + head.s * (mout * 0.012f), head.s * -mout, up};
            break;
        }
        case Mouth:  // both hands before the mouth
            for (int k = 0; k < (k1 < 0.7f ? 2 : 1); k++) {
                const float out = k ? 1.0f : -1.0f;
                const V3 lips = face - head.u * 0.075f + head.f * 0.035f;
                arm(k, lips - head.u * (p.sex ? 0.095f : 0.125f) + top.s * (out * 0.055f) + head.f * 0.012f, Unit(head.u - top.s * (out * 0.45f)), head.f * -1, Unit(top.s * out * 0.45f - top.u));
            }
            if (k1 >= 0.7f) hangs(1);
            break;
        case Holds: {  // an arm across, the other hand at its elbow
            const V3 belly = g.pos(Neck) - top.u * 0.33f + top.f * 0.19f;
            arm(0, belly + top.s * 0.02f, Unit(top.s + top.u * 0.1f), top.f * -1, Unit(top.s * -0.8f - top.u * 0.8f));
            arm(1, belly - top.s * 0.01f + top.u * 0.07f + top.f * 0.04f, Unit(top.s * -1.0f + top.u * 0.15f), top.f * -1, Unit(top.s * 0.8f - top.u * 0.8f));
            break;
        }
        case Lowered: {  // it hangs in the hand, still lit
            hangs(other);
            const V3 from = g.pos(Upper, main);
            const float reach = Len(g.t[g.of(Fore, main)]) + Len(g.t[g.of(Hand, main)]);
            arm(main, from + V3{0, -reach * 0.93f, 0} + top.s * (mout * 0.10f) + top.f * 0.14f, Unit(V3{0, -1, 0} + top.f * 0.25f), top.s * -mout, Unit(top.s * mout * 0.4f - top.f));
            const V3 d = g.forward(main);
            phone = {true, g.pos(Hand, main) + d * 0.11f - top.s * (mout * 0.02f), Unit(top.f + top.u * 0.5f), Unit(d + top.f * 0.2f) * -1};
            break;
        }
        case Shouts: {  // an arm flies up and points past him
            hangs(other);
            const V3 from = g.pos(Upper, main), way = Unit(to - from), rest = from + V3{0, -0.52f, 0} + top.s * (mout * 0.1f) + top.f * 0.07f;
            const float w = Smooth(turned * 1.2f);
            const V3 point = from + way * 0.50f;
            if (w > 0.02f) arm(main, Mix(rest, point, w) + top.f * (0.18f * std::sin(w * kPi)), way, V3{0, -1, 0}, Unit(top.s * mout * 0.4f - top.u));
            else hangs(main);
            break;
        }
        default: hangs(0), hangs(1); break;
    }
    g.finish();
}

M3 Facing(float yaw) { return {{std::cos(yaw), 0, -std::sin(yaw)}, {0, 1, 0}, {std::sin(yaw), 0, std::cos(yaw)}}; }

void AddBox(V3 at, V3 x, V3 y, V3 z, V3 rgb, float glow) {
    if (g_view.boxes >= gpu::night_fire::kBoxes) return;
    auto& b = g_view.box[g_view.boxes++];
    b = {{at.x, at.y, at.z}, glow, {x.x, x.y, x.z}, {y.x, y.y, y.z}, {z.x, z.y, z.z}, {rgb.x, rgb.y, rgb.z}};
}
void AddLamp(V3 at, float far_off, V3 rgb, float strong) {
    if (g_view.lamps >= gpu::night_fire::kLamps) return;
    const float l[8] = {at.x, at.y, at.z, far_off, rgb.x, rgb.y, rgb.z, strong};
    std::memcpy(g_view.lamp[g_view.lamps++], l, sizeof l);
}
void AddPhone(const Phone& p, const M3& way, V3 at, bool lamp) {
    const V3 mid = at + Apply(way, p.at), out = Apply(way, p.screen), up = Unit(Off(Apply(way, p.up), out)), side = Cross(up, out);
    AddBox(mid, side * 0.027f, up * 0.055f, out * 0.007f, {0.05f, 0.05f, 0.06f}, 0);
    AddBox(mid + out * 0.0075f, side * 0.023f, up * 0.040f, out * 0.001f, {0.62f, 0.82f, 1.0f}, 1);
    if (lamp) AddBox(mid - out * 0.0075f + up * 0.040f, side * 0.007f, up * 0.007f, out * 0.001f, {1, 1, 1}, 1);  // the small light by the lens
    AddLamp(mid + out * 0.04f, 0.75f, {0.50f, 0.72f, 1.0f}, 2.6f);
}
// what is left of something, no telling of what: bent sheets and bars, black
void Wreck() {
    for (uint32_t i = 0; i < 15; i++) {
        auto c = [&](uint32_t k) { return Chance(i * 31 + 7, k) - 0.5f; };
        const float yaw = c(1) * 6.28f, tip = c(2) * 1.5f, big = i < 5 ? 1.0f : 0.45f;
        const V3 f{std::sin(yaw), 0, std::cos(yaw)}, s{f.z, 0, -f.x}, u = Rot({0, 1, 0}, f, tip), x = Rot(s, f, tip);
        const V3 at = g_fire + V3{c(3) * (i < 5 ? 2.6f : 6.5f), 0.10f + 0.35f * big * Chance(i, 4), c(5) * (i < 5 ? 2.0f : 5.0f)};
        AddBox(at, x * (big * (0.25f + 0.55f * Chance(i, 6))), u * (0.03f + 0.10f * big * Chance(i, 7)), f * (big * (0.15f + 0.6f * Chance(i, 8))), {0.10f, 0.085f, 0.08f}, 0);
    }
}

}  // namespace

bool NightPlan(X86Context& ctx, uint8_t* base, const float hero[3], const float ahead[3], int least) {
    const std::vector<Person> before = std::exchange(g_people, {});
    if (!Rigs()) return false;
    const V3 him{hero[0], hero[1], hero[2]}, a = Unit(V3{ahead[0], 0, ahead[2]}, {0, 0, 1});
    const float yaw = std::atan2(a.x, a.z);
    auto look = [&](V3 from, V3 to) {
        const float f[3] = {from.x, from.y, from.z}, t[3] = {to.x, to.y, to.z};
        return LookAlong(ctx, base, f, t);
    };
    auto ground = [&](V3 p, float& y) {  // under it, near the height he stands at
        const float d = look({p.x, him.y + 1.2f, p.z}, {p.x, him.y - 2.2f, p.z});
        y = him.y + 1.2f - d;
        return d > 0 && std::fabs(y - (him.y - 0.78f)) < 0.55f;
    };
    // two loose rows, the middle first, so that the best places go to those who do something
    static constexpr float kPlaces[][2] = {{-0.10f, 6.2f}, {0.20f, 5.8f}, {-0.42f, 5.9f}, {0.50f, 6.3f}, {0.03f, 7.6f}, {-0.27f, 7.0f}, {0.74f, 5.6f}, {-0.72f, 5.9f}, {0.34f, 7.4f},
                                           {-0.55f, 7.4f}, {1.02f, 5.5f}, {-1.02f, 5.4f}, {0.62f, 7.9f}, {-0.15f, 8.8f}, {0.22f, 8.7f}, {-0.85f, 7.3f}, {0.88f, 7.2f}, {1.28f, 5.6f}, {-1.28f, 5.6f},
                                           {-0.38f, 8.6f}, {0.45f, 9.0f}, {-0.02f, 10.0f}, {0.15f, 5.0f}, {-0.25f, 5.0f}};
    const int looks = CrowdLooks(base);
    std::vector<int> free;
    for (int i = 0; i < looks; i++)
        if (CrowdSex(base, i) >= 0) free.push_back(i);
    if (free.empty()) return false;
    for (uint32_t i = 0; i < std::size(kPlaces) && int(g_people.size()) < kMost; i++) {
        Person p;
        p.seed = i * 97 + 13;
        const float turn = yaw + kPlaces[i][0] + 0.10f * (Chance(p.seed, 20) - 0.5f), away = kPlaces[i][1] * 1.18f + 0.6f * (Chance(p.seed, 21) - 0.5f);
        const V3 way{std::sin(turn), 0, std::cos(turn)};
        p.at = him + way * away;
        if (std::any_of(g_people.begin(), g_people.end(), [&](const Person& q) { return std::hypot(q.at.x - p.at.x, q.at.z - p.at.z) < 0.85f; })) continue;
        const V3 waist{him.x, him.y - 0.1f, him.z};
        if (look(waist, waist + way * (away + 0.5f)) >= 0 || !ground(p.at, p.at.y)) continue;
        p.pose = kCast[g_people.size()];
        const int want = p.pose == Calls || p.pose == Mouth ? 1 : p.pose == Shouts ? 0 : -1;
        size_t best = free.size();
        for (size_t k = 0, from = size_t(Chance(p.seed, 24) * float(free.size())); k < free.size() && best == free.size(); k++)
            if (const size_t it = (from + k) % free.size(); want < 0 || CrowdSex(base, free[it]) == want) best = it;
        if (best == free.size()) best = 0;
        p.look = free[best], p.sex = CrowdSex(base, p.look);
        if (free.size() > 1) free.erase(free.begin() + std::ptrdiff_t(best));
        p.yaw = std::atan2(-way.x, -way.z) + 0.55f * (Chance(p.seed, 22) - 0.5f);
        p.late = 0.10f * Chance(p.seed, 23);
        g_people.push_back(p);
    }
    if (int(g_people.size()) < least) return g_people = before, false;
    // the fire: behind him, where there is most room
    float most = -1;
    for (const float off : {0.0f, 0.22f, -0.22f, 0.45f, -0.45f, 0.7f, -0.7f}) {
        const V3 way{-std::sin(yaw + off), 0, -std::cos(yaw + off)}, chest{him.x, him.y + 0.2f, him.z};
        const float d = look(chest, chest + way * 11), room = (d < 0 ? 11.0f : d) - std::fabs(off) * 1.5f;
        if (room > most) most = room, g_fire = him + way * std::clamp((d < 0 ? 11.0f : d) - 2.2f, 3.5f, 8.5f);
    }
    if (float y; ground(g_fire, y)) g_fire.y = y;
    else g_fire.y = him.y - 0.78f;
    g_middle = him, g_ahead = a;
    g_past = him - a * 6 + V3{a.z, 0, -a.x} * 4.5f + V3{0, 4.6f, 0};  // up and to a side: their heads must be seen to go
    return true;
}

void NightShow(bool night, bool people) {
    g_night = night, g_shown = people;
    if (night) gpu::night_fire::Expect(true);
}
void NightOver() { g_night = g_shown = false, g_people.clear(), g_t = g_turned = 0; }
bool NightStage() { return g_night || gpu::night_fire::Expected(); }
bool NightHides(const float at[3]) { return g_night && std::hypot(at[0] - g_middle.x, at[2] - g_middle.z) < 34; }

void NightStep(uint8_t*, const float hero[3], float seconds, float turned) { g_hero = {hero[0], hero[1], hero[2]}, g_t = seconds, g_turned = turned; }

float NightNear(const float hero[3], const float way[3]) {
    float near_by = 100;
    if (g_shown)
        for (const Person& p : g_people) {
            const V3 d{p.at.x - hero[0], 0, p.at.z - hero[2]}, w = Unit(V3{way[0], 0, way[2]}, {0, 0, 1});
            if (const float along = Dot(d, w); along > 0 && Len(d - w * along) < 0.75f) near_by = std::min(near_by, along);
        }
    return near_by;
}

void NightDraw(X86Context& ctx, uint8_t* base) {
    g_view.boxes = g_view.lamps = 0;
    if (!g_night) return;
    g_scene = X86_MEM32(0x004E5B10);  // nglCurScene: what is drawn now goes into its lists
    Wreck();
    if (!g_shown) return;
    static Rig g;
    for (const Person& p : g_people) {
        // nobody turns quite with the others: a tenth of a second for each head, once it goes
        const float w = Smooth(g_turned * 1.35f - p.late * 3);
        const V3 place = p.at + V3{0, g_up, 0}, sees = Mix(g_hero + V3{0, 0.62f, 0}, g_past, w);
        const M3 way = Facing(p.yaw);
        Phone phone;
        Stand(g, p, Inside(sees - place, way), w, phone);
        float at[16] = {way.x.x, way.x.y, way.x.z, 0, 0, 1, 0, 0, way.z.x, way.z.y, way.z.z, 0, place.x, place.y, place.z, 1}, m[(kJoints + 1) * 16];
        for (int i = 0; i <= kJoints; i++) {
            const M3 r = i < kJoints ? Times(g.r[i], way) : way;  // the last: the skeleton's own place
            const V3 q = place + (i < kJoints ? Apply(way, g.p[i]) : V3{});
            const float row[16] = {r.x.x, r.x.y, r.x.z, 0, r.y.x, r.y.y, r.y.z, 0, r.z.x, r.z.y, r.z.z, 0, q.x, q.y, q.z, 1};
            std::memcpy(m + i * 16, row, sizeof row);
        }
        CrowdDraw(ctx, base, p.look, at, m);
        if (phone.there) AddPhone(phone, way, place, p.pose == Films);
    }
}

void NightFire(uint8_t* base, uint32_t scene) {
    if (!g_night || scene != g_scene) return;
    std::memcpy(g_view.m, X86_HOST(scene + 0x190), sizeof g_view.m);  // its world to screen matrix
    g_view.at[0] = g_fire.x, g_view.at[1] = g_fire.y, g_view.at[2] = g_fire.z;
    g_view.power = 1, g_view.time = g_t + 20;
    const V3 to = Unit(V3{g_middle.x - g_fire.x, 0, g_middle.z - g_fire.z}, {0, 0, 1});
    g_view.wind[0] = to.x, g_view.wind[1] = to.z;
    d3d::Fire(g_view);
}

#else
bool NightPlan(X86Context&, uint8_t*, const float*, const float*, int) { return false; }
void NightShow(bool, bool) {}
void NightStep(uint8_t*, const float*, float, float) {}
float NightNear(const float*, const float*) { return 100; }
bool NightStage() { return false; }
void NightDraw(X86Context&, uint8_t*) {}
void NightFire(uint8_t*, uint32_t) {}
bool NightHides(const float*) { return false; }
void NightOver() {}
#endif
