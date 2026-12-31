// The city's cars and people (traffic.cpp, ped_spawner.cpp, spawner.cpp).
//
// The game has 30 cars. It takes one away when it is 99 m from the player, or nearer when it is behind the player's
// back (not the camera's), and puts it on some lane 40 to 90 m away: on the screen they came and went. Here the whole
// city has cars (far_traffic.h), drawn with the far city. A car the game takes away becomes one of those where it
// stands, with the same looks; the game gets no cars of its own choice, but the nearest of those, where it drives.
#include <vector>
#include <chrono>
#include <algorithm>
#include <array>
#include <map>
#include <fstream>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <unordered_map>

#include "core/agent.h"
#include "cpu/x86_ops.h"
#include "core/log.h"
#include "far_traffic.h"

float FrameSeconds();  // frame_wait.cpp
#include "night.h"
bool MomentsNight();   // story_moments.cpp: the street stands still
#ifndef _WIN32
bool MomentsNight() { return false; }
#endif

namespace {

constexpr uint32_t kCars = 0x0051C210;   // vector<traffic*>: begin, end
constexpr uint32_t kPeds = 0x0051C234;   // vector<ped_spawner*>
constexpr uint32_t kWorld = 0x00507490;  // g_world_ptr
constexpr uint32_t kHandles = 0x00501730;

using far_traffic::Vec;

Vec Read(uint8_t* base, uint32_t at) {
    Vec v;
    std::memcpy(&v, X86_HOST(at), sizeof v);
    return v;
}

// an entity handle's entity, 0 when it is gone
uint32_t Entity(uint8_t* base, uint32_t handle) {
    const uint32_t i = handle & 0x3FFF, table = X86_MEM32(kHandles);
    if (!handle || i >= 0x2800 || !table || X86_MEM32(table + i * 8 + 4) != handle) return 0;
    return X86_MEM32(table + i * 8);
}

Vec Place(uint8_t* base, uint32_t entity) { return Read(base, X86_MEM32(entity + 0x14) + 0x30); }

float Away(uint8_t* base, const Vec& p) {
    const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0;
    if (!hero) return 0;
    const Vec h = Place(base, hero);
    return std::hypot(p.x - h.x, p.z - h.z);
}

uint32_t Car(uint8_t* base, uint32_t car) { return Entity(base, X86_MEM32(car + 0x60)); }
uint32_t Ped(uint8_t* base, uint32_t ped) { return Entity(base, X86_MEM32(ped + 0x3C)); }

// "crowddump": the city's roads (terrain +0x6C) into agent/roads.bin, and what the cars and people near are drawn with
bool g_parts = false;
void Dump(uint8_t* base) {
    static double done = 0;
    if (agent::Knob("crowddump") == done) return;
    done = agent::Knob("crowddump");
    g_parts = true;
    const uint32_t world = X86_MEM32(kWorld), terrain = X86_MEM32(world + 0x1AC), g = X86_MEM32(terrain + 0x6C);
    agent::Out("roads at %08X", g);
    if (!g) return;
    uint32_t w[10];
    std::memcpy(w, X86_HOST(g), sizeof w);
    agent::Out("roads: %X %X %X %X %X %X %X %X %X %X", w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9]);
    FILE* f = std::fopen("dist-test/agent/roads.bin", "wb");
    if (!f) f = std::fopen("agent/roads.bin", "wb");
    if (!f) return agent::Out("roads: no file");
    std::fwrite(X86_HOST(g), 1, 0x200000, f);
    std::fclose(f);
}

// one line for each mesh put in a scene within 4 m of a car or person, once for each look
void Parts(uint8_t* base, uint32_t mesh, uint32_t m, uint32_t params) {
    if (params && X86_MEM32(params) & 4) {
        static std::set<uint32_t> skins;
        if (skins.size() < 200 && skins.insert(X86_MEM32(mesh)).second) {
            const uint32_t n = X86_MEM32(params + 4), at = X86_MEM32(params + 8);
            const Vec p = Read(base, m + 48), q = at ? Read(base, at + 48) : p;
            agent::Out("skin mesh %08X flags %X bones %d at %.1f %.1f %.1f, bone 0 %.1f %.1f %.1f lods %d away %.1f", X86_MEM32(mesh), X86_MEM32(params), n, p.x, p.y, p.z, q.x, q.y, q.z,
                       X86_MEM32(mesh + 0x18), Away(base, p));
        }
    }
    // the bones of the people near, with every picture
    if (params && X86_MEM32(params) & 4 && X86_MEM32(params + 4) == 21) {
        static FILE* f = std::fopen("agent/poses.bin", "wb");
        static int n = 0;
        if (f && n++ < 6000) {
            uint32_t who = 0, frame = X86_MEM32(0x004E5B14);
            const Vec p = Read(base, m + 48);
            for (uint32_t at = X86_MEM32(kPeds); at && at < X86_MEM32(kPeds + 4); at += 4) {
                const uint32_t one = X86_MEM32(at), e = !one || X86_MEM8(one + 5) ? 0 : Ped(base, one);
                if (e && std::hypot(Place(base, e).x - p.x, Place(base, e).z - p.z) < 0.2f) who = one;
            }
            const uint32_t head[8] = {X86_MEM32(mesh), who, X86_MEM32(params), frame, mesh, X86_MEM32(params + 8), who ? X86_MEM32(who + 0x44) : 0, 0};
            std::fwrite(head, 4, 8, f);
            std::fwrite(X86_HOST(m), 4, 16, f);
            std::fwrite(X86_HOST(X86_MEM32(params + 8)), 64, 21, f);
            std::fwrite(X86_HOST(mesh), 1, 0x200, f);
            std::fflush(f);
        }
    }
    float a[16];
    std::memcpy(a, X86_HOST(m), sizeof a);
    static std::set<std::string> seen;
    for (int kind = 0; kind < 2; kind++) {
        const uint32_t list = kind ? kPeds : kCars;
        for (uint32_t at = X86_MEM32(list); at && at < X86_MEM32(list + 4); at += 4) {
            const uint32_t one = X86_MEM32(at), e = !one || X86_MEM8(one + 5) ? 0 : kind ? Ped(base, one) : Car(base, one);
            if (!e) continue;
            float b[16], r[12];
            std::memcpy(b, X86_HOST(X86_MEM32(e + 0x14)), sizeof b);
            const float d[3] = {a[12] - b[12], a[13] - b[13], a[14] - b[14]};
            if (std::hypot(d[0], d[1], d[2]) > (kind ? 0.7f : 3.0f)) continue;
            for (int i = 0; i < 4; i++)
                for (int k = 0; k < 3; k++) {
                    const float* v = i < 3 ? a + i * 4 : d;
                    r[i * 3 + k] = v[0] * b[k * 4] + v[1] * b[k * 4 + 1] + v[2] * b[k * 4 + 2];
                }
            char t[400];
            const int n = std::snprintf(t, sizeof t, "part %s type %d nose %d back %d colour %08X mesh %08X lods %d", kind ? "ped" : "car", kind ? int(X86_MEM32(one + 0x44)) : int(X86_MEM32(one + 0x68)),
                          kind ? 0 : int(X86_MEM32(one + 0x6C)), kind ? 0 : int(X86_MEM32(one + 0x70)), kind ? 0 : X86_MEM32(one + 0x74), X86_MEM32(mesh), X86_MEM32(mesh + 0x18));
            if (seen.size() > 900 || !seen.insert(std::string(t) + std::to_string(int(r[11] * 20))).second) return;
            std::snprintf(t + n, sizeof t - n, " at %.3f %.3f %.3f | %.2f %.2f %.2f, %.2f %.2f %.2f, %.2f %.2f %.2f bones %X", r[9], r[10], r[11], r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8],
                          params ? X86_MEM32(params) : 0);
            return agent::Out("%s", t);
        }
    }
}

// "carlog": the members of the cars near: what they are drawn by, whether they are seen, where they are in the car
void Members(uint8_t* base) {
    static double done = 0;
    if (agent::Knob("carlog") == done) return;
    done = agent::Knob("carlog");
    for (uint32_t at = X86_MEM32(kPeds); at < X86_MEM32(kPeds + 4); at += 4) {
        const uint32_t one = X86_MEM32(at), e = one ? Ped(base, one) : 0;
        if (!e) continue;
        agent::Out("person %08X sex %d out %d frame %04X colour %08X mesh %d of %d skins %d", one, X86_MEM32(one + 0x44), X86_MEM8(one + 5), X86_MEM16(e + 0x96), X86_MEM32(e + 0x9C), X86_MEM8(e + 0x94), X86_MEM8(e + 0x95), X86_MEM16(e + 0xCC));
        for (uint32_t i = 0; i < X86_MEM16(e + 0xC4); i++) {
            const uint32_t m = X86_MEM32(X86_MEM32(e + 0xC0) + i * 4), meshes = X86_MEM32(m + 0x90);
            if (X86_MEM32(X86_MEM32(m) + 0x1AC) == 0x000FE8B0) continue;
            const uint32_t mesh = X86_MEM8(m + 0x95) > 1 && meshes ? X86_MEM32(meshes + X86_MEM8(m + 0x94) * 4) : meshes;
            agent::Out(" part %08X vt %08X flags %08X frame %04X mesh %08X %d of %d", X86_MEM32(m + 0x10), X86_MEM32(m), X86_MEM32(m + 4), X86_MEM16(m + 0x96), mesh ? X86_MEM32(mesh) : 0, X86_MEM8(m + 0x94), X86_MEM8(m + 0x95));
        }
        for (uint32_t i = 0; i < X86_MEM16(e + 0xCC); i++) {
            const uint32_t m = X86_MEM32(X86_MEM32(e + 0xC8) + i * 4);
            agent::Out(" skin %08X vt %08X flags %08X frame %04X", X86_MEM32(m + 0x10), X86_MEM32(m), X86_MEM32(m + 4), X86_MEM16(m + 0x96));
        }
    }
    for (uint32_t at = X86_MEM32(kCars); at < X86_MEM32(kCars + 4); at += 4) {
        const uint32_t one = X86_MEM32(at), e = one ? Car(base, one) : 0;
        if (one) agent::Out("slot type %d on %d out %d kind %d entity %08X hold %d", X86_MEM32(one + 0x68), X86_MEM8(one + 4), X86_MEM8(one + 5), X86_MEM32(one + 0x1C8), e, X86_MEM32(one + 0x228));
        if (!e) continue;
        const uint32_t list = X86_MEM32(e + 0xC0), n = X86_MEM16(e + 0xC4), vt = X86_MEM32(e);
        agent::Out("car %08X place %.1f %.1f out %d type %d nose %d back %d colour %08X members %d vt %08X render %08X mesh %08X skins %d", one, Place(base, e).x, Place(base, e).z, X86_MEM8(one + 5), X86_MEM32(one + 0x68), X86_MEM32(one + 0x6C), X86_MEM32(one + 0x70), X86_MEM32(one + 0x74), n, vt,
                   X86_MEM32(vt + 0x1AC), X86_MEM32(vt + 0x1B0), X86_MEM16(e + 0xCC));
        float b[16];
        std::memcpy(b, X86_HOST(X86_MEM32(e + 0x14)), sizeof b);
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t m = X86_MEM32(list + i * 4);
            if (X86_MEM32(m) != 0x0046C670) continue;  // an actor
            const uint32_t meshes = X86_MEM32(m + 0x90), mesh = X86_MEM8(m + 0x95) > 1 && meshes ? X86_MEM32(meshes + X86_MEM8(m + 0x94) * 4) : meshes;
            Vec p{0, 0, 0};
            float turned = 0;
            for (uint32_t up = m; up && up != e; up = X86_MEM32(up + 0x20)) {
                float r[16];
                std::memcpy(r, X86_HOST(X86_MEM32(up + 0xC)), sizeof r);
                p = {p.x * r[0] + p.y * r[4] + p.z * r[8] + r[12], p.x * r[1] + p.y * r[5] + p.z * r[9] + r[13], p.x * r[2] + p.y * r[6] + p.z * r[10] + r[14]};
                turned += std::fabs(r[0] - 1) + std::fabs(r[5] - 1) + std::fabs(r[10] - 1);
            }
            const uint32_t c = X86_MEM32(m + 0x78);
            agent::Out(" member %08X seen %d mesh %08X at %.3f %.3f %.3f turned %.2f colour %08X %08X", X86_MEM32(m + 0x10), X86_MEM32(m + 4) >> 9 & 1, mesh ? X86_MEM32(mesh) : 0, p.x, p.y, p.z, turned,
                       c ? X86_MEM32(c) : 0, c && X86_MEM32(c) > 0x1000 && X86_MEM32(c) < 0x8800000 ? X86_MEM32(X86_MEM32(c)) : 0);
        }
    }
}

