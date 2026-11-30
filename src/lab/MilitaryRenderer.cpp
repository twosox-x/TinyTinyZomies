// MilitaryRenderer (WS-B): the military asset GPU path, extracted from MilitaryLab without behaviour changes (the
// lab's review captures are pixel-identical before / after). See MilitaryRenderer.h.
#include "lab/MilitaryRenderer.h"
#include "lab/TracerMotion.h"

#include "gpu/GpuContext.h"
#include "render/Camera.h"
#include "render/CharacterRenderer.h"
#include "render/Renderer.h"
#include "sim/CrowdSim.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ttz {

namespace {
constexpr uint32_t kMaxPlaceholderChars = 64;
constexpr float kPi = 3.14159265f;
constexpr float kCanopyHold = 2.5f, kCanopyDissolve = 2.5f;   // parachute canopies after canopy_ground (MILITARY_ANIMS.md 2.3.3)
static_assert(sizeof(MilitaryRenderer::CharU) == 240 && sizeof(MilitaryRenderer::AttU) == 48);
using Inst = CityRenderer::GpuInstance;

// quaternions (x, y, z, w), same conventions as zombie_pose.glsl
void qmul(const float a[4], const float b[4], float o[4]) {
    float r[4] = {a[3] * b[0] + b[3] * a[0] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] + b[3] * a[1] + a[2] * b[0] - a[0] * b[2],
                  a[3] * b[2] + b[3] * a[2] + a[0] * b[1] - a[1] * b[0], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
    std::memcpy(o, r, sizeof(r));
}
void qrotv(const float q[4], const float v[3], float out[3]) {
    float tx = 2.f * (q[1] * v[2] - q[2] * v[1]), ty = 2.f * (q[2] * v[0] - q[0] * v[2]), tz = 2.f * (q[0] * v[1] - q[1] * v[0]);
    float r[3] = {v[0] + q[3] * tx + (q[1] * tz - q[2] * ty), v[1] + q[3] * ty + (q[2] * tx - q[0] * tz), v[2] + q[3] * tz + (q[0] * ty - q[1] * tx)};
    std::memcpy(out, r, sizeof(r));
}
void qconj(const float q[4], float o[4]) { o[0] = -q[0]; o[1] = -q[1]; o[2] = -q[2]; o[3] = q[3]; }
void qnorm(float q[4]) { float l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]); for (int k = 0; k < 4; ++k) q[k] /= l > 0 ? l : 1.f; }
void qnlerp(const float a[4], const float b[4], float w, float o[4]) {   // shortest arc
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3], sg = d < 0 ? -1.f : 1.f;
    for (int k = 0; k < 4; ++k) o[k] = a[k] * (1.f - w) + sg * b[k] * w;
    qnorm(o);
}
void qarc(const float u[3], const float v[3], float o[4]) {   // shortest rotation taking unit u to unit v
    float c[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]}, d = u[0] * v[0] + u[1] * v[1] + u[2] * v[2];
    if (d < -0.9999f) { o[0] = 1; o[1] = 0; o[2] = 0; o[3] = 0; return; }
    o[0] = c[0]; o[1] = c[1]; o[2] = c[2]; o[3] = 1.f + d;
    qnorm(o);
}
void quatToEulerXYZ(const float q[4], float e[3]) {   // R = Rx * Ry * Rz (three.js 'XYZ')
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float m11 = 1 - 2 * (y * y + z * z), m12 = 2 * (x * y - w * z), m13 = 2 * (x * z + w * y);
    float m22 = 1 - 2 * (x * x + z * z), m23 = 2 * (y * z - w * x), m32 = 2 * (y * z + w * x), m33 = 1 - 2 * (x * x + y * y);
    e[1] = std::asin(std::clamp(m13, -1.f, 1.f));
    if (std::fabs(m13) < 0.9999f) { e[0] = std::atan2(-m23, m33); e[2] = std::atan2(-m12, m11); }
    else { e[0] = std::atan2(m32, m22); e[2] = 0.f; }
}
void yawQuat(float yaw, float q[4]) { q[0] = 0; q[1] = std::sin(0.5f * yaw); q[2] = 0; q[3] = std::cos(0.5f * yaw); }
uint16_t packHalf(float f) {   // float -> IEEE half (round toward zero; small values flush to 0)
    uint32_t x;
    std::memcpy(&x, &f, 4);
    uint32_t sign = (x >> 16) & 0x8000u, e = (x >> 23) & 0xFFu, m = x & 0x7FFFFFu;
    int he = (int)e - 127 + 15;
    if (e == 0 || he <= 0) return (uint16_t)sign;
    if (he >= 31) return (uint16_t)(sign | 0x7C00u);
    return (uint16_t)(sign | ((uint32_t)he << 10) | (m >> 13));
}
float length(V3 a) { return std::sqrt(dot(a, a)); }
float hashf(uint32_t x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return (x & 0xFFFFFF) / 16777216.f; }
// zombie body standard joints (zombie_parts.glsl ZP_PIVOT / ZP_SLOT_PARENT)
const float kPivot[10][3] = {{0, 14, 0}, {0, 8, 0}, {3, 13.5f, 0}, {3, 10, 0}, {-3, 13.5f, 0}, {-3, 10, 0}, {1.5f, 8, 0}, {1.5f, 4, 0}, {-1.5f, 8, 0}, {-1.5f, 4, 0}};
const int kParent[10] = {1, -1, 1, 2, 1, 4, -1, 6, -1, 8};
// gear dropped beyond LOD0 (a few pixels at RTS distance)
bool smallGear(const std::string& n) {
    return n == "gear_shinL" || n == "gear_shinR" || n == "gear_thighL" || n == "gear_thighR" || n == "gear_forearmL";
}
// ejection ports, weapon space (docs/MILITARY_ANIMS.md 6)
void ejectPort(const std::string& kind, float p[3]) {
    if (kind == "mg") { p[0] = -0.07f; p[1] = 0.10f; p[2] = 0.12f; }
    else if (kind == "sniper") { p[0] = -0.05f; p[1] = 0.10f; p[2] = 0.03f; }
    else { p[0] = -0.05f; p[1] = 0.08f; p[2] = 0.10f; }
}
std::string dataPathMil(const std::string& rel) {   // cwd, next to the executable, then the source tree
    SDL_PathInfo info;
    if (SDL_GetPathInfo(rel.c_str(), &info)) return rel;
    const char* base = SDL_GetBasePath();
    std::string p = std::string(base ? base : "") + rel;
    if (SDL_GetPathInfo(p.c_str(), &info)) return p;
#ifdef TTZ_SOURCE_DIR
    std::string q = std::string(TTZ_SOURCE_DIR) + "/" + rel;
    if (SDL_GetPathInfo(q.c_str(), &info)) return q;
#endif
    return rel;
}
float srgbToLinear(float s) { return s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f); }
} // namespace

bool MilitaryRenderer::init(GpuContext& gpu, CityRenderer& city, CharacterRenderer& chars, const CrowdSim& sim, float bodyVoxel) {
    gpu_ = &gpu;
    city_ = &city;
    chars_ = &chars;
    sim_ = &sim;
    bodyVoxel_ = bodyVoxel;
    if (!lib_.load(dataPathMil("assets/military"), bodyVoxel_)) lib_.buildPlaceholders(bodyVoxel_);
    pPose_ = gpu_->loadCompute("mil_pose", 64);
    pAttach_ = gpu_->loadCompute("mil_attach", 64);
    if (!pPose_ || !pAttach_) return false;
    constexpr SDL_GPUBufferUsageFlags rw = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE |
                                           SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    charBuf_ = gpu_->createBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ, kMaxChars * (uint32_t)sizeof(CharU), "milChars");
    attBuf_ = gpu_->createBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ, kMaxAtts * (uint32_t)sizeof(AttU), "milAtts");
    joints_ = gpu_->createBuffer(rw, kMaxChars * 20 * 16, "milJoints");
    segs_ = gpu_->createBuffer(rw, kMaxPlaceholderChars * 10 * 32, "milSegs");
    insts_ = gpu_->createBuffer(rw, (kMaxAtts + kMaxCpuInst) * (uint32_t)sizeof(Inst), "milInsts");
    SDL_GPUTransferBufferCreateInfo tci{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                        kMaxChars * (uint32_t)sizeof(CharU) + kMaxAtts * (uint32_t)sizeof(AttU) + kMaxCpuInst * (uint32_t)sizeof(Inst), 0};
    tb_ = SDL_CreateGPUTransferBuffer(gpu_->device(), &tci);
    buildMarkers();   // appends marker materials + models after the library's (library ids unchanged)
    buildFortBags();  // appends hand-laid sandbag wall segments (library palette, new models + props only)
    buildZombieMaterials();
    buildGiantFx();   // [GIANT FX] after every other material / model (their ids unchanged)
    mats_ = city_->createMaterialBuffer(lib_.palette);
    lib_.premeshed.resize(lib_.models.size());
    // R19 #2: body / gear models of every soldier (not weapons, FX, tools) get a soldier-zombie variant mesh
    std::vector<uint8_t> bodyModel(lib_.models.size(), 0);
    for (const MilInfantry& inf : lib_.infantry)
        for (size_t a = 0; a < inf.atts.size(); ++a)
            if (inf.atts[a].model >= 0 && inf.atts[a].model < (int)bodyModel.size() && !inf.atts[a].fx && (int)a != inf.weaponAtt)
                bodyModel[(size_t)inf.atts[a].model] = 1;
    std::vector<std::pair<int, CityMesh>> variants;
    zombieMesh_.assign(lib_.models.size(), -1);
    for (size_t i = 0; i < lib_.models.size(); ++i) {
        CityMesh m = lib_.premeshed[i].verts.empty() ? meshVoxelModel(lib_.models[i]) : lib_.premeshed[i];
        if (bodyModel[i] && !zombieMat_.empty()) {
            CityMesh z = m;
            bool changed = false;
            // blood: some cloth quads (6 vertices, one voxel face run) of the torso / limbs turn dark red
            const bool quads = z.verts.size() % 6 == 0 && zombieBlood_ >= 0;
            for (size_t q = 0; quads && q < z.verts.size(); q += 6) {
                const CityVertex& v0 = z.verts[q];
                if (zombieMat_[v0.mat] < 0 || !zombieCloth_[v0.mat]) continue;
                uint32_t h = (uint32_t)(v0.x + 4096) * 73856093u ^ (uint32_t)(v0.y + 4096) * 19349663u ^ (uint32_t)(v0.z + 4096) * 83492791u ^ (uint32_t)i * 2654435761u;
                h = (h ^ (h >> 13)) * 1274126177u;
                if ((h >> 8) % 100u < 24u)
                    for (int k = 0; k < 6; ++k) z.verts[q + (size_t)k].mat = (uint8_t)zombieBlood_;
            }
            for (CityVertex& v : z.verts) {
                if ((int)v.mat == zombieBlood_ && quads) { changed = true; continue; }
                if (zombieMat_[v.mat] >= 0) { v.mat = (uint8_t)zombieMat_[v.mat]; changed = true; }
            }
            if (changed) variants.push_back({(int)i, std::move(z)});
        }
        std::array<float, 6> b{1e9f, 1e9f, 1e9f, -1e9f, -1e9f, -1e9f};
        for (const CityVertex& v : m.verts) {
            float p[3] = {m.origin[0] + v.x * m.scaleXZ, m.origin[1] + v.y * m.scaleY, m.origin[2] + v.z * m.scaleXZ};
            for (int k = 0; k < 3; ++k) { b[k] = std::min(b[k], p[k]); b[3 + k] = std::max(b[3 + k], p[k]); }
        }
        meshBounds_.push_back(b);
        meshTris_.push_back((uint32_t)(m.idx.size() / 3));
        meshes_.push_back(city_->uploadExternalMesh(m, "milModel"));
    }
    for (auto& [model, z] : variants) {   // appended after the library meshes: library ids unchanged
        zombieMesh_[(size_t)model] = (int)meshes_.size();
        meshBounds_.push_back(meshBounds_[(size_t)model]);
        meshTris_.push_back((uint32_t)(z.idx.size() / 3));
        meshes_.push_back(city_->uploadExternalMesh(z, "milZombie"));
    }
    attBuckets_.resize(meshes_.size());
    instBuckets_.resize(meshes_.size());
    markerBuckets_.resize(meshes_.size());
    return true;
}

