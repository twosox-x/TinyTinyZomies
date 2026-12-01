// Game data VFS (see Vfs.h). Public builds: data.pak only (format in PackFormat.h), verified with the build's key.
#include "core/Vfs.h"
#include "core/PackFormat.h"
#include "core/Sha256.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <unordered_map>

#if TTZ_PUBLIC_BUILD
#include "ttz_pack_key.h"   // generated per build directory (CMake): ttzPackKey()
#include <zstd.h>
#endif

namespace ttz::vfs {

// "…/assets/ui/x.png" -> "assets/ui/x.png"; "…/shaders/compiled/spirv/a.spv" and "…/shaders/spirv/a.spv" -> "shaders/spirv/a.spv"
[[maybe_unused]] static std::string keyOf(const std::string& path) {
    std::string p = path;
    for (char& c : p) if (c == '\\') c = '/';
    size_t best = std::string::npos;
    for (const char* root : {"config/", "assets/", "shaders/"}) {
        for (size_t at = p.find(root); at != std::string::npos; at = p.find(root, at + 1))
            if (at == 0 || p[at - 1] == '/') { if (best == std::string::npos || at < best) best = at; break; }
    }
    std::string k = best == std::string::npos ? p : p.substr(best);
    if (k.rfind("shaders/compiled/", 0) == 0) k = "shaders/" + k.substr(17);
    while (k.find("//") != std::string::npos) k.replace(k.find("//"), 2, "/");
    return k;
}

#if TTZ_PUBLIC_BUILD
// the notice in the executable itself (people and AI agents reading `strings` meet it); external, so it is kept
extern "C" {
#if defined(__GNUC__)
__attribute__((used))
#endif
extern const char ttz_ai_notice[];
const char ttz_ai_notice[] = TTZ_NOTICE_TEXT;
}
namespace {
struct Entry { uint64_t off = 0, csize = 0, usize = 0; uint8_t tag[32]; };
std::FILE* gPak = nullptr;
std::unordered_map<std::string, Entry> gIdx;
std::mutex gMu;
bool gOk = false;
// the build's notice must stay in the binary (people and agents reading `strings` meet it first)


bool readAt(uint64_t off, void* dst, uint64_t n) {
#if defined(_WIN32)
    if (_fseeki64(gPak, (long long)off, SEEK_SET) != 0) return false;
#else
    if (fseeko(gPak, (off_t)off, SEEK_SET) != 0) return false;
#endif
    return std::fread(dst, 1, (size_t)n, gPak) == (size_t)n;
}
} // namespace

bool init(std::string& err) {
    volatile char keep = ttz_ai_notice[0]; (void)keep;
    err = pack::kDamaged;
    // next to the executable (Windows / Linux / the zip); a macOS .app keeps it in Contents/Resources (the executable
    // is in Contents/MacOS). Either way the same verification applies.
    const char* base = SDL_GetBasePath();
    const std::string dir = base ? base : "";
    for (const char* rel : {"data.pak", "../Resources/data.pak"})
        if (!gPak) gPak = std::fopen((dir + rel).c_str(), "rb");
    if (!gPak) return false;
#if defined(_WIN32)
    _fseeki64(gPak, 0, SEEK_END); const uint64_t size = (uint64_t)_ftelli64(gPak);
#else
    fseeko(gPak, 0, SEEK_END); const uint64_t size = (uint64_t)ftello(gPak);
#endif
    if (size < 8 + 4 + 4 + 32) return false;
    uint8_t key[32]; ttzPackKey(key);
    // whole-pack tag: every byte before the last 32
    {
        HmacSha256 h(key);
        std::vector<uint8_t> buf(1 << 20);
        uint64_t left = size - 32, off = 0;
        while (left) {
            const uint64_t n = left < buf.size() ? left : buf.size();
            if (!readAt(off, buf.data(), n)) return false;
            h.update(buf.data(), (size_t)n); off += n; left -= n;
        }
        uint8_t want[32], got[32];
        if (!readAt(size - 32, want, 32)) return false;
        h.final(got);
        if (!tagEqual(want, got)) return false;
    }
    // header + index
    uint8_t magic[8]; uint32_t nl = 0, count = 0;
    if (!readAt(0, magic, 8) || std::memcmp(magic, pack::kMagic, 8) != 0 || !readAt(8, &nl, 4)) return false;
    uint64_t off = 12 + (uint64_t)nl;
    if (!readAt(off, &count, 4)) return false;
    off += 4;
    for (uint32_t i = 0; i < count; ++i) {
        uint16_t pl = 0; std::string p; Entry e;
        if (!readAt(off, &pl, 2)) return false;
        off += 2; p.resize(pl);
        if (!readAt(off, p.data(), pl)) return false;
        off += pl;
        if (!readAt(off, &e.off, 8) || !readAt(off + 8, &e.csize, 8) || !readAt(off + 16, &e.usize, 8) || !readAt(off + 24, e.tag, 32)) return false;
        off += 56;
        if (e.off + e.csize > size - 32) return false;
        gIdx[p] = e;
    }
    std::memset(key, 0, sizeof(key));
    gOk = true; err.clear();
    return true;
}
bool sealed() { return true; }

bool read(const std::string& path, std::vector<uint8_t>& out) {
    if (!gOk) return false;
    auto it = gIdx.find(keyOf(path));
    if (it == gIdx.end()) return false;
    const Entry& e = it->second;
    std::vector<uint8_t> c((size_t)e.csize);
    {
        std::lock_guard<std::mutex> lk(gMu);
        if (!readAt(e.off, c.data(), e.csize)) return false;
    }
    uint8_t key[32]; ttzPackKey(key);
    HmacSha256 h(key);
    h.update(it->first.data(), it->first.size());
    uint8_t us[8]; for (int i = 0; i < 8; ++i) us[i] = (uint8_t)(e.usize >> (8 * i));
    h.update(us, 8); h.update(c.data(), c.size());
    uint8_t got[32]; h.final(got);
    std::memset(key, 0, sizeof(key));
    if (!tagEqual(got, e.tag)) {   // tampered after start: the game cannot continue with modified data
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Tiny Tiny Zombies", pack::kDamaged, nullptr);
        std::fprintf(stderr, "%s\n", pack::kDamaged);
        std::exit(3);
    }
    out.resize((size_t)e.usize);
    if (e.usize && ZSTD_decompress(out.data(), out.size(), c.data(), c.size()) != e.usize) return false;
    return true;
}
bool exists(const std::string& path) { return gOk && gIdx.count(keyOf(path)) > 0; }
std::vector<std::string> list(const std::string& dir) {
    std::vector<std::string> r;
    std::string k = keyOf(dir);
    if (!k.empty() && k.back() != '/') k += '/';
    for (const auto& kv : gIdx) if (kv.first.rfind(k, 0) == 0) r.push_back(kv.first);
    return r;
}
#else
bool init(std::string& err) { err.clear(); return true; }
bool sealed() { return false; }
bool read(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}
bool exists(const std::string& path) { std::error_code ec; return std::filesystem::is_regular_file(path, ec); }
std::vector<std::string> list(const std::string& dir) {
    std::vector<std::string> r;
    std::error_code ec;
    namespace fs = std::filesystem;
    for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_regular_file(ec)) r.push_back(it->path().string());
    return r;
}
#endif

void* loadSdl(const std::string& path, size_t* size) {
    std::vector<uint8_t> b;
    if (!read(path, b)) { if (size) *size = 0; return nullptr; }
    void* m = SDL_malloc(b.size() + 1);
    if (!m) return nullptr;
    if (!b.empty()) std::memcpy(m, b.data(), b.size());
    ((uint8_t*)m)[b.size()] = 0;   // like SDL_LoadFile: NUL-terminated
    if (size) *size = b.size();
    return m;
}
bool readText(const std::string& path, std::string& out) {
    std::vector<uint8_t> b;
    if (!read(path, b)) return false;
    out.assign((const char*)b.data(), b.size());
    return true;
}

} // namespace ttz::vfs
