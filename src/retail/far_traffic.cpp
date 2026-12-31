#include "far_traffic.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace far_traffic {
namespace {

Vec operator+(const Vec& a, const Vec& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator-(const Vec& a, const Vec& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec operator*(const Vec& a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Length(const Vec& a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
Vec Unit(const Vec& a) { const float n = Length(a); return n > 1e-4f ? a * (1 / n) : Vec{0, 0, 1}; }

constexpr float kCarLength = 5.0f;
constexpr float kStop = 1.5f;       // metres before a lane's end where a red light holds a car
// How often drivers think, by how far from the player their lane is: near every frame (45 a second at most), then 12
// and 3 times a second. In between they go on as they had decided
constexpr float kLayer[2] = {300, 800}, kThinks[3] = {1 / 46.0f, 1 / 12.0f, 1 / 3.0f};

// the game's thirteen colours (vehicle.cpp, 0x004E2390)
constexpr uint32_t kPaint[13] = {0xFFFFFF, 0x323232, 0x4B7BA8, 0xD23C00, 0x719B56, 0xDCB469, 0x73AF64, 0xC8FFBE, 0x3250A0, 0x64503C, 0xA00000, 0x9B7D5A, 0x874646};

}  // namespace

void City::Set(std::vector<Lane>&& l) {
    lanes = std::move(l);
    cars.clear();
    parked.clear();
    ids_.clear();
    until_.clear();
    std::map<uint32_t, std::vector<int>> at;  // the lanes of the roads that meet at a crossing
    float total = 0;
    for (int i = 0; i < int(lanes.size()); i++) {
        Lane& n = lanes[i];
        n.s.assign(1, 0);
        for (size_t k = 1; k < n.p.size(); k++) n.s.push_back(n.s.back() + Length(n.p[k] - n.p[k - 1]));
        n.length = n.s.back();
        const Vec d = n.p.back() - n.p[n.p.size() - 2];
        n.ns = std::fabs(d.z) > std::fabs(d.x);
        ids_.emplace_back(n.id, i);
        until_.push_back(total += n.length);
        for (int e = 0; e < 2; e++)
            if (n.ends[e] && (!e || n.ends[1] != n.ends[0])) at[n.ends[e]].push_back(i);
    }
    std::sort(ids_.begin(), ids_.end());
    auto& node = node_;
    node.clear();
    for (Lane& a : lanes) {
        a.from = node.try_emplace(a.ends[0], int(node.size())).first->second;
        a.to = node.try_emplace(a.ends[1], int(node.size())).first->second;
    }
    inside_.assign(node.size(), {});
    into_.assign(node.size(), {});
    used_.clear();
    for (int i = 0; i < int(lanes.size()); i++) {
        Lane& a = lanes[i];
        into_[a.to].push_back(i);
        for (int j : at[a.ends[1]]) {
            const Lane& b = lanes[j];
            if (j == i || b.road != a.road || b.ends[1] != a.ends[1] || a.length < 40) continue;
            const float d = Length(a.p.back() - b.p.back());
            if (d > 2 && d < 7 && Length(a.p.front() - b.p.front()) < 9) a.side = j;
        }
    }
    for (Lane& a : lanes) {
        std::map<uint32_t, std::pair<float, int>> best;  // one lane of each road
        for (uint32_t x : a.ends)
            for (int j : at[x]) {
                const Lane& b = lanes[j];
                const float d = Length(a.p.back() - b.p.front());
                if (b.road == a.road || d > 60 || d > Length(a.p.front() - b.p.front()) || d > Length(a.p.back() - b.p.back())) continue;
                auto [it, fresh] = best.try_emplace(b.road, d, j);
                if (!fresh && d < it->second.first) it->second = {d, j};
            }
        for (auto& [road, b] : best) a.next.push_back(b.second);
    }
    on_.assign(lanes.size(), {});
    age_.assign(lanes.size(), 0);
    away_.assign(lanes.size(), 0);
}

int City::Find(uint32_t id) const {
    auto it = std::lower_bound(ids_.begin(), ids_.end(), std::make_pair(id, -1));
    return it != ids_.end() && it->first == id ? it->second : -1;
}

int City::Segment(int lane, float s) const {
    const Lane& l = lanes[lane];
    const int i = int(std::upper_bound(l.s.begin(), l.s.end(), s) - l.s.begin()) - 1;
    return std::clamp(i, 0, int(l.p.size()) - 2);
}

Vec City::Point(int lane, float s, Vec* ahead) const {
    const Lane& l = lanes[lane];
    const int i = Segment(lane, s);
    const Vec d = Unit(l.p[i + 1] - l.p[i]);
    if (ahead) {  // turning a little before and after a bend rather than at once
        *ahead = d;
        const float in = s - l.s[i], out = l.s[i + 1] - s, r = 5;
        if (in < r && i > 0) *ahead = Unit(d * (0.5f + in / r / 2) + Unit(l.p[i] - l.p[i - 1]) * (0.5f - in / r / 2));
        if (out < r && i + 2 < int(l.p.size())) *ahead = Unit(d * (0.5f + out / r / 2) + Unit(l.p[i + 2] - l.p[i + 1]) * (0.5f - out / r / 2));
    }
    return l.p[i] + d * (s - l.s[i]);
}

float City::Along(int lane, const Vec& p, float* away) const {
    const Lane& l = lanes[lane];
    float best = 1e9f, s = 0;
    for (size_t i = 0; i + 1 < l.p.size(); i++) {
        const float n = l.s[i + 1] - l.s[i];
        const Vec d = Unit(l.p[i + 1] - l.p[i]), q = p - l.p[i];
        const float t = std::clamp(q.x * d.x + q.z * d.z, 0.0f, n);
        const float r = std::hypot(q.x - d.x * t, q.z - d.z * t);
        if (r < best) best = r, s = l.s[i] + t;
    }
    if (away) *away = best;
    return s;
}

void City::Lights(int group, int state) {
    if (group != group_ || state != state_) turned_ = time_;
    group_ = group;
    state_ = state;
}

bool City::Walk(uint32_t node, bool ns) const {
    // with the cars that go the same way
    if (state_ != 2 || time_ - turned_ > 6) return false;
    const auto it = node_.find(node);
    if (it == node_.end() || into_[it->second].empty()) return false;
    const auto& into = into_[it->second];
    for (int i : into) if (lanes[i].ns == ns) return lanes[i].light == group_;
    return lanes[into[0]].light != group_;
}

Driver City::Someone(float hurry) {
    Driver d;
    d.hurry = hurry;
    d.headway = 1.75f - 0.85f * hurry;
    d.room = 2.9f - 1.3f * hurry;
    d.push = 1.4f + 1.3f * hurry;
    d.brake = 2.1f + 1.3f * hurry;
    d.wake = 0.95f - 0.7f * hurry;
    return d;
}

void City::Head(Car& c, int next) {
    const Lane& l = lanes[c.lane];
    c.next = next;
    c.go = false;
    if (next < 0) return;
    const Lane& n = lanes[next];
    const Vec d = Unit(l.p.back() - l.p[l.p.size() - 2]), e = Unit(n.p[1] - n.p[0]);
    c.over = Length(n.p.front() - l.p.back()) * 1.08f + 0.01f;
    c.turn = d.x * e.x + d.z * e.z;
}

void City::Choose(Car& c) {
    const Lane& l = lanes[c.lane];
    if (l.next.empty()) return Head(c, -1);
    // mostly straight on
    const Vec d = Unit(l.p.back() - l.p[l.p.size() - 2]);
    float w[16], sum = 0;
    const int n = std::min<int>(16, int(l.next.size()));
    for (int i = 0; i < n; i++) {
        const Lane& b = lanes[l.next[i]];
        const Vec e = Unit(b.p[1] - b.p[0]);
        const float cos = d.x * e.x + d.z * e.z;
        // where there is room, and rather where there are two lanes
        const float full = float(on_[l.next[i]].size()) * 9 / std::max(12.0f, b.length);
        sum += w[i] = (cos > 0.7f ? 4.0f : cos > -0.5f ? 1.0f : 0.01f) * std::max(0.02f, 1 - full) * (b.side >= 0 ? 1.4f : 1.0f);
    }
    float r = Random() * sum;
    int i = 0;
    while (i < n - 1 && (r -= w[i]) > 0) i++;
    Head(c, l.next[i]);
}

void City::Place(Car& c) {
    const Lane& l = lanes[c.lane];
    if (c.s <= l.length || c.next < 0) {
        c.at = Point(c.lane, std::clamp(c.s, 0.0f, l.length), &c.ahead);
        if (c.moved < 1) {  // from the lane beside it: a smooth S
            const float t = c.moved, k = c.aside * (1 - t * t * (3 - 2 * t)), yaw = -c.aside * 6 * t * (1 - t) / std::max(16.0f, c.v * 2.8f);
            const Vec side{c.ahead.z, 0, -c.ahead.x};
            c.at = c.at + side * k;
            c.ahead = Unit(c.ahead + side * yaw);
        }
        return;
    }
    // over the crossing: a curve that leaves one lane and meets the other as they lie
    const float t = std::min(1.0f, (c.s - l.length) / c.over), u = 1 - t;
    const Lane& n = lanes[c.next];
    const Vec a = l.p.back(), d = n.p.front(), in = Unit(a - l.p[l.p.size() - 2]), out = Unit(n.p[1] - d);
    const Vec b = a + in * (c.over * 0.38f), e = d - out * (c.over * 0.38f);
    c.at = a * (u * u * u) + b * (3 * u * u * t) + e * (3 * u * t * t) + d * (t * t * t);
    c.ahead = Unit((b - a) * (u * u) + (e - b) * (2 * u * t) + (d - e) * (t * t));
}

bool City::Fit(const std::vector<uint32_t>& on, uint32_t then, const Vec& at, const Vec& ahead, Car& c) {
    float best = 6;
    Car found;
    auto judge = [&](Car& k) {
        Place(k);
        const float d = std::hypot(at.x - k.at.x, at.z - k.at.z), cos = ahead.x * k.ahead.x + ahead.z * k.ahead.z;
        if (cos < 0.5f || d >= best) return;
        best = d;
        found = k;
    };
    for (uint32_t id : on) {
        const int lane = Find(id);
        if (lane < 0) continue;
        Car k;
        k.lane = lane;
        k.s = Along(lane, at);
        k.next = -1;
        judge(k);
        for (int next : lanes[lane].next) {
            k.next = next;
            Head(k, next);
            for (int i = 1; i < 16; i++) k.s = lanes[lane].length + k.over * float(i) / 16, judge(k);
        }
    }
    if (best >= 6) return false;
    if (found.next < 0) {
        Choose(found);
        for (int next : lanes[found.lane].next) if (lanes[next].id == then) Head(found, next);
    } else {
        found.go = true;
    }
    found.off = at - found.at;
    found.driver = Someone(Random());
    found.want = 8 + found.driver.hurry * 6;
    c = found;
    return true;
}

// how hard to push or brake to follow, gap metres behind something that goes v (the intelligent driver model)
namespace {
float Follow(const Driver& d, float v, float gap, float other) {
    const float want = d.room + std::max(0.0f, v * d.headway + v * (v - other) / (2 * std::sqrt(d.push * d.brake)));
    const float q = want / std::max(0.3f, gap);
    return d.push * (1 - q * q);
}
bool Cross(const Vec& a, const Vec& b, const Vec& c, const Vec& d) {  // two straight ways, seen from above
    auto turn = [](const Vec& p, const Vec& q, const Vec& r) { return (q.x - p.x) * (r.z - p.z) - (q.z - p.z) * (r.x - p.x); };
    return turn(a, b, c) * turn(a, b, d) < 0 && turn(c, d, a) * turn(c, d, b) < 0;
}
float Beside(const Vec& p, const Vec& a, const Vec& b, float* along) {  // metres from p to the way from a to b
    const float x = b.x - a.x, z = b.z - a.z, n = std::max(0.01f, std::hypot(x, z));
    const float t = std::clamp(((p.x - a.x) * x + (p.z - a.z) * z) / n, 0.0f, n);
    *along = t;
    return std::hypot(p.x - a.x - x / n * t, p.z - a.z - z / n * t);
}
}  // namespace

// may c, left metres before its lane's end with a light that lets it, cross now?
bool City::Free(const Car& c, float left, bool close) {
    const Lane& l = lanes[c.lane];
    // not onto a crossing that it cannot leave: room behind the last one there, and for those who are on their way
    float room = 1e9f, tail = 1e9f, last = 0;
    int coming = 0;
    for (const On& o : on_[c.next]) {
        if (o.car == &c) continue;
        if (o.s < 0) { coming++; continue; }
        tail = o.s, last = o.v;
        break;
    }
    room = tail - kCarLength * (0.5f + float(coming)) - 2;
    if (last < 2 && room < kCarLength * 0.5f + 1) return false;
    const Vec a = l.p.back(), b = lanes[c.next].p.front();
    for (const Path& o : inside_[l.to])
        if (o.car != &c && o.from != c.lane && (o.next == c.next ? Length(o.b - o.a) > 3 : Cross(a, b, o.a, o.b))) return false;
    // a turn over the way of those who come towards it
    if (c.turn < 0.7f) {
        const float gap = c.still > 8 ? 1.8f : 4.0f - 1.2f * c.driver.hurry;
        for (int i : into_[l.to]) {
            const Lane& o = lanes[i];
            if (o.road == l.road || o.light != l.light || Red(o) || Yellow(o)) continue;
            const auto& on = on_[i];
            for (size_t k = on.size(); k-- > 0;) {
                const On& x = on[k];
                if (!x.car || x.s > o.length || !x.here) continue;
                if (x.car->next >= 0 && x.v > 1 && o.length - x.s < x.v * gap && x.car->turn > 0.7f && Cross(a, b, o.p.back(), lanes[x.car->next].p.front())) return false;
                break;  // the first is the one that counts
            }
        }
    }
    if (close) {
        float along;
        for (const Vec& p : walkers_)
            if (std::fabs(p.y - b.y) < 4 && far_traffic::Beside(p, a, b + (b - a) * 0.3f, &along) < 2.6f && left < 14) return false;
    }
    return true;
}

// what c, the i-th on its lane, does until it thinks again
float City::Think(Car& c, size_t i, float seconds, bool close) {
    const auto& l = on_[c.lane];
    const Lane& lane = lanes[c.lane];
    const Driver& d = c.driver;
    const float left = lane.length - c.s, bend = 5.0f + 2.5f * d.hurry;
    if (c.go && c.v < 0.2f && left > 0.5f) c.go = false;  // held up before the line: looks again
    // its speed: calmer into a turn
    float want = c.want * (lane.length > 110 ? 1.35f : lane.side >= 0 ? 1.12f : 1.0f);  // faster on the long ones
    if (c.next >= 0 && c.turn < 0.7f) want = std::min(want, left > 0 ? std::sqrt(bend * bend + 2 * d.brake * 0.8f * left) : bend);
    float a = c.v > want ? std::max(-d.brake, (want - c.v) * 1.5f) : d.push * (1 - std::pow(c.v / std::max(0.5f, want), 4.0f));
    bool red = false, light = false;
    // the one ahead
    size_t n = i + 1;
    auto passed = [&](const On& o) {  // or comes over the crossing from elsewhere, not in front of it
        if (o.s < c.s + 0.05f) return true;
        if (c.s >= 0 || o.s >= 0 || !o.car) return false;
        float along;
        return far_traffic::Beside(o.car->at, c.at, lane.p.front(), &along) > 2.5f || along < 0.5f;
    };
    while (n < l.size() && passed(l[n])) n++;
    if (n < l.size()) {
        const float f = Follow(d, c.v, l[n].s - c.s - kCarLength, l[n].v);
        if (f < a) a = f, red = l[n].car && l[n].car->red;
    }
    // and on the way to the next lane, wherever that one comes from
    if (c.next >= 0 && left < c.v * 3 + 15) {
        const float mine = -(c.over + left);
        for (const On& o : on_[c.next]) {
            if (o.car == &c || o.s < mine + 0.05f) continue;
            if (left > 0 && !c.go && !o.here) continue;  // for those Free holds it at the line
            const float f = Follow(d, c.v, o.s - mine - kCarLength, o.v);
            if (f < a) a = f, red = o.car && o.car->red;
            break;
        }
    }
    const float stop = left - kStop;
    if (left > 0 && !c.go && left < c.v * c.v / (2 * d.brake * 0.7f) + 10) {
        const float need = stop > 0.1f ? c.v * c.v / (2 * stop) : c.v > 1.5f ? 99.0f : 0.0f;  // m/s2 to stand there
        const bool wait = Red(lane) ? need < 7 : Yellow(lane) && need < 4.0f - 2.0f * d.hurry;
        light = wait;
        if (!wait && c.next >= 0) {
            if (Free(c, left, close)) c.go = left < c.v * c.v / (2 * d.brake) + 3;
            else if (need < 9) light = true;
        }
        if (light) {
            const float f = stop < 0.3f ? -std::max(1.0f, c.v * 4) : need > d.brake * 0.45f ? -need * 1.1f : need > d.brake * 0.3f ? 0.0f : a;
            if (f < a) a = f, red = wait;
            if (wait && left < 12) red = true;  // it stands well before the line
        }
    }
    if (close && c.turn < 0.7f && left <= 0 && c.next >= 0) {  // people cross where it turns to
        const Vec& b = lanes[c.next].p.front();
        float along;
        for (const Vec& p : walkers_)
            if (std::fabs(p.y - c.at.y) < 4 && far_traffic::Beside(p, c.at, b + c.ahead * 3, &along) < 1.7f && along > 2) a = std::min(a, Follow(d, c.v, along - kCarLength * 0.5f - 1, 0));
    }
    if (c.v < 0.15f) {  // it takes a moment to see that one can go
        if (a > 0.05f) {
            if ((c.ready += seconds) < d.wake) a = 0;
        } else {
            c.ready = 0;
        }
        c.still = red ? 0 : c.still + seconds;
    } else {
        c.ready = d.wake;
        c.still = 0;
    }
    c.red = red;
    // it stands before a full road: another way
    if (c.still > 9 && left > 0 && left < 9 && !Red(lane) && lane.next.size() > 1 && !c.real) Choose(c), c.still = 4;
    return std::clamp(a, -8.0f, d.push);
}

// is the lane beside it better? (MOBIL: what it wins, without making the one behind it there brake)
void City::Beside(Car& c, size_t i) {
    const Lane& l = lanes[c.lane];
    const float left = l.length - c.s;
    if (l.side < 0 || c.moved < 1 || c.s < 8 || left < 24 || c.go) return;
    {   // not in a bend
        Vec p, q;
        Point(c.lane, c.s, &p);
        Point(c.lane, std::min(c.s + 40, l.length), &q);
        if (p.x * q.x + p.z * q.z < 0.985f) return;
    }
    const Lane& o = lanes[l.side];
    const float s = c.s * o.length / l.length;
    const auto &mine = on_[c.lane], &there = on_[l.side];
    float now = c.want, then = c.want, here = 200, other = 200;  // the speed ahead in each, the room
    if (i + 1 < mine.size()) here = mine[i + 1].s - c.s - kCarLength, now = mine[i + 1].v;
    auto it = std::upper_bound(there.begin(), there.end(), s, [](float x, const On& k) { return x < k.s; });
    if (it != there.end()) other = it->s - s - kCarLength, then = it->v;
    const Driver& d = c.driver;
    const float free = d.push * (1 - std::pow(c.v / std::max(1.0f, c.want), 4.0f));
    const float a = std::min(free, Follow(d, c.v, here, now)), b = std::min(free, Follow(d, c.v, other, then));
    // which of the two leads to where it goes
    float must = 0;
    if (c.next >= 0 && c.turn < 0.7f && left < 130) {
        const Vec to = lanes[c.next].p.front();
        must = Length(o.p.back() - to) < Length(l.p.back() - to) ? 1.5f : -3.0f;
    }
    if (other < 2.5f || b < -2 || b - a + must < 0.45f - 0.3f * d.hurry) return;
    if (c.v < 1 && here < 2.5f && !c.real) return;  // too near to get out
    if (it != there.begin()) {
        const On& k = *std::prev(it);
        const float gap = s - k.s - kCarLength;
        if (gap < 2 + k.v * 0.4f || Follow(k.car ? k.car->driver : Driver{}, k.v, gap, c.v) < -2.2f + (must > 0 ? -0.8f : 0.0f)) return;
    }
    c.calm = 6 + Random() * 8;
    if (c.real) { c.change = l.side; return; }
    changes++;
    // onto it, and drawn as it slides over
    const uint32_t road = c.next >= 0 ? lanes[c.next].road : 0;
    Vec ahead;
    const Vec at = Point(c.lane, c.s, nullptr);
    c.lane = l.side;
    c.s = Along(c.lane, at);
    const Vec there_at = Point(c.lane, c.s, &ahead);
    c.aside = (at.x - there_at.x) * ahead.z - (at.z - there_at.z) * ahead.x;
    c.moved = 0;
    c.off = c.off + at - (there_at + Vec{ahead.z, 0, -ahead.x} * c.aside);
    int next = -1;
    for (int k : lanes[c.lane].next) if (lanes[k].road == road) next = k;
    if (next >= 0) Head(c, next);
    else Choose(c);
    auto& onto = on_[c.lane];
    onto.insert(std::upper_bound(onto.begin(), onto.end(), c.s, [](float x, const On& k) { return x < k.s; }), {c.s, c.v, &c, true});
}

void City::Step(float seconds, const std::vector<Car*>& theirs, const std::vector<Vec>& walkers, const Vec& eye) {
    if (lanes.empty()) return;
    seconds = std::min(seconds, 0.1f);
    time_ += seconds;
    steps_++;
    walkers_ = walkers;
    for (int n : used_) inside_[n].clear();
    used_.clear();
    for (auto& l : on_) l.clear();
    auto put = [&](Car& c) {
        const Lane& l = lanes[c.lane];
        if (c.s < 0 && c.real) {  // the game has it on its next lane already
            const Vec at = c.at, to = l.p.front();
            on_[c.lane].push_back({c.s, c.v, &c, false});
            used_.push_back(l.from);
            inside_[l.from].push_back({&c, -1, c.lane, at, to});
            return;
        }
        on_[c.lane].push_back({c.s, c.v, &c, true});
        if (c.next < 0) return;
        const bool out = c.s > l.length;
        if (out) on_[c.next].push_back({c.s - l.length - c.over, c.v, &c, false});
        if (!out && !c.go) return;
        used_.push_back(l.to);
        inside_[l.to].push_back({&c, c.lane, c.next, out ? c.at : l.p.back(), lanes[c.next].p.front()});
    };
    for (Car* c : theirs) put(*c);
    for (Car& c : cars) put(c);
    for (auto& l : on_)  // as good as sorted: the cars seldom change their order
        for (size_t i = 1; i < l.size(); i++)
            for (size_t k = i; k > 0 && l[k].s < l[k - 1].s; k--) std::swap(l[k], l[k - 1]);
    static std::vector<Car*> aside;
    aside.clear();
    for (size_t i = 0; i < lanes.size(); i++) {
        const Lane& l = lanes[i];
        if ((steps_ + i) % 32 == 0) {
            const Vec m = l.p[l.p.size() / 2], a = l.p.front(), b = l.p.back();
            away_[i] = std::min({std::hypot(m.x - eye.x, m.z - eye.z), std::hypot(a.x - eye.x, a.z - eye.z), std::hypot(b.x - eye.x, b.z - eye.z)});
        }
        const int layer = away_[i] < kLayer[0] ? 0 : away_[i] < kLayer[1] ? 1 : 2;
        if ((age_[i] += seconds) < kThinks[layer]) continue;
        const float dt = age_[i];
        age_[i] = 0;
        const auto& on = on_[i];
        for (size_t k = on.size(); k-- > 0;) {
            Car* c = on[k].car;
            if (!c || c->lane != int(i) || (!on[k].here && !(c->real && c->s < 0))) continue;
            c->a = Think(*c, k, dt, layer == 0);
            if (c->go && c->s <= l.length && c->next >= 0) {  // the others know at once
                auto& in = inside_[l.to];
                if (std::none_of(in.begin(), in.end(), [&](const Path& p) { return p.car == c; }))
                    used_.push_back(l.to), in.push_back({c, c->lane, c->next, l.p.back(), lanes[c->next].p.front()});
            }
            if (l.side >= 0 && on[k].here && (c->calm -= dt) < 0 && layer < 2) aside.push_back(c);
        }
    }
    for (Car* c : aside) {
        c->calm = 0.4f;
        const auto& on = on_[c->lane];
        for (size_t k = 0; k < on.size(); k++) if (on[k].car == c && on[k].here) { Beside(*c, k); break; }
    }
    // what has not got on for long, and is too far to be watched, goes to where there is room (Fill)
    std::erase_if(cars, [&](const Car& c) { return c.still > 45 && std::hypot(c.at.x - eye.x, c.at.z - eye.z) > 250; });
    const float settle = std::exp(-seconds * 1.2f);
    for (size_t i = 0; i < cars.size(); i++) {
        Car& c = cars[i];
        const float v = std::max(0.0f, c.v + c.a * seconds), d = (c.v + v) * 0.5f * seconds;
        c.v = v;
        c.s += d;
        if (c.moved < 1) c.moved = std::min(1.0f, c.moved + d / std::max(16.0f, c.v * 2.8f));
        const float length = lanes[c.lane].length;
        if (c.moved < 1 && c.s >= length) {  // not all the way over yet: the rest goes as it can
            const Vec side = Unit(Vec{c.ahead.z, 0, -c.ahead.x});
            c.off = c.off + side * (c.aside * (1 - c.moved * c.moved * (3 - 2 * c.moved)));
            c.moved = 1;
        }
        if (c.next < 0) c.s = std::min(c.s, length);
        else if (c.s >= length + c.over) {
            c.s -= length + c.over;
            c.lane = c.next;
            c.moved = 1;
            Choose(c);
        }
        if (c.off.x != 0 || c.off.z != 0) c.off = std::fabs(c.off.x) + std::fabs(c.off.z) + std::fabs(c.off.y) < 0.01f ? Vec{} : c.off * settle;
        // far off it is enough to move it every fourth time
        if (away_[c.lane] < kLayer[1] || (steps_ + i) % 4 == 0) Place(c);
    }
}

void City::Fill(size_t want, const Vec& eye, float clear) {
    if (lanes.empty()) return;
    for (int tries = 0; cars.size() < want && tries < 4000; tries++) {
        const int lane = int(std::lower_bound(until_.begin(), until_.end(), Random() * until_.back()) - until_.begin());
        if (lane >= int(lanes.size()) || lanes[lane].length < 12) continue;
        Car c;
        c.lane = lane;
        c.s = Random() * lanes[lane].length;
        bool room = true;
        for (const On& o : on_[lane]) room &= std::fabs(o.s - c.s) > 14;
        Choose(c);
        Place(c);
        if (!room || std::hypot(c.at.x - eye.x, c.at.z - eye.z) < clear) continue;
        c.look.type = Random() < 8 / 30.0f ? 0 : 1;  // as many cabs as the game has
        if (c.look.type) c.look.nose = int(Random() * 3), c.look.back = int(Random() * 3), c.look.paint = int(Random() * 13);
        c.driver = Someone(c.look.type ? Random() : 0.6f + Random() * 0.4f);  // cabs are always in a hurry
        c.want = 8 + c.driver.hurry * 6;           // the game's speeds
        c.v = c.want * std::min(1.0f, (lanes[lane].length - c.s) / 40);
        c.calm = Random() * 8;
        c.up = -0.065f;  // the game's cars lie that low on their springs
        on_[lane].push_back({c.s, c.v, nullptr, true});
        cars.push_back(c);
    }
}

gpu::far_city::Mover City::Drawn(const Look& k, const Vec& at, const Vec& ahead) {
    const float n = std::max(1e-3f, std::hypot(ahead.x, ahead.z));
    const uint32_t p = k.type ? kPaint[k.paint % 13] : 0xFFFFFF;
    return {{at.x, at.y, at.z}, {ahead.x / n, ahead.z / n}, {uint8_t(p >> 16), uint8_t(p >> 8), uint8_t(p), 0}, uint32_t(k.type ? 1 + k.nose * 3 + k.back : 0)};
}

void People::Set(std::vector<Lane>&& l) {
    lanes = std::move(l);
    all.clear();
    ids_.clear();
    until_.clear();
    ways_.assign(lanes.size() * 2, {});
    std::map<uint32_t, std::vector<int>> at;
    float total = 0;
    for (int i = 0; i < int(lanes.size()); i++) {
        Lane& n = lanes[i];
        n.s.assign(1, 0);
        for (size_t k = 1; k < n.p.size(); k++) n.s.push_back(n.s.back() + Length(n.p[k] - n.p[k - 1]));
        n.length = n.s.back();
        ids_.emplace_back(n.id, i);
        until_.push_back(total += n.length);
        for (int e = 0; e < 2; e++) if (n.ends[e] && (!e || n.ends[1] != n.ends[0])) at[n.ends[e]].push_back(i);
    }
    std::sort(ids_.begin(), ids_.end());
    for (int i = 0; i < int(lanes.size()); i++)
        for (int e = 0; e < 2; e++) {
            const Vec from = e ? lanes[i].p.back() : lanes[i].p.front();
            for (uint32_t x : lanes[i].ends)
                for (int j : at[x])
                    for (int o = 0; o < 2 && j != i; o++) {
                        const Vec to = (o ? lanes[j].p.back() : lanes[j].p.front()) - from;
                        const float d = Length(to);
                        const Lane& l = lanes[i];
                        const Vec u = Unit(e ? l.p.back() - l.p[l.p.size() - 2] : l.p[1] - l.p[0]);
                        const float along = std::fabs(to.x * u.x + to.z * u.z) / std::max(d, 0.01f);
                        const bool street = d > 8;
                        if (d > 32 || (street && along < 0.94f && along > 0.34f)) continue;  // not over the middle of a crossing
                        auto& w = ways_[i * 2 + e];
                        if (std::none_of(w.begin(), w.end(), [&](const Way& k) { return k.lane == j && k.end == bool(o); }))
                            w.push_back({j, bool(o), x, street, std::fabs(to.z) > std::fabs(to.x)});
                    }
        }
}

int People::Find(uint32_t id) const {
    auto it = std::lower_bound(ids_.begin(), ids_.end(), std::make_pair(id, -1));
    return it != ids_.end() && it->first == id ? it->second : -1;
}

void People::Leave(Person& p, const City& cars) {
    const auto& ways = ways_[p.lane * 2 + (p.way > 0)];
    // round the corner, or over a street if the lights are right
    const bool round = Random() < 0.4f;
    std::vector<Way> w;
    for (const Way& k : ways) if (round ? !k.street : k.street && cars.Walk(k.node, k.ns)) w.push_back(k);
    if (w.empty()) for (const Way& k : ways) if (!k.street) w.push_back(k);
    if (w.empty()) { p.way = -p.way; p.next = -1; return; }  // back again
    const Vec from = p.way > 0 ? lanes[p.lane].p.back() : lanes[p.lane].p.front();
    const Way k = w[size_t(Random() * float(w.size())) % w.size()];
    p.next = k.lane;
    p.enter = k.end ? -1 : 1;
    p.over = Length(from - (k.end ? lanes[k.lane].p.back() : lanes[k.lane].p.front())) + 0.01f;
    p.s = 0;
}

void People::Place(Person& p) {
    // where on a lane, the way along it, and to its side
    auto on = [&](int lane, float s, int way, Vec& d) {
        const Lane& l = lanes[lane];
        const int i = std::clamp(int(std::upper_bound(l.s.begin(), l.s.end(), s) - l.s.begin()) - 1, 0, int(l.p.size()) - 2);
        d = Unit(l.p[i + 1] - l.p[i]);
        const Vec q = l.p[i] + d * (s - l.s[i]) + Vec{d.z * p.side, 0, -d.x * p.side};
        d = d * float(way);
        return q;
    };
    Vec d;
    if (p.next < 0) p.at = on(p.lane, std::clamp(p.s, 0.0f, lanes[p.lane].length), p.way, d);
    else {
        const Vec a = on(p.lane, p.way > 0 ? lanes[p.lane].length : 0, p.way, d), b = on(p.next, p.enter > 0 ? 0 : lanes[p.next].length, p.enter, d);
        p.at = a + (b - a) * std::min(1.0f, p.s / p.over);
        if (Length(b - a) > 0.3f) d = Unit(b - a);
    }
    // turns as one does, not at once
    const Vec to = Unit(p.ahead * 0.88f + d * 0.12f);
    p.ahead = p.ahead.x * d.x + p.ahead.z * d.z < -0.9f ? Unit(p.ahead + Vec{d.z, 0, -d.x} * 0.2f) : to;
}

void People::Step(float seconds, const City& cars) {
    seconds = std::min(seconds, 0.1f);
    const float settle = std::exp(-seconds * 1.0f);
    for (Person& p : all) {
        const float d = p.v * seconds * (p.next >= 0 && p.over > 8 ? 1.25f : 1.0f);
        p.walked += d;
        p.off = p.off * settle;
        if (p.next < 0) {
            p.s += d * float(p.way);
            if (p.s < 0 || p.s > lanes[p.lane].length) Leave(p, cars);
        } else if ((p.s += d) >= p.over) {
            p.lane = p.next;
            p.way = p.enter;
            p.s = p.way > 0 ? 0 : lanes[p.lane].length;
            p.next = -1;
        }
        Place(p);
    }
}

void People::Fill(size_t want, int looks, const Vec& eye, float clear) {
    if (lanes.empty() || looks <= 0) return;
    for (int tries = 0; all.size() < want && tries < 6000; tries++) {
        Person p;
        p.lane = int(std::lower_bound(until_.begin(), until_.end(), Random() * until_.back()) - until_.begin());
        if (p.lane >= int(lanes.size())) continue;
        p.s = Random() * lanes[p.lane].length;
        p.way = Random() < 0.5f ? 1 : -1;
        p.side = Random() * 2.4f - 1.2f;
        p.v = 1.4f + Random() * 0.35f;
        p.walked = Random() * 10;
        p.look = int(Random() * float(looks)) % looks;
        for (int i = 0; i < 30; i++) Place(p);
        if (std::hypot(p.at.x - eye.x, p.at.z - eye.z) >= clear) all.push_back(p);
    }
}

bool People::Fit(uint32_t id, const Vec& at, const Vec& ahead, Person& p) {
    int best = Find(id);
    float d = 1e9f, s = 0, side = 0;
    Vec along{};
    auto judge = [&](int lane) {
        const Lane& l = lanes[lane];
        for (size_t i = 0; i + 1 < l.p.size(); i++) {
            const Vec u = Unit(l.p[i + 1] - l.p[i]), q = at - l.p[i];
            const float t = std::clamp(q.x * u.x + q.z * u.z, 0.0f, l.s[i + 1] - l.s[i]), r = std::hypot(q.x - u.x * t, q.z - u.z * t);
            if (r < d) d = r, s = l.s[i] + t, side = q.x * u.z - q.z * u.x, along = u, best = lane;
        }
    };
    if (best >= 0) judge(best);
    if (d > 4)
        for (int i = 0; i < int(lanes.size()); i++)
            if (std::fabs(lanes[i].p[0].x - at.x) + std::fabs(lanes[i].p[0].z - at.z) < lanes[i].length * 1.5f + 20) judge(i);
    if (d > 12) return false;
    p.lane = best;
    p.s = s;
    p.side = std::clamp(side, -1.5f, 1.5f);
    p.way = ahead.x * along.x + ahead.z * along.z >= 0 ? 1 : -1;
    p.ahead = ahead;
    Place(p);
    p.ahead = ahead;
    p.off = at - p.at;
    return true;
}

const gpu::far_city::Mover* City::Draw(const Vec& eye, float hide, uint32_t* count) {
    // some frames of them: the picture is made later, on another thread
    static std::vector<gpu::far_city::Mover> frames[8];
    static int frame = 0;
    auto& out = frames[frame++ % 8];
    out.clear();
    auto put = [&](const Look& k, const Vec& at, const Vec& ahead) {
        if (hide > 0 && std::hypot(at.x - eye.x, at.z - eye.z) < hide) return;
        out.push_back(Drawn(k, at, ahead));
    };
    for (const Car& c : cars) put(c.look, {c.at.x + c.off.x, c.at.y + c.off.y + c.up, c.at.z + c.off.z}, c.ahead);
    for (const Parked& c : parked) put(c.look, c.at, c.ahead);
    if (out.size() > gpu::far_city::kMovers) out.resize(gpu::far_city::kMovers);
    *count = uint32_t(out.size());
    return out.data();
}

}  // namespace far_traffic
