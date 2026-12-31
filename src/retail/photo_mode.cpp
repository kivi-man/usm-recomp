// The photo mode's game side: a line of the pause menu (options_page.cpp) opens it, sdk/runtime/app/photo.cpp has its
// panel, controls and photos, gpu/d3d12.cpp what it does to the picture. The game stays paused and drawing; its world is
// drawn from a camera of ours, its 2D (the pause menu) is not drawn, and its menus see no buttons (app::MenuOpen).
//
// The camera entity the frame is drawn from is left as it was but for the call: game::render_world (0x0012C480) reads
// its place from the matrix at [+0x14] (rows: right, up, ahead, position), its flags at +0x08 (bit 28: the matrix is to
// be made again from the parent), its field of view (radians) from the mode's provider at [+0x74] or, without one,
// from +0xC4.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include "app/app.h"
#include "app/photo.h"
#include "core/agent.h"
#include "core/log.h"
#include "cpu/x86_ops.h"

void SubtitlesDraw(X86Context& ctx, uint8_t* base);  // subtitles.cpp
X86_EXTERN_FUNC(__imp__sub_0012C7B0);

bool g_photo_world = false;  // the photo mode's world is being drawn

#ifdef _WIN32
X86_EXTERN_FUNC(__imp__sub_0012C480);
X86_EXTERN_FUNC(__imp__sub_00013D00);  // us_lighting_switch_time_of_day(0 day, 1 night, 2 rain, 3 sunset)

