// A take and its few bytes, for echo.cpp. Needs V3, Real and Bits.

// ---- numbers in few bits: a binary range coder (as LZMA's) whose odds are learnt within the take. The same code reads
// and writes: num() takes the number and gives the one that is in the file.

struct Odds {
    uint16_t size[64], top[33][4];
    Odds() { for (uint16_t& p : size) p = 1024; for (auto& t : top) for (uint16_t& p : t) p = 1024; }
};
class Writer {
public:
    static constexpr bool kReads = false;
    std::vector<uint8_t> out;
    bool ok = true;
    uint32_t bit(uint16_t& p, uint32_t b) {
        const uint32_t part = (range >> 11) * p;
        if (!b) range = part, p = uint16_t(p + ((2048 - p) >> 4));
        else low += part, range -= part, p = uint16_t(p - (p >> 4));
        while (range < 1u << 24) range <<= 8, shift();
        return b;
    }
    uint32_t raw(uint32_t v, int n) {
        for (int i = n; i--;) {
            range >>= 1;
            if (v >> i & 1) low += range;
            while (range < 1u << 24) range <<= 8, shift();
        }
        return v;
    }
    void end() { for (int i = 0; i < 5; i++) shift(); }

private:
    uint64_t low = 0, waits = 1;
    uint32_t range = ~0u;
    uint8_t kept = 0;
    void shift() {
        if (uint32_t(low) < 0xFF000000u || low >> 32) {
            const uint8_t carry = uint8_t(low >> 32);
            uint8_t c = kept;
            do out.push_back(uint8_t(c + carry)), c = 0xFF; while (--waits);
            kept = uint8_t(low >> 24);
        }
        waits++;
        low = (low & 0x00FFFFFF) << 8;
    }
};
class Reader {
public:
    static constexpr bool kReads = true;
    bool ok = true;
    explicit Reader(const std::vector<uint8_t>& d) : in(d) { next(); for (int i = 0; i < 4; i++) code = code << 8 | next(); }
    uint32_t bit(uint16_t& p, uint32_t) {
        const uint32_t part = (range >> 11) * p;
        uint32_t b = 0;
        if (code < part) range = part, p = uint16_t(p + ((2048 - p) >> 4));
        else b = 1, code -= part, range -= part, p = uint16_t(p - (p >> 4));
        while (range < 1u << 24) range <<= 8, code = code << 8 | next();
        return b;
    }
    uint32_t raw(uint32_t, int n) {
        uint32_t v = 0;
        while (n--) {
            range >>= 1;
            const uint32_t b = code >= range;
            if (b) code -= range;
            v = v << 1 | b;
            while (range < 1u << 24) range <<= 8, code = code << 8 | next();
        }
        return v;
    }

private:
    const std::vector<uint8_t>& in;
    size_t at = 0;
    uint32_t range = ~0u, code = 0;
    uint8_t next() {
        if (at < in.size()) return in[at++];
        if (++at > in.size() + 8) ok = false;
        return 0;
    }
};
template <class C> uint32_t Num(C& c, Odds& o, uint32_t v) {
    uint32_t size = uint32_t(std::bit_width(v)), node = 1;
    for (int i = 5; i >= 0; i--) node = node << 1 | c.bit(o.size[node], size >> i & 1);
    size = node & 63;
    if (size > 32) return c.ok = false, 0;
    if (size < 2) return size;
    uint32_t got = 1, left = size - 1;
    for (uint32_t k = 0, n = 1; k < 2 && left; k++) {
        const uint32_t b = c.bit(o.top[size][n], v >> (left - 1) & 1);
        got = got << 1 | b, n = n << 1 | b, left--;
    }
    if (left) got = uint32_t(uint64_t(got) << left | c.raw(v & (left == 32 ? ~0u : (1u << left) - 1), int(left)));
    return got;
}
template <class C> int32_t Signed(C& c, Odds& o, int32_t v) {
    const uint32_t z = Num(c, o, uint32_t(v) << 1 ^ uint32_t(v >> 31));
    return int32_t(z >> 1 ^ (0 - (z & 1)));
}

