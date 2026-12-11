// [xbe] names (usm-recomp addition): readable names for the generated code. Nothing here changes what the code
// does: functions keep their sub_XXXXXXXX symbols (hooks and GUEST() bind to them); names only go into comments,
// usm_names.h (SYM_<name> for GUEST()/GUEST_ORIG()) and the file layout (src/<original source file>).
#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <map>

#include "codegen.h"

namespace fs = std::filesystem;

static std::string Fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
static std::string Fmt(const char* f, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, f);
    std::vsnprintf(buf, sizeof(buf), f, ap);
    va_end(ap);
    return buf;
}

static void WriteIfChanged2(const fs::path& p, const std::string& text) {
    std::ifstream in(p, std::ios::binary);
    if (in) {
        std::string old((std::istreambuf_iterator<char>(in)), {});
        if (old == text) return;
    }
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << text;
}

// a line comment must not end in a backslash (it would continue onto the next line)
static std::string CommentSafe(std::string s) {
    for (size_t i = 0; i + 1 < s.size(); i++)
        if (s[i] == '*' && s[i + 1] == '/') s[i] = 'x';
    while (!s.empty() && (s.back() == '\\' || s.back() == ' ')) s.pop_back();
    return s;
}

std::string CodeGen::Describe(uint32_t v) const {
    auto n = an_.cfg.names.find(v);
    if (n != an_.cfg.names.end() && !n->second.name.empty()) return n->second.name + "()";
    auto l = an_.cfg.labels.find(v);
    if (l != an_.cfg.labels.end()) return l->second;
    const xbe::Section* s = an_.img.SectionAt(v);
    if (!s || an_.IsCode(v)) return {};
    std::string str = an_.img.CStr(v);
    if (str.size() < 3 || str.size() > 400) return {};
    for (unsigned char c : str)
        if (c < 0x20 || c > 0x7E) return {};
    if (str.size() > 70) str = str.substr(0, 67) + "...";
    return "\"" + str + "\"";
}

std::string CodeGen::Note(uint32_t va, const ZydisDecodedInstruction& in, const ZydisDecodedOperand* ops) const {
    std::string out;
    for (unsigned i = 0; i < in.operand_count_visible; i++) {
        const ZydisDecodedOperand& o = ops[i];
        uint32_t v = 0;
        if (o.type == ZYDIS_OPERAND_TYPE_IMMEDIATE)
            v = o.imm.is_relative ? uint32_t(va + in.length + o.imm.value.s) : uint32_t(o.imm.value.u);
        else if (o.type == ZYDIS_OPERAND_TYPE_MEMORY && o.mem.base == ZYDIS_REGISTER_NONE &&
                 o.mem.segment != ZYDIS_REGISTER_FS)
            v = uint32_t(o.mem.disp.value);
        else
            continue;
        if (v < an_.img.base) continue;
        std::string d = Describe(v);
        if (!d.empty()) out += (out.empty() ? "    ; " : ", ") + d;
    }
    return CommentSafe(out);
}

std::string CodeGen::Header(uint32_t entry) const {
    auto n = an_.cfg.names.find(entry);
    if (n == an_.cfg.names.end()) return {};
    const NameInfo& ni = n->second;
    std::string s = "// ";
    if (!ni.name.empty()) s += ni.name + (ni.conf == "low" ? " (uncertain)" : "");
    else s += "(unnamed)";
    if (!ni.debug.empty()) s += "    debug build: 0x" + ni.debug;
    return CommentSafe(s) + "\n";
}

// source path -> file under src/: c:/usm/src/game/foo.cpp -> src/game/foo.cpp, a header gets .cpp appended
static std::string SourceFile(std::string src) {
    std::replace(src.begin(), src.end(), '\\', '/');
    std::string low = src;
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    for (const char* root : {"c:/usm/src/", "c:/usm/"}) {
        std::string r = root;
        if (low.rfind(r, 0) == 0) {
            low = low.substr(r.size());
            break;
        }
    }
    if (low.size() > 1 && low[1] == ':') return {};  // another drive: SDK or library code
    std::string out;
    for (char c : low) out += (std::isalnum((unsigned char)c) || c == '/' || c == '.' || c == '_' || c == '-') ? c : '_';
    while (out.find("..") != std::string::npos) out.replace(out.find(".."), 2, "_");
    if (out.empty() || out.front() == '/') return {};
    if (out.size() < 4 || out.compare(out.size() - 4, 4, ".cpp")) out += ".cpp";  // foo.c, foo.h -> foo.c.cpp: C++
    return "src/" + out;
}

static std::string Ident(const std::string& name) {
    std::string out;
    for (size_t i = 0; i < name.size(); i++) {
        if (name.compare(i, 2, "::") == 0) {
            out += "__";
            i++;
        } else if (name[i] == '~') {
            out += "dtor_";
        } else if (std::isalnum((unsigned char)name[i]) || name[i] == '_') {
            out += name[i];
        } else if (!out.empty() && out.back() != '_') {
            out += '_';
        }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    if (!out.empty() && std::isdigit((unsigned char)out[0])) out = "_" + out;
    return out;
}

void CodeGen::EmitNames(const std::vector<uint32_t>& funcs, std::vector<uint32_t>& rest) {
    std::map<std::string, std::vector<uint32_t>> files;
    rest.clear();
    for (uint32_t f : funcs) {
        auto n = an_.cfg.names.find(f);
        std::string file = n == an_.cfg.names.end() ? std::string() : SourceFile(n->second.source);
        if (file.empty()) rest.push_back(f);
        else files[file].push_back(f);
    }
    std::string list;
    size_t placed = 0;
    for (auto& [file, fs_] : files) {
        std::string text = "// Recompiled code of " + file.substr(4) +
                           ": the functions symbol matching placed in this source file.\n"
                           "// Generated by xbe_recomp: edit the game's own code in src/, not here.\n"
                           "#include \"x86_recomp_shared.h\"\n\n";
        for (uint32_t f : fs_) text += EmitFunction(f);
        WriteIfChanged2(out_ / file, text);
        list += file + "\n";
        placed += fs_.size();
    }
    WriteIfChanged2(out_ / "named_sources.txt", list);

    // usm_names.h: SYM_<name> for GUEST(name) / GUEST_ORIG(name) in the host's own code
    std::map<std::string, int> seen;
    for (auto& [va, ni] : an_.cfg.names)
        if (!ni.name.empty()) seen[Ident(ni.name)]++;
    std::string h = "#pragma once\n// Game function names (high/medium confidence matches), for GUEST()/GUEST_ORIG() from xdk/hle.h.\n"
                    "// Overloads and repeated names get the address appended.\n";
    size_t named = 0;
    std::set<uint32_t> fset(funcs.begin(), funcs.end());
    for (auto& [va, ni] : an_.cfg.names) {
        if (ni.name.empty() || ni.conf == "low" || !fset.count(va)) continue;
        std::string id = Ident(ni.name);
        if (id.empty()) continue;
        if (seen[id] > 1 || an_.cfg.symbols.count(id) || an_.cfg.data.count(id)) id += Fmt("_%08X", va);
        h += Fmt("#define SYM_%s %08X  // ", id.c_str(), va) + CommentSafe(ni.name) + "\n";
        named++;
    }
    WriteIfChanged2(out_ / "usm_names.h", h);
    std::fprintf(stderr, "names: %zu functions in %zu source files, %zu in usm_names.h, %zu in partitions\n", placed,
                 files.size(), named, rest.size());
}
