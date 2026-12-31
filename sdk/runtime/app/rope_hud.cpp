// The web rope's crosshair and its few words (core/rope_hud.h). Render thread, inside the ImGui frame.
#include <algorithm>
#include <chrono>

#include <imgui.h>

#include "app/app.h"
#include "core/rope_hud.h"

namespace app {

void DrawRopeHud() {
    using namespace rope_hud;
    using clock = std::chrono::steady_clock;
    const auto now = clock::now();
    auto since = [&](clock::time_point t) { return std::chrono::duration<float>(now - t).count(); };
    static uint32_t last_beat = 0, last_hint = 0;
    static clock::time_point beat_at, hint_at;
    if (const uint32_t b = beat; b != last_beat) last_beat = b, beat_at = now;
    if (since(beat_at) > 0.3f) return;
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const ImVec2 mid{screen.x / 2, screen.y / 2};
    const float k = screen.y / 1080;
    ImDrawList* d = ImGui::GetBackgroundDrawList();
    if (const uint32_t a = aim) {
        const uint32_t solid = a == 2 ? 255 : 115;
        if (a == 2) d->AddCircleFilled(mid, 14 * k, IM_COL32(255, 255, 255, 64), 32);
        d->AddCircle(mid, 17 * k, IM_COL32(0, 0, 0, solid), 32, 3 * k);
        d->AddCircle(mid, 14 * k, IM_COL32(255, 255, 255, solid), 32, 3 * k);
    }
    if (const uint32_t h = hint; h != last_hint) last_hint = h, hint_at = now;
    const float age = since(hint_at);
    if (!last_hint || age > 1.2f) return;
    const bool tr = Get().menu_language == 1;
    const char* text = nullptr;
    switch (Hint(last_hint & 0xFF)) {
        case Hint::LeftFull: text = tr ? "Sol elin dolu" : "Your left hand is full"; break;
        case Hint::RightFull: text = tr ? "Sağ elin dolu" : "Your right hand is full"; break;
        case Hint::BothFull: text = tr ? "İki elin de ip tutuyor (ip tuşu: birleştir)" : "Both hands hold a rope (rope key: join them)"; break;
        case Hint::Snap: text = tr ? "İp koptu!" : "SNAP!"; break;
        default: return;
    }
    const float size = 30 * k;
    ImFont* font = ImGui::GetFont();
    const ImVec2 w = font->CalcTextSizeA(size, 1e6f, 0, text);
    const ImVec2 at{mid.x - w.x / 2, screen.y * 0.72f};
    const uint32_t solid = uint32_t(255 * std::clamp((1.2f - age) / 0.3f, 0.0f, 1.0f));
    for (int x = -1; x <= 1; x++)
        for (int y = -1; y <= 1; y++)
            if (x || y) d->AddText(font, size, {at.x + x * 2 * k, at.y + y * 2 * k}, IM_COL32(0, 0, 0, solid), text);
    d->AddText(font, size, at, IM_COL32(255, 255, 255, solid), text);
}

}  // namespace app
