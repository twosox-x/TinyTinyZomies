// B2 interface (part of GameUI): wall tool input + preview, territory overlay (subtle perimeter outline, region
// labels, breach markers, damaged-wall bars), HUD territory readout, build-bar wall buttons. See GameUI.h.
#include "game/GameUI.h"

#include "app/App.h"
#include "game/Config.h"
#include "game/Economy.h"
#include "game/EngineerAI.h"
#include "game/Fortify.h"
#include "game/HudStyle.h"
#include "game/NavGrid.h"
#include "game/Territory.h"
#include "game/Walls.h"
#include "imgui.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <unordered_map>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace ttz::game {

namespace {
// placement refusal reasons (Walls / EngineerAI wording) as short player text
const char* nice(const char* why) {
    static const char* const map[][2] = {
        {"outside engineer range", "Engineers too far away"},
        {"outside the simulated area", "Outside the play area"},
        {"segment too short (min 0.5 m)", "Too short"},
        {"kerb or step too high", "Kerb or step too high"},
        {"a vehicle is in the way (engineers can clear it)", "A car is in the way: clear it first"},
        {"a supply container is in the way", "A supply container is in the way"},
        {"a wall is already there", "A wall is already there"},
        {"joint angle too sharp", "Angle too sharp"},
        {"overlaps a wall", "Overlaps a wall"},
        {"overlaps a wall joint", "Overlaps a wall"},
        {"overlaps itself", "Overlaps itself"},
        {"no access to this roof", "No access to this roof"},
        {"must be inside controlled territory", "Must be inside your territory"},
        {"empty", "Click to start"},
    };
    if (!why || !*why) return "Can't build here";
    for (const auto& m : map) if (!std::strcmp(why, m[0])) return m[1];
    static std::string buf;
    buf = why;
    if (buf[0] >= 'a' && buf[0] <= 'z') buf[0] = (char)(buf[0] - 'a' + 'A');
    return buf.c_str();
}
const ImU32 kSand = IM_COL32(232, 224, 190, 255), kDim = IM_COL32(170, 166, 140, 255), kAmber = IM_COL32(232, 178, 64, 255), kShadow = IM_COL32(0, 0, 0, 150);
const ImU32& kOk = hs::kOk;    // status colours follow the colour-blind setting (HudStyle)
const ImU32& kBad = hs::kBad;

bool proj(const AppState& app, V3 p, ImVec2& out) {
    float x, y;
    if (!GameUI::worldToScreen(app, p, x, y)) return false;
    out = ImVec2(x, y);
    return true;
}
float groundY(const GameContext& ctx, float x, float z) { return ctx.nav && ctx.nav->ready() ? ctx.nav->surface(x, z) : 0.f; }
ImU32 alpha(ImU32 c, float a) { return (c & 0x00FFFFFFu) | ((ImU32)(std::clamp(a, 0.f, 1.f) * 255.f) << 24); }
ImU32 stateColor(RegionState s) {
    return s == RegionState::Controlled ? hs::kOk : s == RegionState::Threatened ? hs::kBad : s == RegionState::Uncleared ? hs::kWarn : hs::kDim;
}

// R19 #13 zone outline: cell-boundary loops of a region (region on the left) -> Douglas-Peucker (staircases become
// straight / diagonal runs) -> Chaikin x2 (rounded corners) -> densified to <= 1.5 m (per-point occlusion test).
using P2 = std::pair<float, float>;
float segDist(const P2& p, const P2& a, const P2& b) {
    const float vx = b.first - a.first, vz = b.second - a.second, l2 = vx * vx + vz * vz;
    float t = l2 > 1e-9f ? ((p.first - a.first) * vx + (p.second - a.second) * vz) / l2 : 0.f;
    t = std::clamp(t, 0.f, 1.f);
    return std::hypot(p.first - a.first - vx * t, p.second - a.second - vz * t);
}
void dpRun(const std::vector<P2>& p, size_t a, size_t b, float eps, std::vector<char>& keep) {   // b may exceed n (wraps)
    const size_t n = p.size();
    float best = -1.f; size_t bi = a;
    for (size_t k = a + 1; k < b; ++k) { const float d = segDist(p[k % n], p[a % n], p[b % n]); if (d > best) { best = d; bi = k; } }
    if (best <= eps) return;
    keep[bi % n] = 1;
    dpRun(p, a, bi, eps, keep);
    dpRun(p, bi, b, eps, keep);
}
std::vector<P2> dpClosed(const std::vector<P2>& p, float eps) {
    const size_t n = p.size();
    if (n < 4) return p;
    size_t far = 0; float fd = -1.f;
    for (size_t k = 1; k < n; ++k) { const float d = std::hypot(p[k].first - p[0].first, p[k].second - p[0].second); if (d > fd) { fd = d; far = k; } }
    std::vector<char> keep(n, 0);
    keep[0] = keep[far] = 1;
    dpRun(p, 0, far, eps, keep);
    dpRun(p, far, n, eps, keep);
    std::vector<P2> o;
    for (size_t k = 0; k < n; ++k) if (keep[k]) o.push_back(p[k]);
    return o;
}
float loopArea(const std::vector<P2>& p) {
    float a = 0;
    for (size_t k = 0; k < p.size(); ++k) { const P2& u = p[k]; const P2& v = p[(k + 1) % p.size()]; a += u.first * v.second - v.first * u.second; }
    return 0.5f * a;
}
// ear clipping of a simple CCW polygon (x, z): triangle index triples
std::vector<int> earClip(const std::vector<P2>& p) {
    std::vector<int> idx(p.size()), tri;
    for (size_t k = 0; k < p.size(); ++k) idx[k] = (int)k;
    auto cross = [&](int a, int b, int c) { return (p[b].first - p[a].first) * (p[c].second - p[a].second) - (p[b].second - p[a].second) * (p[c].first - p[a].first); };
    int guard = 0;
    while (idx.size() > 3 && guard++ < 100000) {
        bool cut = false;
        const size_t n = idx.size();
        for (size_t k = 0; k < n; ++k) {
            const int a = idx[(k + n - 1) % n], b = idx[k], c = idx[(k + 1) % n];
            if (cross(a, b, c) <= 1e-6f) continue;   // reflex / degenerate
            bool inside = false;
            for (size_t m = 0; m < n && !inside; ++m) {
                const int q = idx[m];
                if (q == a || q == b || q == c) continue;
                inside = cross(a, b, q) >= 0 && cross(b, c, q) >= 0 && cross(c, a, q) >= 0;
            }
            if (inside) continue;
            tri.insert(tri.end(), {a, b, c});
            idx.erase(idx.begin() + (long)k);
            cut = true;
            break;
        }
        if (!cut) break;   // not simple (numerical): leave the rest unfilled
    }
    if (idx.size() == 3) tri.insert(tri.end(), {idx[0], idx[1], idx[2]});
    return tri;
}
const char* wallName(uint8_t type, bool gate) { return gate ? (type ? "Reinforced gate" : "Gate") : type ? "Wall 2.4 m" : "Wall 1.6 m"; }
bool ctrlHeld() { return (SDL_GetModState() & SDL_KMOD_CTRL) != 0; }
bool shiftHeld() { return (SDL_GetModState() & SDL_KMOD_SHIFT) != 0; }
constexpr float kPi = 3.14159265f;
} // namespace

