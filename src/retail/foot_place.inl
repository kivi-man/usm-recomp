// The hero's feet on what is under them: part of web_ropes.cpp. The game plays its standing, walking and running as if
// the ground were level at the height of the body's middle, so on a kerb, a stair or a slope one foot is in the ground
// and the other in the air. For the drawing only, over the game's pose: the ground is looked for under each foot, the
// foot goes up or down by how far it is from that level (so a lifted foot stays lifted), the hips come down as far as
// the lower foot needs, thigh and calf bend for it as the knee points already, and the sole turns to the slope.
// Where there is nothing in reach under a foot it is left as the animation has it.
//
// Only in the state the player stands, walks and runs in (ai::run_state); everything else fades it out.
// USM_NOFEET=1 (or the agent knob "nofeet") leaves it off.

struct Feet {
    int runs = 0;       // frames the state is still taken as on
    float on = 0;       // how much of it is shown
    bool fresh = true;  // nothing yet to go on from
    V3 mid;             // the body's middle at the last picture
    float level = 0, hips = 0, hips_v = 0;
    V3 slope{0, 1, 0};
    struct One {
        float d = 0;  // the ground under it, from the level the animation takes
        V3 n{0, 1, 0}, at;
        bool held = false;
    } foot[2];
    double us = 0;
} g_feet;
constexpr float kUp = 0.5f, kDown = 0.6f, kLowest = 0.36f, kHighest = 0.2f, kSteep = 0.6f;
constexpr float kAnkle = 0.12f;   // the ankle over the sole
constexpr float kStands = 0.782f;  // the body's middle over level ground, in the game's own standing

bool FeetWanted(uint8_t* base) {
    static const bool never = std::getenv("USM_NOFEET") != nullptr;
    if (never || (agent::On() && agent::Knob("nofeet") > 0)) return false;
    const uint32_t looks = X86_MEM32(g_hero + 0x8C);
    const bool scene = X86_MEM8(kCutScenes + 0xE1) || X86_MEM8(kCutScenes + 0xE2) || (looks && X86_MEM32(looks + 0x420) == 2);
    return g_feet.runs > 0 && !scene && g_me.on == On::None && g_me.ground && g_me.up.y > 0.95f;
}
bool FeetShown(uint8_t* base) { return g_feet.on > 0 || FeetWanted(base); }

// the turn from one bone to another laid over m
M3 Carried(const M3& m, const M3& from, const M3& to) { return Times(Local(m, from), to); }

// a rise beyond what going that far over the slope it was on, or the one it is on now, makes: a step up or down
float Beyond(float rose, V3 went, V3 n0, V3 n1) {
    const float a = -(n0.x * went.x + n0.z * went.z) / n0.y, b = -(n1.x * went.x + n1.z * went.z) / n1.y;
    return rose < std::min(a, b) ? rose - std::min(a, b) : rose > std::max(a, b) ? rose - std::max(a, b) : 0;
}

