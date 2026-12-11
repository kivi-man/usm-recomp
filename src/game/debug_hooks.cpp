// Ultimate Spider-Man hooks that only log, while the port is brought up.
#include <cstring>
#include <string>

#include "core/log.h"
#include "cpu/x86_ops.h"
#include "kernel/kernel.h"

// 0x00460796 (XGRPH): XGAssembleShader(name, src, len, flags, ppConstants, ppCompiled, ppErrors, ...) as the game's
// shader text helper 0x0037E930 calls it: logs the result, the source's start and the error log
X86_EXTERN_FUNC(__imp__sub_00460796);
X86_FUNC(sub_00460796) {
    uint32_t from = X86_MEM32(ctx.esp), src = X86_MEM32(ctx.esp + 8), len = X86_MEM32(ctx.esp + 12);
    uint32_t flags = X86_MEM32(ctx.esp + 16), compiled = X86_MEM32(ctx.esp + 24), errors = X86_MEM32(ctx.esp + 28);
    static int logged = 0;
    // no error log asked: point ppErrorLog at a spare dword between .data's end (0x5E5818) and DOLBY (0x5E5820)
    if (!errors) {
        errors = 0x5E5818;
        X86_MEM32(errors) = 0;
        X86_MEM32(ctx.esp + 28) = errors;
    }
    __imp__sub_00460796(ctx, base);
    if (logged < 8 || (int32_t)ctx.eax < 0) {
        logged++;
        std::string text;
        for (uint32_t i = 0; src && i < len && i < 160; i++) {
            char c = (char)X86_MEM8(src + i);
            text += (c == '\n' || c == '\r') ? '|' : c;
        }
        LOGI("usm: XGAssembleShader from %08X len %u flags %X -> %08X compiled %08X errors %08X: %s", from, len, flags,
             ctx.eax, compiled ? X86_MEM32(compiled) : 0, errors ? X86_MEM32(errors) : 0, text.c_str());
        uint32_t eb = errors ? X86_MEM32(errors) : 0;
        if (eb) {  // XGBUFFER: refcount, pData, size
            LOGI("usm:   error buffer words %08X %08X %08X %08X", X86_MEM32(eb), X86_MEM32(eb + 4), X86_MEM32(eb + 8),
                 X86_MEM32(eb + 12));
            for (uint32_t k = 0; k < 4; k++) {
                uint32_t pd = X86_MEM32(eb + 4 * k), n = X86_MEM32(eb + 4 * k + 4);
                if (pd < 0x10000 || pd >= 0xF0000000 || n == 0 || n > 4096) continue;
                std::string msg;
                for (uint32_t i = 0; i < n && i < 600; i++) {
                    char c = (char)X86_MEM8(pd + i);
                    if (!c) break;
                    msg += (c == 10 || c == 13) ? '|' : c;
                }
                LOGI("usm:   error log (+%u): %s", 4 * k, msg.c_str());
            }
        }
    }
}

// 0x003CBC3B: the XAPI case-blind string compare (CompareStringA, then a fallback) the shader assembler checks its
// keywords with: the first calls, with both strings and the result
X86_EXTERN_FUNC(__imp__sub_003CBC3B);
X86_FUNC(sub_003CBC3B) {
    uint32_t from = X86_MEM32(ctx.esp), a = X86_MEM32(ctx.esp + 4), b = X86_MEM32(ctx.esp + 8);
    static int logged = 0;
    __imp__sub_003CBC3B(ctx, base);
    if (logged < 12) {
        logged++;
        auto str = [&](uint32_t p) {
            std::string s;
            for (uint32_t i = 0; p && i < 40; i++) {
                char c = (char)X86_MEM8(p + i);
                if (!c) break;
                s += (c >= 32 && c < 127) ? c : '?';
            }
            return s;
        };
        LOGI("usm: stricmp from %08X '%s' '%s' -> %d", from, str(a).c_str(), str(b).c_str(), (int32_t)ctx.eax);
    }
}

// 0x0039D1E0: binds a pack object to its class, looked up by the key at +0x28 in the registry 0x5C3238; logs keys
// the registry does not know (the lookup 0x00358B60 returns 0 and the original then reads through it)
X86_EXTERN_FUNC(__imp__sub_0039D1E0);
X86_EXTERN_FUNC(sub_00358B60);
X86_FUNC(sub_0039D1E0) {
    uint32_t obj = X86_MEM32(ctx.esp + 4), from = X86_MEM32(ctx.esp);
    // the lookup, as the original makes it: ecx registry, one stack argument (the key's address)
    X86Context probe = ctx;
    probe.ecx = 0x5C3238;
    probe.esp -= 8;
    X86_MEM32(probe.esp + 4) = obj + 0x28;
    X86_MEM32(probe.esp) = 0;  // return address slot, unused by the host call
    sub_00358B60(probe, base);
    if (!probe.eax) {
        std::string key;
        for (uint32_t i = 0; i < 32; i++) {
            char c = (char)X86_MEM8(obj + 0x28 + i);
            if (!c) break;
            key += (c >= 32 && c < 127) ? c : '?';
        }
        LOGE("usm: pack object %08X from %08X: no class for key words %08X %08X %08X %08X '%s'", obj, from,
             X86_MEM32(obj + 0x28), X86_MEM32(obj + 0x2C), X86_MEM32(obj + 0x30), X86_MEM32(obj + 0x34), key.c_str());
    }
    __imp__sub_0039D1E0(ctx, base);
}
