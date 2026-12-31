// How the hero moves on a rope: part of web_ropes.cpp. The whole body is worked out here, bone by bone, from a few
// springs and the rope itself, and shown instead of the game's own animation; what the hands do on the ground (a shot,
// a held rope, reeling, tying) is laid over the game's. Every change from one to another runs out over a third of a
// second. Everything goes by time, so 30 and 60 pictures a second look alike.
//
// The skeleton (3ds Max Biped): a bone's x axis points from its child to it, y is the axis its joint bends about (first
// half cross second half, for arms and legs), z = x cross y. Pelvis, spine and head: x down, y left, z back.
// Fingers bend about -y, the palm looks along -z. Forward cross up is minus right in the game's axes.

#include "rig.inl"

struct Kept {
    uint32_t at;
    uint8_t m[64];
};
std::vector<Kept> g_kept;
uint32_t g_skeleton = 0, g_bones_were = 0;

struct Motion {
    float idle = 0, perch = 0, speed = 0, phase = 0, clock = 0;
    int lead = 0;
    float dip = 0, dip_v = 0;
    // hanging: where each hand holds, metres along the rope; how far along its reach it is, under 0 it holds
    float hold[2] = {}, from[2] = {}, reach[2] = {-1, -1}, mid = 0, yaw = 0, hips = 0, spin = 0, spin_v = 0;
    V3 pivot, pivot_v, body, body_v, legs, legs_v;
    V3 line[2];
    float held[2] = {}, reel = 0, reel_phase = 0;
    // fading from what was shown before
    int style = 0;
    float facing = 0, fade = 9, fade_time = 0.35f;
    bool shown = false;
    std::vector<Quat> last, off;
    V3 last_hips, off_hips, middle;
    uint32_t hero = 0;
} g_go;

float Wobble(float t) { return 0.55f * std::sin(1.7f * t) + 0.3f * std::sin(2.9f * t + 1) + 0.15f * std::sin(4.7f * t + 2); }

Axes Gaze(const Axes& chest, V3 look, float down) {  // the head: that way, as far as the neck lets it
    look = Unit(V3{look.x, 0, look.z}, chest.f);
    const Axes flat = Level(chest.f);
    const float a = std::clamp(std::atan2(Dot(look, flat.s), Dot(look, flat.f)), -1.05f, 1.05f);
    return flat.turned(down, 0, a);
}

// ---- on a tight rope

