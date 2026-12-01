// [GIANT ASSETS] Irradiated giant zombies, D side: the converted models (assets/military/giants.ttzm: props giant_tN and
// giant_tN_damaged, one model per part, uranium sacs included) posed by the baked clips (giants_anims.bin, 30 Hz local
// part transforms from tools/giant_lab/giant_scene.js), drawn with the renderer's rigid-part instances like the Humvee;
// clip info (footfalls / impacts) and part / sac sockets for gameplay and FX; TEST HOOK script verb `giantshow` + metrics.
// Contract: src/game/Giants.h. Converter: tools/convert_military.mjs bakeGiants. Approved look: docs/GIANTS_APPROVED.md.
#include "app/App.h"
#include "core/Vfs.h"
#include "city/Json.h"
#include "game/GameScript.h"
#include "game/GameWorld.h"
#include "game/Giants.h"
#include "game/NavGrid.h"
#include "lab/MilitaryRenderer.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace ttz::game {
namespace {
constexpr float kPi = 3.14159265f;

// ---- quaternions (x, y, z, w)
struct Q { float x = 0, y = 0, z = 0, w = 1; };
Q qmul(Q a, Q b) { return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                           a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z}; }
Q qaxis(float ax, float ay, float az, float ang) { const float s = std::sin(0.5f * ang); return {ax * s, ay * s, az * s, std::cos(0.5f * ang)}; }
V3 qrot(Q q, V3 v) {
    const V3 u{q.x, q.y, q.z};
    const V3 t{2.f * (u.y * v.z - u.z * v.y), 2.f * (u.z * v.x - u.x * v.z), 2.f * (u.x * v.y - u.y * v.x)};
    return {v.x + q.w * t.x + (u.y * t.z - u.z * t.y), v.y + q.w * t.y + (u.z * t.x - u.x * t.z), v.z + q.w * t.z + (u.x * t.y - u.y * t.x)};
}
Q qnlerp(Q a, Q b, float k) {
    if (a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0.f) b = {-b.x, -b.y, -b.z, -b.w};
    Q r{a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k, a.z + (b.z - a.z) * k, a.w + (b.w - a.w) * k};
    const float l = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z + r.w * r.w);
    if (l > 1e-8f) { r.x /= l; r.y /= l; r.z /= l; r.w /= l; }
    return r;
}
struct Xf { Q q; V3 t; };   // rotation, then translation: p' = q p + t
Xf compose(const Xf& a, const Xf& b) { return {qmul(a.q, b.q), a.t + qrot(a.q, b.t)}; }

// ---- data (giants.json + giants_anims.bin)
struct GPart { std::string name; int parent = -1; V3 pivot; int sac = -1; int anim = -1; int model = -1, damagedModel = -1; };
struct GClipData { GiantClipInfo info; int frames = 0; size_t offset = 0; int stride = 0; };
struct GDrip { int sac = -1; int part = -1; V3 at; float r = 0.f; };
struct GTier {
    bool ok = false;
    std::string name, prop, damagedProp;
    float height = 0.f, S = 0.f;
    int sacCount = 0;
    std::vector<GPart> parts;
    std::vector<int> animParts;   // part index per frame slot
    std::vector<GDrip> drips;
    GClipData clips[(int)GiantClip::Count];
};
struct GData {
    bool loaded = false, ok = false;
    GTier tiers[3];
    std::vector<float> F;
    bool resolved = false;   // part models (renderer props)
    int drawnParts = 0;      // last frame (debug)
};
GData g_giants;