void GameUI::forceWallPreview(const std::vector<V3>& pts, uint8_t type, bool gate) {
    setWallMode(type, gate);
    if (pts.empty()) return;
    wallPts_.assign(pts.begin(), pts.end() - 1);
    forced_ = true;
    forcedPos_ = pts.back();
}

void GameUI::confirmWall(const AppState& app, const GameContext& ctx, CommandQueue& out) {
    if (wallPts_.size() < 2 || !ctx.walls) { wallPts_.clear(); return; }
    const WallPlan plan = ctx.walls->plan(wallPts_, (WallType)wallType_, wallGate_, makeWallEnv(app, ctx));
    if (!plan.valid) { notify(nice(plan.reason), true, now_); return; }   // keep the points: fix / undo
    if (!ctx.economy->canAfford(plan.price)) { notify("Not enough funding", true, now_); return; }
    Command c;
    c.type = CommandType::BuildWall;
    c.path = wallPts_;
    c.wallType = wallType_;
    c.gate = wallGate_;
    out.push(c);
    wallPts_.clear();
}

// Direction snapping of a leg from -> to: Shift forces 15 deg steps; otherwise 0 / 45 / 90 deg snap magnetically within
// 4 deg. Angles are relative to the previous leg, else to the wall piece the leg starts on, else to the world axes.
// The length is kept (0.5 m steps once snapped).
V3 GameUI::angleSnap(const GameContext& ctx, V3 from, V3 to, bool force) const {
    const float dx = to.x - from.x, dz = to.z - from.z, L = std::hypot(dx, dz);
    if (L < 0.5f) return to;
    float ref = 0.f;
    if (wallPts_.size() >= 2) {
        const V3& a = wallPts_[wallPts_.size() - 2];
        ref = std::atan2(from.z - a.z, from.x - a.x);
    } else if (ctx.walls) {
        const Walls& W = *ctx.walls;
        const int p = W.nearestPiece(from.x, from.z, 0.6f);
        if (p >= 0) { const WallNode &a = W.nodes()[W.pieces()[(size_t)p].a], &b = W.nodes()[W.pieces()[(size_t)p].b]; ref = std::atan2(b.z - a.z, b.x - a.x); }
    }
    const float ang = std::atan2(dz, dx) - ref;
    const float step = force ? kPi / 12.f : kPi / 4.f;
    const float snapped = std::round(ang / step) * step;
    if (!force && std::fabs(snapped - ang) > 4.f * kPi / 180.f) return to;
    const float a = ref + snapped, l = std::max(Walls::kGrid, std::round(L / Walls::kGrid) * Walls::kGrid);
    return {from.x + std::cos(a) * l, to.y, from.z + std::sin(a) * l};
}

bool GameUI::wallEvent(AppState& app, const GameContext& ctx, const SDL_Event& e, CommandQueue& out) {
    if (!ctx.walls) return false;
    const Walls& W = *ctx.walls;
    auto snapAt = [&](float sx, float sy, V3& p) {
        V3 g;
        if (!pickGround(app, ctx, sx, sy, g)) return false;
        int node, piece;
        p = W.snap(g, nullptr, true, node, &piece);   // a click: existing joint, a point on a wall (T), or the 0.5 m grid
        if (node < 0 && piece < 0 && !wallPts_.empty()) p = angleSnap(ctx, wallPts_.back(), p, shiftHeld());
        p.y = groundY(ctx, p.x, p.z);
        return true;
    };
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN: {
        const SDL_Keycode k = e.key.key;
        if (k == SDLK_RETURN || k == SDLK_KP_ENTER) { confirmWall(app, ctx, out); return true; }
        if (k == SDLK_BACKSPACE) { if (!wallPts_.empty()) wallPts_.pop_back(); return true; }
        if (k == SDLK_ESCAPE) {
            if (!wallPts_.empty()) wallPts_.clear();
            else { tool_ = Tool::Select; forced_ = false; }
            return true;
        }
        return false;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        if (e.button.button != SDL_BUTTON_LEFT || (SDL_GetModState() & SDL_KMOD_ALT)) return false;
        forced_ = false;
        wallDragging_ = false;
        V3 p;
        if (!snapAt(e.button.x, e.button.y, p)) return true;
        wallDown_ = true;
        wallDownX_ = e.button.x; wallDownY_ = e.button.y;
        if (!wallPts_.empty()) {
            const V3& last = wallPts_.back();
            if (std::hypot(p.x - last.x, p.z - last.z) < 0.5f) { confirmWall(app, ctx, out); wallDown_ = false; return true; }   // double click
            const V3& first = wallPts_.front();
            if (wallPts_.size() >= 3 && std::hypot(p.x - first.x, p.z - first.z) < 0.5f) {   // closing the loop
                wallPts_.push_back(first);
                confirmWall(app, ctx, out);
                wallDown_ = false;
                return true;
            }
        }
        wallPts_.push_back(p);
        return true;
    }
    case SDL_EVENT_MOUSE_MOTION:
        if (wallDown_ && std::fabs(e.motion.x - wallDownX_) + std::fabs(e.motion.y - wallDownY_) > 6.f) wallDragging_ = true;
        return false;
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        if (e.button.button != SDL_BUTTON_LEFT || !wallDown_) return false;
        wallDown_ = false;
        if (wallDragging_ && !wallPts_.empty()) {   // drag: a straight run in whole pieces from the press point, built on release
            V3 g;
            if (pickGround(app, ctx, e.button.x, e.button.y, g)) {
                int node, piece;
                V3 p = W.snap(g, &wallPts_.back(), ctrlHeld(), node, &piece);
                if (node < 0 && piece < 0) p = angleSnap(ctx, wallPts_.back(), p, shiftHeld());
                p.y = groundY(ctx, p.x, p.z);
                if (std::hypot(p.x - wallPts_.back().x, p.z - wallPts_.back().z) > 0.5f) {
                    wallPts_.push_back(p);
                    confirmWall(app, ctx, out);
                }
            }
        }
        wallDragging_ = false;
        return true;
    }
    default: return false;
    }
}

