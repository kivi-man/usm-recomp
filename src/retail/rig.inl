// A Biped skeleton to be posed: shared by the hero on a rope (rope_pose.inl) and the story moments (story_moments.cpp).
// Needs V3 with + - *, Dot, Cross, Len, Unit, Mix and Read. The bones' axes: rope_pose.inl.

struct M3 {
    V3 x, y, z;
};
V3 Apply(const M3& m, V3 v) { return m.x * v.x + m.y * v.y + m.z * v.z; }
M3 Times(const M3& l, const M3& p) { return {Apply(p, l.x), Apply(p, l.y), Apply(p, l.z)}; }
V3 Inside(V3 v, const M3& p) { return {Dot(v, p.x), Dot(v, p.y), Dot(v, p.z)}; }
M3 Local(const M3& a, const M3& p) { return {Inside(a.x, p), Inside(a.y, p), Inside(a.z, p)}; }
M3 Along(V3 d, V3 y) {  // a bone towards d
    const V3 x = Unit(d) * -1;
    y = Unit(y - x * Dot(x, y), Unit(Cross(x, {0.3f, 0.5f, 1})));
    return {x, y, Cross(x, y)};
}
V3 Rot(V3 v, V3 axis, float a) {
    const float c = std::cos(a), s = std::sin(a);
    return v * c + Cross(axis, v) * s + axis * (Dot(axis, v) * (1 - c));
}
V3 Off(V3 v, V3 n) { return v - n * Dot(v, n); }  // without its part along n
float Smooth(float t) { return t = std::clamp(t, 0.0f, 1.0f), t * t * (3 - 2 * t); }
float Lerp(float a, float b, float t) { return a + (b - a) * t; }
float Toward(float rate, float dt) { return 1 - std::exp(-rate * dt); }
float Fraction(float x) { return x - std::floor(x); }

struct Quat {
    float w = 1, x = 0, y = 0, z = 0;
};
Quat operator*(Quat a, Quat b) {
    return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}
Quat Back(Quat q) { return {q.w, -q.x, -q.y, -q.z}; }
Quat Even(Quat q) {
    const float l = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    return l > 1e-6f ? Quat{q.w / l, q.x / l, q.y / l, q.z / l} : Quat{};
}
Quat Between(Quat a, Quat b, float t) {
    const float s = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z < 0 ? -t : t, u = 1 - t;
    return Even({a.w * u + b.w * s, a.x * u + b.x * s, a.y * u + b.y * s, a.z * u + b.z * s});
}
Quat ToQuat(const M3& m) {
    const float t = m.x.x + m.y.y + m.z.z;
    Quat q;
    if (t > 0) q = {t + 1, m.y.z - m.z.y, m.z.x - m.x.z, m.x.y - m.y.x};
    else if (m.x.x > m.y.y && m.x.x > m.z.z) q = {m.y.z - m.z.y, 1 + m.x.x - m.y.y - m.z.z, m.y.x + m.x.y, m.z.x + m.x.z};
    else if (m.y.y > m.z.z) q = {m.z.x - m.x.z, m.y.x + m.x.y, 1 + m.y.y - m.x.x - m.z.z, m.z.y + m.y.z};
    else q = {m.x.y - m.y.x, m.z.x + m.x.z, m.z.y + m.y.z, 1 + m.z.z - m.x.x - m.y.y};
    return Even(q);
}
M3 ToM3(Quat q) {
    return {{1 - 2 * (q.y * q.y + q.z * q.z), 2 * (q.x * q.y + q.w * q.z), 2 * (q.x * q.z - q.w * q.y)},
            {2 * (q.x * q.y - q.w * q.z), 1 - 2 * (q.x * q.x + q.z * q.z), 2 * (q.y * q.z + q.w * q.x)},
            {2 * (q.x * q.z + q.w * q.y), 2 * (q.y * q.z - q.w * q.x), 1 - 2 * (q.x * q.x + q.y * q.y)}};
}

constexpr uint32_t Name(const char* s) {
    uint32_t h = 0;
    for (; *s; s++) h = h * 33 + uint32_t(*s);
    return h;
}
uint32_t Bone(uint8_t* base, uint32_t hero, uint32_t name) {
    const uint32_t list = X86_MEM32(hero + 0xC8), n = X86_MEM16(hero + 0xCC);
    for (uint32_t i = 0; list && i < n && i < 200; i++)
        if (const uint32_t b = X86_MEM32(list + i * 4); b && X86_MEM32(b + 0x10) == name) return b;
    return 0;
}
constexpr uint32_t kHandNames[2] = {Name("bip01 l hand"), Name("bip01 r hand")};
static_assert(kHandNames[0] == 0xE2710343);