std::string dataPathG(const std::string& rel) {   // cwd, next to the executable, then the source tree (like the renderer)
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
V3 v3(const json::Value& a) { return {(float)a[0].n(), (float)a[1].n(), (float)a[2].n()}; }
const char* kClipNames[(int)GiantClip::Count] = {"idle", "walk", "attack", "death"};

const GData& giants() {
    GData& G = g_giants;
    if (G.loaded) return G;
    G.loaded = true;
    size_t n = 0;
    const std::string jp = dataPathG("assets/military/giants.json");
    void* d = vfs::loadSdl(jp.c_str(), &n);
    if (!d) { SDL_Log("giants: %s missing (giants not drawn)", jp.c_str()); return G; }
    std::string text((const char*)d, n);
    SDL_free(d);
    json::Value j;
    if (!json::Parser(text).parse(j)) { SDL_Log("giants: giants.json parse error"); return G; }
    const json::Value& gj = j["giants"];
    const std::string bp = dataPathG("assets/military/" + (gj["anims"].str.empty() ? std::string("giants_anims.bin") : gj["anims"].str));
    void* b = vfs::loadSdl(bp.c_str(), &n);
    if (!b || n < 32) { SDL_Log("giants: %s missing", bp.c_str()); if (b) SDL_free(b); return G; }
    const uint32_t* w = (const uint32_t*)b;
    const size_t off = (size_t)gj["dataOffsetBytes"].n(32);
    if (w[0] != 0x415A5454u || off >= n) { SDL_Log("giants: %s: bad header", bp.c_str()); SDL_free(b); return G; }
    G.F.assign((const float*)((const uint8_t*)b + off), (const float*)((const uint8_t*)b + off) + (n - off) / 4);
    SDL_free(b);
    for (const json::Value& tj : gj["tiers"].arr) {
        const int ti = tj["tier"].i(0) - 1;
        if (ti < 0 || ti > 2) continue;
        GTier& T = G.tiers[ti];
        T.name = tj["name"].str; T.prop = tj["prop"].str; T.damagedProp = tj["damagedProp"].str;
        T.height = tj["height"].f(); T.S = tj["S"].f(); T.sacCount = tj["sacCount"].i();
        for (const json::Value& pj : tj["parts"].arr) {
            GPart p;
            p.name = pj["name"].str; p.pivot = v3(pj["pivot"]); p.sac = pj["sac"].i(-1); p.anim = pj["anim"].i(-1);
            T.parts.push_back(p);
        }
        for (size_t i = 0; i < T.parts.size(); ++i) {
            const std::string& par = tj["parts"][i]["parent"].str;
            for (size_t k = 0; k < T.parts.size(); ++k) if (T.parts[k].name == par) T.parts[i].parent = (int)k;
        }
        for (const json::Value& an : tj["animParts"].arr)
            for (size_t k = 0; k < T.parts.size(); ++k) if (T.parts[k].name == an.str) { T.animParts.push_back((int)k); break; }
        for (const json::Value& dj : tj["drips"].arr) {
            GDrip dr; dr.sac = dj["sac"].i(-1); dr.at = v3(dj["at"]); dr.r = dj["r"].f();
            for (size_t k = 0; k < T.parts.size(); ++k) if (T.parts[k].name == dj["part"].str) dr.part = (int)k;
            T.drips.push_back(dr);
        }
        bool clipsOk = true;
        for (int c = 0; c < (int)GiantClip::Count; ++c) {
            const json::Value& cj = tj["clips"][kClipNames[c]];
            GClipData& C = T.clips[c];
            C.info.length = cj["length"].f(); C.info.loop = cj["loop"].b; C.info.speed = cj["speed"].f();
            C.frames = cj["frames"].i(); C.offset = (size_t)cj["offset"].n(); C.stride = cj["stride"].i();
            for (const json::Value& f : cj["footfalls"].arr) C.info.footfalls.push_back(f.f());
            for (const json::Value& f : cj["footfallParts"].arr) C.info.footfallParts.push_back(f.str);
            for (const json::Value& e : cj["impacts"].arr) {
                C.info.impacts.push_back(e["t"].f()); C.info.impactKinds.push_back(e["kind"].str);
                C.info.impactAt.push_back(e.has("at") ? v3(e["at"]) : V3{}); C.info.impactRadius.push_back(e["r"].f());
            }
            if (C.frames < 2 || C.stride != 7 * (1 + (int)T.animParts.size()) || C.offset + (size_t)C.frames * C.stride > G.F.size() || C.info.length <= 0.f) clipsOk = false;
        }
        T.ok = clipsOk && !T.parts.empty() && T.animParts.size() == (size_t)std::count_if(T.parts.begin(), T.parts.end(), [](const GPart& p) { return p.sac < 0; });
        if (!T.ok) SDL_Log("giants: tier %d (%s): bad clip / part data", ti + 1, T.name.c_str());
    }
    G.ok = G.tiers[0].ok || G.tiers[1].ok || G.tiers[2].ok;
    SDL_Log("giants: %s: %s %zu / %s %zu / %s %zu parts, %zu anim floats", jp.c_str(), G.tiers[0].name.c_str(), G.tiers[0].parts.size(),
            G.tiers[1].name.c_str(), G.tiers[1].parts.size(), G.tiers[2].name.c_str(), G.tiers[2].parts.size(), G.F.size());
    return G;
}
const GTier* tierOf(GiantTier t) {
    const GData& G = giants();
    const int i = (int)t - 1;
    return i >= 0 && i < 3 && G.tiers[i].ok ? &G.tiers[i] : nullptr;
}

// model-space transform of every part (giant root at the origin, facing +Z) at clip time t
void poseParts(const GTier& T, GiantClip clip, float t, std::vector<Xf>& W) {
    const GData& G = g_giants;
    const GClipData& C = T.clips[std::min((int)clip, (int)GiantClip::Count - 1)];
    float u = t;
    if (C.info.loop) { u = std::fmod(t, C.info.length); if (u < 0.f) u += C.info.length; }
    else u = std::clamp(t, 0.f, C.info.length);
    const float fpos = u / C.info.length * (float)(C.frames - 1);
    const int f0 = std::clamp((int)std::floor(fpos), 0, C.frames - 1), f1 = std::min(f0 + 1, C.frames - 1);
    const float k = std::clamp(fpos - (float)f0, 0.f, 1.f);
    const float* A = G.F.data() + C.offset + (size_t)f0 * C.stride;
    const float* B = G.F.data() + C.offset + (size_t)f1 * C.stride;
    auto xf = [&](int slot) {
        const float *a = A + slot * 7, *b = B + slot * 7;
        Xf x;
        x.q = qnlerp({a[0], a[1], a[2], a[3]}, {b[0], b[1], b[2], b[3]}, k);
        x.t = {a[4] + (b[4] - a[4]) * k, a[5] + (b[5] - a[5]) * k, a[6] + (b[6] - a[6]) * k};
        return x;
    };
    const Xf root = xf(0);
    W.assign(T.parts.size(), Xf{});
    std::vector<char> done(T.parts.size(), 0);
    std::vector<int> local(T.parts.size(), -1);
    for (size_t s = 0; s < T.animParts.size(); ++s) local[(size_t)T.animParts[s]] = (int)s;
    // parents first (the converter writes them first; resolved recursively anyway)
    auto solve = [&](auto&& self, int i) -> void {
        if (done[(size_t)i]) return;
        const GPart& p = T.parts[(size_t)i];
        Xf parent = root;
        if (p.parent >= 0) { self(self, p.parent); parent = W[(size_t)p.parent]; }
        Xf L;
        if (local[(size_t)i] >= 0) L = xf(1 + local[(size_t)i]);
        else L.t = p.parent >= 0 ? p.pivot - T.parts[(size_t)p.parent].pivot : p.pivot;   // sacs: rigid on the host
        W[(size_t)i] = compose(parent, L);
        done[(size_t)i] = 1;
    };
    for (size_t i = 0; i < T.parts.size(); ++i) solve(solve, (int)i);
}

void resolveModels(MilitaryRenderer& mil) {
    GData& G = g_giants;
    if (G.resolved) return;
    G.resolved = true;
    giants();
    const MilitaryLibrary& lib = mil.library();
    for (GTier& T : G.tiers) {
        if (!T.ok) continue;
        int found = 0, dfound = 0;
        for (int v = 0; v < 2; ++v) {
            const int prop = mil.findProp((v ? T.damagedProp : T.prop).c_str());
            if (prop < 0) continue;
            const std::string pre = (v ? T.damagedProp : T.prop) + "/";
            for (const auto& [m, pv] : lib.props[(size_t)prop].parts) {
                (void)pv;
                if (m < 0 || m >= (int)lib.models.size()) continue;
                const std::string& mn = lib.models[(size_t)m].name;
                if (mn.compare(0, pre.size(), pre) != 0) continue;
                const std::string pn = mn.substr(pre.size());
                for (GPart& p : T.parts) if (p.name == pn) { if (v) { p.damagedModel = m; ++dfound; } else { p.model = m; ++found; } }
            }
        }
        SDL_Log("giants: %s: %d / %zu part models, %d damaged", T.name.c_str(), found, T.parts.size(), dfound);
    }
}

void putModel(MilitaryRenderer& mil, int model, V3 p, Q q) {
    MilitaryRenderer::Inst gi{};
    gi.pos[0] = p.x; gi.pos[1] = p.y; gi.pos[2] = p.z; gi.pos[3] = 2.f;
    gi.quat[0] = q.x; gi.quat[1] = q.y; gi.quat[2] = q.z; gi.quat[3] = q.w;
    gi.paint[0] = 1.f; gi.paint[1] = 1.f; gi.paint[2] = 0.f; gi.paint[3] = -1e4f;
    mil.addInstance(model, gi);
}

std::vector<GiantPose> g_show;   // TEST HOOK (`giantshow`): static poses, drawn even if gameplay refills GiantFx::poses
float fa(const std::vector<std::string>& a, size_t k, float def = 0.f) { return k < a.size() ? (float)std::atof(a[k].c_str()) : def; }
bool clipOf(const std::string& s, GiantClip& c) {
    for (int i = 0; i < (int)GiantClip::Count; ++i) if (s == kClipNames[i]) { c = (GiantClip)i; return true; }
    if (s == "slam" || s == "stomp") { c = GiantClip::Attack; return true; }
    if (!s.empty() && s[0] >= '0' && s[0] <= '3' && s.size() == 1) { c = (GiantClip)(s[0] - '0'); return true; }
    return false;
}
bool tierOfArg(const std::string& s, GiantTier& t) {
    const int i = std::atoi(s.c_str());
    if (i >= 1 && i <= 3) { t = (GiantTier)i; return true; }
    if (s == "hulk") { t = GiantTier::Hulk; return true; }
    if (s == "behemoth") { t = GiantTier::Behemoth; return true; }
    if (s == "colossus") { t = GiantTier::Colossus; return true; }
    return false;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------- API
const GiantClipInfo* giantClipInfo(GiantTier tier, GiantClip clip) {
    const GTier* T = tierOf(tier);
    if (!T || (int)clip >= (int)GiantClip::Count) return nullptr;
    return &T->clips[(int)clip].info;
}
int giantSacCount(GiantTier tier) { const GTier* T = tierOf(tier); return T ? T->sacCount : 0; }
float giantHeight(GiantTier tier) { const GTier* T = tierOf(tier); return T ? T->height : 0.f; }

bool giantSocketWorld(const GiantPose& pose, const char* name, V3& out) {
    const GTier* T = tierOf(pose.tier);
    if (!T || !name) return false;
    int part = -1; V3 at{};
    if (std::strncmp(name, "drip", 4) == 0) {
        const int k = std::atoi(name + 4);
        for (const GDrip& d : T->drips) if (d.sac == k) { part = d.part; at = d.at; }
    } else {
        for (size_t i = 0; i < T->parts.size(); ++i) if (T->parts[i].name == name) part = (int)i;
    }
    if (part < 0) return false;
    std::vector<Xf> W;
    poseParts(*T, pose.clip, pose.t, W);
    const V3 m = W[(size_t)part].t + qrot(W[(size_t)part].q, at);
    out = pose.pos + qrot(qaxis(0, 1, 0, pose.yaw), m);
    return true;
}

void drawGiants(MilitaryRenderer& mil, const GiantFx& fx, float alpha) {
    (void)alpha;   // poses come per tick (sampled at pose.t)
    resolveModels(mil);
    if (!g_giants.ok) return;
    std::vector<Xf> W;
    int drawn = 0;
    auto drawOne = [&](const GiantPose& p) {
        if (!p.visible) return;
        const GTier* T = tierOf(p.tier);
        if (!T) return;
        poseParts(*T, p.clip, p.t, W);
        const Q qy = qaxis(0, 1, 0, p.yaw);
        const bool damaged = p.damage >= 0.5f;
        for (size_t i = 0; i < T->parts.size(); ++i) {
            const GPart& gp = T->parts[i];
            if (gp.sac >= 0 && (gp.sac >= 32 || !((p.sacsAlive >> gp.sac) & 1u))) continue;   // burst sacs are gone
            const int model = gp.sac < 0 && damaged && gp.damagedModel >= 0 ? gp.damagedModel : gp.model;
            if (model < 0) continue;
            putModel(mil, model, p.pos + qrot(qy, W[i].t), qmul(qy, W[i].q));
            ++drawn;
        }
    };
    for (const GiantPose& p : fx.poses) drawOne(p);
    for (const GiantPose& p : g_show) {
        bool dup = false;
        for (const GiantPose& q : fx.poses) dup = dup || q.id == p.id;
        if (!dup) drawOne(p);
    }
    g_giants.drawnParts = drawn;
}

// ------------------------------------------------------------------------------------------------- TEST HOOK verbs
// giantshow TIER X Z YAW_DEG CLIP T [SACMASK] [DAMAGE]   a static giant pose (TIER 1..3 | hulk | behemoth | colossus; CLIP
//                                                        idle | walk | attack | death | 0..3; T seconds into the clip;
//                                                        SACMASK = sacsAlive (decimal, or 0x.. hex; default all); DAMAGE 0..1)
// giantshow clear                                        removes them
bool giantVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    if (L.verb == "giantview") {   // TEST HOOK (review shots of 5..21 m giants down a street):
        //   giantview free|rts                  free: close / low views allowed (min distance 3 m, min pitch 0.1 rad) and the
        //                                      RTS camera's facade avoidance off; rts: back to the game's rig limits
        //   giantview X Y Z YAW PITCH DIST      camera pivot at height Y (the `camera` verb pivots on the ground)
        AppState* app = w.app();
        const std::vector<std::string>& a = L.args;
        if (!app || a.empty()) { err = "giantview free|rts | giantview X Y Z YAW PITCH DIST"; return true; }
        static float rig[3] = {-1.f, 0.f, 0.f};
        if (a[0] == "free" || a[0] == "rts") {
            CameraSettings& c = app->camera.settings;
            if (rig[0] < 0.f) { rig[0] = c.minDistance; rig[1] = c.minPitch; rig[2] = c.maxPitch; }
            const bool fr = a[0] == "free";
            c.minDistance = fr ? 3.f : rig[0]; c.minPitch = fr ? 0.1f : rig[1]; c.maxPitch = fr ? 1.45f : rig[2];
            app->debugCam = fr;
            return true;
        }
        if (a.size() < 6) { err = "giantview X Y Z YAW PITCH DIST"; return true; }
        app->camera.setImmediate({fa(a, 0), fa(a, 1), fa(a, 2)}, fa(a, 3), fa(a, 4), fa(a, 5));
        return true;
    }
    if (L.verb != "giantshow") return false;
    const std::vector<std::string>& a = L.args;
    if (!a.empty() && a[0] == "clear") {
        auto& P = w.giantFx().poses;
        P.erase(std::remove_if(P.begin(), P.end(), [](const GiantPose& p) { return p.id >= 0x7000u && p.id < 0x8000u; }), P.end());
        g_show.clear();
        return true;
    }
    GiantPose p;
    GiantClip c = GiantClip::Idle;
    if (a.size() < 6 || !tierOfArg(a[0], p.tier) || !clipOf(a[4], c)) { err = "giantshow TIER X Z YAW_DEG CLIP T [SACMASK] [DAMAGE] | giantshow clear"; return true; }
    if (!tierOf(p.tier)) { err = "giantshow: no giant assets (assets/military/giants.*)"; return true; }
    const float x = fa(a, 1), z = fa(a, 2);
    const NavGrid* nav = w.context().nav;
    p.pos = {x, nav && nav->ready() ? nav->surface(x, z) : 0.f, z};
    p.yaw = fa(a, 3) * kPi / 180.f;
    p.clip = c;
    p.t = fa(a, 5);
    if (a.size() > 6) p.sacsAlive = (uint32_t)std::strtoul(a[6].c_str(), nullptr, 0);
    p.damage = std::clamp(fa(a, 7), 0.f, 1.f);
    p.id = 0x7000u + (uint32_t)g_show.size();
    g_show.push_back(p);
    w.giantFx().poses.push_back(p);
    return true;
}

// metrics: giant_parts TIER (parts incl. sacs), giant_sacs TIER, giant_height TIER, giant_clip_len TIER CLIP,
//          giant_clip_loop TIER CLIP, giant_footfalls TIER CLIP (count), giant_footfall TIER CLIP K (time),
//          giant_impacts TIER CLIP (count), giant_impact TIER CLIP K (time),
//          giant_socket TIER CLIP T NAME x|y|z (model space: giant at the origin facing +Z), giant_shown (giantshow poses)
bool giantMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) {
    (void)w;
    if (m.rfind("giant_", 0) != 0) return false;
    if (m == "giant_shown") { out = (double)g_show.size(); return true; }
    GiantTier t = GiantTier::Hulk;
    if (k >= a.size() || !tierOfArg(a[k], t)) { err = m + ": TIER (1..3) expected"; return true; }
    ++k;
    const GTier* T = tierOf(t);
    if (!T) { err = m + ": no giant assets"; return true; }
    if (m == "giant_parts") { out = (double)T->parts.size(); return true; }
    if (m == "giant_sacs") { out = T->sacCount; return true; }
    if (m == "giant_height") { out = T->height; return true; }
    GiantClip c = GiantClip::Idle;
    if (k >= a.size() || !clipOf(a[k], c)) { err = m + ": CLIP expected"; return true; }
    ++k;
    const GiantClipInfo& I = T->clips[(int)c].info;
    if (m == "giant_clip_len") { out = I.length; return true; }
    if (m == "giant_clip_loop") { out = I.loop ? 1 : 0; return true; }
    if (m == "giant_footfalls") { out = (double)I.footfalls.size(); return true; }
    if (m == "giant_impacts") { out = (double)I.impacts.size(); return true; }
    if (m == "giant_footfall" || m == "giant_impact") {
        const int i = k < a.size() ? std::atoi(a[k++].c_str()) : -1;
        const std::vector<float>& v = m == "giant_footfall" ? I.footfalls : I.impacts;
        if (i < 0 || i >= (int)v.size()) { err = m + ": index out of range"; return true; }
        out = v[(size_t)i];
        return true;
    }
    if (m == "giant_socket") {
        if (k + 2 >= a.size()) { err = "giant_socket TIER CLIP T NAME x|y|z"; return true; }
        GiantPose p; p.tier = t; p.clip = c; p.t = (float)std::atof(a[k].c_str()); p.pos = {0, 0, 0}; p.yaw = 0.f;
        const std::string name = a[k + 1], ax = a[k + 2];
        k += 3;
        V3 o;
        if (!giantSocketWorld(p, name.c_str(), o)) { err = "giant_socket: unknown part / sac " + name; return true; }
        out = ax == "x" ? o.x : ax == "y" ? o.y : o.z;
        return true;
    }
    err = "unknown giant metric " + m;
    return true;
}

} // namespace ttz::game