// ---- 14d: engineers, single gates, car clearing, Ctrl+Z ------------------------------------------------------------
bool GameUI::constructionKey(AppState& app, const GameContext& ctx, const SDL_Event& e, CommandQueue& out) {
    const bool gateMode = tool_ == Tool::BuildWall && wallGate_ && wallPts_.empty();
    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
        const SDL_Keycode k = e.key.key;
        if (k == SDLK_Z && ctrlHeld()) { Command c; c.type = CommandType::UndoBuild; out.push(c); return true; }
        // U / K / J (and N / M) are registered command-bar actions (registerFortActions, GameUI::actionHotkey)
        return false;
    }
    if (gateMode && e.type == SDL_EVENT_MOUSE_WHEEL && e.wheel.y != 0.f) {
        gateYaw_ = wheelRotate(gateYaw_, e);   // owner R18: wheel only, fine (Shift: 15 deg)
        return true;
    }
    if (gateMode && e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT && !(SDL_GetModState() & SDL_KMOD_ALT) && ctx.walls) {
        forced_ = false;
        V3 p;
        if (!pickGround(app, ctx, e.button.x, e.button.y, p)) return true;
        const WallPlan plan = ctx.walls->planGate(p, gateYaw_, (WallType)wallType_, makeWallEnv(app, ctx), wallWide_);
        if (!plan.valid) { notify(nice(plan.reason), true, now_); return true; }
        if (!ctx.economy->canAfford(plan.price)) { notify("Not enough funding", true, now_); return true; }
        Command c;
        c.type = CommandType::BuildGate;
        c.pos = p;
        c.facing = gateYaw_;
        c.wallType = wallType_;
        c.wide = wallWide_;   // [GATE HOOK] R19 #11
        out.push(c);
        return true;
    }
    return false;
}

bool GameUI::clearCarCheck(const AppState& app, const GameContext& ctx, V3 p, const char** why) const {
    const uint32_t v = app.vehicles.parkedAt(p.x, p.z, ctx.cfg->engineer.carSearch);
    if (v == UINT32_MAX) { *why = "Click a parked car"; return false; }
    if (ctx.engineers && ctx.engineers->carOrdered(v)) { *why = "Already being cleared"; return false; }
    float cx, cz, hx, hz, yaw;
    app.vehicles.groundBox(v, cx, cz, hx, hz, yaw);
    if (ctx.engineers && !ctx.engineers->inRange(ctx, cx, cz)) { *why = ctx.engineers->anyEngineers(ctx) ? "Engineers too far away" : "Needs engineers: buy them in Units"; return false; }
    return true;
}

namespace {
void obbOutline(ImDrawList* dl, const AppState& app, const Obb& b, float y, ImU32 col, float fillA, float thick) {
    ImVec2 c[4];
    const float u[4] = {-b.hx, b.hx, b.hx, -b.hx}, v[4] = {-b.hz, -b.hz, b.hz, b.hz};
    for (int k = 0; k < 4; ++k) { float x, z; b.at(u[k], v[k], x, z); if (!proj(app, {x, y, z}, c[k])) return; }
    if (fillA > 0.f) dl->AddQuadFilled(c[0], c[1], c[2], c[3], alpha(col, fillA));
    dl->AddQuad(c[0], c[1], c[2], c[3], alpha(col, 0.9f), thick);
}
// cursor label (decluttered world labels): the name / price line, and the status line unless it is a control hint
// (hints live in the placement banner, HudBar.cpp)
void label2(GameUI& ui, ImVec2 sp, const char* top, ImU32 topCol, const char* bottom, ImU32 botCol) {
    ui.worldLabel(sp.x + 14, sp.y - 24, top, topCol, GameUI::kLabelCursor);
    if (bottom && *bottom && !std::strchr(bottom, '|')) ui.worldLabel(sp.x + 14, sp.y - 6, bottom, botCol, GameUI::kLabelCursor);
}
} // namespace

void GameUI::drawEngineerZones(AppState& app, const GameContext& ctx) {
    if (!ctx.engineers || ctx.engineers->instantBuild) return;
    std::vector<EngineerAI::Zone> zs;
    ctx.engineers->zones(ctx, zs);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    // GAME_DESIGN 14e ("the engineer radius ring is all messed up"): the old ring was 72 dashes at the walk surface, so
    // it jumped onto car roofs, walls and building tops. Now: a smooth anti-aliased circle (192 segments, fixed pixel
    // width at every zoom) draped over the street (base ground, kerbs smoothed, never vehicles / walls); where it passes
    // through a building it is drawn faint at street level (hidden-line style) instead of climbing the facade.
    // Several engineer squads: the union outline (arcs inside another squad's zone are left out) and ONE label.
    const float street = windowStreetLevel(app);
    bool labelled = false;
    for (const EngineerAI::Zone& z : zs) {
        constexpr int n = 192;
        float hy[n];
        bool inside[n], covered[n];
        for (int k = 0; k < n; ++k) {
            const float a = (float)k * 2.f * kPi / (float)n;
            const float x = z.c.x + std::cos(a) * z.r, zz = z.c.z + std::sin(a) * z.r;
            const float g = app.vehicles.groundAt(x, zz);
            inside[k] = g > street + 0.9f;
            covered[k] = false;
            for (const EngineerAI::Zone& o : zs)
                if (&o != &z && std::hypot(x - o.c.x, zz - o.c.z) < o.r - 0.05f) covered[k] = true;
            hy[k] = inside[k] ? street : std::clamp(g, street - 3.f, street + 0.9f);
        }
        float sm[n];
        for (int k = 0; k < n; ++k) {   // smooth kerbs / grid steps (5 taps)
            float acc = 0.f;
            for (int d = -2; d <= 2; ++d) acc += hy[(k + d + n) % n];
            sm[k] = acc / 5.f + 0.12f;
        }
        for (int pass = 0; pass < 3; ++pass) {   // 0: dark underlay, 1: visible ring, 2: faint through buildings
            const float th = pass == 0 ? 4.f : pass == 1 ? 2.f : 1.2f;
            const ImU32 col = pass == 0 ? IM_COL32(0, 0, 0, 90) : pass == 1 ? alpha(kAmber, 0.85f) : alpha(kAmber, 0.3f);
            std::vector<ImVec2> run;
            auto flush = [&]() { if (run.size() >= 2) dl->AddPolyline(run.data(), (int)run.size(), col, 0, th); run.clear(); };
            for (int k = 0; k <= n; ++k) {
                const int kk = k % n;
                const float a = (float)kk * 2.f * kPi / (float)n;
                ImVec2 sp;
                const bool want = pass == 2 ? (inside[kk] || inside[(kk + 1) % n] || inside[(kk + n - 1) % n]) : !inside[kk];
                if (want && !covered[kk] && proj(app, {z.c.x + std::cos(a) * z.r, sm[kk], z.c.z + std::sin(a) * z.r}, sp)) run.push_back(sp);
                else flush();
            }
            flush();
        }
        ImVec2 s;
        if (proj(app, {z.c.x, z.c.y + 0.2f, z.c.z}, s)) {
            dl->AddCircle(s, 4.f, alpha(kAmber, 0.7f), 16, 1.5f);   // each squad's post
            if (!labelled) {
                labelled = true;
                worldLabel(s.x + 7, s.y + 1, "Build radius", alpha(kAmber, 0.8f), kLabelInfo);
            }
        }
    }
}

