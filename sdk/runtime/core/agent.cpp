// usm-recomp addition: agent mode, see agent.h and AGENT.md
#include "core/agent.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <utility>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "kernel/kernel.h"

namespace agent {

namespace {

using clock = std::chrono::steady_clock;

std::mutex g_lock;
std::filesystem::path g_dir;
uintmax_t g_read = 0;  // bytes of cmd.txt already taken
std::string g_shot, g_trace, g_skip, g_uishot;
bool g_trace_next = false;
std::map<std::string, double> g_knobs;
clock::time_point g_t0 = clock::now(), g_last_status = clock::now();
uint32_t g_last_frame = 0;

struct Action {
    clock::time_point until;
    int digital = -1, analog = -1;  // button
    int stick = -1;                 // 0 left, 1 right
    int16_t x = 0, y = 0;
};
std::vector<Action> g_actions;
clock::time_point g_lag_press{}, g_lag_seen{}, g_lag_drawn{};  // knob "lag"
uint32_t g_lag_present = 0;                                    // the present that shows it
// "mouse DX DY SECS": the mouse moves DX, DY counts a second (x right, y down) for SECS
clock::time_point g_mouse_until, g_mouse_last;
double g_mouse_rx = 0, g_mouse_ry = 0;
// the menu pointer: "cursor", "click", "wheel"
bool g_cursor_set = false;
float g_cursor_x = 0, g_cursor_y = 0;
uint32_t g_cursor_moves = 0, g_left_downs = 0, g_right_downs = 0;
int g_wheel = 0;
bool g_goals = false;  // "goals"
clock::time_point g_left_until;

const char* kDigital[] = {"up", "down", "left", "right", "start", "back", "lthumb", "rthumb"};
const char* kAnalog[] = {"a", "b", "x", "y", "black", "white", "lt", "rt"};

void OutLocked(const std::string& line) {
    if (FILE* f = std::fopen((g_dir / "out.txt").string().c_str(), "ab")) {
        std::fprintf(f, "%s\n", line.c_str());
        std::fclose(f);
    }
}

std::string Safe(std::string s) {
    for (char& c : s)
        if (!(std::isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.')) c = '_';
    return s.empty() ? "shot" : s;
}

void Command(const std::string& line, uint32_t frame) {
    std::istringstream in(line);
    std::string cmd;
    in >> cmd;
    if (cmd.empty() || cmd[0] == '#') return;
    double secs = 0.25;
    auto ok = [&](const std::string& what) { OutLocked("ok " + std::to_string(frame) + " " + what); };
    if (cmd == "press" || cmd == "hold") {
        std::string b;
        in >> b;
        if (cmd == "hold") secs = 1.0;
        in >> secs;
        Action a;
        a.until = clock::now() + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(secs));
        for (int i = 0; i < 8; i++) {
            if (b == kDigital[i]) a.digital = i;
            if (b == kAnalog[i]) a.analog = i;
        }
        if (a.digital < 0 && a.analog < 0) return OutLocked("error unknown button " + b);
        g_actions.push_back(a);
        g_lag_press = clock::now(), g_lag_seen = g_lag_drawn = {}, g_lag_present = 0;
        ok(line);
    } else if (cmd == "stick") {
        std::string which;
        double x = 0, y = 0;
        in >> which >> x >> y >> secs;
        Action a;
        a.until = clock::now() + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(secs));
        a.stick = which == "r" || which == "R" ? 1 : 0;
        a.x = int16_t(std::max(-1.0, std::min(1.0, x)) * 32767);
        a.y = int16_t(std::max(-1.0, std::min(1.0, y)) * 32767);
        g_actions.push_back(a);
        ok(line);
    } else if (cmd == "mouse") {
        in >> g_mouse_rx >> g_mouse_ry >> secs;
        g_mouse_last = clock::now();
        g_mouse_until = g_mouse_last + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(secs));
        ok(line);
    } else if (cmd == "cursor") {  // cursor X Y: the menu pointer on the game's 640x480 grid
        in >> g_cursor_x >> g_cursor_y;
        g_cursor_set = true;
        g_cursor_moves++; g_lag_press = g_lag_seen = clock::now(), g_lag_drawn = {}, g_lag_present = 0;
        ok(line);
    } else if (cmd == "click") {  // click [left|right] [SECS]: a press, held SECS (default 0.1)
        std::string b = "left";
        in >> b;
        secs = 0.1;
        in >> secs;
        if (b == "right") {
            g_right_downs++;
        } else {
            g_left_downs++;
            g_left_until = clock::now() + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(secs));
        }
        ok(line);
    } else if (cmd == "wheel") {  // wheel N: notches, away from the user positive
        int n = 0;
        in >> n;
        g_wheel += n;
        ok(line);
    } else if (cmd == "goals") {  // the city goals' key
        g_goals = true;
        ok(line);
    } else if (cmd == "release") {
        g_actions.clear();
        g_mouse_until = {};
        ok(line);
    } else if (cmd == "uishot") {  // the window's picture with the overlays (settings menu), as shown
        std::string name;
        in >> name;
        g_uishot = (g_dir / (Safe(name.empty() ? "ui_" + std::to_string(frame) : name) + ".bmp")).string();
    } else if (cmd == "shot") {
        std::string name;
        in >> name;
        g_shot = (g_dir / (Safe(name.empty() ? "shot_" + std::to_string(frame) : name) + ".bmp")).string();
    } else if (cmd == "trace") {
        std::string name;
        in >> name;
        g_trace = (g_dir / (Safe(name.empty() ? "trace_" + std::to_string(frame) : name) + ".txt")).string();
        g_trace_next = true;
    } else if (cmd == "skip") {
        in >> g_skip;
        if (g_skip == "off") g_skip.clear();
        ok(line);
    } else if (cmd == "set") {
        std::string k;
        double v = 0;
        in >> k >> v;
        g_knobs[k] = v;
        ok(line);
    } else if (cmd == "peek") {  // peek ADDR LEN NAME: guest bytes (virtual address, hex) to agent/NAME.bin
        std::string at, name;
        uint32_t len = 0;
        in >> at >> len >> name;
        uint32_t va = uint32_t(std::strtoul(at.c_str(), nullptr, 16));
        len = std::min<uint32_t>(len, 64u << 20);
        auto path = g_dir / (Safe(name.empty() ? at : name) + ".bin");
        std::ofstream f(path, std::ios::binary);
        if (f) f.write(reinterpret_cast<const char*>(kernel::HostPtr(va)), std::streamsize(len));
        ok(line);
    } else if (cmd == "mark") {
        LOGW("agent: mark %s", line.c_str() + std::min<size_t>(line.size(), 5));
        ok(line);
    } else if (cmd == "quit") {
        OutLocked("ok " + std::to_string(frame) + " quit");
        logx::Flush();
        std::_Exit(0);
    } else {
        OutLocked("error unknown command: " + line);
    }
}

}  // namespace

