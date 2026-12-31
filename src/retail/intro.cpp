// The boot logo movies (Marvel_Logo, Activision, Treyarch_Logo) are skipped when skip_intro_movies is on.
//
// FrontEndMenuSystem's boot state (retail 0x001CAD56, debug 0x00CEF980 case 2) plays them one after another with
// movie_manager::load_and_play_movie(name, name, 0) (0x001C54E0, cdecl), and stops the chain when one returns true
// ("skipped with a button"). Returning true for the first one, without playing it, skips all three; the movies the
// game plays elsewhere (attract, cut scenes, unlockables) are untouched.
#include <cstring>

#include "cpu/x86_ops.h"

extern bool g_skip_intro_movies;  // src/common/game_info.cpp

namespace {

// the return addresses of the three boot calls
bool BootLogoCall(uint32_t ret) { return ret == 0x001CAD67 || ret == 0x001CAD7F || ret == 0x001CAD97; }

}  // namespace

void FilmBegins(const char* name, uint32_t ret);  // src/retail/cut_scene_skip.cpp
void FilmEnds(uint8_t* base, bool skipped);
#ifdef _WIN32
#include "app/films_hd.h"
#endif

X86_EXTERN_FUNC(__imp__sub_001C54E0);
X86_FUNC(sub_001C54E0) {
    if (g_skip_intro_movies && BootLogoCall(X86_MEM32(ctx.esp))) {
        ctx.eax = 1;     // "skipped": the boot state plays no further logo
        ctx.esp += 4;    // ret (cdecl: the caller drops the arguments)
        return;
    }
    const uint32_t name = X86_MEM32(ctx.esp + 4);
    const char* film = name ? reinterpret_cast<const char*>(X86_HOST(name)) : "";
    FilmBegins(film, X86_MEM32(ctx.esp));
#ifdef _WIN32
    films_hd::Begin(film);
#endif
    __imp__sub_001C54E0(ctx, base);
#ifdef _WIN32
    films_hd::End();
#endif
    FilmEnds(base, (ctx.eax & 0xFF) != 0);
}

// The title's LOADING bar (main_menu_start::Update, retail 0x001EA960, debug 0x00D26760). While the front end loads
// the bar grows 0.002 a frame; once the game says it is loaded (g_game_ptr+0x4D) it grows 0.02 a frame, and only at
// 0.99 does PRESS START come: up to 50 frames (~1.7 s at 30 fps) of animation after the loading is done. With
// skip_intro_movies on, a loaded game's bar is full at once, so PRESS START comes the same frame.
namespace {

constexpr uint32_t kGamePtr = 0x00507844;

float GetF(uint8_t* base, uint32_t a) {
    float f;
    uint32_t u = X86_MEM32(a);
    std::memcpy(&f, &u, 4);
    return f;
}

}  // namespace

void MenuMouseTitle();  // src/retail/menu_mouse.cpp: a click on the title is start

X86_EXTERN_FUNC(__imp__sub_001EA960);
X86_FUNC(sub_001EA960) {
    MenuMouseTitle();
    const uint32_t self = ctx.ecx;
    if (g_skip_intro_movies && self) {
        const uint32_t menu = X86_MEM32(self + 0x12C);
        const uint32_t game = X86_MEM32(kGamePtr);
        const int16_t phase = int16_t(X86_MEM16(self + 0x12A));
        if (menu && game && X86_MEM32(menu + 0x30) == 3 && phase >= 2 && X86_MEM8(game + 0x4D) &&
            GetF(base, self + 0x120) < 1.0f)
            X86_MEM32(self + 0x120) = 0x3F800000;  // 1.0
    }
    __imp__sub_001EA960(ctx, base);
}