void PoseWalk(Rig& g, const Rope& r, float dt) {
    Motion& m = g_go;
    const Axes way = Level(g_me.facing);
    const float size = (Len(g.t[g.of(Calf)]) + Len(g.t[g.of(Foot)])) / 0.98f, ahead = Dot(r.b - r.a, way.f) < 0 ? -1.0f : 1.0f;
    m.speed += (std::fabs(g_me.speed) - m.speed) * Toward(9, dt);
    const float v = m.speed, go = Smooth((v - 0.1f) / 0.6f), run = Smooth((v - 2.4f) / 3);
    m.idle = v > 0.35f || g_aiming || g_held[0] || g_held[1] ? 0 : m.idle + dt;
    m.perch += ((m.idle > 2.6f ? 1.0f : 0.0f) - m.perch) * Toward(m.idle > 0 ? 4.0f : 9.0f, dt);
    const float perch = m.perch;
    const float circle = (0.95f + 0.44f * v) * size, stance = std::clamp(0.66f - 0.075f * v, 0.26f, 0.64f), travel = circle * stance;
    m.phase = Fraction(m.phase + v * dt / circle);
    m.dip_v += (-62 * m.dip - 9.5f * m.dip_v) * dt, m.dip += m.dip_v * dt;
    m.dip = std::clamp(m.dip, -0.42f, 0.08f);

    // where the feet are, along the rope from the body
    float along[2], lift[2], heel[2], aside[2];
    for (int k = 0; k < 2; k++) {
        const float at = Fraction(m.phase + 0.5f * float(k));
        if (at < stance) {
            const float u = at / stance;
            along[k] = travel * (0.45f - u);
            lift[k] = aside[k] = 0;
            heel[k] = 0.12f * (1 - Smooth(u * 4)) + Smooth((u - 0.5f) * 2) * Lerp(0.6f, 0.95f, run);
        } else {
            const float q = (at - stance) / (1 - stance), high = std::sin(3.14159f * q);
            along[k] = travel * Lerp(-0.55f, 0.45f, Smooth(q));
            lift[k] = high * (0.09f + 0.045f * v) * size + run * 0.12f * std::sin(3.14159f * std::min(1.0f, q * 1.6f));
            aside[k] = high * Lerp(0.12f, 0.07f, run);
            heel[k] = Lerp(Lerp(0.6f, 0.95f, run) + run * 0.5f * std::sin(3.14159f * std::min(1.0f, q * 2)), 0.12f, Smooth(q * 1.2f));
        }
    }
    if (go > 0.8f) m.lead = along[1] > along[0];
    const float shuffle = 4 * go * (1 - go);
    for (int k = 0; k < 2; k++) {
        const bool front = k == m.lead;
        along[k] = Lerp((front ? Lerp(0.15f, 0.2f, perch) : Lerp(-0.2f, -0.17f, perch)) * size, along[k], go);
        lift[k] = lift[k] * go + (front ? 0 : 0.05f * shuffle);
        aside[k] *= go;
        heel[k] = Lerp(front ? 0.05f : Lerp(0.1f, 0.65f, perch), heel[k], go);
    }

    const float sway = Wobble(m.clock) * Lerp(1, 0.45f, std::max(perch, run)), breath = std::sin(m.clock * 1.9f);
    const float push = std::clamp(Dot(g_me.v, way.s) * 0.12f, -0.35f, 0.35f);  // the rope goes sideways under them
    const float step = std::cos(12.5664f * (m.phase - stance * 0.5f)), turn = std::sin(6.28318f * (m.phase + 0.25f - stance * 0.5f)) * go;
    const float drop = -std::min(0.0f, m.dip);
    float high = Lerp(1.04f, Lerp(1.035f, 0.93f, Smooth((v - 1.5f) / 4)), go);
    high = Lerp(high, 0.42f, perch) + go * step * Lerp(0.016f, -0.04f, Smooth((v - 1.5f) / 2)) + 0.004f * breath + m.dip;
    const V3 hips = g_me.x + V3{0, std::max(0.33f, high) * size, 0} + way.s * (0.022f * sway) + way.f * (Lerp(-0.03f, -0.1f, perch) - drop * 0.15f + go * 0.03f);
    const float pitch = Lerp(Lerp(0.05f, Lerp(0.08f, 0.24f, run), go), 0.75f, perch) + drop * 1.3f + 0.012f * breath;
    const Axes pelvis = way.turned(pitch * Lerp(0.6f, 0.35f, perch), 0.05f * sway - push * 0.5f, turn * 0.16f + (1 - go) * (m.lead ? -0.3f : 0.3f) * (1 - perch * 0.4f));
    const Axes top = way.turned(pitch, -0.10f * sway - push, turn * -Lerp(0.12f, 0.26f, run) + (1 - go) * (m.lead ? -0.12f : 0.12f));
    const V3 look = go > 0.5f ? way.f : Unit(Mix(way.f, Unit(V3{g_ahead.x, 0, g_ahead.z}, way.f), 0.7f), way.f);
    g.trunk(hips, pelvis, top, Gaze(top, look, Lerp(0.14f, 0.05f, run) + 0.05f * perch), 0.06f, 0.06f);

    const float len = std::max(1e-3f, r.len);
    for (int k = 0; k < 2; k++) {
        const V3 on = r.at(g_me.t + along[k] * ahead / len);
        const bool front = k == m.lead;
        const float out = Lerp(front ? Lerp(0.12f, 0.3f, perch) : Lerp(0.6f, 0.55f, perch), Lerp(0.16f, 0.04f, run), go);
        const V3 toes = Unit(way.f * std::cos(out) + way.out(k) * std::sin(out));
        const V3 pole = way.f * Lerp(1, 0.75f, perch) + way.out(k) * Lerp(front ? 0.12f : 0.4f, 1.0f, perch);
        g.step(k, on + V3{0, lift[k] - 0.015f, 0} + way.out(k) * aside[k] + toes * 0.05f, toes, heel[k], pole);
    }
    for (int k = 0; k < 2; k++) {
        const float side = k ? 1.0f : -1.0f, tilt = (0.10f * sway + push * 0.5f + 0.05f * Wobble(m.clock * 1.3f + 5)) * side;
        const float swing = turn * side;  // against the leg of that side
        const V3 from = g.pos(Upper, k);
        // out for the balance; in a run bent and pumping
        V3 to = way.out(k) * 0.45f + V3{0, -0.02f + tilt + drop * 0.7f, 0} + way.f * (0.02f - 0.08f * swing);
        to = Mix(to, way.out(k) * 0.27f + V3{0, -0.24f - 0.07f * swing, 0} + way.f * (0.10f - 0.27f * swing), run);
        V3 wrist = from + to;
        float down = 0;
        if (perch > 0.01f) {
            if (k != m.lead) {  // the hand of the back foot's side on the rope before them
                const V3 on = r.at(g_me.t + 0.47f * ahead / len) + V3{0, 0.07f, 0} - way.f * 0.05f;
                wrist = Mix(wrist, on, perch), down = perch;
            } else {
                wrist = Mix(wrist, from + way.out(k) * 0.40f + V3{0, -0.05f + tilt * 0.5f, 0} + way.f * 0.18f, perch);
            }
        }
        g.arm(k, wrist, V3{0, -0.7f, 0} - way.f * (0.35f + 0.3f * run) + way.out(k) * (run * 0.4f + down));
        const V3 flat = Unit(V3{0, -0.8f, 0} + way.f * 0.35f);
        const V3 fore = g.forward(k);
        if (down > 0.5f) g.hand(k, way.f * 0.9f + V3{0, -0.45f, 0}, V3{0, -1, 0});
        else g.hand(k, fore + V3{0, 0.25f * (1 - run), 0}, Mix(flat, g.rest(k), run));
        g.fingers(k, 0.12f + 0.4f * run, 0.2f + 0.4f * run, 0.15f + 0.4f * run);
    }
}

