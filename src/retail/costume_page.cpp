// The player's painted suits (tools/suit_painter, gpu/painted_suit.h) in the game's own costume page (UNLOCKABLES > COSTUMES).
//
// alternate_costumes, retail: a wheel of six icons, the chosen one second from the top.
//   Init 0x001F6A50 (each time the page opens), OnDeactivate 0x001F72A0, a step 0x001F7A60 (eax 1 up, -1 down; the chosen
//   slot is moved already), its texts and big icon 0x001F7970 (this in esi), OnCross 0x001F7FC0
//   +0x114 the chosen slot, +0x118 the one before, +0x150 the model shown (0: locked)
//   +0xC4 the slots, 0xC each: the icon's quad, its nglTexture, unlocked (byte)
//   0x004C1B44 six names of the models shown (packs "ch_vwr_..."), 0x004C1B5C six costumes for the script's
//   set_hero_costume(str); a slot's name is the game's text 0x16E + slot
// Here the slots are places on a longer wheel, the six costumes and then the painted suits: when one goes from one end to the
// other it gets another entry's icon, names and lock. Showing the model, changing the costume and leaving stay the game's.
//
// A painted suit needs the costume it was painted on. The game puts the hero in the world by name
// (world_dynamics_system::add_player, 0x001106E0): with a suit worn, a costume's name becomes that of the suit's own costume, so
// the choice holds in the next run too. It is Settings::painted_suit; nothing of it is in the game's saves.
//
// Agent knob "allcostumes 1": the game's costumes unlocked, for tests. Nothing is stored.
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/agent.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "game_texts.h"
#include "gpu/painted_suit.h"
#include "gpu/texture.h"
#include "kernel/kernel.h"

