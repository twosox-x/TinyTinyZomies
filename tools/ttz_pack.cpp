// ttz_pack: builds the sealed data pack (src/core/PackFormat.h) for public builds.
//   ttz_pack OUT.pak SRC_ROOT
// packs SRC_ROOT/config/**, SRC_ROOT/assets/** and SRC_ROOT/shaders/compiled/** (as "shaders/…"), zstd level 19,
// HMAC-SHA256 tags with this build's key (ttz_pack_key.h, the same header the game is compiled with).
#include "core/PackFormat.h"
#include "core/Sha256.h"
#include "ttz_pack_key.h"

#include <zstd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace ttz;

struct Item { std::string key; std::vector<uint8_t> comp; uint64_t usize = 0; uint8_t tag[32]; };

static void put(std::vector<uint8_t>& b, const void* p, size_t n) { const uint8_t* q = (const uint8_t*)p; b.insert(b.end(), q, q + n); }
template <class T> static void putv(std::vector<uint8_t>& b, T v) { put(b, &v, sizeof(v)); }   // little-endian hosts only

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: ttz_pack OUT.pak SRC_ROOT\n"); return 2; }
    const fs::path root = argv[2];
    // dev-only content never ships: sources, review captures, lab bakes (not read by the game)
    auto skip = [](const std::string& k) {
        return k.find("/.git") != std::string::npos || k.size() > 3 && (k.compare(k.size() - 3, 3, ".md") == 0) ||
               k.find(".aseprite") != std::string::npos || k.find(".blend") != std::string::npos;
    };
    std::vector<std::pair<std::string, fs::path>> files;
    for (const auto& [dir, prefix] : std::vector<std::pair<fs::path, std::string>>{{root / "config", "config/"}, {root / "assets", "assets/"}, {root / "shaders" / "compiled", "shaders/"}}) {
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (!it->is_regular_file()) continue;
            std::string k = prefix + fs::relative(it->path(), dir).generic_string();
            if (!skip(k)) files.push_back({k, it->path()});
        }
    }
    std::sort(files.begin(), files.end());
    uint8_t key[32]; ttzPackKey(key);
    std::vector<Item> items;
    uint64_t raw = 0;
    for (const auto& [k, p] : files) {
        std::ifstream f(p, std::ios::binary);
        std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        Item it; it.key = k; it.usize = d.size(); raw += d.size();
        it.comp.resize(ZSTD_compressBound(d.size()));
        const size_t n = ZSTD_compress(it.comp.data(), it.comp.size(), d.data(), d.size(), 19);
        if (ZSTD_isError(n)) { std::fprintf(stderr, "zstd failed on %s\n", k.c_str()); return 1; }
        it.comp.resize(n);
        HmacSha256 h(key);
        h.update(k.data(), k.size());
        uint8_t us[8]; for (int i = 0; i < 8; ++i) us[i] = (uint8_t)(it.usize >> (8 * i));
        h.update(us, 8); h.update(it.comp.data(), it.comp.size());
        h.final(it.tag);
        items.push_back(std::move(it));
    }
    // header + index (offsets known once the index size is)
    std::vector<uint8_t> out;
    put(out, pack::kMagic, 8);
    const uint32_t nl = (uint32_t)std::strlen(pack::kNotice);
    putv(out, nl); put(out, pack::kNotice, nl);
    putv(out, (uint32_t)items.size());
    uint64_t idxSize = 0;
    for (const Item& it : items) idxSize += 2 + it.key.size() + 56;
    uint64_t off = out.size() + idxSize;
    for (const Item& it : items) {
        putv(out, (uint16_t)it.key.size()); put(out, it.key.data(), it.key.size());
        putv(out, off); putv(out, (uint64_t)it.comp.size()); putv(out, it.usize); put(out, it.tag, 32);
        off += it.comp.size();
    }
    for (const Item& it : items) put(out, it.comp.data(), it.comp.size());
    HmacSha256 h(key); h.update(out.data(), out.size());
    uint8_t tag[32]; h.final(tag); put(out, tag, 32);
    std::memset(key, 0, sizeof(key));
    std::ofstream o(argv[1], std::ios::binary);
    o.write((const char*)out.data(), (std::streamsize)out.size());
    if (!o) { std::fprintf(stderr, "cannot write %s\n", argv[1]); return 1; }
    std::printf("ttz_pack: %zu files, %.1f MB -> %.1f MB (%s)\n", items.size(), raw / 1048576.0, out.size() / 1048576.0, argv[1]);
    return 0;
}