// R19 #2: soldier zombie materials. Skin (skin*, skinDark*) -> zombie skins (the zombie renderer's grey-green family),
// lips -> dark dried blood, eyes -> the zombies' emissive green glow, cloth / gear fabric -> grimy (darker, a little
// blood-brown). Appended to the palette (library ids unchanged); variant meshes remap their vertex materials.
void MilitaryRenderer::buildZombieMaterials() {
    zombieMat_.assign(256, -1);
    zombieCloth_.assign(256, 0);
    zombieBlood_ = -1;
    auto starts = [](const std::string& n, const char* p) { return n.rfind(p, 0) == 0; };
    std::vector<std::pair<int, CityMaterial>> add;
    const size_t n0 = lib_.palette.size();
    for (size_t i = 0; i < n0 && i < 256; ++i) {
        const CityMaterial& o = lib_.palette[i];
        const std::string& n = o.name;
        CityMaterial m = o;
        m.name = "zombie_" + n;
        if (starts(n, "skin")) {   // light skins -> ZP_SKINS[1] family, dark -> a darker rotten green
            const bool dark = starts(n, "skinDark");
            const float k = dark ? 0.62f : 1.f;
            m.r = srgbToLinear(0.66f * k); m.g = srgbToLinear(0.74f * k); m.b = srgbToLinear(0.36f * k);   // ~ZP_SKINS[0], a touch paler
        } else if (n == "lip") {
            m.r = srgbToLinear(0.30f); m.g = srgbToLinear(0.10f); m.b = srgbToLinear(0.09f);
        } else if (n == "eyeDark") {   // the zombies' eyes (character.frag TAG_EYE: unlit emissive 0.55, 2.2, 0.45 linear):
            // albedo x 2.0 steady emission + the small lit albedo term of city.frag ~= the same colour and strength, day
            // and night (the soldier's eye voxels: one voxel each, like the zombies')
            m.r = 0.25f; m.g = 1.f; m.b = 0.2045f;
            m.gloss = 0.f; m.roughness = 1.f;
            m.flags |= MAT_EMISSIVE; m.emissiveMode = EM_STEADY; m.emissiveNight = 2.15f; m.emissiveDay = 2.0f;
        } else if (starts(n, "olive") || starts(n, "coyote") || starts(n, "ranger") || starts(n, "mc") || n == "webbing" || n == "tan" ||
                   n == "khaki" || n == "fde" || starts(n, "scarf") || starts(n, "nomex") || n == "canvas" || n == "strap") {
            // desaturated and sickly: the camo keeps its light / dark pattern (his uniform) but loses its colour towards
            // a pale grey-green rot, so the figure reads like the zombies' grey-green, not like the living troops' tan / olive
            const float lum = 0.2126f * o.r + 0.7152f * o.g + 0.0722f * o.b;
            const float rot[3] = {0.62f, 0.74f, 0.52f};   // grey-green hue (linear, x luminance)
            const float l = std::min(0.30f, lum * 1.25f + 0.035f);
            m.r = o.r * 0.25f + l * rot[0] * 0.75f; m.g = o.g * 0.25f + l * rot[1] * 0.75f; m.b = o.b * 0.25f + l * rot[2] * 0.75f;
            zombieCloth_[i] = 1;
        } else continue;
        add.push_back({(int)i, m});
    }
    if (n0 + add.size() + 1 > 255) { SDL_Log("military renderer: palette full (%zu), soldier zombies keep the soldier colours", n0); return; }
    for (auto& [i, m] : add) { zombieMat_[(size_t)i] = (int)lib_.palette.size(); lib_.palette.push_back(m); }
    CityMaterial blood = lib_.palette[0];
    blood.name = "zombie_blood";
    blood.r = srgbToLinear(0.40f); blood.g = srgbToLinear(0.06f); blood.b = srgbToLinear(0.05f);
    blood.flags = 0; blood.emissiveMode = EM_NONE; blood.emissiveNight = blood.emissiveDay = 0.f; blood.roughness = 0.6f; blood.gloss = 0.f;
    zombieBlood_ = (int)lib_.palette.size();
    lib_.palette.push_back(blood);
    // the zombies' glowing eyes, readable from the RTS camera: the soldier's own eye voxels sit under the helmet brim,
    // so one emissive voxel per eye (zombie eye size: one body voxel) is drawn just in front of them (pushSoldier)
    zombieEyes_ = -1;
    for (size_t i = 0; i < n0 && i < 256; ++i)
        if (lib_.palette[i].name == "eyeDark" && zombieMat_[i] >= 0) {
            MilVoxelModel e;
            e.name = "zombie_eyes"; e.nx = 3; e.ny = 1; e.nz = 1; e.voxel = bodyVoxel_;
            e.pivot[0] = 1.5f; e.pivot[1] = 0.5f; e.pivot[2] = 0.5f;
            e.vox.assign(3, 0);
            e.vox[0] = e.vox[2] = (uint8_t)(zombieMat_[i] + 1);
            zombieEyes_ = (int)lib_.models.size();
            lib_.models.push_back(e);
            break;
        }
    SDL_Log("military renderer: %zu soldier-zombie materials (palette %zu)", add.size(), lib_.palette.size());
}

// RTS markers: voxel rings / class icons / move target, one model per (shape, colour) with its own emissive material.
// Built after the library so every library model and material keeps its index (the lab is unaffected).
void MilitaryRenderer::buildMarkers() {
    for (auto& row : markerMesh_) for (int& m : row) m = -1;
    if (lib_.palette.size() + MK_COUNT > 255) { SDL_Log("military renderer: palette full, no RTS markers"); return; }
    static const float kCol[MK_COUNT][3] = {{0.92f, 0.92f, 0.88f}, {0.45f, 0.85f, 0.40f}, {1.0f, 0.68f, 0.18f},
                                            {0.35f, 0.85f, 0.95f}, {0.95f, 0.25f, 0.20f}, {0.40f, 0.60f, 1.0f}};
    const int palBase = (int)lib_.palette.size();
    for (int c = 0; c < MK_COUNT; ++c) {
        CityMaterial m;
        m.r = srgbToLinear(kCol[c][0]); m.g = srgbToLinear(kCol[c][1]); m.b = srgbToLinear(kCol[c][2]);
        m.flags = MAT_EMISSIVE; m.emissiveMode = EM_STEADY; m.emissiveNight = 0.6f; m.emissiveDay = 0.3f; m.roughness = 0.9f;
        m.name = "rts_marker";
        lib_.palette.push_back(m);
    }
    auto model = [&](const char* name, int nx, int ny, int nz, float vox, float px, float py, float pz, auto fill, int c) {
        MilVoxelModel m;
        m.name = name; m.nx = nx; m.ny = ny; m.nz = nz; m.voxel = vox;
        m.pivot[0] = px; m.pivot[1] = py; m.pivot[2] = pz;
        m.vox.assign((size_t)nx * ny * nz, 0);
        for (int y = 0; y < ny; ++y)
            for (int z = 0; z < nz; ++z)
                for (int x = 0; x < nx; ++x)
                    if (fill(x, y, z)) m.at(x, y, z) = (uint8_t)(palBase + c + 1);
        lib_.models.push_back(m);
        return (int)lib_.models.size() - 1;
    };
    for (int c = 0; c < MK_COUNT; ++c) {
        // ground rings (XZ plane, 1 voxel thick): soldier ring r 0.50 m, selected ring r 0.58 m, 2 voxels wide
        auto ring = [](float r0, float r1, float cx) {
            return [=](int x, int, int z) { float dx = x + 0.5f - cx, dz = z + 0.5f - cx, d = std::sqrt(dx * dx + dz * dz); return d >= r0 && d < r1; };
        };
        markerMesh_[(int)MilMarker::Ring][c] = model("rts_ring", 20, 1, 20, 0.055f, 10, 0, 10, ring(8.1f, 9.4f, 10.f), c);
        markerMesh_[(int)MilMarker::RingSelected][c] = model("rts_ring_sel", 24, 1, 24, 0.055f, 12, 0, 12, ring(9.0f, 11.0f, 12.f), c);
        // move target: a flat cross with a ring
        markerMesh_[(int)MilMarker::MoveTarget][c] = model("rts_move", 21, 1, 21, 0.06f, 10.5f, 0, 10.5f, [](int x, int, int z) {
            float dx = x - 10.f, dz = z - 10.f, d = std::sqrt(dx * dx + dz * dz);
            return (d >= 8.f && d < 10.2f) || ((x == 10 || z == 10) && d < 5.5f && d > 1.5f);
        }, c);
        // class icons (XY plane, +Z faces the camera), 9 x 9 voxels of 0.12 m: rifle one chevron, MG two chevrons,
        // sniper a crosshair (shape tells the class at distance, colour helps)
        auto chevron = [](int x, int y, int y0) { int dx = std::abs(x - 4); return y == y0 + (4 - dx) || y == y0 + (4 - dx) - 1; };
        markerMesh_[(int)MilMarker::IconRifle][c] = model("rts_icon_rifle", 9, 9, 1, 0.1f, 4.5f, 0, 0.5f, [&](int x, int y, int) {
            return chevron(x, y, 2) && y >= 1;
        }, c);
        markerMesh_[(int)MilMarker::IconMG][c] = model("rts_icon_mg", 9, 9, 1, 0.1f, 4.5f, 0, 0.5f, [&](int x, int y, int) {
            return (chevron(x, y, 0) && y >= 0) || (chevron(x, y, 4) && y >= 4);
        }, c);
        markerMesh_[(int)MilMarker::IconSniper][c] = model("rts_icon_sniper", 9, 9, 1, 0.1f, 4.5f, 0, 0.5f, [](int x, int y, int) {
            float dx = x - 4.f, dy = y - 4.f, d = std::sqrt(dx * dx + dy * dy);
            return (d >= 3.f && d < 4.2f) || (x == 4 && (y <= 1 || y >= 7)) || (y == 4 && (x <= 1 || x >= 7)) || (x == 4 && y == 4);
        }, c);
    }
}

// Hand-laid sandbag wall segments for building fortifications (game: BuildingGame drawBuildingProps), voxel 5 cm in the
// approved prop scale and the library's sandbag materials. Bags 0.6 x 0.3 x 0.15 m laid like a field fortification:
// alternating stretcher (two rows of bags along the wall, joints staggered) and header (bags across the wall) courses,
// the enemy face battered (0.6 m deep at the base, ~0.4 m at the top), the defender face vertical. Each bag is a pillow
// (top / bottom edges rounded off) with a little hand-made irregularity: shade, a short / proud bag, a sagging top bag.
// Lengths 0.3 / 0.6 / 0.9 / 1.2 m (n = 1..4) so runs end flush without stretching a bag; heights 1.2 m (lo, 8
// courses) and 1.5 m (hi, 10 courses, a 0.3 x 0.15 m firing slit in course 8 of the 1.2 m piece). Three seeds each.
// Pivot: centre of the back (defender) face at ground level; +Z is the enemy side. Props fort_bags_<lo|hi>_<n>_<seed>.
void MilitaryRenderer::buildFortBags() {
    int mat[3] = {-1, -1, -1};
    for (size_t i = 0; i < lib_.palette.size(); ++i) {
        const std::string& n = lib_.palette[i].name;
        if (n == "sandbag") mat[0] = (int)i; else if (n == "sandbagDark") mat[1] = (int)i; else if (n == "sandbagOlive") mat[2] = (int)i;
    }
    if (mat[0] < 0) return;
    for (int& m : mat) if (m < 0) m = mat[0];
    auto hash = [](uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 0x165667B1u) * 0xC2B2AE3Du ^ (d + 0x27D4EB2Fu) * 0x2545F491u;
        h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
        return (float)(h & 0xFFFFFF) / 16777216.f;
    };
    constexpr int kZ = 13;   // 12 voxels deep at the base + 1 for a proud bag
    for (int hi = 0; hi < 2; ++hi)
        for (int n = 1; n <= 4; ++n)
            for (int seed = 0; seed < 3; ++seed) {
                const int C = hi ? 10 : 8, nx = 6 * n, ny = 3 * C;
                MilVoxelModel m;
                char name[48];
                std::snprintf(name, sizeof(name), "fort_bags_%s_%d_%d", hi ? "hi" : "lo", n, seed);
                m.name = name; m.nx = nx; m.ny = ny; m.nz = kZ; m.voxel = 0.05f;
                m.pivot[0] = 0.5f * (float)nx; m.pivot[1] = 0.f; m.pivot[2] = 0.f;
                m.vox.assign((size_t)nx * ny * kZ, 0);
                const uint32_t sd = (uint32_t)(seed * 131 + n * 17 + hi * 7 + 1);
                int bagId = 0;
                // one bag: x [x0, x1), z [z0, z1), course c (y 3c .. 3c + 2); front: its +z face is the wall face
                auto bag = [&](int x0, int x1, int z0, int z1, int c, bool front) {
                    x0 = std::max(x0, 0); x1 = std::min(x1, nx);
                    if (x1 - x0 < 2) return;
                    const int id = bagId++;
                    const float r = hash(sd, (uint32_t)c, (uint32_t)id, 1u);
                    const int mi = r < 0.4f ? mat[0] : r < 0.82f ? mat[1] : mat[2];   // mostly the darker bags: the wall reads against pale pavement
                    if (hash(sd, (uint32_t)c, (uint32_t)id, 2u) < 0.35f && x1 - x0 > 4) { if (hash(sd, (uint32_t)c, (uint32_t)id, 3u) < 0.5f) ++x0; else --x1; }   // a short bag
                    if (front && hash(sd, (uint32_t)c, (uint32_t)id, 4u) < 0.3f) z1 = std::min(z1 + 1, kZ);                                     // a proud bag
                    const bool sag = c == C - 1 && hash(sd, (uint32_t)c, (uint32_t)id, 5u) < 0.3f;                                             // a slumped top bag
                    for (int dy = 0; dy < 3; ++dy) {
                        if (sag && dy == 2) continue;
                        for (int z = z0; z < z1; ++z)
                            for (int x = x0; x < x1; ++x) {
                                const bool ex = x == x0 || x == x1 - 1, ez = z == z1 - 1 || z == z0;
                                if (dy == 2 && (ex || (ez && (front || z == 0)))) continue;   // pillow: top edges off (seams read from above)
                                if (dy == 0 && ex && ez) continue;                            // bottom corners off
                                m.at(x, 3 * c + dy, z) = (uint8_t)(mi + 1);
                            }
                    }
                };
                for (int c = 0; c < C; ++c) {
                    const int D = 12 - (c * 4 + (C - 1) / 2) / (C - 1);   // battered enemy face: 12 -> 8 voxels
                    const bool loop = hi && n == 4 && c == 7;   // firing slit: one header bag left out
                    if ((c & 1) == 0) {   // stretchers: two rows, joints staggered course to course
                        const int off = ((c >> 1) & 1) ? 6 : 0;
                        for (int x = -off; x < nx; x += 12)
                            bag(x, x + 12, 0, 6, c, false);
                        for (int x = -off - 6; x < nx; x += 12)
                            bag(x, x + 12, 6, D, c, true);
                    } else {              // headers: across the wall
                        for (int x = -3; x < nx; x += 6) {
                            if (loop && x < 15 && x + 6 > 9) continue;
                            bag(x, x + 6, 0, D, c, true);
                        }
                    }
                }
                lib_.models.push_back(m);
                MilProp P;
                P.name = name; P.category = "fort"; P.model = (int)lib_.models.size() - 1;
                P.footprint[0] = 0.05f * (float)nx; P.footprint[1] = 0.6f;
                lib_.props.push_back(P);
            }
}