namespace {

namespace photo = app::photo;

constexpr uint32_t kGame = 0x00507844, kWorld = 0x00507490, kOverride = 0x00506E40, kTimeOfDay = 0x004BED70;
float g_reach = 60;  // metres from where the camera started
constexpr float kPi = 3.14159265f;

struct V3 {
    float x, y, z;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

struct Pose {
    V3 at{};
    float yaw = 0, pitch = 0;
};
Pose g_start, g_pose;
int g_time = -1;        // the game's time of day, to be put back; -1: not changed
int g_shown_time = -1;  // the one we last set
std::chrono::steady_clock::time_point g_last;
uint32_t g_camera = 0;  // whose world is drawn

uint32_t Camera(uint8_t* base) {
    const uint32_t game = X86_MEM32(kGame);
    if (const uint32_t c = X86_MEM32(kOverride)) return c;
    return game ? X86_MEM32(game + 0x5C) : 0;
}
V3 Row(uint8_t* base, uint32_t m, int i) {
    const uint32_t a = m + uint32_t(i) * 16;
    return {X86_MEMF32(a), X86_MEMF32(a + 4), X86_MEMF32(a + 8)};
}
void SetRow(uint8_t* base, uint32_t m, int i, V3 v) {
    const uint32_t a = m + uint32_t(i) * 16;
    X86_MEMF32(a) = v.x, X86_MEMF32(a + 4) = v.y, X86_MEMF32(a + 8) = v.z;
}
V3 Ahead(const Pose& p) { return {std::sin(p.yaw) * std::cos(p.pitch), std::sin(p.pitch), std::cos(p.yaw) * std::cos(p.pitch)}; }

void SwitchTime(X86Context& ctx, uint8_t* base, int time) {
    const X86Context kept = ctx;
    ctx.esp = ((ctx.esp - 0x100) & ~15u) - 4;
    X86_MEM32(ctx.esp + 4) = uint32_t(time);
    X86_MEM32(ctx.esp) = 0;
    __imp__sub_00013D00(ctx, base);
    ctx = kept;
}

}  // namespace

// the pause menu's line
void PhotoModeOpen(uint8_t* base, float reach) {
    const uint32_t cam = Camera(base), m = cam ? X86_MEM32(cam + 0x14) : 0;
    if (!m) return;
    const V3 ahead = Row(base, m, 2);
    g_start = {Row(base, m, 3), std::atan2(ahead.x, ahead.z), std::asin(std::clamp(ahead.y, -1.0f, 1.0f))};
    g_pose = g_start, g_reach = reach;
    g_time = g_shown_time = -1;
    g_last = std::chrono::steady_clock::now();
    g_camera = cam;
    // the field of view the frame was drawn with
    const float fov = X86_MEM32(cam + 0x74) ? 0 : X86_MEMF32(cam + 0xC4);
    photo::Enter(fov > 0.1f && fov < 3 ? fov * 180 / kPi : 90);
}

// developer.cpp: where the free camera was last; false: it has not been used
bool PhotoModePlace(float* at) {
    if (g_reach <= 60) return false;
    at[0] = g_pose.at.x, at[1] = g_pose.at.y, at[2] = g_pose.at.z;
    return true;
}

// each frame of the pause (wide_ui.cpp), before the game's own
void PhotoModeFrame(X86Context& ctx, uint8_t* base) {
    if (!photo::On()) {
        if (g_time >= 0) SwitchTime(ctx, base, g_time);
        g_time = -1;
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const float s = std::clamp(std::chrono::duration<float>(now - g_last).count(), 0.0f, 0.1f);
    g_last = now;
    const photo::Motion m = photo::TakeMotion(s);
    if (m.reset) g_pose = g_start;
    Pose& p = g_pose;
    p.yaw = std::remainder(p.yaw + m.yaw, 2 * kPi);
    p.pitch = std::clamp(p.pitch + m.pitch, -1.55f, 1.55f);
    const V3 right{std::cos(p.yaw), 0, -std::sin(p.yaw)};
    p.at = p.at + Ahead(p) * m.ahead + right * m.right + V3{0, 1, 0} * m.up;
    if (const V3 off = p.at - g_start.at; Dot(off, off) > g_reach * g_reach) p.at = g_start.at + off * (g_reach / std::sqrt(Dot(off, off)));

    const int time = photo::GetScene().time - 1;
    if (time != g_shown_time) {
        if (g_time < 0) g_time = int(X86_MEM32(kTimeOfDay));
        g_shown_time = time;
        SwitchTime(ctx, base, time < 0 ? g_time : time);
    }
}

// the game runs again, or loads: never without its own camera
void PhotoModeGone(X86Context& ctx, uint8_t* base) {
    if (photo::On()) photo::Leave();
    if (g_time >= 0) PhotoModeFrame(ctx, base);
}

void RoomView(uint8_t* base, uint32_t camera);  // basement.cpp
void HouseView(const float* eye);                // house.cpp
void EyeLog(uint8_t* base, const float* m);      // basement.cpp
bool RopeViewOn(uint8_t* base, uint32_t camera);   // web_ropes.cpp: over the shoulder while aiming
void RopeViewOff(uint8_t* base, uint32_t camera);
void SuitDamageKnobs();                          // suit_damage.cpp
bool MomentsViewOn(uint8_t* base, uint32_t camera);  // story_moments.cpp
void MomentsViewOff(uint8_t* base);
bool MomentsNoUi();
void MomentsUi(X86Context& ctx, uint8_t* base);
void PeterUi(X86Context& ctx, uint8_t* base);  // peter.cpp
void DeveloperUi(X86Context& ctx, uint8_t* base);  // developer.cpp

X86_FUNC(sub_0012C480) {  // game::render_world(game)
    const uint32_t cam = Camera(base), m = cam ? X86_MEM32(cam + 0x14) : 0;
    if (m) RoomView(base, cam);
    SuitDamageKnobs();
    if (!photo::On() && m && agent::On() && agent::Knob("eyego") > 0) {  // for the tests: drawn from eyex eyey eyez, towards looku lookv lookw
        uint8_t was[64];
        std::memcpy(was, X86_HOST(m), sizeof was);
        const auto knob = [](const char* n) { return float(agent::Knob(n)); };
        const V3 at{knob("eyex"), knob("eyey"), knob("eyez")}, to = V3{knob("looku"), knob("lookv"), knob("lookw")} - at;
        const Pose pose{at, std::atan2(to.x, to.z), std::atan2(to.y, std::hypot(to.x, to.z))};
        const V3 ahead = Ahead(pose), flat{std::cos(pose.yaw), 0, -std::sin(pose.yaw)};
        SetRow(base, m, 0, flat);
        SetRow(base, m, 1, Cross(ahead, flat));
        SetRow(base, m, 2, ahead);
        SetRow(base, m, 3, at);
        const uint32_t flags = X86_MEM32(cam + 8), mode = X86_MEM32(cam + 0x74);
        X86_MEM32(cam + 8) = flags & ~(1u << 28), X86_MEM32(cam + 0x74) = 0;
        HouseView(&at.x);
        __imp__sub_0012C480(ctx, base);
        std::memcpy(X86_HOST(m), was, sizeof was);
        X86_MEM32(cam + 8) = flags, X86_MEM32(cam + 0x74) = mode;
        return;
    }
    if (!photo::On() || !m) {
        const bool aim = m && RopeViewOn(base, cam), ours = m && MomentsViewOn(base, cam);
        if (m) HouseView(reinterpret_cast<const float*>(X86_HOST(m + 0x30))), EyeLog(base, reinterpret_cast<const float*>(X86_HOST(m)));
        __imp__sub_0012C480(ctx, base);
        if (ours) MomentsViewOff(base);
        if (aim) RopeViewOff(base, cam);
        return;
    }
    const photo::Scene scene = photo::GetScene();
    uint8_t was[64];
    std::memcpy(was, X86_HOST(m), sizeof was);
    // agent knob "photogo" N, each new value: the camera "photodist" metres from the hero, "photoangle" degrees round from
    // their front, "photohigh" above their middle, looking at "photolook" above it
    if (static double gone = 0; agent::On() && agent::Knob("photogo") != gone) {
        gone = agent::Knob("photogo");
        const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0, po = hero ? X86_MEM32(hero + 0x14) : 0;
        if (po) {
            const V3 front = Row(base, po, 2);
            const float turn = std::atan2(front.x, front.z) + float(agent::Knob("photoangle")) * kPi / 180, far_off = float(agent::Knob("photodist"));
            const V3 look = Row(base, po, 3) + V3{0, float(agent::Knob("photolook")), 0};
            g_pose.at = Row(base, po, 3) + V3{std::sin(turn) * far_off, float(agent::Knob("photohigh")), std::cos(turn) * far_off};
            const V3 to = look - g_pose.at;
            g_pose.yaw = std::atan2(to.x, to.z);
            g_pose.pitch = std::atan2(to.y, std::hypot(to.x, to.z));
        }
    }
    const uint32_t flags = X86_MEM32(cam + 8), mode = X86_MEM32(cam + 0x74), fov = X86_MEM32(cam + 0xC4);

    const V3 ahead = Ahead(g_pose), flat{std::cos(g_pose.yaw), 0, -std::sin(g_pose.yaw)}, over = Cross(ahead, flat);
    const float r = scene.roll * kPi / 180, c = std::cos(r), s = std::sin(r);
    SetRow(base, m, 0, flat * c - over * s);
    SetRow(base, m, 1, over * c + flat * s);
    SetRow(base, m, 2, ahead);
    SetRow(base, m, 3, g_pose.at);
    X86_MEM32(cam + 8) = flags & ~(1u << 28);
    X86_MEM32(cam + 0x74) = 0;
    X86_MEMF32(cam + 0xC4) = scene.fov * kPi / 180;
    float far_off = 5;
    if (const uint32_t world = X86_MEM32(kWorld))
        if (const uint32_t hero = X86_MEM32(world + 0x230))
            if (const uint32_t po = X86_MEM32(hero + 0x14)) far_off = Dot(Row(base, po, 3) - g_pose.at, ahead);
    photo::SetHero(far_off);
    if (agent::On())
        if (static double dumped = 0; agent::Knob("photolog") != dumped) {
            dumped = agent::Knob("photolog");
            agent::Out("photo camera %.2f %.2f %.2f yaw %.3f pitch %.3f fov %.0f hero %.2f ahead", g_pose.at.x, g_pose.at.y, g_pose.at.z,
                       g_pose.yaw, g_pose.pitch, scene.fov, far_off);
        }

    HouseView(&g_pose.at.x);
    g_photo_world = true;
    __imp__sub_0012C480(ctx, base);
    g_photo_world = false;
    std::memcpy(X86_HOST(m), was, sizeof was);
    X86_MEM32(cam + 8) = flags;
    X86_MEM32(cam + 0x74) = mode;
    X86_MEM32(cam + 0xC4) = fov;
}

X86_FUNC(sub_0012C7B0) {  // game::render_ui (edi the game): the menus, the motion blur, the fades
    if (!photo::On() && !MomentsNoUi()) {
        __imp__sub_0012C7B0(ctx, base);
        MomentsUi(ctx, base);
        PeterUi(ctx, base);
        DeveloperUi(ctx, base);
        return SubtitlesDraw(ctx, base);
    }
    ctx.esp += 4;
}

// crowd.cpp, before a body is drawn
bool PhotoModeHides(bool hero) {
    if (!g_photo_world) return false;
    const photo::Scene s = photo::GetScene();
    return hero ? !s.hero : !s.people;
}
// far_city.cpp: the projection a scene is drawn with
void PhotoModeProjection(float fov, float near_plane, float far_plane) {
    if (!g_photo_world) return;
    
    photo::SetPlanes(near_plane, far_plane);
}
#else
X86_FUNC(sub_0012C7B0) {  // game::render_ui
    __imp__sub_0012C7B0(ctx, base);
    SubtitlesDraw(ctx, base);
}
void PhotoModeFrame(X86Context&, uint8_t*) {}
void PhotoModeGone(X86Context&, uint8_t*) {}
bool PhotoModeHides(bool) { return false; }
void PhotoModeProjection(float, float, float) {}
#endif