// ---- under a rope

void PoseHang(Rig& g, const Rope& r, float dt) {
    Motion& m = g_go;
    const bool one = g_me.on == On::One;
    const Axes way = Level(g_me.facing);
    const float ahead = Dot(r.b - r.a, way.f) < 0 ? -1.0f : 1.0f, len = std::max(1e-3f, r.len), here = g_me.t * len;
    const float arm = (Len(g.t[g.of(Fore)]) + Len(g.t[g.of(Hand)])) / 0.55f;
    m.speed += (std::fabs(g_me.speed) - m.speed) * Toward(9, dt);
    const float v = m.speed, go = one ? 0 : Smooth((v - 0.1f) / 0.6f), breath = std::sin(m.clock * 1.8f);

    float held[2] = {1, 1};
    if (!one) {
        // one hand holds while the one behind lets go and reaches past it
        const float to = g_me.speed * (Dot(r.b - r.a, Tangent(r)) < 0 ? -1.0f : 1.0f), dir = to < 0 ? -1.0f : 1.0f;
        const bool moving = std::fabs(to) > 0.15f;
        for (int k = 0; k < 2; k++)
            if (std::fabs(m.hold[k] - here) > 0.9f) m.hold[k] = here + (k ? -0.2f : 0.2f) * ahead, m.reach[k] = -1;
        if (m.reach[0] < 0 && m.reach[1] < 0) {
            const int k = (m.hold[0] - m.hold[1]) * dir > 0;  // the one behind
            const float gap = std::fabs(m.hold[0] - m.hold[1]);
            if ((moving && (m.hold[k] - here) * dir < -(0.17f + 0.03f * v)) || (!moving && (gap < 0.25f || std::fabs((m.hold[0] + m.hold[1]) / 2 - here) > 0.14f)))
                m.reach[k] = 0, m.from[k] = m.hold[k];
        }
        for (int k = 0; k < 2; k++) {
            if (m.reach[k] < 0) continue;
            m.reach[k] += dt / std::clamp(0.46f / std::max(0.1f, v), 0.19f, 0.36f);
            const float side = m.from[k] > m.hold[!k] ? 1.0f : -1.0f;
            const float aim = moving ? here + dir * (0.31f + 0.02f * v) : m.hold[!k] + (std::fabs(m.hold[!k] - here) > 0.05f ? (here > m.hold[!k] ? 1.0f : -1.0f) : side) * 0.4f;
            m.hold[k] = Lerp(m.from[k], aim, Smooth(m.reach[k]));
            held[k] = std::max({0.0f, 1 - m.reach[k] * 6, (m.reach[k] - 0.86f) / 0.14f});
            if (m.reach[k] >= 1) m.reach[k] = -1, held[k] = 1;
        }
        const float w0 = 0.2f + held[0], w1 = 0.2f + held[1];
        m.mid += (((m.hold[0] - here) * w0 + (m.hold[1] - here) * w1) / (w0 + w1) - m.mid) * Toward(11, dt);
        m.mid = std::clamp(m.mid, -0.4f, 0.4f);
    } else {
        m.mid = 0;
    }

    // the body follows what it hangs on, the legs the body
    const V3 rope = Unit(r.b - r.a, way.f);
    const V3 pivot = g_me.x + Unit(V3{rope.x, 0, rope.z}, way.f) * (m.mid * 0.6f);
    V3 pv = (pivot - m.pivot) * (1 / dt);
    if (Len(pv) > 30) pv = m.pivot_v;
    m.pivot = pivot;
    const V3 smooth = Mix(m.pivot_v, pv, Toward(14, dt));
    V3 pull = (smooth - m.pivot_v) * (1 / dt);
    m.pivot_v = smooth;
    pull.y = 0;
    if (const float a = Len(pull); a > 25) pull = pull * (25 / a);
    for (int turn = 0, turns = std::max(1, int(std::ceil(dt * 120))); turn < turns; turn++) {
        const float d = dt / float(turns);
        m.body_v = m.body_v + (m.body * -15 - m.body_v * 1.9f - pull * 0.75f) * d;
        m.body = m.body + m.body_v * d;
        m.legs_v = m.legs_v + ((m.body * 1.25f - m.legs) * 42 - m.legs_v * 4.5f - pull * 0.5f) * d;
        m.legs = m.legs + m.legs_v * d;
        m.spin_v += (-2.2f * m.spin - 0.7f * m.spin_v + 0.9f * Dot(m.body_v, way.s)) * d;
        m.spin = std::clamp(m.spin + m.spin_v * d, -1.2f, 1.2f);
    }
    for (V3* x : {&m.body, &m.legs})
        if (const float a = Len(*x); a > 0.75f) *x = *x * (0.75f / a);

    // left ahead of right turns the body to the right
    float yaw = one ? 0.35f * std::sin(m.clock * 0.45f) + m.spin + (g_me.hand ? -0.3f : 0.3f) : std::clamp((m.hold[0] - m.hold[1]) * ahead / 0.42f, -1.3f, 1.3f) * 0.72f;
    m.yaw += (yaw - m.yaw) * Toward(one ? 5.0f : 16.0f, dt);
    m.hips += (m.yaw * 0.55f - m.hips) * Toward(7, dt);
    const float lone = one ? (g_me.hand ? -0.2f : 0.2f) : 0, load = one ? 0 : (held[0] - held[1]) * 0.09f;
    const V3 up = Unit(V3{0, 1, 0} - m.body + way.f * 0.04f);
    const Axes line = Upwards(up, way.f);
    const float curl = 0.05f * go - 0.04f;
    const Axes top = line.turned(curl, lone - load, m.yaw + 0.0f), pelvis = line.turned(curl + 0.06f + 0.1f * go, lone * 1.1f + load * 1.2f, m.hips);
    const V3 seen = go > 0.4f ? way.f : Unit(Mix(top.f, Unit(V3{g_ahead.x, 0, g_ahead.z}, way.f), 0.6f), way.f);
    const Axes head = Gaze(top, seen, go > 0.4f ? -0.12f : 0.12f + 0.08f * std::sin(m.clock * 0.6f));
    const float lift0 = one ? (g_me.hand ? -0.05f : 0.6f) : 0.42f + 0.12f * (1 - held[0]), lift1 = one ? (g_me.hand ? 0.6f : -0.05f) : 0.42f + 0.12f * (1 - held[1]);
    // hung by the shoulders: the holding arm pulls them up a little while the other reaches
    const float busy = std::max(m.reach[0], m.reach[1]), pulls = busy < 0 ? 0 : std::sin(3.14159f * busy);
    const float below = (one ? 0.585f : 0.50f - 0.055f * pulls + 0.03f * go) * arm + 0.006f * breath;
    g.trunk({}, pelvis, top, head, lift0, lift1);
    const V3 from = one ? g.pos(Upper, g_me.hand) : (g.pos(Upper, 0) + g.pos(Upper, 1)) * 0.5f;
    g.trunk(pivot - up * below - from, pelvis, top, head, lift0, lift1);

    for (int k = 0; k < 2; k++) {
        if (one && k != g_me.hand) {  // loose, a little behind
            const V3 loose = Unit(up * -1 + m.legs * 0.8f);
            g.arm(k, g.pos(Upper, k) + (loose * 0.5f + top.out(k) * (0.15f + 0.03f * breath) + top.f * 0.07f) * arm, top.f * -1 + top.out(k) * 0.3f);
            g.relaxed(k, 0.35f);
            continue;
        }
        V3 at = g_me.x, line_at;
        if (one) {
            const int i = std::clamp(r.k >= 0 ? r.k : int(std::lround(g_me.t * kSeg)), 1, kSeg - 1);
            line_at = r.pinned() ? r.p[i + 1] - r.p[i - 1] : r.p[i] - r.p[i - 1];
        } else {
            at = r.at(m.hold[k] / len);
            line_at = r.at((m.hold[k] + 0.12f) / len) - r.at((m.hold[k] - 0.12f) / len);
        }
        line_at = Unit(line_at, way.f);
        const V3 aim = Unit(Off(V3{0, 1, 0} + way.f * 0.08f, line_at), way.f);
        V3 palm = Unit(Cross(aim, line_at));
        const V3 inward = way.out(!k) + way.f * 0.15f;
        if (Dot(palm, inward) < 0) palm = palm * -1;
        if (m.reach[k] >= 0 && !one) {
            const float high = std::sin(3.14159f * std::clamp(m.reach[k], 0.0f, 1.0f));
            at = at + V3{0, 0.07f * high, 0} + way.out(k) * (0.10f * high);
        }
        g.arm(k, at - aim * 0.068f - palm * 0.03f, top.out(k) * 0.75f + top.f * 0.55f);
        g.grip(k, line_at, aim, palm, one ? 1.0f : held[k]);
    }

    const V3 hang = Unit(V3{0, 1, 0} - m.legs);
    const Axes legs = Upwards(hang, pelvis.f);
    const float lead = std::clamp((m.hold[1] - m.hold[0]) * ahead / 0.42f, -1.2f, 1.2f) * go;
    for (int k = 0; k < 2; k++) {
        const bool bent = one ? k != g_me.hand : k == 0;
        const float slow = 0.04f * std::sin(m.clock * 1.1f + float(k) * 2.1f);
        const float pitch = (bent ? 0.34f : 0.08f) + slow + lead * (k ? -0.24f : 0.24f) + 0.12f * go, flex = (bent ? 0.8f : 0.36f) + slow + 0.25f * go;
        g.hang(k, legs, one && bent ? pitch + 0.15f : pitch, 0.06f, one && bent ? flex + 0.25f : flex);
    }
}