void MilitaryRenderer::shutdown() {
    if (!gpu_) return;
    for (auto& m : meshes_) city_->releaseMesh(m);
    meshes_.clear();
    for (SDL_GPUBuffer** b : {&charBuf_, &attBuf_, &joints_, &segs_, &insts_, &mats_}) gpu_->releaseBuffer(*b);
    if (tb_) SDL_ReleaseGPUTransferBuffer(gpu_->device(), tb_);
    if (pPose_) SDL_ReleaseGPUComputePipeline(gpu_->device(), pPose_);
    if (pAttach_) SDL_ReleaseGPUComputePipeline(gpu_->device(), pAttach_);
    tb_ = nullptr; pPose_ = pAttach_ = nullptr; gpu_ = nullptr;
}

void MilitaryRenderer::installHooks(Renderer& r, bool lights) {
    Renderer::Extension e;
    e.prepare = [this](SDL_GPUCommandBuffer* cmd) { prepare(cmd); };
    e.draw = [this](SDL_GPURenderPass* p, SDL_GPUCommandBuffer* c, SDL_GPUBuffer* d, SDL_GPUBuffer* sh, SDL_GPUBuffer* ch) { draw(p, c, d, sh, ch); };
    e.shadowDraw = [this](SDL_GPURenderPass* p, SDL_GPUCommandBuffer* c) { drawShadow(p, c); };
    if (lights) e.lights = [this](std::vector<PointLight>& l) { injectLights(l); };
    removeHooks(r);
    hookId_ = r.addExtension(std::move(e));
}

void MilitaryRenderer::removeHooks(Renderer& r) {
    if (hookId_ >= 0) r.removeExtension(hookId_);
    hookId_ = -1;
}

int MilitaryRenderer::findClip(int infantry, const char* action) const {
    if (infantry < 0 || infantry >= (int)lib_.infantry.size()) return -1;
    return milClipByAction(lib_.infantry[(size_t)infantry], action);
}

int MilitaryRenderer::findProp(const char* name) const {
    for (size_t i = 0; i < lib_.props.size(); ++i) if (lib_.props[i].name == name) return (int)i;
    return -1;
}

// ---------------------------------------------------------------------------------------------------------------
// frame

void MilitaryRenderer::beginFrame(const Camera& camera, float aspect) {
    M4 vp = mul(camera.proj(aspect), camera.view());
    const float* m = vp.m;   // column-major: row r = m[r], m[4 + r], m[8 + r], m[12 + r]
    auto row = [&](int r, int k) { return m[k * 4 + r]; };
    for (int i = 0; i < 6; ++i) {
        float p[4];
        for (int k = 0; k < 4; ++k) {
            float r3 = row(3, k);
            p[k] = i == 0 ? r3 + row(0, k) : i == 1 ? r3 - row(0, k) : i == 2 ? r3 + row(1, k) : i == 3 ? r3 - row(1, k) : i == 4 ? row(2, k) : r3 - row(2, k);
        }
        float l = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        for (int k = 0; k < 4; ++k) frustum_[i][k] = p[k] / l;
    }
    eye_ = camera.eye();
    focus_ = camera.target();
    pxAngle_ = camera.settings.fovY / 1080.f;   // rad per pixel at 1080p (tracer minimum width)
    charsU_.clear();
    for (auto& b : attBuckets_) b.clear();
    for (auto& b : instBuckets_) b.clear();
    for (auto& b : markerBuckets_) b.clear();
    vehDraws_.clear(); vehInst_.clear(); canopyDraws_.clear(); canopyInst_.clear();
    st_ = MilRenderStats{};
}

bool MilitaryRenderer::visible(V3 p, float r) const {
    for (auto& pl : frustum_) if (pl[0] * p.x + pl[1] * (p.y + 0.9f) + pl[2] * p.z + pl[3] < -r) return false;
    return true;
}

// distance from the nearer of the eye and the camera focus (RTS pivot): zoomed out, the soldiers the player is looking
// at keep their full pose rate and gear (the eye is 200-300 m away from them)
int MilitaryRenderer::lodAt(V3 p) const { float d = std::min(length(p - eye_), length(p - focus_)); return d < 70.f ? 0 : d < 180.f ? 1 : 2; }

bool MilitaryRenderer::addSoldier(const MilPoseInput& s) {
    if (s.infantry < 0 || s.infantry >= (int)lib_.infantry.size() || charsU_.size() >= kMaxChars) return false;
    int lod = s.lod;
    if (lod < 0) {
        if (!visible(s.pos, 1.2f)) return false;
        lod = lodAt(s.pos);
    }
    pushSoldier(s, lod);
    return true;
}

// CPU sample of a soldier's clip into the GPU record; mountQ = weapon mount (forearmR space).
void MilitaryRenderer::sampleSoldier(const MilPoseInput& so, CharU& C, float mountQ[4], int lod) const {
    const MilInfantry& inf = lib_.infantry[(size_t)so.infantry];
    const MilClip* c = so.clip >= 0 && so.clip < (int)inf.clips.size() ? &inf.clips[(size_t)so.clip] : nullptr;
    std::memset(&C, 0, sizeof(C));
    C.posYaw[0] = so.pos.x; C.posYaw[1] = so.pos.y; C.posYaw[2] = so.pos.z; C.posYaw[3] = so.yaw;
    C.rootQ[3] = 1.f;
    mountQ[0] = mountQ[1] = mountQ[2] = 0; mountQ[3] = 1;
    C.look[0] = inf.lookX; C.look[1] = inf.lookY; C.look[2] = inf.ownBody ? 1u : 0u; C.look[3] = (uint32_t)(so.infantry * 389 + (int)(so.pos.x * 7.f));
    if (so.zombie && !so.zClip) {   // R19 #2: the zombie animation set from the horde agent's inputs (mil_pose ANIM_AUTO)
        // per-instance shamble: a limp (the stride phase warped one way or the other, by how much per zombie) so no
        // two walk in step, plus a slow side-to-side lurch below
        const float vary = (float)(so.zVary & 1023u) / 1023.f;
        const float limp = (vary < 0.5f ? -1.f : 1.f) * (0.25f + 0.3f * std::fabs(vary - 0.5f) * 2.f);
        const float phase = so.zPhase + vary * 6.2831853f + limp * std::sin(so.zPhase + vary * 6.2831853f);
        C.anim[0] = 0.f; C.anim[1] = so.zTimer; C.anim[2] = phase; C.anim[3] = so.zSpeed;
        C.look[2] |= 0x10000u | ((so.zState & 0xFFu) << 8);
        C.look[3] = so.zVary;
        C.rot[0][0] = so.zProne; C.rot[0][1] = so.zBlocked;
        // hunched lurch: the whole body leans forward about the feet (clip root rotation, mil_pose), more when walking
        const float lean = (so.zState == 0u ? 0.16f + 0.08f * std::min(1.f, so.zSpeed / 2.f) : 0.08f) * (1.f - std::clamp(so.zProne, 0.f, 1.f));
        const float sway = (so.zState == 0u ? 0.07f * std::min(1.f, so.zSpeed / 1.5f) + 0.02f : 0.f) * (1.f - std::clamp(so.zProne, 0.f, 1.f)) *
                           std::sin(0.5f * phase + vary * 3.1f);   // lurch: roll about the walking direction, one sway per stride
        const float qx[4] = {std::sin(0.5f * lean), 0.f, 0.f, std::cos(0.5f * lean)}, qz[4] = {0.f, 0.f, std::sin(0.5f * sway), std::cos(0.5f * sway)};
        qmul(qx, qz, C.rootQ);
        return;
    }
    float t = so.t;
    if (lod == 1) t = std::floor(t * 15.f) / 15.f;        // distance LOD: 15 Hz pose
    else if (lod >= 2) t = std::floor(t * 5.f) / 5.f;     // 5 Hz pose
    if (!c || !c->available) { C.anim[0] = 8.f; return; }
    if (c->keyClip >= 0 && c->keyClip < (int)lib_.keyClips.size()) {
        float B[MB_STRIDE];
        if (sampleBody(so, lod, B)) {
            C.anim[0] = 9.f; C.anim[1] = t;
            for (int s = 0; s < 10; ++s) for (int k = 0; k < 3; ++k) C.rot[s][k] = B[MB_ROT + s * 3 + k];
            eulerXYZToQuat(&B[MB_ROOTROT], C.rootQ);
            for (int k = 0; k < 3; ++k) C.rootPos[k] = B[MB_ROOTPOS + k];
            eulerXYZToQuat(&B[MB_MOUNT], mountQ);
            C.anim[3] = B[MB_FLAGS];   // explicit poses: flags (bit 6 weapon slung)
            return;
        }
    }
    C.anim[0] = (float)c->anim; C.anim[1] = t;
    C.anim[2] = c->length > 0 ? t / c->length * 2.f * kPi : 0.f; C.anim[3] = c->speed;
    if (inf.weaponAtt >= 0) std::memcpy(mountQ, inf.atts[(size_t)inf.weaponAtt].quat, sizeof(float) * 4);
}

// Clip pose of a soldier: the current clip, cross-faded with the previous one while a transition runs
// (docs/MILITARY_ANIMS.md 4: per-slot quaternion nlerp, rootPos / supportTarget lerp, rootRot / weaponMount nlerp,
// flags from the dominant clip), then the left arm re-solved to the weapon support point (2-bone IK, 3.5 V bones,
// elbow pole down / out) weighted by the blended supportW. Single clips are already IK-solved at bake time.
bool MilitaryRenderer::sampleBody(const MilPoseInput& so, int lod, float* B) const {
    const MilInfantry& inf = lib_.infantry[(size_t)so.infantry];
    auto keyOf = [&](int clip) -> const MilKeyClip* {
        if (clip < 0 || clip >= (int)inf.clips.size()) return nullptr;
        int k = inf.clips[(size_t)clip].keyClip;
        return k >= 0 && k < (int)lib_.keyClips.size() && !lib_.keyClips[(size_t)k].body.empty() ? &lib_.keyClips[(size_t)k] : nullptr;
    };
    auto q = [&](float t) { return lod == 1 ? std::floor(t * 15.f) / 15.f : lod >= 2 ? std::floor(t * 5.f) / 5.f : t; };
    const MilKeyClip* k = keyOf(so.clip);
    if (!k || !k->sampleBody(q(so.t), B)) return false;
    const MilKeyClip* kp = so.blendDur > 0.f && so.blend < so.blendDur ? keyOf(so.prevClip) : nullptr;
    if (!kp || lod >= 2) return true;
    float P[MB_STRIDE];
    kp->sampleBody(q(so.prevT), P);
    if (so.prevDelta[0] != 0.f || so.prevDelta[2] != 0.f || so.prevDelta[3] != 0.f) {   // root motion committed: into the new agent frame
        float dx = P[MB_ROOTPOS] - so.prevDelta[0], dz = P[MB_ROOTPOS + 2] - so.prevDelta[2], c = std::cos(-so.prevDelta[3]), s = std::sin(-so.prevDelta[3]);
        P[MB_ROOTPOS] = dx * c + dz * s; P[MB_ROOTPOS + 2] = -dx * s + dz * c;
        P[MB_ROOTPOS + 1] -= so.prevDelta[1];
        P[MB_ROOTROT + 1] -= so.prevDelta[3];
    }
    float u = std::clamp(so.blend / so.blendDur, 0.f, 1.f), w = u * u * (3.f - 2.f * u);
    float qa[4], qb[4], qo[4];
    auto blendEuler = [&](int off) {
        eulerXYZToQuat(&P[off], qa); eulerXYZToQuat(&B[off], qb); qnlerp(qa, qb, w, qo); quatToEulerXYZ(qo, &B[off]);
    };
    for (int sl = 0; sl < 10; ++sl) blendEuler(MB_ROT + sl * 3);
    blendEuler(MB_ROOTROT);
    blendEuler(MB_MOUNT);
    for (int k3 = 0; k3 < 3; ++k3) {
        B[MB_ROOTPOS + k3] = P[MB_ROOTPOS + k3] + (B[MB_ROOTPOS + k3] - P[MB_ROOTPOS + k3]) * w;
        B[MB_SUPPORT + k3] = P[MB_SUPPORT + k3] + (B[MB_SUPPORT + k3] - P[MB_SUPPORT + k3]) * w;
    }
    B[MB_SUPPORTW] = P[MB_SUPPORTW] + (B[MB_SUPPORTW] - P[MB_SUPPORTW]) * w;
    if (w < 0.5f) B[MB_FLAGS] = P[MB_FLAGS];
    // left arm re-solve (pose space, before the clip root)
    const float sw = std::clamp(B[MB_SUPPORTW], 0.f, 1.f);
    if (sw < 0.01f || ((int)B[MB_FLAGS] & 64)) return true;
    const float sc = bodyVoxel_;
    auto E = [&](int sl, float o[4]) { eulerXYZToQuat(&B[MB_ROT + sl * 3], o); };
    auto rel = [&](int s, int par, float o[3]) { for (int k3 = 0; k3 < 3; ++k3) o[k3] = (kPivot[s][k3] - kPivot[par][k3]) * sc; };
    float q1[4], q4[4], q5[4], ql[4], t1[3], t4[3], t5[3], r[3], v[3];
    E(1, q1);
    for (int k3 = 0; k3 < 3; ++k3) t1[k3] = kPivot[1][k3] * sc;
    E(4, ql); qmul(q1, ql, q4); rel(4, 1, v); qrotv(q1, v, r); for (int k3 = 0; k3 < 3; ++k3) t4[k3] = t1[k3] + r[k3];
    E(5, ql); qmul(q4, ql, q5); rel(5, 4, v); qrotv(q4, v, r); for (int k3 = 0; k3 < 3; ++k3) t5[k3] = t4[k3] + r[k3];
    float mq[4], qw[4], hand[3] = {0.f, -3.5f * sc, 0.f}, T[3];
    eulerXYZToQuat(&B[MB_MOUNT], mq);
    qmul(q5, mq, qw);
    qrotv(q5, hand, r);
    float st[3] = {B[MB_SUPPORT], B[MB_SUPPORT + 1], B[MB_SUPPORT + 2]};
    if (st[0] == 0.f && st[1] == 0.f && st[2] == 0.f) std::memcpy(st, inf.support, sizeof(st));
    qrotv(qw, st, v);
    for (int k3 = 0; k3 < 3; ++k3) T[k3] = t5[k3] + r[k3] + v[k3];
    float S[3];
    rel(2, 1, v); qrotv(q1, v, r); for (int k3 = 0; k3 < 3; ++k3) S[k3] = t1[k3] + r[k3];
    const float a = 3.5f * sc;
    float D[3] = {T[0] - S[0], T[1] - S[1], T[2] - S[2]}, dl = std::sqrt(D[0] * D[0] + D[1] * D[1] + D[2] * D[2]);
    if (dl < 1e-4f) return true;
    float dir[3] = {D[0] / dl, D[1] / dl, D[2] / dl};
    float d = std::clamp(dl, 1e-3f, 2.f * a * 0.999f);
    float alpha = std::acos(std::clamp(d / (2.f * a), -1.f, 1.f));
    float poleL[3] = {0.6f, -1.f, 0.f}, pole[3];
    qrotv(q1, poleL, pole);
    float n[3] = {dir[1] * pole[2] - dir[2] * pole[1], dir[2] * pole[0] - dir[0] * pole[2], dir[0] * pole[1] - dir[1] * pole[0]};
    float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (nl < 1e-5f) return true;
    float qa2[4] = {n[0] / nl * std::sin(0.5f * alpha), n[1] / nl * std::sin(0.5f * alpha), n[2] / nl * std::sin(0.5f * alpha), std::cos(0.5f * alpha)};
    float U[3], Eb[3], F[3];
    qrotv(qa2, dir, U);
    for (int k3 = 0; k3 < 3; ++k3) Eb[k3] = S[k3] + U[k3] * a;
    float fl = std::sqrt((T[0] - Eb[0]) * (T[0] - Eb[0]) + (T[1] - Eb[1]) * (T[1] - Eb[1]) + (T[2] - Eb[2]) * (T[2] - Eb[2]));
    for (int k3 = 0; k3 < 3; ++k3) F[k3] = (T[k3] - Eb[k3]) / std::max(fl, 1e-5f);
    float down[3] = {0, -1, 0}, q2[4], cur[3], arc[4], q2n[4], q3p[4], q3n[4], ql2[4], ql3[4], inv[4];
    E(2, ql); qmul(q1, ql, q2);
    qrotv(q2, down, cur); qarc(cur, U, arc); qmul(arc, q2, q2n);
    E(3, ql); qmul(q2n, ql, q3p);
    qrotv(q3p, down, cur); qarc(cur, F, arc); qmul(arc, q3p, q3n);
    qconj(q1, inv); qmul(inv, q2n, ql2);
    qconj(q2n, inv); qmul(inv, q3n, ql3);
    float o2[4], o3[4];
    E(2, qa); qnlerp(qa, ql2, sw, o2); quatToEulerXYZ(o2, &B[MB_ROT + 2 * 3]);
    E(3, qa); qnlerp(qa, ql3, sw, o3); quatToEulerXYZ(o3, &B[MB_ROT + 3 * 3]);
    return true;
}