// ---- something that changes with time, kept at as few moments as will do

constexpr float kTick = 1 / 120.0f;
struct Track {
    int wide = 1;        // numbers a moment
    bool curve = false;  // through the keys, or straight between them
    float grain = 1;     // the step its numbers are kept in
    std::vector<uint32_t> t;
    std::vector<int32_t> v;

    int keys() const { return int(t.size()); }
    float at(int key, int k) const { return float(v[size_t(key * wide + k)]) * grain; }
    void read(float when, float* out) const {
        const float s = when / kTick;
        const int n = keys();
        if (!n) { for (int k = 0; k < wide; k++) out[k] = 0; return; }
        const int j = int(std::upper_bound(t.begin(), t.end(), s, [](float a, uint32_t b) { return a < float(b); }) - t.begin()), i = j - 1;
        if (j == 0 || j == n) { for (int k = 0; k < wide; k++) out[k] = at(j ? n - 1 : 0, k); return; }
        const float t0 = float(t[size_t(i)]), t1 = float(t[size_t(j)]), d = t1 - t0, u = (s - t0) / d;
        for (int k = 0; k < wide; k++) {
            const float a = at(i, k), b = at(j, k);
            if (!curve) { out[k] = a + (b - a) * u; continue; }
            const float m0 = i ? (b - at(i - 1, k)) / (t1 - float(t[size_t(i - 1)])) : (b - a) / d;
            const float m1 = j + 1 < n ? (at(j + 1, k) - a) / (float(t[size_t(j + 1)]) - t0) : (b - a) / d;
            const float u2 = u * u, u3 = u2 * u;
            out[k] = a * (2 * u3 - 3 * u2 + 1) + b * (3 * u2 - 2 * u3) + m0 * d * (u3 - 2 * u2 + u) + m1 * d * (u3 - u2);
        }
    }
};
constexpr int kMostWide = 4;
struct Seen {  // what it was at every picture
    std::vector<float> t, v;
};
void Fit(Track& to, const Seen& s, float grain, float allowed, float apart) {
    to.grain = grain, to.t.clear(), to.v.clear();
    const size_t n = s.t.size(), wide = size_t(to.wide);
    if (!n) return;
    auto exact = [&](uint32_t tick, float* out) {
        const float when = float(tick) * kTick;
        const size_t j = size_t(std::upper_bound(s.t.begin(), s.t.end(), when) - s.t.begin());
        const size_t b = std::min(j, n - 1), a = j ? j - 1 : 0;
        const float d = s.t[b] - s.t[a], u = d > 1e-6f ? std::clamp((when - s.t[a]) / d, 0.0f, 1.0f) : 0;
        for (size_t k = 0; k < wide; k++) out[k] = s.v[a * wide + k] * (1 - u) + s.v[b * wide + k] * u;
    };
    const uint32_t first = uint32_t(std::lround(s.t.front() / kTick)), last = uint32_t(std::lround(s.t.back() / kTick));
    std::vector<uint32_t> want;
    const uint32_t parts = std::max(1u, uint32_t(float(last - first) * kTick / apart + 0.5f));
    for (uint32_t i = 0; i <= parts; i++)
        if (const uint32_t at = first + uint32_t(uint64_t(last - first) * i / parts); want.empty() || at > want.back()) want.push_back(at);
    for (int turn = 0; turn < 12; turn++) {
        to.t = want;
        to.v.resize(want.size() * wide);
        float x[kMostWide];
        for (size_t i = 0; i < want.size(); i++) {
            exact(want[i], x);
            for (size_t k = 0; k < wide; k++) to.v[i * wide + k] = int32_t(std::lround(x[k] / grain));
        }
        std::vector<uint32_t> more;
        size_t i = 0;
        for (size_t key = 0; key + 1 < want.size(); key++) {
            float worst = allowed;
            uint32_t where = 0;
            for (; i < n && s.t[i] < float(want[key + 1]) * kTick; i++) {
                to.read(s.t[i], x);
                float d = 0;
                for (size_t k = 0; k < wide; k++) d += (x[k] - s.v[i * wide + k]) * (x[k] - s.v[i * wide + k]);
                d = std::sqrt(d);
                const uint32_t tick = uint32_t(std::lround(s.t[i] / kTick));
                if (d > worst && tick > want[key] && tick < want[key + 1]) worst = d, where = tick;
            }
            if (where) more.push_back(where);
        }
        if (more.empty()) break;
        want.insert(want.end(), more.begin(), more.end());
        std::sort(want.begin(), want.end());
    }
    // those that can be done without go again
    for (int turn = 0; turn < 2; turn++)
        for (size_t i = 1; i + 1 < to.t.size(); i++) {
            const uint32_t t = to.t[i];
            const auto v = to.v.begin() + std::ptrdiff_t(i * wide);
            const std::vector<int32_t> was(v, v + std::ptrdiff_t(wide));
            to.t.erase(to.t.begin() + std::ptrdiff_t(i)), to.v.erase(v, v + std::ptrdiff_t(wide));
            const float from = float(to.t[i > 2 ? i - 3 : 0]) * kTick, until = float(to.t[std::min(i + 2, to.t.size() - 1)]) * kTick;
            bool good = (to.t[i] - to.t[i - 1]) * kTick < apart * 2;
            for (size_t j = size_t(std::lower_bound(s.t.begin(), s.t.end(), from) - s.t.begin()); good && j < n && s.t[j] <= until; j++) {
                float x[kMostWide], d = 0;
                to.read(s.t[j], x);
                for (size_t k = 0; k < wide; k++) d += (x[k] - s.v[j * wide + k]) * (x[k] - s.v[j * wide + k]);
                good = d <= allowed * allowed;
            }
            if (good) { i--; continue; }
            to.t.insert(to.t.begin() + std::ptrdiff_t(i), t), to.v.insert(to.v.begin() + std::ptrdiff_t(i * wide), was.begin(), was.end());
        }
}
struct TrackOdds {
    Odds many, when, first, part[kMostWide];
};
template <class C> void Keep(C& c, Track& a, TrackOdds& o) {
    const uint32_t n = Num(c, o.many, uint32_t(a.t.size()));
    if (n > 20000) c.ok = false;
    if (!c.ok) return;
    a.t.resize(n), a.v.resize(size_t(n) * size_t(a.wide));
    a.grain = Real(c.raw(Bits(a.grain), 32));
    for (uint32_t i = 0; i < n && c.ok; i++) {
        const uint32_t was = i ? a.t[i - 1] : 0;
        a.t[i] = was + Num(c, o.when, a.t[i] - was);
        for (int k = 0; k < a.wide; k++) {
            int32_t* p = &a.v[size_t(int(i) * a.wide + k)];
            int64_t guess = i ? p[-a.wide] : 0;
            if (a.curve && i > 1 && a.t[i - 1] > a.t[i - 2]) guess += (guess - p[-2 * a.wide]) * int64_t(a.t[i] - was) / int64_t(a.t[i - 1] - a.t[i - 2]);
            *p = int32_t(uint32_t(guess) + uint32_t(Signed(c, i ? o.part[k] : o.first, int32_t(uint32_t(*p) - uint32_t(guess)))));
        }
    }
}

