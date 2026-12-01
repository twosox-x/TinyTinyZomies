// RTS interface (WS-D): input -> Commands, HUD (funding / income / kills / time, build bar, selected squad), squad
// markers, selection rings, placement previews, notices. Styled compact for the miniature diorama (GAME_DESIGN 11/14b).
#include "game/GameUI.h"

#include "app/App.h"
#include "game/Config.h"
#include "game/Deploy.h"
#include "game/Economy.h"
#include "game/HordeInterface.h"
#include "game/HudStyle.h"
#include "audio/Audio.h"
#include "game/Logistics.h"
#include "game/Vehicles.h"
#include "game/NavGrid.h"
#include "game/Soldiers.h"
#include "game/Walls.h"
#include "imgui.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace ttz::game {

float wheelRotate(float yaw, const SDL_Event& e) {
    constexpr float k2Pi = 6.28318531f, kSnap = k2Pi / 24.f, kFine = 4.f * k2Pi / 360.f;
    const float w = e.wheel.y;
    float y;
    if (SDL_GetModState() & SDL_KMOD_SHIFT) y = (std::floor(yaw / kSnap + 0.5f) + (w > 0 ? 1.f : -1.f)) * kSnap;   // next 15 deg
    else y = yaw + std::clamp(w, -3.f, 3.f) * kFine;   // 4 deg per notch, proportional for smooth scrolling
    y = std::fmod(y, k2Pi);
    return y < 0.f ? y + k2Pi : y;
}

namespace {
constexpr float kPi = 3.14159265f;

// miniature palette: olive drab panels, sand text, muted signal colours
const ImU32 kPanel = IM_COL32(24, 27, 19, 214), kPanelEdge = IM_COL32(112, 118, 76, 200), kSand = IM_COL32(232, 224, 190, 255),
            kDim = IM_COL32(170, 166, 140, 255), kAmber = IM_COL32(232, 178, 64, 255), kBlue = IM_COL32(96, 160, 220, 255), kShadow = IM_COL32(0, 0, 0, 150);
const ImU32& kOk = hs::kOk;    // status colours follow the colour-blind setting (HudStyle)
const ImU32& kBad = hs::kBad;

void viewSize(const AppState& app, float& w, float& h) {
    if (app.window) {
        int iw, ih;
        SDL_GetWindowSize(app.window, &iw, &ih);
        w = (float)iw; h = (float)ih;
    } else { w = (float)app.opt.width; h = (float)app.opt.height; }
}

bool project(const AppState& app, V3 p, ImVec2& out) {
    float w, h;
    viewSize(app, w, h);
    const M4 vp = mul(app.camera.proj(w / std::max(1.f, h)), app.camera.view());
    float c[4];
    for (int i = 0; i < 4; ++i) c[i] = vp(i, 0) * p.x + vp(i, 1) * p.y + vp(i, 2) * p.z + vp(i, 3);
    if (c[3] <= 0.05f) return false;
    out = ImVec2((c[0] / c[3] * 0.5f + 0.5f) * w, (0.5f - c[1] / c[3] * 0.5f) * h);
    return out.x > -200 && out.y > -200 && out.x < w + 200 && out.y < h + 200;
}

void groundCircle(ImDrawList* dl, const AppState& app, V3 c, float r, ImU32 col, float thick, int seg = 24) {
    ImVec2 pts[48];
    int n = 0;
    seg = std::min(seg, 48);
    for (int k = 0; k < seg; ++k) {
        const float a = k * 2.f * kPi / (float)seg;
        if (!project(app, {c.x + std::cos(a) * r, c.y + 0.06f, c.z + std::sin(a) * r}, pts[n])) return;
        ++n;
    }
    dl->AddPolyline(pts, n, col, thick, ImDrawFlags_Closed);
}

ImU32 withAlpha(ImU32 c, float a) { return (c & 0x00FFFFFFu) | ((ImU32)(std::clamp(a, 0.f, 1.f) * ((c >> 24) & 0xFF)) << 24); }

const char* squadName(SquadType t) {
    return t == SquadType::Rifle ? "Rifle squad" : t == SquadType::MachineGun ? "MG squad" : t == SquadType::Flamethrower ? "Flamethrowers"
         : t == SquadType::Engineer ? "Engineers" : "Sniper";
}
SquadType buyType(Tool t) {
    return t == Tool::BuyRifle ? SquadType::Rifle : t == Tool::BuyMG ? SquadType::MachineGun : t == Tool::BuyFlame ? SquadType::Flamethrower
         : t == Tool::BuyEngineer ? SquadType::Engineer : SquadType::Sniper;
}

V3 squadCentre(const Squad& s, const SoldierPool& P, int* alive = nullptr) {
    V3 c{};
    int n = 0;
    for (const SoldierId& m : s.members)
        if (P.valid(m) && P.alive(m.index)) { c = c + P.pos[m.index]; ++n; }
    if (alive) *alive = n;
    return n ? c * (1.f / (float)n) : c;
}

// placement refusals (Deploy / Logistics / FortUI reasons) as short player hints: no internal wording on screen
std::string playerReason(const char* why) {
    static const char* const map[][2] = {
        {"no navigation grid", "Can't place here yet"},
        {"outside the simulated area", "Outside the play area"},
        {"blocked: inside geometry, a vehicle or an edge", "Blocked: pick open ground"},
        {"blocked: on a vehicle, wall or obstacle", "Blocked by an obstacle"},
        {"enclosed: courtyard or gap between buildings", "Too enclosed: pick open ground"},
        {"blocked: needs a flat 6 x 2.5 m spot (no wall, vehicle or edge)", "Needs flat, open ground"},
        {"too close to another supply point", "Too close to another supply point"},
        {"no access to the container doors", "Container doors are blocked"},
        {"click a parked vehicle", "Click a parked car"},
        {"outside engineer range", "Engineers too far away"},
        {"no engineers in range", "Engineers too far away"},
        {"no engineers: buy engineers first [U]", "Needs engineers: buy engineers first [U]"},
    };
    if (!why || !*why) return "Can't place here";
    for (const auto& m : map) if (!std::strcmp(why, m[0])) return m[1];
    std::string s = why;
    if (s[0] >= 'a' && s[0] <= 'z') s[0] = (char)(s[0] - 'a' + 'A');
    return s;
}

bool shiftHeld() { return (SDL_GetModState() & SDL_KMOD_SHIFT) != 0; }
bool ctrlHeld() { return (SDL_GetModState() & SDL_KMOD_CTRL) != 0; }
} // namespace