bool On() { return agent::On() && agent::Knob("crowdlog"); }


constexpr uint32_t kPaints = 0x004E2390;   // the thirteen colours
constexpr float kNear = 80;                // metres from the player within which a car should be the game's
constexpr int kMore = 20;                  // cars of the game's besides its 30
constexpr size_t kCity = 2600;             // cars of the whole city

far_traffic::City g_city;
far_traffic::People g_people;
uint32_t g_drawn_people = 0;
uint32_t g_graph = 0;                      // the roads g_city has
bool g_mine = false;                       // the car now being put in the city is one of g_city's
int g_turn = -1;                           // how many of the game's are ahead of it on its lane, -1 all
int g_dice[3], g_dices = 0;                // what the game's next dice will show
// who drives each of the game's cars: the game steers, but how fast it goes and in which lane is decided by the same
// driver as for the city's (far_traffic's Think), and it stays the same one when the car changes hands
std::unordered_map<uint32_t, far_traffic::Car> g_drivers;
std::vector<Vec> g_walkers;                // who is on a street, for the drivers near
int g_lane_changes = 0;

bool Active(uint8_t* base) {
    return g_graph && gpu::far_city::Ready() && !(agent::On() && agent::Knob("nocrowd"));
}

// the city's roads (terrain +0x6C: the cars' lanes, then the people's). A lane: points +0, road +4, how many points +0xC; a road: its two crossings +0x18
std::vector<far_traffic::Lane> Lanes(uint8_t* base, uint32_t g) {  // a list and how many
    std::vector<far_traffic::Lane> lanes;
    const uint32_t list = g ? X86_MEM32(g) : 0, count = list ? X86_MEM32(g + 4) : 0;
    for (uint32_t i = 0; i < count && i < 20000; i++) {
        const uint32_t l = X86_MEM32(list + i * 4), points = l ? X86_MEM32(l) : 0, n = points ? X86_MEM16(l + 0xC) : 0, road = l ? X86_MEM32(l + 4) : 0;
        if (n < 2 || !road) continue;
        far_traffic::Lane a;
        a.id = l;
        a.road = road;
        a.ends[0] = X86_MEM32(road + 0x18);
        a.ends[1] = X86_MEM32(road + 0x1C);
        a.slots[0] = X86_MEM8(road + 0x15);
        a.slots[1] = X86_MEM8(road + 0x14);
        a.light = a.slots[1] & 1;  // which way it goes: north and south together
        for (uint32_t k = 0; k < n; k++) {
            const Vec p = Read(base, points + k * 12);
            if (a.p.empty() || std::hypot(p.x - a.p.back().x, p.z - a.p.back().z) > 0.05f) a.p.push_back(p);
        }
        if (a.p.size() > 1) lanes.push_back(std::move(a));
    }
    return lanes;
}

void ReadRoads(uint8_t* base) {
    const uint32_t world = X86_MEM32(kWorld), terrain = world ? X86_MEM32(world + 0x1AC) : 0, g = terrain ? X86_MEM32(terrain + 0x6C) : 0;
    if (g == g_graph) return;
    g_graph = g;
    g_city.Set(Lanes(base, g));
    g_people.Set(Lanes(base, g ? g + 8 : 0));
    g_drivers.clear();
}

// a function of the game's with arguments on the stack; ctx is left as it was. What it returns
template <class F, class... A> uint32_t Call(X86Context& ctx, uint8_t* base, F* f, A... args) {
    const auto kept = ctx;
    const uint32_t a[] = {uint32_t(args)..., 0};
    ctx.esp = (ctx.esp - 0x80) & ~15u;
    for (size_t i = 0; i < sizeof...(args); i++) X86_MEM32(ctx.esp + 4 + uint32_t(i) * 4) = a[i];
    X86_MEM32(ctx.esp) = 0;
    f(ctx, base);
    const uint32_t eax = ctx.eax;
    ctx = kept;
    return eax;
}
uint32_t Bits(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }

far_traffic::Look LookOf(uint8_t* base, uint32_t car) {
    far_traffic::Look k;
    k.type = int(X86_MEM32(car + 0x68));
    if (k.type != 1) return {0, 0, 0, 0};
    k.nose = std::min(2, int(X86_MEM32(car + 0x6C)));
    k.back = std::min(2, int(X86_MEM32(car + 0x70)));
    for (int i = 0; i < 13; i++) if (X86_MEM32(kPaints + i * 4) == X86_MEM32(car + 0x74)) { k.paint = i; break; }
    return k;
}
// the next car the game makes up will look like that (vehicle::pick_body_and_color throws for paint, nose, back)
void Load(const far_traffic::Look& k) {
    g_dices = k.type == 1 ? 3 : 0;
    g_dice[2] = (k.paint * 32768 + 16384) / 13;
    g_dice[1] = (k.nose * 32768 + 16384) / 3;
    g_dice[0] = (k.back * 32768 + 16384) / 3;
}

bool Lives(uint8_t* base, uint32_t car) { return car && X86_MEM8(car + 4) && !X86_MEM8(car + 5) && Car(base, car); }
bool Stands(uint8_t* base, uint32_t car) { return Entity(base, X86_MEM32(car + 0x22C)) != 0; }  // at a parking place

void Log(uint8_t* base) {
    static int n = 0;
    if (n++ % 30) return;
    int cars = 0, peds = 0;
    for (int kind = 0; kind < 2; kind++) {
        const uint32_t list = kind ? kPeds : kCars;
        for (uint32_t at = X86_MEM32(list); at && at < X86_MEM32(list + 4); at += 4) {
            const uint32_t one = X86_MEM32(at);
            const uint32_t e = !one || X86_MEM8(one + 5) ? 0 : kind ? Ped(base, one) : Car(base, one);
            if (!e) continue;
            (kind ? peds : cars)++;
            const Vec p = Place(base, e);
            if (const int lane = kind || Stands(base, one) ? -1 : g_city.Find(X86_MEM32(one + 0x144)); lane >= 0)
                agent::Out("crowd height type %d %.3f", X86_MEM32(one + 0x68), p.y - g_city.Point(lane, g_city.Along(lane, p), nullptr).y);
            agent::Out("crowd %s %.1f %.1f %.1f away %.1f flags %X state %d", kind ? "ped" : "car", p.x, p.y, p.z, Away(base, p),
                       X86_MEM32(one + 8), kind ? 0 : int(X86_MEM32(one + 0x1C8)));
        }
    }
    float near_far[2];
    std::memcpy(near_far, X86_HOST(0x004C1E7C), 8);
    agent::Out("crowd %d cars of %u, %d peds of %u, %u drawn besides, near %.0f far %.0f", cars, (X86_MEM32(kCars + 4) - X86_MEM32(kCars)) / 4, peds,
               (X86_MEM32(kPeds + 4) - X86_MEM32(kPeds)) / 4, g_drawn_people, near_far[0], near_far[1]);
}

struct Pose { Vec at, ahead; float up; };
Pose PoseOf(uint8_t* base, uint32_t entity) {
    const uint32_t m = X86_MEM32(entity + 0x14);
    return {Read(base, m + 0x30), Read(base, m + 0x20), Read(base, m + 0x10).y};
}

// a car the game takes away: goes on as one of the city's, if it was driving as it should
void Give(uint8_t* base, uint32_t car) {
    const Pose p = PoseOf(base, Car(base, car));
    if (p.up < 0.9f || X86_MEM32(car + 0x1C8)) return;
    far_traffic::Car c;
    if (!g_city.Fit({X86_MEM32(car + 0x144), X86_MEM32(car + 0x148)}, X86_MEM32(car + 0x14C), p.at, p.ahead, c)) {
        if (On()) agent::Out("crowd car lost %.1f %.1f %.1f", p.at.x, p.at.y, p.at.z);
        return;
    }
    c.look = LookOf(base, car);
    if (auto d = g_drivers.find(car); d != g_drivers.end()) {
        const auto& k = d->second;
        c.driver = k.driver, c.want = k.want, c.v = std::min(14.0f, k.v), c.red = k.red, c.still = k.still, c.calm = k.calm;
        g_drivers.erase(d);
    }
    g_city.cars.push_back(c);
    if (On()) agent::Out("crowd car given %.1f %.1f %.1f v %.1f off %.1f", p.at.x, p.at.y, p.at.z, c.v, std::hypot(c.off.x, c.off.z));
}
}  // namespace

X86_EXTERN_FUNC(__imp__sub_00272C80);
X86_EXTERN_FUNC(__imp__sub_00273090);
X86_FUNC(sub_00273090);
X86_EXTERN_FUNC(__imp__sub_0026B5D0);
X86_EXTERN_FUNC(__imp__sub_00274840);