namespace {

using namespace kernel;
namespace suits = gpu::painted_suit;

#ifdef _WIN32
constexpr bool kPainted = true;
#else
constexpr bool kPainted = false;  // drawn by the Direct3D 12 renderer alone
#endif

constexpr uint32_t kShown = 0x004C1B44, kCostume = 0x004C1B5C, kGame = 0x00507844;
constexpr int kSlots = 6, kClassic = 3;
constexpr uint32_t kTextSize = 160;

struct Entry {
    int costume = 0;       // of the game's six
    std::string suit, name;  // a painted suit's
    bool open = false;     // needs no unlocking
};
std::vector<Entry> g_entries;
int g_at = 0;                          // the chosen entry
int g_slot_entry[kSlots];
uint32_t g_shown[kSlots], g_costume[kSlots];  // the game's tables
uint32_t g_icon[kSlots];               // the game's icons (nglTexture), this opening's
bool g_unlocked[kSlots];
uint32_t g_mem = 0;                    // a text, a name, then a header and an nglTexture for each slot
uint32_t g_pixels = 0;

int CostumeOf(const std::string& model) {
    static const char* const kModels[kSlots] = {"arachno", "peter", "kapusonlu", "klasik", "siyah", "gures"};
    for (int i = 0; i < kSlots; i++)
        if (model == kModels[i]) return i;
    return -1;
}

std::string Setting() {
    std::lock_guard lock(app::UiLock());
    return app::Get().painted_suit;
}

// capitals in the characters of the game's fonts; a Turkish name's i is dotted
std::string Letters(const std::string& utf8) {
    std::vector<uint32_t> u;
    bool turkish = false;
    for (size_t i = 0; i < utf8.size();) {
        uint32_t c = uint8_t(utf8[i++]);
        const int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (more) c &= 0x3Fu >> more;
        for (int k = 0; k < more && i < utf8.size(); k++) c = c << 6 | (uint8_t(utf8[i++]) & 0x3F);
        u.push_back(c);
    }
    {
        std::lock_guard lock(app::UiLock());
        turkish = app::Get().menu_language == 1;
    }
    std::string s;
    for (uint32_t c : u) {
        if (c == 'i' && turkish) c = 0x130;
        else if (c >= 'a' && c <= 'z') c -= 32;
        else if (c >= 0xE0 && c <= 0xFE && c != 0xF7) c -= 32;
        else if (c == 0x15F || c == 0x11F) c--;
        if (s.size() < kTextSize - 1) s += char(game_texts::Code(c));
    }
    return s;
}

void Put(uint32_t at, const std::string& s) {
    const size_t n = std::min(s.size(), size_t(kTextSize - 1));
    std::memcpy(HostPtr(at), s.data(), n);
    *GuestByte(at + uint32_t(n)) = 0;
}

bool Memory() {
    if (g_mem) return true;
    const uint32_t mem = mem::AllocSystem(kTextSize * 2 + kSlots * 0xA0);
    g_pixels = mem::AllocContiguousHost(kSlots * suits::kIcon * suits::kIcon * 4, 0x1000);
    if (mem && g_pixels) g_mem = mem;
    return g_mem != 0;
}

// the painted suit's own picture as the slot's texture, made like the game's one; 0: it has none
uint32_t Picture(int slot, const std::string& suit, uint32_t like) {
    constexpr uint32_t n = suits::kIcon, bytes = n * n * 4;
    std::vector<uint8_t> px;
    if (!like || !R32(like + 0x30) || !suits::Icon(suit, px)) return 0;
    const uint32_t header = g_mem + kTextSize * 2 + uint32_t(slot) * 0xA0, texture = header + 0x20, data = g_pixels + uint32_t(slot) * bytes;
    const auto spread = [](uint32_t v) {
        uint32_t r = 0;
        for (uint32_t b = 0; b < 7; b++) r |= (v >> b & 1) << (2 * b);
        return r;
    };
    uint8_t* out = static_cast<uint8_t*>(HostPtr(data));
    for (uint32_t y = 0; y < n; y++)
        for (uint32_t x = 0; x < n; x++) std::memcpy(out + size_t(spread(x) | spread(y) << 1) * 4, px.data() + size_t(y * n + x) * 4, 4);
    const uint32_t game = R32(like + 0x30);
    std::memcpy(HostPtr(header), HostPtr(game), 0x14);
    W32(header + 4, mem::PhysicalFromVirtual(data));
    W32(header + 12, (R32(game + 12) & 0xFF) | 0x06 << 8 | 1 << 16 | 7 << 20 | 7 << 24);  // A8R8G8B8, one level
    W32(header + 16, 0);
    std::memcpy(HostPtr(texture), HostPtr(like), 0x74);
    W32(texture + 0x10, n);
    W32(texture + 0x14, n);
    W32(texture + 0x30, header);
    gpu::MarkDirty(header);
    return texture;
}

template <class Fn> void Call(X86Context& ctx, uint8_t* base, uint32_t ecx, uint32_t arg, Fn f) {
    const X86Context kept = ctx;
    ctx.esp = (ctx.esp - 0x100) & ~15u;
    X86_MEM32(ctx.esp) = 0;
    X86_MEM32(ctx.esp + 4) = arg;
    ctx.ecx = ecx;
    f(ctx, base);
    ctx = kept;
}

void Fill(X86Context& ctx, uint8_t* base, uint32_t self, int slot, int entry) {
    if (g_slot_entry[slot] == entry) return;
    g_slot_entry[slot] = entry;
    const Entry& e = g_entries[size_t(entry)];
    W32(kShown + uint32_t(slot) * 4, g_shown[e.costume]);
    W32(kCostume + uint32_t(slot) * 4, g_costume[e.costume]);
    const uint32_t at = self + 0xC4 + uint32_t(slot) * 0xC, quad = R32(at);
    uint32_t icon = e.suit.empty() ? 0 : Picture(slot, e.suit, g_icon[e.costume]);
    if (!icon) icon = g_icon[e.costume];
    W32(at + 4, icon);
    *GuestByte(at + 8) = e.open || g_unlocked[e.costume];
    const uint32_t set = R32(R32(quad) + 0x74);  // the quad's texture
    Call(ctx, base, quad, icon, [set](X86Context& c, uint8_t* b) { x86_icall(c, b, set); });
}

// every slot from the chosen one: it stands second from the top
void FillAll(X86Context& ctx, uint8_t* base, uint32_t self) {
    const int n = int(g_entries.size()), chosen = int(R32(self + 0x114));
    for (int s = 0; s < kSlots; s++) {
        const int place = (s - chosen + 7) % kSlots;
        Fill(ctx, base, self, s, (g_at + place - 1 + n) % n);
    }
    suits::Preview(g_entries[size_t(g_at)].suit.c_str());
}

void Close() {
    if (g_entries.empty()) return;
    for (int i = 0; i < kSlots; i++) W32(kShown + uint32_t(i) * 4, g_shown[i]), W32(kCostume + uint32_t(i) * 4, g_costume[i]);
    g_entries.clear();
    suits::Preview(nullptr);
}

}  // namespace

X86_EXTERN_FUNC(__imp__sub_001F7890);
X86_FUNC(sub_001F7890) {  // is the costume of this number unlocked? (gv_unlockable_costumes), ret 4
    if (agent::On() && agent::Knob("allcostumes") > 0) {
        ctx.eax = 1;
        ctx.esp += 8;
        return;
    }
    __imp__sub_001F7890(ctx, base);
}