void GameUI::drawConstruction(AppState& app, const GameContext& ctx) {
    if (!ctx.engineers || !ctx.walls) return;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const bool close = app.camera.distance() < 200.f;
    for (const EngineerAI::Job& j : ctx.engineers->jobs()) {
        float y = groundY(ctx, j.box.cx, j.box.cz);
        if (j.kind == EngineerAI::JobKind::Car) obbOutline(dl, app, j.box, y + 0.08f, kAmber, 0.10f, 1.5f);
        else if (j.kind == EngineerAI::JobKind::Piece) obbOutline(dl, app, j.box, y + 0.06f, j.inRange ? kSand : kBad, 0.0f, 1.f);
        ImVec2 s;
        if (!proj(app, {j.box.cx, y + (j.kind == EngineerAI::JobKind::Car ? 2.4f : 2.6f), j.box.cz}, s)) continue;
        const float bw = 26.f, f = std::clamp(j.progress, 0.f, 1.f);
        const ImU32 col = !j.inRange ? kBad : j.blocked ? kDim : j.workers > 0 ? kOk : kAmber;
        dl->AddRectFilled(ImVec2(s.x - bw * 0.5f - 1, s.y - 3), ImVec2(s.x + bw * 0.5f + 1, s.y + 3), kShadow);
        dl->AddRectFilled(ImVec2(s.x - bw * 0.5f, s.y - 2), ImVec2(s.x - bw * 0.5f + bw * f, s.y + 2), col);
        if (!close) continue;
        const char* t = !j.inRange ? "Out of range" : j.blocked ? "Waiting for engineers" : j.workers > 0 ? nullptr
                      : j.kind == EngineerAI::JobKind::Car ? "Waiting for engineers" : "Queued";
        if (j.kind == EngineerAI::JobKind::Car && j.workers > 0) t = "Clearing car";
        if (j.kind == EngineerAI::JobKind::GateConvert && j.workers > 0) t = "Fitting gate";
        if (j.kind == EngineerAI::JobKind::External && j.workers > 0) t = "Working";   // 14e structures / siphoning
        if (j.kind == EngineerAI::JobKind::External && isDismantleJob && isDismantleJob(j.box)) t = j.workers > 0 ? "Dismantling" : "Waiting for engineers";   // R19 #6
        if (!t) continue;
        {   // A R18: job notices say it briefly, then fade (the coloured bar stays); short words
            static std::unordered_map<uint64_t, std::pair<std::string, double>> seen;   // job (position) -> text, since
            const uint64_t key = ((uint64_t)(uint32_t)std::lround(j.box.cx * 4.f) << 32) | (uint32_t)std::lround(j.box.cz * 4.f);
            auto& e = seen[key];
            if (e.first != t) e = {t, now_};
            const float fa = std::clamp(1.f - (float)(now_ - e.second - 4.0) / 1.0f, 0.f, 1.f);
            if (fa <= 0.02f) continue;
            worldLabel(s.x + bw * 0.5f + 4, s.y - 8, t, alpha(col, 0.9f * fa), kLabelStatus);
        }
    }
}

void GameUI::drawClearPreview(AppState& app, const GameContext& ctx) {
    drawEngineerZones(app, ctx);
    V3 p;
    if (forced_) p = forcedPos_;
    else {
        const ImVec2 mp = ImGui::GetIO().MousePos;
        if (ImGui::GetIO().WantCaptureMouse || !pickGround(app, ctx, mp.x, mp.y, p)) return;
    }
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const char* why = "";
    const bool ok = clearCarCheck(app, ctx, p, &why);
    const uint32_t v = app.vehicles.parkedAt(p.x, p.z, ctx.cfg->engineer.carSearch);
    if (v != UINT32_MAX) {
        Obb b;
        app.vehicles.groundBox(v, b.cx, b.cz, b.hx, b.hz, b.yaw);
        obbOutline(dl, app, b, groundY(ctx, b.cx, b.cz) + 0.1f, ok ? kOk : kBad, 0.2f, 2.f);
    }
    const int price = ctx.cfg->engineer.carPrice;
    const bool afford = ctx.economy->canAfford(price);
    ImVec2 sp;
    if (!proj(app, p, sp)) return;
    char top[96];
    std::snprintf(top, sizeof(top), "Clear vehicle · $%d", price);
    label2(*this, sp, top, kSand, !ok ? why : !afford ? "Not enough funding" : "Click: order  |  Shift: keep the tool", ok && afford ? kOk : kBad);
}