bool GameUI::pickGround(const AppState& app, const GameContext& ctx, float sx, float sy, V3& out) {
    float w, h;
    viewSize(app, w, h);
    V3 bot;
    // March the view ray from the eye (towers can rise above any fixed start plane; a start inside one picked a
    // point behind its roof) down to y = -1, against the live height grid: the first surface hit is the roof or street.
    if (!app.camera.screenToGround(sx, sy, w, h, -1.f, bot)) return false;
    const V3 top = app.camera.eye();
    if (!ctx.nav || !ctx.nav->ready()) { if (!app.camera.screenToGround(sx, sy, w, h, 0.f, out)) return false; return true; }
    const NavGrid& nav = *ctx.nav;
    const V3 d = bot - top;
    const float len = std::sqrt(dot(d, d));
    const int steps = std::max(8, std::min(4000, (int)(len / 0.25f)));
    V3 prev = top;
    for (int k = 1; k <= steps; ++k) {
        V3 p = top + d * ((float)k / (float)steps);
        const float s = nav.surface(p.x, p.z);
        if (p.y <= s) {   // refine between prev and p
            V3 a = prev, b = p;
            for (int it = 0; it < 8; ++it) {
                V3 m = (a + b) * 0.5f;
                if (m.y <= nav.surface(m.x, m.z)) b = m; else a = m;
            }
            out = {b.x, nav.surface(b.x, b.z), b.z};
            return true;
        }
        prev = p;
    }
    out = {bot.x, nav.surface(bot.x, bot.z), bot.z};
    return true;
}

bool GameUI::projectAny(const AppState& app, V3 p, float& sx, float& sy) {   // true: in front of the camera
    float w, h;
    viewSize(app, w, h);
    const M4 vp = mul(app.camera.proj(w / std::max(1.f, h)), app.camera.view());
    float c[4];
    for (int i = 0; i < 4; ++i) c[i] = vp(i, 0) * p.x + vp(i, 1) * p.y + vp(i, 2) * p.z + vp(i, 3);
    const float ww = std::fabs(c[3]) < 1e-4f ? 1e-4f : std::fabs(c[3]), flip = c[3] < 0 ? -1.f : 1.f;   // behind: mirror
    sx = (flip * c[0] / ww * 0.5f + 0.5f) * w; sy = (0.5f - flip * c[1] / ww * 0.5f) * h;
    return c[3] > 0.05f;
}
bool GameUI::worldToScreen(const AppState& app, V3 p, float& sx, float& sy) {
    ImVec2 v;
    if (!project(app, p, v)) return false;
    sx = v.x; sy = v.y;
    return true;
}

void GameUI::notify(const std::string& text, bool bad, double time) {
    if (bad) SDL_Log("game: %s", text.c_str());
    if (!notices_.empty() && notices_.back().text == text && time - notices_.back().time < 4.0) {   // repeated: one row, "x2"
        notices_.back().time = time;
        ++notices_.back().repeat;
        return;
    }
    UiNotice n;
    n.text = text; n.time = time; n.bad = bad;
    notices_.push_back(n);
    if (notices_.size() > 12) notices_.erase(notices_.begin());
}

void GameUI::selectAt(AppState& app, const GameContext& ctx, float x, float y, bool additive, CommandQueue& out) {
    Command c;
    c.type = CommandType::Select;
    c.additive = additive;
    if (additive) c.squads = sel_.squads;
    float best = 22.f * 22.f;
    SquadId hit;
    const SoldierPool& P = *ctx.soldiers;
    for (const Squad& s : ctx.squads->squads) {
        for (const SoldierId& m : s.members) {
            if (!P.valid(m) || !P.alive(m.index)) continue;
            for (float hgt : {0.3f, 1.0f, 1.6f}) {
                ImVec2 sp;
                if (!project(app, P.pos[m.index] + V3{0, hgt, 0}, sp)) continue;
                const float d = (sp.x - x) * (sp.x - x) + (sp.y - y) * (sp.y - y);
                if (d < best) { best = d; hit = s.id; }
            }
        }
        int alive = 0;
        V3 cc = squadCentre(s, P, &alive);
        ImVec2 mk;
        if (alive && project(app, cc + V3{0, 2.6f, 0}, mk)) {   // the marker is clickable too
            const float d = (mk.x - x) * (mk.x - x) + (mk.y - (y + 12.f)) * (mk.y - (y + 12.f));
            if (d < best) { best = d; hit = s.id; }
        }
    }
    if (!hit.valid() && !additive) {   // R18 #17: a click on a parked car opens its menu (selection kept, no other order)
        V3 g;
        if (pickGround(app, ctx, x, y, g) && openCarMenu(app, ctx, out, g)) return;
    }
    if (!hit.valid() && !additive && !sel_.squads.empty()) {   // a click on an object with a default action (a tower: occupy)
        V3 g;
        if (pickGround(app, ctx, x, y, g) && hoverPrimary(app, ctx, out, g, x, y)) return;
    }
    if (!hit.valid() && buildingClick && buildingClick(app, ctx, x, y)) return;   // B3a: building selected, squads kept
    if (hit.valid()) {
        if (additive && sel_.contains(hit)) c.squads.erase(std::remove(c.squads.begin(), c.squads.end(), hit), c.squads.end());
        else c.squads.push_back(hit);
    } else if (additive) return;
    out.push(c);
    sel_.squads = c.squads;   // immediate feedback (the command re-applies the same selection next tick)
}