enum Part { Pelvis, Spine, Spine1, Spine2, Neck, Head, Clavicle, Upper, Fore, Hand, Twist, Twist1, Thigh, Calf, Foot, Toe, Finger, Parts = Finger + 15 };
constexpr int kBody = 6, kAll = kBody + (Parts - kBody) * 2, kBones = 100;

struct Axes {  // right, up, forward
    V3 s, u, f;
    Axes turned(float pitch, float roll, float yaw) const {  // forward, to the right, to the right
        Axes a = *this;
        auto by = [&](V3 axis, float k) { a = {Rot(a.s, axis, k), Rot(a.u, axis, k), Rot(a.f, axis, k)}; };
        by(u, yaw);
        by(a.s, pitch);
        by(a.f, -roll);
        return a;
    }
    M3 trunk() const { return {u * -1, s * -1, f * -1}; }
    V3 out(int k) const { return k ? s : s * -1; }
};
Axes Level(V3 f) {
    f = Unit(V3{f.x, 0, f.z}, {0, 0, 1});
    return {Cross({0, 1, 0}, f), {0, 1, 0}, f};
}
Axes Upwards(V3 u, V3 f) {
    f = Unit(Off(f, u), {0, 0, 1});
    return {Cross(u, f), u, f};
}

struct Rig {
    int n = 0, parent[kBones], order[kBones], id[kAll];
    uint32_t at[kBones];
    M3 l[kBones], r[kBones];  // in the parent's axes, in the city's
    V3 t[kBones], p[kBones];
    bool set[kBones];
    Axes chest;

    int of(int part, int k = 0) const { return id[part < kBody ? part : part + k * (Parts - kBody)]; }
    V3 pos(int part, int k = 0) const { return p[of(part, k)]; }

    bool load(uint8_t* base, uint32_t hero) {
        static uint32_t names[kAll];
        if (!names[0]) {
            static const char* const kNames[] = {"pelvis", "spine", "spine1", "spine2", "neck", "head", "clavicle", "upperarm", "forearm", "hand",
                                                 "foretwist", "foretwist1", "thigh", "calf", "foot", "toe0", "finger0", "finger01", "finger02", "finger1",
                                                 "finger11", "finger12", "finger2", "finger21", "finger22", "finger3", "finger31", "finger32", "finger4",
                                                 "finger41", "finger42"};
            for (int i = 0; i < Parts; i++)
                for (int k = 0; k < (i < kBody ? 1 : 2); k++)
                    names[i < kBody ? i : i + k * (Parts - kBody)] = Name(((i < kBody ? "bip01 " : k ? "bip01 r " : "bip01 l ") + std::string(kNames[i])).c_str());
        }
        const uint32_t list = X86_MEM32(hero + 0xC8);
        n = X86_MEM16(hero + 0xCC);
        if (!list || n <= 0 || n > kBones) return false;
        uint32_t e[kBones];
        std::fill(std::begin(id), std::end(id), -1);
        for (int i = 0; i < n; i++) {
            e[i] = X86_MEM32(list + uint32_t(i) * 4);
            at[i] = X86_MEM32(e[i] + 0x14);
            r[i] = {Read(base, at[i]), Read(base, at[i] + 16), Read(base, at[i] + 32)};
            p[i] = Read(base, at[i] + 48);
            const uint32_t name = X86_MEM32(e[i] + 0x10);
            for (int k = 0; k < kAll; k++)
                if (names[k] == name) id[k] = i;
        }
        for (int i = 0; i < kAll; i++)  // a body without these keeps the game's own animation; twists and fingers may lack
            if (const int part = i < Parts ? i : i - (Parts - kBody); id[i] < 0 && part < Finger && part != Twist && part != Twist1) return false;
        for (int i = 0; i < n; i++) {
            const uint32_t up = X86_MEM32(e[i] + 0x20);
            parent[i] = -1;
            for (int j = 0; j < n; j++)
                if (e[j] == up && j != i) parent[i] = j;
        }
        for (int k = 0; k < 2; k++)  // they lie along the forearm but hang on the upper arm
            for (const int part : {Twist, Twist1})
                if (of(part, k) >= 0) parent[of(part, k)] = of(Fore, k);
        bool done[kBones] = {};
        int m = 0;
        for (int turn = 0; turn < 24 && m < n; turn++)
            for (int i = 0; i < n; i++)
                if (!done[i] && (parent[i] < 0 || done[parent[i]])) done[i] = true, order[m++] = i;
        if (m < n) return false;
        bake();
        return true;
    }
    void bake() {  // what is in the city's axes as it is in the parents'
        for (int i = 0; i < n; i++) {
            const int up = parent[i];
            l[i] = up < 0 ? r[i] : Local(r[i], r[up]);
            t[i] = up < 0 ? p[i] : Inside(p[i] - p[up], r[up]);
            set[i] = false;
        }
    }
    void place(int i) {
        if (parent[i] >= 0) p[i] = p[parent[i]] + Apply(r[parent[i]], t[i]);
    }
    void put(int i, const M3& m) {
        if (i < 0) return;
        r[i] = m, set[i] = true;
        place(i);
    }
    void finish() {  // the rest goes with what was set
        for (int j = 0; j < n; j++) {
            const int i = order[j];
            if (!set[i]) r[i] = parent[i] < 0 ? l[i] : Times(l[i], r[parent[i]]);
            place(i);
        }
    }
    void mix(const Rig& was, float w) {  // from that one to this
        finish();
        const int hips = of(Pelvis);
        const V3 at = Mix(was.p[hips], p[hips], w);
        for (int i = 0; i < n; i++) {
            const int up = parent[i];
            const M3 a = up < 0 ? was.r[i] : Local(was.r[i], was.r[up]), b = up < 0 ? r[i] : Local(r[i], r[up]);
            l[i] = ToM3(Between(ToQuat(a), ToQuat(b), w)), set[i] = false;
        }
        p[hips] = at;
        finish();
        set[hips] = false;
    }