void GameUI::drawWallPreview(AppState& app, const GameContext& ctx) {
    if (!ctx.walls || !ctx.economy) return;
    Walls& W = *ctx.walls;
    drawEngineerZones(app, ctx);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const WallEnv env = makeWallEnv(app, ctx);
    V3 cur;
    bool haveCursor = false;
    int node = -1, onPiece = -1;
    if (forced_) { cur = forcedPos_; haveCursor = true; }
    else {
        const ImVec2 mp = ImGui::GetIO().MousePos;
        V3 g;
        if (!ImGui::GetIO().WantCaptureMouse && pickGround(app, ctx, mp.x, mp.y, g)) {
            const bool drag = wallDown_ && wallDragging_;
            if (wallGate_ && wallPts_.empty()) cur = g;   // single gate: free position (planGate aligns / snaps)
            else {
                cur = W.snap(g, wallPts_.empty() || !drag ? nullptr : &wallPts_.back(), !drag || ctrlHeld(), node, &onPiece);
                if (node < 0 && onPiece < 0 && !wallPts_.empty()) cur = angleSnap(ctx, wallPts_.back(), cur, shiftHeld());
            }
            cur.y = groundY(ctx, cur.x, cur.z);
            haveCursor = true;
        }
    }
    // ---- single gate placement (J): aligned into a wall / continuing a wall end / on its own
    if (wallGate_ && wallPts_.empty()) {
        if (!haveCursor) return;
        const WallPlan plan = W.planGate(cur, gateYaw_, (WallType)wallType_, env, wallWide_);
        W.preview = plan;
        W.previewOn = !plan.pieces.empty();
        for (const WallPlanPiece& q : plan.pieces) {
            const Obb b{0.5f * (q.ax + q.bx), 0.5f * (q.az + q.bz), 0.5f * std::hypot(q.bx - q.ax, q.bz - q.az), 0.5f * Walls::width(plan.type), std::atan2(-(q.bz - q.az), q.bx - q.ax), 0.f};
            obbOutline(dl, app, b, q.y + 0.06f, q.ok ? kOk : kBad, q.ok ? 0.16f : 0.3f, 2.f);
        }
        ImVec2 sp;
        if (!proj(app, cur, sp)) return;
        char top[128];
        std::snprintf(top, sizeof(top), "%s · $%d%s", plan.wide ? (plan.type == WallType::Reinforced ? "Reinforced vehicle gate" : "Vehicle gate")
                                                      : plan.type == WallType::Reinforced ? "Reinforced gate" : "Gate", plan.price,
                      plan.replacePiece >= 0 ? " · replaces this wall part" : "");
        const bool afford = ctx.economy->canAfford(plan.price);
        label2(*this, sp, top, kSand, !plan.valid ? nice(plan.reason) : !afford ? "Not enough funding" : "Click: place  |  wheel: rotate (Shift: 15°)  |  Ctrl+Z: undo",
               plan.valid && afford ? kOk : kBad);
        return;
    }
    std::vector<V3> pts = wallPts_;
    if (haveCursor && (pts.empty() || std::hypot(cur.x - pts.back().x, cur.z - pts.back().z) > 0.3f)) pts.push_back(cur);
    // ---- guides: 0.5 m grid around the cursor, the leg's direction extended, the previous leg's axis
    if (haveCursor) {
        // 0.5 m grid (GAME_DESIGN 14e: finer); whole metres a little brighter
        const float gx = std::round(cur.x), gz = std::round(cur.z), y = cur.y + 0.04f;
        for (int k = -8; k <= 8; ++k) {
            ImVec2 a, b;
            const float o = 0.5f * (float)k;
            const float fa = (k % 2 == 0 ? 0.2f : 0.1f) * (1.f - std::fabs(o) / 4.6f);
            if (proj(app, {gx + o, y, gz - 4.f}, a) && proj(app, {gx + o, y, gz + 4.f}, b)) dl->AddLine(a, b, alpha(kSand, fa), 1.f);
            if (proj(app, {gx - 4.f, y, gz + o}, a) && proj(app, {gx + 4.f, y, gz + o}, b)) dl->AddLine(a, b, alpha(kSand, fa), 1.f);
        }
        if (!wallPts_.empty()) {
            const V3 a = wallPts_.back();
            const float dx = cur.x - a.x, dz = cur.z - a.z, L = std::hypot(dx, dz);
            if (L > 0.5f) {
                ImVec2 s0, s1;
                for (int k = 0; k < 12; ++k) {   // dashed extension past the cursor
                    const float t0 = L + 1.f + 2.f * k, t1 = t0 + 1.f;
                    if (proj(app, {a.x + dx * t0 / L, y, a.z + dz * t0 / L}, s0) && proj(app, {a.x + dx * t1 / L, y, a.z + dz * t1 / L}, s1))
                        dl->AddLine(s0, s1, alpha(kSand, 0.35f * (1.f - k / 12.f)), 1.f);
                }
                const float ang = std::atan2(dz, dx) * 180.f / kPi;
                ImVec2 m;
                if (proj(app, {a.x + dx * 0.5f, y, a.z + dz * 0.5f}, m)) {
                    char t[48];
                    std::snprintf(t, sizeof(t), "%.1f m · %.0f°", L, ang < 0 ? ang + 360.f : ang);
                    worldLabel(m.x, m.y + 8, t, alpha(kSand, 0.95f), kLabelCursor - 5, true);
                }
            }
        }
    }
    WallPlan plan;
    if (pts.size() >= 2) plan = W.plan(pts, (WallType)wallType_, wallGate_, env);
    W.preview = plan;
    W.previewOn = pts.size() >= 2;
    const float w = Walls::width((WallType)wallType_);
    bool loopShown = false;
    for (const WallPlanPiece& q : plan.pieces) {   // every piece: green ok / red conflict (its own reason) / amber after a car
        const float len = std::hypot(q.bx - q.ax, q.bz - q.az);
        if (len < 1e-3f) continue;
        const float ux = (q.bx - q.ax) / len, uz = (q.bz - q.az) / len, hw = 0.5f * w * std::clamp(len / 4.f, 1.f, 1.4f);
        const float y = q.y + 0.06f;
        ImVec2 c[4];
        const bool vis = proj(app, {q.ax - uz * hw, y, q.az + ux * hw}, c[0]) && proj(app, {q.bx - uz * hw, y, q.bz + ux * hw}, c[1]) &&
                         proj(app, {q.bx + uz * hw, y, q.bz - ux * hw}, c[2]) && proj(app, {q.ax + uz * hw, y, q.az - ux * hw}, c[3]);
        if (!vis) continue;
        const ImU32 col = !q.ok ? kBad : q.clearing ? kAmber : kOk;
        dl->AddQuadFilled(c[0], c[1], c[2], c[3], alpha(col, q.ok ? 0.16f : 0.30f));
        dl->AddQuad(c[0], c[1], c[2], c[3], alpha(col, 0.9f), 1.5f);
        if (q.closesLoop && q.ok) dl->AddQuad(c[0], c[1], c[2], c[3], alpha(IM_COL32(110, 200, 230, 255), 0.95f), 2.5f);
        ImVec2 m;
        if (!proj(app, {0.5f * (q.ax + q.bx), y + 0.3f, 0.5f * (q.az + q.bz)}, m)) continue;
        const char* t = !q.ok ? nice(q.why) : q.clearing ? "After the car is cleared" : q.closesLoop && !loopShown ? "Closes the loop" : q.fill ? "Fill piece" : nullptr;
        if (q.closesLoop && q.ok) loopShown = true;
        if (t) {
            const ImVec2 ts = ImGui::CalcTextSize(t);
            (void)ts;
            worldLabel(m.x, m.y, t, !q.ok ? kBad : q.closesLoop ? IM_COL32(150, 215, 240, 255) : alpha(kSand, 0.9f), q.ok ? kLabelStatus + 5 : kLabelCursor - 10, true);
        }
    }
    for (size_t k = 0; k < pts.size(); ++k) {   // points; snapped joints ringed, T junctions on a wall marked
        ImVec2 s;
        if (!proj(app, {pts[k].x, pts[k].y + 0.08f, pts[k].z}, s)) continue;
        const bool onNode = W.nearestNode(pts[k].x, pts[k].z, 0.3f) >= 0;
        const bool onWall = !onNode && W.pieceAt(pts[k].x, pts[k].z, 0.3f) >= 0;
        dl->AddCircleFilled(s, 3.5f, k + 1 == pts.size() && haveCursor ? kSand : kOk, 10);
        if (onNode) dl->AddCircle(s, 8.f, kSand, 16, 1.5f);
        if (onWall) dl->AddQuad(ImVec2(s.x, s.y - 9), ImVec2(s.x + 9, s.y), ImVec2(s.x, s.y + 9), ImVec2(s.x - 9, s.y), kSand, 1.5f);
    }
    if (!haveCursor) return;
    ImVec2 sp;
    if (!proj(app, cur, sp)) return;
    char label[160];
    const int pieces = (int)plan.pieces.size();
    int fills = 0;
    for (const WallPlanPiece& q : plan.pieces) fills += q.fill ? 1 : 0;
    if (pieces) std::snprintf(label, sizeof(label), "%s · %.0f m · %d piece%s%s · $%d%s%s", wallName(wallType_, wallGate_), plan.length, pieces, pieces == 1 ? "" : "s",
                              fills ? " incl. fill" : "", plan.price, plan.closesLoop ? " · closes a loop" : "", plan.trimmed ? " · meets the facade" : "");
    else std::snprintf(label, sizeof(label), "%s · $%d per 4 m%s", wallName(wallType_, wallGate_), W.piecePrice((WallType)wallType_, wallGate_),
                       onPiece >= 0 ? " · T junction" : node >= 0 ? " · joins here" : "");
    const bool afford = ctx.economy->canAfford(plan.price);
    const char* reason = pts.size() < 2 ? "Click: start  |  Drag: straight run (Ctrl: 1 m)  |  Shift: 15°" : !plan.valid ? nice(plan.reason) : !afford ? "Not enough funding"
                       : "Click: add point  |  Enter / double-click: build  |  Backspace: point  |  Ctrl+Z: undo";
    label2(*this, sp, label, kSand, reason, pts.size() < 2 ? kSand : plan.valid && afford ? kOk : kBad);
}