void GameUI::selectBox(AppState& app, const GameContext& ctx, float x0, float y0, float x1, float y1, bool additive, CommandQueue& out) {
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    Command c;
    c.type = CommandType::Select;
    c.additive = additive;
    if (additive) c.squads = sel_.squads;
    const SoldierPool& P = *ctx.soldiers;
    for (const Squad& s : ctx.squads->squads) {
        bool in = false;
        for (const SoldierId& m : s.members) {
            if (!P.valid(m) || !P.alive(m.index)) continue;
            ImVec2 sp;
            if (project(app, P.pos[m.index] + V3{0, 0.9f, 0}, sp) && sp.x >= x0 && sp.x <= x1 && sp.y >= y0 && sp.y <= y1) { in = true; break; }
        }
        if (in && std::find(c.squads.begin(), c.squads.end(), s.id) == c.squads.end()) c.squads.push_back(s.id);
    }
    out.push(c);
    sel_.squads = c.squads;
}

void GameUI::placeAt(AppState& app, const GameContext& ctx, V3 p, CommandQueue& out) {
    const BalanceConfig& cfg = *ctx.cfg;
    Command c;
    c.pos = p;
    const char* why = "";
    int price = 0;
    bool ok = false;
    switch (tool_) {
    case Tool::ClearCar:   // 14d: engineers clear the parked vehicle under the cursor (FortUI.cpp)
        c.type = CommandType::ClearCar;
        ok = clearCarCheck(app, ctx, p, &why); price = cfg.engineer.carPrice;
        break;
    case Tool::BuyRifle: case Tool::BuyMG: case Tool::BuySniper: case Tool::BuyFlame: case Tool::BuyEngineer: {
        c.type = CommandType::BuySquad;
        c.squadType = buyType(tool_);
        DropPlan plan = ctx.deploy->plan(ctx, c.squadType, p);
        ok = plan.valid; why = plan.reason; price = plan.price;
        break;
    }
    case Tool::PlaceContainer:
        c.type = CommandType::BuyContainer; c.facing = containerYaw_;
        ok = ctx.logistics->canPlaceContainer(ctx, p, containerYaw_, &why); price = cfg.economy.containerPrice;
        break;
    case Tool::Airdrop:
        c.type = CommandType::BuyAirdrop;
        ok = ctx.logistics->canAirdrop(ctx, p, &why); price = cfg.economy.airdropPrice;
        break;
    case Tool::Target:   // a selection / hover action's ground point (beginTargeting)
        if (targetFn_) { const UiCtx u{app, ctx, *this, out}; targetFn_(u, p); }
        if (!shiftHeld()) tool_ = Tool::Select;
        return;
    default: return;
    }
    if (!ok) { notify(playerReason(why), true, now_); return; }
    if (!ctx.economy->canAfford(price)) { notify("Not enough funding", true, now_); return; }
    out.push(c);
    if (!shiftHeld()) tool_ = Tool::Select;
}