// Weapon frame of a sampled soldier on the CPU (forward kinematics torso -> upperArmR -> forearmR, clip root, heading),
// then a weapon-space point: the authored muzzle / ejection port of the POSED weapon. Zombie-clip placeholders: rest.
void MilitaryRenderer::muzzleFrame(const MilPoseInput& so, const CharU& C, const float mountQ[4], const float wp[3], V3& outP, float outQ[4]) const {
    const float sc = bodyVoxel_;
    const bool explicitPose = C.anim[0] > 8.5f;
    float q[10][4], t[10][3];
    for (int s : {1, 4, 5}) {
        float e[3] = {explicitPose ? C.rot[s][0] : 0.f, explicitPose ? C.rot[s][1] : 0.f, explicitPose ? C.rot[s][2] : 0.f}, ql[4];
        eulerXYZToQuat(e, ql);
        int par = kParent[s];
        if (par < 0) { std::memcpy(q[s], ql, sizeof(ql)); for (int k = 0; k < 3; ++k) t[s][k] = kPivot[s][k] * sc; }
        else {
            qmul(q[par], ql, q[s]);
            float local[3] = {(kPivot[s][0] - kPivot[par][0]) * sc, (kPivot[s][1] - kPivot[par][1]) * sc, (kPivot[s][2] - kPivot[par][2]) * sc}, r[3];
            qrotv(q[par], local, r);
            for (int k = 0; k < 3; ++k) t[s][k] = t[par][k] + r[k];
        }
    }
    float qm[4], tm[3], qy[4], qw[4], tw[3];
    qmul(C.rootQ, q[5], qm);
    qrotv(C.rootQ, t[5], tm);
    for (int k = 0; k < 3; ++k) tm[k] += C.rootPos[k];
    yawQuat(so.yaw, qy);
    qmul(qy, qm, qw);
    qrotv(qy, tm, tw);
    // hand = elbow + (0, -3.5, 0) V in forearm space, weapon = hand * R(mount)
    float hand[3] = {0.f, -3.5f * sc, 0.f}, hr[3], qwep[4], pr[3];
    qrotv(qw, hand, hr);
    qmul(qw, mountQ, qwep);
    qrotv(qwep, wp, pr);
    outP = {so.pos.x + tw[0] + hr[0] + pr[0], so.pos.y + tw[1] + hr[1] + pr[1], so.pos.z + tw[2] + hr[2] + pr[2]};
    std::memcpy(outQ, qwep, sizeof(qwep));
}

void MilitaryRenderer::addHose(const MilPoseInput& so, const CharU& C, const float mountQ[4], const MilInfantry& inf) {
    const float sc = bodyVoxel_;
    const bool explicitPose = C.anim[0] > 8.5f;
    // torso frame (slot 1, root of the skeleton) -> world
    float e[3] = {explicitPose ? C.rot[1][0] : 0.f, explicitPose ? C.rot[1][1] : 0.f, explicitPose ? C.rot[1][2] : 0.f}, qt[4];
    eulerXYZToQuat(e, qt);
    float local[3] = {inf.hoseFrom[0] - kPivot[1][0] * sc, inf.hoseFrom[1] - kPivot[1][1] * sc, inf.hoseFrom[2] - kPivot[1][2] * sc}, r[3];
    qrotv(qt, local, r);
    float tp[3] = {kPivot[1][0] * sc + r[0], kPivot[1][1] * sc + r[1], kPivot[1][2] * sc + r[2]}, tr[3], qy[4], w[3];
    qrotv(C.rootQ, tp, tr);
    for (int k = 0; k < 3; ++k) tr[k] += C.rootPos[k];
    yawQuat(so.yaw, qy);
    qrotv(qy, tr, w);
    const V3 a{so.pos.x + w[0], so.pos.y + w[1], so.pos.z + w[2]};
    V3 b;
    float wq[4];
    muzzleFrame(so, C, mountQ, inf.hoseTo, b, wq);
    const V3 d = b - a;
    const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (len < 0.05f || len > 2.5f) return;   // a broken pose (blend through the ground): no stretched hose
    const int n = std::clamp((int)std::ceil(len / (inf.hoseVoxel * 0.8f)), 2, 48);
    const float sag = inf.hoseSag * std::clamp(len / 1.0f, 0.3f, 1.2f);
    const float id[4] = {0, 0, 0, 1};
    for (int i = 0; i <= n; ++i) {
        const float t = (float)i / (float)n;
        V3 p = a + d * t;
        p.y -= sag * 4.f * t * (1.f - t);
        addModel(lib_.hoseModel, p, id);
    }
}

void MilitaryRenderer::spawnFx(int model, V3 p, V3 v, const float q[4], float life, int kind, float glow) {
    if (fx_.size() >= kMaxFx || model < 0) return;   // FX budget
    Fx f{model, p, v, {0, 0, 0, 1}, 0.f, life, kind};
    if (q) std::memcpy(f.q, q, sizeof(f.q));
    f.glow = glow;
    fx_.push_back(f);
}

// Emissive FX instance in the scene pass only (no shadow), uniformly or axially scaled through the deformed-instance
// path of city.vert (pos.w = 2: xz scale paint.x, y scale paint.y, no dissolve, no ground clamp).
void MilitaryRenderer::addGlow(int model, V3 p, const float q[4], float sxz, float sy) {
    if (model < 0 || model >= (int)markerBuckets_.size()) return;
    Inst gi{};
    gi.pos[0] = p.x; gi.pos[1] = p.y; gi.pos[2] = p.z; gi.pos[3] = 2.f;
    std::memcpy(gi.quat, q, sizeof(gi.quat));
    gi.paint[0] = sxz; gi.paint[1] = sy; gi.paint[2] = 0.f; gi.paint[3] = -2000.f;
    markerBuckets_[(size_t)model].push_back(gi);
}

// [GIANT FX] one giant FX instance, scene pass only (no shadow): deformed-instance path, pos.w = 2 + 0.9 * dissolve
void MilitaryRenderer::addFxInstance(int model, V3 p, const float q[4], float sxz, float sy, float dissolve) {
    if (model < 0 || model >= (int)markerBuckets_.size()) return;
    static const float id[4] = {0, 0, 0, 1};
    Inst gi{};
    gi.pos[0] = p.x; gi.pos[1] = p.y; gi.pos[2] = p.z; gi.pos[3] = 2.f + 0.9f * std::clamp(dissolve, 0.f, 1.f);
    std::memcpy(gi.quat, q ? q : id, sizeof(gi.quat));
    gi.paint[0] = sxz; gi.paint[1] = sy; gi.paint[2] = 0.f; gi.paint[3] = -2000.f;
    markerBuckets_[(size_t)model].push_back(gi);
}