namespace {
void Solid(X86Context& ctx, uint8_t* base, uint32_t car) {  // seen at once instead of coming slowly
    X86_MEM8(car + 0x210) = 0xFF;
    const uint32_t eax = ctx.eax;
    ctx.eax = car + 0x10;
    Call(ctx, base, __imp__sub_0026B5D0, Bits(1.0f));
    ctx.eax = eax;
}

// how many of the game's cars are ahead of that place on a lane, -1 all, -2 no room.
// A lane's queue (its number +0x10): how many, then the entities' handles, the first in front
int Turn(uint8_t* base, int lane, float s) {
    const int16_t queue = int16_t(X86_MEM16(g_city.lanes[size_t(lane)].id + 0x10));
    if (queue < 0) return -1;
    const uint32_t q = 0x00518908 + uint32_t(queue) * 0x5C;
    const int cars = X86_MEM16(q);
    if (cars > 17) return -2;
    int ahead = 0;
    for (int k = 0; k < cars; k++)
        if (const uint32_t e = Entity(base, X86_MEM32(q + 4 + uint32_t(k) * 4)); e && g_city.Along(lane, Place(base, e)) > s) ahead = k + 1;
    return ahead == cars ? -1 : ahead;
}

// one of the city's cars becomes the game's
void Take(X86Context& ctx, uint8_t* base, uint32_t car, size_t i) {
    const far_traffic::Car c = g_city.cars[i];
    const int turn = Turn(base, c.lane, c.s);
    if (turn == -2) return;
    g_turn = turn;
    Load(c.look);
    g_mine = true;
    const uint32_t ecx = ctx.ecx;
    ctx.ecx = car;
    Call(ctx, base, __imp__sub_00272C80, Bits(c.at.x), Bits(c.at.y), Bits(c.at.z), Bits(c.ahead.x), Bits(c.ahead.y), Bits(c.ahead.z),
         g_city.lanes[c.lane].id, uint32_t(g_city.Segment(c.lane, c.s)), 0u, 1u);
    ctx.ecx = ecx;
    g_mine = false;
    g_dices = 0;
    if (X86_MEM8(car + 5)) return;
    std::memcpy(X86_HOST(car + 0xD8), &c.v, 4);
    Solid(ctx, base, car);
    auto& d = g_drivers[car] = c;
    d.real = car, d.off = {}, d.next = -1, d.go = false;
    if (On()) {
        const Vec p = Place(base, Car(base, car));
        agent::Out("crowd car taken %.1f %.1f %.1f from %.1f %.1f %.1f v %.1f away %.1f", p.x, p.y, p.z, c.at.x, c.at.y, c.at.z, c.v, Away(base, p));
    }
    g_city.cars.erase(g_city.cars.begin() + std::ptrdiff_t(i));
}

// where one of the game's cars is now, for its driver
far_traffic::Car* Watch(uint8_t* base, uint32_t car, const Vec& p) {
    auto [it, fresh] = g_drivers.try_emplace(car);
    far_traffic::Car& d = it->second;
    if (fresh) {
        d.look = LookOf(base, car);
        d.driver = far_traffic::City::Someone(float((car >> 4) * 2654435761u >> 8) / 16777216.0f);
        d.want = 8 + d.driver.hurry * 6;
        d.lane = d.next = -1;
    }
    d.real = car;
    const uint32_t state = X86_MEM32(car + 0x160);  // 0xA, 0xB: over a crossing
    const bool over = state == 0xA || state == 0xB;
    const int lane = g_city.Find(X86_MEM32(car + (over ? 0x148 : 0x144)));
    if (lane != d.lane) d.lane = lane, d.go = false, d.next = -1;
    std::memcpy(&d.v, X86_HOST(car + 0xD8), 4);
    d.v = std::max(0.0f, d.v);
    d.at = p;
    if (lane < 0) return nullptr;
    d.s = g_city.Along(lane, p);
    const auto& l = g_city.lanes[size_t(lane)];
    // straight on, the game has it on its next lane as soon as it leaves the line: it is still that far from it
    if (d.s < (over ? 1.0f : 0.01f)) d.s = -std::hypot(p.x - l.p[0].x, p.z - l.p[0].z) - 0.01f;
    int next = over ? -1 : g_city.Find(X86_MEM32(car + 0x148));
    if (std::find(l.next.begin(), l.next.end(), next) == l.next.end()) next = -1;
    if (next != d.next) g_city.Head(d, next);
    return &d;
}

// one of the game's goes to the lane beside it, as its check_lane_change (0x00276650) does it for those in a chase
void Aside(X86Context& ctx, uint8_t* base, far_traffic::Car& d) {
    const int to = d.change;
    const uint32_t car = d.real;
    d.change = -1;
    const auto& l = g_city.lanes[size_t(to)];
    if (X86_MEM32(car + 0x160) != 3 || X86_MEM8(car + 0x1C3) || l.p.size() != 2 || d.v < 2) return;
    const float s = g_city.Along(to, d.at), then = s + std::max(13.0f, d.v * 2.4f);
    if (then > l.length - 10) return;
    const int turn = Turn(base, to, s);
    if (turn == -2) return;
    const uint32_t edi = ctx.edi;
    ctx.edi = car;
    Call(ctx, base, __imp__sub_00274840, l.id, uint32_t(turn), 0u);
    ctx.edi = edi;
    const Vec p = g_city.Point(to, then, nullptr);
    std::memcpy(X86_HOST(car + 0x150), &p, 12);
    X86_MEM32(car + 0x16C) = 1;            // its end is where it goes after that
    X86_MEM32(car + 0x17C) = Bits(2.5f);
    X86_MEM8(car + 0x1C0) = 0;
    X86_MEM32(car + 0x160) = 4;
    g_lane_changes++;
    if (On()) agent::Out("crowd car %X aside %.1f %.1f v %.1f", car, d.at.x, d.at.z, d.v);
}

// agent knob "trafficlog 1": each second how the traffic goes; 2: the game's cars too
void TrafficLog(uint8_t* base, float seconds, float took, const Vec& eye) {
    static float t = 0, us = 0;
    static int n = 0;
    us += took, n++;
    if ((t += seconds) < 1) return;
    int stand = 0, theirs = 0;
    float v = 0;
    for (const auto& c : g_city.cars) stand += c.v < 0.3f, v += c.v;
    for (const auto& [car, d] : g_drivers) theirs += d.v < 0.3f;
    agent::Out("traffic: %.0f us a step, lights %d %d, %d cars %.1f m/s %d standing, %ld lane changes; the game's %d, %d standing, %d lane changes", us / float(n), X86_MEM32(0x00507588), X86_MEM32(0x004C06F4),
               int(g_city.cars.size()), v / float(std::max<size_t>(1, g_city.cars.size())), stand, g_city.changes, int(g_drivers.size()), theirs, g_lane_changes);
    t = us = 0, n = 0;
    if (agent::Knob("trafficlog") > 1)
        for (const auto& [car, d] : g_drivers) {
            if (d.v < 0.3f && d.lane >= 0) {  // why it does not go: the crossing's turns (+0x15) and who waits there
                const uint32_t road = g_city.lanes[size_t(d.lane)].road, node = X86_MEM32(road + 0x1C), next = X86_MEM32(car + 0x148);
                int pool = 0;
                for (uint32_t q = 0x00518908; q < 0x0051A008; q += 0x5C) pool += X86_MEM16(q + 0x58) != 0;
                agent::Out("  waits: turn %d has %d ped %d node %08X turns %02X list %d next lane %d of queue %d pool %d kind %d", int(X86_MEM32(car + 0x180)), X86_MEM8(car + 0x184), X86_MEM8(car + 0x1C3), node, X86_MEM8(node + 0x15), int16_t(X86_MEM16(node + 0x16)),
                           next ? X86_MEM16(next + 0xC) : -1, next && int16_t(X86_MEM16(next + 0x10)) >= 0 ? X86_MEM16(0x00518908 + X86_MEM16(next + 0x10) * 0x5C) : -1, pool, X86_MEM32(car + 0x160));
            }
            float mood;
            std::memcpy(&mood, X86_HOST(car + 0x1BC), 4);
            agent::Out(" car %X state %d lane %d s %.1f of %.1f next %d v %.1f want %.1f a %.1f mood %.2f go %d red %d still %.0f at %.1f %.1f", car, X86_MEM32(car + 0x160), d.lane, d.s, d.lane < 0 ? 0 : g_city.lanes[size_t(d.lane)].length, d.next, d.v,
                       d.want, d.a, mood, d.go, d.red, d.still, d.at.x, d.at.z);
        }
    if (agent::Knob("trafficlog") > 1)  // the city's own near by
        for (const auto& c : g_city.cars)
            if (std::hypot(c.at.x - eye.x, c.at.z - eye.z) < 60)
                agent::Out(" city car lane %d s %.1f of %.1f next %d v %.1f a %.1f go %d red %d still %.0f ready %.1f at %.1f %.1f", c.lane, c.s, g_city.lanes[size_t(c.lane)].length, c.next, c.v, c.a, c.go, c.red, c.still, c.ready, c.at.x, c.at.z);
}

void Traffic(X86Context& ctx, uint8_t* base, float seconds) {
    const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0;
    if (!hero) return;
    ReadRoads(base);
    if (!Active(base) || MomentsNight()) return;
    const Vec eye = Place(base, hero);
    std::vector<far_traffic::Car*> real;
    std::vector<uint32_t> list, out;
    std::vector<Vec> at;
    int parked = 0;
    for (uint32_t a = X86_MEM32(kCars); a && a < X86_MEM32(kCars + 4); a += 4) {
        const uint32_t car = X86_MEM32(a);
        if (!car || !X86_MEM8(car + 4) || X86_MEM32(car + 0x1C8)) continue;
        if (!Lives(base, car)) {
            if (int(X86_MEM32(car + 0x228)) <= 0 && Car(base, car)) out.push_back(car);
            continue;
        }
        const Vec p = Place(base, Car(base, car));
        at.push_back(p);
        if (Stands(base, car)) { parked++; continue; }
        list.push_back(car);
        if (far_traffic::Car* d = Watch(base, car, p)) real.push_back(d);
    }
    std::erase_if(g_drivers, [&](const auto& d) { return std::find(list.begin(), list.end(), d.first) == list.end(); });
    static uint32_t full = 0;
    g_city.Lights(int(X86_MEM32(0x00507588)), int(X86_MEM32(0x004C06F4)));
    const auto from = std::chrono::steady_clock::now();
    g_city.Step(seconds, real, g_walkers, eye);
    const float took = std::chrono::duration<float, std::micro>(std::chrono::steady_clock::now() - from).count();
    for (far_traffic::Car* d : real) if (d->change >= 0) Aside(ctx, base, *d);
    if (agent::On() && agent::Knob("trafficlog")) TrafficLog(base, seconds, took, eye);
    g_city.Fill(kCity - real.size(), eye, full == g_graph ? 250.0f : 0.0f);
    full = g_graph;
    // parked cars: the game's own has come out of the air over ours
    for (auto& k : g_city.parked)
        if (k.real && (!Lives(base, k.real) || X86_MEM8(k.real + 0x210) == 0xFF)) k.at.y = -1e6f;
    std::erase_if(g_city.parked, [](const far_traffic::Parked& k) { return k.at.y < -1e5f; });

    // the nearest of the city's cars for the game, if the story lets it have any
    float share;
    std::memcpy(&share, X86_HOST(0x004C1ED0), 4);
    if (!X86_MEM8(0x004C1ECC) || X86_MEM8(0x00507B98)) return;
    const bool room = float(real.size() + parked) < share * float((X86_MEM32(kCars + 4) - X86_MEM32(kCars)) / 4);
    for (int type = 0; type < 2; type++) {
        size_t best = SIZE_MAX;
        float d = kNear;
        for (size_t i = 0; i < g_city.cars.size(); i++) {
            const auto& c = g_city.cars[i];
            const float r = std::hypot(c.at.x - eye.x, c.at.z - eye.z);
            if (r >= d || c.look.type != type || c.s < 1 || c.s > g_city.lanes[c.lane].length - (c.v < 0.5f && !c.go ? 1.0f : 3.0f) || std::hypot(c.off.x, c.off.z) > 0.4f || c.moved < 1) continue;
            if (std::any_of(at.begin(), at.end(), [&](const Vec& p) { return std::hypot(p.x - c.at.x, p.z - c.at.z) < 5.5f; })) continue;
            best = i, d = r;
        }
        if (best == SIZE_MAX) continue;
        uint32_t with = 0;
        for (uint32_t car : out) if (int(X86_MEM32(car + 0x68) != 0) == type) with = car;
        if (with && room) { Take(ctx, base, with, best); continue; }
        // none left: the farthest one becomes the city's
        uint32_t far_one = 0;
        float farthest = std::max(d + 15, 45.0f);
        for (uint32_t car : list) {
            const Vec p = Place(base, Car(base, car));
            const float r = std::hypot(p.x - eye.x, p.z - eye.z);
            if (r > farthest && int(X86_MEM32(car + 0x68) != 0) == type) farthest = r, far_one = car;
        }
        if (!far_one) continue;
        const uint32_t ecx = ctx.ecx;
        ctx.ecx = far_one;
        Call(ctx, base, sub_00273090);
        ctx.ecx = ecx;
        X86_MEM8(far_one + 5) = 1;
    }
}

}  // namespace