// ---- a take

enum Op : uint8_t { kBase, kLayer, kSpeed, kEndDomain, kEndDomainIn, kBaseTime, kLayerTime, kLayerSpeed, kReset, kOps };
constexpr int kArgs[kOps] = {6, 7, 1, 1, 2, 1, 2, 2, 0};
struct Event {
    uint32_t t = 0;  // ticks
    uint8_t op = 0;
    uint32_t a[7] = {};  // an animation by its name's hash, a handle by its first word
};
struct Web {
    uint32_t hand = 0, t = 0, lasts = 0;  // 1 right; ticks
    int32_t to[3] = {};                   // tenths of a metre
};
struct Clip {
    uint32_t lasts = 0;  // ticks
    Track path{3, true}, turn{4, false};
    std::vector<uint32_t> keys;  // the swing's own numbers the animations are blended by
    std::vector<Track> values;
    std::vector<Event> events;
    std::vector<Web> webs;
    float seconds() const { return float(lasts) * kTick; }
    V3 at(float t) const { float p[4]; path.read(t, p); return {p[0], p[1], p[2]}; }
};
template <class C> void Keep(C& c, Clip& k) {
    auto many = std::make_unique<Odds[]>(8);
    k.lasts = Num(c, many[0], k.lasts);
    auto o = std::make_unique<TrackOdds[]>(3);
    Keep(c, k.path, o[0]), Keep(c, k.turn, o[1]);
    const uint32_t tracks = Num(c, many[1], uint32_t(k.keys.size()));
    if (tracks > 200) c.ok = false;
    if (!c.ok) return;
    k.keys.resize(tracks), k.values.resize(tracks);
    for (uint32_t i = 0; i < tracks && c.ok; i++) k.keys[i] = Num(c, many[2], k.keys[i]), Keep(c, k.values[i], o[2]);
    // the events: every number that has been there once is told by its place among them
    auto args = std::make_unique<Odds[]>(kOps * 7);
    std::vector<uint32_t> known[2];
    auto word = [&](uint32_t v, Odds& odds, bool name) {
        auto& list = known[name];
        uint32_t i = C::kReads ? 0 : uint32_t(std::find(list.begin(), list.end(), v) - list.begin());
        i = Num(c, odds, i);
        if (i > list.size()) return c.ok = false, 0u;
        if (i == list.size()) list.push_back(c.raw(v, 32));
        return list[i];
    };
    const uint32_t events = Num(c, many[3], uint32_t(k.events.size()));
    if (events > 20000) c.ok = false;
    if (!c.ok) return;
    k.events.resize(events);
    int32_t speed = 256;
    for (uint32_t i = 0; i < events && c.ok; i++) {
        Event& e = k.events[i];
        const uint32_t was = i ? k.events[i - 1].t : 0;
        e.t = was + Num(c, many[4], e.t - was);
        e.op = uint8_t(Num(c, many[5], e.op));
        if (e.op >= kOps) { c.ok = false; return; }
        if (e.op == kSpeed) {
            e.a[0] = uint32_t(speed += Signed(c, args[kSpeed * 7], int32_t(e.a[0]) - speed));
            continue;
        }
        for (int a = 0; a < kArgs[e.op]; a++) e.a[a] = word(e.a[a], args[size_t(e.op * 7 + a)], e.op <= kLayer && !a);
    }
    const uint32_t webs = Num(c, many[6], uint32_t(k.webs.size()));
    if (webs > 5000) c.ok = false;
    if (!c.ok) return;
    k.webs.resize(webs);
    auto w = std::make_unique<Odds[]>(6);
    for (uint32_t i = 0; i < webs && c.ok; i++) {
        Web& e = k.webs[i];
        const uint32_t was = i ? k.webs[i - 1].t : 0;
        e.hand = Num(c, w[0], e.hand), e.t = was + Num(c, w[1], e.t - was), e.lasts = Num(c, w[2], e.lasts);
        const V3 p = k.at(float(e.t) * kTick);
        const int32_t near_by[3] = {int32_t(p.x * 10), int32_t(p.y * 10), int32_t(p.z * 10)};
        for (int a = 0; a < 3; a++) e.to[a] = near_by[a] + Signed(c, w[size_t(3 + a)], e.to[a] - near_by[a]);
    }
}
std::vector<uint8_t> Packed(Clip& k) {
    Writer w;
    Keep(w, k);
    w.end();
    return std::move(w.out);
}
bool Unpack(const std::vector<uint8_t>& d, Clip& k) {
    Reader r(d);
    Keep(r, k);
    return r.ok && k.lasts && k.path.keys() && k.turn.keys();
}