bool GameUI::handleEvent(AppState& app, const GameContext& ctx, const SDL_Event& e, CommandQueue& out) {
    if (!ctx.soldiers || !ctx.squads) return false;
    registerBuiltinActions();
    if ((mainMenu_ || pauseMenu_) && e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE && (pausePage_ || menuConfirm_)) {
        pausePage_ = 0; menuConfirm_ = 0; return true;   // [UI MENU HOOK] Esc on a sub-page / confirm steps back to the words
    }
    if (mainMenu_ && (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                      e.type == SDL_EVENT_MOUSE_BUTTON_UP || e.type == SDL_EVENT_MOUSE_WHEEL)) return true;   // [UI MENU HOOK] main menu: no game input or hotkeys
    if (carPin_ && e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE && !pauseMenu_ && !e.key.repeat) {
        closeCarMenu(); return true;   // R18 #17: Esc closes a clicked car menu before anything else (pause menu next)
    }
    if (constructionKey(app, ctx, e, out)) return true;   // 14d engineers / gate / car clearing / Ctrl+Z (FortUI.cpp)
    if (tool_ == Tool::BuildWall && wallEvent(app, ctx, e, out)) return true;   // B2 wall tool (FortUI.cpp)
    if (tool_ == Tool::PlaceContainer && e.type == SDL_EVENT_MOUSE_WHEEL && e.wheel.y != 0.f) {   // owner R18: wheel only, fine
        containerYaw_ = wheelRotate(containerYaw_, e);
        return true;
    }
    if (tool_ == Tool::Target && targetRot_ && e.type == SDL_EVENT_MOUSE_WHEEL && e.wheel.y != 0.f)   // R18 #19 floodlights: wheel only
        return rotateTarget(app, ctx, out, wheelRotate(targetYaw(), e) - targetYaw());
    if (buildingKey && e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && buildingKey(app, ctx, e)) return true;   // B3a
    if (actionHotkey(app, ctx, e, out)) return true;   // registered command-bar actions (HudBar.cpp): Z X C Y U V B N M J K ...
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN: {
        if (e.key.repeat) return false;
        const SDL_Keycode k = e.key.key;
        if (k == SDLK_ESCAPE && followKind_) { followKind_ = 0; return true; }   // R19 #12: Esc ends the follow first
        if (k == SDLK_H && !sel_.squads.empty()) {
            Command c; c.type = CommandType::Stop; c.squads = sel_.squads; out.push(c);
            return true;
        }
        if (k == SDLK_P && !sel_.squads.empty()) {   // pace: auto -> run -> walk (the tips and How to play name it; the panel buttons show it)
            movePace = (movePace + 1) % 3;
            audio::ui("ui_select");
            return true;
        }
        if (k == SDLK_PERIOD && !ctx.squads->squads.empty()) {   // next squad
            size_t next = 0;
            if (!sel_.squads.empty()) next = (sel_.squads.back().index + 1) % ctx.squads->squads.size();
            Command c; c.type = CommandType::Select; c.squads = {ctx.squads->squads[next].id}; out.push(c);
            sel_.squads = c.squads;
            return true;
        }
        if (k >= SDLK_1 && k <= SDLK_9) {   // Ctrl+1-9: squad n (Ctrl+Shift adds); plain 1-9 = cards (actionHotkey)
            const size_t n = (size_t)(k - SDLK_1);
            if (ctrlHeld() && n < ctx.squads->squads.size()) {
                Command c; c.type = CommandType::Select; c.additive = shiftHeld();
                if (c.additive) c.squads = sel_.squads;
                c.squads.push_back(ctx.squads->squads[n].id);
                out.push(c);
                sel_.squads = c.squads;
            }
            return true;   // the sandbox tools (1-3) are off in --game
        }
        if (k == SDLK_ESCAPE) {
            if (tool_ != Tool::Select) { tool_ = Tool::Select; forced_ = false; return true; }
            if (!sel_.squads.empty()) { Command c; c.type = CommandType::Select; out.push(c); sel_.squads.clear(); return true; }
            pauseMenu_ = !pauseMenu_;   // never quits directly: Resume / Quit menu (game paused while open)
            app.paused = pauseMenu_;
            return true;
        }
#if !TTZ_PUBLIC_BUILD
        if (k == SDLK_F6) { aiDebug = !aiDebug; return true; }   // AI debug overlay
#endif
        if (k == SDLK_R || k == SDLK_G || k == SDLK_F || k == SDLK_V) return true;   // sandbox reset / debug toggles are off in --game
        return false;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (e.button.button == SDL_BUTTON_LEFT) {
            if (SDL_GetModState() & SDL_KMOD_ALT) return false;   // alt-drag rotates the camera (App)
            if (tool_ != Tool::Select) {
                V3 p;
                if (pickGround(app, ctx, e.button.x, e.button.y, p)) placeAt(app, ctx, p, out);
                return true;
            }
            lmbDown_ = true; boxing_ = false;
            boxX0_ = boxX1_ = e.button.x; boxY0_ = boxY1_ = e.button.y;
            return true;
        }
        if (e.button.button == SDL_BUTTON_RIGHT) { rmbDown_ = true; rmbX_ = e.button.x; rmbY_ = e.button.y; rmbTravel_ = 0; }
        return false;   // RMB drag pans (App)
    case SDL_EVENT_MOUSE_MOTION:
        if (lmbDown_) {
            boxX1_ = e.motion.x; boxY1_ = e.motion.y;
            if (std::fabs(boxX1_ - boxX0_) + std::fabs(boxY1_ - boxY0_) > 6.f) boxing_ = true;
        }
        if (rmbDown_) rmbTravel_ += std::fabs(e.motion.xrel) + std::fabs(e.motion.yrel);
        return false;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e.button.button == SDL_BUTTON_LEFT && lmbDown_) {
            lmbDown_ = false;
            closeCarMenu();   // a click elsewhere closes a car menu (selectAt reopens it on a car)
            if (boxing_) selectBox(app, ctx, boxX0_, boxY0_, e.button.x, e.button.y, shiftHeld(), out);
            else {
                selectAt(app, ctx, e.button.x, e.button.y, shiftHeld(), out);
                if (e.button.clicks >= 2) {   // owner R19 #12: double-click -> the camera follows that unit / Humvee
                    V3 p;
                    const bool ground = pickGround(app, ctx, e.button.x, e.button.y, p);
                    int veh = 0; float best = 4.5f * 4.5f;
                    if (ground && ctx.vehicles)
                        for (const GameVehicle& v : ctx.vehicles->all()) {
                            if (v.phase != VehiclePhase::Ready) continue;
                            const float d = (v.pos.x - p.x) * (v.pos.x - p.x) + (v.pos.z - p.z) * (v.pos.z - p.z);
                            if (d < best) { best = d; veh = v.id; }
                        }
                    if (veh) { followKind_ = 2; followVeh_ = veh; followName_ = "Humvee"; }
                    else if (sel_.squads.size() == 1) {
                        if (const Squad* q = ctx.squads ? ctx.squads->get(sel_.squads[0]) : nullptr) followSquad(*q);
                    }
                }
            }
            boxing_ = false;
            return true;
        }
        if (e.button.button == SDL_BUTTON_RIGHT && rmbDown_) {
            rmbDown_ = false;
            if (rmbTravel_ < 6.f) {   // a click, not a pan
                closeCarMenu();
                if (tool_ != Tool::Select) { tool_ = Tool::Select; forced_ = false; }
                else if (!sel_.squads.empty()) {
                    V3 p;
                    if (pickGround(app, ctx, e.button.x, e.button.y, p) && openCarMenu(app, ctx, out, p)) {
                        // R18 #17: RMB on a parked car with squads selected opens its menu, not a move order
                    } else if (pickGround(app, ctx, e.button.x, e.button.y, p) && hoverPrimary(app, ctx, out, p, e.button.x, e.button.y)) {
                        // RMB on an object with a default action (a tower: occupy), not a move order
                    } else if (pickGround(app, ctx, e.button.x, e.button.y, p)) {
                        // several squads: side by side across the move direction, 9 m apart
                        V3 cen{};
                        int n = 0;
                        for (const SquadId& id : sel_.squads)
                            if (const Squad* s = ctx.squads->get(id)) { int a = 0; V3 c = squadCentre(*s, *ctx.soldiers, &a); if (a) { cen = cen + c; ++n; } }
                        if (n) cen = cen * (1.f / (float)n); else cen = p;
                        V3 dir = normalize(V3{p.x - cen.x, 0, p.z - cen.z});
                        if (dot(dir, dir) < 0.5f) dir = {0, 0, 1};
                        const V3 side{dir.z, 0, -dir.x};
                        const float facing = std::atan2(dir.x, dir.z);
                        const int m = (int)sel_.squads.size();
                        for (int k = 0; k < m; ++k) {
                            Command c;
                            c.type = CommandType::Move;
                            c.squads = {sel_.squads[(size_t)k]};
                            const float off = ((float)k - 0.5f * (float)(m - 1)) * 9.f;
                            c.pos = p + side * off;
                            if (ctx.nav && ctx.nav->ready()) c.pos.y = ctx.nav->surface(c.pos.x, c.pos.z);
                            c.facing = facing;
                            const bool walkMod = (SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_ALT)) != 0;
                            c.run = shiftHeld() || (movePace == 1 && !walkMod);   // sticky pace from the selection panel
                            c.walk = walkMod || (movePace == 2 && !shiftHeld());
                            out.push(c);
                        }
                        orderMarker_ = p;
                        orderMarkerT_ = now_;
                    }
                }
            }
        }
        return false;
    default: return false;
    }
}