// ---- people. Each of the game's looks the same as long as the city is there (its parts and their pictures are chosen
// when it is made), so one of ours is drawn as one of them is, by the game's own conglomerate::render, somewhere else
// and with the bones of a walk that was seen before. Far more of them can be seen than the game could think for.
const float* FarView();  // far_city.cpp

X86_EXTERN_FUNC(__imp__sub_000E0240);
X86_EXTERN_FUNC(__imp__sub_00271000);
X86_EXTERN_FUNC(__imp__sub_002711E0);
X86_FUNC(sub_002711E0);
X86_EXTERN_FUNC(__imp__sub_0026FBF0);
X86_EXTERN_FUNC(__imp__sub_00173430);
X86_EXTERN_FUNC(__imp__sub_0026FB00);
X86_EXTERN_FUNC(__imp__sub_00271670);
X86_EXTERN_FUNC(__imp__sub_00270F30);
X86_EXTERN_FUNC(__imp__sub_00150630);
X86_EXTERN_FUNC(__imp__sub_002F5920);
X86_EXTERN_FUNC(__imp__sub_000CF940);

namespace {

constexpr int kMorePeople = 14;            // of the game's besides its 10
constexpr size_t kWalkers = 6000;          // in the whole city
constexpr int kBones = 21, kParts = kBones + 1, kDrawn = 56;    // how many are drawn at most besides the game's
constexpr int kRoom = kDrawn + 10 + kMorePeople;
constexpr float kSight = 190;              // metres to which they are
constexpr uint32_t kBlock = 64 * (kBones + 1);

struct Matrix { float m[16]; };
struct Walk {                              // one round of steps, relative to the walker
    std::vector<std::array<Matrix, kParts>> frames;
    float metres = 0, up = 0;              // how far it takes one; one's middle over the lane
};
struct Seen {                              // one of the game's people, watched while it walks straight on
    std::vector<std::array<Matrix, kParts>> frames;
    Vec from{}, last{}, ahead{};
};
std::map<uint32_t, Seen> g_seen;
Walk g_walk[2];                            // men, women
uint32_t g_bones = 0;                      // the game's memory for what is drawn, four pictures of it
int g_picture = 0;
bool g_drawing = false;
// one of the game's that has just taken over from one of ours: some of its bones are still where it was before, it
// stands for a moment, and the first time it is 0.9 m too low until the game looks where the ground is, a second later.
// So it goes on being drawn as one of ours is
struct Fresh { int pictures; float y, walked; Vec last; };
std::map<uint32_t, Fresh> g_fresh;
int g_used = 0;                            // of the memory for this picture

bool Walking(uint8_t* base) { return Active(base) && !(agent::On() && agent::Knob("nopeople")); }

Matrix Relative(const Matrix& a, const Matrix& e) {  // a * inverse(e), e a turn and a place
    Matrix r{};
    for (int i = 0; i < 4; i++) {
        float v[3] = {a.m[i * 4], a.m[i * 4 + 1], a.m[i * 4 + 2]};
        if (i == 3) for (int k = 0; k < 3; k++) v[k] -= e.m[12 + k];
        for (int k = 0; k < 3; k++) r.m[i * 4 + k] = v[0] * e.m[k * 4] + v[1] * e.m[k * 4 + 1] + v[2] * e.m[k * 4 + 2];
    }
    r.m[15] = 1;
    return r;
}

float Apart(const std::array<Matrix, kParts>& a, const std::array<Matrix, kParts>& b) {
    float d = 0;
    for (int i = 0; i < kBones; i++) d += std::hypot(a[i].m[12] - b[i].m[12], a[i].m[13] - b[i].m[13], a[i].m[14] - b[i].m[14]);
    return d / kBones;
}

// what was learned is kept beside city_far.bin, so that it is there at once the next time
constexpr uint32_t kWalks = 0x324B4C57;  // "WLK2"
void KeepWalks() {
    std::ofstream f(gpu::far_city::Beside("walks.bin"), std::ios::binary);
    f.write(reinterpret_cast<const char*>(&kWalks), 4);
    for (const Walk& w : g_walk) {
        const uint32_t n = uint32_t(w.frames.size());
        f.write(reinterpret_cast<const char*>(&n), 4);
        f.write(reinterpret_cast<const char*>(&w.metres), 4);
        f.write(reinterpret_cast<const char*>(&w.up), 4);
        f.write(reinterpret_cast<const char*>(w.frames.data()), std::streamsize(n * sizeof(w.frames[0])));
    }
}
void ReadWalks() {
    std::ifstream f(gpu::far_city::Beside("walks.bin"), std::ios::binary);
    uint32_t magic = 0;
    if (!f.read(reinterpret_cast<char*>(&magic), 4) || magic != kWalks) return;
    Walk read[2];
    for (Walk& w : read) {
        uint32_t n = 0;
        f.read(reinterpret_cast<char*>(&n), 4);
        f.read(reinterpret_cast<char*>(&w.metres), 4);
        f.read(reinterpret_cast<char*>(&w.up), 4);
        if (!f || n < 14 || n > 60 || !(w.metres > 0.2f)) return;
        w.frames.resize(n);
        if (!f.read(reinterpret_cast<char*>(w.frames.data()), std::streamsize(n * sizeof(w.frames[0])))) return;
    }
    for (int i = 0; i < 2; i++) g_walk[i] = std::move(read[i]);
}

// one of the game's people is drawn: learns the walk from the first of each sex that walks straight on for a while
void Watch(uint8_t* base, uint32_t who, uint32_t e) {
    const int sex = X86_MEM32(who + 0x44) == 2;
    Walk& w = g_walk[sex];
    const uint32_t bones = X86_MEM32(e + 0x118);
    if (!w.frames.empty() || !bones || X86_MEM32(bones + 0x10) != kBones || !X86_MEM32(bones + 0xC)) return;
    if (FrameSeconds() < 0.03f) return;  // a walk is learnt a frame of 1/30 s at a time
    Seen& s = g_seen[who];
    Matrix at;
    std::memcpy(&at, X86_HOST(X86_MEM32(e + 0x14)), 64);
    const Vec p{at.m[12], at.m[13], at.m[14]}, ahead{at.m[8], at.m[9], at.m[10]};
    const float step = std::hypot(p.x - s.last.x, p.z - s.last.z);
    if (step < 0.02f || step > 0.09f || ahead.x * s.ahead.x + ahead.z * s.ahead.z < 0.97f) s.frames.clear();
    if (s.frames.empty()) s.from = p, s.ahead = ahead;
    s.last = p;
    auto& f = s.frames.emplace_back();
    for (int i = 0; i < kBones; i++) {
        Matrix b;
        std::memcpy(&b, X86_HOST(X86_MEM32(bones + 0xC) + uint32_t(i) * 64), 64);
        f[size_t(i)] = Relative(b, at);
    }
    std::memcpy(&f[kBones], X86_HOST(bones + 0x20), 64);  // the skeleton's own place
    f[kBones] = Relative(f[kBones], at);
    if (s.frames.size() < 75) return;
    // where it is again as it was
    size_t round = 0;
    float best = 1e9f, most = 0;
    for (size_t t = 14; t < 60; t++) {
        float d = 0;
        for (size_t i = 0; i < 12; i++) d += Apart(s.frames[i], s.frames[i + t]) / 12;
        most = std::max(most, d);
        if (d < best * 0.9f) best = d, round = t;
    }
    const float each = std::hypot(p.x - s.from.x, p.z - s.from.z) / float(s.frames.size() - 1);
    if (On()) agent::Out("crowd walk %d: a round of %d pictures, %.3f m apart of %.3f, %.2f m a second", sex, int(round), best, most, each * 30);
    if (best > 0.03f || most < 0.05f) { s.frames.clear(); return; }
    w.frames.assign(s.frames.begin(), s.frames.begin() + std::ptrdiff_t(round));
    for (size_t i = 0; i < round; i++)  // its end meets its start
        for (size_t b = 0; b < kParts; b++)
            for (int k = 0; k < 16; k++) w.frames[i][b].m[k] += (s.frames[0][b].m[k] - s.frames[round][b].m[k]) * float(i) / float(round);
    const int lane = g_people.Find(X86_MEM32(who + 0x10));
    w.up = p.y - (lane < 0 ? 1.0f : g_people.lanes[size_t(lane)].p[0].y);
    w.metres = each * float(round);
    if (On()) agent::Out("crowd walk place %.2f %.2f %.2f, bone 0 %.2f %.2f %.2f", w.frames[0][kBones].m[12], w.frames[0][kBones].m[13], w.frames[0][kBones].m[14], w.frames[0][0].m[12], w.frames[0][0].m[13], w.frames[0][0].m[14]);
    if (g_walk[0].frames.empty() || g_walk[1].frames.empty()) return;
    g_seen.clear();
    KeepWalks();
}

// agent knob "poselog 1": the joints of everybody drawn, with every picture, to agent/bones.bin (tools/pose_rate.py).
// kind: 0 one of the game's people, 1 one of ours, 2 one just handed over, 3 anybody else with bones, 4 the hero
void PoseLog(uint8_t* base, uint32_t kind, uint32_t id, uint32_t matrix, uint32_t bones, uint32_t n) {
    if (!agent::On() || agent::Knob("poselog") != 1 || !matrix || !bones) return;
    static FILE* f = std::fopen("agent/bones.bin", "wb");
    if (!f) return;
    struct { uint32_t picture, kind, id; float ms, away, at[3], ahead[3], joint[21][3]; } r{uint32_t(g_picture), kind, id};
    static const auto from = std::chrono::steady_clock::now();
    r.ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - from).count();
    Matrix m;
    std::memcpy(&m, X86_HOST(matrix), 64);
    r.away = Away(base, {m.m[12], m.m[13], m.m[14]});
    for (int k = 0; k < 3; k++) r.at[k] = m.m[12 + k], r.ahead[k] = m.m[8 + k];
    for (uint32_t i = 0; i < std::min(n, 21u); i++) {
        const Vec b = Read(base, bones + i * 64 + 48);
        const float d[3] = {b.x - r.at[0], b.y - r.at[1], b.z - r.at[2]};
        for (int k = 0; k < 3; k++) r.joint[i][k] = d[0] * m.m[k * 4] + d[1] * m.m[k * 4 + 1] + d[2] * m.m[k * 4 + 2];
    }
    std::fwrite(&r, sizeof r, 1, f);
}