void GameUI::drawTerritory(AppState& app, const GameContext& ctx) {
    if (!ctx.territory || !ctx.walls) return;
    const Territory& T = *ctx.territory;
    const Walls& W = *ctx.walls;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float dist = app.camera.distance();
    const float pulse = 0.5f + 0.5f * std::sin((float)now_ * 5.f);
    // R19 #13: smoothed outline on the street + very faint fill, rebuilt only when the territory changes
    if (zonesVersion_ != T.version()) {
        zonesVersion_ = T.version();
        zones_.assign(T.regions().size(), ZoneShape{});
        const float c = T.cell(), ox = T.originX(), oz = T.originZ();
        for (size_t slot = 0; slot < T.regions().size(); ++slot) {
            const Region& r = T.regions()[slot];
            ZoneShape& Z = zones_[slot];
            const int i0 = (int)std::floor((r.x0 - ox) / c) - 2, j0 = (int)std::floor((r.z0 - oz) / c) - 2;
            const int W = (int)std::ceil((r.x1 - ox) / c) + 2 - i0, H = (int)std::ceil((r.z1 - oz) / c) + 2 - j0;
            if (W <= 0 || H <= 0 || (int64_t)W * H > 4000000) continue;
            std::vector<char> in((size_t)W * H, 0);
            std::vector<float> ys;
            for (int j = 0; j < H; ++j)
                for (int i = 0; i < W; ++i) {
                    const float x = ox + (i0 + i + 0.5f) * c, z = oz + (j0 + j + 0.5f) * c;
                    if (T.slotAt(x, z) != (int)slot) continue;
                    in[(size_t)j * W + i] = 1;
                    if (((i * 7 + j * 13) & 15) == 0 || ys.size() < 8) ys.push_back(groundY(ctx, x, z));
                }
            auto at = [&](int i, int j) { return i >= 0 && j >= 0 && i < W && j < H && in[(size_t)j * W + i]; };
            if (!ys.empty()) { std::nth_element(ys.begin(), ys.begin() + ys.size() / 2, ys.end()); Z.y = ys[ys.size() / 2]; }   // street level (median)
            // directed boundary edges, region on the left (CCW outer loop); vertex v = j * (W + 1) + i
            const int VW = W + 1;
            std::vector<std::pair<int, int>> edges;
            for (int j = 0; j < H; ++j)
                for (int i = 0; i < W; ++i) {
                    if (!at(i, j)) continue;
                    if (!at(i, j - 1)) edges.push_back({j * VW + i, j * VW + i + 1});
                    if (!at(i + 1, j)) edges.push_back({j * VW + i + 1, (j + 1) * VW + i + 1});
                    if (!at(i, j + 1)) edges.push_back({(j + 1) * VW + i + 1, (j + 1) * VW + i});
                    if (!at(i - 1, j)) edges.push_back({(j + 1) * VW + i, j * VW + i});
                }
            std::unordered_map<int, std::vector<int>> out;
            for (size_t e = 0; e < edges.size(); ++e) out[edges[e].first].push_back((int)e);
            std::vector<char> used(edges.size(), 0);
            std::vector<std::vector<P2>> loops;
            for (size_t e0 = 0; e0 < edges.size(); ++e0) {
                if (used[e0]) continue;
                std::vector<P2> L;
                int e = (int)e0;
                while (e >= 0 && !used[(size_t)e]) {
                    used[(size_t)e] = 1;
                    const int v0 = edges[(size_t)e].first, v1 = edges[(size_t)e].second;
                    L.push_back({ox + (i0 + v0 % VW) * c, oz + (j0 + v0 / VW) * c});
                    const int dx = v1 % VW - v0 % VW, dz = v1 / VW - v0 / VW;
                    int next = -1, bestTurn = -2;
                    for (int cand : out[v1]) {   // at a pinch vertex prefer the left turn (keeps diagonal cells apart)
                        if (used[(size_t)cand]) continue;
                        const int w = edges[(size_t)cand].second, ex = w % VW - v1 % VW, ez = w / VW - v1 / VW;
                        const int turn = dx * ez - dz * ex;   // +1 left, 0 straight, -1 right
                        if (turn > bestTurn) { bestTurn = turn; next = cand; }
                    }
                    e = next;
                }
                if (L.size() >= 4) loops.push_back(std::move(L));
            }
            // simplify + smooth; outer = largest loop
            size_t outer = 0; float best = 0;
            std::vector<std::vector<P2>> sm;
            // A R19: hug the walls. Raster corners near a solid wall piece snap onto a line parallel to it, 0.4 m inside
            // its inner face, so wall-bounded sides come out as straight lines with sharp corners (no Chaikin rounding)
            auto snapToWalls = [&](P2 p) {
                if (!ctx.walls) return p;
                const auto& N = ctx.walls->nodes();
                float bestD = 2.2f; P2 r = p;
                for (const WallPiece& w : ctx.walls->pieces()) {
                    if (!w.solid()) continue;
                    const WallNode &A = N[w.a], &B = N[w.b];
                    const float ex = B.x - A.x, ez = B.z - A.z, l2 = ex * ex + ez * ez;
                    if (l2 < 1e-4f) continue;
                    const float t = std::clamp(((p.first - A.x) * ex + (p.second - A.z) * ez) / l2, 0.f, 1.f);
                    const float qx = A.x + ex * t, qz = A.z + ez * t, dx = p.first - qx, dz = p.second - qz, d = std::sqrt(dx * dx + dz * dz);
                    if (d >= bestD || d < 1e-3f) continue;
                    // the side of the wall the region is on: the normal toward p
                    const float l = std::sqrt(l2), nx = -ez / l, nz = ex / l, side = (dx * nx + dz * nz) >= 0.f ? 1.f : -1.f;
                    const float off = Walls::width(w.type) * 0.5f + 0.4f;
                    bestD = d; r = {qx + nx * side * off, qz + nz * side * off};
                }
                return r;
            };
            for (auto& L : loops) {
                for (P2& v : L) v = snapToWalls(v);
                std::vector<P2> q = dpClosed(L, 0.45f * c);
                if (q.size() < 3) continue;
                const float ar = std::fabs(loopArea(q));
                if (ar < 2.f) continue;
                if (ar > best) { best = ar; outer = sm.size(); }
                sm.push_back(std::move(q));
            }
            if (sm.empty()) continue;
            std::swap(sm[0], sm[outer]);
            if (loopArea(sm[0]) < 0) std::reverse(sm[0].begin(), sm[0].end());
            const std::vector<int> tri = earClip(sm[0]);
            for (size_t l = 0; l < sm.size(); ++l) {   // densify to <= 1.5 m (per-point occlusion)
                std::vector<float> D;
                std::vector<int> map(sm[l].size());
                for (size_t k = 0; k < sm[l].size(); ++k) {
                    const P2& p = sm[l][k]; const P2& q = sm[l][(k + 1) % sm[l].size()];
                    map[k] = (int)(D.size() / 2);
                    const int n = std::max(1, (int)std::ceil(std::hypot(q.first - p.first, q.second - p.second) / 1.5f));
                    for (int s = 0; s < n; ++s) { const float t = (float)s / n; D.push_back(p.first + (q.first - p.first) * t); D.push_back(p.second + (q.second - p.second) * t); }
                }
                if (l == 0) for (int t : tri) Z.fill.push_back(map[(size_t)t]);
                Z.loops.push_back(std::move(D));
            }
        }
    }
    {
        const bool nav = ctx.nav && ctx.nav->ready();
        const V3 eye = app.camera.eye();
        auto visible = [&](float x, float y0, float z) {   // height-field ray to the eye (as drawSupplyZone): facades hide the line
            if (!nav) return true;
            const float dx = eye.x - x, dy = eye.y - y0, dz = eye.z - z, hl = std::sqrt(dx * dx + dz * dz);
            if (hl < 1.f) return true;
            for (float u = 2.f; u < std::min(hl, 220.f); u += 2.5f) {
                const float f = u / hl;
                if (ctx.nav->surface(x + dx * f, z + dz * f) > y0 + dy * f + 0.3f) return false;
            }
            return true;
        };
        const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        std::vector<ImVec2> sp;
        std::vector<char> ok;
        for (size_t slot = 0; slot < zones_.size() && slot < T.regions().size(); ++slot) {
            const Region& r = T.regions()[slot];
            const ZoneShape& Z = zones_[slot];
            const bool hot = r.state == RegionState::Threatened || r.underAttack;
            const ImU32 col = r.underAttack && r.state == RegionState::Controlled ? hs::kWarn : stateColor(r.state);
            const float lineA = hot ? 0.6f + 0.35f * pulse : 0.85f, fillA = hot ? 0.10f + 0.05f * pulse : 0.09f;
            const float y = Z.y + 0.12f;
            for (size_t l = 0; l < Z.loops.size(); ++l) {
                const std::vector<float>& D = Z.loops[l];
                const size_t n = D.size() / 2;
                sp.assign(n, ImVec2(0, 0));
                ok.assign(n, 0);
                for (size_t k = 0; k < n; ++k) ok[k] = visible(D[2 * k], y, D[2 * k + 1]) && proj(app, {D[2 * k], y, D[2 * k + 1]}, sp[k]);
                if (l == 0 && !Z.fill.empty()) {   // faint fill: raw triangles (no AA seams), only where all corners are seen
                    const ImU32 fc = alpha(col, fillA);
                    for (size_t t = 0; t + 2 < Z.fill.size(); t += 3) {
                        const int a = Z.fill[t], b = Z.fill[t + 1], cc = Z.fill[t + 2];
                        if (!ok[(size_t)a] || !ok[(size_t)b] || !ok[(size_t)cc]) continue;
                        dl->PrimReserve(3, 3);
                        dl->PrimVtx(sp[(size_t)a], uv, fc); dl->PrimVtx(sp[(size_t)b], uv, fc); dl->PrimVtx(sp[(size_t)cc], uv, fc);
                    }
                }
                for (size_t k = 0; k < n; ++k) {
                    const size_t m = (k + 1) % n;
                    if (!ok[k] || !ok[m]) continue;
                    dl->AddLine(ImVec2(sp[k].x + 1, sp[k].y + 1), ImVec2(sp[m].x + 1, sp[m].y + 1), IM_COL32(0, 0, 0, 90), 3.f);
                }
                for (size_t k = 0; k < n; ++k) {
                    const size_t m = (k + 1) % n;
                    if (ok[k] && ok[m]) dl->AddLine(sp[k], sp[m], alpha(col, lineA), 2.f);
                }
            }
        }
    }
    // region labels (only when reasonably close: no clutter at strategic zoom)
    if (dist < 260.f)
        for (const Region& r : T.regions()) {
            ImVec2 s;
            if (!proj(app, {r.cx, groundY(ctx, r.cx, r.cz) + 0.3f, r.cz}, s)) continue;
            char t[96];
            if (r.state == RegionState::Controlled) std::snprintf(t, sizeof(t), "%.0f m² · %s", r.area, r.underAttack ? "Walls under attack" : "Secured");
            else if (r.state == RegionState::Threatened) std::snprintf(t, sizeof(t), "%d zombie%s inside · income paused", r.zombies, r.zombies == 1 ? "" : "s");
            else if (r.zombies > 0) std::snprintf(t, sizeof(t), "Enclosed · %d zombie%s to clear", r.zombies, r.zombies == 1 ? "" : "s");
            else std::snprintf(t, sizeof(t), "Enclosed · securing…");
            const ImVec2 ts = ImGui::CalcTextSize(t);
            const ImU32 col = stateColor(r.state);
            (void)ts;
            worldLabel(s.x, s.y, t, alpha(col, 0.85f), r.state == RegionState::Threatened ? kLabelAlert - 5 : kLabelInfo, true);
        }
    drawConstruction(app, ctx);   // 14d: blueprints / car orders: progress bars, waiting reasons
    // breaches: pulsing marker over fresh rubble
    for (const WallRubble& rb : W.rubble()) {
        if (rb.t > 10.f) continue;
        ImVec2 s;
        if (!proj(app, {rb.box.cx, rb.y + 2.2f, rb.box.cz}, s)) continue;
        const float a = std::clamp(1.f - (rb.t - 7.f) / 3.f, 0.f, 1.f);
        dl->AddCircle(s, 7.f + 3.f * pulse, alpha(kBad, a * (0.5f + 0.5f * pulse)), 16, 2.f);
        worldLabel(s.x + 11, s.y - 7, "Breach", alpha(kBad, a), kLabelAlert);
    }
    // damaged walls: small health bars (close range only)
    if (dist < 180.f)
        for (uint32_t i = 0; i < W.pieces().size(); ++i) {
            const WallPiece& p = W.pieces()[i];
            if (!p.alive || p.hp >= p.maxHp - 0.5f) continue;
            const Obb b = W.pieceBox(i);
            ImVec2 s;
            if (!proj(app, {b.cx, W.nodes()[p.a].y + b.top + 0.5f, b.cz}, s)) continue;
            const float f = std::clamp(p.hp / p.maxHp, 0.f, 1.f), bw = 22.f;
            dl->AddRectFilled(ImVec2(s.x - bw * 0.5f - 1, s.y - 3), ImVec2(s.x + bw * 0.5f + 1, s.y + 3), kShadow);
            dl->AddRectFilled(ImVec2(s.x - bw * 0.5f, s.y - 2), ImVec2(s.x - bw * 0.5f + bw * f, s.y + 2),
                              p.damageRate > 0.5f ? alpha(kBad, 0.6f + 0.4f * pulse) : f > 0.5f ? kOk : kAmber);
        }
}