// ---- what the hands do besides

void PoseShot(Rig& g, int k, float a) {
    const Rig was = g;
    const Axes body = Level(g_me.facing);
    const V3 to = Unit(g_shot - g.pos(Upper, k), body.f);
    const float w = Smooth(a / 0.035f) * (1 - Smooth((a - 0.36f) / 0.26f));
    // the shoulder goes with it
    const float turn = std::clamp(std::atan2(Dot(to, body.s), Dot(to, body.f)), -1.0f, 1.0f) * 0.3f + (k ? -0.22f : 0.22f);
    for (const int part : {Spine1, Spine2}) {
        const int i = g.of(part);
        const M3 m = g.r[i];
        const float by = turn * (part == Spine1 ? 0.5f : 1.0f);
        g.put(i, {Rot(m.x, body.u, by), Rot(m.y, body.u, by), Rot(m.z, body.u, by)});
    }
    g.finish();
    const float out = Lerp(0.27f, 0.54f, Smooth((a - 0.005f) / 0.065f)) - 0.07f * Smooth((a - 0.12f) / 0.05f) * (1 - Smooth((a - 0.17f) / 0.15f));
    const float kick = 0.16f * Smooth((a - 0.1f) / 0.05f) * (1 - Smooth((a - 0.18f) / 0.2f));
    const V3 way = Unit(to + V3{0, kick, 0});
    g.arm(k, g.pos(Upper, k) + way * out, V3{0, -1, 0} + body.out(k) * 0.45f);
    const V3 up = Unit(Off({0, 1, 0}, way), body.f * -1);
    const float back = 0.55f * Smooth((a - 0.01f) / 0.05f);
    g.hand(k, way * std::cos(back) - up * std::sin(back), up * std::cos(back) + way * std::sin(back));
    const float shut = Smooth((a - 0.34f) / 0.12f);  // then it takes hold of the web
    g.fingers(k, 0.05f + 0.8f * shut, 0.95f, shut * 0.9f);
    g.mix(was, w);
}