// room in this picture's memory for one more: its place, then its bones; 0 none
uint32_t Room(X86Context& ctx, uint8_t* base) {
    if (!g_bones) g_bones = (Call(ctx, base, __imp__sub_002F5920, kBlock * kRoom * 4 + 64, 16u, 0u) + 15) & ~15u;
    return g_bones < 0x1000 || g_used >= kRoom ? 0 : g_bones + (uint32_t(g_picture % 4) * kRoom + uint32_t(g_used++)) * kBlock;
}
// the body e drawn with the place and the bones at `to`
void DrawAs(X86Context& ctx, uint8_t* base, uint32_t e, uint32_t to, const Matrix& root, bool shadow, bool out = true) {  // out: the game has it in the street now
    const uint32_t bones = X86_MEM32(e + 0x118);
    Matrix place;
    const uint32_t matrix = X86_MEM32(e + 0x14), from = X86_MEM32(e + 0xC), own = X86_MEM32(bones + 0xC), f1 = X86_MEM32(e + 4), f2 = X86_MEM32(e + 8), ecx = ctx.ecx;
    // the game moves those of its bones that wait for it while it draws: first where it is itself
    static std::array<Matrix, kBones> kept;
    const uint32_t edx = ctx.edx;
    ctx.edx = e;
    Call(ctx, base, __imp__sub_000CF940, 0u);
    ctx.edx = edx;
    std::memcpy(kept.data(), X86_HOST(X86_MEM32(bones + 0xC)), sizeof kept);
    std::memcpy(&place, X86_HOST(bones + 0x20), 64);
    std::memcpy(X86_HOST(bones + 0x20), &root, 64);
    X86_MEM32(e + 0x14) = to;
    X86_MEM32(e + 0xC) = to;  // or it works its place out again from what it has there
    X86_MEM32(bones + 0xC) = to + 64;
    X86_MEM32(e + 4) = shadow ? (out ? f1 : f1 | 0x200 | 1u << 18) : (f1 | 0x200) & ~(1u << 18);  // seen; no shadow
    X86_MEM32(e + 8) = f2 & ~(1u << 28);                          // its place is as it should be
    ctx.ecx = e;
    g_drawing = true;
    Call(ctx, base, __imp__sub_000E0240, Bits(1.0f));
    g_drawing = false;
    ctx.ecx = ecx;
    std::memcpy(X86_HOST(own), kept.data(), sizeof kept);
    std::memcpy(X86_HOST(bones + 0x20), &place, 64);
    X86_MEM32(e + 0x14) = matrix;
    X86_MEM32(e + 0xC) = from;
    X86_MEM32(bones + 0xC) = own;
    X86_MEM32(e + 4) = f1;
    X86_MEM32(e + 8) = f2;
}

// draws one of the game's people somewhere else, walking
bool DrawOne(X86Context& ctx, uint8_t* base, uint32_t who, uint32_t e, const Vec& middle, const Vec& a, float walked, float size, bool shadow, uint32_t id = 0) {
    const Walk& w = g_walk[X86_MEM32(who + 0x44) == 2];
    const uint32_t bones = X86_MEM32(e + 0x118);
    if (w.frames.empty() || !bones || X86_MEM32(bones + 0x10) != kBones || g_used >= kRoom) return false;
    const uint32_t to = Room(ctx, base);
    if (!to) return false;
    // its own matrix only turns and moves: the game takes that for granted, and some of the model's weights, which do not
    // add up to one, would tear if it did anything else. So only the bones are made smaller
    const float whole = std::max(0.001f, std::hypot(a.x, a.z)), ax = a.x / whole, az = a.z / whole;
    Matrix at{{az, 0, -ax, 0, 0, 1, 0, 0, ax, 0, az, 0, middle.x, middle.y - (1 - size) * 1.05f, middle.z, 1}};
    std::memcpy(X86_HOST(to), &at, 64);
    for (int k = 0; k < 12; k++) at.m[k] *= size;
    const float phase = walked / w.metres * float(w.frames.size());
    const size_t n = w.frames.size(), i = size_t(phase) % n, j = (i + 1) % n;
    const float t = phase - std::floor(phase);
    Matrix root;
    for (size_t b = 0; b < kParts; b++) {
        Matrix r{};
        for (int row = 0; row < 4; row++) {
            float v[3];
            for (int k = 0; k < 3; k++) v[k] = w.frames[i][b].m[row * 4 + k] * (1 - t) + w.frames[j][b].m[row * 4 + k] * t;
            for (int k = 0; k < 3; k++) r.m[row * 4 + k] = v[0] * at.m[k] + v[1] * at.m[4 + k] + v[2] * at.m[8 + k] + (row == 3 ? at.m[12 + k] : 0);
        }
        r.m[15] = 1;
        if (b == kBones) root = r;
        else std::memcpy(X86_HOST(to + 64 * uint32_t(b + 1)), &r, 64);
    }
    PoseLog(base, shadow ? 2 : 1, id ? id : who, to, to + 64, kBones);
    DrawAs(ctx, base, e, to, root, shadow);
    return true;
}

struct Shown { float d; const far_traffic::Person* p; };

// the people of ours in sight, nearest first, each drawn as the one of the game's it looks like
void DrawPeople(X86Context& ctx, uint8_t* base) {
    const float* m = FarView();
    const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0;
    const uint32_t list = X86_MEM32(kPeds), many = list ? (X86_MEM32(kPeds + 4) - list) / 4 : 0;
    g_drawn_people = 0;
    if (!hero || !many || !X86_MEM8(X86_MEM32(0x0051812C) + 0x8C)) return;
    const Vec eye = Place(base, hero);
    static std::vector<Shown> seen;
    seen.clear();
    for (const auto& p : g_people.all) {
        const float d = std::hypot(p.at.x - eye.x, p.at.y - eye.y, p.at.z - eye.z);
        if (d > kSight || uint32_t(p.look) >= many) continue;
        const float w = p.at.x * m[3] + p.at.y * m[7] + p.at.z * m[11] + m[15];
        if (w < 0.5f) continue;
        const float x = p.at.x * m[0] + p.at.y * m[4] + p.at.z * m[8] + m[12], y = p.at.x * m[1] + p.at.y * m[5] + p.at.z * m[9] + m[13];
        if (x < -900 || x > 640 * w + 900 || y < -900 || y > 480 * w + 900) continue;
        seen.push_back({d, &p});
    }
    std::sort(seen.begin(), seen.end(), [](const Shown& a, const Shown& b) { return a.d < b.d; });
    if (seen.size() > size_t(kDrawn)) seen.resize(kDrawn);
    for (const Shown& s : seen) {
        const int only = On() ? int(agent::Knob("crowdlook")) : 0;  // all look like this one of the game's
        const uint32_t who = X86_MEM32(list + (only > 0 && uint32_t(only) <= many ? uint32_t(only) - 1 : uint32_t(s.p->look)) * 4), e = who ? Ped(base, who) : 0;
        const float size = std::min(1.0f, (kSight - s.d) / 15);  // the farthest grow rather than appear
        const Walk& w = g_walk[who && X86_MEM32(who + 0x44) == 2];
        if (e && DrawOne(ctx, base, who, e, {s.p->at.x + s.p->off.x, s.p->at.y + s.p->off.y + w.up, s.p->at.z + s.p->off.z}, s.p->ahead, s.p->walked, size, false, Bits(s.p->v) ^ Bits(s.p->side))) g_drawn_people++;
    }
}

uint32_t g_new = 0;
int g_new_for = 0;

void Walkers(X86Context& ctx, uint8_t* base, float seconds) {
    g_picture++, g_used = 0;
    const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0, list = X86_MEM32(kPeds);
    const int many = list ? int(X86_MEM32(kPeds + 4) - list) / 4 : 0;
    if (!hero || !many || !Walking(base)) return;
    if (MomentsNight()) return;  // all stay where they are
    const Vec eye = Place(base, hero);
    const float* m = FarView();
    if (g_new_for > 0 && g_new_for--)
        if (const uint32_t e = Ped(base, g_new)) {
            const Vec q = Place(base, e);
            if (g_new_for % 4 == 0 || g_new_for > 36) agent::Out("crowd ped %X after %d: %.2f %.2f %.2f out %d", g_new, 40 - g_new_for, q.x, q.y, q.z, X86_MEM8(g_new + 5));
        }
    static uint32_t full = 0;
    g_people.Step(seconds, g_city);
    g_people.Fill(kWalkers, many, eye, full == g_graph ? kSight + 20 : 0.0f);
    g_walkers.assign(1, eye);
    for (const auto& p : g_people.all) if (p.next >= 0 && p.over > 8 && std::fabs(p.at.x - eye.x) + std::fabs(p.at.z - eye.z) < 300) g_walkers.push_back(p.at);
    full = g_graph;
    // different looks for those who can be seen together
    std::vector<int> used(size_t(many), 0);
    std::vector<uint8_t> free(size_t(many), 0);
    int real = 0;
    for (int i = 0; i < many; i++) {
        const uint32_t who = X86_MEM32(list + uint32_t(i) * 4);
        const bool out = who && X86_MEM8(who + 4) && X86_MEM8(who + 5) && Ped(base, who);
        free[size_t(i)] = out;
        if (who && !X86_MEM8(who + 5)) real++, used[size_t(i)] += 4;
    }
    for (const auto& p : g_people.all) if (p.around && p.look < many) used[size_t(p.look)]++;
    float share;
    std::memcpy(&share, X86_HOST(0x004C1EC8), 4);
    const bool room = X86_MEM8(X86_MEM32(0x0051812C) + 0x8C) && !X86_MEM8(0x00507B5D) && float(real) < share * float(many);
    size_t best = SIZE_MAX;
    float nearest = 34;
    for (size_t i = 0; i < g_people.all.size(); i++) {
        auto& p = g_people.all[i];
        const float d = std::hypot(p.at.x - eye.x, p.at.z - eye.z);
        const bool around = d < kSight + 5;
        const float w = p.at.x * m[3] + p.at.y * m[7] + p.at.z * m[11] + m[15];
        // comes near, or is behind the camera and looks like one who is there already
        if ((around && !p.around) || (d < 60 && w < -2 && p.look < many && !free[size_t(p.look)])) {
            const int old = p.look;
            for (int k = 0, l = old; k < many; k++, l = (l + 7) % many)
                if (l >= many || p.look >= many || used[size_t(l % many)] < used[size_t(p.look)]) p.look = l % many;
            if (p.around && old < many) used[size_t(old)]--;
            used[size_t(p.look)]++;
        } else if (!around && p.around && p.look < many) used[size_t(p.look)]--;
        p.around = around;
        if (d < nearest && p.next < 0 && p.look < many && free[size_t(p.look)] && (w > 1 || d < 16) && std::hypot(p.off.x, p.off.z) < 0.3f) nearest = d, best = i;
    }
    if (best == SIZE_MAX || !room) return;
    const auto p = g_people.all[best];
    const uint32_t who = X86_MEM32(list + uint32_t(p.look) * 4), ecx = ctx.ecx;
    ctx.ecx = who;
    g_mine = true;
    const Vec at{p.at.x, p.at.y, p.at.z};
    Call(ctx, base, __imp__sub_00271000, Bits(at.x), Bits(at.y), Bits(at.z), Bits(p.ahead.x), 0u, Bits(p.ahead.z), g_people.lanes[size_t(p.lane)].id, 0u, 0u, 0u);
    g_mine = false;
    ctx.ecx = ecx;
    if (X86_MEM8(who + 5)) return;
    if (const uint32_t e = Ped(base, who)) g_fresh[who] = {0, at.y + g_walk[X86_MEM32(who + 0x44) == 2].up, p.walked, Place(base, e)};
    if (On()) {
        const Vec q = Place(base, Ped(base, who));
        agent::Out("crowd ped %X taken %.1f %.2f %.1f from %.1f %.2f %.1f away %.1f", who, q.x, q.y, q.z, at.x, at.y, at.z, nearest);
    }
    g_people.all.erase(g_people.all.begin() + std::ptrdiff_t(best));
    if (On()) g_new = who, g_new_for = 40;
}

// one that is fresh out; false if it is not
bool DrawFresh(X86Context& ctx, uint8_t* base, uint32_t e) {
    for (auto it = g_fresh.begin(); it != g_fresh.end(); ++it) {
        if (Ped(base, it->first) != e) continue;
        Fresh& f = it->second;
        const Pose p = PoseOf(base, e);
        const bool there = p.at.y > f.y - 0.4f;
        if (X86_MEM8(it->first + 5) || ++f.pictures > 60 || (there && f.pictures > 14)) { g_fresh.erase(it); return false; }
        f.walked += std::clamp(std::hypot(p.at.x - f.last.x, p.at.z - f.last.z), 0.02f, 0.08f);
        f.last = p.at;
        return DrawOne(ctx, base, it->first, e, {p.at.x, there ? p.at.y : f.y, p.at.z}, p.ahead, f.walked, 1, true);
    }
    return false;
}

}  // namespace