bool On() {
    static const bool on = [] {
        const char* e = std::getenv("USM_AGENT");
        return e && *e && std::strcmp(e, "0") != 0;
    }();
    return on;
}

void Frame(uint32_t frame) {
    if (!On()) return;
    std::lock_guard lock(g_lock);
    if (g_dir.empty()) {
        g_dir = app::ExeDir() / "agent";
        std::error_code ec;
        std::filesystem::create_directories(g_dir, ec);
        // commands written before the game started are not replayed
        g_read = std::filesystem::exists(g_dir / "cmd.txt", ec) ? std::filesystem::file_size(g_dir / "cmd.txt", ec) : 0;
        OutLocked("ready frame " + std::to_string(frame));
    }
    g_last_frame = frame;
    std::error_code ec;
    uintmax_t size = std::filesystem::file_size(g_dir / "cmd.txt", ec);
    if (!ec && size > g_read) {
        std::ifstream f(g_dir / "cmd.txt", std::ios::binary);
        f.seekg(std::streamoff(g_read));
        std::string chunk(size_t(size - g_read), '\0');
        f.read(chunk.data(), std::streamsize(chunk.size()));
        size_t end = chunk.rfind('\n');
        if (end != std::string::npos) {
            g_read += end + 1;
            std::istringstream lines(chunk.substr(0, end + 1));
            for (std::string line; std::getline(lines, line);) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                Command(line, frame);
            }
        }
    }
    auto now = clock::now();
    if (now - g_last_status >= std::chrono::seconds(1)) {
        static uint32_t last = 0;
        double dt = std::chrono::duration<double>(now - g_last_status).count();
        g_last_status = now;
        if (FILE* f = std::fopen((g_dir / "status.txt").string().c_str(), "wb")) {
            std::fprintf(f, "frame %u\ntime %.1f\nfps %.1f\n", frame, std::chrono::duration<double>(now - g_t0).count(),
                         (frame - last) / dt);
            std::fclose(f);
        }
        last = frame;
    }
}