// [GIANT FX] Giant zombie FX look (docs/GIANTS_APPROVED.md 3 / 5): uranium-green emissive ramp (sacs #d0f53c, hot spots
// #f4ff9a, veins #9ad62c), white-green core, dust in the explosion-dust tones, a dark ground crack, raw flesh / blood /
// bone chunks. Unit voxels are scaled per instance (0.25 m voxels like the fx volumes); the flat ground models are drawn
// 1 m across at scale 1 and stretched to the effect radius (pool: 20 cells, puddle 8, crack 49, rings 32).
void MilitaryRenderer::buildGiantFx() {
    for (int& m : giantFx_) m = -1;
    enum { D0, D1, D2, CR, RB, GH, GL, GD, FL, BL, BO, CO, NM };
    if (lib_.palette.size() + NM > 255) { SDL_Log("military renderer: palette full (%zu), no giant FX", lib_.palette.size()); return; }
    struct Col { float r, g, b, eDay, eNight, rough; const char* name; };
    static const Col kCol[NM] = {
        // dust: a faint night term (moonlit dust; unlit streets would swallow it), none by day
        {0.50f, 0.47f, 0.43f, 0, 0.3f, 1.f, "gfx_dust"}, {0.38f, 0.36f, 0.33f, 0, 0.25f, 1.f, "gfx_dust_dark"}, {0.66f, 0.63f, 0.58f, 0, 0.35f, 1.f, "gfx_dust_light"},
        {0.07f, 0.065f, 0.06f, 0, 0, 1.f, "gfx_crack"}, {0.30f, 0.29f, 0.28f, 0, 0, 1.f, "gfx_rubble"},
        {0.86f, 1.0f, 0.50f, 3.f, 4.f, 0.6f, "gfx_glow_hot"}, {0.62f, 0.93f, 0.18f, 2.2f, 3.f, 0.6f, "gfx_glow"},
        {0.42f, 0.75f, 0.12f, 1.2f, 1.8f, 0.7f, "gfx_glow_dim"},
        {0.55f, 0.30f, 0.27f, 0, 0, 0.8f, "gfx_flesh"}, {0.30f, 0.03f, 0.02f, 0, 0, 0.5f, "gfx_blood"}, {0.83f, 0.79f, 0.69f, 0, 0, 0.9f, "gfx_bone"},
        {1.0f, 1.0f, 0.86f, 7.f, 8.f, 0.5f, "gfx_core"}};
    const int palBase = (int)lib_.palette.size();
    for (const Col& c : kCol) {
        CityMaterial m;
        m.r = srgbToLinear(c.r); m.g = srgbToLinear(c.g); m.b = srgbToLinear(c.b);
        if (c.eDay > 0.f || c.eNight > 0.f) { m.flags = MAT_EMISSIVE; m.emissiveMode = EM_STEADY; m.emissiveDay = c.eDay; m.emissiveNight = c.eNight; }
        m.roughness = c.rough;
        m.name = c.name;
        lib_.palette.push_back(m);
    }
    auto pal = [&](int c) { return (uint8_t)(palBase + c + 1); };
    auto hash = [](uint32_t a, uint32_t b) {
        uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u;
        h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
        return (float)(h & 0xFFFFFF) / 16777216.f;
    };
    auto model = [&](const char* name, int n, int ny, float vox, float py) {
        MilVoxelModel m;
        m.name = name; m.nx = n; m.ny = ny; m.nz = n; m.voxel = vox;
        m.pivot[0] = 0.5f * (float)n; m.pivot[1] = py; m.pivot[2] = 0.5f * (float)n;
        m.vox.assign((size_t)n * ny * n, 0);
        return m;
    };
    auto add = [&](MilVoxelModel& m) { lib_.models.push_back(std::move(m)); return (int)lib_.models.size() - 1; };
    // single voxels: unit cube, centred
    static const int kSingle[12] = {D0, D1, D2, CR, RB, GH, GL, GD, FL, BL, BO, CO};
    for (int k = 0; k < 12; ++k) { MilVoxelModel m = model("gfx_voxel", 1, 1, 1.f, 0.5f); m.at(0, 0, 0) = pal(kSingle[k]); giantFx_[k] = add(m); }
    // ragged edge radius (cells) at angle a: a few low harmonics with a per-seed phase
    auto ragged = [&](float a, uint32_t seed, float amp) {
        float r = 0.f;
        for (int h = 2; h <= 5; ++h) r += std::sin(a * (float)h + 6.283f * hash(seed, (uint32_t)h)) * (amp / (float)h);
        return r;
    };
    // radiation pools: a glowing disc, hot core, dimmer rim, a few splash drops around it (3 seeds)
    for (int s = 0; s < 3; ++s) {
        const int N = 20;
        MilVoxelModel m = model("gfx_pool", N, 1, 1.f / N, 0.f);
        const uint32_t sd = 101u + (uint32_t)s * 7u;
        for (int z = 0; z < N; ++z)
            for (int x = 0; x < N; ++x) {
                const float dx = x + 0.5f - 0.5f * N, dz = z + 0.5f - 0.5f * N, d = std::sqrt(dx * dx + dz * dz), a = std::atan2(dz, dx);
                const float edge = 0.5f * N * (0.86f + ragged(a, sd, 0.3f));
                const float u = d / std::max(edge, 1.f), h = hash(sd + (uint32_t)(z * N + x), 3u);
                if (u < 1.f) m.at(x, 0, z) = pal(u < 0.4f ? (h < 0.3f ? GH : GL) : u < 0.75f ? (h < 0.65f ? GL : GD) : (h < 0.2f ? GL : GD));
                else if (d < 0.5f * N - 0.3f && h < 0.07f) m.at(x, 0, z) = pal(GD);   // splash drops
            }
        giantFx_[GFX_POOL0 + s] = add(m);
    }
    // drip puddles: a small ragged glowing splat (2 seeds)
    for (int s = 0; s < 2; ++s) {
        const int N = 8;
        MilVoxelModel m = model("gfx_puddle", N, 1, 1.f / N, 0.f);
        const uint32_t sd = 211u + (uint32_t)s * 13u;
        for (int z = 0; z < N; ++z)
            for (int x = 0; x < N; ++x) {
                const float dx = x + 0.5f - 0.5f * N, dz = z + 0.5f - 0.5f * N, d = std::sqrt(dx * dx + dz * dz), a = std::atan2(dz, dx);
                const float edge = 0.5f * N * (0.72f + ragged(a, sd, 0.5f));
                if (d < edge) m.at(x, 0, z) = pal(d < 0.4f * edge ? GH : d < 0.8f * edge ? GL : GD);
            }
        giantFx_[GFX_PUDDLE0 + s] = add(m);
    }
    // ground crack: a dark crater with rubble, 7-9 jagged cracks running out (some branching), broken asphalt along
    // them (3 seeds). Drawn over the street like the blast scorch, scaled to the attack splash radius.
    for (int s = 0; s < 3; ++s) {
        const int N = 49;
        MilVoxelModel m = model("gfx_crack", N, 1, 1.f / N, 0.f);
        const uint32_t sd = 307u + (uint32_t)s * 31u;
        const float c = 0.5f * N;
        auto put = [&](float fx, float fz, int col) {
            const int x = (int)std::floor(fx), z = (int)std::floor(fz);
            if (x >= 0 && z >= 0 && x < N && z < N) m.at(x, 0, z) = pal(col);
        };
        for (int z = 0; z < N; ++z)
            for (int x = 0; x < N; ++x) {
                const float dx = x + 0.5f - c, dz = z + 0.5f - c, d = std::sqrt(dx * dx + dz * dz), a = std::atan2(dz, dx);
                const float h = hash(sd + (uint32_t)(z * N + x), 5u);
                if (d < 3.2f * (1.f + ragged(a, sd, 0.4f))) m.at(x, 0, z) = pal(h < 0.2f ? RB : CR);
                else if (d < 5.5f * (1.f + ragged(a, sd + 1u, 0.5f)) && h < 0.45f) m.at(x, 0, z) = pal(h < 0.3f ? RB : CR);
            }
        const int rays = 7 + (int)(hash(sd, 9u) * 3.f);
        for (int r = 0; r < rays; ++r) {
            float a = 6.2832f * ((float)r + 0.6f * (hash(sd, 20u + (uint32_t)r) - 0.5f)) / (float)rays;
            const float len = (0.55f + 0.42f * hash(sd, 40u + (uint32_t)r)) * (c - 0.6f);
            float x = c + std::cos(a) * 2.5f, z = c + std::sin(a) * 2.5f;
            int step = 0;
            for (float t = 2.5f; t < len; t += 0.5f, ++step) {
                a += (hash(sd + (uint32_t)r * 97u, (uint32_t)step) - 0.5f) * 0.45f;
                x += std::cos(a) * 0.5f; z += std::sin(a) * 0.5f;
                put(x, z, CR);
                if (t < 0.45f * len) put(x + std::sin(a) * 0.7f, z - std::cos(a) * 0.7f, CR);   // wider near the crater
                if (hash(sd + (uint32_t)step, 60u + (uint32_t)r) < 0.18f) put(x - std::sin(a) * 1.2f, z + std::cos(a) * 1.2f, RB);
                if (step == 9 + r % 5) {   // one branch per crack
                    float b = a + (r % 2 ? 0.6f : -0.6f), bx = x, bz = z;
                    for (float u = 0.f; u < 0.35f * (len - t); u += 0.5f) {
                        b += (hash(sd + 7u, (uint32_t)(u * 10.f) + (uint32_t)r * 50u) - 0.5f) * 0.5f;
                        bx += std::cos(b) * 0.5f; bz += std::sin(b) * 0.5f;
                        put(bx, bz, CR);
                    }
                }
            }
        }
        giantFx_[GFX_CRACK0 + s] = add(m);
    }
    // shock rings on the ground: a ragged annulus (dust / radiation green / hot green edge)
    for (int s = 0; s < 3; ++s) {
        const int N = 32;
        MilVoxelModel m = model("gfx_ring", N, 1, 1.f / N, 0.f);
        const uint32_t sd = 401u + (uint32_t)s * 17u;
        for (int z = 0; z < N; ++z)
            for (int x = 0; x < N; ++x) {
                const float dx = x + 0.5f - 0.5f * N, dz = z + 0.5f - 0.5f * N, d = std::sqrt(dx * dx + dz * dz);
                const float h = hash(sd + (uint32_t)(z * N + x), 7u);
                if (d >= 16.f || d < 13.4f - 0.9f * h) continue;
                const int col = s == 0 ? (h < 0.7f ? D2 : D0) : s == 1 ? (h < 0.6f ? GL : GD) : (d > 14.6f ? GL : GH);
                m.at(x, 0, z) = pal(col);
            }
        giantFx_[GFX_RING_DUST + s] = add(m);
    }
    SDL_Log("military renderer: giant FX: %d materials (palette %zu), %d models", (int)NM, lib_.palette.size(), (int)GFX_COUNT);
}

uint32_t MilitaryRenderer::fxTracer(V3 from, V3 to, int style) {
    if (!fxEnabled || fx_.size() >= kMaxFx) return 0;
    V3 d = to - from;
    const float len = length(d);
    if (len < 1.f) return 0;
    // owner 14e: ~20 % slower than 750 / 900 m/s, drawn from the muzzle on the spawn frame (TracerMotion.h)
    const float speed = style == 2 ? TracerMotion::kSpeedSniper : TracerMotion::kSpeedRifle;
    Fx f{lib_.fxModels[MilitaryLibrary::FX_STREAK], from, d * (1.f / len), {0, 0, 0, 1}, 0.f, 0.f, 4};
    f.a = len;
    f.b = (float)style;
    f.id = ++fxIds_ ? fxIds_ : ++fxIds_;
    f.life = TracerMotion::life(speed, len, tracerLength);
    f.fresh = true;   // not aged before its first draw: the first segment starts at the barrel
    f.speed = speed;
    fx_.push_back(f);
    return f.id;
}

void MilitaryRenderer::fxTracerEnd(uint32_t id, float dist) {
    if (!id) return;
    for (Fx& f : fx_)
        if (f.id == id && f.kind == 4) {
            f.a = std::max(1.f, dist);
            f.life = TracerMotion::life(f.speed, f.a, tracerLength);
            return;
        }
}

void MilitaryRenderer::fxFlame(const MilPoseInput& so, V3 dir, float range) {
    if (!fxEnabled || so.infantry < 0 || so.infantry >= (int)lib_.infantry.size() || lib_.flameModels[1] < 0) return;
    const std::string kind = lib_.infantry[(size_t)so.infantry].weaponKind;
    CharU C;
    float mq[4];
    sampleSoldier(so, C, mq, 0);
    soldierEvent(so, C, {0, "muzzle_flash", kind == "sniper" ? "rifle" : kind});   // nozzle glow + light, sets lastMuzzle_
    const float l = length(dir);
    const V3 d = l > 1e-3f ? dir * (1.f / l) : V3{0, 0, 1};
    ++flameSeq_;
    // the flame itself is an fx volume (game: Renderer::setFlameVolumes); here only the nozzle glow + a rare ember
    for (int k = 0; k < ((flameSeq_ % 3u) == 0u ? 1 : 0) && fx_.size() < kMaxFx; ++k) {
        const uint32_t h = (uint32_t)fx_.size() * 2654435761u + (uint32_t)k * 40503u + flameSeq_ * 977u;
        const float j0 = hashf(h) - 0.5f, j1 = hashf(h ^ 0x9E37u) - 0.5f, j2 = hashf(h * 3u + 1u);
        const float life = 0.42f + 0.22f * j2;
        const float speed = range * 2.9f * (0.75f + 0.45f * hashf(h + 7u));
        V3 v = d * speed + V3{j0 * 3.2f, j1 * 2.2f + 0.6f, (hashf(h + 11u) - 0.5f) * 3.2f};
        Fx f{lib_.flameModels[0], lastMuzzle_ + d * (0.15f * (float)k), v * 0.6f, {0, 0, 0, 1}, 0.f, life, 9};
        f.b = 0.35f + 0.2f * j2;   // small ember
        fx_.push_back(f);
    }
}

uint32_t MilitaryRenderer::fxShotRay(const MilPoseInput& so, V3 hit, bool tracer, bool casing) {
    if (!fxEnabled || so.infantry < 0 || so.infantry >= (int)lib_.infantry.size()) return 0;
    const std::string kind = lib_.infantry[(size_t)so.infantry].weaponKind;
    CharU C;
    float mq[4];
    sampleSoldier(so, C, mq, 0);
    soldierEvent(so, C, {0, kind == "sniper" ? "suppressed" : "muzzle_flash", kind});
    if (kind == "sniper") soldierEvent(so, C, {0, "muzzle_flash", "sniper_glint"});
    if (casing) soldierEvent(so, C, {0, "shell_eject", kind});
    if (!tracer) return 0;
    return fxTracer(lastMuzzle_, hit, kind == "mg" ? 1 : kind == "sniper" ? 2 : 0);
}

void MilitaryRenderer::fxEvent(const MilPoseInput& so, const MilFxEvent& e) {
    if (!fxEnabled || so.infantry < 0 || so.infantry >= (int)lib_.infantry.size()) return;
    CharU C;
    float mq[4];
    sampleSoldier(so, C, mq, 0);
    soldierEvent(so, C, e);
}

void MilitaryRenderer::fxShot(const MilPoseInput& so) {
    if (so.infantry < 0 || so.infantry >= (int)lib_.infantry.size()) return;
    const std::string kind = lib_.infantry[(size_t)so.infantry].weaponKind;
    for (const char* ev : {"muzzle_flash", "tracer", "shell_eject"}) fxEvent(so, {0, ev, kind});
    if (kind == "sniper") fxEvent(so, {0, "suppressed", kind});
}

void MilitaryRenderer::fxBurst(V3 p, int kind) {
    if (!fxEnabled) return;
    if (kind == 0) {
        for (int k = 0; k < 2; ++k) {
            float a = hashf((uint32_t)fx_.size() + k * 11u) * 2.f * kPi;
            spawnFx(lib_.fxModels[MilitaryLibrary::FX_DUST], {p.x + std::cos(a) * 0.12f, p.y, p.z + std::sin(a) * 0.12f}, {std::cos(a) * 0.4f, 0.5f, std::sin(a) * 0.4f}, nullptr, 0.25f, 2);
        }
        return;
    }
    for (int k = 0; k < 8; ++k) {
        float a = k * kPi / 4.f;
        spawnFx(lib_.fxModels[MilitaryLibrary::FX_DUST_L], {p.x + std::cos(a) * 1.2f, p.y, p.z + std::sin(a) * 1.2f}, {std::cos(a) * 0.6f, 0.4f, std::sin(a) * 0.6f}, nullptr, 0.5f, 2);
    }
}

void MilitaryRenderer::fxKnock(V3 p, V3 d, float length) {   // [VEHICLES HOOK] r18
    if (!fxEnabled) return;
    const float L = std::clamp(length, 0.4f, 7.f);
    const V3 side{d.z, 0.f, -d.x};
    for (int k = 0; k < 7; ++k) {   // bits: knocked off at the impact height, thrown forward / sideways, bounce once
        const float h = hashf((uint32_t)fx_.size() * 7u + (uint32_t)k * 13u), s = hashf((uint32_t)k * 31u + 5u) * 2.f - 1.f;
        const V3 at{p.x, p.y + 0.3f + 0.5f * h, p.z};
        const V3 v = d * (2.0f + 2.5f * h) + side * (2.2f * s) + V3{0.f, 1.8f + 2.f * h, 0.f};
        spawnFx(lib_.fxModels[MilitaryLibrary::FX_DUST], at, v, nullptr, 1.1f + 0.4f * h, 1);
    }
    const int n = std::clamp((int)std::ceil(L / 0.9f), 2, 7);
    for (int k = 0; k < n; ++k) {   // dust where it hits the ground (delayed look: slow, low puffs along the length)
        const float f = (k + 0.5f) / (float)n, s = hashf((uint32_t)k * 17u + 3u) * 2.f - 1.f;
        const V3 at = p + d * (f * L) + side * (0.25f * s);
        spawnFx(lib_.fxModels[MilitaryLibrary::FX_DUST_L], at, side * (0.5f * s) + V3{0.f, 0.35f, 0.f}, nullptr, 0.6f + 0.2f * f, 2);
    }
}