    void trunk(V3 hips, const Axes& pelvis, const Axes& top, const Axes& head, float raise0, float raise1) {
        p[of(Pelvis)] = hips;
        r[of(Pelvis)] = pelvis.trunk(), set[of(Pelvis)] = true;
        auto part = [&](const Axes& a, const Axes& b, float w) {
            const V3 u = Unit(Mix(a.u, b.u, w)), f = Unit(Mix(a.f, b.f, w));
            return Upwards(u, f);
        };
        put(of(Spine), part(pelvis, top, 0.3f).trunk());
        put(of(Spine1), part(pelvis, top, 0.65f).trunk());
        put(of(Spine2), top.trunk());
        put(of(Neck), part(top, head, 0.45f).turned(0.3f, 0, 0).trunk());
        put(of(Head), head.trunk());
        chest = top;
        for (int k = 0; k < 2; k++) shoulder(k, k ? raise1 : raise0, 0);
    }
    void shoulder(int k, float raise, float forward) {
        put(of(Clavicle, k), Along(Rot(chest.out(k) - chest.f * (0.2f - forward), chest.f, k ? raise : -raise), k ? chest.u * -1 : chest.u));
        place(of(Upper, k));
    }
    // two bones and what they carry to there, the joint towards the pole
    void bend(int a, int b, int c, V3 to, V3 pole) {
        place(a);
        const float la = Len(t[b]), lb = Len(t[c]), d = std::clamp(Len(to - p[a]), std::fabs(la - lb) + 0.03f, (la + lb) * 0.997f);
        const V3 way = Unit(to - p[a]), side = Unit(Off(pole, way), Unit(Cross(way, {0.3f, 0.1f, 1})));
        const float along = (la * la + d * d - lb * lb) / (2 * d), out = std::sqrt(std::max(0.0f, la * la - along * along));
        const V3 joint = way * along + side * out, y = Cross(side, way);
        put(a, Along(joint, y));
        put(b, Along(way * d - joint, y));
        place(c);
    }
    void arm(int k, V3 wrist, V3 pole) { bend(of(Upper, k), of(Fore, k), of(Hand, k), wrist, pole); }
    V3 forward(int k) const { return r[of(Fore, k)].x * -1; }
    V3 rest(int k) const { return r[of(Fore, k)].y * (k ? 1.0f : -1.0f); }  // where the palm looks by itself
    void hand(int k, V3 d, V3 palm) {
        d = Unit(d), palm = Unit(Off(palm, d), rest(k));
        put(of(Hand, k), {d * -1, Cross(palm, d), palm * -1});
        const V3 way = forward(k), a = rest(k), b = Unit(Off(palm, way), a);
        const float turn = std::clamp(std::atan2(Dot(Cross(a, b), way), Dot(a, b)), -2.6f, 2.6f);
        const M3& m = r[of(Fore, k)];
        int i = 1;
        for (const int part : {Twist, Twist1}) put(of(part, k), {m.x, Rot(m.y, way, turn * float(i) / 3), Rot(m.z, way, turn * float(i) / 3)}), i++;
    }
    void relaxed(int k, float curl = 0.3f) {
        hand(k, forward(k), rest(k));
        fingers(k, curl, curl, curl);
    }
    void fingers(int k, float outer, float inner, float thumb) {  // 0 straight, 1 a fist: first and fourth, second and third
        for (int f = 1; f < 5; f++) {
            const float c = f == 1 || f == 4 ? outer : inner;
            const float by[3] = {0.12f + 1.3f * c, 0.12f + 1.4f * c, 0.08f + 0.9f * c};
            for (int j = 0; j < 3; j++)
                if (const int i = of(Finger + f * 3 + j, k); i >= 0) {
                    const float co = std::cos(by[j]), si = std::sin(by[j]);
                    l[i] = {{co, 0, si}, {0, 1, 0}, {-si, 0, co}}, set[i] = false;
                }
        }
        static constexpr M3 kThumb[2][3] = {{{{0.78f, 0.61f, 0.11f}, {-0.13f, -0.01f, 1}, {0.61f, -0.79f, 0.07f}},
                                             {{0.94f, -0.02f, 0.32f}, {0, 1, 0.05f}, {-0.32f, -0.05f, 0.94f}},
                                             {{0.79f, 0.03f, 0.61f}, {-0.01f, 1, -0.05f}, {-0.61f, 0.03f, 0.78f}}},
                                            {{{0.48f, 0.88f, 0.01f}, {-0.53f, 0.28f, 0.8f}, {0.7f, -0.39f, 0.6f}},
                                             {{0.5f, 0.05f, 0.86f}, {-0.05f, 1, -0.03f}, {-0.86f, -0.03f, 0.5f}},
                                             {{0.4f, 0.04f, 0.91f}, {0.02f, 1, -0.05f}, {-0.91f, 0.04f, 0.4f}}}};
        for (int j = 0; j < 3; j++)
            if (const int i = of(Finger + j, k); i >= 0) {
                M3 m = ToM3(Between(ToQuat(kThumb[0][j]), ToQuat(kThumb[1][j]), thumb));
                if (k) m = {{m.x.x, -m.x.y, m.x.z}, {-m.y.x, m.y.y, -m.y.z}, {m.z.x, -m.z.y, m.z.z}};
                l[i] = m, set[i] = false;
            }
    }
    void leg(int k, V3 ankle, V3 pole) { bend(of(Thigh, k), of(Calf, k), of(Foot, k), ankle, pole); }
    // the sole on a point under the toes' joint, the heel lifted
    void step(int k, V3 on, V3 f, float heel, V3 pole) {
        const V3 u{0, 1, 0}, s = Cross(u, f), fp = f * std::cos(heel) - u * std::sin(heel), up = u * std::cos(heel) + f * std::sin(heel);
        const M3 foot{up, s, fp * -1};
        leg(k, on + V3{0, 0.035f, 0} - Apply(foot, t[of(Toe, k)]), pole);
        put(of(Foot, k), foot);
        const float toe = heel * 0.25f;
        put(of(Toe, k), {(f * std::cos(toe) - u * std::sin(toe)) * -1, s, (u * std::cos(toe) + f * std::sin(toe)) * -1});
    }
    void hang(int k, const Axes& a, float pitch, float splay, float flex) {  // a loose leg
        const V3 d1 = Unit(Rot(a.u * -1, a.s, -pitch) + a.out(k) * splay), d2 = Unit(Rot(d1, a.s, flex) - a.out(k) * (splay * 0.6f));
        place(of(Thigh, k));
        put(of(Thigh, k), Along(d1, a.s));
        put(of(Calf, k), Along(d2, a.s));
        const V3 fore = Unit(Off(Rot(d2, a.s, -0.75f), a.s)), up = Cross(fore, a.s);
        put(of(Foot, k), {up, a.s, fore * -1});
        const V3 toe = Rot(fore, a.s, 0.15f);
        put(of(Toe, k), {toe * -1, a.s, Cross(toe, a.s) * -1});
    }
    // a fist round a rope that runs along `rope`: the fingers as near `d` as can be, the palm on that side
    void grip(int k, V3 rope, V3 d, V3 palm, float closed) {
        d = Unit(Off(d, rope), Unit(Off({0, 1, 0}, rope), chest.f));
        V3 p = Cross(d, rope);
        if (Dot(p, palm) < 0) p = p * -1;
        hand(k, d, p);
        fingers(k, 0.1f + 0.85f * closed, 0.1f + 0.85f * closed, closed);
    }
    V3 palm(int k) const {
        const M3& m = r[of(Hand, k)];
        return pos(Hand, k) - m.x * 0.068f - m.z * 0.03f;
    }
};