X86_EXTERN_FUNC(sub_001F7970);
X86_EXTERN_FUNC(__imp__sub_001F6A50);
X86_FUNC(sub_001F6A50) {  // Init, this in ecx
    const uint32_t self = ctx.ecx;
    Close();
    __imp__sub_001F6A50(ctx, base);
    if (!kPainted) return;
    const auto list = suits::List();
    if (list.empty() || !Memory()) return;
    for (int i = 0; i < kSlots; i++) {
        g_shown[i] = R32(kShown + uint32_t(i) * 4), g_costume[i] = R32(kCostume + uint32_t(i) * 4);
        g_icon[i] = R32(self + 0xC8 + uint32_t(i) * 0xC);
        g_unlocked[i] = *GuestByte(self + 0xCC + uint32_t(i) * 0xC) != 0;
        g_slot_entry[i] = -1;
        g_entries.push_back({i, "", "", false});
    }
    // the way back while the game keeps his usual suit locked too
    if (!g_unlocked[kClassic]) g_entries.push_back({kClassic, "", "", true});
    const std::string worn = Setting();
    g_at = 0;
    for (const auto& s : list) {
        const int costume = CostumeOf(s.model);
        if (costume < 0) continue;
        if (s.id == worn) g_at = int(g_entries.size());
        g_entries.push_back({costume, s.id, Letters(s.name), true});
    }
    if (!g_at && !g_unlocked[0]) g_at = std::min(kSlots, int(g_entries.size()) - 1);  // not on a question mark
    FillAll(ctx, base, self);
    const X86Context kept = ctx;
    ctx.esp = (ctx.esp - 0x100) & ~15u;
    X86_MEM32(ctx.esp) = 0;
    ctx.esi = self;
    sub_001F7970(ctx, base);
    ctx = kept;
}

X86_EXTERN_FUNC(__imp__sub_001F7970);
X86_FUNC(sub_001F7970) {  // the chosen slot's name and icon, this in esi
    if (g_entries.empty()) return __imp__sub_001F7970(ctx, base);
    const Entry& e = g_entries[size_t(g_at)];
    const uint32_t texts = R32(R32(R32(kGame) + 0x7C)), id = 0x16E + R32(ctx.esi + 0x114);
    const uint32_t line = texts + id * 4, own = R32(line);
    uint32_t text = R32(texts + (0x16E + uint32_t(e.costume)) * 4);
    if (!e.suit.empty()) Put(text = g_mem, e.name);
    W32(line, text);
    __imp__sub_001F7970(ctx, base);
    W32(line, own);
}

X86_EXTERN_FUNC(__imp__sub_001F7A60);
X86_FUNC(sub_001F7A60) {  // a step, this in ecx
    if (!g_entries.empty()) {
        const int n = int(g_entries.size());
        g_at = (g_at + (int32_t(ctx.eax) < 0 ? 1 : n - 1)) % n;
        FillAll(ctx, base, ctx.ecx);
    }
    __imp__sub_001F7A60(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_001F72A0);
X86_FUNC(sub_001F72A0) {  // OnDeactivate
    __imp__sub_001F72A0(ctx, base);
    Close();
}

X86_EXTERN_FUNC(__imp__sub_001F7FC0);
X86_FUNC(sub_001F7FC0) {  // OnCross: wear it
    if (!g_entries.empty() && R32(ctx.ecx + 0x150)) {
        const std::string suit = g_entries[size_t(g_at)].suit;
        std::lock_guard lock(app::UiLock());
        if (app::Get().painted_suit != suit) {
            app::Get().painted_suit = suit;
            app::Save();
        }
        LOGI("costume page: %s", suit.empty() ? "one of the game's own" : suit.c_str());
    }
    __imp__sub_001F7FC0(ctx, base);
}

uint32_t PeterPlace(uint8_t* base, std::string& name);  // peter.cpp
void PeterPlaced(X86Context& ctx, uint8_t* base);
X86_EXTERN_FUNC(__imp__sub_001106E0);
X86_FUNC(sub_001106E0) {  // world_dynamics_system::add_player(world, const mString& name): +4 length, +8 text
    const uint32_t world = X86_MEM32(ctx.esp + 4), name = X86_MEM32(ctx.esp + 8), length = R32(name + 4), text = R32(name + 8);
    std::string to, asked = text ? static_cast<const char*>(HostPtr(text)) : "";
    const std::string first = asked;
    const uint32_t there = X86_MEM32(world + 0x230) || !text ? 0 : PeterPlace(base, asked);
    if (there) X86_MEM32(world + 0x230) = there;  // the place is taken from who stands there
    if (const std::string worn = kPainted ? Setting() : ""; !worn.empty() && text) {
        int costume = -1;
        for (const auto& s : suits::List())
            if (s.id == worn) costume = CostumeOf(s.model);
        const auto known = [](int i) {
            const uint32_t t = R32(kCostume + uint32_t(i) * 4);
            return std::string(t ? static_cast<const char*>(HostPtr(t)) : "");
        };
        for (int i = 0; costume >= 0 && i < kSlots; i++)
            if (asked == known(i)) to = known(costume);
    }
    if (to.empty()) to = asked;
    if (to == first || !Memory()) {
        __imp__sub_001106E0(ctx, base);
    } else {
        LOGI("costume: %s asked, %s", first.c_str(), to.c_str());
        Put(g_mem + kTextSize, to);
        W32(name + 4, uint32_t(to.size()));
        W32(name + 8, g_mem + kTextSize);
        __imp__sub_001106E0(ctx, base);
        W32(name + 4, length);
        W32(name + 8, text);
    }
    if (there) PeterPlaced(ctx, base);
}