// Clip events -> voxel FX (docs/MILITARY_ANIMS.md 6) at the posed weapon.
// 3-frame voxel flash (one model per 1/60 s: full star + cone, smaller star, last wisp), random roll per round,
// and a small, sharp-falloff point light at the muzzle (lights the shooter, the ground and walls around it)
void MilitaryRenderer::flashAt(V3 mp, const float wq[4], V3 dir, bool mg) {
    const int* M = lib_.fxModels;
    const uint32_t hr = (uint32_t)(mgRound_++) * 2654435761u ^ (uint32_t)(mp.x * 131.f + mp.z * 71.f);
    const float roll = (float)(hr % 4u) * (kPi / 8.f);   // 0 / 22.5 / 45 / 67.5 deg about the barrel
    float qz[4] = {0, 0, std::sin(roll), std::cos(roll)}, q2[4];
    qmul(wq, qz, q2);
    Fx f{M[mg ? MilitaryLibrary::FX_FLASH_M0 : MilitaryLibrary::FX_FLASH_R0], mp, {}, {0, 0, 0, 1}, 0.f, 3.5f / 60.f, 5};
    std::memcpy(f.q, q2, sizeof(f.q));
    f.glow = mg ? 0.26f : 0.18f;
    f.b = mg ? 1.f : 0.f;
    if (fx_.size() < kMaxFx) fx_.push_back(f);
    const float jit = 0.8f + 0.4f * (float)((hr >> 8) % 1000u) / 1000.f;
    if (flashes_.size() < 64) flashes_.push_back({mp + dir * 0.15f, 2.5f / 60.f, mg ? 5.f : 4.f, (mg ? 9.f : 7.f) * jit});
}

// [VEHICLES HOOK] R21: a mounted weapon's muzzle flash at a world point, the barrel along `dir` (unit): the flash
// frame = yaw about Y, then pitch about X (bore +Z), the same flash as a soldier's (MG: the MG star)
void MilitaryRenderer::fxMuzzleFlash(V3 mp, V3 dir, bool mg) {
    if (!fxEnabled) return;
    const float yaw = std::atan2(dir.x, dir.z), pitch = -std::asin(std::clamp(dir.y, -1.f, 1.f));
    const float qy[4] = {0, std::sin(0.5f * yaw), 0, std::cos(0.5f * yaw)}, qx[4] = {std::sin(0.5f * pitch), 0, 0, std::cos(0.5f * pitch)};
    float wq[4];
    qmul(qy, qx, wq);
    flashAt(mp, wq, dir, mg);
}

void MilitaryRenderer::soldierEvent(const MilPoseInput& so, const CharU& C, const MilFxEvent& e) {
    if (!fxEnabled) return;
    const MilInfantry& inf = lib_.infantry[(size_t)so.infantry];
    const int* M = lib_.fxModels;
    float mountQ[4] = {0, 0, 0, 1};
    if (C.anim[0] > 8.5f) {
        float B[MB_STRIDE];
        if (sampleBody(so, 0, B)) eulerXYZToQuat(&B[MB_MOUNT], mountQ);
    } else if (inf.weaponAtt >= 0) std::memcpy(mountQ, inf.atts[(size_t)inf.weaponAtt].quat, sizeof(mountQ));
    const std::string kind = !e.fx.empty() ? e.fx : inf.weaponKind.empty() ? std::string("rifle") : inf.weaponKind;
    V3 mp;
    float wq[4];
    muzzleFrame(so, C, mountQ, inf.muzzleW, mp, wq);
    float fwdL[3] = {0, 0, 1}, fwd[3];
    qrotv(wq, fwdL, fwd);
    V3 dir{fwd[0], fwd[1], fwd[2]};
    lastMuzzle_ = mp;
    if (e.type == "muzzle_flash") {
        // Flashes are emissive glow instances (scene pass, no shadow) that keep a minimum on-screen size at RTS
        // distance (FX::glow = model extent, see updateFx), plus a short point-light burst.
        if (e.fx == "sniper_glint") {   // suppressed rifle: a faint, tiny glint only (no light)
            spawnFx(M[MilitaryLibrary::FX_FLASH_RIFLE_HALF], mp, {}, wq, 1.f / 30.f, 0, 0.075f);
            return;
        }
        if (kind == "sniper") return;   // suppressed: the `suppressed` event makes the puff
        flashAt(mp, wq, dir, kind == "mg");
    } else if (e.type == "tracer") {
        spawnFx(M[MilitaryLibrary::FX_TRACER], mp + dir * 0.6f, dir * 600.f, wq, 0.07f, 3);   // a streak that persists ~4 frames
    } else if (e.type == "shell_eject") {
        float port[3], pv[3];
        ejectPort(kind, port);
        V3 pp;
        float q2[4];
        muzzleFrame(so, C, mountQ, port, pp, q2);
        uint32_t h = (uint32_t)fx_.size() * 2654435761u + (uint32_t)(so.pos.x * 100.f);
        float v[3] = {-2.0f * (0.8f + 0.4f * hashf(h)), 1.2f * (0.8f + 0.4f * hashf(h + 1)), -0.3f * (0.8f + 0.4f * hashf(h + 2))};
        qrotv(q2, v, pv);
        spawnFx(M[MilitaryLibrary::FX_CASING], pp, {pv[0], pv[1], pv[2]}, q2, 0.6f, 1);
    } else if (e.type == "suppressed") {
        for (int k = 0; k < 4; ++k) {
            V3 off{(hashf(k * 3u + 1u) - 0.5f) * 0.04f, (hashf(k * 3u + 2u) - 0.5f) * 0.04f, (hashf(k * 3u + 3u) - 0.5f) * 0.04f};
            spawnFx(M[MilitaryLibrary::FX_PUFF_S], mp + off + dir * 0.03f, dir * 0.5f + V3{0, 0.2f, 0}, nullptr, 0.35f, 2);
        }
    } else if (e.type == "footstep" || e.type == "body_fall") {
        int n = e.type == "footstep" ? 2 : 6;
        for (int k = 0; k < n; ++k) {
            float a = hashf((uint32_t)fx_.size() + k * 11u) * 2.f * kPi, r = e.type == "footstep" ? 0.12f : 0.5f;
            spawnFx(M[MilitaryLibrary::FX_DUST], {so.pos.x + std::cos(a) * r, so.pos.y, so.pos.z + std::sin(a) * r}, {std::cos(a) * 0.4f, 0.5f, std::sin(a) * 0.4f},
                    nullptr, e.type == "footstep" ? 0.25f : 0.4f, 2);
        }
    }
}

// One soldier -> GPU record + its parts into the per-mesh buckets. LOD: small gear dropped beyond LOD0.
void MilitaryRenderer::pushSoldier(const MilPoseInput& so, int lod) {
    if (charsU_.size() >= kMaxChars) return;
    const MilInfantry& inf = lib_.infantry[(size_t)so.infantry];
    CharU C;
    float mountQ[4];
    sampleSoldier(so, C, mountQ, lod);
    const uint32_t ci = (uint32_t)charsU_.size();
    charsU_.push_back(C);
    for (size_t a = 0; a < inf.atts.size(); ++a) {
        const MilAttachment& A = inf.atts[a];
        if (A.model < 0 || A.fx) continue;
        if (lod >= 1 && smallGear(A.name)) continue;
        if ((so.noWeapon || so.zombie) && (int)a == inf.weaponAtt) continue;
        if (so.zombie) {   // R19 #2: severed slots stay off; zombie skin / grimy gear variant
            if (A.slot >= 0 && A.slot < 10 && (so.zSevered >> A.slot) & 1u) continue;
            const int zm = A.model < (int)zombieMesh_.size() ? zombieMesh_[(size_t)A.model] : -1;
            AttU O{};
            O.info[0] = ci; O.info[1] = (uint32_t)A.slot;
            std::memcpy(O.offset, A.offset, sizeof(A.offset));
            std::memcpy(O.quat, A.quat, sizeof(O.quat));
            attBuckets_[(size_t)(zm >= 0 ? zm : A.model)].push_back(O);
            if (A.slot == 0 && A.name == "head" && zombieEyes_ >= 0) {   // glowing eyes in front of his eye voxels
                const float eye[3] = {0.f, 2.5f, 1.75f};   // head part space, body voxels (eyeDark at x +-1, y 2..3, face z 1.5)
                float r[3];
                qrotv(A.quat, eye, r);
                for (int k = 0; k < 3; ++k) O.offset[k] = A.offset[k] + r[k];
                attBuckets_[(size_t)zombieEyes_].push_back(O);
            }
            continue;
        }
        AttU O{};
        O.info[0] = ci; O.info[1] = (uint32_t)A.slot;
        std::memcpy(O.offset, A.offset, sizeof(A.offset));
        std::memcpy(O.quat, (int)a == inf.weaponAtt ? mountQ : A.quat, sizeof(float) * 4);
        if ((int)a == inf.weaponAtt && C.anim[0] > 8.5f && (((int)C.anim[3]) & MB_FLAG_DROPPED)) {   // released (death clips): own track
            const MilClip& mc = inf.clips[(size_t)so.clip];
            float W[MW_STRIDE];
            if (mc.keyClip >= 0 && mc.keyClip < (int)lib_.keyClips.size() && lib_.keyClips[(size_t)mc.keyClip].sampleWeapon(so.t, W)) {
                float qy[4], qr[4], q[4], pr[3];
                yawQuat(so.yaw, qy);
                eulerXYZToQuat(&W[MW_ROT], qr);
                qmul(qy, qr, q);
                qrotv(qy, &W[MW_POS], pr);
                addModel(A.model, {so.pos.x + pr[0], so.pos.y + pr[1], so.pos.z + pr[2]}, q);
                continue;
            }
        }
        const int flags = C.anim[0] > 8.5f ? (int)C.anim[3] : 0;
        const int tool = (flags >> 8) & 15;
        if ((int)a == inf.weaponAtt && (tool || (flags & 4096))) {   // specialists: carbine stowed on the back (bit 12 / tool held)
            bool put = false;
            for (const MilitaryLibrary::Slung& sm : lib_.stowMounts)
                if (sm.cls == inf.cls) {
                    O.info[1] = 1;
                    for (int k = 0; k < 3; ++k) O.offset[k] = sm.grip[k] / bodyVoxel_;
                    eulerXYZToQuat(sm.rot, O.quat);
                    put = true;
                }
            if (put) { attBuckets_[(size_t)A.model].push_back(O); continue; }
        }
        if ((int)a == inf.weaponAtt && C.anim[0] > 8.5f && (((int)C.anim[3]) & MB_FLAG_SLUNG)) {   // slung: torso * T(grip) * R(rot)
            for (const MilitaryLibrary::Slung& sm : lib_.slungMounts)
                if (sm.cls == inf.cls) {
                    O.info[1] = 1;
                    for (int k = 0; k < 3; ++k) O.offset[k] = sm.grip[k] / bodyVoxel_;
                    eulerXYZToQuat(sm.rot, O.quat);
                }
        }
        attBuckets_[(size_t)A.model].push_back(O);
    }
    // specialists: the held tool (flags bits 8..11) takes the weapon's place at the right hand (mount channels), or lies
    // where the death clip's weapon track puts it once released (bit 7)
    const int toolId = C.anim[0] > 8.5f && !so.zombie ? (((int)C.anim[3] >> 8) & 15) : 0;
    if (toolId > 0 && lib_.toolModels[toolId] >= 0) {
        const int tm = lib_.toolModels[toolId];
        bool dropped = false;
        if (((int)C.anim[3]) & MB_FLAG_DROPPED) {
            const MilClip& mc = inf.clips[(size_t)so.clip];
            float W[MW_STRIDE];
            if (mc.keyClip >= 0 && mc.keyClip < (int)lib_.keyClips.size() && lib_.keyClips[(size_t)mc.keyClip].sampleWeapon(so.t, W)) {
                float qy[4], qr[4], q[4], pr[3];
                yawQuat(so.yaw, qy);
                eulerXYZToQuat(&W[MW_ROT], qr);
                qmul(qy, qr, q);
                qrotv(qy, &W[MW_POS], pr);
                addModel(tm, {so.pos.x + pr[0], so.pos.y + pr[1], so.pos.z + pr[2]}, q);
                dropped = true;
            }
        }
        if (!dropped) {
            AttU O{};
            O.info[0] = ci; O.info[1] = 5;
            O.offset[1] = -3.5f;
            std::memcpy(O.quat, mountQ, sizeof(O.quat));
            attBuckets_[(size_t)tm].push_back(O);
        }
    }
    // flamer hose: a sagging chain of voxels from the tank valve (torso) to the gun (weapon space), drawn at LOD0 / 1
    if (inf.hose && lib_.hoseModel >= 0 && lod <= 1 && !so.noWeapon && !so.zombie) addHose(so, C, mountQ, inf);
    const int item = C.anim[0] > 8.5f && !so.zombie ? ((int)C.anim[3] & 15) : 0;   // hand item at the left hand: (0, -3.5, 0) V in forearmL space
    if (item > 0 && item < 6 && lib_.handItemModels[item] >= 0) {
        AttU O{};
        O.info[0] = ci; O.info[1] = 3;
        O.offset[1] = -3.5f; O.quat[3] = 1.f;
        attBuckets_[(size_t)lib_.handItemModels[item]].push_back(O);
    }
    ++st_.lod[std::min(lod, 2)];
}

void MilitaryRenderer::addModel(int model, V3 p, const float q[4], int kind, const float* paint) {
    if (model < 0 || model >= (int)instBuckets_.size()) return;
    Inst gi{};
    gi.pos[0] = p.x; gi.pos[1] = p.y; gi.pos[2] = p.z; gi.pos[3] = (float)kind;
    std::memcpy(gi.quat, q, sizeof(gi.quat));
    if (paint) std::memcpy(gi.paint, paint, sizeof(gi.paint));
    instBuckets_[(size_t)model].push_back(gi);
}