void PoseHeld(Rig& g, float dt) {
    Motion& m = g_go;
    const Rope* rope[2] = {g_held[0], g_held[1]};
    const bool free = g_me.on == On::Walk || (g_me.on == On::None && g_me.ground);
    int wound = 0;
    for (const Rope* r : rope) wound = r && !r->flying && free && g_reeling ? g_reeling : wound;
    m.reel += ((wound ? 1.0f : 0.0f) - m.reel) * Toward(8, dt);
    if (wound) m.reel_phase = Fraction(m.reel_phase - float(wound) * dt * 1.25f);
    const float turn = 6.28318f * m.reel_phase;
    for (int k = 0; k < 2; k++) {
        const bool shot = g_shooting[k] > 0 && kShotTime - g_shooting[k] < 0.36f;
        const float want = !rope[k] || rope[k]->flying || shot || !free ? 0.0f : 1.0f;
        m.held[k] += (want - m.held[k]) * Toward(10, dt);
        if (!rope[k] || m.held[k] < 0.01f) continue;
        const Rig was = g;
        const Axes body = Level(g_me.facing);
        // where the rope goes, without its shaking
        const V3 goes = Unit(rope[k]->p[kSeg - 6] - g.pos(Upper, k), body.f);
        m.line[k] = m.held[k] < 0.15f ? goes : Unit(Mix(m.line[k], goes, Toward(9, dt)), goes);
        const V3 line = m.line[k];
        // pulled past the hip, given out from it
        const float stroke = std::cos(turn + (rope[!k] ? 3.14159f * float(k) : 0)) * m.reel, lean = m.reel * (g_reeling < 0 ? 0.16f : 0.05f);
        const float away = std::clamp(Dot(line, body.f), -1.0f, 1.0f);
        for (const int part : {Spine1, Spine2}) {
            const int i = g.of(part);
            const M3 b = g.r[i];
            const float half = part == Spine1 ? 0.5f : 1.0f, by = half * stroke * (k ? -0.2f : 0.2f), tip = -half * lean * away;
            auto moved = [&](V3 x) { return Rot(Rot(x, body.u, by), body.s, tip); };
            g.put(i, {moved(b.x), moved(b.y), moved(b.z)});
        }
        g.finish();
        const V3 rest = Unit(line * 0.75f + V3{0, -0.55f, 0} + body.out(k) * 0.22f + body.f * 0.35f) * 0.40f;
        const V3 wrist = g.pos(Upper, k) + rest + line * (0.13f * stroke) - V3{0, 0.07f * m.reel, 0};
        g.arm(k, wrist, V3{0, -0.8f, 0} - body.f * 0.5f + body.out(k) * 0.35f);
        g.chest = body;
        g.grip(k, line, g.forward(k), g.rest(k), 1);
        g.mix(was, m.held[k]);
        if (!rope[!k] && m.reel > 0.01f && g_shooting[!k] <= 0) {  // the free hand helps along the same rope
            const Rig before = g;
            const int o = !k;
            const V3 at = g.palm(k) + line * (0.24f - 0.13f * std::cos(turn));
            const V3 aim = g.pos(Upper, o);
            g.arm(o, at - Unit(at - aim) * 0.08f, V3{0, -0.8f, 0} + body.out(o) * 0.6f);
            g.grip(o, line, g.forward(o), g.rest(o), 0.55f + 0.45f * Smooth(0.5f + std::sin(turn) * float(-g_reeling)));
            g.mix(before, m.reel * m.held[k]);
        }
    }
}