int GameUI::gunCrewState(const GameContext& ctx, const Squad& s) const {
    if (!ctx.vehicles) return 0;
    const int vid = ctx.vehicles->vehicleOf(s.id);
    bool aboard = false;
    for (const GameVehicle& g : ctx.vehicles->all()) {
        if (g.kind != 1) continue;
        if (g.id == vid) aboard = true;
        if (g.id == vid || g.squad == s.id) gunCrews_.insert(s.id.packed());
    }
    return aboard ? 1 : gunCrews_.count(s.id.packed()) ? 2 : 0;
}
std::string GameUI::squadLabel(const GameContext& ctx, const Squad& s) const {
    const int gc = gunCrewState(ctx, s);
    char nm[64];
    if (gc) std::snprintf(nm, sizeof(nm), "Gun crew %u%s", s.number, gc == 2 ? " (on foot)" : "");
    else std::snprintf(nm, sizeof(nm), "%s %u", squadName(s.type), s.number);
    return nm;
}
void GameUI::followSquad(const Squad& q) {
    followKind_ = 1; followSquad_ = q.id;
    char nm[48]; std::snprintf(nm, sizeof(nm), "%s %u", squadName(q.type), q.number);
    followName_ = nm;
}
bool GameUI::followPos(const GameContext& ctx, V3& out) {
    if (followKind_ == 1 && ctx.squads && ctx.soldiers) {
        const Squad* q = ctx.squads->get(followSquad_);
        int alive = 0;
        if (q) { out = squadCentre(*q, *ctx.soldiers, &alive); if (alive) return true; }
    } else if (followKind_ == 2 && ctx.vehicles) {
        for (const GameVehicle& v : ctx.vehicles->all())
            if (v.id == followVeh_ && v.phase != VehiclePhase::Wreck) { out = v.pos; return true; }
    }
    followKind_ = 0;   // gone (dead / destroyed): stop
    return false;
}

// ---------------------------------------------------------------------------------------------------------------
void hudFrameBegin(const AppState& app);   // HudBar.cpp
float hudScale();

void GameUI::draw(AppState& app, const GameContext& ctx, CommandQueue& out) {
    if (!ctx.cfg || !ctx.economy) return;
    now_ = ctx.time;
    registerBuiltinActions();
    hudFrameBegin(app);
    layout_.scale = hudScale();
    watchEvents(ctx);
    // forget selected squads that no longer have anyone alive
    if (ctx.squads && ctx.soldiers)
        sel_.squads.erase(std::remove_if(sel_.squads.begin(), sel_.squads.end(), [&](const SquadId& id) {
            const Squad* s = ctx.squads->get(id);
            return !s || ctx.squads->aliveMembers(*s, *ctx.soldiers) == 0;
        }), sel_.squads.end());
    ImGuiStyle& st = ImGui::GetStyle();
    const ImGuiStyle saved = st;
    st.WindowRounding = 3.f; st.FrameRounding = 2.f; st.WindowBorderSize = 1.f; st.FrameBorderSize = 1.f;
    st.WindowPadding = ImVec2(10, 6); st.ItemSpacing = ImVec2(8, 4);
    st.Colors[ImGuiCol_WindowBg] = ImGui::ColorConvertU32ToFloat4(kPanel);
    st.Colors[ImGuiCol_Border] = ImGui::ColorConvertU32ToFloat4(kPanelEdge);
    st.Colors[ImGuiCol_Text] = ImGui::ColorConvertU32ToFloat4(kSand);
    st.Colors[ImGuiCol_TextDisabled] = ImVec4(0.55f, 0.54f, 0.46f, 1.f);
    st.Colors[ImGuiCol_Button] = ImVec4(0.22f, 0.24f, 0.15f, 0.95f);
    st.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.34f, 0.37f, 0.22f, 1.f);
    st.Colors[ImGuiCol_ButtonActive] = ImVec4(0.46f, 0.48f, 0.28f, 1.f);
    st.Colors[ImGuiCol_PlotHistogram] = ImVec4(0.49f, 0.77f, 0.36f, 1.f);
    st.Colors[ImGuiCol_FrameBg] = ImVec4(0.08f, 0.09f, 0.06f, 0.9f);
    if (mainMenu_) { drawPauseMenu(app); st = saved; return; }   // [UI MENU HOOK] main menu: only the world behind it, no HUD
    if (over_ && (app.window || endEnabled_)) { drawEndgame(app, ctx); st = saved; return; }   // [UI ENDGAME] the run summary only
    if (loadingForce >= 0.f) { drawLoadingScreen(loadingForce, "Casting moonlight over the streets"); st = saved; return; }   // capture: the loading screen alone, as players see it
    drawSupplyZone(app, ctx);   // owner R18: the supply zone, under everything else
    drawMarkers(app, ctx);
    drawPreview(app, ctx);
    drawTopBar(app, ctx);
    drawFollowChip(app);   // R19 #12
    r20Ctx_ = &ctx;
    drawAbilityBanner(app, ctx);   // R20: bomber inbound / cooldown
    drawRunnerAlerts(app, ctx);    // R20: runners closing in
    drawGiants(app, ctx);          // giants: bars, approach alert + arrow, boss bar
    drawBuildBar(app, ctx, out);         // before the selection panel: it places itself against the bar
    drawSelection(app, ctx, out);
    if (!pauseMenu_) drawNotices(app, ctx);   // release: no notices over the pause / settings / key pages
    drawPlacementBanner(app, ctx, out);
    drawHoverMenu(app, ctx, out);
    if (buildingDraw) buildingDraw(app, ctx);   // B3a: building markers / panel (BuildingGame.cpp)
    drawSquadPins(app);      // after the HUD panels registered their rects, before the labels are placed
    flushWorldLabels(app);  // after every world label of the frame (markers, previews, buildings)
    if (aiDebug) drawAiDebug(app, ctx);
    drawEndgame(app, ctx);   // [UI ENDGAME] the loss rule (the screen takes over from the next frame)
    drawPauseMenu(app);
    if (boxing_) {
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        dl->AddRectFilled(ImVec2(std::min(boxX0_, boxX1_), std::min(boxY0_, boxY1_)), ImVec2(std::max(boxX0_, boxX1_), std::max(boxY0_, boxY1_)),
                          IM_COL32(232, 224, 190, 28));
        dl->AddRect(ImVec2(std::min(boxX0_, boxX1_), std::min(boxY0_, boxY1_)), ImVec2(std::max(boxX0_, boxX1_), std::max(boxY0_, boxY1_)),
                    IM_COL32(232, 224, 190, 180), 0.f, 0, 1.f);
    }
    st = saved;
}