bool MilitaryRenderer::addDroppedWeapon(const MilPoseInput& so) {
    if (so.infantry < 0 || so.infantry >= (int)lib_.infantry.size()) return false;
    const MilInfantry& inf = lib_.infantry[(size_t)so.infantry];
    if (inf.weaponAtt < 0 || so.clip < 0 || so.clip >= (int)inf.clips.size()) return false;
    const MilAttachment& A = inf.atts[(size_t)inf.weaponAtt];
    const MilClip& mc = inf.clips[(size_t)so.clip];
    float W[MW_STRIDE];
    if (A.model < 0 || mc.keyClip < 0 || mc.keyClip >= (int)lib_.keyClips.size() || !lib_.keyClips[(size_t)mc.keyClip].sampleWeapon(so.t, W)) return false;
    float qy[4], qr[4], q[4], pr[3];
    yawQuat(so.yaw, qy);
    eulerXYZToQuat(&W[MW_ROT], qr);
    qmul(qy, qr, q);
    qrotv(qy, &W[MW_POS], pr);
    addModel(A.model, {so.pos.x + pr[0], so.pos.y + pr[1], so.pos.z + pr[2]}, q);
    return true;
}

void MilitaryRenderer::addModelYaw(int model, V3 p, float yaw) { float q[4] = {0, std::sin(0.5f * yaw), 0, std::cos(0.5f * yaw)}; addModel(model, p, q); }

void MilitaryRenderer::addCityMesh(const CityRenderer::GpuMesh* mesh, V3 p, const float q[4]) {
    Inst gi{};
    gi.pos[0] = p.x; gi.pos[1] = p.y; gi.pos[2] = p.z; gi.pos[3] = 0.f;
    std::memcpy(gi.quat, q, sizeof(gi.quat));
    vehDraws_.push_back({mesh, (uint32_t)vehInst_.size(), 1});
    vehInst_.push_back(gi);
}

void MilitaryRenderer::addProp(int prop, V3 o, float yaw, float dissolve) {
    if (prop < 0 || prop >= (int)lib_.props.size()) return;
    const MilProp& p = lib_.props[(size_t)prop];
    float q[4];
    yawQuat(yaw, q);
    // dissolve: the identity "deformed prop" path of city.vert (kind 2 + 0.9 d, radial / height 1, no shear, no clamp)
    const float paint[4] = {1.f, 1.f, 0.f, -1e4f};
    const int kind = dissolve > 0.f ? 2 : 1;
    const float* pt = dissolve > 0.f ? paint : nullptr;
    if (dissolve >= 1.f) return;
    auto put = [&](int m, V3 at) {
        if (kind == 2) {
            if (m < 0 || m >= (int)instBuckets_.size()) return;
            Inst gi{};
            gi.pos[0] = at.x; gi.pos[1] = at.y; gi.pos[2] = at.z; gi.pos[3] = 2.f + 0.9f * dissolve;
            std::memcpy(gi.quat, q, sizeof(gi.quat));
            std::memcpy(gi.paint, pt, sizeof(gi.paint));
            instBuckets_[(size_t)m].push_back(gi);
        } else addModel(m, at, q);
    };
    if (p.parts.empty()) { put(p.model, o); return; }
    for (const auto& [m, pv] : p.parts) { float r[3]; qrotv(q, pv.data(), r); put(m, {o.x + r[0], o.y + r[1], o.z + r[2]}); }
}

void MilitaryRenderer::addMarker(MilMarker shape, int color, V3 p, float yaw) {
    if ((int)shape >= (int)MilMarker::Count || color < 0 || color >= MK_COUNT) return;
    const int m = markerMesh_[(int)shape][color];
    if (m < 0) return;
    float q[4];
    if (shape == MilMarker::IconRifle || shape == MilMarker::IconMG || shape == MilMarker::IconSniper) {   // face the camera
        V3 d = eye_ - p;
        float h = std::sqrt(d.x * d.x + d.z * d.z), ya = std::atan2(d.x, d.z), el = std::atan2(d.y, std::max(h, 1e-4f));
        float qy[4], qx[4] = {std::sin(-0.5f * el), 0, 0, std::cos(-0.5f * el)};
        yawQuat(ya, qy);
        qmul(qy, qx, q);
    } else yawQuat(yaw, q);
    Inst gi{};
    gi.pos[0] = p.x; gi.pos[1] = p.y; gi.pos[2] = p.z; gi.pos[3] = 1.f;
    std::memcpy(gi.quat, q, sizeof(gi.quat));
    markerBuckets_[(size_t)m].push_back(gi);
}

// ---------------------------------------------------------------------------------------------------------------
// parachute drops (docs/MILITARY_ANIMS.md 2.3): descent (descentSpeed) -> touchdown -> land -> recover -> settled
void MilitaryRenderer::advanceDrop(MilDrop& d, float dt) {
    const MilInfantry* inf = d.inf < (int)lib_.infantry.size() ? &lib_.infantry[(size_t)d.inf] : nullptr;
    const std::string cls = d.cargo ? "crate" : (inf ? inf->cls : "");
    int cDesc = lib_.findClip(cls, d.cargo ? "descent" : "para_descent"), cLand = lib_.findClip(cls, d.cargo ? "land" : "para_land");
    int cRec = d.cargo ? -1 : lib_.findClip(cls, "para_recover");
    float speed = cDesc >= 0 ? std::max(1.f, lib_.keyClips[(size_t)cDesc].descentSpeed) : 5.f;
    float prev = d.t;
    if (!(d.externalDescent && d.phase == 0)) d.t += dt;
    if (d.groundT >= 0.f) d.groundT += dt;
    const MilKeyClip* cur = d.phase == 0 ? (cDesc >= 0 ? &lib_.keyClips[(size_t)cDesc] : nullptr)
                          : d.phase == 1 ? (cLand >= 0 ? &lib_.keyClips[(size_t)cLand] : nullptr)
                          : d.phase == 2 ? (cRec >= 0 ? &lib_.keyClips[(size_t)cRec] : nullptr) : nullptr;
    if (cur && d.phase > 0)
        for (const MilFxEvent& e : cur->events)
            if (e.t > prev && e.t <= d.t) {
                if (e.type == "harness_release" && !d.released) {   // the canopy stays where it lies
                    d.released = true;
                    const MilKeyClip* land = cLand >= 0 ? &lib_.keyClips[(size_t)cLand] : nullptr;
                    if (!(cur->sampleCanopy(d.t, d.relCanopy)) && land) land->sampleCanopy(land->duration, d.relCanopy);
                    d.relPos = d.xz;
                }
                if (e.type == "canopy_ground" && d.groundT < 0.f) d.groundT = d.t - e.t;   // canopy settled: dissolve clock
                if ((e.type == "canopy_ground" || e.type == "crate_touch" || e.type == "touchdown") && fxEnabled)
                    for (int k = 0; k < 8; ++k) {
                        float a = k * kPi / 4.f;
                        spawnFx(lib_.fxModels[MilitaryLibrary::FX_DUST_L], {d.xz.x + std::cos(a) * 1.2f, d.xz.y, d.xz.z + std::sin(a) * 1.2f},
                                {std::cos(a) * 0.6f, 0.4f, std::sin(a) * 0.6f}, nullptr, 0.5f, 2);
                    }
            }
    if (d.phase == 0) {
        if (d.externalDescent) return;
        d.alt = d.startH - speed * d.t;
        if (d.alt <= 0.f) { d.alt = 0.f; d.phase = 1; d.t = 0.f; }
    } else if (d.phase == 1) {
        if (!cur || d.t >= cur->duration) {
            if (!d.cargo && cur) { cur->sampleCanopy(cur->duration, d.relCanopy); }
            d.phase = d.cargo ? 3 : 2; d.t = 0.f;
        }
    } else if (d.phase == 2) {
        if (!cur || d.t >= cur->duration) { d.phase = 3; d.t = 0.f; }
    } else if (d.demoLoop && d.t > 6.f) { d.phase = 0; d.t = 0.f; d.released = false; d.groundT = -1.f; }   // demo loop: drop again
}

void MilitaryRenderer::addDrop(const MilDrop& d) {
    const MilInfantry* inf = d.inf < (int)lib_.infantry.size() ? &lib_.infantry[(size_t)d.inf] : nullptr;
    const std::string cls = d.cargo ? "crate" : (inf ? inf->cls : "");
    int cDesc = lib_.findClip(cls, d.cargo ? "descent" : "para_descent"), cLand = lib_.findClip(cls, d.cargo ? "land" : "para_land");
    int cRec = d.cargo ? -1 : lib_.findClip(cls, "para_recover");
    int clipIdx = d.phase == 0 ? cDesc : d.phase == 1 ? cLand : d.phase == 2 ? cRec : (d.cargo ? cLand : cRec);
    const MilKeyClip* kc = clipIdx >= 0 ? &lib_.keyClips[(size_t)clipIdx] : nullptr;
    float t = d.phase == 3 ? (kc ? kc->duration : 0.f) : d.t;
    V3 agent{d.xz.x, d.xz.y + (d.phase == 0 ? d.alt : 0.f), d.xz.z};
    float qy[4];
    yawQuat(d.yaw, qy);
    // body / crate
    if (!d.cargo && inf && d.drawBody) {
        MilPoseInput so;
        so.infantry = d.inf; so.pos = agent; so.yaw = d.yaw; so.t = t;
        so.clip = -1;
        for (size_t i = 0; i < inf->clips.size(); ++i) if (clipIdx >= 0 && inf->clips[i].keyClip == clipIdx) so.clip = (int)i;
        if (so.clip < 0 || d.phase == 3) { so.clip = std::max(0, milClipByAction(*inf, "idle")); so.t = d.t; }
        if (charsU_.size() < kMaxChars) pushSoldier(so, 0);
    } else if (d.cargo && d.crateDissolve < 1.f) {
        int crate = findProp("crate_ammo_drop");
        float C6[6] = {0, 0, 0, 0, 0, 0};
        if (kc) kc->sampleCrate(t, C6);
        float qr[4], q[4], pr[3];
        eulerXYZToQuat(&C6[3], qr);
        qmul(qy, qr, q);
        qrotv(qy, C6, pr);
        V3 base{agent.x + pr[0], agent.y + pr[1], agent.z + pr[2]};
        const float dpaint[4] = {1.f, 1.f, 0.f, -1e4f};
        const int kind = d.crateDissolve > 0.f ? 2 : 1;
        auto put = [&](int m, V3 at) {
            if (kind == 1) { addModel(m, at, q); return; }
            if (m < 0 || m >= (int)instBuckets_.size()) return;
            Inst gi{};
            gi.pos[0] = at.x; gi.pos[1] = at.y; gi.pos[2] = at.z; gi.pos[3] = 2.f + 0.9f * d.crateDissolve;
            std::memcpy(gi.quat, q, sizeof(gi.quat));
            std::memcpy(gi.paint, dpaint, sizeof(gi.paint));
            instBuckets_[(size_t)m].push_back(gi);
        };
        if (crate >= 0) for (const auto& [m, pv] : lib_.props[(size_t)crate].parts) { float o[3]; qrotv(q, pv.data(), o); put(m, {base.x + o[0], base.y + o[1], base.z + o[2]}); }
        else put(lib_.dropCrateModel, base);
    }
    // canopy (deformed: radial / height scale about the pivot, soft ground clamp)
    float Cn[MC_STRIDE] = {0, 0, 0, 0, 0, 0, 1, 1, 0, 1, 0, 0};
    V3 origin = agent;
    if (d.released || (!d.cargo && d.phase >= 2)) { std::memcpy(Cn, d.relCanopy, sizeof(Cn)); origin = d.xz; if (Cn[MC_RADIAL] == 0.f) return; }
    else if (!kc || !kc->sampleCanopy(t, Cn)) {   // no canopy track: hang above the load / harness point while airborne
        Cn[MC_POS + 1] = d.cargo ? 0.9f : (inf ? inf->paraSocket[1] : 1.37f);
        Cn[MC_VISIBLE] = d.phase == 0 ? 1.f : 0.f;
    }
    if (Cn[MC_VISIBLE] < 0.5f) return;
    // after canopy_ground: hold kCanopyHold s, then dissolve voxel by voxel over kCanopyDissolve s (canopy + lines), removed
    const float dis = d.groundT < 0.f ? 0.f : std::clamp((d.groundT - kCanopyHold) / kCanopyDissolve, 0.f, 1.f);
    if (dis >= 1.f) return;
    int paraIdx = findProp(d.cargo ? "para_cargo" : "para_infantry");
    const MilProp* para = paraIdx >= 0 ? &lib_.props[(size_t)paraIdx] : nullptr;
    float qr[4], q[4], pr[3];
    eulerXYZToQuat(&Cn[MC_ROT], qr);
    qmul(qy, qr, q);
    qrotv(qy, &Cn[MC_POS], pr);
    V3 pivot{origin.x + pr[0], origin.y + pr[1], origin.z + pr[2]};
    uint32_t sh = (uint32_t)packHalf(Cn[10]) | ((uint32_t)packHalf(Cn[11]) << 16);   // shear x, z (half2)
    float shf;
    std::memcpy(&shf, &sh, 4);
    float paint[4] = {Cn[MC_RADIAL], Cn[MC_HEIGHT], shf, Cn[MC_CLAMP] > 0.5f ? d.xz.y : -1e4f};
    if (para)
        for (const auto& [m, pv] : para->parts) {   // own draws: per-drop clamp (roof footprint, street outside)
            Inst gi{};
            gi.pos[0] = pivot.x; gi.pos[1] = pivot.y; gi.pos[2] = pivot.z; gi.pos[3] = 2.f + 0.9f * dis;   // kind 2 + dissolve (city.vert)
            std::memcpy(gi.quat, q, sizeof(gi.quat));
            std::memcpy(gi.paint, paint, sizeof(gi.paint));
            CityRenderer::ExtDraw ed{&meshes_[(size_t)m], (uint32_t)canopyInst_.size(), 1};
            std::memcpy(ed.clamp, d.clamp, sizeof(ed.clamp));
            canopyDraws_.push_back(ed);
            canopyInst_.push_back(gi);
        }
    else addModel(lib_.chuteOpenModel, pivot, q);
}