// the lights near a point (on the stack), kept for the picture for who is there (eax). The game has room for 24 and
// writes to nowhere after that
X86_EXTERN_FUNC(__imp__sub_00128DC0);
X86_FUNC(sub_00128DC0) {
    if (!X86_MEM32(0x0051FEE4)) X86_MEM32(0x0051FEE0) = 0;  // then it takes another 24
    if (g_drawing) ctx.eax = X86_MEM32(ctx.esp + 4);        // each of ours for itself
    __imp__sub_00128DC0(ctx, base);
}

bool PhotoModeHides(bool hero);  // photo_mode.cpp
bool RoomHides(uint8_t* base, uint32_t bones, uint32_t many);  // basement.cpp
void CellarDoors(uint8_t* base, uint32_t e);  // basement.cpp

bool RopePose(X86Context& ctx, uint8_t* base, uint32_t hero);  // web_ropes.cpp: the hero's arms on a rope, for this drawing
void RopeUnpose(uint8_t* base);
#ifdef _WIN32
bool MomentsAlone();  // story_moments.cpp: nobody but the hero is drawn
bool MomentsPose(uint8_t* base, uint32_t hero);
void MomentsUnpose(uint8_t* base);
bool UnmaskedPose(uint8_t* base, uint32_t hero);  // unmasked.cpp: the hands at the mask
void UnmaskedUnpose(uint8_t* base);
void EchoDraw(X86Context& ctx, uint8_t* base, uint32_t hero, bool posed);  // echo.cpp: somebody else in the hero's body
#else
static bool UnmaskedPose(uint8_t*, uint32_t) { return false; }
static void UnmaskedUnpose(uint8_t*) {}
static bool MomentsAlone() { return false; }
static bool MomentsPose(uint8_t*, uint32_t) { return false; }
static void MomentsUnpose(uint8_t*) {}
static void EchoDraw(X86Context&, uint8_t*, uint32_t, bool) {}
#endif
float RopeBrake(uint8_t* base, uint32_t car, bool& stop);  // the same: how hard ropes hold a car, m/s2

// night.cpp: one of the looks with bones of its own
int CrowdLooks(uint8_t* base) {
    const uint32_t list = X86_MEM32(kPeds);
    return list ? int(X86_MEM32(kPeds + 4) - list) / 4 : 0;
}
int CrowdSex(uint8_t* base, int look) {
    const uint32_t who = look < CrowdLooks(base) ? X86_MEM32(X86_MEM32(kPeds) + uint32_t(look) * 4) : 0, e = who ? Ped(base, who) : 0, bones = e ? X86_MEM32(e + 0x118) : 0;
    return bones && X86_MEM32(bones + 0x10) == kBones ? X86_MEM32(who + 0x44) == 2 : -1;
}
const float* CrowdFrame(int sex, float* up) {
    const Walk& w = g_walk[sex];
    if (w.frames.empty()) return nullptr;
    *up = w.up;
    return w.frames[0][0].m;
}
bool CrowdDraw(X86Context& ctx, uint8_t* base, int look, const float at[16], const float* bones) {
    if (CrowdSex(base, look) < 0 || g_used >= kRoom) return false;
    const uint32_t who = X86_MEM32(X86_MEM32(kPeds) + uint32_t(look) * 4);
    const uint32_t to = Room(ctx, base);
    if (!to) return false;
    std::memcpy(X86_HOST(to), at, 64);
    std::memcpy(X86_HOST(to + 64), bones, 64 * kBones);
    Matrix root;
    std::memcpy(&root, bones + 16 * kBones, 64);
    DrawAs(ctx, base, Ped(base, who), to, root, true, false);
    return true;
}
// is a car, or anybody, so near
bool CrowdCarNear(uint8_t* base, const float at[3], float metres) {
    for (uint32_t a = X86_MEM32(kCars); a && a < X86_MEM32(kCars + 4); a += 4)
        if (const uint32_t car = X86_MEM32(a); Lives(base, car))
            if (const Vec p = Place(base, Car(base, car)); std::hypot(p.x - at[0], p.z - at[2]) < metres) return true;
    return false;
}
// peter.cpp: who of the street could see the hero: a head's place and the way it looks. Drivers look ahead
void CrowdEyes(uint8_t* base, float near_by, std::vector<float>& to) {
    const auto add = [&](uint32_t e, float up) {
        if (!e || !X86_MEM32(e + 0x14)) return;
        const Vec p = Place(base, e), way = Read(base, X86_MEM32(e + 0x14) + 0x20);
        if (Away(base, p) < near_by) to.insert(to.end(), {p.x, p.y + up, p.z, way.x, way.y, way.z});
    };
    for (uint32_t a = X86_MEM32(kPeds); a && a < X86_MEM32(kPeds + 4); a += 4)
        if (const uint32_t who = X86_MEM32(a); who && !X86_MEM8(who + 5)) add(Ped(base, who), 0.6f);  // their middle is a metre up
    for (uint32_t a = X86_MEM32(kCars); a && a < X86_MEM32(kCars + 4); a += 4)
        if (const uint32_t car = X86_MEM32(a); Lives(base, car) && !Stands(base, car)) add(Car(base, car), 1.2f);
    if (!Walking(base)) return;
    for (const auto& p : g_people.all) {
        const Vec at{p.at.x + p.off.x, p.at.y + p.off.y + 1.6f, p.at.z + p.off.z};
        if (Away(base, at) < near_by) to.insert(to.end(), {at.x, at.y, at.z, p.ahead.x, p.ahead.y, p.ahead.z});
    }
}
static bool IsCar(uint8_t* base, uint32_t e) {
    const Vec p = Place(base, e);
    const float at[3] = {p.x, p.y, p.z};
    if (!NightHides(at)) return false;
    for (uint32_t a = X86_MEM32(kCars); a && a < X86_MEM32(kCars + 4); a += 4)
        if (const uint32_t car = X86_MEM32(a); car && Car(base, car) == e) return true;
    return false;
}

X86_FUNC(sub_000E0240) {  // conglomerate::render(how solid), this in ecx
    static int inside = 0;  // it draws its shadow with itself
    const uint32_t e = ctx.ecx;
    const bool is_hero = X86_MEM32(kWorld) && X86_MEM32(X86_MEM32(kWorld) + 0x230) == e;
    if (g_drawing && is_hero) return __imp__sub_000E0240(ctx, base);  // echo.cpp's
    // a body has bones; the sky and the street's things, drawn here too, have none
    const bool hidden = !inside && !g_drawing && (((is_hero || X86_MEM16(e + 0xCC)) && (PhotoModeHides(is_hero) || (!is_hero && MomentsAlone()))) || (!is_hero && MomentsNight() && IsCar(base, e)) ||
                         (is_hero && X86_MEM32(e + 0x118) && RoomHides(base, X86_MEM32(X86_MEM32(e + 0x118) + 0xC), X86_MEM32(X86_MEM32(e + 0x118) + 0x10))));
    inside++;
    if (!hidden && inside == 1 && !g_drawing) CellarDoors(base, e);
    const bool moment = is_hero && inside == 1 && !hidden && MomentsPose(base, e);
    const bool posed = is_hero && inside == 1 && !hidden && !moment && RopePose(ctx, base, e);
    const bool masked = is_hero && inside == 1 && !hidden && !moment && !posed && UnmaskedPose(base, e);
    if (hidden) ctx.esp += 8;
    else if (inside == 1 && !g_drawing && !g_fresh.empty() && (X86_MEM32(e + 4) >> 9 & 1) && DrawFresh(ctx, base, e)) ctx.esp += 8;
    else __imp__sub_000E0240(ctx, base);
    if (posed) RopeUnpose(base);
    if (masked) UnmaskedUnpose(base);
    if (moment) MomentsUnpose(base);
    if (--inside || g_drawing) return;
    if (agent::On() && agent::Knob("poselog") == 1 && !hidden && X86_MEM16(e + 0xCC) && X86_MEM32(e + 0x118)) {
        uint32_t kind = is_hero ? 4 : 3;
        for (uint32_t at = X86_MEM32(kPeds); at && at < X86_MEM32(kPeds + 4); at += 4)
            if (const uint32_t who = X86_MEM32(at); who && !X86_MEM8(who + 5) && Ped(base, who) == e) kind = g_fresh.count(who) ? 2 : 0;
        const uint32_t bones = X86_MEM32(e + 0x118);
        if (kind != 2) PoseLog(base, kind, e, X86_MEM32(e + 0x14), X86_MEM32(bones + 0xC), X86_MEM32(bones + 0x10));
    }
    // agent knob "skinlog 1": every matrix the hero is drawn with, as the mesh numbers them, picture by picture, to agent/skin.bin
    // (how many, the body's own, then theirs; tools/papers_models.py)
    if (is_hero && !hidden && agent::On() && agent::Knob("skinlog") == 1 && X86_MEM32(e + 0x118)) {
        static FILE* f = std::fopen("agent/skin.bin", "wb");
        const uint32_t bones = X86_MEM32(e + 0x118), n = X86_MEM32(bones + 0x10);
        if (f && n < 150) std::fwrite(&n, 4, 1, f), std::fwrite(X86_HOST(X86_MEM32(e + 0x14)), 64, 1, f), std::fwrite(X86_HOST(X86_MEM32(bones + 0xC)), 64, n, f);
    }
    if (is_hero && !hidden) {
        g_drawing = true;
        EchoDraw(ctx, base, e, moment || masked);
        g_drawing = false;
    }
    if (is_hero && !hidden && MomentsNight()) return NightDraw(ctx, base);
    if (!Walking(base)) return;
    const uint32_t world = X86_MEM32(kWorld);
    if (world && X86_MEM32(world + 0x230) == e) {
        if (!PhotoModeHides(false) && !MomentsAlone()) DrawPeople(ctx, base);
        return;
    }
    if (g_walk[0].frames.empty() || g_walk[1].frames.empty())
        for (uint32_t at = X86_MEM32(kPeds); at && at < X86_MEM32(kPeds + 4); at += 4)
            if (const uint32_t who = X86_MEM32(at); who && !X86_MEM8(who + 5) && Ped(base, who) == e) return Watch(base, who, e);
}

X86_FUNC(sub_0026FBF0) {  // ped_spawner::init: more than its 10
    const bool made = X86_MEM8(0x00507B44);
    __imp__sub_0026FBF0(ctx, base);
    if (made || !X86_MEM8(0x00507B44) || !gpu::far_city::Available() || (X86_MEM32(kPeds + 4) - X86_MEM32(kPeds)) / 4 != 10) return;
    const auto kept = ctx;
    for (int i = 10; i < 10 + kMorePeople; i++) {  // as it does it
        ctx.eax = 0x4C;
        const uint32_t one = Call(ctx, base, __imp__sub_00173430, 0u);
        if (!one) break;
        ctx.eax = one;
        Call(ctx, base, __imp__sub_0026FB00, uint32_t(i));
        X86_MEM32(0x00507B48) = one;
        ctx.ebx = one;
        const uint32_t e = Call(ctx, base, __imp__sub_00271670);
        X86_MEM32(0x00507B48) = 0;
        if (!e) break;
        ctx.ecx = one;
        Call(ctx, base, __imp__sub_00270F30, X86_MEM32(e + 0x1C));
        const uint32_t at = ctx.esp - 0x200;  // where it reads it from
        X86_MEM32(at) = one;
        ctx.eax = at;
        ctx.ecx = 0x0051C230;
        Call(ctx, base, __imp__sub_00150630);
    }
    ctx = kept;
    ReadWalks();
    LOGI("crowd: %u people", (X86_MEM32(kPeds + 4) - X86_MEM32(kPeds)) / 4);
}