// true when the pose was changed
bool PlaceFeet(X86Context& ctx, uint8_t* base, Rig& g, float dt) {
    const auto began = std::chrono::steady_clock::now();
    Feet& s = g_feet;
    bool want = FeetWanted(base);
    const float leg = Len(g.t[g.of(Calf)]) + Len(g.t[g.of(Foot)]);
    if (leg < 0.9f || leg > 1.06f) want = false;  // another's body
    const V3 mid = Read(base, X86_MEM32(g_hero + 0x14) + 0x30);
    Hit under;
    V3 slope{0, 1, 0};
    float level = mid.y - kStands;
    const bool middle = Ray(ctx, base, mid, mid - V3{0, kStands + kDown, 0}, under) && under.n.y > kSteep;
    if (middle && std::fabs(under.at.y - level) < 0.25f) slope = under.n;
    const V3 moved = mid - s.mid;
    if (std::fabs(moved.y) > 1.5f || Len(V3{moved.x, 0, moved.z}) > 3) s.fresh = true;
    // the body goes up a kerb at once: what is shown goes on from where it was
    const float rose = level - s.level, jump = Beyond(rose, moved, s.slope, slope);
    s.mid = mid, s.level = level, s.slope = slope;

    float to[2], lift[2], flat[2];
    V3 n[2];
    bool held[2] = {}, close = middle && std::fabs(under.at.y - level) < 0.15f;
    for (int k = 0; k < 2; k++) {
        const V3 ankle = g.pos(Foot, k), toe = g.pos(Toe, k);
        lift[k] = std::max(0.0f, std::min(ankle.y - kAnkle, toe.y - 0.03f) - level);
        flat[k] = 1 - Smooth((lift[k] - 0.04f) / 0.16f);
        V3 ahead{toe.x - ankle.x, 0, toe.z - ankle.z};
        ahead = Unit(ahead, g_me.facing) * std::max(0.1f, Len(ahead)) * 1.45f;  // the tip of the toes
        // a foot in the air looks where it is going, to be over the kerb before it is there
        V3 v = s.fresh || dt <= 0 ? V3{} : (V3{ankle.x, 0, ankle.z} - V3{s.foot[k].at.x, 0, s.foot[k].at.z}) * (0.07f / dt);
        const float fast = Len(v), reach = std::clamp(fast - 0.03f, 0.0f, 0.45f);  // one that stands does not move
        v = fast > 1e-4f ? v * (reach / fast) : V3{};
        const V3 tip = V3{ankle.x, 0, ankle.z} + ahead + v;
        to[k] = 0, n[k] = {0, 1, 0};
        if (!want) continue;
        Hit a, b;
        auto look = [&](V3 p, Hit& h) {
            return Ray(ctx, base, {p.x, level + kUp, p.z}, {p.x, level - kDown, p.z}, h) && h.n.y > kSteep;
        };
        const bool heel = look(ankle, a), toes = look(tip, b);
        if (!heel && !toes) continue;
        held[k] = true;
        const float run = Len(V3{tip.x - ankle.x, 0, tip.z - ankle.z});
        if (heel && toes && std::fabs(b.at.y - a.at.y) < run * 0.7f && flat[k] > 0.5f) {  // it lies on it whole
            to[k] = a.at.y - level;
            const V3 f = Unit(b.at - a.at), side = Unit(Cross(Mix(a.n, b.n, 0.5f), f), {1, 0, 0});
            n[k] = Unit(Cross(f, side));
            to[k] += kAnkle * (1 / std::max(0.6f, n[k].y) - 1);
        } else {  // on an edge: level, on the higher side
            const Hit& h = !toes || (heel && a.at.y >= b.at.y) ? a : b;
            to[k] = h.at.y - level;
            n[k] = h.n;
        }
        if (std::fabs(to[k]) < 0.15f) close = true;
    }
    if (!close) want = false;  // the body stands on something else: a car
    const float before = s.on;
    s.on = std::clamp(s.on + (want ? dt / 0.16f : -dt / 0.12f), 0.0f, 1.0f);
    if (s.on <= 0) {
        s.fresh = true;
        return false;
    }
    if (before <= 0) s.fresh = true;

    // the hips: as low as the foot on the ground needs, up only with both
    if (want) {
        float hips = 9;
        for (int k = 0; k < 2; k++) hips = std::min(hips, held[k] ? to[k] * flat[k] : 0.0f);
        hips = std::clamp(hips, -kLowest, kHighest);
        s.hips = s.fresh ? hips : std::clamp(s.hips - jump, -0.6f, 0.6f);
        if (s.fresh) s.hips_v = 0;
        for (int i = 0; i < 4; i++) {  // a spring that does not swing over
            s.hips_v += ((hips - s.hips) * 196 - s.hips_v * 28) * dt / 4;
            s.hips += s.hips_v * dt / 4;
        }
        for (int k = 0; k < 2; k++) {
            Feet::One& f = s.foot[k];
            const V3 ankle = g.pos(Foot, k), went = ankle - f.at;
            const float aim = held[k] ? to[k] : s.hips;
            if (s.fresh) {
                f.d = aim, f.n = n[k];
            } else {  // it goes on along the slope it was on
// from the level to where the ground went on to under it
                const float gone = held[k] && f.held ? to[k] - f.d + rose : 0;  // the ground's own rise from the shown one
                f.d = std::clamp(f.d - (held[k] && f.held ? rose - (gone - Beyond(gone, went, f.n, n[k])) : jump), -0.6f, 0.6f);
                f.d += (aim - f.d) * Toward(aim > f.d ? 24.0f : 15.0f, dt);
                f.n = Unit(Mix(f.n, n[k], Toward(16, dt)));
            }
            f.at = ankle, f.held = held[k];
        }
        s.fresh = false;
    } else {
        for (int k = 0; k < 2; k++) s.foot[k].at = g.pos(Foot, k);
    }

    const float w = Smooth(s.on);
    const Rig was = g;
    if (std::fabs(s.hips) * w > 0.001f || std::fabs(s.foot[0].d) * w > 0.001f || std::fabs(s.foot[1].d) * w > 0.001f || s.foot[0].n.y < 0.999f || s.foot[1].n.y < 0.999f) {
        for (int i = 0; i < g.n; i++) g.p[i].y += s.hips * w;
        for (int k = 0; k < 2; k++) {
            const int a = g.of(Thigh, k), b = g.of(Calf, k), c = g.of(Foot, k), t = g.of(Toe, k);
            const V3 hip = was.p[a], ankle = was.p[c], way = Unit(ankle - hip), fore = Unit(was.r[c].z * -1);
            const V3 pole = Off(was.p[b] - hip, way) + Unit(Off(fore, way)) * 0.03f;  // as the knee points, a straight one forwards
            // how the same bend would have made the pose there was, so that nothing changes where nothing is to
            const V3 up{0, s.hips * w, 0};
            g.bend(a, b, c, ankle + up, pole);
            const M3 thigh = g.r[a], calf = g.r[b];
            g.bend(a, b, c, ankle + V3{0, s.foot[k].d * w, 0}, pole);
            g.r[a] = Carried(was.r[a], thigh, g.r[a]);
            g.place(b);
            g.r[b] = Carried(was.r[b], calf, g.r[b]);
            g.place(c);
            // the sole: whole when it is down, less the higher it is
            const V3 n1 = Unit(Mix({0, 1, 0}, s.foot[k].n, w * (0.25f + 0.75f * flat[k])));
            const V3 axis = Cross({0, 1, 0}, n1);
            const float sine = Len(axis);
            auto turned = [&](const M3& m) {
                if (sine < 1e-4f) return m;
                const V3 x = axis * (1 / sine);
                const float by = std::min(0.6f, std::asin(std::min(1.0f, sine)));
                return M3{Rot(m.x, x, by), Rot(m.y, x, by), Rot(m.z, x, by)};
            };
            g.put(c, turned(was.r[c]));
            g.put(t, turned(was.r[t]));
        }
        g.finish();
        g.bake();
    }
    s.us += (std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - began).count() - s.us) * 0.05;
    if (agent::On() && agent::Knob("feetlog") > 0) {
        static int beat = 0;
        if (beat++ % int(agent::Knob("feetlog")) == 0)
            agent::Out("feet: on %.2f y %.3f under %.3f hips %.3f | L to %.3f d %.3f lift %.3f held %d ny %.2f y %.3f | R to %.3f d %.3f lift %.3f held %d ny %.2f y %.3f | %.0f us",
                       s.on, mid.y, middle ? mid.y - under.at.y : -1, s.hips, to[0], s.foot[0].d, lift[0], held[0], s.foot[0].n.y, g.pos(Foot, 0).y, to[1], s.foot[1].d, lift[1], held[1], s.foot[1].n.y, g.pos(Foot, 1).y, s.us);
    }
    return true;
}