// ---------------------------------------------------------------------------------------------------------------
void MilitaryRenderer::updateFx(float fdt) {
    for (Fx& f : fx_) {
        if (f.kind == 4) {   // ray tracer: drawn once at age 0, then capped steps (>= kMinFrames frames muzzle -> target)
            if (f.fresh) f.fresh = false;
            else f.age += TracerMotion::step(fdt, f.speed, f.a);
            continue;
        }
        f.age += fdt;
        if (f.kind == 1) {   // casing: gravity, one bounce on the surface below
            f.v.y -= 9.81f * fdt;
            f.p = f.p + f.v * fdt;
            float g = groundHeight ? groundHeight(f.p.x, f.p.z) : 0.f;
            g = g < 90.f ? g : 0.f;
            if (f.p.y < g + 0.015f && f.v.y < 0) { f.p.y = g + 0.015f; f.v = {f.v.x * 0.4f, -f.v.y * 0.3f, f.v.z * 0.4f}; }
        } else if (f.kind == 2 || f.kind == 3) f.p = f.p + f.v * fdt;
        else if (f.kind == 9) {   // flame voxel (fxFlame): drag, lift, spreads on the ground
            f.p = f.p + f.v * fdt;
            f.v = f.v * std::max(0.f, 1.f - 2.6f * fdt);
            f.v.y += 2.2f * fdt;
            float g = groundHeight ? groundHeight(f.p.x, f.p.z) : 0.f;
            g = g < 90.f ? g : 0.f;
            if (f.p.y < g + 0.08f) { f.p.y = g + 0.08f; if (f.v.y < 0) f.v.y = 0.f; }
        }
    }
    const int streak = lib_.fxModels[MilitaryLibrary::FX_STREAK];
    fx_.erase(std::remove_if(fx_.begin(), fx_.end(), [](const Fx& f) { return f.age >= f.life; }), fx_.end());
    for (Flash& fl : flashes_) fl.life -= fdt;
    flashes_.erase(std::remove_if(flashes_.begin(), flashes_.end(), [](const Flash& f) { return f.life <= 0.f; }), flashes_.end());
    for (const Fx& f : fx_) {
        int model = f.model;
        if (f.kind == 2 && model == lib_.fxModels[MilitaryLibrary::FX_PUFF_S]) {   // puffs grow in voxel steps 0.04 -> 0.07 m
            float a = f.age / f.life;
            model = lib_.fxModels[a < 0.33f ? MilitaryLibrary::FX_PUFF_S : a < 0.66f ? MilitaryLibrary::FX_PUFF_M : MilitaryLibrary::FX_PUFF_L];
        }
        if (f.kind == 4) {   // ray tracer: head travels from the muzzle to the hit point, the streak follows it
            float head, tail;
            TracerMotion::span(f.age, f.speed, f.a, tracerLength, head, tail);
            if (head - tail < 0.05f) continue;
            const V3 hp = f.p + f.v * head;
            // thickness (owner 14e: thinner, finer): a minimum angular size of ~1.2 px at 1080p (sniper 1 px, never
            // below one pixel) so it still reads at RTS distance; 2 / 1.5 cm up close
            const float dEye = length(hp - eye_), px = pxAngle_ * (f.b > 1.5f ? 1.0f : 1.2f);
            const float thick = std::max(f.b > 1.5f ? 0.015f : 0.02f, dEye * px * tracerWidth);
            float q[4];
            const V3 d = f.v;   // unit direction; model +Y -> d
            if (d.y < -0.9999f) { q[0] = 1; q[1] = q[2] = 0; q[3] = 0; }
            else {
                q[0] = d.z; q[1] = 0.f; q[2] = -d.x; q[3] = 1.f + d.y;   // cross(Y, d), 1 + dot(Y, d)
                const float l = std::sqrt(q[0] * q[0] + q[2] * q[2] + q[3] * q[3]);
                for (float& c : q) c /= l;
            }
            addGlow(streak, hp, q, thick / kStreakVoxel, (head - tail) / kStreakLength);
            continue;
        }
        if (f.kind == 9) {   // flame voxel: hot core -> flame (emissive, growing) -> small soot speck
            const float a = f.age / f.life;
            const int* FM = lib_.flameModels;
            if (a > 0.82f) { if (FM[2] >= 0) addModel(FM[2], f.p, f.q); continue; }
            const float sc = (1.4f + 4.2f * a) * f.b;
            if (FM[a < 0.22f ? 0 : 1] >= 0) addGlow(FM[a < 0.22f ? 0 : 1], f.p, f.q, sc, sc);
            continue;
        }
        if (f.kind == 5) {   // muzzle flash sequence: frame by age (1/60 s each)
            const int fr = std::clamp((int)(f.age * 60.f - 0.01f), 0, 2);
            model = lib_.fxModels[(f.b > 0.5f ? MilitaryLibrary::FX_FLASH_M0 : MilitaryLibrary::FX_FLASH_R0) + fr];
        }
        if (f.glow > 0.f) {   // emissive flash: at least ~3 px across, at most 4x its modelled size
            const float sc = std::clamp(length(f.p - eye_) * 0.0026f * flashScale / f.glow, 1.f, 4.f);
            addGlow(model, f.p, f.q, sc, sc);
            continue;
        }
        addModel(model, f.p, f.q);
    }
    st_.fx = (uint32_t)fx_.size();
}

// finalize: parts sorted by mesh (one instanced draw per mesh), then CPU instances by mesh, canopies, vehicles, markers
void MilitaryRenderer::endFrame() {
    atts_.clear();
    draws_.clear();
    markerDraws_.clear();
    for (size_t m = 0; m < attBuckets_.size(); ++m) {
        auto& b = attBuckets_[m];
        if (b.empty()) continue;
        size_t n = std::min(b.size(), (size_t)kMaxAtts - atts_.size());
        if (!n) break;
        draws_.push_back({&meshes_[m], (uint32_t)atts_.size(), (uint32_t)n});
        st_.tris += (uint64_t)meshTris_[m] * n;
        atts_.insert(atts_.end(), b.begin(), b.begin() + (long)n);
    }
    cpuInst_.clear();
    const uint32_t base = (uint32_t)atts_.size();
    // CPU instances share one kMaxCpuInst region (GPU buffer and transfer buffer): canopies and vehicles are reserved
    // first (whole draws), the buckets get the rest. Never exceed it (an overflow writes past the mapped transfer
    // buffer and uploads past the instance buffer).
    if (vehInst_.size() + canopyInst_.size() > (size_t)kMaxCpuInst) { vehDraws_.clear(); vehInst_.clear(); }
    if (canopyInst_.size() > (size_t)kMaxCpuInst) { canopyDraws_.clear(); canopyInst_.clear(); }
    const size_t reserved = vehInst_.size() + canopyInst_.size();
    for (size_t m = 0; m < instBuckets_.size(); ++m) {
        auto& b = instBuckets_[m];
        if (b.empty()) continue;
        size_t n = std::min(b.size(), (size_t)kMaxCpuInst - reserved - cpuInst_.size());
        if (!n) break;
        draws_.push_back({&meshes_[m], base + (uint32_t)cpuInst_.size(), (uint32_t)n});
        st_.tris += (uint64_t)meshTris_[m] * n;
        cpuInst_.insert(cpuInst_.end(), b.begin(), b.begin() + (long)n);
    }
    for (auto d : canopyDraws_) { d.first += base + (uint32_t)cpuInst_.size(); draws_.push_back(d); }
    cpuInst_.insert(cpuInst_.end(), canopyInst_.begin(), canopyInst_.end());
    for (auto& d : vehDraws_) d.first += base + (uint32_t)cpuInst_.size();
    cpuInst_.insert(cpuInst_.end(), vehInst_.begin(), vehInst_.end());
    for (size_t m = 0; m < markerBuckets_.size(); ++m) {   // markers: scene pass only (no shadow)
        auto& b = markerBuckets_[m];
        if (b.empty()) continue;
        size_t n = std::min(b.size(), (size_t)kMaxCpuInst - cpuInst_.size());
        if (!n) break;
        markerDraws_.push_back({&meshes_[m], base + (uint32_t)cpuInst_.size(), (uint32_t)n});
        cpuInst_.insert(cpuInst_.end(), b.begin(), b.begin() + (long)n);
    }
    placeholderChars_ = lib_.placeholder ? std::min<uint32_t>((uint32_t)charsU_.size(), kMaxPlaceholderChars) : 0u;
    st_.visible = (uint32_t)charsU_.size();
    st_.instances = (uint32_t)(atts_.size() + cpuInst_.size());
    st_.draws = (uint32_t)(draws_.size() + vehDraws_.size() + markerDraws_.size()) + (placeholderChars_ ? 1u : 0u);
    st_.upload = charsU_.size() * sizeof(CharU) + atts_.size() * sizeof(AttU) + cpuInst_.size() * sizeof(Inst);
}

void MilitaryRenderer::injectLights(std::vector<PointLight>& lights) const {
    // muzzle flash lights (1-2 frames), nearest to the camera first, at most kMaxFlashLights
    std::vector<const Flash*> fl;
    for (const Flash& f : flashes_) fl.push_back(&f);
    std::sort(fl.begin(), fl.end(), [&](const Flash* a, const Flash* b) { return length(a->p - eye_) < length(b->p - eye_); });
    for (size_t k = 0; k < fl.size() && k < kMaxFlashLights; ++k) {
        if (lights.size() >= (size_t)kMaxLights) lights.pop_back();
        // negative radius = sharp muzzle light (inverse-square core, Lambert, never merged; lighting.glsl pointLights)
        const float fade = std::clamp(fl[k]->life * 60.f / 1.5f, 0.3f, 1.f);
        lights.insert(lights.begin(), PointLight{fl[k]->p.x, fl[k]->p.y, fl[k]->p.z, -fl[k]->radius, 1.f, 0.74f, 0.42f, fl[k]->intensity * fade});
    }
}

void MilitaryRenderer::prepare(SDL_GPUCommandBuffer* cmd) {
    if (!gpu_) return;
    const uint32_t cb = (uint32_t)(charsU_.size() * sizeof(CharU)), ab = (uint32_t)(atts_.size() * sizeof(AttU)),
                   ib = (uint32_t)(cpuInst_.size() * sizeof(Inst));
    if (cb + ab + ib == 0) return;
    uint8_t* dst = (uint8_t*)SDL_MapGPUTransferBuffer(gpu_->device(), tb_, true);
    if (cb) std::memcpy(dst, charsU_.data(), cb);
    if (ab) std::memcpy(dst + cb, atts_.data(), ab);
    if (ib) std::memcpy(dst + cb + ab, cpuInst_.data(), ib);
    SDL_UnmapGPUTransferBuffer(gpu_->device(), tb_);
    SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd);
    if (cb) { SDL_GPUTransferBufferLocation s{tb_, 0}; SDL_GPUBufferRegion r{charBuf_, 0, cb}; SDL_UploadToGPUBuffer(cp, &s, &r, true); }
    if (ab) { SDL_GPUTransferBufferLocation s{tb_, cb}; SDL_GPUBufferRegion r{attBuf_, 0, ab}; SDL_UploadToGPUBuffer(cp, &s, &r, true); }
    if (ib) {
        SDL_GPUTransferBufferLocation s{tb_, cb + ab};
        SDL_GPUBufferRegion r{insts_, (uint32_t)(atts_.size() * sizeof(Inst)), ib};
        SDL_UploadToGPUBuffer(cp, &s, &r, true);
    }
    SDL_EndGPUCopyPass(cp);
    if (!charsU_.empty()) {
        struct { uint32_t cfg[4]; float params[4]; } u{{(uint32_t)charsU_.size(), placeholderChars_, 0, 0}, {bodyVoxel_, 0, 0, 0}};
        dispatch(Dispatch{cmd, pPose_, {charBuf_}, {joints_, segs_}, &u, sizeof(u)}, ((uint32_t)charsU_.size() + 63) / 64);
        if (!atts_.empty()) {
            u.cfg[0] = (uint32_t)atts_.size();
            dispatch(Dispatch{cmd, pAttach_, {attBuf_, joints_}, {insts_}, &u, sizeof(u)}, ((uint32_t)atts_.size() + 63) / 64);
        }
    }
}

void MilitaryRenderer::draw(SDL_GPURenderPass* pass, SDL_GPUCommandBuffer* cmd, SDL_GPUBuffer* decals, SDL_GPUBuffer* shadow, SDL_GPUBuffer* corpseH) {
    if (!gpu_) return;
    if (placeholderChars_) {
        chars_->setShadowField(shadow);
        chars_->drawExternal(cmd, pass, *sim_, segs_, placeholderChars_ * 10);
    }
    city_->drawExternal(pass, cmd, mats_, insts_, decals, shadow, corpseH, draws_);
    city_->drawExternal(pass, cmd, city_->materials(), insts_, decals, shadow, corpseH, vehDraws_);
    if (!markerDraws_.empty()) city_->drawExternal(pass, cmd, mats_, insts_, decals, shadow, corpseH, markerDraws_);
}

void MilitaryRenderer::drawShadow(SDL_GPURenderPass* pass, SDL_GPUCommandBuffer* cmd) {
    if (!gpu_) return;
    if (placeholderChars_) chars_->drawExternal(cmd, pass, *sim_, segs_, placeholderChars_ * 10, true);
    city_->drawExternalShadow(pass, cmd, insts_, draws_);
    city_->drawExternalShadow(pass, cmd, insts_, vehDraws_);
}

} // namespace ttz