void GameUI::registerFortActions() {
    auto has = [&](const char* id) { for (const UiAction& a : actions_) if (a.id == id) return true; return false; };
    // ---- Structures: walls and gate (wall tool, FortUI wallEvent / constructionKey)
    struct Wd { const char* id; const char* label; uint8_t type; bool gate; int key; UiIcon icon; int order; const char* tip; bool wide = false; };
    const Wd walls[4] = {
        {"struct.wall", "Wall 1.6 m", 0, false, SDLK_N, UiIcon::Wall, 10,
         "Cheap gabion wall (1.6 m). Zombies can climb over corpse piles against it.\nClick points (snap to joints / onto walls / 1 m grid) or drag a straight run;\n"
         "Engineers build it within their radius. Price per 4 m piece."},
        {"struct.wall2", "Wall 2.4 m", 1, false, SDLK_M, UiIcon::WallTall, 20,
         "Reinforced gabion wall (2.4 m, more health). Stops most climbing.\nSame controls as the 1.6 m wall. Price per 4 m piece."},
        {"struct.gate", "Gate", 0, true, SDLK_J, UiIcon::Gate, 30,
         "Gate: soldiers pass, zombies do not; counts as closed for territory.\nOne 4 m gate per click. Over a wall it replaces that part;\n"
         "next to a wall end it continues the wall. Engineers fit it."},
        // [GATE HOOK] R19 #11: the 7 m vehicle gate card, next to the gate card (same tool, wide)
        {"struct.vgate", "Vehicle gate", 0, true, 0, UiIcon::Gate, 31,
         "Vehicle gate (7 m, ~5 m clear, double leaves): opens for the Humvee and for soldiers, zombies do not pass;\n"
         "counts as closed for territory. Over a straight wall it replaces 6 m of it;\n"
         "next to a wall end it continues the wall. Wheel: rotate. Engineers fit it.", true},
    };
    for (const Wd& w : walls) {
        if (has(w.id)) continue;
        UiAction a;
        a.id = w.id; a.category = UiCategory::Structures; a.label = w.label; a.icon = w.icon; a.hotkey = w.key; a.order = w.order;
        a.costSuffix = w.wide ? "" : "/4m";
        const uint8_t type = w.type;
        const bool gate = w.gate, wide = w.wide;
        a.cost = [type, gate, wide](const UiCtx& u) { return u.ctx.walls ? (gate ? u.ctx.walls->gatePrice((WallType)type, wide) : u.ctx.walls->piecePrice((WallType)type, gate)) : -1; };
        a.onSelect = [type, gate, wide](const UiCtx& u) {
            GameUI& ui = u.ui;
            if (ui.tool() == Tool::BuildWall && ui.wallType_ == type && ui.wallGate_ == gate && ui.wallWide_ == wide) { ui.tool_ = Tool::Select; ui.wallPts_.clear(); }
            else ui.setWallMode(type, gate, wide);
        };
        a.active = [type, gate, wide](const UiCtx& u) { return u.ui.tool() == Tool::BuildWall && u.ui.wallType_ == type && u.ui.wallGate_ == gate && u.ui.wallWide_ == wide; };
        const std::string tip = w.tip;
        a.tooltip = [tip](const UiCtx&) { return tip; };
        a.placementHint = [gate](const UiCtx& u) {
            if (gate && u.ui.wallPts_.empty()) return std::string("LMB: place  |  wheel: rotate (Shift: 15°)  |  Ctrl+Z: undo  |  Esc: cancel");
            return std::string("LMB: add point  |  drag: straight run (Ctrl: 1 m)  |  Shift: 15°  |  Enter: build  |  Backspace: point  |  Esc: cancel");
        };
        a.enabled = [](const UiCtx& u, std::string* why) {
            if (u.ctx.engineers && !u.ctx.engineers->instantBuild && !u.ctx.engineers->anyEngineers(u.ctx)) { if (why) *why = "Needs engineers: buy them in Units"; }
            return true;   // the tool still opens (the preview shows the engineer radius / refusal)
        };
        registerAction(std::move(a));
    }
    // ---- Engineering: clear car, undo
    if (!has("eng.clearcar")) {
        UiAction a;
        a.id = "eng.clearcar"; a.category = UiCategory::Engineering; a.label = "Clear car"; a.icon = UiIcon::ClearCar; a.hotkey = SDLK_K; a.order = 10;
        a.cost = [](const UiCtx& u) { return u.ctx.cfg->engineer.carPrice; };
        a.onSelect = [](const UiCtx& u) { u.ui.setTool(u.ui.tool() == Tool::ClearCar ? Tool::Select : Tool::ClearCar); u.ui.clearForcedFlag(); };
        a.active = [](const UiCtx& u) { return u.ui.tool() == Tool::ClearCar; };
        a.tooltip = [](const UiCtx&) { return std::string("Engineers tow / dismantle a parked vehicle (click it). Within their radius; takes time.\n"
                                                          "Walls may be planned through a car being cleared: they are built once it is gone.\n"
                                                          "Tip: with engineers selected, hover a car for its menu."); };
        a.placementHint = [](const UiCtx&) { return std::string("LMB: a parked vehicle  |  Shift: keep the tool  |  RMB / Esc: cancel"); };
        registerAction(std::move(a));
    }
    if (!has("eng.undo")) {
        UiAction a;
        a.id = "eng.undo"; a.category = UiCategory::Engineering; a.label = "Undo build"; a.icon = UiIcon::Undo; a.hotkeyLabel = "Ctrl+Z"; a.order = 90;
        a.onSelect = [](const UiCtx& u) { Command c; c.type = CommandType::UndoBuild; u.out.push(c); };
        a.tooltip = [](const UiCtx&) { return std::string("Removes the unfinished pieces of the newest placement (refunded)."); };
        registerAction(std::move(a));
    }
}

} // namespace ttz::game