X86_FUNC(sub_00271000) {  // ped_spawner::do_spawn(point, ahead, lane...), this in ecx
    if (!g_mine && Walking(base) && !g_walk[0].frames.empty() && !g_walk[1].frames.empty()) {  // none of its own
        ctx.esp += 4 + 0x28;
        return;
    }
    __imp__sub_00271000(ctx, base);
}

const gpu::far_city::Mover* CrowdFar(uint8_t* base, uint32_t* count) {  // for far_city.cpp
    *count = 0;
    const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0;
    if (!hero || !Active(base)) return nullptr;
    const auto* movers = g_city.Draw(Place(base, hero), X86_MEM8(0x004C1ECC) ? (MomentsNight() ? 34.0f : 0.0f) : 150.0f, count);  // 0: the story wants none around now
    if (!agent::On() || !agent::Knob("crowdtwin")) return movers;
    // each of the game's cars once more, drawn as ours, that much higher
    static std::vector<gpu::far_city::Mover> twins[8];
    static int frame = 0;
    auto& t = twins[frame++ % 8];
    t.clear();
    for (uint32_t a = X86_MEM32(kCars); a && a < X86_MEM32(kCars + 4); a += 4) {
        const uint32_t car = X86_MEM32(a);
        if (!Lives(base, car)) continue;
        const Pose p = PoseOf(base, Car(base, car));
        t.push_back(far_traffic::City::Drawn(LookOf(base, car), {p.at.x, p.at.y + float(agent::Knob("crowdtwin")), p.at.z}, p.ahead));
    }
    *count = uint32_t(t.size());
    return t.data();
}

// agent knob "crowdspeed 1": every two seconds of the host's clock, how far the game's own cars and people went in them
void Speeds(uint8_t* base) {
    using clock = std::chrono::steady_clock;
    static clock::time_point from;
    static std::unordered_map<uint32_t, Vec> was;
    const auto now = clock::now();
    const float took = std::chrono::duration<float>(now - from).count();
    if (took < 2) return;
    for (const uint32_t list : {kCars, kPeds}) {
        std::vector<float> v;
        for (uint32_t at = X86_MEM32(list); at && at < X86_MEM32(list + 4); at += 4) {
            const uint32_t one = X86_MEM32(at), e = !one || X86_MEM8(one + 5) ? 0 : list == kPeds ? Ped(base, one) : Car(base, one);
            if (!e) continue;
            const Vec p = Place(base, e);
            if (auto it = was.find(e); it != was.end() && took < 2.2f) {
                const float s = std::hypot(p.x - it->second.x, p.z - it->second.z) / took;
                if (s > 0.2f && s < 40) v.push_back(s);
            }
            was[e] = p;
        }
        std::sort(v.begin(), v.end());
        if (!v.empty()) agent::Out("crowdspeed %s %d: middle %.2f, most %.2f m/s", list == kPeds ? "people" : "cars", int(v.size()), v[v.size() / 2], v.back());
    }
    from = now;
}

X86_EXTERN_FUNC(__imp__sub_00269390);
void QueueTest(X86Context& ctx, uint8_t* base);  // traffic_queue.cpp
X86_FUNC(sub_00269390) {  // spawnable::advance_traffic_and_peds(seconds)
    float seconds;
    std::memcpy(&seconds, X86_HOST(ctx.esp + 4), 4);
    __imp__sub_00269390(ctx, base);
    if (agent::On() && agent::Knob("crowdspeed") > 0) Speeds(base);
    Traffic(ctx, base, seconds);
    Walkers(ctx, base, seconds);
    if (On()) Log(base), Dump(base), Members(base);
    QueueTest(ctx, base);
}

// who drives that vehicle (its car + 0x10); none: the game alone
const far_traffic::Car* DriverOf(uint8_t* base, uint32_t vehicle) {
    if (g_drivers.empty() || !Active(base) || (agent::On() && agent::Knob("nominds"))) return nullptr;
    const auto it = g_drivers.find(vehicle - 0x10);
    return it == g_drivers.end() || it->second.lane < 0 || X86_MEM32(vehicle + 0x1B8) ? nullptr : &it->second;
}

// traffic::which_way_do_i_go(car). Its lanes forbid most turns to one side, and where nothing else is left it finds no
// way (turn +0x180 stays 0) and stands there for good with all who come after it. Then the driver finds one
X86_EXTERN_FUNC(__imp__sub_00274BF0);
// the driver picks one of the lanes that go on from its own
bool Way(uint8_t* base, uint32_t car, far_traffic::Car d) {
    g_city.Choose(d);
    if (d.next < 0) return false;
    const auto& to = g_city.lanes[size_t(d.next)];
    const int turn = (to.slots[0] - g_city.lanes[size_t(d.lane)].slots[1]) & 3;
    if (!turn) return false;
    X86_MEM32(car + 0x180) = turn == 3 ? 0xFFFFFFFF : uint32_t(turn);  // 2 straight on
    X86_MEM32(car + 0x148) = X86_MEM32(car + 0x14C) = to.id;
    return true;
}

X86_FUNC(sub_00274BF0) {
    const uint32_t car = X86_MEM32(ctx.esp + 4);
    __imp__sub_00274BF0(ctx, base);
    if (!Active(base) || (agent::On() && agent::Knob("nominds")) || X86_MEM32(car + 0x1C8) || X86_MEM32(car + 0x1EC)) return;
    const auto it = g_drivers.find(car);
    if (it == g_drivers.end() || it->second.lane < 0 || X86_MEM32(car + 0x144) != g_city.lanes[size_t(it->second.lane)].id) return;
    if (X86_MEM32(car + 0x180) && X86_MEM32(car + 0x148)) {  // or one across the other lanes
        const auto& on = g_city.lanes[size_t(it->second.lane)].next;
        if (std::find(on.begin(), on.end(), g_city.Find(X86_MEM32(car + 0x148))) != on.end()) return;
    }
    Way(base, car, it->second);
}

// traffic::start_turn(car): may it cross now? The game lets one car at a time onto the next lane and the next one only when
// that is 10 m down it. Ours keep their distance, so they set off one behind the other as long as those ahead get on
X86_EXTERN_FUNC(__imp__sub_00274EB0);
X86_EXTERN_FUNC(__imp__sub_00190E40);
uint32_t g_starts = 0;
X86_FUNC(sub_00274EB0) {
    const uint32_t car = X86_MEM32(ctx.esp + 4);
    g_starts = car;
    __imp__sub_00274EB0(ctx, base);
    g_starts = 0;
    const auto it = g_drivers.find(car);
    if (!uint8_t(ctx.eax)) {  // it has stood at green for long before a full street: another way
        if (it == g_drivers.end() || !DriverOf(base, car + 0x10) || it->second.still < 6 || X86_MEM32(car + 0x1C8) || X86_MEM32(car + 0x1EC)) return;
        const uint32_t had = X86_MEM32(car + 0x148);
        for (int k = 0; k < 4; k++) if (Way(base, car, it->second) && X86_MEM32(car + 0x148) != had) break;
        it->second.still = 3;
        return;
    }
    if (it != g_drivers.end()) {  // those that ask after it in this step know
        const uint32_t state = X86_MEM32(car + 0x160);
        if (const int to = g_city.Find(X86_MEM32(car + (state == 2 || state == 3 ? 0x144 : 0x148))); to >= 0) it->second.lane = to, it->second.s = -20, it->second.next = -1;
    }
}
X86_FUNC(sub_00190E40) {  // traffic_path_lane::is_clogged(), the lane in eax
    const uint32_t lane = ctx.eax;
    __imp__sub_00190E40(ctx, base);
    if (!uint8_t(ctx.eax) || !g_starts || !DriverOf(base, g_starts + 0x10) || X86_MEM32(g_starts + 0x1C8)) return;
    const int16_t queue = int16_t(X86_MEM16(lane + 0x10));
    if (queue >= 0 && X86_MEM16(0x00518908 + uint32_t(queue) * 0x5C) >= 0x11) return;
    const int to = g_city.Find(lane);
    if (to < 0) return;
    const auto& l = g_city.lanes[size_t(to)];
    const Vec at = Place(base, Car(base, g_starts));
    const float mine = -std::hypot(at.x - l.p[0].x, at.z - l.p[0].z);
    for (const auto& [one, d] : g_drivers)
        if (one != g_starts && d.lane == to && d.s < 10 && (d.s - mine < 9 || d.v < 2)) return;
    ctx.eax = 0;
}

// may its driver also want more than the game? The game lets a car crawl at 2 m/s until the one ahead is far off. When that
// one has a driver of ours too it is known where it is, and how to follow it. Not when somebody is in the way (+0x1C3), it
// has come to where it was going (+0x1C0) or waits at a crossing
bool Leads(uint8_t* base, uint32_t car) {
    const uint32_t state = X86_MEM32(car + 0x160);
    if ((state != 2 && state != 3 && state != 0xA && state != 0xB) || X86_MEM8(car + 0x1C3) || X86_MEM8(car + 0x1C0)) return false;
    auto known = [&](uint32_t e) {
        for (const auto& [one, d] : g_drivers) if (Car(base, one) == e) return d.lane >= 0;
        return false;
    };
    uint32_t ahead = Entity(base, X86_MEM32(car + 0x174));
    if (state == 0xA || state == 0xB) {  // on a crossing it minds the last one of its next lane too
        if (ahead && !known(ahead)) return false;
        const uint32_t next = X86_MEM32(car + 0x148);
        const int16_t queue = next ? int16_t(X86_MEM16(next + 0x10)) : int16_t(-1);
        if (queue < 0) return ahead != 0;
        const uint32_t q = 0x00518908 + uint32_t(queue) * 0x5C;
        const int cars = std::min<int>(X86_MEM16(q), 20);
        for (int k = 0; k < cars; k++)
            if (const uint32_t e = Entity(base, X86_MEM32(q + 4 + uint32_t(k) * 4)); e && e != Car(base, car)) {
                if (!known(e)) return false;
                ahead = e;
            }
    }
    return ahead && known(ahead);
}

X86_EXTERN_FUNC(__imp__sub_00277660);
X86_FUNC(sub_00277660) {  // traffic::driver_x_inner(car, seconds, stand, crawl): the last two for the one ahead
    const uint32_t car = X86_MEM32(ctx.esp + 4);
    if (const far_traffic::Car* d = DriverOf(base, car + 0x10); d && d->a > 0.05f && Leads(base, car)) X86_MEM8(ctx.esp + 0xC) = X86_MEM8(ctx.esp + 0x10) = 0;
    __imp__sub_00277660(ctx, base);
}