void GameUI::drawMarkers(AppState& app, const GameContext& ctx) {
    if (!ctx.squads || !ctx.soldiers) return;
    drawTerritory(app, ctx);   // B2: subtle perimeter outline, region labels, breaches, damaged walls (FortUI.cpp)
    const SoldierPool& P = *ctx.soldiers;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float dist = app.camera.distance();
    // supply points
    if (ctx.logistics)
        for (const SupplyPoint& p : ctx.logistics->points()) {
            if (!p.alive) continue;
            ImVec2 sp;
            const V3 at{p.pos.x, p.pos.y + (p.landed ? (p.kind == SupplyKind::Container ? 3.4f : 1.6f) : p.altitude + 1.f), p.pos.z};
            if (!project(app, at, sp)) continue;
            const float fill = p.initialTotal > 0 ? (float)p.total() / (float)p.initialTotal : 0.f;
            const ImU32 col = p.total() > 0 ? kBlue : IM_COL32(120, 120, 110, 200);
            const float w = p.kind == SupplyKind::Container ? 9.f : 6.f;
            dl->AddRectFilled(ImVec2(sp.x - w - 1, sp.y - 5), ImVec2(sp.x + w + 1, sp.y + 5), kShadow, 1.f);
            dl->AddRectFilled(ImVec2(sp.x - w, sp.y - 4), ImVec2(sp.x - w + 2.f * w * fill, sp.y + 4), col, 1.f);
            dl->AddRect(ImVec2(sp.x - w, sp.y - 4), ImVec2(sp.x + w, sp.y + 4), kSand, 1.f, 0, 1.f);
            if (p.kind == SupplyKind::Container && dist < 160.f) {
                char t[32];
                std::snprintf(t, sizeof(t), "%d", p.total());
                worldLabel(sp.x + w + 4, sp.y - 7, t, kSand, kLabelMinor, false, false);
            }
        }
    // selection rings and the class icon are drawn in the world by GameRender (WS-B); here: number + status pips
    // move-order marker
    if (now_ - orderMarkerT_ < 1.0) {
        const float a = (float)(now_ - orderMarkerT_);
        groundCircle(dl, app, orderMarker_, 1.5f - a, withAlpha(kOk, 1.f - a), 2.f);
    }
    // R16 squad pins (preview screens_b TTZ.marker "squad"): a round class token above the squad, ring = average
    // health, corner number = squad number, a short stem down to the squad; gold ring + name when selected, red pulse
    // when under attack. Collected here, drawn by drawSquadPins once the HUD panels of the frame are known.
    pins_.clear();
    for (const Squad& s : ctx.squads->squads) {
        int alive = 0;
        const V3 c = squadCentre(s, P, &alive);
        if (!alive) continue;
        float top = -1e9f, hp = 0.f, deck = -1e9f;
        bool allPosted = true;   // owner R16 #4: every living member posted on a tower: the pin sits above the deck
        for (const SoldierId& m : s.members) {
            if (!P.valid(m) || !P.alive(m.index)) continue;
            const uint32_t i = m.index;
            top = std::max(top, P.pos[i].y);
            const size_t k = (size_t)P.cls[i];
            hp += ctx.cfg ? std::clamp(P.health[i] / std::max(1.f, ctx.cfg->soldier[k].health), 0.f, 1.f) : 1.f;
            const bool posted = structurePost(P.building[i]);
            allPosted &= posted;
            if (posted && P.post[i] == POST_FIRING) deck = std::max(deck, P.pos[i].y);   // feet on the deck
        }
        hp /= (float)alive;
        const bool onTower = allPosted && deck > -1e8f;
        ImVec2 sp;
        const V3 foot = onTower ? V3{c.x, deck + 1.5f, c.z} : V3{c.x, top + 2.2f, c.z};
        if (!project(app, foot, sp)) continue;
        float vw, vh;
        viewSize(app, vw, vh);
        if (sp.x < -20.f || sp.y < -20.f || sp.x > vw + 20.f || sp.y > vh + 60.f) continue;   // off screen: no pin
        SquadPin pin;
        pin.x = sp.x; pin.y = sp.y; pin.hp = hp;
        pin.icon = hs::iconName(s.type == SquadType::MachineGun ? UiIcon::MachineGun : s.type == SquadType::Sniper ? UiIcon::Sniper
                              : s.type == SquadType::Flamethrower ? UiIcon::Flamethrower : s.type == SquadType::Engineer ? UiIcon::Engineer : UiIcon::Rifle);
        pin.number = s.number;
        pin.sel = sel_.contains(s.id);
        pin.hit = (s.flags & SQ_UNDER_ATTACK) != 0;
        pin.ammo = (s.flags & SQ_OUT_OF_AMMO) ? 2 : (s.flags & SQ_LOW_AMMO) ? 1 : 0;
        pin.gas = (s.flags & SQ_GAS) != 0;
        if (pin.ammo && ctx.logistics && ctx.cfg && !s.deploying) {   // GAME_DESIGN 2a: low ammo and no ammo point in resupply reach
            const SoldierClass cls = ctx.cfg->squad[(size_t)s.type].cls;
            pin.noSupply = !ctx.logistics->findNearest(ctx, c, ammoOf(cls), ctx.cfg->soldier[(size_t)cls].resupplySearchRadius).valid();
        }
        if (pin.sel && dist < 160.f) {
            pin.name = squadLabel(ctx, s);
        }
        pins_.push_back(std::move(pin));
    }
}

