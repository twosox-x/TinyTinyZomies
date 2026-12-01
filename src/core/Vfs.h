#pragma once
// The one choke point for reading game data (config/, assets/, shaders). Dev builds read the loose files exactly as
// before (the path as given). Public builds (TTZ_PUBLIC_BUILD) read only from the sealed data.pak next to the
// executable: every entry is HMAC-verified on read, the whole pack at start; no loose-file fallback.
#include <cstdint>
#include <string>
#include <vector>

namespace ttz::vfs {

// public builds: open + verify data.pak (false + err: refuse to start). Dev builds: nothing to do (true).
bool init(std::string& err);
bool sealed();   // true in a public build (data from the pack only)

// read a data file; `path` may be absolute / relative / resolved against the source dir (dev) - public builds map it to
// its pack key (from its "config/", "assets/" or "shaders/" segment)
bool read(const std::string& path, std::vector<uint8_t>& out);
bool readText(const std::string& path, std::string& out);
bool exists(const std::string& path);
// as SDL_LoadFile: an SDL_malloc'd buffer (SDL_free it), nullptr when missing
void* loadSdl(const std::string& path, size_t* size);
// every file under a directory (recursive), as paths read() accepts
std::vector<std::string> list(const std::string& dir);

} // namespace ttz::vfs