void PoseTie(Rig& g, float a) {
    const Rig was = g;
    const Axes body = Level(g_me.facing);
    const float w = Smooth(a / 0.11f) * (1 - Smooth((a - 0.27f) / 0.35f));
    const int k = Dot(g_tied_at - g.pos(Pelvis), body.s) > 0.02f || g_tied_hand;
    const bool stands = !g_me.wall && g_tied_at.y < g.pos(Pelvis).y;
    if (stands) {
        V3 ankle[2], knee[2];
        M3 foot[2];
        for (int i = 0; i < 2; i++) {
            ankle[i] = g.pos(Foot, i), foot[i] = g.r[g.of(Foot, i)];
            knee[i] = Unit(Off(g.pos(Calf, i) - g.pos(Thigh, i), Unit(ankle[i] - g.pos(Thigh, i))), body.f) + body.f * 0.4f + body.out(i) * 0.25f;
        }
        const int hips = g.of(Pelvis);
        const float high = g.p[hips].y - std::min(ankle[0].y, ankle[1].y), down = std::max(0.0f, high - 0.42f);
        g.p[hips] = g.p[hips] - V3{0, down, 0} - body.f * (down * 0.3f);
        float by = 0;
        for (const int part : {Pelvis, Spine, Spine1, Spine2}) {
            const int i = g.of(part);
            const M3 m = g.r[i];
            by += 0.2f;
            const M3 to{Rot(m.x, body.s, by), Rot(m.y, body.s, by), Rot(m.z, body.s, by)};
            g.put(i, to);
        }
        g.finish();
        for (int i = 0; i < 2; i++) g.leg(i, ankle[i], knee[i]), g.put(g.of(Foot, i), foot[i]);
    }
    const V3 there = g_tied_at + g_tied_n * 0.05f, from = g.pos(Upper, k);
    g.arm(k, there - Unit(there - from) * 0.08f, body.out(k) * 0.8f - body.f * 0.4f);
    g.hand(k, g.forward(k) + body.f * 0.3f, g_tied_n * -1 + body.f * 0.01f);
    const float press = Smooth((a - 0.08f) / 0.08f);
    g.fingers(k, Lerp(0.7f, 0.05f, press), Lerp(0.9f, 0.15f, press), 0.3f);
    g.mix(was, w);
}