void GameUI::drawSquadPins(AppState& app) {
    if (pins_.empty()) return;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const ImGuiIO& io = ImGui::GetIO();
    const float S = layout_.scale > 0.f ? layout_.scale : 1.f;
    const float far = app.camera.distance() > 220.f ? 0.75f : 1.f;   // zoomed far out: pins shrink to 75 %
    const float tokPt = 24.f * far, d = tokPt * S, stem = 6.f * S, h = d + stem + 3.f * S, w = d + 8.f * S;
    // selected / attacked first: they keep their spot, the others step aside when they would sit on top of them
    std::stable_sort(pins_.begin(), pins_.end(), [](const SquadPin& a, const SquadPin& b) { return (a.sel || a.hit) > (b.sel || b.hit); });
    std::vector<ImVec4> placed;
    auto overlaps = [&](float x, float y) {
        for (const ImVec4& q : placed) if (std::fabs(q.x - x) < d * 0.9f && std::fabs(q.y - y) < d * 0.9f) return true;
        return false;
    };
    for (SquadPin& p : pins_) {
        float x = p.x, y = p.y;   // stem foot; the token sits above it
        // never on a HUD panel: pushed to its edge (bottom panels push up, top panels push down; preview TTZ.safe)
        for (size_t k = 0; k + 3 < hudRects_.size(); k += 4) {
            const float x0 = hudRects_[k], y0 = hudRects_[k + 1], x1 = hudRects_[k + 2], y1 = hudRects_[k + 3];
            if (x + w * 0.5f > x0 && x - w * 0.5f < x1 && y > y0 && y - h < y1) y = y0 > io.DisplaySize.y * 0.5f ? y0 - 2.f * S : y1 + h + 2.f * S;
        }
        x = std::clamp(x, w * 0.5f + 4.f * S, std::max(w * 0.5f + 4.f * S, io.DisplaySize.x - w * 0.5f - 4.f * S));
        const bool pushed = std::fabs(y - p.y) > 0.5f;
        if (overlaps(x, y)) {
            for (float dx : {d, -d, 2.f * d, -2.f * d})
                if (!overlaps(x + dx, y)) { x += dx; break; }
        }
        placed.push_back(ImVec4(x, y, 0, 0));
        const ImVec2 c(x, y - stem - d * 0.5f - 1.f * S);
        // stem down to the squad (hidden when the pin was pushed off its squad by a panel)
        if (!pushed) {
            dl->AddLine(ImVec2(x + 1.f, y - stem + 1.f), ImVec2(x + 1.f, y + 1.f), IM_COL32(0, 0, 0, 140), 2.f * S);
            dl->AddLine(ImVec2(x, y - stem), ImVec2(x, y), withAlpha(hs::kBone, 0.6f), 2.f * S);
        }
        if (p.hit) {   // under attack: a red ring pulsing outwards (1.1 s, preview b2pulse)
            const float ph = (float)std::fmod(now_ / 1.1, 1.0);
            dl->AddCircle(c, d * 0.5f + (3.f + 6.f * ph) * S, withAlpha(hs::kBad, 1.f - ph), 24, 2.f * S);
            dl->AddCircle(c, d * 0.5f + 3.f * S, hs::kBad, 24, 2.f * S);
        }
        if (p.sel) dl->AddCircle(c, d * 0.5f + 4.5f * S, hs::kGold, 24, 2.f * S);
        hs::Tok t;
        t.size = tokPt; t.round = true; t.ring = p.hp;
        char num[8];
        std::snprintf(num, sizeof(num), "%u", p.number);
        t.num = num;
        hs::token(dl, c, t, p.icon, S);
        tokenRects_.insert(tokenRects_.end(), {c.x - d * 0.5f - 4.f * S, c.y - d * 0.5f - 4.f * S, c.x + d * 0.5f + 4.f * S, y});   // pin + stem
        // small status marks right of the token: ammo (amber low / red out), corpse gas (pulsing green)
        float sx = c.x + d * 0.5f + 7.f * S;
        auto pip = [&](ImU32 col) { dl->AddCircleFilled(ImVec2(sx, c.y - 4.f * S), 3.f * S, col, 10); dl->AddCircle(ImVec2(sx, c.y - 4.f * S), 3.f * S, kShadow, 10, 1.f); sx += 8.f * S; };
        if (p.ammo == 2) pip(hs::kBad);
        else if (p.ammo == 1) pip(hs::kWarn);
        if (p.noSupply) {   // the same red "no ammo in reach" badge as the HUD tokens, bottom-left of the pin
            const ImVec2 bc(c.x - d * 0.5f, c.y + d * 0.5f);
            const float pulse = 0.75f + 0.25f * (float)std::sin(now_ * 5.0);
            dl->AddCircleFilled(bc, 6.5f * S, IM_COL32(21, 23, 15, 235));
            dl->AddCircle(bc, 6.5f * S, (hs::kBad & 0x00FFFFFFu) | ((ImU32)(255 * pulse) << 24), 0, 1.3f * S);
            hs::icon(dl, "ammo", bc, 9 * S, hs::kBad);
        }
        if (p.gas) pip(((int)(now_ * 3.0) & 1) ? IM_COL32(150, 190, 40, 255) : IM_COL32(90, 120, 20, 255));
        if (!p.name.empty()) {   // selected: the name above the pin (decluttered with the other labels)
            const ImVec2 ls = ImGui::CalcTextSize(p.name.c_str());
            worldLabel(c.x, c.y - d * 0.5f - (p.sel ? 6.f : 2.f) * S - ls.y, p.name, kSand, kLabelSelected, true);
        }
    }
    pins_.clear();
}