void Pad(int port, input::Pad& p) {
    if (!On() || port != 0) return;
    std::lock_guard lock(g_lock);
    p.connected = true;
    auto now = clock::now();
    for (auto it = g_actions.begin(); it != g_actions.end();) {
        if (now > it->until) {
            it = g_actions.erase(it);
            continue;
        }
        if (g_lag_seen == clock::time_point{}) g_lag_seen = now;
        if (it->digital >= 0) p.buttons |= uint16_t(1u << it->digital);
        if (it->analog >= 0) p.analog[it->analog] = 0xFF;
        if (it->stick == 0) p.lx = it->x, p.ly = it->y;
        if (it->stick == 1) p.rx = it->x, p.ry = it->y;
        ++it;
    }
}

void LagChanged() {
    if (!On()) return;
    std::lock_guard lock(g_lock);
    if (g_lag_seen == clock::time_point{} || g_lag_drawn != clock::time_point{}) return;
    g_lag_drawn = clock::now();
    g_lag_present = g_last_frame + 1;
}

void LagShown(uint32_t present) {
    if (!On() || Knob("lag") <= 0) return;
    std::lock_guard lock(g_lock);
    if (!g_lag_present || present < g_lag_present) return;
    auto ms = [](clock::time_point t) { return std::to_string(std::chrono::duration<double, std::milli>(t - g_lag_press).count()).substr(0, 5); };
    OutLocked("lag read " + ms(g_lag_seen) + " drawn " + ms(g_lag_drawn) + " shown " + ms(clock::now()));
    g_lag_present = 0;
}

std::string UiShotPath() {
    if (!On()) return {};
    std::lock_guard lock(g_lock);
    std::string s;
    s.swap(g_uishot);
    return s;
}

std::string ShotPath() {
    if (!On()) return {};
    std::lock_guard lock(g_lock);
    std::string s;
    s.swap(g_shot);
    return s;
}

void ShotDone(const std::string& path, uint32_t w, uint32_t h) {
    std::lock_guard lock(g_lock);
    OutLocked("ok " + std::to_string(g_last_frame) + " shot " + path + " " + std::to_string(w) + "x" + std::to_string(h));
}

std::string TracePath() {
    if (!On()) return {};
    std::lock_guard lock(g_lock);
    if (!g_trace_next) return {};
    g_trace_next = false;
    return g_trace;
}

const char* Skip() {
    if (!On()) return nullptr;
    std::lock_guard lock(g_lock);
    static std::string copy;
    copy = g_skip;
    return copy.empty() ? nullptr : copy.c_str();
}

bool MouseLook(float& dx, float& dy) {
    std::lock_guard lock(g_lock);
    dx = dy = 0;
    auto now = clock::now();
    if (g_mouse_last >= g_mouse_until) return false;
    auto end = std::min(now, g_mouse_until);
    double dt = std::chrono::duration<double>(end - g_mouse_last).count();
    g_mouse_last = end;
    dx = float(g_mouse_rx * dt);
    dy = float(g_mouse_ry * dt);
    return dx != 0 || dy != 0;
}

bool Pointer(float& x, float& y, uint32_t& moves, uint32_t& left_downs, uint32_t& right_downs, bool& left_held,
             int& wheel) {
    if (!On()) return false;
    std::lock_guard lock(g_lock);
    if (!g_cursor_set) return false;
    x = g_cursor_x, y = g_cursor_y;
    moves = g_cursor_moves;
    left_downs = g_left_downs, right_downs = g_right_downs;
    left_held = clock::now() < g_left_until;
    wheel = g_wheel;
    return true;
}

bool GoalsKey() {
    std::lock_guard lock(g_lock);
    return std::exchange(g_goals, false);
}

double Knob(const char* name) {
    if (!On()) return 0;
    std::lock_guard lock(g_lock);
    auto it = g_knobs.find(name);
    return it == g_knobs.end() ? 0 : it->second;
}

void Out(const char* fmt, ...) {
    if (!On()) return;
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    std::lock_guard lock(g_lock);
    OutLocked(buf);
}

}  // namespace agent