void PoseJoin(Rig& g, float a) {  // two ends put together before the chest and pulled tight
    const Rig was = g;
    const Axes body = Level(g_me.facing);
    const float w = Smooth(a / 0.1f) * (1 - Smooth((a - 0.34f) / 0.26f));
    const float apart = 0.035f + 0.20f * Smooth((a - 0.17f) / 0.07f) - 0.03f * Smooth((a - 0.24f) / 0.1f);
    const V3 mid = (g.pos(Upper, 0) + g.pos(Upper, 1)) * 0.5f + body.f * 0.34f - V3{0, 0.10f, 0};
    for (int k = 0; k < 2; k++) {
        g.arm(k, mid + body.out(k) * apart - body.f * 0.05f, V3{0, -0.6f, 0} + body.out(k) * 0.9f);
        g.chest = body;
        g.grip(k, body.s, g.forward(k), g.rest(k), 1);
    }
    g.mix(was, w);
}

// ---- everything together

// false: there is nothing to show but the game's own
bool PoseHero(Rig& g, uint8_t* base, uint32_t hero, float dt) {
    Motion& m = g_go;
    const V3 middle = Read(base, X86_MEM32(hero + 0x14) + 0x30), was_middle = m.hero == hero ? m.middle : middle;
    m.middle = middle, m.hero = hero;
    m.clock += dt;
    const Rope* r = MyRope();
    // a jump, a blow or a swing from the rope is the game's
    const int style = !r || (g_me.on == On::Walk && g_acted < 0.6f && !g_aiming) ? 0 : int(g_me.on);
    const bool hands = g_shooting[0] > 0 || g_shooting[1] > 0 || g_tied > 0 || g_joined > 0 || g_held[0] || g_held[1] || m.held[0] > 0.01f || m.held[1] > 0.01f;
    if (!style && !m.style && !hands && m.fade >= m.fade_time) {
        m.shown = false;
        return false;
    }
    if (!g.load(base, hero)) return m.shown = false;
    const int hips = g.of(Pelvis);
    const float facing = std::atan2(g_me.facing.x, g_me.facing.z);
    const bool turned = style && style == m.style && std::cos(facing - m.facing) < 0;
    const bool change = style != m.style || turned;
    if (!m.shown || int(m.last.size()) != g.n) {
        m.last.resize(size_t(g.n));
        for (int i = 0; i < g.n; i++) m.last[size_t(i)] = ToQuat(g.l[i]);
        m.last_hips = g.p[hips] + was_middle - middle;
    }
    if (change) {
        if (style == int(On::Walk) && !turned) {
            m.dip = 0, m.dip_v = std::clamp(g_fall, -13.0f, 0.0f) * 0.7f, m.idle = 0, m.perch = 0;
            m.speed = std::fabs(g_me.speed);
        } else if (style && !turned) {
            const float ahead = Dot(r->b - r->a, g_me.facing) < 0 ? -1.0f : 1.0f, here = g_me.t * r->len;
            for (int k = 0; k < 2; k++) m.hold[k] = here + (k ? -0.2f : 0.2f) * ahead, m.reach[k] = -1;
            m.pivot = g_me.x, m.pivot_v = {}, m.mid = m.spin = m.spin_v = 0;
            const V3 v = g_me.v;
            m.body = m.legs = {}, m.body_v = V3{v.x, 0, v.z} * 0.22f, m.legs_v = V3{v.x, 0, v.z} * 0.3f;
            m.yaw = style == int(On::Two) ? 0.68f : 0, m.hips = m.yaw * 0.5f;
        }
        m.style = style;
    }
    m.facing = facing;
    if (style == int(On::Walk)) PoseWalk(g, *r, dt);
    else if (style) PoseHang(g, *r, dt);
    g.finish();
    g.bake();
    PoseHeld(g, dt);
    for (int k = 0; k < 2; k++)
        if (g_shooting[k] > 0 && !(g_me.on == On::Two || (g_me.on == On::One && g_me.hand == k))) PoseShot(g, k, kShotTime - g_shooting[k]);
    if (g_tied > 0 && (!style || style == int(On::Walk))) PoseTie(g, kTieTime - g_tied);
    if (g_joined > 0 && (!style || style == int(On::Walk))) PoseJoin(g, kJoinTime - g_joined);
    g.finish();
    g.bake();

    // what it was a moment ago runs out
    if (change) {
        m.fade = 0, m.fade_time = turned ? 0.4f : style == int(On::Walk) ? 0.2f : style ? 0.3f : 0.25f;
        m.off.resize(size_t(g.n));
        for (int i = 0; i < g.n; i++) m.off[size_t(i)] = m.last[size_t(i)] * Back(ToQuat(g.l[i]));
        m.off_hips = m.last_hips - g.p[hips];
        if (Len(m.off_hips) > 1.6f) m.off_hips = {};
    }
    if (m.fade < m.fade_time && int(m.off.size()) == g.n) {
        const float w = 1 - Smooth(m.fade / m.fade_time);
        for (int i = 0; i < g.n; i++) g.l[i] = ToM3(Between({}, m.off[size_t(i)], w) * ToQuat(g.l[i]));
        const V3 at = g.p[hips] + m.off_hips * w;
        g.finish();
        g.p[hips] = at;
        g.finish();
    }
    m.fade += dt;
    g.bake();
    for (int i = 0; i < g.n; i++) m.last[size_t(i)] = ToQuat(g.l[i]);
    m.last_hips = g.p[hips];
    m.shown = true;
    for (int k = 0; k < 2; k++) g_palm[k] = g.palm(k) - middle;
    return true;
}