void GameUI::drawPreview(AppState& app, const GameContext& ctx) {
    if (ctx.walls) ctx.walls->previewOn = false;
    if (tool_ == Tool::BuildWall) { drawWallPreview(app, ctx); return; }   // B2 (FortUI.cpp)
    if (tool_ == Tool::ClearCar) { drawClearPreview(app, ctx); return; }   // 14d (FortUI.cpp)
    if (tool_ == Tool::Select || !ctx.deploy || !ctx.logistics) return;
    if (tool_ == Tool::Target) {   // beginTargeting: a ring under the cursor (the banner explains the action)
        V3 q;
        const ImVec2 mp = ImGui::GetIO().MousePos;
        if (forced_) q = forcedPos_;
        else if (ImGui::GetIO().WantCaptureMouse || !pickGround(app, ctx, mp.x, mp.y, q)) return;
        ImDrawList* d = ImGui::GetBackgroundDrawList();
        if (targetRot_ && targetPreview_) { targetPreview_(app, q, targetYaw_); return; }   // R18 #19: e.g. the floodlight cone
        groundCircle(d, app, q, 2.5f, kAmber, 2.f);
        groundCircle(d, app, q, 0.5f, kAmber, 2.f, 12);
        return;
    }
    V3 p;
    if (forced_) p = forcedPos_;
    else {
        const ImVec2 mp = ImGui::GetIO().MousePos;
        if (ImGui::GetIO().WantCaptureMouse || !pickGround(app, ctx, mp.x, mp.y, p)) return;
    }
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    bool ok = false;
    const char* why = "";
    char label[96];
    int price = 0;
    if (tool_ == Tool::BuyRifle || tool_ == Tool::BuyMG || tool_ == Tool::BuySniper || tool_ == Tool::BuyFlame || tool_ == Tool::BuyEngineer) {
        const SquadType t = buyType(tool_);
        DropPlan plan = ctx.deploy->plan(ctx, t, p);
        ok = plan.valid; why = plan.reason; price = plan.price;
        const ImU32 col = ok ? kOk : kBad;
        if (ok) {
            for (const V3& l : plan.landing) { groundCircle(dl, app, l, 0.7f, col, 2.f, 16); groundCircle(dl, app, l, plan.rooftop ? 1.2f : 3.0f, withAlpha(col, 0.35f), 1.f, 24); }
            ImVec2 a0, a1;   // 14e: the click snapped to a clear spot on the roof: show where the first soldier lands
            if (!plan.landing.empty() && std::fabs(plan.landing[0].x - p.x) + std::fabs(plan.landing[0].z - p.z) > 0.5f && project(app, p, a0) && project(app, plan.landing[0], a1))
                dl->AddLine(a0, a1, withAlpha(col, 0.6f), 1.f);
        }
        else groundCircle(dl, app, p, 2.0f, col, 2.f);
        std::snprintf(label, sizeof(label), "%s  $%d%s", squadName(t), price, ok && plan.rooftop ? "  Rooftop" : "");
    } else if (tool_ == Tool::PlaceContainer) {
        ok = ctx.logistics->canPlaceContainer(ctx, p, containerYaw_, &why);
        price = ctx.cfg->economy.containerPrice;
        const float cs = std::cos(containerYaw_), sn = std::sin(containerYaw_);
        const float u[4] = {-4.f, 3.15f, 3.15f, -4.f}, v[4] = {-2.2f, -2.2f, 2.25f, 2.25f};
        ImVec2 q[4];
        bool vis = true;
        for (int k = 0; k < 4; ++k) vis &= project(app, {p.x + u[k] * cs + v[k] * sn, p.y + 0.08f, p.z - u[k] * sn + v[k] * cs}, q[k]);
        if (vis) { dl->AddQuadFilled(q[0], q[1], q[2], q[3], withAlpha(ok ? kOk : kBad, 0.18f)); dl->AddQuad(q[0], q[1], q[2], q[3], ok ? kOk : kBad, 2.f); }
        ImVec2 door;
        if (project(app, {p.x + 4.3f * cs, p.y + 0.08f, p.z - 4.3f * sn}, door)) dl->AddCircleFilled(door, 3.f, ok ? kOk : kBad, 8);
        std::snprintf(label, sizeof(label), "Ammo container  $%d", price);
    } else {
        V3 spot = p;   // 14e: the snapped landing spot (roof crates land exactly there, inset from the edge)
        ok = ctx.logistics->airdropSpot(ctx, p, spot, &why);
        price = ctx.cfg->economy.airdropPrice;
        const bool roof = ok && ctx.nav && ctx.nav->onRoof(spot.x, spot.z);
        if (!roof) groundCircle(dl, app, ok ? spot : p, std::max(1.f, ctx.cfg->logistics.airdropScatter), ok ? kOk : kBad, 2.f);
        groundCircle(dl, app, ok ? spot : p, 0.6f, ok ? kOk : kBad, 2.f, 12);
        ImVec2 a0, a1;
        if (ok && (std::fabs(spot.x - p.x) + std::fabs(spot.z - p.z) > 0.5f) && project(app, p, a0) && project(app, spot, a1)) dl->AddLine(a0, a1, withAlpha(kOk, 0.6f), 1.f);
        std::snprintf(label, sizeof(label), "Ammo drop  $%d", price);
    }
    const bool afford = ctx.economy->canAfford(price);
    ImVec2 sp;
    if (!project(app, p, sp)) return;
    const ImU32 col = ok && afford ? kOk : kBad;
    const std::string reason = !ok ? playerReason(why) : !afford ? std::string("Not enough funding") : std::string("Click to place");
    worldLabel(sp.x + 14, sp.y - 24, label, kSand, kLabelCursor);   // decluttered (HudBar.cpp); hints: placement banner
    worldLabel(sp.x + 14, sp.y - 6, reason.c_str(), col, kLabelCursor);
}

void GameUI::drawAiDebug(AppState& app, const GameContext& ctx) {
    if (!ctx.soldiers) return;
    const SoldierPool& P = *ctx.soldiers;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
        if (!P.used[i] || !P.alive(i)) continue;
        ImVec2 s;
        if (!project(app, P.pos[i] + V3{0, 1.9f, 0}, s)) continue;
        const TargetLock& L = P.target[i];
        if (L.active) {   // red: exact lock on a real zombie (GPU nearest list); amber: coarse field sample
            ImVec2 t;
            const bool firing = (P.phase[i] & PH_ACQUIRED) != 0;
            if (project(app, L.pos + V3{0, 1.1f, 0}, t)) {
                const ImU32 c = L.exact ? IM_COL32(255, 70, 50, firing ? 230 : 120) : IM_COL32(255, 190, 60, firing ? 230 : 120);
                dl->AddLine(s, t, c, firing ? 2.f : 1.f);
                dl->AddCircle(t, 5.f, c, 10, 1.5f);
            }
        }
        char txt[64];
        std::snprintf(txt, sizeof(txt), "%s %d/%d st%.0f%s", stateName(P.state[i]), P.mag[i], P.reserve[i], P.stamina[i], P.wounded[i] ? " W" : "");
        dl->AddText(ImVec2(s.x + 6, s.y - 6), IM_COL32(0, 0, 0, 200), txt);
        dl->AddText(ImVec2(s.x + 5, s.y - 7), IM_COL32(230, 235, 200, 255), txt);
    }
}

} // namespace ttz::game