// The game's two ways to move a car (vehicle.cpp). It goes as fast as the game would have it, or slower if its driver wants
X86_EXTERN_FUNC(__imp__sub_0026D420);
X86_FUNC(sub_0026D420) {  // in sight: vehicle::drive(seconds, throttle -1 to 1, wheel...), this in ebx
    if (MomentsNight()) X86_MEMF32(ctx.esp + 8) = 0, X86_MEMF32(ctx.ebx + 0xC8) = 0;
    // its speed (+0xC8) gains 30 m/s2 times the throttle or loses 37.5; under 0.05 nothing
    if (const far_traffic::Car* d = DriverOf(base, ctx.ebx)) {
        float dt, throttle, v;
        std::memcpy(&dt, X86_HOST(ctx.esp + 4), 4);
        std::memcpy(&throttle, X86_HOST(ctx.esp + 8), 4);
        std::memcpy(&v, X86_HOST(ctx.ebx + 0xC8), 4);
        const float its = throttle > 0.05f ? throttle * 30 : throttle < -0.05f ? throttle * 37.5f : 0;
        if (d->a < its || (d->a > its && Leads(base, ctx.ebx - 0x10))) {
            throttle = d->a < -37.5f * 0.06f ? d->a / 37.5f : 0;
            if (!throttle) v = std::max(0.0f, v + d->a * dt);
            std::memcpy(X86_HOST(ctx.esp + 8), &throttle, 4);
            std::memcpy(X86_HOST(ctx.ebx + 0xC8), &v, 4);
        }
    }
    if (bool stop = false; const float hold = RopeBrake(base, Car(base, ctx.ebx - 0x10), stop)) {
        // ropes: the engine gives 2.2 m/s2 against them, against two or more nothing
        float dt, throttle, v;
        std::memcpy(&dt, X86_HOST(ctx.esp + 4), 4);
        std::memcpy(&throttle, X86_HOST(ctx.esp + 8), 4);
        std::memcpy(&v, X86_HOST(ctx.ebx + 0xC8), 4);
        v = std::max(0.0f, v + ((stop || throttle <= 0 ? 0 : std::min(throttle * 30, 2.2f)) - hold) * dt);
        throttle = std::min(throttle, 0.0f);
        std::memcpy(X86_HOST(ctx.esp + 8), &throttle, 4);
        std::memcpy(X86_HOST(ctx.ebx + 0xC8), &v, 4);
    }
    __imp__sub_0026D420(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_0026DE70);
X86_FUNC(sub_0026DE70) {  // out of it: (seconds, speed to have, place to go to, a quarter of the way to that speed now), this in ebx
    if (MomentsNight()) X86_MEMF32(ctx.esp + 8) = 0, X86_MEMF32(ctx.ebx + 0xC8) = 0;
    if (const far_traffic::Car* d = DriverOf(base, ctx.ebx)) {
        float dt, to, v;
        std::memcpy(&dt, X86_HOST(ctx.esp + 4), 4);
        std::memcpy(&to, X86_HOST(ctx.esp + 8), 4);
        std::memcpy(&v, X86_HOST(ctx.ebx + 0xC8), 4);
        const float mine = std::max(0.0f, v + d->a * dt);
        const float its = X86_MEM8(ctx.esp + 0x18) ? (v * 3 + to) / 4 : to;
        if (mine < its || (mine > its && Leads(base, ctx.ebx - 0x10))) {
            std::memcpy(X86_HOST(ctx.esp + 8), &mine, 4);
            std::memcpy(X86_HOST(ctx.ebx + 0xC8), &mine, 4);
        }
    }
    if (bool stop = false; const float hold = RopeBrake(base, Car(base, ctx.ebx - 0x10), stop)) {
        float dt, to, v;
        std::memcpy(&dt, X86_HOST(ctx.esp + 4), 4);
        std::memcpy(&to, X86_HOST(ctx.esp + 8), 4);
        std::memcpy(&v, X86_HOST(ctx.ebx + 0xC8), 4);
        to = std::min(to, std::max(0.0f, v + ((stop ? 0 : 2.2f) - hold) * dt));
        std::memcpy(X86_HOST(ctx.esp + 8), &to, 4);
        std::memcpy(X86_HOST(ctx.ebx + 0xC8), &to, 4);
    }
    __imp__sub_0026DE70(ctx, base);
}

X86_FUNC(sub_00272C80) {  // traffic::do_spawn(point, ahead, lane, segment, parked, driving), this in ecx
    if (!g_mine && Active(base) && X86_MEM8(ctx.esp + 0x28) && !X86_MEM32(ctx.ecx + 0x1C8)) {  // no cars of its own
        ctx.esp += 4 + 0x28;
        return;
    }
    __imp__sub_00272C80(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00272080);
X86_EXTERN_FUNC(__imp__sub_00271FC0);
X86_FUNC(sub_00272080) {  // traffic::initialize_traffic: more cars than its 30
    const uint32_t before = X86_MEM32(kCars + 4) - X86_MEM32(kCars);
    __imp__sub_00272080(ctx, base);
    const uint32_t cars = (X86_MEM32(kCars + 4) - X86_MEM32(kCars)) / 4;
    if (cars != 30 || before / 4 == cars || !gpu::far_city::Available()) return;
    for (int i = 0; i < kMore; i++) {
        const uint32_t eax = ctx.eax;
        ctx.eax = uint32_t(i % 30);  // which model
        Call(ctx, base, __imp__sub_00271FC0);
        ctx.eax = eax;
    }
    LOGI("crowd: %u cars", (X86_MEM32(kCars + 4) - X86_MEM32(kCars)) / 4);
}

X86_FUNC(sub_00274840) {  // traffic::set_current_lane(lane, place in its queue or -1, leave the old one's), this in edi
    if (g_mine) X86_MEM32(ctx.esp + 8) = uint32_t(g_turn);
    __imp__sub_00274840(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_0026A980);
X86_FUNC(sub_0026A980) {  // spawnable's flags: bit 0, in front of the player. Without it cars are taken away
    const uint32_t one = X86_MEM32(ctx.esp + 4);
    __imp__sub_0026A980(ctx, base);
    if (Active(base) && !X86_MEM8(one + 5)) X86_MEM32(one + 8) |= 1;
}

X86_EXTERN_FUNC(__imp__sub_00348B8F);
X86_FUNC(sub_00348B8F) {  // rand()
    if (!g_dices) return __imp__sub_00348B8F(ctx, base);
    ctx.eax = uint32_t(g_dice[--g_dices]);
    ctx.esp += 4;
}

X86_FUNC(sub_00273090) {  // traffic::un_spawn, this in ecx
    const uint32_t car = ctx.ecx;
    if (const uint32_t e = !X86_MEM8(car + 5) ? Car(base, car) : 0) {
        const Vec p = Place(base, e);
        if (On()) agent::Out("crowd car gone %.1f %.1f %.1f away %.1f flags %X", p.x, p.y, p.z, Away(base, p), X86_MEM32(car + 8));
        if (Active(base) && !Stands(base, car)) Give(base, car);
    }
    __imp__sub_00273090(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00272B40);
X86_FUNC(sub_00272B40) {  // traffic::un_spawn_parked, this in edi: it stays there, drawn only
    const uint32_t car = ctx.edi;
    if (const uint32_t e = Active(base) && !X86_MEM8(car + 5) ? Car(base, car) : 0; e && X86_MEM8(car + 0x210) == 0xFF && g_city.parked.size() < 1500) {
        const Pose p = PoseOf(base, e);
        if (p.up > 0.9f) g_city.parked.push_back({LookOf(base, car), p.at, p.ahead});
    }
    __imp__sub_00272B40(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_002729F0);
X86_FUNC(sub_002729F0) {  // traffic::spawn_at_marker(car), the marker in eax
    const uint32_t car = X86_MEM32(ctx.esp + 4);
    const Vec p = Place(base, ctx.eax);
    if (Active(base))
        for (auto& k : g_city.parked)
            if (!k.real && k.look.type == int(X86_MEM32(car + 0x68)) && std::hypot(p.x - k.at.x, p.z - k.at.z) < 4) {
                Load(k.look);
                k.real = car;
                break;
            }
    __imp__sub_002729F0(ctx, base);
    g_dices = 0;
}

X86_FUNC(sub_002711E0) {  // ped_spawner::un_spawn, this in ecx: walks on as one of ours
    const uint32_t who = ctx.ecx, e = !X86_MEM8(who + 5) ? Ped(base, who) : 0;
    far_traffic::Person p;
    bool goes = false;
    Vec at{};
    if (e) {
        const Pose q = PoseOf(base, e);
        const Walk& w = g_walk[X86_MEM32(who + 0x44) == 2];
        at = q.at;
        if (Walking(base) && !w.frames.empty() && q.up > 0.9f && std::fabs(q.ahead.y) < 0.3f) goes = g_people.Fit(X86_MEM32(who + 0x10), {q.at.x, q.at.y - w.up, q.at.z}, q.ahead, p);
    }
    __imp__sub_002711E0(ctx, base);
    if (On() && e) agent::Out("crowd ped %X %s %d %.1f %.2f %.1f away %.1f", who, goes ? "given" : "gone", X86_MEM8(who + 5), at.x, at.y, at.z, Away(base, at));
    if (!goes || !X86_MEM8(who + 5)) return;
    for (uint32_t i = 0, list = X86_MEM32(kPeds); i < (X86_MEM32(kPeds + 4) - list) / 4; i++) if (X86_MEM32(list + i * 4) == who) p.look = int(i);
    p.around = true;
    g_people.all.push_back(p);
}

void CrowdMesh(uint8_t* base, uint32_t mesh, uint32_t matrix, uint32_t params) {  // nglListAddMesh, from wide_ui.cpp
    if (g_parts && mesh) Parts(base, mesh, matrix, params);
}

// Before the regions are drawn (0x00113CB0) the game lists everybody who thinks (ai_core, list [0x00507AD8]) to count those
// close to the hero: from four on it draws less far. The list 0x005122B0 has room for 32 and its count, 0x00512330, comes
// right after it, unchecked: with more people in the city than the game's own the 33rd landed on the count, and reading
// on from there crashed (comic cut scene, 2026-12-25). Here it gets the 32 nearest the hero, who are the ones that count.
X86_FUNC(sub_00113A80) {
    constexpr uint32_t kList = 0x005122B0, kCount = 0x00512330, kRoomThere = 32;
    // agent knob "ailist N": everybody N times over; below 0 and written without a limit, as the game does it
    const int knob = agent::On() ? int(agent::Knob("ailist")) : 0;
    const uint32_t head = X86_MEM32(0x00507AD8), end = head ? X86_MEM32(head + 4) : 0;
    const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0;
    static std::vector<std::pair<float, uint32_t>> all;
    all.clear();
    if (end)
        for (uint32_t at = X86_MEM32(end); at != end; at = X86_MEM32(at)) {
            const uint32_t core = X86_MEM32(at + 8), body = X86_MEM32(core + 0x64);
            if (X86_MEM32(body + 4) >> 11 & 1) continue;
            float away = 0;
            if (hero) {
                const Vec a = Place(base, body), h = Place(base, hero);
                away = (a.x - h.x) * (a.x - h.x) + (a.y - h.y) * (a.y - h.y) + (a.z - h.z) * (a.z - h.z);
            }
            for (int i = 0; i < std::max(1, std::abs(knob)); i++) all.emplace_back(away, core);
        }
    if (static size_t most = 0; agent::On() && all.size() > most) agent::Out("ailist: %d think", int(most = all.size()));
    if (knob >= 0 && all.size() > kRoomThere) {
        std::nth_element(all.begin(), all.begin() + kRoomThere, all.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        all.resize(kRoomThere);
    }
    X86_MEM32(kCount) = 0;
    for (const auto& [away, core] : all) {
        X86_MEM32(kList + X86_MEM32(kCount) * 4) = core;
        X86_MEM32(kCount)++;
    }
    ctx.esp += 4;  // its ret
}
