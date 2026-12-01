// HUD 2 (part of GameUI; GAME_DESIGN 11 / 14e, docs/GAMEPLAY_ARCHITECTURE.md 13): thin top bar, notification feed,
// bottom command bar with category tabs and icon cards (registration API, UiActions.h), selection panel with context
// actions, placement banner, world hover menus, voxel-style icons. Everything scales with the UI scale (DPI /
// --ui-scale) and is laid out from the window size every frame, so nothing clips or overlaps.
#include "game/GameUI.h"
#include "game/HudStyle.h"
#include "game/Vehicles.h"
#include "game/Progression.h"   // v2 "Counters" style: Archivo, game-icons atlas, tokens, tweens
#include "audio/Audio.h"   // [SOUND HOOK]

#include "app/App.h"
#include "game/Config.h"
#include "game/Economy.h"
#include "game/EngineerAI.h"
#include "game/HordeInterface.h"
#include "game/Logistics.h"
#include "game/NavGrid.h"
#include "game/Soldiers.h"
#include "game/Territory.h"
#include "game/Walls.h"
#include "imgui.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace ttz::game {

namespace {
// ---- miniature-military palette ---------------------------------------------------------------------------------
// v2 "Counters" palette (docs/ui_preview/core.css; owner-approved direction 2026-11-28): near-black olive glass, bone
// text, gold only for money / the active thing, state colours only for state.
const ImU32 kBg = IM_COL32(16, 18, 14, 205), kBgHi = IM_COL32(37, 42, 32, 235), kEdge = IM_COL32(255, 255, 255, 0),
            kSand = IM_COL32(241, 234, 216, 255), kDim = IM_COL32(168, 162, 141, 255), kFaint = IM_COL32(109, 106, 93, 255),
            kKhaki = IM_COL32(244, 183, 64, 255), kAmber = IM_COL32(246, 166, 35, 255), kBlue = IM_COL32(124, 198, 226, 255), kShadow = IM_COL32(0, 0, 0, 150),
            kInk = IM_COL32(21, 23, 15, 255);
const ImU32& kOk = hs::kOk;    // status colours follow the colour-blind setting (HudStyle)
const ImU32& kBad = hs::kBad;
constexpr float kPi = 3.14159265f;
// HUD sizes in one place (unscaled px; multiplied by the UI scale S). Panels have FIXED sizes (owner round 15 #2):
// content scrolls / truncates inside, the panels never grow or shrink with what they show.
namespace hudsz {
constexpr float cardW = 48, cardH = 62, cardGap = 8;   // dock slot: 42 pt token + price line; owner: clear gap ~0.3 x token (14 pt)
constexpr float dockW = 424, dockH = 92;           // 7 slots x 48 + 6 gaps x 8 + arrows
constexpr int barCards = 7;                        // command bar width = 7 card slots (keys 1-7)
constexpr float selW = 372;                        // selection panel width
constexpr int selRows = 8;                         // member rows (single squad) in the fixed list area
constexpr int selSumRows = 6;                      // squad summary rows (multi selection), last one "+ N more"
constexpr int selActRows = 2;                      // action button rows (compact icon buttons when more are needed)
constexpr float noticeW = 440;                     // alert stack area: one-line alerts are never cut short (owner R16 polish)
}

float S = 1.f;          // UI scale of this frame
ImFont* F = nullptr;    // HUD font (vector default when the App added it, else the current font)
float dtUi = 0.016f;    // animation step (large in headless captures: animations at rest)

ImU32 withA(ImU32 c, float a) { return (c & 0x00FFFFFFu) | ((ImU32)(std::clamp(a, 0.f, 1.f) * (float)((c >> 24) & 0xFF)) << 24); }
ImU32 mix(ImU32 a, ImU32 b, float t) {
    const ImVec4 x = ImGui::ColorConvertU32ToFloat4(a), y = ImGui::ColorConvertU32ToFloat4(b);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(x.x + (y.x - x.x) * t, x.y + (y.y - x.y) * t, x.z + (y.z - x.z) * t, x.w + (y.w - x.w) * t));
}
// v2: hover tick through the sound session's API (D owns the sounds; throttled 45 ms, once per newly hovered control)
void hoverSound(ImGuiID id, bool hov) {
    static ImGuiID last = 0; static double lastT = -1.0;
    if (!hov) { if (last == id) last = 0; return; }
    if (last == id) return;
    last = id;
    const double now = ImGui::GetTime();
    if (now - lastT > 0.045) { audio::ui("ui_hover"); lastT = now; }   // [UI SOUND via D's audio::ui]
}
float approach(float cur, float goal, float rate) { return cur + (goal - cur) * std::min(1.f, dtUi * rate); }

ImVec2 tsize(float px, const char* t) { return F->CalcTextSizeA(px * S, FLT_MAX, 0.f, t); }
void text(ImDrawList* dl, float x, float y, ImU32 col, float px, const char* t, bool shadow = true) {
    if (shadow) dl->AddText(F, px * S, ImVec2(x + 1, y + 1), withA(kShadow, ((col >> 24) & 0xFF) / 255.f), t);
    dl->AddText(F, px * S, ImVec2(x, y), col, t);
}
// text cut with an ellipsis to fit `w`
std::string fit(float px, const std::string& t, float w) {
    if (tsize(px, t.c_str()).x <= w) return t;
    std::string s = t;
    while (s.size() > 1 && tsize(px, (s + "..").c_str()).x > w) s.pop_back();
    return s + "..";
}
void panel(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha = 1.f, float round = 4.f) {
    dl->AddRectFilled(ImVec2(a.x + 2 * S, a.y + 2 * S), ImVec2(b.x + 2 * S, b.y + 2 * S), withA(kShadow, 0.5f * alpha), round * S);
    dl->AddRectFilled(a, b, withA(kBg, alpha), round * S);   // frameless glass (v2): no keyline
}
void bar(ImDrawList* dl, float x, float y, float w, float h, float f, ImU32 col) {
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), IM_COL32(8, 9, 6, 220), h * 0.4f);
    if (f > 0.f) dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w * std::clamp(f, 0.f, 1.f), y + h), col, h * 0.4f);
}
std::string money(int v) {
    char b[32];
    if (v >= 1000) std::snprintf(b, sizeof(b), "$%d,%03d", v / 1000, v % 1000);
    else std::snprintf(b, sizeof(b), "$%d", v);
    return b;
}
std::string keyLabel(int key) {
    if (!key) return "";
    const char* n = SDL_GetKeyName((SDL_Keycode)key);
    return n && *n ? n : "?";
}
const ImGuiWindowFlags kWin = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                              ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground |
                              ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoScrollbar;
bool beginPane(const char* id, ImVec2 a, ImVec2 b) {
    ImGui::SetNextWindowPos(a, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(std::max(1.f, b.x - a.x), std::max(1.f, b.y - a.y)), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
    const bool open = ImGui::Begin(id, nullptr, kWin);
    ImGui::PopStyleVar(3);
    return open;
}
bool hit(const char* id, ImVec2 a, ImVec2 b, bool* hovered = nullptr) {   // invisible button at absolute coordinates
    ImGui::SetCursorScreenPos(a);
    const bool c = ImGui::InvisibleButton(id, ImVec2(std::max(1.f, b.x - a.x), std::max(1.f, b.y - a.y)));
    if (hovered) *hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    return c;
}
void tipBegin() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(9 * S, 7 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4 * S);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.07f, 0.08f, 0.05f, 0.96f));
    ImGui::BeginTooltip();
    ImGui::PushFont(F, hs::fontPx(13.f, S));
}
void tipEnd() {
    ImGui::PopFont();
    ImGui::EndTooltip();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}
ImVec4 v4(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }

// Owner R16 day counter: the day the game is on (1 = the first). No world day count exists yet, so midnights the
// clock crosses are counted here (reset when game time runs backwards: a new game). A later GameWorld::day() drops in.
int hudDay(const AppState& app, const GameContext& ctx) {
    // the progression director's day (0 until the first shot = show Day 1, then +1 at each 18:00)
    if (ctx.progression) return std::max(1, ctx.progression->stats().day);
    static float lastHours = -1.f; static int day = 1; static double lastT = -1.0;   // fallback: midnights on the clock
    const float hours = std::isfinite(app.renderSettings.tod.hours) ? app.renderSettings.tod.hours : 12.f;
    if (ctx.time + 1e-6 < lastT) { day = 1; lastHours = -1.f; }   // new game
    lastT = ctx.time;
    if (lastHours >= 0.f && hours + 12.f < lastHours) ++day;   // the clock wrapped past midnight
    lastHours = hours;
    return day;
}

// ---- GAME_DESIGN 2a supply zone (owner R18: make the economy readable) --------------------------------------------
// the squad's centre (alive members), false when nobody is alive
bool squadCentre(const Squad& s, const SoldierPool& P, V3& c) {
    int n = 0; c = {0, 0, 0};
    for (const SoldierId& m : s.members)
        if (P.valid(m) && P.alive(m.index)) { c.x += P.pos[m.index].x; c.y += P.pos[m.index].y; c.z += P.pos[m.index].z; ++n; }
    if (!n) return false;
    c.x /= n; c.y /= n; c.z /= n;
    return true;
}
// outside the supply zone: kills pay remoteKillFactor
bool outOfSupply(const GameContext& ctx, const Squad& s) {
    V3 c;
    return !s.deploying && ctx.economy && ctx.soldiers && squadCentre(s, *ctx.soldiers, c) && !ctx.economy->inSupplyZone(c.x, c.z);
}
} // namespace
double GameUI::landedFor(const GameContext& ctx, const Squad& s) const {
    const uint32_t k = s.id.packed();
    auto it = std::find_if(landedAt_.begin(), landedAt_.end(), [&](const std::pair<uint32_t, double>& e) { return e.first == k; });
    if (s.deploying) { if (it != landedAt_.end()) landedAt_.erase(it); return 0.0; }
    if (it == landedAt_.end()) { landedAt_.push_back({k, ctx.time}); return 0.0; }
    return ctx.time - it->second;
}
bool GameUI::supplyWarn(const GameContext& ctx, const Squad& s) const {
    return outOfSupply(ctx, s) && gunCrewState(ctx, s) != 1 && landedFor(ctx, s) >= 90.0;
}
namespace {
// no ammo source within the soldiers' resupply reach (balance soldiers.*.resupplySearchRadius, 80 m)
bool noSupplyInReach(const GameContext& ctx, const Squad& s) {
    V3 c;
    if (s.deploying || !ctx.logistics || !ctx.soldiers || !ctx.cfg || !squadCentre(s, *ctx.soldiers, c)) return false;
    const SoldierClass cls = ctx.cfg->squad[(size_t)s.type].cls;
    return !ctx.logistics->findNearest(ctx, c, ammoOf(cls), ctx.cfg->soldier[(size_t)cls].resupplySearchRadius).valid();
}
// a small red "no ammo in reach" badge (bottom-left of a squad token)
void noAmmoBadge(ImDrawList* dl, ImVec2 c, float S) {
    const float pulse = 0.75f + 0.25f * std::sin((float)ImGui::GetTime() * 5.f);
    dl->AddCircleFilled(c, 7.5f * S, IM_COL32(21, 23, 15, 235));
    dl->AddCircle(c, 7.5f * S, (hs::kBad & 0x00FFFFFFu) | ((ImU32)(255 * pulse) << 24), 0, 1.4f * S);
    hs::icon(dl, "ammo", c, 10 * S, hs::kBad);
}

// Owner R16 #16: squad ammo read from the soldiers themselves (alive, equipped members).
// state: 0 fine, 1 reloading (someone reloads, reserve left), 2 low (< ~25 % of a full load), 3 out (every member dry).
struct SquadAmmo { int state = 0; int rounds = 0, full = 0, members = 0; float frac = 0.f; };
SquadAmmo squadAmmo(const Squad& s, const SoldierPool& P, const BalanceConfig& cfg) {
    SquadAmmo r;
    int reserve = 0; bool reloading = false; float low = 0.f;
    for (const SoldierId& m : s.members) {
        if (!P.valid(m) || !P.alive(m.index) || !P.equipped[m.index]) continue;
        const uint32_t i = m.index;
        const size_t c = (size_t)P.cls[i];
        const int full = std::max(1, cfg.weapon[c].magazine + cfg.weapon[c].reserve);
        r.rounds += P.mag[i] + P.reserve[i]; r.full += full; reserve += P.reserve[i];
        low += cfg.soldier[c].lowAmmoFraction * (float)full;
        reloading |= P.state[i] == SoldierState::Reloading;
        ++r.members;
    }
    if (!r.members) return r;
    r.frac = std::clamp((float)r.rounds / (float)r.full, 0.f, 1.f);
    r.state = r.rounds == 0 ? 3 : (float)r.rounds < low ? 2 : (reloading && reserve > 0) ? 1 : 0;
    return r;
}

// R21: a gun crew whose gunner is on the turret reads the turret's ammo pool (belt + reserve, the Humvee's own
// low / out state) instead of the soldiers' personal weapons, which are not used aboard
SquadAmmo crewAmmo(const GameContext& ctx, const Squad& s, const SoldierPool& P, const BalanceConfig& cfg) {
    if (ctx.vehicles)
        for (const GameVehicle& v : ctx.vehicles->all()) {
            if (v.kind != 1 || v.phase != VehiclePhase::Ready || !v.gunner.valid() || !P.valid(v.gunner) || P.squad[v.gunner.index] != s.id) continue;
            SquadAmmo r;
            const Vehicles& vs = *ctx.vehicles;
            r.full = vs.turretFull(); r.members = 1;
            r.rounds = v.mag < 0 ? r.full : v.mag + v.reserve;
            r.frac = std::clamp((float)r.rounds / (float)r.full, 0.f, 1.f);
            const int st = vs.turretAmmoState(v);
            r.state = st == 2 ? 3 : st == 1 ? 2 : v.reloadT > 0.f ? 1 : 0;
            return r;
        }
    return squadAmmo(s, P, cfg);
}

// a line of text where *starred* words are gold (tip strip / hints)
float richText(ImDrawList* dl, float x, float y, float px, const char* t, ImU32 base, ImU32 key, bool draw = true) {
    std::string seg; bool gold = false;
    auto flush = [&]() {
        if (seg.empty()) return;
        if (draw) text(dl, x, y, gold ? key : base, px, seg.c_str());
        x += tsize(px, seg.c_str()).x; seg.clear();
    };
    for (const char* p = t; *p; ++p) { if (*p == '*') { flush(); gold = !gold; } else seg += *p; }
    flush();
    return x;
}

} // namespace

const char* uiCategoryName(UiCategory c) {
    switch (c) {
    case UiCategory::Units: return "UNITS";
    case UiCategory::Structures: return "STRUCTURES";
    case UiCategory::Supplies: return "SUPPLIES";
    case UiCategory::Engineering: return "ENGINEERING";
    case UiCategory::Vehicles: return "VEHICLES";
    case UiCategory::Abilities: return "ABILITIES";
    default: return "?";
    }
}

void drawUiIcon(ImDrawList* dl, UiIcon icon, float cx, float cy, float size, bool on, uint32_t accent) {
    if (hs::icon(dl, hs::iconName(icon), ImVec2(cx, cy), size * 0.92f, on ? kSand : kFaint, true)) return;   // game-icons silhouette
    // no icon atlas: a simple flat glyph, never a 3D preview
    const ImU32 c = on ? (accent ? (ImU32)accent : kSand) : kFaint;
    const float r = size * 0.38f;
    switch (icon) {
    case UiIcon::Halt: dl->AddRectFilled(ImVec2(cx - r * 0.8f, cy - r * 0.8f), ImVec2(cx + r * 0.8f, cy + r * 0.8f), c, 1.5f * S); break;
    case UiIcon::Run:
        dl->AddTriangleFilled(ImVec2(cx - r, cy - r), ImVec2(cx, cy), ImVec2(cx - r, cy + r), c);
        dl->AddTriangleFilled(ImVec2(cx, cy - r), ImVec2(cx + r, cy), ImVec2(cx, cy + r), c);
        break;
    case UiIcon::Walk: dl->AddTriangleFilled(ImVec2(cx - r * 0.6f, cy - r), ImVec2(cx + r * 0.7f, cy), ImVec2(cx - r * 0.6f, cy + r), c); break;
    case UiIcon::Undo:
        dl->PathArcTo(ImVec2(cx, cy), r * 0.8f, -kPi * 0.9f, kPi * 0.6f, 16);
        dl->PathStroke(c, 0, 2.f * S);
        dl->AddTriangleFilled(ImVec2(cx - r * 1.2f, cy - r * 0.1f), ImVec2(cx - r * 0.4f, cy - r * 0.1f), ImVec2(cx - r * 0.8f, cy - r * 0.8f), c);
        break;
    default: {   // circle + initial
        dl->AddCircle(ImVec2(cx, cy), r, c, 20, 1.5f * S);
        const char* nm = hs::iconName(icon);
        if (nm && *nm) {
            const char ini[2] = {(char)std::toupper((unsigned char)nm[0]), 0};
            ImFont* f = F ? F : ImGui::GetFont();
            const float px = size * 0.42f;
            const ImVec2 ts = f->CalcTextSizeA(px, FLT_MAX, 0.f, ini);
            dl->AddText(f, px, ImVec2(cx - ts.x * 0.5f, cy - ts.y * 0.5f), c, ini);
        }
        break;
    }
    }
}

void GameUI::registerAction(UiAction a) {
    if (a.hotkeyLabel.empty() && a.hotkey) a.hotkeyLabel = keyLabel(a.hotkey);
    for (UiAction& b : actions_) if (b.id == a.id) { b = std::move(a); return; }
    actions_.push_back(std::move(a));
    std::stable_sort(actions_.begin(), actions_.end(), [](const UiAction& x, const UiAction& y) {
        return x.category != y.category ? x.category < y.category : x.order < y.order;
    });
}
void GameUI::registerAction(UiCategory cat, const std::string& id, UiIcon icon, const std::string& label, std::function<int(const UiCtx&)> cost,
                            int hotkey, std::function<void(const UiCtx&)> onSelect, std::function<bool(const UiCtx&, std::string*)> enabled,
                            std::function<std::string(const UiCtx&)> tooltip) {
    UiAction a;
    a.category = cat; a.id = id; a.icon = icon; a.label = label; a.cost = std::move(cost); a.hotkey = hotkey;
    a.onSelect = std::move(onSelect); a.enabled = std::move(enabled); a.tooltip = std::move(tooltip);
    registerAction(std::move(a));
}
void GameUI::unregisterAction(const std::string& id) {
    actions_.erase(std::remove_if(actions_.begin(), actions_.end(), [&](const UiAction& a) { return a.id == id; }), actions_.end());
    selActions_.erase(std::remove_if(selActions_.begin(), selActions_.end(), [&](const UiSelectionAction& a) { return a.id == id; }), selActions_.end());
}
void GameUI::registerSelectionAction(UiSelectionAction a) {
    if (a.hotkeyLabel.empty() && a.hotkey) a.hotkeyLabel = keyLabel(a.hotkey);
    for (UiSelectionAction& b : selActions_) if (b.id == a.id) { b = std::move(a); return; }
    selActions_.push_back(std::move(a));
    std::stable_sort(selActions_.begin(), selActions_.end(), [](const UiSelectionAction& x, const UiSelectionAction& y) { return x.order < y.order; });
}
void GameUI::registerHoverProvider(const std::string& id, UiHoverProvider p) {
    for (auto& h : hover_) if (h.first == id) { h.second = std::move(p); return; }
    hover_.emplace_back(id, std::move(p));
}
bool GameUI::invokeAction(AppState& app, const GameContext& ctx, CommandQueue& out, const std::string& id) {
    registerBuiltinActions();
    const UiCtx u{app, ctx, *this, out};
    for (const UiAction& a : actions_)
        if (a.id == id) {
            if (a.comingLater || !a.onSelect) return true;
            if (tab_ != a.category) { tab_ = a.category; tabAnim_ = 0.f; barScroll_ = barScrollGoal_ = 0.f; }
            revealId_ = a.id;
            a.onSelect(u);
            return true;
        }
    for (const UiSelectionAction& a : selActions_)
        if (a.id == id) { if (a.onSelect) a.onSelect(u); return true; }
    return false;
}
void GameUI::beginTargeting(const std::string& label, const std::string& hint, std::function<void(const UiCtx&, V3)> fn) {
    tool_ = Tool::Target;
    forced_ = false;
    targetLabel_ = label; targetHint_ = hint; targetFn_ = std::move(fn);
    targetRot_ = false; targetPreview_ = {}; targetOnRotate_ = {};
}
bool GameUI::rotateTarget(AppState& app, const GameContext& ctx, CommandQueue& out, float d) {
    if (tool_ != Tool::Target || !targetRot_) return false;
    constexpr float k2Pi = 6.2831853f;
    targetYaw_ = std::fmod(std::fmod(targetYaw_ + d, k2Pi) + k2Pi, k2Pi);
    if (targetOnRotate_) { const UiCtx u{app, ctx, *this, out}; targetOnRotate_(u, targetYaw_); }
    return true;
}
void GameUI::notifyAt(const std::string& text, bool bad, double time, V3 pos) {
    notify(text, bad, time);
    notices_.back().hasPos = true;
    notices_.back().pos = pos;
}

// Owner round 15 #11 key scheme: 1-7 (up to 9) = the cards of the active tab in order (the number is drawn on each card),
// Tab / Shift+Tab = next / previous tab. Letter hotkeys of cards are gone (UiAction::hotkey is not bound any more).
const UiAction* GameUI::cardForDigit(int n) const {
    int k = 0;
    for (const UiAction& a : actions_) {
        if (a.category != tab_ || a.comingLater) continue;
        if (k++ == n) return &a;
    }
    return nullptr;
}
int GameUI::digitOf(const UiAction& x) const {
    int k = 0;
    for (const UiAction& a : actions_) {
        if (a.category != tab_ || a.comingLater) continue;
        if (&a == &x) return k < 9 ? k + 1 : 0;
        ++k;
    }
    return 0;
}
bool GameUI::actionHotkey(AppState& app, const GameContext& ctx, const SDL_Event& e, CommandQueue& out) {
    if (e.type != SDL_EVENT_KEY_DOWN || e.key.repeat) return false;
    if (e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    if (SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    const SDL_Keycode key = e.key.key;
    if (key == SDLK_TAB) {
        const int nCat = (int)UiCategory::Count;
        const bool back = ((e.key.mod | SDL_GetModState()) & SDL_KMOD_SHIFT) != 0;
        for (int k = 0; k < nCat; ++k) { tab_ = (UiCategory)(((int)tab_ + (back ? nCat - 1 : 1)) % nCat); if (tabShown(tab_)) break; }   // skip hidden tabs
        audio::ui("ui_tab");   // [SOUND HOOK]
        tabAnim_ = 0.f; barScroll_ = barScrollGoal_ = 0.f;
        return true;
    }
    if (key < SDLK_1 || key > SDLK_9) return false;
    const UiCtx u{app, ctx, *this, out};
    if (const UiAction* p = cardForDigit((int)(key - SDLK_1))) {
        const UiAction& a = *p;
        if (!a.onSelect) return true;
        std::string why;
        if (a.enabled && !a.enabled(u, &why)) { notify(a.label + ": " + (why.empty() ? std::string("Not available right now") : why), true, now_); audio::uiAction(a.id, false); return true; }   // [SOUND HOOK]
        if (tab_ != a.category) { tab_ = a.category; tabAnim_ = 0.f; barScroll_ = barScrollGoal_ = 0.f; }
        revealId_ = a.id;
        audio::uiAction(a.id, true);   // [SOUND HOOK]
        a.onSelect(u);
    }
    return true;   // an empty slot does nothing (never the sandbox tools)
}

// ---- pause menu (Esc with nothing to cancel; Esc never quits directly) --------------------------------------------
void GameUI::drawPauseMenu(AppState& app) {
    drawMenus(app);   // v2 pause / settings / key bindings / main menu (HudMenus.cpp)
}

// ---- built-in actions (the B1 purchase cards; FortUI registers walls / gate / engineering) ------------------------
void GameUI::registerBuiltinActions() {
    if (builtins_) return;
    builtins_ = true;
    registerAbilityActions();   // R20: Abilities tab (cards read C's hooks)
    auto has = [&](const char* id) { for (const UiAction& a : actions_) if (a.id == id) return true; return false; };
    auto toolCard = [&](const char* id, UiCategory cat, UiIcon icon, const char* label, Tool t, int key, int order,
                        std::function<int(const UiCtx&)> cost, const char* tip, const char* hint) {
        if (has(id)) return;
        UiAction a;
        a.id = id; a.category = cat; a.icon = icon; a.label = label; a.hotkey = key; a.order = order; a.cost = std::move(cost);
        a.onSelect = [t](const UiCtx& u) { u.ui.setTool(u.ui.tool() == t ? Tool::Select : t); u.ui.clearForcedFlag(); };
        a.active = [t](const UiCtx& u) { return u.ui.tool() == t; };
        const std::string ts = tip, hs = hint;
        a.tooltip = [ts](const UiCtx&) { return ts; };
        a.placementHint = [hs](const UiCtx&) { return hs; };
        registerAction(std::move(a));
    };
    const char* dropHint = "LMB: drop  |  Shift: keep  |  Esc: cancel";
    auto squadCost = [](SquadType t) { return [t](const UiCtx& u) { return u.ctx.cfg->squad[(size_t)t].price; }; };
    toolCard("unit.rifle", UiCategory::Units, UiIcon::Rifle, "Rifle squad", Tool::BuyRifle, SDLK_Z, 10, squadCost(SquadType::Rifle),
             "Riflemen. General purpose: clearing and defence.", dropHint);
    toolCard("unit.mg", UiCategory::Units, UiIcon::MachineGun, "MG squad", Tool::BuyMG, SDLK_X, 20, squadCost(SquadType::MachineGun),
             "Machine gunners. Sustained fire against dense hordes.\nLoud, high ammo use.", dropHint);
    toolCard("unit.sniper", UiCategory::Units, UiIcon::Sniper, "Sniper", Tool::BuySniper, SDLK_C, 30, squadCost(SquadType::Sniper),
             "Suppressed sniper. Quiet removal of isolated zombies; rooftops.", dropHint);
    toolCard("unit.flame", UiCategory::Units, UiIcon::Flamethrower, "Flamethrowers", Tool::BuyFlame, SDLK_Y, 40, squadCost(SquadType::Flamethrower),
             "Flamethrowers. Burn corpse piles: burnt bodies are gone and stop\ngiving off poison gas. Short-range flame cone also burns zombies.\nFuel from containers / crates. Very loud.", dropHint);
    toolCard("unit.engineer", UiCategory::Units, UiIcon::Engineer, "Engineers", Tool::BuyEngineer, SDLK_U, 50, squadCost(SquadType::Engineer),
             "Engineers. They build walls, gates and fortifications and clear cars.\nConstruction is only possible within their radius.", dropHint);
    for (const char* id : {"unit.rifle", "unit.mg", "unit.sniper", "unit.flame", "unit.engineer"})
        for (UiAction& a : actions_)
            if (a.id == id) {
                const SquadType t = a.icon == UiIcon::Rifle ? SquadType::Rifle : a.icon == UiIcon::MachineGun ? SquadType::MachineGun
                                  : a.icon == UiIcon::Sniper ? SquadType::Sniper : a.icon == UiIcon::Flamethrower ? SquadType::Flamethrower : SquadType::Engineer;
                a.badge = [t](const UiCtx& u) { char b[8]; std::snprintf(b, sizeof(b), "x%d", u.ctx.cfg->squad[(size_t)t].size); return std::string(b); };
                const auto base = a.tooltip;
                a.tooltip = [t, base](const UiCtx& u) {
                    const BalanceConfig& c = *u.ctx.cfg;
                    const SquadDef& d = c.squad[(size_t)t];
                    const size_t k = (size_t)d.cls;
                    const WeaponStats& w = c.weapon[k];
                    char b[240];
                    std::snprintf(b, sizeof(b), "\n\n%d %s  |  %.0f hp each\nRange %.0f m  |  %.0f rounds/min  |  mag %d + %d",
                                  d.size, d.size == 1 ? "soldier" : "soldiers", c.soldier[k].health, w.range, 60.f / std::max(0.01f, w.fireInterval), w.magazine, w.reserve);
                    if (d.upkeepPerMin > 0) {   // upkeep is off (0) in the current balance: no line then
                        const size_t n = std::strlen(b);
                        std::snprintf(b + n, sizeof(b) - n, "\nUpkeep %s/min while deployed", money((int)std::lround(d.upkeepPerMin)).c_str());
                    }
                    return base(u) + b;
                };
            }
    toolCard("sup.container", UiCategory::Supplies, UiIcon::Container, "Ammo container", Tool::PlaceContainer, SDLK_V, 10,
             [](const UiCtx& u) { return u.ctx.cfg->economy.containerPrice; },
             "Central ammunition container (finite stock). Soldiers walk to it to refill.\nArrives by parachute, never disappears and blocks zombies like a wall piece.",
             "LMB: place  |  wheel: rotate (Shift: 15°)  |  Esc: cancel");
    toolCard("sup.airdrop", UiCategory::Supplies, UiIcon::Airdrop, "Ammo drop", Tool::Airdrop, SDLK_B, 20,
             [](const UiCtx& u) { return u.ctx.cfg->economy.airdropPrice; },
             "Airdrop crate by parachute near your units (finite stock).\nEmpty crates disappear.", "LMB: drop  |  Shift: keep  |  Esc: cancel");
    if (!has("veh.coming") && !has("veh.humvee")) {   // the placeholder only while no real vehicle card exists
        UiAction a;
        a.id = "veh.coming"; a.category = UiCategory::Vehicles; a.icon = UiIcon::Vehicle; a.label = "Vehicles"; a.comingLater = true;
        a.tooltip = [](const UiCtx&) { return std::string("Jeeps, supply trucks and helicopters.\nComing later."); };
        registerAction(std::move(a));
    }
    registerFortActions();   // FortUI.cpp
    // ---- selection context actions
    UiSelectionAction halt;
    halt.id = "sel.halt"; halt.label = "Halt"; halt.icon = UiIcon::Halt; halt.hotkeyLabel = "H"; halt.order = 0;
    halt.visible = [](const UiCtx& u) { return !u.ui.selectionConst().squads.empty(); };
    halt.onSelect = [](const UiCtx& u) { Command c; c.type = CommandType::Stop; c.squads = u.ui.selectionConst().squads; u.out.push(c); };
    halt.tooltip = [](const UiCtx&) { return std::string("Stop and hold here (H)"); };
    registerSelectionAction(halt);
    const char* paceName[3] = {"Auto", "Run", "Walk"};
    const UiIcon paceIcon[3] = {UiIcon::None, UiIcon::Run, UiIcon::Walk};
    const char* paceTip[3] = {"Move orders pick the pace: run when it matters and stamina allows.",
                              "Move orders run (as Shift + RMB). Tires the squad.", "Move orders walk: quiet, careful (as Ctrl + RMB)."};
    for (int k = 0; k < 3; ++k) {
        UiSelectionAction p;
        p.id = std::string("sel.pace.") + paceName[k]; p.label = paceName[k]; p.icon = paceIcon[k]; p.order = 1 + k;
        if (k == 0) p.icon = UiIcon::None;
        p.visible = [](const UiCtx& u) { return !u.ui.selectionConst().squads.empty(); };
        p.active = [k](const UiCtx& u) { return u.ui.movePace == k; };
        p.onSelect = [k](const UiCtx& u) { u.ui.movePace = k; };
        const std::string t = paceTip[k];
        p.tooltip = [t](const UiCtx&) { return t; };
        registerSelectionAction(p);
    }
    auto hasType = [](const UiCtx& u, SquadType t) {
        for (const SquadId& id : u.ui.selectionConst().squads)
            if (const Squad* s = u.ctx.squads->get(id)) if (s->type == t) return true;
        return false;
    };
    UiSelectionAction burn;
    burn.id = "sel.burn"; burn.label = "Burn area"; burn.icon = UiIcon::Burn; burn.order = 20;
    burn.visible = [hasType](const UiCtx& u) { return hasType(u, SquadType::Flamethrower); };
    burn.onSelect = [](const UiCtx& u) {
        u.ui.beginTargeting("Burn area", "LMB: burn  |  Esc: cancel",
                            [](const UiCtx& v, V3 p) {
                                for (const SquadId& id : v.ui.selectionConst().squads) {
                                    const Squad* s = v.ctx.squads->get(id);
                                    if (!s || s->type != SquadType::Flamethrower) continue;
                                    Command c; c.type = CommandType::Move; c.squads = {id}; c.pos = p; v.out.push(c);
                                }
                            });
    };
    burn.tooltip = [](const UiCtx&) { return std::string("Flamethrowers move onto a point and burn the rotting piles there\n(they also seek piles near their post on their own)."); };
    registerSelectionAction(burn);
    struct Eng { const char* id; const char* action; const char* label; UiIcon icon; const char* key; int order; };
    const Eng eng[4] = {{"sel.eng.wall", "struct.wall", "Wall", UiIcon::Wall, "", 30}, {"sel.eng.gate", "struct.gate", "Gate", UiIcon::Gate, "", 31},
                        {"sel.eng.car", "eng.clearcar", "Clear car", UiIcon::ClearCar, "", 32}, {"sel.eng.undo", "eng.undo", "Undo", UiIcon::Undo, "Ctrl+Z", 33}};
    for (const Eng& e : eng) {
        UiSelectionAction s;
        s.id = e.id; s.label = e.label; s.icon = e.icon; s.hotkeyLabel = e.key; s.order = e.order;
        s.visible = [hasType](const UiCtx& u) { return hasType(u, SquadType::Engineer); };
        const std::string act = e.action;
        s.onSelect = [act](const UiCtx& u) { u.ui.invokeAction(u.app, u.ctx, u.out, act); };
        s.active = [act](const UiCtx& u) { for (const UiAction& a : u.ui.actions()) if (a.id == act && a.active) return a.active(u); return false; };
        registerSelectionAction(s);
    }
    // ---- hover: a parked vehicle with engineers selected (clearing; the structures work adds siphon / disassemble)
    registerHoverProvider("car.clear", [hasType](const UiCtx& u, V3 g, float, float, UiHoverMenu& m) {
        if (!hasType(u, SquadType::Engineer) || !u.ctx.cfg) return false;
        const uint32_t v = u.app.vehicles.parkedAt(g.x, g.z, u.ctx.cfg->engineer.carSearch);
        if (v == UINT32_MAX) return false;
        if (!m.key) {
            float cx, cz, hx, hz, yaw;
            u.app.vehicles.groundBox(v, cx, cz, hx, hz, yaw);
            m.title = "Parked vehicle";
            m.anchor = {cx, g.y + 1.6f, cz};
            m.key = 0x100000000ull | v;
        }
        UiHoverEntry e;
        e.label = "Clear (tow away)"; e.icon = UiIcon::ClearCar; e.cost = u.ctx.cfg->engineer.carPrice;
        e.enabled = !(u.ctx.engineers && u.ctx.engineers->carOrdered(v));
        if (!e.enabled) e.why = "Already being cleared";
        else if (u.ctx.engineers && !u.ctx.engineers->inRange(u.ctx, m.anchor.x, m.anchor.z)) { e.enabled = false; e.why = "Engineers too far away"; }
        const V3 at{m.anchor.x, g.y, m.anchor.z};
        e.onClick = [at](const UiCtx& w) { Command c; c.type = CommandType::ClearCar; c.pos = at; w.out.push(c); };
        m.entries.push_back(e);
        return true;
    });
}

// ---- events -> feed (squad under attack / out of ammo / casualties, breaches) -------------------------------------
void GameUI::watchEvents(const GameContext& ctx) {
    if (!ctx.squads || !ctx.soldiers) return;
    const SoldierPool& P = *ctx.soldiers;
    const size_t n = ctx.squads->squads.size();
    prevFlags_.resize(n, 0); prevAlive_.resize(n, -1); lastAttackNote_.resize(n, -100.0);
    auto centre = [&](const Squad& s) {
        V3 c{}; int k = 0;
        for (const SoldierId& m : s.members) if (P.valid(m) && P.alive(m.index)) { c = c + P.pos[m.index]; ++k; }
        return k ? c * (1.f / (float)k) : c;
    };
    auto name = [](const Squad& s) {
        const char* t = s.type == SquadType::Rifle ? "Rifle squad" : s.type == SquadType::MachineGun ? "MG squad" : s.type == SquadType::Sniper ? "Sniper"
                      : s.type == SquadType::Flamethrower ? "Flamethrowers" : "Engineers";
        char b[48]; std::snprintf(b, sizeof(b), "%s %u", t, s.number); return std::string(b);
    };
    for (size_t k = 0; k < n; ++k) {
        const Squad& s = ctx.squads->squads[k];
        const uint32_t f = s.flags, was = prevFlags_[k];
        const int alive = ctx.squads->aliveMembers(s, P);
        if (!s.deploying && alive > 0) {
            if ((f & SQ_UNDER_ATTACK) && !(was & SQ_UNDER_ATTACK) && now_ - lastAttackNote_[k] > 20.0) {
                notifyAt(name(s) + " under attack", true, now_, centre(s));
                lastAttackNote_[k] = now_;
            }
            if ((f & SQ_OUT_OF_AMMO) && !(was & SQ_OUT_OF_AMMO)) notifyAt(name(s) + " out of ammo", true, now_, centre(s));
            if (prevAlive_[k] > alive) notifyAt(name(s) + (alive ? " lost a soldier" : " wiped out"), true, now_, centre(s));
        }
        prevFlags_[k] = f;
        prevAlive_[k] = alive;
    }
    if (ctx.walls) {
        const auto& R = ctx.walls->rubble();
        if (R.size() > rubbleCount_)
            for (size_t k = rubbleCount_; k < R.size(); ++k)
                if (R[k].t < 2.f) notifyAt("Wall breached", true, now_, {R[k].box.cx, R[k].y, R[k].box.cz});
        rubbleCount_ = R.size();
    }
}

// ---- top bar ------------------------------------------------------------------------------------------------------
void GameUI::drawTopBar(AppState& app, const GameContext& ctx) {
    // v2 (preview core.js resources() + clock()): resources float top-left on a soft corner shade, the clock with the
    // day dial and the three speed tokens sits top-right. No panel, no centred bar.
    const Economy& eco = *ctx.economy;
    const ImGuiIO& io = ImGui::GetIO();
    const float W = io.DisplaySize.x;
    const double funds = std::floor(eco.funding());
    if (fundShown_ < 0) fundShown_ = funds;
    if (funds != fundShown_) {
        if (std::fabs(funds - fundShown_) >= 1.0 && fundFlashT_ < ImGui::GetTime() - 0.5) { fundFlashDir_ = funds > fundShown_ ? 1 : -1; fundFlashT_ = ImGui::GetTime(); }
        fundShown_ = std::fabs(funds - fundShown_) < 2.0 || !app.window ? funds : fundShown_ + (funds - fundShown_) * std::min(1.0, (double)dtUi * 10.0);
    }
    const float flash = std::clamp(1.f - (float)(ImGui::GetTime() - fundFlashT_) / 0.8f, 0.f, 1.f);
    ImFont* FB = hudFontBold() ? hudFontBold() : F;
    // hard text shadow (core.css --shadow: 0 1px 0 #000 + a dark glow)
    auto ftext = [&](ImDrawList* dl, ImFont* f, float px, float x, float y, ImU32 col, const char* t) {
        const float al = ((col >> 24) & 0xFF) / 255.f;
        dl->AddText(f, px * S, ImVec2(x - S, y), IM_COL32(0, 0, 0, (int)(90 * al)), t);
        dl->AddText(f, px * S, ImVec2(x + S, y), IM_COL32(0, 0, 0, (int)(90 * al)), t);
        dl->AddText(f, px * S, ImVec2(x, y - S), IM_COL32(0, 0, 0, (int)(70 * al)), t);
        dl->AddText(f, px * S, ImVec2(x, y + S), IM_COL32(0, 0, 0, (int)(255 * al)), t);
        dl->AddText(f, px * S, ImVec2(x, y), col, t);
    };
    auto group = [](long long v) {
        std::string s = std::to_string(v < 0 ? -v : v);
        for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, ",");
        return (v < 0 ? "-" : "") + s;
    };
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    // ---- top-left resources ------------------------------------------------------------------------------------
    struct Seg { const char* ic; ImU32 icol; std::string v; ImU32 vcol; std::string s; ImU32 scol; const char* tip; int kind = 0; };   // kind: 0 funds 1 troops 2 territory 3 kills
    std::vector<Seg> segs;
    const float inc = eco.incomePerMinute();
    char b[64];
    std::snprintf(b, sizeof(b), inc < 0 ? "\xE2\x88\x92%.0f" : "+%.0f", std::fabs(inc));
    segs.push_back({"funds", kKhaki, money((int)fundShown_), mix(kKhaki, fundFlashDir_ > 0 ? kSand : kBad, flash), b, inc < 0 ? kBad : kOk,
                    "Funds and income per minute", 0});
    int alive = 0, total = 0;
    if (ctx.soldiers) for (uint32_t i = 0; i < (uint32_t)ctx.soldiers->capacity(); ++i) if (ctx.soldiers->used[i]) { ++total; alive += ctx.soldiers->alive(i) ? 1 : 0; }
    segs.push_back({"troops", kSand, std::to_string(alive), kSand, total > alive ? "\xE2\x88\x92" + std::to_string(total - alive) : std::string(), kBad, "Troops alive", 1});
    if (ctx.territory) {
        const float area = ctx.territory->controlledArea();
        if (area > 0.f && area < 1000.f) std::snprintf(b, sizeof(b), "%.0f m\xC2\xB2", area);   // small holdings read in m² (not "0.0 ha")
        else std::snprintf(b, sizeof(b), "%.1f ha", area / 10000.f);
        int threatened = 0, uncleared = 0;
        for (const Region& r : ctx.territory->regions()) { threatened += r.state == RegionState::Threatened; uncleared += r.state == RegionState::Uncleared; }
        char x[48] = "";
        if (threatened) std::snprintf(x, sizeof(x), "%d threatened", threatened);
        else if (uncleared) std::snprintf(x, sizeof(x), "%d to clear", uncleared);
        const ImU32 nc = threatened ? kBad : kAmber;
        segs.push_back({"territory", x[0] ? nc : kOk, b, kSand, x, nc, "Territory held", 2});
    }
    segs.push_back({"kills", kSand, group((long long)eco.kills()), kSand, "", kDim, "Zombies killed", 3});
    // owner R16 #9: where the money comes from, in plain words
    const IncomeBreakdown br = eco.incomeBreakdown();
    const double cfgBounty = ctx.cfg ? ctx.cfg->economy.killReward[0] : 0.0, cfgIncomeHa = ctx.cfg ? ctx.cfg->fort.incomePerHectarePerMin : 0.0;
    const float heldHa = ctx.territory ? ctx.territory->controlledArea() / 10000.f : 0.f;
    auto signedRate = [](double v) {
        char t[32]; std::snprintf(t, sizeof(t), "%s%s/min", v < 0 ? "-" : "+", money((int)std::lround(std::fabs(v))).c_str()); return std::string(t);
    };
    auto resourceTip = [&](int kind) {
        ImFont* tf = hudFontBold() ? hudFontBold() : F;
        if (kind == 0) {
            supplyTipFrame_ = ImGui::GetFrameCount();   // the supply zone is drawn while this tooltip is open
            ImGui::PushFont(tf, hs::fontPx(14.f, S));
            ImGui::TextColored(v4(kKhaki), "Income %s", signedRate(br.totalPerMin).c_str());
            ImGui::PopFont();
            ImGui::TextColored(v4(kSand), "Base %s", signedRate(br.basePerMin).c_str());
            ImGui::TextColored(v4(br.territoryPerMin > 0 ? kOk : kDim), "Territory %s (%.1f ha held)", signedRate(br.territoryPerMin).c_str(), heldHa);
            ImGui::TextColored(v4(br.killsPerMin > 0 ? kOk : kDim), "Kills %s (%llu in the last minute)", signedRate(br.killsPerMin).c_str(),
                               (unsigned long long)br.killsLastMinute);
            if (br.upkeepPerMin > 0) ImGui::TextColored(v4(kAmber), "Upkeep %s (squads deployed)", signedRate(-br.upkeepPerMin).c_str());
            ImGui::Spacing();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 300 * S);
            ImGui::TextColored(v4(kDim), "How to earn more: wall off an area (walls, gates, containers, buildings) and clear it of zombies to hold "
                                         "territory. Kills pay a bounty, in full only near your territory, garrisons and containers, and "
                                         "less the more you kill per minute.%s", ctx.cfg && std::any_of(ctx.cfg->squad.begin(), ctx.cfg->squad.end(), [](const SquadDef& q) { return q.upkeepPerMin > 0; }) ? " Every deployed squad costs upkeep." : "");
            ImGui::TextColored(v4(kFaint), "Held ground pays %s per hectare per minute. A kill pays up to %s (now %.0f %% near supply, %.0f %% far out).",
                               money((int)cfgIncomeHa).c_str(), money((int)cfgBounty).c_str(), 100.0 * br.bountyFactor,
                               100.0 * br.bountyFactor * (ctx.cfg ? ctx.cfg->economy.remoteKillFactor : 1.0));
            ImGui::PopTextWrapPos();
        } else if (kind == 1) {
            ImGui::TextColored(v4(kSand), "Troops alive: %d", alive);
            if (total > alive) ImGui::TextColored(v4(kBad), "%d lost", total - alive);
            ImGui::TextColored(v4(kDim), "Deploy more squads from Units in the bar below (keys 1-7).");
        } else if (kind == 2) {
            int thr = 0, unc = 0;
            for (const Region& r : ctx.territory->regions()) { thr += r.state == RegionState::Threatened; unc += r.state == RegionState::Uncleared; }
            ImGui::TextColored(v4(kSand), "Territory held: %.1f ha", heldHa);
            ImGui::TextColored(v4(kOk), "Pays %s", signedRate(br.territoryPerMin).c_str());
            if (thr) ImGui::TextColored(v4(kBad), "%d area%s threatened: zombies inside, no income until they are cleared.", thr, thr > 1 ? "s" : "");
            if (unc) ImGui::TextColored(v4(kAmber), "%d enclosed area%s still to clear of zombies.", unc, unc > 1 ? "s" : "");
            ImGui::TextColored(v4(kDim), "Wall off an area and clear it of zombies to hold it.\nHeld ground pays %s per hectare per minute.",
                               money((int)cfgIncomeHa).c_str());
        } else {
            ImGui::TextColored(v4(kSand), "Zombies killed: %s", group((long long)eco.kills()).c_str());
            ImGui::TextColored(v4(kDim), "A kill pays up to %s, in full only near your territory, garrisons and containers (%s right now).",
                               money((int)cfgBounty).c_str(), signedRate(br.killsPerMin).c_str());
        }
    };
    bg->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(520 * S, 70 * S), IM_COL32(0, 0, 0, 107), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0));   // edge-tl
    {
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        const float cy = 18 * S;
        float px = 12 * S;
        for (const Seg& s : segs) {
            const float x0 = px;
            if (!hs::icon(dl, s.ic, ImVec2(px + 9 * S, cy), 18 * S, s.icol, true)) dl->AddCircle(ImVec2(px + 9 * S, cy), 6 * S, s.icol, 12, 1.5f * S);
            px += 18 * S + 5 * S;
            const float bump = s.ic == segs[0].ic ? flash * flash : 0.f, vpx = 16.f * (1.f + 0.2f * bump);
            const ImVec2 vs = FB->CalcTextSizeA(vpx * S, FLT_MAX, 0.f, s.v.c_str());
            ftext(dl, FB, vpx, px, cy - vs.y * 0.5f, s.vcol, s.v.c_str());
            px += FB->CalcTextSizeA(16.f * S, FLT_MAX, 0.f, s.v.c_str()).x;
            if (!s.s.empty()) {
                px += 5 * S;
                const ImVec2 ss = tsize(11.f, s.s.c_str());
                ftext(dl, F, 11.f, px, cy - ss.y * 0.5f, s.scol, s.s.c_str());
                px += ss.x;
            }
            if (ImGui::IsMouseHoveringRect(ImVec2(x0, cy - 11 * S), ImVec2(px, cy + 11 * S), false) && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow)) {
                tipBegin(); resourceTip(s.kind); tipEnd();
            }
            px += 18 * S;
        }
        hudRects_.insert(hudRects_.end(), {0.f, 0.f, px, 30 * S});
        // owner R16 #9: low-funds hint when the cheapest squad is out of reach
        int cheapest = -1;
        {
            CommandQueue scratch;
            const UiCtx u{app, ctx, *this, scratch};
            for (const UiAction& A : actions_)
                if (A.category == UiCategory::Units && !A.comingLater && A.cost) {
                    const int c = A.cost(u);
                    if (c > 0 && (cheapest < 0 || c < cheapest)) cheapest = c;
                }
        }
        if (cheapest > 0 && !eco.canAfford(cheapest)) {
            const char* hint = "Low on funds: hold territory or kill zombies to earn more";
            const float hy = 31 * S, hx = 12 * S;
            hs::icon(dl, "funds", ImVec2(hx + 7 * S, hy + 7 * S), 13 * S, kAmber, true);
            const ImVec2 hsz = tsize(12.f, hint);
            ftext(dl, F, 12.f, hx + 18 * S, hy, kAmber, hint);
            const ImVec2 ha(hx, hy - 2 * S), hb(hx + 18 * S + hsz.x, hy + hsz.y + 2 * S);
            hudRects_.insert(hudRects_.end(), {ha.x, ha.y, hb.x, hb.y});
            if (ImGui::IsMouseHoveringRect(ha, hb, false) && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow)) {
                tipBegin();
                ImGui::TextColored(v4(kAmber), "The cheapest squad costs %s; you have %s.", money(cheapest).c_str(), money((int)funds).c_str());
                ImGui::TextColored(v4(kSand), "How to earn more:");
                ImGui::TextColored(v4(kDim), "- Wall off an area (Structures: walls, gates, containers) and clear it of zombies.\n"
                                             "  Held ground pays %s per hectare every minute.", money((int)cfgIncomeHa).c_str());
                ImGui::TextColored(v4(kDim), "- Every zombie killed pays %s.", money((int)cfgBounty).c_str());
                ImGui::TextColored(v4(kDim), "- Base income keeps coming: +%s/min.", money((int)std::lround(br.basePerMin)).c_str());
                tipEnd();
            }
        }
    }
    // ---- top-right clock + speed -------------------------------------------------------------------------------
    const float hours = std::isfinite(app.renderSettings.tod.hours) ? app.renderSettings.tod.hours : 12.f;
    const bool night = hours < 6.f || hours >= 18.f;
    const int day = hudDay(app, ctx);
    char tb[16], db[24];
    std::snprintf(tb, sizeof(tb), "%02d:%02d", (int)hours % 24, (int)((hours - std::floor(hours)) * 60.f));
    const bool hordeNight = ctx.progression ? (ctx.progression->stats().started && ctx.progression->stats().night) : false;
    std::snprintf(db, sizeof(db), hordeNight ? "Night %d" : "Day %d", day);   // R16: nights are dangerous (faster, more hostile zombies)
    const ImVec2 ts = FB->CalcTextSizeA(16.f * S, FLT_MAX, 0.f, tb), ds = tsize(11.f, db);
    const float tokS = 22 * S, gap = 8 * S;
    // owner R21: the game speed is shown left of the buttons while it isn't 1x ("2\xC3\x97", "4\xC3\x97", "1.6\xC3\x97" from +/-)
    char spdTxt[12] = "";
    if (!app.paused && std::fabs(app.simSpeed - 1.f) > 0.01f)
        std::snprintf(spdTxt, sizeof(spdTxt), std::fabs(app.simSpeed - std::round(app.simSpeed)) < 0.05f ? "%.0f\xC3\x97" : "%.1f\xC3\x97", app.simSpeed);
    const float spdW = spdTxt[0] ? tsize(14.f, spdTxt).x + gap : 0.f;
    const float cw = tokS + gap + ts.x + gap + ds.x + gap + 4 * S + spdW + 3 * tokS + 6 * S;
    const ImVec2 ca(W - 12 * S - cw, 8 * S), cb(W - 12 * S, 8 * S + tokS);
    bg->AddRectFilledMultiColor(ImVec2(W - 380 * S, 0), ImVec2(W, 70 * S), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 107), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0));   // edge-tr
    layout_.topBarBottom = 36 * S;   // alerts start at 40, the placement banner at 44 (preview)
    hudRects_.insert(hudRects_.end(), {ca.x, ca.y, cb.x, cb.y});
    if (beginPane("##hud_clock", ImVec2(ca.x - 2 * S, ca.y - 2 * S), ImVec2(cb.x + 2 * S, cb.y + 2 * S))) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float cy = ca.y + tokS * 0.5f;
        float px = ca.x;
        // day dial: progress through the current day (06-18) or night (18-06)
        const float frac = night ? std::fmod(hours + 6.f, 24.f) / 12.f : (hours - 6.f) / 12.f;
        const ImU32 dc = night ? kBlue : kKhaki;
        const ImVec2 dcen(px + tokS * 0.5f, cy);
        hs::ring(dl, dcen, tokS * 0.5f, 3 * S, std::clamp(frac, 0.f, 1.f), dc);
        if (!hs::icon(dl, night ? "moon" : "sun", dcen, 14 * S, dc, false)) dl->AddCircleFilled(dcen, 4 * S, dc, 12);
        if (ImGui::IsMouseHoveringRect(ImVec2(px, ca.y), ImVec2(px + tokS, cb.y))) {
            tipBegin();
            ImGui::TextColored(v4(kSand), "Day %d, %s", day, tb);
            ImGui::TextColored(v4(kDim), "%s", night ? "Night until 06:00" : "Day until 18:00");
            if (hordeNight) ImGui::TextColored(v4(kBad), "At night the dead are faster and more aggressive.");
            tipEnd();
        }
        px += tokS + gap;
        ftext(dl, FB, 16.f, px, cy - ts.y * 0.5f, kSand, tb);
        px += ts.x + gap;
        ftext(dl, F, 11.f, px, cy - ds.y * 0.5f, hordeNight ? kBad : kDim, db);   // night accent
        px += ds.x + gap + 4 * S;
        if (spdTxt[0]) { const ImVec2 sz = FB->CalcTextSizeA(14.f * S, FLT_MAX, 0.f, spdTxt); ftext(dl, FB, 14.f, px, cy - sz.y * 0.5f, kKhaki, spdTxt); px += spdW; }
        const bool fast = !app.paused && app.simSpeed > 1.01f;
        const char* sic[3] = {"pause", "play", "fast"};
        const char* stip[3] = {"Pause / resume  [Space]", "Normal speed (1\xC3\x97)", "Fast: 2\xC3\x97, click again for 4\xC3\x97  [+ / - adjust]"};
        const bool son[3] = {app.paused, !app.paused && !fast, fast};
        for (int k = 0; k < 3; ++k) {
            char id[16]; std::snprintf(id, sizeof(id), "##spd%d", k);
            const ImVec2 ta(px, ca.y), tc2(px + tokS, cb.y);
            bool hov = false;
            if (hit(id, ta, tc2, &hov)) {
                if (k == 0) app.paused = !app.paused;
                else { const bool wasFast = !app.paused && app.simSpeed > 1.01f; app.paused = false;
                       app.simSpeed = k == 1 ? 1.f : (wasFast && app.simSpeed < 3.f ? 4.f : 2.f); }   // fast: 2x, again 4x, again 2x
            }
            const ImGuiID tid = ImGui::GetID(id);
            hoverSound(tid, hov);
            hs::Tok t;
            t.size = 22; t.on = son[k];
            t.lift = hs::tween(tid, hov ? 1.f : 0.f);
            t.press = hov && ImGui::IsMouseDown(0) ? 1.f : 0.f;
            const ImVec2 cc(px + tokS * 0.5f, cy);
            hs::token(dl, cc, t, hs::atlasReady() ? sic[k] : nullptr, S);
            if (!hs::atlasReady()) {
                const ImU32 gc = son[k] ? kInk : kSand; const float r = 4 * S;
                if (k == 0) { dl->AddRectFilled(ImVec2(cc.x - r, cc.y - r), ImVec2(cc.x - r * 0.3f, cc.y + r), gc); dl->AddRectFilled(ImVec2(cc.x + r * 0.3f, cc.y - r), ImVec2(cc.x + r, cc.y + r), gc); }
                else for (int j = 0; j < k; ++j) { const float o = (k == 2 ? (j ? r * 0.5f : -r * 0.9f) : -r * 0.4f); dl->AddTriangleFilled(ImVec2(cc.x + o, cc.y - r), ImVec2(cc.x + o + r, cc.y), ImVec2(cc.x + o, cc.y + r), gc); }
            }
            if (hov) {
                tipBegin();
                ImGui::TextUnformatted(stip[k]);
                if (son[k]) ImGui::TextColored(v4(kDim), "%s", k == 0 ? "Paused now: click to resume" : "On now");
                tipEnd();
            }
            px += tokS + 3 * S;
        }
    }
    ImGui::End();
    // ---- first-play tips (owner R16 #9 + onboarding): CONTEXTUAL. Each tip appears when its situation first comes up
    // (no squad yet, nothing selected, never moved, low ammo, no income, a Humvee to board, a squad aboard, a building),
    // stays at least a few seconds, and is marked seen once done (or after ~18 s). Seen tips are saved in settings.json
    // (HudMenus.cpp), so each shows once per player. The x hides the current tip; "Tips" in Settings turns them off.
    // Windowed only (headless captures unchanged) unless a script forces them ('ui tips on').
    if ((!app.window && !tipsForce_) || tipsOff_ || tool_ != Tool::Select) return;   // the placement banner owns this spot
    static const char* const kTips[9] = {
        "*Deploy a squad:* pick it in the bar below (*1\xE2\x80\x93" "7*), then click a street or a flat roof.",
        "*Select a squad:* click its marker, or press *Ctrl+1*.",
        "*Move:* right-click the ground. *P* switches the pace (auto, run, walk).",
        "*Low on ammo:* drop an *ammo crate* near the squad (*Supplies*), or park it at an *ammo container*.",
        "*Earn more:* engineers build *walls* around an area; once it is cleared, it pays *income* every minute.",
        "*Humvee:* hover it with a squad selected and click *Board*. Right-click the ground to drive.",
        "*Unload:* click seats in the vehicle panel to choose who gets out, then *Unload*.",
        "*Garrison:* click a building, then send the selected squad in (*G*). Upgrade its doors and windows.",
        "*Out of supply:* your squad carries limited ammo. Drop an *ammo container* or build *territory* to keep it supplied.",
    };
    const SoldierPool* SP = ctx.soldiers;
    int nSquads = 0, nMoved = 0; bool lowAmmo = false, unsupplied = false;
    if (ctx.squads && SP) for (const Squad& q : ctx.squads->squads) {
        if (ctx.squads->aliveMembers(q, *SP) <= 0) continue;
        ++nSquads; nMoved += q.order.serial > 0 ? 1 : 0;
        if (!q.deploying && ctx.cfg && crewAmmo(ctx, q, *SP, *ctx.cfg).state >= 2) lowAmmo = true;
        if (supplyWarn(ctx, q)) unsupplied = true;
    }
    const bool anySel = !sel_.squads.empty();
    bool selAboard = false, humvee = false;
    if (ctx.vehicles) {
        for (const GameVehicle& g : ctx.vehicles->all()) humvee = humvee || g.phase == VehiclePhase::Ready;
        for (const SquadId& id : sel_.squads) selAboard = selAboard || ctx.vehicles->vehicleOf(id) >= 0;
    }
    const bool noTerritory = !ctx.territory || ctx.territory->controlledArea() < 1.f;
    auto want = [&](int k) {   // situation for tip k is current
        switch (k) {
        case 0: return nSquads == 0;
        case 1: return nSquads > 0 && !anySel;
        case 2: return anySel && nMoved == 0;
        case 3: return lowAmmo;
        case 4: return ctx.time > 60.0 && noTerritory;
        case 5: return humvee && anySel && !selAboard;
        case 6: return selAboard;
        case 7: return ctx.time > 120.0 && anySel && !selAboard;
        case 8: return unsupplied;
        default: return false;
        }
    };
    auto done = [&](int k) {   // the player did it
        switch (k) {
        case 0: return nSquads > 0;
        case 1: return anySel;
        case 2: return nMoved > 0;
        case 4: return !noTerritory;
        case 5: return selAboard;
        default: return false;
        }
    };
    const double nowT = ctx.time;   // game time: tips pace with play (and with headless captures), pause with the game
    if (tipCur_ >= 0) {
        const double shown = nowT - tipShownAt_;
        if ((done(tipCur_) && shown > 3.0) || shown > 18.0 || shown < -1.0) { tipsSeen_ |= 1u << tipCur_; tipCur_ = -1; }   // < -1: new game
    }
    if (tipCur_ < 0)
        for (int k : {0, 1, 2, 8, 3, 4, 5, 6, 7}) if (!(tipsSeen_ & (1u << k)) && want(k)) { tipCur_ = k; tipShownAt_ = nowT; break; }   // out of supply right after the opening tips
    if (tipCur_ < 0) return;
    const int tipIdx = tipCur_;
    const float tipA = app.window ? std::clamp((float)(nowT - tipShownAt_) / 0.35f, 0.f, 1.f) : 1.f;   // fade in (headless captures: at rest)
    const float alertX0 = W - 12 * S - std::min(hudsz::noticeW * S, W * 0.42f) - 8 * S;
    const float stripH = 26 * S, padX = 10 * S, icW = 18 * S, closeW = 20 * S;
    float tpx = 12.5f;
    float textW = richText(nullptr, 0, 0, tpx, kTips[tipIdx], 0, 0, false);
    const float room = alertX0 - 2 * 12 * S;   // the strip may slide left of centre, never under the alerts
    while (padX * 2 + icW + textW + closeW > room && tpx > 10.f) { tpx -= 0.5f; textW = richText(nullptr, 0, 0, tpx, kTips[tipIdx], 0, 0, false); }
    const float stripW = padX * 2 + icW + textW + closeW;
    if (stripW > room) return;
    const float sy = layout_.topBarBottom + 14 * S;   // below the low-funds line on the left
    float sx = (W - stripW) * 0.5f;
    sx = std::max(12 * S, std::min(sx, alertX0 - stripW));
    const ImVec2 sa(sx, sy), sb(sx + stripW, sy + stripH);
    hudRects_.insert(hudRects_.end(), {sa.x, sa.y, sb.x, sb.y});
    if (beginPane("##hud_tips", sa, sb)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        panel(dl, sa, sb, 0.95f, 5.f);
        const float cy = sy + stripH * 0.5f;
        hs::icon(dl, "info", ImVec2(sx + padX + 7 * S, cy), 14 * S, withA(kKhaki, tipA), true);
        const ImVec2 th = tsize(tpx, "Ag");
        richText(dl, sx + padX + icW, cy - th.y * 0.5f, tpx, kTips[tipIdx], withA(kSand, tipA), withA(kKhaki, tipA));
        // progress dots: tips already seen are gold
        for (int k = 0; k < 8; ++k)
            dl->AddCircleFilled(ImVec2(sx + padX + 3 * S + k * 4.5f * S, sb.y - 3 * S), 1.2f * S, (tipsSeen_ & (1u << k)) || k == tipIdx ? kKhaki : kFaint, 8);
        const ImVec2 xa(sb.x - closeW - 4 * S, sa.y), xb(sb.x, sb.y);
        bool xh = false;
        if (hit("##tips_close", xa, xb, &xh)) { tipsSeen_ |= 1u << tipIdx; tipCur_ = -1; audio::ui("ui_select"); }   // [UI SOUND via D's audio::ui]
        hoverSound(ImGui::GetID("##tips_close"), xh);
        const ImVec2 xc((xa.x + xb.x) * 0.5f, cy);
        const float r = 3.5f * S;
        const ImU32 xcol = xh ? kSand : kDim;
        dl->AddLine(ImVec2(xc.x - r, xc.y - r), ImVec2(xc.x + r, xc.y + r), xcol, 1.6f * S);
        dl->AddLine(ImVec2(xc.x - r, xc.y + r), ImVec2(xc.x + r, xc.y - r), xcol, 1.6f * S);
        if (xh) { tipBegin(); ImGui::TextUnformatted("Got it"); ImGui::TextColored(v4(kDim), "Each tip shows once. Turn tips off in Settings."); tipEnd(); }
    }
    ImGui::End();
}

// ---- notification feed (top right) --------------------------------------------------------------------------------
void GameUI::drawNotices(AppState& app, const GameContext& ctx) {
    const ImGuiIO& io = ImGui::GetIO();
    const float W = io.DisplaySize.x;
    // v2 alert stack (preview screens_b): round tokens on the right edge with a severity ring; the newest (and a hovered
    // one) shows its line to the left of the token; the fixed-size area of hudsz::noticeW x 6 rows never grows.
    const float life = 7.f, rowH = 36 * S, tailLife = 5.f, tokSz = 30.f, w = std::min(hudsz::noticeW * S, W * 0.42f);
    std::vector<const UiNotice*> live;
    for (auto it = notices_.rbegin(); it != notices_.rend() && live.size() < 5; ++it) {
        const float age = (float)(now_ - it->time);
        if (age <= life && age >= -1.f) live.push_back(&*it);
    }
    float y = layout_.topBarBottom + 4 * S;   // preview .b2-alerts: right 12, top 40
    const float x1 = W - 12 * S, x0 = x1 - w;
    auto has = [](const std::string& lo, const char* k) { return lo.find(k) != std::string::npos; };
    if (!live.empty()) {
        hudRects_.insert(hudRects_.end(), {x0, y, x1, y + rowH * (float)live.size()});
        if (beginPane("##hud_feed", ImVec2(x0, y), ImVec2(x1, y + rowH * (float)live.size()))) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            int k = 0;
            for (const UiNotice* n : live) {
                const float age = (float)(now_ - n->time);
                const float a = std::clamp(life - age, 0.f, 1.f);
                std::string lo = n->text;
                for (char& ch : lo) ch = (char)std::tolower((unsigned char)ch);
                const bool attack = has(lo, "attack"), ammo = has(lo, "ammo"), gas = has(lo, "gas");
                const ImU32 sev = n->bad ? hs::kBad : gas ? hs::kToxic : (attack || ammo) ? hs::kWarn : hs::kInfo;
                const char* ic = has(lo, "breach") ? "breach" : attack ? "alert" : ammo ? "bullets" : gas ? "gas"
                               : (has(lo, "killed") || has(lo, "lost")) ? "kia" : has(lo, "built") ? "build"
                               : (has(lo, "drop") || has(lo, "inbound")) ? "airdrop" : has(lo, "territory") ? "flag" : "info";
                char id[16]; std::snprintf(id, sizeof(id), "##n%d", k);
                char sk[40]; std::snprintf(sk, sizeof(sk), "##nslide%.4f", n->time);
                const ImGuiID sid = ImGui::GetID(sk);
                const float slide = 1.f - hs::tween(sid, 1.f, 12.f);   // fresh entries slide in from the right
                const float off = slide * 44 * S;
                const ImVec2 tc(x1 - rowH * 0.5f + off, y + rowH * 0.5f);
                const std::string num = n->repeat > 1 ? "x" + std::to_string(n->repeat) : std::string();
                // hit: the token, plus the text line of the newest entry
                const float tw = w - rowH - 8 * S;   // fixed text room: long lines are cut
                const std::string line = fit(13.f, n->text, tw);
                const ImVec2 ls = tsize(13.f, line.c_str());
                const bool showAlways = k == 0 && age < tailLife;
                const ImVec2 ha(showAlways ? tc.x - rowH * 0.5f - 8 * S - ls.x : tc.x - rowH * 0.5f, y), hb(x1, y + rowH);
                bool hov = false;
                const bool clicked = hit(id, ha, hb, &hov);
                const ImGuiID tid = ImGui::GetID(id);
                hoverSound(tid, hov && n->hasPos);
                hs::Tok t;
                t.size = tokSz; t.round = true;
                t.lift = hs::tween(tid, hov && n->hasPos ? 1.f : 0.f);
                t.press = hov && n->hasPos && ImGui::IsMouseDown(0) ? 1.f : 0.f;
                t.ring = 1.f; t.ringCol = withA(sev, a);
                t.num = num.empty() ? nullptr : num.c_str();
                if (a > 0.05f) hs::token(dl, tc, t, ic, S);
                if (showAlways || hov) {
                    const float lx = tc.x - tokSz * 0.5f * S - 10 * S - ls.x;
                    text(dl, lx, y + (rowH - ls.y) * 0.5f, withA(kSand, std::min(a, std::clamp((tailLife - age) * 2.f, 0.f, 1.f)) * (1.f - slide)), 13.f, line.c_str());
                }
                if (n->hasPos && clicked) app.camera.setGoalTarget(n->pos);
                if (hov) {
                    tipBegin();
                    if (!showAlways) ImGui::TextUnformatted(n->text.c_str());
                    if (n->hasPos) ImGui::TextColored(v4(kDim), "Click: move the camera there");
                    tipEnd();
                }
                y += rowH;
                ++k;
            }
        }
        ImGui::End();
    }
    // squads outside the simulated window (B1 limitation, GAMEPLAY_ARCHITECTURE 3.6): a persistent amber line
    if (ctx.horde && ctx.squads && ctx.soldiers) {
        int out = 0;
        for (const Squad& s : ctx.squads->squads) {
            V3 c{}; int a = 0;
            for (const SoldierId& m : s.members) if (ctx.soldiers->valid(m) && ctx.soldiers->alive(m.index)) { c = c + ctx.soldiers->pos[m.index]; ++a; }
            if (a && !ctx.horde->simulated(c.x / a, c.z / a)) ++out;
        }
        if (out) {
            char t[96];
            std::snprintf(t, sizeof(t), "%d squad%s too far out, holding position", out, out > 1 ? "s are" : " is");
            ImDrawList* dl = ImGui::GetForegroundDrawList();
            const ImVec2 ts = tsize(12.5f, t);
            const float x = x1 - ts.x - 12 * S;
            hs::icon(dl, "alert", ImVec2(x - 10 * S, y + 4 * S + ts.y * 0.5f), 14 * S, kAmber, true);   // v2: frameless, shadowed
            text(dl, x, y + 4 * S, kAmber, 12.5f, t);
        }
    }
}

// ---- command bar (bottom centre) ----------------------------------------------------------------------------------
void GameUI::drawBuildBar(AppState& app, const GameContext& ctx, CommandQueue& out) {
    // v2 dock (preview core.js dock(), core.css .dock): 412 x 92 at bottom 8; category tabs on top (only the open one
    // shows its name), a fixed 7-slot strip of 46 pt tokens with the price under each, scroll arrows when it overflows.
    const ImGuiIO& io = ImGui::GetIO();
    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    const UiCtx u{app, ctx, *this, out};
    const int nCat = (int)UiCategory::Count;
    const float cardW = hudsz::cardW * S, cardH = hudsz::cardH * S, gap = hudsz::cardGap * S, tabH = 24 * S, arrowW = 14 * S, margin = 8 * S;
    static const char* const kTabIc[] = {"helmet", "wall", "ammo", "wrench", "vehicle", "bomber", "info", "info"};
    static const char* const kTabNm[] = {"Units", "Structures", "Supplies", "Engineering", "Vehicles", "Abilities", "", ""};
    int counts[8] = {};
    for (const UiAction& a : actions_) counts[(int)a.category]++;
    float tabW[8] = {}, tabsW = 0;
    if (!tabShown(tab_)) tab_ = UiCategory::Units;
    for (int c = 0; c < nCat && c < 8; ++c) {
        if (!tabShown((UiCategory)c)) continue;   // hidden: no width, not drawn
        tabW[c] = 16 * S + 16 * S + ((UiCategory)c == tab_ ? 5 * S + tsize(12.f, kTabNm[c]).x : 0.f);
        tabsW += tabW[c] + (c ? 2 * S : 0.f);
    }
    std::vector<const UiAction*> cards;
    for (const UiAction& a : actions_) if (a.category == tab_) cards.push_back(&a);
    const int n = (int)cards.size();
    const float cardsW = n * cardW + std::max(0, n - 1) * gap;
    const float barW = std::min(W - 2 * margin, hudsz::dockW * S), barH = hudsz::dockH * S;
    const ImVec2 a((W - barW) * 0.5f, H - margin - barH), c(a.x + barW, H - margin);
    layout_.barX0 = a.x; layout_.barY0 = a.y; layout_.barX1 = c.x; layout_.barY1 = c.y;
    hudRects_.insert(hudRects_.end(), {a.x, a.y, c.x, c.y});
    const float viewX0 = a.x + 18 * S, viewX1 = c.x - 18 * S;   // .dock .row: left 18, right 18 (strip padding 3)
    const bool scroll = cardsW + 6 * S > viewX1 - viewX0;
    const float maxScroll = std::max(0.f, cardsW + 6 * S - (viewX1 - viewX0));
    // reveal a card chosen by hotkey
    if (!revealId_.empty()) {
        for (int k = 0; k < n; ++k)
            if (cards[(size_t)k]->id == revealId_) {
                const float l = k * (cardW + gap), r = l + cardW + 6 * S;
                if (l < barScrollGoal_) barScrollGoal_ = l;
                if (r > barScrollGoal_ + (viewX1 - viewX0)) barScrollGoal_ = r - (viewX1 - viewX0);
            }
        revealId_.clear();
    }
    barScrollGoal_ = std::clamp(barScrollGoal_, 0.f, maxScroll);
    barScroll_ = app.window ? approach(barScroll_, barScrollGoal_, 14.f) : barScrollGoal_;
    tabAnim_ = app.window ? approach(tabAnim_, 1.f, 10.f) : 1.f;
    if (beginPane("##hud_bar", a, c)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImGui::GetBackgroundDrawList()->AddRectFilledMultiColor(ImVec2(0, H - 120 * S), ImVec2(W, H), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0),
                                                                IM_COL32(0, 0, 0, 97), IM_COL32(0, 0, 0, 97));   // edge-b
        // ---- category tabs: icon only, the open one icon + name on a glass chip
        float tx = a.x + (barW - tabsW) * 0.5f;
        for (int k = 0; k < nCat && k < 8; ++k) {
            const UiCategory cat = (UiCategory)k;
            if (!tabShown(cat)) continue;
            const ImVec2 ta(tx, a.y), tb(tx + tabW[k], a.y + tabH);
            char id[16]; std::snprintf(id, sizeof(id), "##tab%d", k);
            bool hov = false;
            if (hit(id, ta, tb, &hov) && tab_ != cat) { tab_ = cat; tabAnim_ = 0.f; barScrollGoal_ = barScroll_ = 0.f; audio::ui("ui_tab"); }   // [SOUND HOOK]
            const bool sel = tab_ == cat;
            const bool later = counts[k] > 0 && std::all_of(actions_.begin(), actions_.end(), [&](const UiAction& x) { return x.category != cat || x.comingLater; });
            if (sel) dl->AddRectFilled(ta, tb, withA(kBg, 0.8f / (205.f / 255.f)), 3 * S);
            const ImU32 col = withA(kSand, later && !sel ? 0.45f : 1.f);
            const ImVec2 ic(ta.x + 8 * S + 8 * S, ta.y + tabH * 0.5f);
            if (!hs::icon(dl, kTabIc[k], ic, 16 * S, col, !sel)) dl->AddCircle(ic, 5 * S, col, 12, 1.5f * S);
            if (sel) { const ImVec2 ls = tsize(12.f, kTabNm[k]); text(dl, ic.x + 8 * S + 5 * S, ta.y + (tabH - ls.y) * 0.5f, kSand, 12.f, kTabNm[k], false); }
            if (hov) {
                tipBegin();
                ImGui::TextColored(v4(kSand), "%s", kTabNm[k]);
                ImGui::SameLine(); ImGui::TextColored(v4(kKhaki), "[Tab / Shift+Tab]");
                ImGui::TextColored(v4(kDim), "%s", sel ? "Open now" : "Click: show these cards");
                if (later) ImGui::TextColored(v4(kBad), "Coming later");
                tipEnd();
            }
            hoverSound(ImGui::GetID(id), hov && !sel);
            tx += tabW[k] + 2 * S;
        }
        // ---- cards
        const float cy0 = a.y + 30 * S;
        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && io.MouseWheel != 0.f && scroll)
            barScrollGoal_ = std::clamp(barScrollGoal_ - io.MouseWheel * (cardW + gap), 0.f, maxScroll);
        if (scroll) {
            for (int side = 0; side < 2; ++side) {
                const ImVec2 aa(side ? c.x - arrowW : a.x, a.y + 33 * S), bb(aa.x + arrowW, aa.y + 46 * S);
                const bool can = side ? barScrollGoal_ < maxScroll - 0.5f : barScrollGoal_ > 0.5f;
                bool hov = false;
                if (hit(side ? "##right" : "##left", aa, bb, &hov) && can)
                    barScrollGoal_ = std::clamp(barScrollGoal_ + (side ? 1.f : -1.f) * (cardW + gap), 0.f, maxScroll);
                const float mx = (aa.x + bb.x) * 0.5f, my = (aa.y + bb.y) * 0.5f, r = 4 * S;
                const ImU32 col = withA(kSand, can ? 1.f : 0.15f);
                if (side) { dl->AddLine(ImVec2(mx - r * 0.5f, my - r), ImVec2(mx + r * 0.5f, my), col, 2 * S); dl->AddLine(ImVec2(mx + r * 0.5f, my), ImVec2(mx - r * 0.5f, my + r), col, 2 * S); }
                else { dl->AddLine(ImVec2(mx + r * 0.5f, my - r), ImVec2(mx - r * 0.5f, my), col, 2 * S); dl->AddLine(ImVec2(mx - r * 0.5f, my), ImVec2(mx + r * 0.5f, my + r), col, 2 * S); }
            }
        }
        dl->PushClipRect(ImVec2(viewX0, cy0 - 3 * S), ImVec2(viewX1, cy0 + cardH + 2 * S), true);
        const float fade = tabAnim_, lift = (1.f - tabAnim_) * 8 * S;
        // left-aligned (slot k = number key k+1), scrolled when they do not fit
        const float startX = viewX0 + 3 * S - (scroll ? barScroll_ : 0.f);
        for (int k = n; k < hudsz::barCards; ++k) {   // empty slots keep the 7-slot strip
            const ImVec2 ec(startX + k * (cardW + gap) + cardW * 0.5f, cy0 + 26 * S);
            dl->AddRectFilled(ImVec2(ec.x - 21 * S, ec.y - 21 * S), ImVec2(ec.x + 21 * S, ec.y + 21 * S), IM_COL32(0, 0, 0, 46), 4 * S);
            dl->AddRect(ImVec2(ec.x - 21 * S, ec.y - 21 * S), ImVec2(ec.x + 21 * S, ec.y + 21 * S), IM_COL32(255, 255, 255, 18), 4 * S, 0, S);
        }
        for (int k = 0; k < n; ++k) {
            const UiAction& A = *cards[(size_t)k];
            const float x = startX + k * (cardW + gap);
            if (x + cardW < viewX0 - 1 || x > viewX1 + 1) continue;
            std::string why;
            const int cost = A.cost ? A.cost(u) : -1;
            bool en = !A.comingLater && (!A.enabled || A.enabled(u, &why));
            const bool afford = cost < 0 || ctx.economy->canAfford(cost);
            if (en && !afford) { en = false; why = "Not enough funds"; }
            const bool act = A.active && A.active(u);
            const ImVec2 ka(std::max(x, viewX0), cy0 + lift), kb(std::min(x + cardW, viewX1), cy0 + cardH + lift);
            char id[64]; std::snprintf(id, sizeof(id), "##card_%s", A.id.c_str());
            bool hov = false;
            if (hit(id, ka, kb, &hov) && A.onSelect) { audio::uiAction(A.id, en); if (en) A.onSelect(u); }   // [SOUND HOOK]
            const bool tipForced = !forceTip.empty() && forceTip == A.id;
            // v2 token: icon + number key + price; the name lives in the tooltip
            const ImGuiID tid = ImGui::GetID(id);
            hoverSound(tid, hov && en);
            if (hov && ImGui::IsMouseClicked(0)) hs::kick(tid);
            if (act && !wasActive_.count(A.id)) hs::kick(tid);
            if (act) wasActive_.insert(A.id); else wasActive_.erase(A.id);
            hs::Tok t;
            t.size = 42; t.on = act; t.off = !en;
            if (A.cooldown) { const float cd = A.cooldown(u); if (cd >= 0.f && cd < 1.f) { t.ring = cd; t.ringCol = kKhaki; } }   // R20: recharge ring
            t.lift = hs::tween(tid, hov && en ? 1.f : 0.f);
            t.press = hov && ImGui::IsMouseDown(0) ? 1.f : 0.f;
            const float pl = hs::pulse(tid, 0.32f);
            if (en) t.pop = pl; else t.shake = pl;
            const int dg = digitOf(A);
            const std::string keyLab = dg ? std::to_string(dg) : std::string();
            const std::string bdg = A.badge ? A.badge(u) : std::string();
            t.key = A.comingLater || keyLab.empty() ? nullptr : keyLab.c_str();
            t.num = bdg.empty() ? nullptr : bdg.c_str();
            const ImVec2 tc(x + cardW * 0.5f, cy0 + 26 * S + lift);
            if (fade > 0.05f) hs::token(dl, tc, t, A.painter || !hs::atlasReady() ? nullptr : hs::iconName(A.icon), S);
            if (fade > 0.05f && !A.painter && !hs::atlasReady()) drawUiIcon(dl, A.icon, tc.x, tc.y, 26 * S, en, A.accent);   // no atlas: flat glyph
            if (A.painter && fade > 0.05f) A.painter(dl, tc.x, tc.y, 26 * S, en);
            const float by = cy0 + 52 * S + lift;
            std::string cs = A.comingLater ? std::string("soon") : cost > 0 ? money(cost) : cost == 0 ? std::string("free") : std::string();
            if (!cs.empty()) {
                const ImVec2 sz = tsize(11.f, cs.c_str());
                text(dl, tc.x - sz.x * 0.5f, by, withA(A.comingLater ? kFaint : afford ? kKhaki : kBad, fade), 11.f, cs.c_str());
            }
            if ((hov || tipForced) && (fade > 0.5f)) {
                ImGui::SetNextWindowPos(ImVec2(std::max(6 * S, x), a.y - 6 * S), ImGuiCond_Always, ImVec2(0.f, 1.f));   // always above the whole dock (tabs included), never over HUD chrome
                tipBegin();
                ImGui::PushFont(F, hs::fontPx(14.f, S));
                ImGui::TextColored(v4(kSand), "%s", A.label.c_str());
                ImGui::PopFont();
                if (cost >= 0 || !keyLab.empty()) {
                    // custom combos a feature handles itself ("Ctrl+Z") are listed next to the number key
                    std::string keys = keyLab;
                    if (A.hotkeyLabel.find('+') != std::string::npos) keys += (keys.empty() ? "" : " / ") + A.hotkeyLabel;
                    ImGui::SameLine();
                    ImGui::TextColored(v4(kKhaki), "%s%s%s%s", cost >= 0 ? money(cost).c_str() : "", A.costSuffix.c_str(), keys.empty() ? "" : "   [",
                                       keys.empty() ? "" : (keys + "]").c_str());
                }
                if (A.tooltip) { const std::string t = A.tooltip(u); ImGui::PushStyleColor(ImGuiCol_Text, v4(kDim)); ImGui::TextUnformatted(t.c_str()); ImGui::PopStyleColor(); }
                if (!en && !A.comingLater) ImGui::TextColored(v4(kBad), "%s", why.empty() ? "Not available right now" : why.c_str());
                tipEnd();
            }
        }
        dl->PopClipRect();
    }
    ImGui::End();
}

// ---- selection panel (left column, above the command bar unless it fits beside it) --------------------------------
void GameUI::drawSelection(AppState& app, const GameContext& ctx, CommandQueue& out) {
    const ImGuiIO& io = ImGui::GetIO();
    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    const float pw = std::min(hudsz::selW * S, W - 24 * S), px = 12 * S;   // preview .sel: left 12, bottom 10, 336 x 92
    // beside the bar when the left column is clear of it, else stacked above it
    const bool beside = px + pw + 8 * S < layout_.barX0;
    const float bottom = beside ? H - 10 * S : layout_.barY0 - 8 * S;
    layout_.panelX = px;
    layout_.panelMaxW = pw;
    layout_.panelBottom = bottom;
    if (sel_.squads.empty() || !ctx.squads || !ctx.soldiers) { panelAnim_ = 0.f; drawVehiclePanel(app, ctx, out); return; }   // airdrop markers draw with no selection too
    panelAnim_ = app.window ? approach(panelAnim_, 1.f, 12.f) : 1.f;
    const SoldierPool& P = *ctx.soldiers;
    const BalanceConfig& cfg = *ctx.cfg;
    const UiCtx u{app, ctx, *this, out};
    std::vector<const Squad*> sq;
    for (const SquadId& id : sel_.squads) if (const Squad* s = ctx.squads->get(id)) sq.push_back(s);
    if (sq.empty()) return;
    const bool detail = sq.size() == 1;
    const float pad = 0.f, actH = 28 * S;
    std::vector<const UiSelectionAction*> acts;
    for (const UiSelectionAction& a : selActions_) if (!a.visible || a.visible(u)) acts.push_back(&a);
    // action buttons flow into rows
    const float abH = actH, abGap = 4 * S;
    std::vector<float> abW;
    auto layoutRows = [&](bool compact) {
        abW.clear();
        for (const UiSelectionAction* a : acts)
            abW.push_back(compact ? (a->icon != UiIcon::None ? 28 * S : tsize(11.5f, a->label.c_str()).x + 14 * S)
                                  : (a->icon != UiIcon::None ? 18 * S : 0) + tsize(11.5f, a->label.c_str()).x + 14 * S +
                                        (a->hotkeyLabel.empty() ? 0 : tsize(10.f, a->hotkeyLabel.c_str()).x + 8 * S));
        int rows = acts.empty() ? 0 : 1;
        float x = 0;
        for (float w : abW) { if (x > 0 && x + w > pw - 2 * pad) { ++rows; x = 0; } x += w + abGap; }
        return rows;
    };
    // fixed size (owner round 15 #2): header + a list area of hudsz::selRows member rows (multi: selSumRows summary rows)
    // + hudsz::selActRows rows of buttons; more buttons than fit -> compact icon buttons (label in the tooltip)
    const bool compactActs = true;   // v2: the action row is icon tokens (label + key in the tooltip)
    layoutRows(true);
    const size_t maxSum = (size_t)hudsz::selSumRows;
    const size_t shown = detail ? 1 : sq.size() > maxSum ? maxSum - 1 : sq.size();
    const float h = 92 * S;
    const float slide = (1.f - panelAnim_) * -30 * S;
    const ImVec2 a(px + slide, bottom - h), c(px + pw + slide, bottom);
    layout_.panelBottom = a.y - 6 * S;
    hudRects_.insert(hudRects_.end(), {a.x, a.y, c.x, c.y});
    auto stateOf = [](const Squad& s, ImU32& col) {
        const uint32_t f = s.flags;
        col = s.deploying ? kSand : (f & SQ_UNDER_ATTACK) ? kBad : (f & SQ_ENGAGED) ? kAmber : (f & SQ_RESUPPLYING) ? kBlue : (f & SQ_MOVING) ? kOk : kDim;
        return s.deploying ? "DEPLOYING" : (f & SQ_UNDER_ATTACK) ? "UNDER ATTACK" : (f & SQ_ENGAGED) ? "ENGAGING" : (f & SQ_RESUPPLYING) ? "RESUPPLYING"
             : (f & SQ_MOVING) ? "MOVING" : "HOLDING";
    };
    auto icon = [](SquadType t) {
        return t == SquadType::Rifle ? UiIcon::Rifle : t == SquadType::MachineGun ? UiIcon::MachineGun : t == SquadType::Sniper ? UiIcon::Sniper
             : t == SquadType::Flamethrower ? UiIcon::Flamethrower : UiIcon::Engineer;
    };
    auto glyphOf = [](const Squad& s) {   // state glyph (preview TTZ.STATE)
        const uint32_t f = s.flags;
        return s.deploying ? "airdrop" : (f & SQ_UNDER_ATTACK) ? "alert" : (f & SQ_ENGAGED) ? "target" : (f & SQ_RESUPPLYING) ? "ammo"
             : (f & SQ_MOVING) ? "run" : "halt";
    };
    auto wordOf = [](const char* st) {   // "UNDER ATTACK" -> "Under attack"
        std::string w = st;
        for (size_t k = 1; k < w.size(); ++k) w[k] = (char)std::tolower((unsigned char)w[k]);
        return w;
    };
    auto avgOf = [&](const Squad& s, float& hp, float& am) {   // average health / ammo of the living members
        hp = 0; am = 0; int n = 0;
        for (const SoldierId& m : s.members) {
            if (!P.valid(m) || !P.alive(m.index)) continue;
            const size_t c2 = (size_t)P.cls[m.index];
            hp += std::clamp(P.health[m.index] / std::max(1.f, cfg.soldier[c2].health), 0.f, 1.f);
            am += std::clamp((float)(P.mag[m.index] + P.reserve[m.index]) / (float)std::max(1, cfg.weapon[c2].magazine + cfg.weapon[c2].reserve), 0.f, 1.f);
            ++n;
        }
        if (n) { hp /= n; am /= n; }
        return n;
    };
    ImFont* FB = hudFontBold() ? hudFontBold() : F;
    // a word with a leading icon, shadowed; returns the x after it
    auto iconWord = [&](ImDrawList* dl, float x, float y, const char* ic, ImU32 col, const char* t) {
        hs::icon(dl, ic, ImVec2(x + 6.5f * S, y + 7 * S), 13 * S, col, true);
        x += 16 * S;
        text(dl, x, y, col, 12.f, t);
        return x + tsize(12.f, t).x + 10 * S;
    };
    static std::vector<ImGuiID> seenTok, seenNow;   // member / squad tokens seen last frame (pop on first sight)
    seenNow.clear();
    auto firstSight = [&](ImGuiID id) {
        seenNow.push_back(id);
        if (app.window && std::find(seenTok.begin(), seenTok.end(), id) == seenTok.end()) hs::kick(id);
    };
    if (beginPane("##hud_sel", a, c)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        // v2: no frame; an edge shade in the corner and a faint glass behind the counters
        float y = a.y + pad;
        const float listEnd = c.y - abH;
        if (detail) {
            const Squad& s = *sq[0];
            const int alive = ctx.squads->aliveMembers(s, P);
            float ahp = 0, aam = 0;
            avgOf(s, ahp, aam);
            // ---- header: big squad counter (ring = average health, number = squad), name, state word + warnings
            char t[64];
            std::snprintf(t, sizeof(t), "%u", s.number);
            hs::Tok ht; ht.size = 52; ht.round = true; ht.ring = alive ? ahp : 0.f; ht.num = t;
            const ImVec2 hc(a.x + 26 * S, a.y + 26 * S);
            hs::token(dl, hc, ht, hs::iconName(icon(s.type)), S);
            const std::string nmS = squadLabel(ctx, s);
            const char* nm = nmS.c_str();
            const float nx = a.x + 62 * S;
            hs::textShadow(dl, FB, 14.f * S, ImVec2(nx, a.y + 2 * S), kSand, nm);
            const float sx = nx + FB->CalcTextSizeA(14.f * S, FLT_MAX, 0.f, nm).x + 16 * S;   // R16: clear gap between name and state
            ImU32 sc;
            const char* st = stateOf(s, sc);
            float wx = iconWord(dl, sx, a.y + 3 * S, glyphOf(s), sc, wordOf(st).c_str());
            // owner R16 #16: read from the members' magazines / reserves, not the squad flags
            const SquadAmmo sa = s.deploying ? SquadAmmo{} : crewAmmo(ctx, s, P, cfg);
            // GAME_DESIGN 2a: out of the supply zone -> "Out of supply" (the token's red badge says no ammo in reach); inside
            // the zone, low ammo with nothing in reach says so instead of "Low ammo"
            const bool far = supplyWarn(ctx, s), dryNoSupply = sa.state >= 2 && noSupplyInReach(ctx, s);
            const bool sayNoAmmo = dryNoSupply && !far;
            const char* ammoWord = sa.state == 3 && !sayNoAmmo ? "Out of ammo" : sa.state == 2 && !sayNoAmmo ? "Low ammo" : sa.state == 1 ? "Reloading" : nullptr;
            if (ammoWord) {
                const float ax0 = wx - 2 * S;
                wx = iconWord(dl, ax0, a.y + 3 * S, sa.state == 1 ? "reload" : "bullets", sa.state == 3 ? kBad : sa.state == 2 ? kAmber : kDim, ammoWord);
                if (ImGui::IsMouseHoveringRect(ImVec2(ax0, a.y), ImVec2(wx - 8 * S, a.y + 18 * S))) {
                    tipBegin();
                    ImGui::TextColored(v4(kSand), "Squad ammo %d of %d rounds (%d%%)", sa.rounds, sa.full, (int)std::lround(sa.frac * 100.f));
                    ImGui::TextColored(v4(kDim), "%s", sa.state == 3 ? "Every soldier is empty. Place an ammo container or call a drop (Supplies)."
                                                     : sa.state == 2 ? "Running low. Soldiers fetch rounds from ammo containers and drops (Supplies)."
                                                                     : "Reloading from their reserve.");
                    tipEnd();
                }
            }
            if (s.flags & SQ_GAS) wx = iconWord(dl, wx - 2 * S, a.y + 3 * S, "gas", hs::kToxic, "Gas");
            {   // GAME_DESIGN 2a: outside the supply zone kills pay less; low ammo with no ammo point in reach
                if (far || sayNoAmmo) {
                    const float ox0 = wx - 2 * S;
                    wx = iconWord(dl, ox0, a.y + 3 * S, far ? "alert" : "ammo", far ? kAmber : kBad,
                                  far ? "Out of supply" : sa.state == 3 ? "Out of ammo, none in reach" : "No ammo in reach");
                    if (ImGui::IsMouseHoveringRect(ImVec2(ox0, a.y), ImVec2(wx - 8 * S, a.y + 18 * S))) {
                        tipBegin();
                        if (far) ImGui::TextColored(v4(kAmber), "Out of supply: kills pay less, no resupply");
                        if (far) ImGui::TextColored(v4(kDim), "Kills pay %d%% outside the supply zone (%.0f m around your territory, garrisons and containers).",
                                                    (int)std::lround(100.0 * (ctx.cfg ? ctx.cfg->economy.remoteKillFactor : 0.25)),
                                                    ctx.cfg ? ctx.cfg->economy.supplyZoneRadius : 100.f);
                        if (dryNoSupply) ImGui::TextColored(v4(kBad), "Low on ammo and no container or drop within %.0f m: place one nearby (Supplies) or move back.",
                                                            cfg.soldier[(size_t)cfg.squad[(size_t)s.type].cls].resupplySearchRadius);
                        tipEnd();
                    }
                }
                if (dryNoSupply) noAmmoBadge(dl, ImVec2(hc.x - 18 * S, hc.y + 18 * S), S);
            }
            // ---- members: small round counters with a health ring and an ammo line; scrolls by rows past the fixed area
            // owner R16: rings never crammed: clear gap ~0.45 x the ring's outer diameter (token 22 + ring 2 x 4 = 30 -> gap 14)
            const float tokS = 22 * S, pitchX = 44 * S, pitchY = 40 * S;
            const float listY0 = a.y + 22 * S, listY1 = listEnd - 4 * S;
            const int cols = std::max(1, (int)((pw - 64 * S + (pitchX - tokS)) / pitchX));
            const int rows = ((int)s.members.size() + cols - 1) / cols;
            // the last row only needs the token + ring + ammo line, not a full pitch: one row never scrolls
            const float maxScroll = std::max(0.f, (rows - 1) * pitchY + tokS + 12 * S - (listY1 - listY0));
            if (maxScroll > 0.f && ImGui::IsMouseHoveringRect(ImVec2(a.x, listY0), ImVec2(c.x, listY1)) && io.MouseWheel != 0.f)
                selScroll_ -= io.MouseWheel * pitchY;
            selScroll_ = std::clamp(selScroll_, 0.f, maxScroll);
            dl->PushClipRect(ImVec2(a.x, listY0 - 4 * S), ImVec2(c.x, listY1), true);
            int idx = 0;
            for (const SoldierId& m : s.members) {
                const int col = idx % cols, row = idx / cols;
                ++idx;
                if (!P.valid(m)) continue;
                const uint32_t i = m.index;
                const size_t k = (size_t)P.cls[i];
                const bool dead = !P.alive(i);
                const float hp = dead ? 0.f : std::clamp(P.health[i] / std::max(1.f, cfg.soldier[k].health), 0.f, 1.f);
                const int full = cfg.weapon[k].magazine + cfg.weapon[k].reserve;
                const float am = std::clamp((float)(P.mag[i] + P.reserve[i]) / (float)std::max(1, full), 0.f, 1.f);
                const ImVec2 mc(a.x + 64 * S + tokS * 0.5f + col * pitchX, listY0 + tokS * 0.5f + row * pitchY - selScroll_);
                if (mc.y + tokS < listY0 || mc.y - tokS > listY1) continue;
                char id[32]; std::snprintf(id, sizeof(id), "##mem%u", i);
                const ImVec2 ma(mc.x - tokS * 0.5f, std::max(listY0, mc.y - tokS * 0.5f)), mb(mc.x + tokS * 0.5f, std::min(listY1, mc.y + tokS * 0.5f + 6 * S));
                bool hov = false;
                if (mb.y > ma.y + 1) hit(id, ma, mb, &hov);
                const ImGuiID tid = ImGui::GetID(id);
                firstSight(tid);
                hs::Tok mt; mt.size = 22; mt.round = true;
                mt.ring = dead ? 0.f : hp; mt.ringCol = !dead && P.wounded[i] ? kBad : 0;
                mt.lift = hs::tween(tid, hov ? 1.f : 0.f);
                mt.pop = hs::pulse(tid, 0.32f);
                const char* ic = dead ? "kia" : hs::iconName(s.type == SquadType::Engineer ? UiIcon::Engineer : icon(s.type));
                hs::token(dl, mc, mt, ic, S);
                if (dead) dl->AddCircleFilled(mc, tokS * 0.5f + 2 * S, withA(kInk, 0.5f));   // KIA: dimmed tombstone
                else {   // ammo line (amber when low, red when empty)
                    const float ly = mc.y + tokS * 0.5f + 3 * S - 2.f * mt.lift * S, lw = 22 * S;
                    const ImU32 ac = am <= 0.f ? kBad : am < cfg.soldier[k].lowAmmoFraction ? kAmber : kDim;
                    bar(dl, mc.x - lw * 0.5f, ly, lw, 3.f * S, am, ac);
                    if (P.tired[i]) hs::icon(dl, "stamina", ImVec2(mc.x + tokS * 0.42f, mc.y - tokS * 0.42f), 10 * S, kAmber, true);
                }
                if (hov) {   // name, state, ammo, stamina
                    tipBegin();
                    ImGui::PushFont(FB, hs::fontPx(14.f, S));
                    ImGui::TextColored(v4(dead ? kBad : kSand), "%s", s.type == SquadType::Engineer ? "Engineer" : className(P.cls[i]));
                    ImGui::PopFont();
                    if (dead) ImGui::TextColored(v4(kBad), "KIA");
                    else {
                        ImGui::SameLine();
                        ImGui::TextColored(v4(kDim), "%s%s%s", stateName(P.state[i]), P.runner[i] ? " (runner)" : "", P.wounded[i] ? " (wounded)" : "");
                        const bool dry = P.mag[i] + P.reserve[i] == 0;
                        ImGui::TextColored(v4(dry ? kBad : am < cfg.soldier[k].lowAmmoFraction ? kAmber : kSand), "Ammo %d | %d   (magazine | reserve)%s",
                                           P.mag[i], P.reserve[i], dry ? "   empty" : P.state[i] == SoldierState::Reloading ? "   reloading" : "");
                        if (P.carry[i] > 0) ImGui::TextColored(v4(kDim), "Carrying %d rounds for the squad", P.carry[i]);
                        ImGui::TextColored(v4(P.tired[i] ? kAmber : kDim), "Health %d%%   Stamina %d%%", (int)std::lround(hp * 100.f),
                                           (int)std::lround(std::clamp(P.stamina[i] / std::max(1.f, cfg.stamina.max), 0.f, 1.f) * 100.f));
                    }
                    tipEnd();
                }
            }
            dl->PopClipRect();
            if (maxScroll > 0.f) {   // scroll indicator
                const float th = (listY1 - listY0) * (listY1 - listY0) / (listY1 - listY0 + maxScroll);
                const float ty = listY0 + (listY1 - listY0 - th) * (selScroll_ / maxScroll);
                dl->AddRectFilled(ImVec2(c.x - 4 * S, ty), ImVec2(c.x - 2 * S, ty + th), kFaint, S);
            }
            y = listEnd;
        } else {
            char t[64];
            int alive = 0, total = 0, attacked = 0;
            for (const Squad* s : sq) {
                alive += ctx.squads->aliveMembers(*s, P); total += (int)s->members.size();
                if (s->flags & SQ_UNDER_ATTACK) ++attacked;
            }
            std::snprintf(t, sizeof(t), "%d squads", (int)sq.size());
            hs::textShadow(dl, FB, 16.f * S, ImVec2(a.x + pad, y + 2 * S), kSand, t);
            float wx = a.x + pad + FB->CalcTextSizeA(16.f * S, FLT_MAX, 0.f, t).x + 12 * S;
            std::snprintf(t, sizeof(t), "%d/%d", alive, total);
            wx = iconWord(dl, wx, y + 4 * S, "troops", alive < total ? kBad : kDim, t);
            if (attacked) { std::snprintf(t, sizeof(t), "%d under attack", attacked); iconWord(dl, wx, y + 4 * S, "alert", kBad, t); }
            // one round counter per squad: ring = average health, number = squad, state glyph badge top-right
            const float tokS = 30 * S, pitchX = 54 * S;   // ring row rule: gap ~0.42 x ring diameter
            const float rowY = a.y + 24 * S + tokS * 0.5f;
            for (size_t k = 0; k < shown; ++k) {
                const Squad& s = *sq[k];
                const ImVec2 tc(a.x + tokS * 0.5f + 3 * S + k * pitchX, rowY);
                const ImVec2 ra(tc.x - tokS * 0.5f - 3 * S, tc.y - tokS * 0.5f - 3 * S), rb(tc.x + tokS * 0.5f + 3 * S, tc.y + tokS * 0.5f + 9 * S);
                char id[32]; std::snprintf(id, sizeof(id), "##sq%zu", k);
                bool hov = false;
                if (hit(id, ra, rb, &hov)) { Command cmd; cmd.type = CommandType::Select; cmd.squads = {s.id}; out.push(cmd); sel_.squads = cmd.squads; }
                const ImGuiID tid = ImGui::GetID(id);
                hoverSound(tid, hov);
                firstSight(tid);
                float hp = 0, am = 0;
                const int n = avgOf(s, hp, am);
                ImU32 sc;
                const char* st = stateOf(s, sc);
                std::snprintf(t, sizeof(t), "%u", s.number);
                hs::Tok qt; qt.size = 30; qt.round = true; qt.ring = n ? hp : 0.f; qt.num = t;
                qt.lift = hs::tween(tid, hov ? 1.f : 0.f);
                qt.press = hov && ImGui::IsMouseDown(0) ? 1.f : 0.f;
                qt.pop = hs::pulse(tid, 0.32f);
                hs::token(dl, tc, qt, hs::iconName(icon(s.type)), S);
                const float ly = tc.y - 2.f * qt.lift * S;
                const ImVec2 bc(tc.x + tokS * 0.36f, ly - tokS * 0.36f);   // state badge
                dl->AddCircleFilled(bc, 7.5f * S, withA(kInk, 0.92f));
                dl->AddCircle(bc, 7.5f * S, withA(sc, 0.8f), 0, 1.2f * S);
                hs::icon(dl, glyphOf(s), bc, 10 * S, sc);
                {   // ammo line
                    const float aly = ly + tokS * 0.5f + 6 * S, lw = tokS - 8 * S;
                    const SquadAmmo sa = s.deploying ? SquadAmmo{} : crewAmmo(ctx, s, P, cfg);   // owner R16 #16: real rounds
                    if (sa.state >= 2 && noSupplyInReach(ctx, s)) noAmmoBadge(dl, ImVec2(tc.x - tokS * 0.36f, ly + tokS * 0.36f), S);
                    const ImU32 ac = sa.state == 3 ? kBad : sa.state == 2 ? kAmber : kDim;
                    bar(dl, tc.x - lw * 0.5f, aly, lw, 2.5f * S, sa.members ? sa.frac : am, ac);
                }
                if (hov) {
                    tipBegin();
                    ImGui::PushFont(FB, hs::fontPx(14.f, S));
                    ImGui::TextColored(v4(kSand), "%s", squadLabel(ctx, s).c_str());
                    ImGui::PopFont();
                    ImGui::SameLine();
                    ImGui::TextColored(v4(sc), "%s", wordOf(st).c_str());
                    ImGui::TextColored(v4(kDim), "%d/%d alive   health %d%%   ammo %d%%", ctx.squads->aliveMembers(s, P), (int)s.members.size(),
                                       (int)std::lround(hp * 100.f), (int)std::lround(am * 100.f));
                    ImGui::TextColored(v4(kFaint), "Click: select only this squad");
                    tipEnd();
                }
            }
            if (sq.size() > shown) {   // "+N": the rest, as a faint counter
                const ImVec2 tc(a.x + tokS * 0.5f + 3 * S + shown * pitchX, rowY);
                dl->AddCircleFilled(ImVec2(tc.x, tc.y + 2 * S), tokS * 0.42f, IM_COL32(0, 0, 0, 90));
                dl->AddCircleFilled(tc, tokS * 0.42f, withA(hs::kTok, 0.6f));
                std::snprintf(t, sizeof(t), "+%d", (int)(sq.size() - shown));
                const ImVec2 ts = tsize(13.f, t);
                text(dl, tc.x - ts.x * 0.5f, tc.y - ts.y * 0.5f, kDim, 13.f, t);
                if (ImGui::IsMouseHoveringRect(ImVec2(tc.x - tokS * 0.5f, tc.y - tokS * 0.5f), ImVec2(tc.x + tokS * 0.5f, tc.y + tokS * 0.5f)) && ImGui::IsWindowHovered()) {
                    tipBegin();
                    ImGui::TextColored(v4(kDim), "%d more squads (click a squad to select it alone)", (int)(sq.size() - shown));
                    tipEnd();
                }
            }
            y = listEnd;
        }
        seenTok.swap(seenNow);
        // ---- orders / context actions
        float x = a.x + pad;
        for (size_t k = 0; k < acts.size(); ++k) {
            const UiSelectionAction& A = *acts[k];
            const float w = abW[k];
            if (x > a.x + pad && x + w > c.x - pad) { x = a.x + pad; y += abH + abGap; }
            std::string why;
            const bool en = !A.enabled || A.enabled(u, &why);
            const bool act = A.active && A.active(u);
            const ImVec2 ba(x, y), bb(x + w, y + abH);
            char id[64]; std::snprintf(id, sizeof(id), "##sa_%s", A.id.c_str());
            bool hov = false;
            if (hit(id, ba, bb, &hov)) {
                audio::uiAction(A.id, en);   // [SOUND HOOK]
                if (en && A.onSelect) A.onSelect(u);
                else if (!en) notify(A.label + ": " + (why.empty() ? std::string("Not available right now") : why), true, now_);
            }
            // v2 token button: hover lift, press squash, pop when switched on / shake when refused
            const ImGuiID tid = ImGui::GetID(id);
            hoverSound(tid, hov && en);
            if (hov && ImGui::IsMouseClicked(0)) hs::kick(tid);
            const float pl = hs::pulse(tid, 0.3f), lf = hs::tween(tid, hov && en ? 1.f : 0.f);
            const float dy = (-2.f * lf + (hov && ImGui::IsMouseDown(0) ? 1.f : 0.f)) * S, dx = en ? 0.f : hs::shakeX(pl) * S;
            const float grow = en ? (hs::springPop(pl) - 1.f) * w * 0.5f : 0.f;
            const ImVec2 va(ba.x + dx - grow, ba.y + dy - grow * 0.5f), vb(bb.x + dx + grow, bb.y + dy + grow * 0.5f);
            const bool iconOnly = compactActs && A.icon != UiIcon::None;
            if (!iconOnly) {
                dl->AddRectFilled(ImVec2(va.x, va.y + 2 * S), ImVec2(vb.x, vb.y + 2 * S), IM_COL32(0, 0, 0, 100), 4 * S);
                dl->AddRectFilled(va, vb, act ? hs::kGold : hov ? hs::kTokHi : hs::kTok, 4 * S);
            }
            float tx = x + dx + 7 * S;
            const ImU32 fg = act ? hs::kInk : en ? kSand : kFaint;
            if (iconOnly) {   // v2 token (.sel .acts .tok 28): key badge when the hotkey is a single key
                hs::Tok at; at.size = 28; at.on = act; at.off = !en; at.lift = lf; at.press = hov && ImGui::IsMouseDown(0) ? 1.f : 0.f;
                if (en) at.pop = pl; else at.shake = pl;
                const bool shortKey = !A.hotkeyLabel.empty() && A.hotkeyLabel.size() <= 2;
                at.key = shortKey ? A.hotkeyLabel.c_str() : nullptr;
                const ImVec2 tc(x + w * 0.5f, y + abH * 0.5f);
                hs::token(dl, tc, at, hs::atlasReady() ? hs::iconName(A.icon) : nullptr, S);
                if (!hs::atlasReady()) drawUiIcon(dl, A.icon, tc.x, tc.y, 17 * S, en);
            } else if (A.icon != UiIcon::None) {
                const ImVec2 icp(iconOnly ? x + dx + w * 0.5f : tx + 7 * S, y + dy + abH * 0.5f);
                if (!hs::icon(dl, hs::iconName(A.icon), icp, 15 * S, fg)) drawUiIcon(dl, A.icon, icp.x, icp.y, 15 * S, en);
                if (!en) dl->AddLine(ImVec2(icp.x - 6 * S, icp.y + 5 * S), ImVec2(icp.x + 6 * S, icp.y - 5 * S), kBad, 2.f * S);
                tx += 18 * S;
            }
            if (!iconOnly) {
                text(dl, tx, y + dy + (abH - 11.5f * S) * 0.5f, fg, 11.5f, A.label.c_str(), !act);
                tx += tsize(11.5f, A.label.c_str()).x + 5 * S;
                if (!compactActs && !A.hotkeyLabel.empty()) text(dl, tx, y + (abH - 10 * S) * 0.5f + S, kFaint, 10.f, A.hotkeyLabel.c_str());
            }
            if (hov) {
                tipBegin();
                ImGui::TextColored(v4(kSand), "%s", A.label.c_str());
                if (!A.hotkeyLabel.empty()) { ImGui::SameLine(); ImGui::TextColored(v4(kKhaki), "[%s]", A.hotkeyLabel.c_str()); }
                if (A.tooltip) ImGui::TextUnformatted(A.tooltip(u).c_str());
                if (!en) ImGui::TextColored(v4(kBad), "%s", why.empty() ? "Not available right now" : why.c_str());
                tipEnd();
            }
            x += w + abGap;
        }
    }
    ImGui::End();
    drawVehiclePanel(app, ctx, out);
}

// ---- vehicle panel (14f Humvee): above the selection when the selected squad rides / boards a vehicle -------------
// Humvee token with an HP ring, phase + drive mode, 6 crew seats (driver first), Fast / Quiet, Unload. Fixed size.
void GameUI::drawVehiclePanel(AppState& app, const GameContext& ctx, CommandQueue& out) {
    // incoming Humvee drops: a pulsing landing ring + a pin with the countdown at the drop zone (every frame, any selection)
    if (ctx.vehicles) {
        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        for (const GameVehicle& g : ctx.vehicles->all()) {
            if (g.phase != VehiclePhase::Airdrop) continue;
            float gx, gy, px, py;
            if (!worldToScreen(app, g.dropAt, gx, gy) || !worldToScreen(app, g.dropAt + V3{0, 3.f, 0}, px, py)) continue;
            const float tLeft = std::max(0.f, g.drop.touchdownT - g.dropT);
            const float pulse = 0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 5.f);
            const float r = 22 * S + 4 * S * pulse;
            bg->AddEllipse(ImVec2(gx, gy), ImVec2(r, r * 0.5f), withA(kKhaki, 0.55f + 0.35f * pulse), 0.f, 40, 2.f * S);
            bg->AddLine(ImVec2(px, py + 12 * S), ImVec2(gx, gy), withA(kKhaki, 0.6f), 1.5f * S);
            hs::Tok t; t.size = 26; t.round = true; t.ring = g.drop.touchdownT > 0.f ? std::clamp(1.f - tLeft / g.drop.touchdownT, 0.f, 1.f) : 1.f; t.ringCol = kKhaki;
            hs::token(bg, ImVec2(px, py), t, "vehicle", S);
            char lab[40];
            if (g.drop.phase < 2) std::snprintf(lab, sizeof(lab), "Humvee in %d s", (int)std::ceil(tLeft));
            else std::snprintf(lab, sizeof(lab), "Landing");
            const ImVec2 ls = tsize(12.f, lab);
            text(bg, px - ls.x * 0.5f, py - 13 * S - 4 * S - ls.y, kSand, 12.f, lab);
            if (ImGui::IsMouseHoveringRect(ImVec2(px - 14 * S, py - 14 * S), ImVec2(px + 14 * S, py + 14 * S))) {
                tipBegin(); ImGui::TextColored(v4(kSand), "Humvee airdrop"); ImGui::TextColored(v4(kDim), "Keep the landing zone clear. Board it once it is down."); tipEnd();
            }
        }
    }
    if (!ctx.vehicles || sel_.squads.size() != 1) return;
    const int vid = ctx.vehicles->vehicleOf(sel_.squads[0]);
    if (vid < 0) return;
    const GameVehicle* V = nullptr;
    for (const GameVehicle& g : ctx.vehicles->all()) if (g.id == vid) V = &g;
    if (!V) return;
    const ImGuiIO& io = ImGui::GetIO();
    const float H = io.DisplaySize.y;
    const float pw = 380 * S, ph = 82 * S;   // seats (left) and buttons (right) never meet; armour bar under the seats
    const ImVec2 a(12 * S, H - 10 * S - 92 * S - 14 * S - ph), c(a.x + pw, a.y + ph);
    hudRects_.insert(hudRects_.end(), {a.x, a.y, c.x, c.y});
    if (!beginPane("##hud_vehicle", ImVec2(a.x - 6 * S, a.y - 6 * S), ImVec2(c.x + 6 * S, c.y + 6 * S))) { ImGui::End(); return; }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* FB = hudFontBold() ? hudFontBold() : F;
    panel(dl, a, c, 0.55f, 6.f);
    const float maxHp = std::max(1.f, ctx.vehicles->cfg.hp), hpf = std::clamp(V->hp / maxHp, 0.f, 1.f);
    const bool destroyed = V->phase == VehiclePhase::Wreck || V->hp <= 0.f;
    const ImU32 hpCol = destroyed ? kBad : hpf > 0.6f ? kOk : hpf > 0.3f ? kAmber : kBad;
    hs::Tok vt; vt.size = 40; vt.round = true; vt.ring = destroyed ? 0.f : hpf; vt.ringCol = hpCol; vt.off = destroyed;   // destroyed: slashed token
    const ImVec2 vc(a.x + 28 * S, a.y + ph * 0.5f);
    hs::token(dl, vc, vt, "vehicle", S);
    if (ImGui::IsMouseHoveringRect(ImVec2(vc.x - 20 * S, vc.y - 20 * S), ImVec2(vc.x + 20 * S, vc.y + 20 * S))) {
        tipBegin(); ImGui::TextColored(v4(kSand), "Humvee");
        if (destroyed) ImGui::TextColored(v4(kBad), "Destroyed: the crew must get out and walk");
        else ImGui::TextColored(v4(kDim), "Armour %d%%%s", (int)std::lround(hpf * 100.f), hpf < 0.5f ? " (damaged)" : "");
        tipEnd();
    }
    UiGunVehicle gv;
    const bool isGun = gunView(ctx, vid, gv) && gv.gun;   // R20: gun Humvee (D's hook): crew + turret instead of the seats
    const char* vname = isGun ? "Gun Humvee" : "Humvee";
    const char* phase = destroyed ? "Destroyed" : V->phase == VehiclePhase::Airdrop ? "Landing" : V->driving ? "Driving" : "Parked";
    const ImU32 pc = destroyed ? kBad : V->driving ? kOk : kDim;
    const float tx = a.x + 56 * S;
    hs::textShadow(dl, FB, 14.f * S, ImVec2(tx, a.y + 7 * S), kSand, vname);
    const float px = tx + FB->CalcTextSizeA(14.f * S, FLT_MAX, 0.f, vname).x + 12 * S;
    text(dl, px, a.y + 9 * S, pc, 12.f, phase);
    // seats: driver + up to 5 (owner: 6 aboard, passengers hidden). Unload picker: click aboard seats to choose who gets out
    const int cap = std::max(1, ctx.vehicles->cfg.capacity), aboard = (int)V->crew.size(), coming = (int)V->boarding.size();
    if (vehPickVeh_ != vid) { vehPick_.clear(); vehPickVeh_ = vid; }
    vehPick_.erase(std::remove_if(vehPick_.begin(), vehPick_.end(), [&](const SoldierId& s) {   // only soldiers still aboard
        return std::find(V->crew.begin(), V->crew.end(), s) == V->crew.end(); }), vehPick_.end());
    if (isGun) {   // R20: crew (engineer driver + MG gunner) with HP rings and the driver's job, then the turret dial
        struct Crew { const char* ic; const char* role; bool in; float hp; bool out; std::string job; };
        const Crew cr[2] = {{"engineer", "Driver (engineer)", gv.driverIn, gv.driverHp, gv.driverOut, gv.driverJob}, {"mg", "Gunner (MG)", gv.gunnerIn, gv.gunnerHp, false, ""}};
        for (int k = 0; k < 2; ++k) {
            const ImVec2 sc(tx + 13 * S + k * 37 * S, a.y + 44 * S);
            const bool alive = cr[k].hp > 0.f;
            hs::Tok st; st.size = 18; st.round = true; st.ring = alive ? cr[k].hp : 0.f; st.ringCol = cr[k].hp > 0.6f ? kOk : cr[k].hp > 0.3f ? kAmber : kBad;
            st.off = !alive; st.on = false;
            if (alive || cr[k].in) hs::token(dl, sc, st, cr[k].ic, S); else dl->AddCircle(sc, 9 * S, IM_COL32(255, 255, 255, 60), 20, 1.f * S);
            if (cr[k].out && alive) hs::icon(dl, "exit", ImVec2(sc.x + 9 * S, sc.y - 9 * S), 9 * S, kAmber, true);
            if (ImGui::IsMouseHoveringRect(ImVec2(sc.x - 11 * S, sc.y - 11 * S), ImVec2(sc.x + 11 * S, sc.y + 11 * S))) {
                tipBegin(); ImGui::TextColored(v4(kSand), "%s", cr[k].role);
                ImGui::TextColored(v4(alive ? kDim : kBad), "%s", !alive ? "Down: crew it again with a hybrid squad" : cr[k].out ? (cr[k].job.empty() ? std::string("Outside").c_str() : cr[k].job.c_str()) : cr[k].in ? "Aboard" : "Not aboard");
                tipEnd();
            }
        }
        if (gv.driverOut && !gv.driverJob.empty()) text(dl, tx + 13 * S + 2 * 37 * S - 8 * S, a.y + 38 * S, kAmber, 11.f, gv.driverJob.c_str());
        // turret dial: the vehicle seen from above (nose up), the gun's bearing as a needle; flashes while it fires
        const ImVec2 dc(tx + 150 * S - 14 * S, a.y + 44 * S);
        const float R = 12 * S;
        dl->AddCircleFilled(dc, R + 2 * S, IM_COL32(0, 0, 0, 120), 24);
        dl->AddCircle(dc, R, withA(kSand, 0.5f), 24, 1.2f * S);
        dl->AddRectFilled(ImVec2(dc.x - 3 * S, dc.y - 6 * S), ImVec2(dc.x + 3 * S, dc.y + 6 * S), withA(kSand, 0.35f), 1.5f * S);
        const float yw = gv.turretYaw;
        const ImU32 nc = gv.firing ? kKhaki : gv.hasTarget ? kSand : kDim;
        dl->AddLine(dc, ImVec2(dc.x + std::sin(yw) * R, dc.y - std::cos(yw) * R), nc, 2.2f * S);
        if (gv.firing && std::fmod(ImGui::GetTime(), 0.12) < 0.06) dl->AddCircleFilled(ImVec2(dc.x + std::sin(yw) * (R + 3 * S), dc.y - std::cos(yw) * (R + 3 * S)), 2.5f * S, kKhaki, 8);
        const char* ts = destroyed ? "Turret out" : gv.firing ? "Firing" : gv.hasTarget ? "Tracking" : gv.gunnerIn ? "Scanning" : "No gunner";
        text(dl, dc.x + R + 6 * S, dc.y - 8 * S, gv.firing ? kKhaki : destroyed || !gv.gunnerIn ? kBad : kDim, 11.f, ts);
        // R21 ammo: belt | reserve (as the soldiers' "magazine | reserve"), amber when low, red when out; the state word
        // as the squad roster's ("Reloading" / "Low ammo" / "Out of ammo"), "Resupplying" at a container / crate
        const ImU32 amc = gv.ammoState == 3 ? kBad : gv.ammoState == 2 ? kAmber : kDim;
        if (gv.ammoMax > 0) {
            char am[32];
            if (gv.reserve >= 0) std::snprintf(am, sizeof(am), "%d | %d", gv.ammo, gv.reserve); else std::snprintf(am, sizeof(am), "%d / %d", gv.ammo, gv.ammoMax);
            hs::icon(dl, "bullets", ImVec2(dc.x + R + 11 * S, dc.y + 10 * S), 10 * S, amc, true);
            text(dl, dc.x + R + 18 * S, dc.y + 3 * S, amc, 10.5f, am);
            const char* aw = gv.ammoState == 3 ? "Out of ammo" : gv.ammoState == 2 ? "Low ammo" : gv.ammoState == 1 ? "Reloading" : nullptr;
            if (gv.resupplying) aw = "Resupplying";
            if (aw) text(dl, dc.x + R + 18 * S + tsize(10.5f, am).x + 6 * S, dc.y + 3 * S, gv.resupplying ? kOk : amc, 10.5f, aw);
        }
        if (gv.ammoState >= 2 && gv.noSupplyInReach) noAmmoBadge(dl, ImVec2(vc.x - 14 * S, vc.y + 14 * S), S);   // as on squad tokens
        if (ImGui::IsMouseHoveringRect(ImVec2(dc.x - R, dc.y - R), ImVec2(dc.x + R + 120 * S, dc.y + R))) {
            tipBegin(); ImGui::TextColored(v4(kSand), "Turret MG");
            ImGui::TextColored(v4(kDim), "The gunner tracks the nearest zombie and fires bursts, also while driving.");
            if (gv.ammoMax > 0 && gv.reserve >= 0) {
                ImGui::TextColored(v4(gv.ammoState >= 2 ? (gv.ammoState == 3 ? kBad : kAmber) : kSand), "Ammo %d | %d   (belt | reserve, full %d | %d)%s",
                                   gv.ammo, gv.reserve, gv.ammoMax, gv.reserveMax, gv.reloading ? "   reloading" : "");
                ImGui::TextColored(v4(kDim), "%s", gv.noSupplyInReach ? "No ammo in reach: drop a crate or place a container nearby."
                                                                       : "Park it next to a container or crate to refill.");
            }
            tipEnd();
        }
    }
    for (int k = 0; k < (isGun ? 0 : cap); ++k) {
        const ImVec2 sc(tx + 13 * S + k * 37 * S, a.y + 44 * S);   // ring row rule: token 18, pitch 37 (gap ~0.42 x ring diameter)
        const bool in = k < aboard, walking = !in && k < aboard + coming;
        const SoldierId who = in ? V->crew[(size_t)k] : SoldierId{};
        const bool picked = in && std::find(vehPick_.begin(), vehPick_.end(), who) != vehPick_.end();
        bool hov = false;
        char sid[24]; std::snprintf(sid, sizeof(sid), "##veh_seat%d", k);
        bool click = in && hit(sid, ImVec2(sc.x - 11 * S, sc.y - 11 * S), ImVec2(sc.x + 11 * S, sc.y + 11 * S), &hov);
        if (in && vehPickForce_ == k) { click = true; vehPickForce_ = -1; }
        const ImGuiID tid = ImGui::GetID(sid);
        if (click) {
            if (picked) vehPick_.erase(std::find(vehPick_.begin(), vehPick_.end(), who)); else vehPick_.push_back(who);
            hs::kick(tid); audio::ui("ui_select");
        }
        hoverSound(tid, hov && in);
        if (in || walking) {
            hs::Tok st; st.size = 18; st.round = true; st.ring = in ? 1.f : 0.35f; st.ringCol = picked ? kKhaki : in ? kOk : kAmber;
            st.on = picked; st.lift = hs::tween(tid, hov ? 1.f : 0.f); st.pop = hs::pulse(tid, 0.3f);
            hs::token(dl, sc, st, k == 0 ? "vehicle" : "helmet", S);
        } else {
            dl->AddCircle(sc, 9 * S, IM_COL32(255, 255, 255, 60), 20, 1.f * S);
        }
        if (hov || (!in && ImGui::IsMouseHoveringRect(ImVec2(sc.x - 11 * S, sc.y - 11 * S), ImVec2(sc.x + 11 * S, sc.y + 11 * S)))) {
            tipBegin();
            ImGui::TextColored(v4(kSand), "%s", k == 0 ? "Driver seat" : "Passenger seat");
            ImGui::TextColored(v4(kDim), "%s", in ? (picked ? "Gets out on Unload (click to keep aboard)" : "Aboard (click to pick for Unload)") : walking ? "Walking to the doors" : "Empty");
            tipEnd();
        }
    }
    char cnt[24];
    if (isGun) std::snprintf(cnt, sizeof(cnt), "Crew %d / 2", (gv.driverIn ? 1 : 0) + (gv.gunnerIn ? 1 : 0));
    else std::snprintf(cnt, sizeof(cnt), "%d / %d", aboard, cap);
    const float cx2 = px + tsize(12.f, phase).x + 12 * S;
    text(dl, cx2, a.y + 9 * S, kDim, 12.f, cnt);   // on the title line, clear of the seat row
    if (!destroyed && V->phase == VehiclePhase::Ready) {   // drive mode in words: loud and quick, or slow and quiet
        const bool fastMode = V->mode == DriveMode::Fast;
        const float mx = cx2 + tsize(12.f, cnt).x + 12 * S;
        hs::icon(dl, fastMode ? "run" : "walk", ImVec2(mx + 6 * S, a.y + 16 * S), 12 * S, fastMode ? kAmber : kBlue, true);
        text(dl, mx + 15 * S, a.y + 9 * S, fastMode ? kAmber : kBlue, 12.f, fastMode ? "Fast" : "Quiet");   // short: clear of the button column
    }
    {   // armour bar under the seats (red when destroyed)
        const float bx0 = tx, bx1 = tx + 150 * S, by0 = a.y + 66 * S;   // bar + % text end left of the button column
        dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, by0 + 4 * S), IM_COL32(0, 0, 0, 150), 2 * S);
        if (!destroyed) dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + (bx1 - bx0) * hpf, by0 + 4 * S), hpCol, 2 * S);
        char hp[24]; std::snprintf(hp, sizeof(hp), destroyed ? "Destroyed" : "%d%%", (int)std::lround(hpf * 100.f));
        text(dl, bx1 + 6 * S, by0 - 5 * S, hpCol, 11.f, hp);
        if (ImGui::IsMouseHoveringRect(ImVec2(bx0, by0 - 4 * S), ImVec2(bx1 + 40 * S, by0 + 8 * S))) {
            tipBegin(); ImGui::TextColored(v4(kSand), "Armour"); ImGui::TextColored(v4(kDim), "Zombies and ramming wear it down."); tipEnd();
        }
    }
    // Fast / Quiet + Unload, right column
    const bool fast = V->mode == DriveMode::Fast;
    const float bx = c.x - 86 * S, by = a.y + 22 * S;
    auto btn = [&](const char* id, const char* ic, const char* key, bool on, bool off, ImVec2 cc, const char* tip, const char* why) {
        bool hov = false;
        const bool clicked = hit(id, ImVec2(cc.x - 14 * S, cc.y - 14 * S), ImVec2(cc.x + 14 * S, cc.y + 14 * S), &hov);
        const ImGuiID tid = ImGui::GetID(id);
        hoverSound(tid, hov && !off);
        if (clicked) hs::kick(tid);
        const float pl = hs::pulse(tid, 0.3f);
        hs::Tok t; t.size = 28; t.on = on; t.off = off; t.key = key; t.lift = hs::tween(tid, hov && !off ? 1.f : 0.f);
        if (off) t.shake = pl; else t.pop = pl;
        hs::token(dl, cc, t, ic, S);
        if (hov) { tipBegin(); ImGui::TextColored(v4(kSand), "%s", tip); if (off && why) ImGui::TextColored(v4(kBad), "%s", why); tipEnd(); }
        return clicked && !off;
    };
    const bool ready = V->phase == VehiclePhase::Ready && !destroyed;
    const char* notReady = destroyed ? "Destroyed" : "Not while landing";
    if (btn("##veh_fast", "run", nullptr, fast, !ready, ImVec2(bx, by), "Fast: quick but loud, the horde hears it", notReady)) {
        Command cm; cm.type = CommandType::VehicleMode; cm.squads = sel_.squads; cm.count = 0; out.push(cm); audio::ui("ui_select");
    }
    if (btn("##veh_quiet", "walk", nullptr, !fast, !ready, ImVec2(bx + 32 * S, by), "Quiet: slow, low noise", notReady)) {
        Command cm; cm.type = CommandType::VehicleMode; cm.squads = sel_.squads; cm.count = 1; out.push(cm); audio::ui("ui_select");
    }
    char utip[64];
    if (vehPick_.empty()) std::snprintf(utip, sizeof(utip), "Unload: everyone steps out at the doors");
    else std::snprintf(utip, sizeof(utip), "Unload the %d picked soldier%s", (int)vehPick_.size(), vehPick_.size() == 1 ? "" : "s");
    if (btn("##veh_unload", "exit", nullptr, !vehPick_.empty(), aboard == 0, ImVec2(bx + 64 * S, by), utip, "Nobody aboard")) {
        Command cm; cm.type = CommandType::UnloadVehicle; cm.squads = sel_.squads; cm.soldiers = vehPick_; out.push(cm); audio::ui("ui_select");
        vehPick_.clear();
    }
    if (btn("##veh_clear", "disassemble", nullptr, false, true, ImVec2(bx + 16 * S, by + 32 * S), "Driver: clear the car ahead", "Coming soon")) {}
    if (btn("##veh_repair", "wrench", nullptr, false, true, ImVec2(bx + 48 * S, by + 32 * S), "Repair (engineers)", "Coming soon")) {}
    ImGui::End();
}

// ---- placement banner ---------------------------------------------------------------------------------------------
void GameUI::drawPlacementBanner(AppState& app, const GameContext& ctx, CommandQueue& out) {
    if (tool_ == Tool::Select) return;
    const UiCtx u{app, ctx, *this, out};
    std::string title, hint;
    int cost = -1;
    std::string suffix;
    const char* ic = "target";
    if (tool_ == Tool::Target) { title = targetLabel_; hint = targetHint_; }
    else
        for (const UiAction& a : actions_)
            if (a.active && a.active(u)) {
                title = a.label;
                if (a.cost) cost = a.cost(u);
                suffix = a.costSuffix;
                if (a.placementHint) hint = a.placementHint(u);
                if (const char* n = hs::iconName(a.icon)) if (*n) ic = n;
                break;
            }
    if (title.empty()) return;
    if (hint.empty()) hint = "LMB: place  |  Esc: cancel";
    // v2 slim strip (preview screens_b "placing"): token + name + gold price, then the hints as bone key badges + dim words
    struct Seg { std::vector<std::string> keys; std::string words; };
    std::vector<Seg> segs;
    for (size_t p = 0; p <= hint.size();) {
        size_t q = hint.find('|', p);
        if (q == std::string::npos) q = hint.size();
        std::string part = hint.substr(p, q - p);
        while (!part.empty() && part.front() == ' ') part.erase(part.begin());
        while (!part.empty() && part.back() == ' ') part.pop_back();
        if (!part.empty()) {
            Seg sg;
            const size_t c = part.find(": ");
            std::string keys = c == std::string::npos ? std::string() : part.substr(0, c);
            sg.words = c == std::string::npos ? part : part.substr(c + 2);
            for (size_t a = 0; !keys.empty() && a <= keys.size();) {
                size_t b = keys.find(" / ", a);
                if (b == std::string::npos) b = keys.size();
                sg.keys.push_back(keys.substr(a, b - a));
                a = b + 3;
            }
            segs.push_back(sg);
        }
        p = q + 1;
    }
    const ImGuiIO& io = ImGui::GetIO();
    const float W = io.DisplaySize.x;
    // preview .b2-banner: 420 x 26 at top 44, centred; icon 16 + name 13 bold + gold price, hints right-aligned
    const float bpx = 10.f, wpx = 11.f, npx = 13.f, badgePad = 3 * S;
    ImFont* FB = hudFontBold() ? hudFontBold() : F;
    const std::string cs = cost > 0 ? money(cost) + suffix : cost == 0 ? std::string("free") : std::string();
    auto keyW = [&](const std::string& k) { return std::max(13 * S, FB->CalcTextSizeA(bpx * S, FLT_MAX, 0.f, k.c_str()).x + 2 * badgePad); };
    auto segW = [&](const Seg& sg) {
        float x = 2 * S;
        for (const std::string& k : sg.keys) x += keyW(k) - S;
        return x + 2 * S + tsize(wpx, sg.words.c_str()).x;
    };
    const float w = std::min(W - 24 * S, 420 * S), h = 26 * S;
    const float y = layout_.topBarBottom + 8 * S;
    const ImVec2 a((W - w) * 0.5f, y), c(a.x + w, y + h);
    hudRects_.insert(hudRects_.end(), {a.x, a.y, c.x, c.y});
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(a, c, IM_COL32(10, 12, 9, 158), 3 * S);
    const float cy = a.y + h * 0.5f;
    float x = a.x + 6 * S;
    if (!hs::icon(dl, ic, ImVec2(x + 8 * S, cy), 16 * S, kSand, false)) dl->AddCircle(ImVec2(x + 8 * S, cy), 5 * S, kSand, 12, 1.5f * S);
    x += 16 * S + 4 * S;
    const std::string name = fit(npx, title, 140 * S);
    const ImVec2 ns = FB->CalcTextSizeA(npx * S, FLT_MAX, 0.f, name.c_str());
    dl->AddText(FB, npx * S, ImVec2(x, cy - ns.y * 0.5f), kSand, name.c_str());
    x += ns.x + 4 * S;
    if (!cs.empty()) {
        const ImVec2 ps = FB->CalcTextSizeA(12.f * S, FLT_MAX, 0.f, cs.c_str());
        dl->AddText(FB, 12.f * S, ImVec2(x, cy - ps.y * 0.5f), cost <= 0 || ctx.economy->canAfford(cost) ? kKhaki : kBad, cs.c_str());
        x += ps.x + 4 * S;
    }
    // hints: right-aligned, trailing ones dropped when the fixed strip is full
    size_t nh = segs.size();
    float hintW = 0;
    for (size_t k = 0; k < nh; ++k) hintW += segW(segs[k]);
    while (nh > 0 && hintW > c.x - 6 * S - x) hintW -= segW(segs[--nh]);
    float hx = c.x - 6 * S - hintW;
    for (size_t k = 0; k < nh; ++k) {
        const Seg& sg = segs[k];
        hx += 2 * S;
        for (const std::string& kk : sg.keys) {
            const float kw = keyW(kk);
            const ImVec2 ka(hx, cy - 6.5f * S), kb(hx + kw, cy + 6.5f * S);
            dl->AddRectFilled(ka, kb, hs::kBone, 2 * S);
            const ImVec2 ks = FB->CalcTextSizeA(bpx * S, FLT_MAX, 0.f, kk.c_str());
            dl->AddText(FB, bpx * S, ImVec2(ka.x + (kw - ks.x) * 0.5f, cy - ks.y * 0.5f), hs::kInk, kk.c_str());
            hx += kw - S;
        }
        hx += 3 * S;
        text(dl, hx, cy - tsize(wpx, sg.words.c_str()).y * 0.5f, kDim, wpx, sg.words.c_str(), false);
        hx += tsize(wpx, sg.words.c_str()).x;
    }
}

// ---- world hover menu ---------------------------------------------------------------------------------------------
bool GameUI::hoverPrimary(AppState& app, const GameContext& ctx, CommandQueue& out, V3 g, float sx, float sy) {
    const UiCtx u{app, ctx, *this, out};
    UiHoverMenu m;
    for (auto& h : hover_) h.second(u, g, sx, sy, m);
    if (m.primary < 0 || (size_t)m.primary >= m.entries.size()) return false;
    const UiHoverEntry& e = m.entries[(size_t)m.primary];
    const bool afford = e.cost < 0 || ctx.economy->canAfford(e.cost);
    if (!e.enabled || !afford) notify(e.label + ": " + (!e.enabled ? e.why : std::string("Not enough funds")), true, now_);
    else if (e.onClick) e.onClick(u);
    hoverOpen_ = false; carPin_ = false;
    return true;
}
bool GameUI::openCarMenu(AppState& app, const GameContext& ctx, CommandQueue& out, V3 g) {
    const UiCtx u{app, ctx, *this, out};
    float sx = 0, sy = 0;
    worldToScreen(app, g, sx, sy);
    UiHoverMenu m;
    bool any = false;
    for (auto& h : hover_) any |= h.second(u, g, sx, sy, m);
    if (!any || (m.key >> 32) != 1 || m.entries.empty()) return false;
    {   // the click must land on the car itself (the providers' search radius is generous: street clicks stay moves)
        float cx, cz, hx, hz, yaw;
        app.vehicles.groundBox((uint32_t)(m.key & 0xffffffffull), cx, cz, hx, hz, yaw);
        const float r = std::max(hx, hz) + 0.75f, dx = g.x - cx, dz = g.z - cz;
        if (dx * dx + dz * dz > r * r) return false;
    }
    carPin_ = true; carPinKey_ = m.key; carPinG_ = g;
    hoverMenu_ = m; hoverOpen_ = true;
    return true;
}
std::string GameUI::clickHoverEntry(AppState& app, const GameContext& ctx, CommandQueue& out, V3 at, size_t k, std::string* why) {
    const UiCtx u{app, ctx, *this, out};
    float sx = 0, sy = 0;
    worldToScreen(app, at, sx, sy);
    UiHoverMenu m;
    for (auto& h : hover_)   // the object's own menu first (as on hover); a car's menu only when nothing else is there
        if (h.first.rfind("car.", 0) != 0) h.second(u, at, sx, sy, m);
    if (!m.key) for (auto& h : hover_) if (h.first.rfind("car.", 0) == 0) h.second(u, at, sx, sy, m);
    if (k >= m.entries.size()) return {};
    const UiHoverEntry& e = m.entries[k];
    const bool afford = e.cost < 0 || ctx.economy->canAfford(e.cost);
    if (!e.enabled || !afford) { if (why) *why = !e.enabled ? e.why : "Not enough funds"; return e.label; }
    if (e.onClick) e.onClick(u);
    hoverOpen_ = false; carPin_ = false;
    return e.label;
}
void GameUI::drawHoverMenu(AppState& app, const GameContext& ctx, CommandQueue& out) {
    const UiCtx u{app, ctx, *this, out};
    const double t = ImGui::GetTime();
    const ImGuiIO& io = ImGui::GetIO();
    if (tool_ != Tool::Select || hover_.empty()) { hoverOpen_ = false; carPin_ = false; return; }
    // probe under the cursor (skipped while the cursor is over HUD panels other than this menu)
    V3 g;
    bool probe = false;
    float sx = io.MousePos.x, sy = io.MousePos.y;
    if (forceHover && forced_) { g = forcedPos_; probe = worldToScreen(app, g, sx, sy); }
    else if (!io.WantCaptureMouse && io.MousePos.x > -1e30f) probe = pickGround(app, ctx, sx, sy, g);
    if (carPin_) {   // R18 #17: a clicked car menu stays at its car (rebuilt each frame: fuel / range / refusals)
        UiHoverMenu m;
        bool any = false;
        float px = 0, py = 0;
        worldToScreen(app, carPinG_, px, py);
        for (auto& h : hover_) any |= h.second(u, carPinG_, px, py, m);
        if (any && m.key == carPinKey_ && !m.entries.empty()) { hoverMenu_ = m; hoverOpen_ = true; hoverSeen_ = t; }
        else { carPin_ = false; hoverOpen_ = false; return; }   // the car is gone / no longer offers anything
    } else if (probe) {
        UiHoverMenu m;
        bool any = false;
        for (auto& h : hover_)   // R18 #17: car menus open on click only: their providers are not asked on hover, so a parked
            if (h.first.rfind("car.", 0) != 0) any |= h.second(u, g, sx, sy, m);   // car nearby never hides a wall / structure menu
        if ((m.key >> 32) == 1) any = false;
        if (any && (!m.entries.empty() || (m.key >> 32) == 3)) { hoverMenu_ = m; hoverOpen_ = true; hoverSeen_ = t; }   // v2: info-only structure cards
        else if ((hoverMenu_.key >> 32) == 1) hoverOpen_ = false;   // a just-closed car menu must not linger on the fade timer
    }
    if (!hoverOpen_) return;
    if (!carPin_ && t - hoverSeen_ > 0.45 && t - hoverOverMenu_ > 0.3) { hoverOpen_ = false; return; }
    ImVec2 sp;
    float ax, ay;
    if (!worldToScreen(app, hoverMenu_.anchor, ax, ay)) { hoverOpen_ = false; return; }
    // v2 world card (preview screens_a): dark glass above the object with a pointer down to it; title row = icon +
    // title; entries = a row of 32 pt tokens (key badge on the token, gold cost under it); names / reasons in tooltips
    const float pad = 8 * S, titleH = 23 * S, slot = 37 * S, tokPt = 32.f, rowH = 52 * S, ptr = 6 * S;   // .wc
    const size_t n = hoverMenu_.entries.size();
    const UiHoverEntry* headE = hoverMenu_.primary >= 0 && (size_t)hoverMenu_.primary < n ? &hoverMenu_.entries[(size_t)hoverMenu_.primary] : n ? &hoverMenu_.entries[0] : nullptr;   // info-only cards have no entries
    ImFont* FB = hudFontBold() ? hudFontBold() : F;
    const float titleW = 16 * S + 6 * S + FB->CalcTextSizeA(13.f * S, FLT_MAX, 0.f, hoverMenu_.title.c_str()).x;   // bold title is wider than tsize
    const float w = std::min(io.DisplaySize.x - 12 * S, std::max(150 * S, std::max(titleW, slot * (float)n - 5 * S) + 2 * pad));
    const float h = titleH + (n ? rowH : 2 * S) + 3 * S;   // info-only cards: title row only
    sp = ImVec2(ax - w * 0.5f, ay - 14 * S - h);
    sp.x = std::clamp(sp.x, 6 * S, std::max(6 * S, io.DisplaySize.x - w - 6 * S));
    sp.y = std::clamp(sp.y, layout_.topBarBottom + 4 * S, std::max(layout_.topBarBottom + 4 * S, layout_.barY0 - h - 6 * S));
    const ImVec2 a = sp, c(sp.x + w, sp.y + h);
    if (beginPane("##hud_hover", a, c)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (ImGui::IsWindowHovered()) hoverOverMenu_ = t;
        // pointer: a small triangle from the card's bottom edge towards the anchor (drawn outside the pane clip)
        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        const float px = std::clamp(ax, a.x + 10 * S, c.x - 10 * S);
        if (ay > c.y + 2 * S) {
            const float tipY = std::min(ay - 2 * S, c.y + ptr);
            bg->AddTriangleFilled(ImVec2(px - ptr, c.y), ImVec2(px + ptr, c.y), ImVec2(px, tipY), withA(kBg, 1.f));
        }
        bg->AddCircleFilled(ImVec2(ax + 1, ay + 1), 2.5f * S, kShadow, 8);
        bg->AddCircleFilled(ImVec2(ax, ay), 2.5f * S, kSand, 8);
        panel(dl, a, c, 1.f, 4.f);
        // title row
        const std::string& ti = hoverMenu_.title;
        const char* hic = headE ? hs::iconName(headE->icon) : ti.rfind("Defense", 0) == 0 ? "tower" : ti.rfind("Generator", 0) == 0 ? "generator" :
                          ti.rfind("Floodlight", 0) == 0 ? "light" : ti.rfind("Fuel", 0) == 0 ? "fuel" : "info";
        const ImVec2 ic(a.x + pad + 8 * S, a.y + 7 * S + 8 * S);
        if ((!hic || !hs::icon(dl, hic, ic, 16 * S, kSand, true)) && headE) drawUiIcon(dl, headE->icon, ic.x, ic.y, 16 * S, true);
        const std::string ttl = fit(13.f, hoverMenu_.title, c.x - pad - (ic.x + 14 * S));
        hs::textShadow(dl, FB, 13.f * S, ImVec2(ic.x + 14 * S, ic.y - FB->CalcTextSizeA(13.f * S, FLT_MAX, 0.f, ttl.c_str()).y * 0.5f), kSand, ttl.c_str());
        // entries
        const float rowX0 = a.x + pad - 2.5f * S, ty = a.y + titleH + 4 * S;
        for (size_t k = 0; k < n; ++k) {
            const UiHoverEntry& e = hoverMenu_.entries[k];
            const bool afford = e.cost < 0 || ctx.economy->canAfford(e.cost);
            const bool en = e.enabled && afford;
            const float sx0 = rowX0 + slot * (float)k;
            const ImVec2 ra(sx0 + 2 * S, ty), rb(sx0 + slot - 2 * S, ty + rowH - 2 * S);
            char id[32]; std::snprintf(id, sizeof(id), "##hv%zu", k);
            bool hov = false;
            const ImGuiID tid = ImGui::GetID(id);
            if (hit(id, ra, rb, &hov)) {   // a refused entry says why (owner round 15 #13: "nothing happens")
                hs::kick(tid);
                if (en && e.onClick) e.onClick(u);
                else if (!en) notify(e.label + ": " + (!e.enabled ? e.why : std::string("Not enough funds")), true, now_);
                hoverOpen_ = false; carPin_ = false;
            }
            hoverSound(tid, hov && en);
            hs::Tok tk;
            tk.size = tokPt; tk.off = !en;
            tk.lift = hs::tween(tid, hov && en ? 1.f : 0.f);
            tk.press = hov && ImGui::IsMouseDown(0) ? 1.f : 0.f;
            const float pl = hs::pulse(tid, 0.32f);
            if (en) tk.pop = pl; else tk.shake = pl;
            tk.key = e.hotkeyLabel.empty() ? nullptr : e.hotkeyLabel.c_str();
            const ImVec2 tc(sx0 + slot * 0.5f, ty + tokPt * 0.5f * S + 3 * S);
            const char* en_ic = hs::iconName(e.icon);
            hs::token(dl, tc, tk, en_ic, S);
            if (!en_ic) drawUiIcon(dl, e.icon, tc.x, tc.y - 2 * S * tk.lift, 20 * S, en);
            if ((int)k == hoverMenu_.primary)   // the click-on-object default: a small gold mark under the token
                dl->AddRectFilled(ImVec2(tc.x - 6 * S, tc.y + tokPt * 0.5f * S + 3 * S), ImVec2(tc.x + 6 * S, tc.y + tokPt * 0.5f * S + 5 * S), kKhaki, S);
            if (e.cost >= 0) {
                const std::string cs = e.cost > 0 ? money(e.cost) : std::string("free");
                const ImVec2 cz = tsize(10.5f, cs.c_str());
                text(dl, tc.x - cz.x * 0.5f, ty + rowH - cz.y - 3 * S, afford ? kKhaki : kBad, 10.5f, cs.c_str());
            }
            if (hov) {
                tipBegin();
                ImGui::PushFont(F, hs::fontPx(14.f, S));
                ImGui::TextColored(v4(kSand), "%s", e.label.c_str());
                ImGui::PopFont();
                if (e.cost >= 0 || !e.hotkeyLabel.empty()) {
                    ImGui::SameLine();
                    ImGui::TextColored(v4(kKhaki), "%s%s%s%s", e.cost >= 0 ? money(e.cost).c_str() : "", e.hotkeyLabel.empty() ? "" : "   [",
                                       e.hotkeyLabel.c_str(), e.hotkeyLabel.empty() ? "" : "]");
                }
                if ((int)k == hoverMenu_.primary) ImGui::TextColored(v4(kDim), "Also what a click on the object does");
                if (!en) ImGui::TextColored(v4(kBad), "%s", !e.enabled ? e.why.c_str() : "Not enough funds");
                tipEnd();
            }
        }
    }
    ImGui::End();
}

// ---- world labels ---------------------------------------------------------------------------------------------------
void GameUI::worldLabel(float sx, float sy, const std::string& t, uint32_t col, int priority, bool centred, bool plate) {
    if (t.empty() || !std::isfinite(sx) || !std::isfinite(sy)) return;
    labels_.push_back({sx, sy, t, col, priority, centred, plate});
}

void GameUI::flushWorldLabels(AppState& app) {
    const float d = app.camera.distance();
    // zoom fade: minor labels go first when zooming out, then info, then status (cursor / alert / selected stay)
    auto zoomAlpha = [&](int p) {
        const float far = p >= kLabelSelected ? 1e9f : p >= kLabelStatus ? 420.f : p >= kLabelInfo ? 260.f : 170.f;
        return std::clamp((far - d) / (far * 0.25f), 0.f, 1.f);
    };
    std::stable_sort(labels_.begin(), labels_.end(), [](const WorldLabel& a, const WorldLabel& b) { return a.prio > b.prio; });
    struct R { float x0, y0, x1, y1; };
    std::vector<R> placed;
    std::vector<std::pair<const WorldLabel*, R>> keep;
    for (size_t k = 0; k + 3 < hudRects_.size(); k += 4) placed.push_back({hudRects_[k], hudRects_[k + 1], hudRects_[k + 2], hudRects_[k + 3]});
    const size_t hudN = placed.size();
    for (size_t k = 0; k + 3 < tokenRects_.size(); k += 4) placed.push_back({tokenRects_[k], tokenRects_[k + 1], tokenRects_[k + 2], tokenRects_[k + 3]});   // units: never covered
    auto overlaps = [&](const R& r, size_t from) {
        for (size_t k = from; k < placed.size(); ++k) {
            const R& q = placed[k];
            if (r.x0 < q.x1 && r.x1 > q.x0 && r.y0 < q.y1 && r.y1 > q.y0) return true;
        }
        return false;
    };
    for (const WorldLabel& L : labels_) {
        if (zoomAlpha(L.prio) <= 0.01f) continue;
        const float px = L.prio <= kLabelMinor ? 12.f : 12.5f;
        const ImVec2 ts = tsize(px, L.text.c_str());
        const bool plate = L.plate && L.prio >= kLabelAlert && L.prio < kLabelCursor;   // v2: plates only for alerts
        const float padX = plate ? 5 * S : 1 * S, padY = plate ? 2 * S : 0.f;
        R r{L.x - padX, L.y - padY, L.x + ts.x + padX, L.y + ts.y + padY};
        if (L.centred) { r.x0 -= ts.x * 0.5f; r.x1 -= ts.x * 0.5f; }
        bool dup = false;   // the same text close by (two engineer rings, repeated "queued"): one label
        for (const auto& kp : keep)
            if (kp.first->text == L.text && std::fabs(kp.second.x0 - r.x0) < 160 * S && std::fabs(kp.second.y0 - r.y0) < 90 * S) { dup = true; break; }
        if (dup) continue;
        if (overlaps(r, 0)) {
            bool ok = false;
            const float h = r.y1 - r.y0 + 2 * S;
            for (float dy : {-h, -2 * h, -3 * h, h}) {   // above the token stack first
                R q{r.x0, r.y0 + dy, r.x1, r.y1 + dy};
                if (!overlaps(q, 0)) { r = q; ok = true; break; }
            }
            if (!ok && (L.prio < kLabelCursor || overlaps(r, hudN))) {
                if (L.prio < kLabelCursor) continue;
            }
        }
        placed.push_back(r);
        keep.push_back({&L, r});
    }
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    for (const auto& kp : keep) {
        const WorldLabel& L = *kp.first;
        const R& r = kp.second;
        const float a = zoomAlpha(L.prio);
        const float px = L.prio <= kLabelMinor ? 12.f : 12.5f;
        // v2: frameless shadowed text on the world; alert labels keep a red glass plate (bone text)
        const bool plate = L.plate && L.prio >= kLabelAlert && L.prio < kLabelCursor;
        if (plate) {
            dl->AddRectFilled(ImVec2(r.x0 + S, r.y0 + 2 * S), ImVec2(r.x1 + S, r.y1 + 2 * S), withA(kShadow, 0.6f * a), 4 * S);
            dl->AddRectFilled(ImVec2(r.x0, r.y0), ImVec2(r.x1, r.y1), withA(IM_COL32(150, 32, 22, 215), a), 4 * S);
        }
        const float tx = r.x0 + (plate ? 5 * S : S), ty = r.y0 + (plate ? 2 * S : 0.f);
        // .fl hard shadow (0 1px 0 #000 + a dark glow), bold like the preview markers
        ImFont* LF = hudFontBold() ? hudFontBold() : F;
        for (const ImVec2 o : {ImVec2(-S, 0), ImVec2(S, 0), ImVec2(0, -S)}) dl->AddText(LF, px * S, ImVec2(tx + o.x, ty + o.y), withA(IM_COL32(0, 0, 0, 80), a), L.text.c_str());
        dl->AddText(LF, px * S, ImVec2(tx, ty + S), withA(IM_COL32(0, 0, 0, 255), a), L.text.c_str());
        dl->AddText(LF, px * S, ImVec2(tx, ty), withA(plate ? kSand : L.col, a), L.text.c_str());
    }
    labels_.clear();
    hudRects_.clear();
    tokenRects_.clear();
}

// per-frame HUD setup (scale, font, animation step); called by GameUI::draw
void hudFrameBegin(const AppState& app) {
    const ImGuiStyle& st = ImGui::GetStyle();
    // v2 (preview): the HUD grows with the window like the approved preview: x1 at 720 p, x1.25 at 1080 p, x1.5 at 1440 p
    // (window height in points, so a Retina Mac is not doubled), on top of the display / user scale
    const float resF = std::clamp(0.5f + ImGui::GetIO().DisplaySize.y / 1440.f, 1.f, 1.75f);
    S = std::max(0.5f, st.FontScaleMain * st.FontScaleDpi * ImGui::GetIO().FontGlobalScale * resF);
    ImFontAtlas* at = ImGui::GetIO().Fonts;
    F = hudFont() ? hudFont() : at && at->Fonts.Size > 1 ? at->Fonts[1] : ImGui::GetFont();
    dtUi = app.window ? std::clamp(ImGui::GetIO().DeltaTime, 0.f, 0.1f) : 10.f;
    hs::frame(app.window ? dtUi : 1.f);   // headless captures: tweens at rest
}
float hudScale() { return S; }

// ---- GAME_DESIGN 2a: the supply-zone edge on the ground (owner R18: make the economy readable) ------------------------
// Shown while a squad is selected or the income tooltip is open: a dashed gold line where the zone ends (kills inside
// pay in full, outside remoteKillFactor). Each anchor's zone is its box grown by supplyZoneRadius (rounded corners);
// the parts of an outline inside another anchor's zone are skipped, so the union's edge is what remains.
void GameUI::drawSupplyZone(AppState& app, const GameContext& ctx) {
    if (!ctx.economy || !ctx.cfg || !ctx.economy->supplyAnchors()) return;
    const bool tip = ImGui::GetFrameCount() - supplyTipFrame_ <= 1;
    if (sel_.squads.empty() && !tip) return;
    const float r = ctx.cfg->economy.supplyZoneRadius;
    const auto& A = ctx.economy->anchors();
    const bool nav = ctx.nav && ctx.nav->ready();
    const V3 t = app.camera.target();
    const float gref = nav ? ctx.nav->surface(t.x, t.z) : 0.f;   // street level near the view (the edge never climbs roofs)
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const ImU32 col = withA(hs::kGold, 0.65f), sh = IM_COL32(0, 0, 0, 100);
    const float dash = 3.f, gap = 2.f, step = 1.f;   // m
    // occlusion (A R18: the line must not cut across a tower's facade): march from the ground point toward the eye over
    // the walkable-surface height field (roofs); a sample above the ray hides that part of the line
    const V3 eye = app.camera.eye();
    auto visible = [&](float x, float z) {
        if (!nav) return true;
        const float y0 = gref + 0.15f, dx = eye.x - x, dy = eye.y - y0, dz = eye.z - z;
        const float hl = std::sqrt(dx * dx + dz * dz);
        if (hl < 1.f) return true;
        for (float u = 2.f; u < std::min(hl, 220.f); u += 2.5f) {
            const float f = u / hl;
            if (ctx.nav->surface(x + dx * f, z + dz * f) > y0 + dy * f + 0.3f) return false;
        }
        return true;
    };
    for (size_t k = 0; k < A.size(); ++k) {
        const auto& b = A[k];
        // perimeter: 4 straight sides + 4 quarter circles, walked at `step` m
        const float w = b.x1 - b.x0, d = b.z1 - b.z0, arc = 0.5f * 3.14159265f * r, per = 2.f * (w + d) + 4.f * arc;
        auto at = [&](float u, float& x, float& z) {
            const float segs[8] = {w, arc, d, arc, w, arc, d, arc};
            int i = 0;
            while (i < 7 && u > segs[i]) { u -= segs[i]; ++i; }
            const float q = u / r;   // angle along an arc
            switch (i) {
            case 0: x = b.x0 + u; z = b.z0 - r; break;                                              // bottom side
            case 1: x = b.x1 + r * std::sin(q); z = b.z0 - r * std::cos(q); break;                   // corner x1 z0
            case 2: x = b.x1 + r; z = b.z0 + u; break;
            case 3: x = b.x1 + r * std::cos(q); z = b.z1 + r * std::sin(q); break;
            case 4: x = b.x1 - u; z = b.z1 + r; break;
            case 5: x = b.x0 - r * std::sin(q); z = b.z1 + r * std::cos(q); break;
            case 6: x = b.x0 - r; z = b.z1 - u; break;
            default: x = b.x0 - r * std::cos(q); z = b.z0 - r * std::sin(q); break;
            }
        };
        auto inOther = [&](float x, float z) {
            for (size_t o = 0; o < A.size(); ++o) {
                if (o == k) continue;
                const auto& c = A[o];
                const float dx = std::max({c.x0 - x, 0.f, x - c.x1}), dz = std::max({c.z0 - z, 0.f, z - c.z1});
                if (dx * dx + dz * dz < (r - 0.5f) * (r - 0.5f)) return true;
            }
            return false;
        };
        for (float u = 0.f; u < per; u += dash + gap) {
            float px = 0, pz = 0, qx = 0, qz = 0;
            at(u, px, pz);
            if (inOther(px, pz)) continue;
            ImVec2 prev; bool have = false;
            for (float v = u; v <= std::min(u + dash, per); v += step) {
                at(v, qx, qz);
                float sx, sy;
                if (!visible(qx, qz) || !worldToScreen(app, V3{qx, gref + 0.15f, qz}, sx, sy)) { have = false; continue; }
                const ImVec2 cur(sx, sy);
                if (have) { dl->AddLine(ImVec2(prev.x + 1, prev.y + 1), ImVec2(cur.x + 1, cur.y + 1), sh, 2.5f); dl->AddLine(prev, cur, col, 2.f); }
                prev = cur; have = true;
            }
        }
    }
}

// ---- owner R19 #12: "Following <name>" chip (top centre, under the top bar) while the camera follows a unit ---------
void GameUI::drawFollowChip(AppState& app) {
    const float a = hs::tween(ImGui::GetID("##follow_chip"), followKind_ ? 1.f : 0.f, app.window ? 10.f : 1000.f);
    if (a < 0.02f || followName_.empty()) return;
    const float S = hudScale();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* f = hudFontBold() ? hudFontBold() : ImGui::GetFont();
    ImFont* fr = hudFont() ? hudFont() : f;
    char t[80]; std::snprintf(t, sizeof(t), "Following %s", followName_.c_str());
    const char* hint = "Esc / move camera";
    const float px = 13.f * S, hpx = 11.f * S;
    const ImVec2 ts = f->CalcTextSizeA(px, FLT_MAX, 0.f, t), hs_ = fr->CalcTextSizeA(hpx, FLT_MAX, 0.f, hint);
    const float W = ImGui::GetIO().DisplaySize.x, h = 26.f * S, w = 14.f * S + 18.f * S + ts.x + 12.f * S + hs_.x + 12.f * S;
    const ImVec2 p0(std::round(W * 0.5f - w * 0.5f), std::round(44.f * S - (1.f - a) * 6.f * S)), p1(p0.x + w, p0.y + h);
    dl->AddRectFilled(ImVec2(p0.x + S, p0.y + 2 * S), ImVec2(p1.x + S, p1.y + 2 * S), withA(kShadow, 0.5f * a), h * 0.5f);
    dl->AddRectFilled(p0, p1, withA(IM_COL32(17, 19, 14, 235), a), h * 0.5f);
    dl->AddRect(p0, p1, withA(hs::kGold, 0.55f * a), h * 0.5f, 0, 1.2f * S);
    hs::icon(dl, "eye", ImVec2(p0.x + 14.f * S + 7.f * S, p0.y + h * 0.5f), 14.f * S, withA(hs::kGold, a));
    float x = p0.x + 14.f * S + 18.f * S;
    dl->AddText(f, px, ImVec2(x, p0.y + (h - ts.y) * 0.5f), withA(hs::kBone, a), t);
    x += ts.x + 12.f * S;
    dl->AddText(fr, hpx, ImVec2(x, p0.y + (h - hs_.y) * 0.5f), withA(hs::kDim, a), hint);
}

// =====================================================================================================================
// R20 HUD (docs/R20_APPROVED.md): Abilities tab + targeting + banners, gun Humvee panel, runner alerts. Gameplay data
// comes from the hooks in UiR20.h (C abilities, D gun Humvee, B runners); r20Stub fills them with preview data.
// =====================================================================================================================
static const char* kRunHint = "LMB: mark the target  |  wheel: turn the run (Shift: 15°)  |  Esc: cancel";   // approved wording
static std::string mmss(float s) { const int t = std::max(0, (int)std::ceil(s)); char b[16]; std::snprintf(b, sizeof(b), "%d:%02d", t / 60, t % 60); return b; }

bool GameUI::abilityList(const GameContext& ctx, std::vector<UiAbility>& out) {
    out.clear();
    if (r20.abilities.list) { r20.abilities.list(ctx, out); return !out.empty(); }
    if (!r20Stub) return false;
    const double now = ctx.time;
    UiAbility he; he.id = "bomb.he"; he.label = "Bombardment"; he.cost = 600; he.cooldown = 120.f; he.bombs = 10; he.stripLength = 36.f; he.stripWidth = 9.f;
    he.desc = "The bomber carpet-bombs the marked strip with a stick of high-explosive bombs.";
    he.remaining = (float)std::max(0.0, stubCool_[0] + he.cooldown - now);
    UiAbility fi = he; fi.id = "bomb.fire"; fi.label = "Flame bombardment"; fi.cost = 750; fi.cooldown = 150.f; fi.fire = true;
    fi.desc = "The bomber drops incendiaries along the marked strip. A sheet of fire burns zombies and bodies to ash.";
    fi.remaining = (float)std::max(0.0, stubCool_[1] + fi.cooldown - now);
    out = {he, fi};
    return true;
}
bool GameUI::abilityPlan(const GameContext& ctx, const std::string& id, V3 target, float heading, UiRunPlan& out) {
    out = UiRunPlan{};
    if (r20.abilities.plan) {   // a refused plan (false / !ok) still carries its strip: drawn red with the reason
        out = UiRunPlan{};
        const bool r = r20.abilities.plan(ctx, id, target, heading, out);
        return r || out.ok || out.start.x != out.end.x || out.start.z != out.end.z;
    }
    if (!r20Stub) return false;
    // stub: a straight strip on the heading; refused when the cursor is on a building roof (a stand-in for the corridor check)
    const float L = 36.f, dx = std::sin(heading), dz = std::cos(heading);
    const bool nav = ctx.nav && ctx.nav->ready();
    const float gy = nav ? ctx.nav->surface(target.x, target.z) : target.y;
    out.heading = heading; out.altitude = 22.f;
    out.start = {target.x - dx * L * 0.5f, gy, target.z - dz * L * 0.5f};
    out.end = {target.x + dx * L * 0.5f, gy, target.z + dz * L * 0.5f};
    for (int i = 0; i < 10; ++i) {
        const float t = (float)i / 9.f, side = (i % 2) ? 1.f : -1.f;
        V3 a{out.start.x + (out.end.x - out.start.x) * t + dz * side * 2.4f, gy, out.start.z + (out.end.z - out.start.z) * t - dx * side * 2.4f};
        if (nav) a.y = ctx.nav->surface(a.x, a.z);
        out.aims.push_back(a);
    }
    out.ok = gy < 6.f;
    if (!out.ok) out.why = "No clear run on this heading";
    return true;
}
bool GameUI::abilityStatus(const GameContext& ctx, UiRunStatus& out) {
    out = UiRunStatus{};
    if (r20.abilities.status) return r20.abilities.status(ctx, out);
    if (!r20Stub || stubRun_.callT < -1e8) return false;
    out.id = stubRun_.id; out.target = stubRun_.target;
    out.impactIn = (float)(stubRun_.callT + 6.0 - ctx.time);   // stub: the bomber needs 6 s to reach the strip
    out.active = out.impactIn > -4.f;
    return true;
}
bool GameUI::gunView(const GameContext& ctx, int vehicleId, UiGunVehicle& out) {
    out = UiGunVehicle{};
    if (r20.gun.view) return r20.gun.view(ctx, vehicleId, out);
    if (!r20Stub) return false;
    out.gun = true; out.turretYaw = std::sin((float)ctx.time * 0.7f) * 1.4f; out.firing = std::fmod(ctx.time, 1.6) < 0.6; out.hasTarget = true;
    out.ammo = 160; out.ammoMax = 200; out.driverIn = true; out.gunnerIn = true; out.driverHp = 0.9f; out.gunnerHp = 0.55f;
    return true;
}

// ---- Abilities tab: one token per ability (price, cooldown ring + countdown badge, tooltip card) ---------------------
void GameUI::registerAbilityActions() {
    for (int k = 0; k < 2; ++k) {
        UiAction a;
        a.id = k == 0 ? "ability.he" : "ability.fire";
        a.category = UiCategory::Abilities;
        a.icon = k == 0 ? UiIcon::Bombard : UiIcon::FireBomb;
        a.label = k == 0 ? "Bombardment" : "Flame bombardment";
        a.order = 10 + k;
        auto get = [k](const UiCtx& u, UiAbility& ab) {
            std::vector<UiAbility> v;
            if (!u.ui.abilityList(u.ctx, v)) return false;
            for (const UiAbility& x : v) if (x.fire == (k == 1)) { ab = x; return true; }
            return false;
        };
        a.cost = [get](const UiCtx& u) { UiAbility ab; return get(u, ab) ? ab.cost : -1; };
        a.enabled = [get](const UiCtx& u, std::string* why) {
            UiAbility ab;
            if (!get(u, ab)) { if (why) *why = "Not available yet"; return false; }
            if (ab.remaining > 0.f) { if (why) *why = "Recharging \xC2\xB7 " + mmss(ab.remaining); return false; }
            if (!ab.why.empty()) { if (why) *why = ab.why; return false; }
            return true;
        };
        a.cooldown = [get](const UiCtx& u) { UiAbility ab; if (!get(u, ab) || ab.remaining <= 0.f || ab.cooldown <= 0.f) return -1.f; return 1.f - ab.remaining / ab.cooldown; };
        a.badge = [get](const UiCtx& u) { UiAbility ab; return get(u, ab) && ab.remaining > 0.f ? mmss(ab.remaining) : std::string(); };
        a.tooltip = [get](const UiCtx& u) {
            UiAbility ab; if (!get(u, ab)) return std::string("Calls in the bomber (coming with the abilities update).");
            char b[160]; std::snprintf(b, sizeof(b), "\nStrip %.0f m  |  Bombs %d  |  Cooldown %s", ab.stripLength, ab.bombs, mmss(ab.cooldown).c_str());
            return ab.desc + b;
        };
        a.active = [k](const UiCtx& u) { return u.ui.abilityTargeting() && u.ui.abilityTarget_ == (k == 0 ? "bomb.he" : "bomb.fire"); };
        a.placementHint = [](const UiCtx&) { return std::string(kRunHint); };
        a.onSelect = [k](const UiCtx& u) {
            GameUI& ui = u.ui;
            UiAbility ab; std::vector<UiAbility> v;
            if (ui.abilityList(u.ctx, v)) for (const UiAbility& x : v) if (x.fire == (k == 1)) ab = x;
            const std::string id = ab.id.empty() ? (k == 0 ? "bomb.he" : "bomb.fire") : ab.id;
            ui.beginTargeting(ab.label.empty() ? (k == 0 ? "Bombardment" : "Flame bombardment") : ab.label, kRunHint, [id](const UiCtx& w, V3 p) {
                UiRunPlan plan;
                if (!w.ui.abilityPlan(w.ctx, id, p, w.ui.targetYaw(), plan) || !plan.ok) {
                    w.ui.notify(plan.why.empty() ? std::string("No clear run on this heading") : plan.why, true, w.ctx.time); audio::ui("ui_refused");
                    w.ui.abilityTarget_.clear(); return;
                }
                std::string why;
                bool ok = true;
                if (w.ui.r20.abilities.call) ok = w.ui.r20.abilities.call(w.ctx, id, plan, why);
                else if (w.ui.r20Stub) { w.ui.stubRun_ = {w.ctx.time, id, p}; w.ui.stubCool_[id == "bomb.fire" ? 1 : 0] = w.ctx.time; }
                if (!ok) { w.ui.notify(why.empty() ? std::string("Bomber unavailable") : why, true, w.ctx.time); audio::ui("ui_refused"); }
                else audio::ui("ui_place_confirm");
                w.ui.abilityTarget_.clear();
            });
            ui.abilityTarget_ = id;
            ui.setTargetRotation(ui.runHeading_, [&ui, id](const AppState& app, V3 q, float yaw) {
                ui.runHeading_ = yaw;
                if (!ui.r20Ctx_) return;
                UiRunPlan plan;
                if (ui.abilityPlan(*ui.r20Ctx_, id, q, yaw, plan)) ui.drawRunPlan(app, *ui.r20Ctx_, plan, id == "bomb.fire");
            });
        };
        registerAction(a);
    }
}

// the marked strip: a translucent gold ellipse along the run, the run arrow, a dashed run line and one mark per bomb;
// a refused run turns red and says why; an auto-turned run (A's rule) draws the heading actually flown
void GameUI::drawRunPlan(const AppState& app, const GameContext& ctx, const UiRunPlan& p, bool fire) {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const ImU32 col = p.ok ? (fire ? hs::kWarn : kKhaki) : kBad;
    const V3 c{(p.start.x + p.end.x) * 0.5f, (p.start.y + p.end.y) * 0.5f + 0.1f, (p.start.z + p.end.z) * 0.5f};
    const float dx = p.end.x - p.start.x, dz = p.end.z - p.start.z, L = std::max(1.f, std::sqrt(dx * dx + dz * dz));
    const float ux = dx / L, uz = dz / L, half = L * 0.5f + 4.f, w = 5.5f;
    // ellipse outline + fill (screen-projected ground points)
    std::vector<ImVec2> ring;
    for (int i = 0; i < 48; ++i) {
        const float a = (float)i / 48.f * 6.2831853f, ex = std::cos(a) * half, ew = std::sin(a) * w;
        float sx, sy;
        if (worldToScreen(app, V3{c.x + ux * ex - uz * ew, c.y, c.z + uz * ex + ux * ew}, sx, sy)) ring.push_back(ImVec2(sx, sy));
    }
    if (ring.size() > 8) {
        dl->AddConvexPolyFilled(ring.data(), (int)ring.size(), withA(col, 0.16f));
        dl->AddPolyline(ring.data(), (int)ring.size(), IM_COL32(0, 0, 0, 110), ImDrawFlags_Closed, 3.f * S);
        dl->AddPolyline(ring.data(), (int)ring.size(), withA(col, 0.85f), ImDrawFlags_Closed, 2.f * S);
    }
    // dashed run line beyond the strip (approach in, climb out) + arrow head at the exit
    auto seg = [&](V3 a, V3 b, ImU32 cc, float th) { float ax, ay, bx, by; if (worldToScreen(app, a, ax, ay) && worldToScreen(app, b, bx, by)) dl->AddLine(ImVec2(ax, ay), ImVec2(bx, by), cc, th); };
    for (float t = -half - 22.f; t < half + 10.f; t += 3.f) seg(V3{c.x + ux * t, c.y, c.z + uz * t}, V3{c.x + ux * (t + 1.6f), c.y, c.z + uz * (t + 1.6f)}, withA(col, 0.6f), 1.5f * S);
    const V3 tip{c.x + ux * (half + 13.f), c.y, c.z + uz * (half + 13.f)};
    seg(tip, V3{tip.x - ux * 4.f - uz * 2.6f, c.y, tip.z - uz * 4.f + ux * 2.6f}, withA(col, 0.95f), 2.5f * S);
    seg(tip, V3{tip.x - ux * 4.f + uz * 2.6f, c.y, tip.z - uz * 4.f - ux * 2.6f}, withA(col, 0.95f), 2.5f * S);
    // aim marks (one per bomb)
    for (const V3& a : p.aims) { float sx, sy; if (worldToScreen(app, V3{a.x, a.y + 0.1f, a.z}, sx, sy)) { dl->AddCircleFilled(ImVec2(sx, sy), 3.f * S, withA(col, 0.9f), 10); dl->AddCircle(ImVec2(sx, sy), 5.f * S, IM_COL32(0, 0, 0, 120), 12, 1.f * S); } }
    float sx, sy;
    if (worldToScreen(app, V3{c.x, c.y + 2.f, c.z}, sx, sy)) {
        char lab[96];
        if (!p.ok) std::snprintf(lab, sizeof(lab), "%s", p.why.empty() ? "No clear run on this heading" : p.why.c_str());
        else std::snprintf(lab, sizeof(lab), "%sRun at %.0f m", p.autoTurned ? "Turned to a clear heading \xC2\xB7 " : "", p.altitude);
        worldLabel(sx, sy - 18 * S, lab, p.ok ? (p.autoTurned ? hs::kWarn : hs::kBone) : kBad, p.ok ? kLabelStatus : kLabelAlert, true, !p.ok);
    }
    (void)ctx;
}

// the run banner (top centre, the follow chip's slot): "Bomber inbound · impact in X s", then the cooldown for a while
void GameUI::drawAbilityBanner(AppState& app, const GameContext& ctx) {
    UiRunStatus st;
    if (!abilityStatus(ctx, st) || st.id.empty()) return;
    std::vector<UiAbility> v; abilityList(ctx, v);
    const UiAbility* ab = nullptr; for (const UiAbility& x : v) if (x.id == st.id) ab = &x;
    const bool fire = ab ? ab->fire : st.id == "bomb.fire";
    const std::string name = ab ? ab->label : (fire ? "Flame bombardment" : "Bombardment");
    char t[96];
    if (st.active && st.impactIn > 0.f) std::snprintf(t, sizeof(t), "%s inbound \xC2\xB7 impact in %.1f s", fire ? "Flame bomber" : "Bomber", st.impactIn);
    else if (ab && ab->remaining > 0.f && ab->cooldown - ab->remaining < 12.f) std::snprintf(t, sizeof(t), "%s \xC2\xB7 cooldown %s", name.c_str(), mmss(ab->remaining).c_str());
    else return;
    if (followKind_) return;   // the follow chip owns the slot
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* f = hudFontBold() ? hudFontBold() : F;
    const float px = 13.f * S, h = 26.f * S;
    const ImVec2 ts = f->CalcTextSizeA(px, FLT_MAX, 0.f, t);
    const float W = ImGui::GetIO().DisplaySize.x, w = 14.f * S + 20.f * S + ts.x + 14.f * S;
    const ImVec2 p0(std::round(W * 0.5f - w * 0.5f), std::round(44.f * S)), p1(p0.x + w, p0.y + h);
    dl->AddRectFilled(ImVec2(p0.x + S, p0.y + 2 * S), ImVec2(p1.x + S, p1.y + 2 * S), withA(kShadow, 0.5f), h * 0.5f);
    dl->AddRectFilled(p0, p1, IM_COL32(17, 19, 14, 235), h * 0.5f);
    dl->AddRect(p0, p1, withA(fire ? hs::kWarn : kKhaki, 0.6f), h * 0.5f, 0, 1.2f * S);
    hs::icon(dl, "bomber", ImVec2(p0.x + 14.f * S + 8.f * S, p0.y + h * 0.5f), 16.f * S, fire ? hs::kWarn : kKhaki);
    dl->AddText(f, px, ImVec2(p0.x + 14.f * S + 20.f * S, p0.y + (h - ts.y) * 0.5f), hs::kBone, t);
    // the target on the ground while the bomber is inbound
    float sx, sy;
    if (st.active && st.impactIn > 0.f && worldToScreen(app, st.target, sx, sy)) {
        const float pulse = 0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 6.f);
        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        bg->AddEllipse(ImVec2(sx, sy), ImVec2((18.f + 6.f * pulse) * S, (9.f + 3.f * pulse) * S), withA(fire ? hs::kWarn : kKhaki, 0.5f + 0.4f * pulse), 0.f, 36, 2.f * S);
    }
}

// runners closing in on a squad: one alert per wave (clickable: jumps there) + a pulsing marker on the nearest
void GameUI::drawRunnerAlerts(AppState& app, const GameContext& ctx) {
    UiRunnerAlert ra;
    bool any = false;
    if (r20.runners.closing) any = r20.runners.closing(ctx, ra) && ra.count > 0;
    if (!any) return;
    if (ctx.time - runnerAlertT_ > 20.0) {
        runnerAlertT_ = ctx.time;
        char t[80]; std::snprintf(t, sizeof(t), "Runners! %d sprinting at your squad", ra.count);
        notifyAt(t, true, ctx.time, ra.nearest);
    }
    float sx, sy;
    if (worldToScreen(app, ra.nearest + V3{0, 2.4f, 0}, sx, sy)) {
        const float pulse = 0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 9.f);
        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        bg->AddCircleFilled(ImVec2(sx, sy), 10.f * S, IM_COL32(21, 23, 15, 220), 20);
        bg->AddCircle(ImVec2(sx, sy), (10.f + 3.f * pulse) * S, withA(kBad, 0.5f + 0.5f * pulse), 20, 2.f * S);
        hs::icon(bg, "runner", ImVec2(sx, sy), 13.f * S, kBad);
    }
}


// ---- giants (docs/GIANTS_APPROVED.md 6): a health bar over each giant (name, HP with a trailing damage chunk, sac pips),
// "Giant approaching" once per giant when it comes within 120 m of a squad (clickable notice) + an off-screen edge arrow
// while it is out of view, and a boss bar at the top while one is within 60 m of your units (the biggest / nearest)
void GameUI::drawGiants(AppState& app, const GameContext& ctx) {
    std::vector<UiGiant> gs;
    if (giants.list) giants.list(ctx, gs);
    for (const UiGiant& g : giantStub) gs.push_back(g);
    if (gs.empty()) { giantSeen_.clear(); return; }
    // nearest squad (centre) per giant
    std::vector<V3> sqc;
    if (ctx.squads && ctx.soldiers) for (const Squad& q : ctx.squads->squads) { V3 c; if (!q.deploying && squadCentre(q, *ctx.soldiers, c)) sqc.push_back(c); }
    const float dt = std::min(0.1f, ImGui::GetIO().DeltaTime);
    const float W = ImGui::GetIO().DisplaySize.x, H = ImGui::GetIO().DisplaySize.y;
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    ImFont* FBd = hudFontBold() ? hudFontBold() : F;
    static const ImU32 kRad = IM_COL32(200, 245, 60, 255);
    const UiGiant* boss = nullptr; float bossD = 1e9f; GiantSeen* bossSeen = nullptr;
    float arrowTop = 56.f * S;   // off-screen arrows stay clear of the top bar and of the boss bar
    for (const UiGiant& g : gs) {
        float dmin = 1e9f; for (const V3& c : sqc) dmin = std::min(dmin, std::hypot(c.x - g.pos.x, c.z - g.pos.z));
        if (dmin < 60.f && !g.dying) arrowTop = std::max(arrowTop, 82.f * S + 12.f * S + 10.f * S + 30.f * S);
    }
    std::vector<GiantSeen> keep;
    for (const UiGiant& g : gs) {
        GiantSeen* sp = nullptr;
        for (GiantSeen& x : giantSeen_) if (x.id == g.id) sp = &x;
        const float frac = std::clamp(g.hp / std::max(1.f, g.hpMax), 0.f, 1.f);
        GiantSeen gsn = sp ? *sp : GiantSeen{g.id, frac, frac};   // first sight: no damage chunk
        if (frac < gsn.shownHp - 1e-4f) gsn.hitT = ctx.time;
        gsn.shownHp = frac;
        gsn.lag = frac >= gsn.lag ? frac : std::max(frac, gsn.lag - dt * (ctx.time - gsn.hitT > 0.45 ? 0.6f : 0.f));   // the damage chunk drains after 0.45 s
        float dmin = 1e9f; for (const V3& c : sqc) dmin = std::min(dmin, std::hypot(c.x - g.pos.x, c.z - g.pos.z));
        if (dmin < 120.f && !g.dying && ctx.time - gsn.alertT > 60.0) {
            gsn.alertT = ctx.time;
            char t[96]; std::snprintf(t, sizeof(t), "Giant approaching: %s (%.0f m tall)", g.name.c_str(), g.height);
            notifyAt(t, true, ctx.time, g.pos);
        }
        if (dmin < 60.f && !g.dying && (!boss || g.tier > boss->tier || (g.tier == boss->tier && dmin < bossD))) { boss = &g; bossD = dmin; }
        keep.push_back(gsn);
        // ---- the bar over the giant
        float sx, sy;
        const bool front = projectAny(app, g.pos + V3{0, g.height * 1.06f + 0.6f, 0}, sx, sy);
        if (front) {   // a steep camera projects "above the head" into the body: sit the bar above the highest screen point of the
            // giant's top outline (a square of half side 0.45 x height around it, at its height; the Behemoth is long on all fours)
            const float r = g.height * (g.tier == 2 ? 0.6f : 0.45f);
            for (const V3 o : {V3{r, 0, r}, V3{-r, 0, r}, V3{r, 0, -r}, V3{-r, 0, -r}}) {
                float qx, qy;
                if (projectAny(app, g.pos + V3{o.x, g.height, o.z}, qx, qy)) sy = std::min(sy, qy - 6.f * S);
            }
        }
        const bool onScreen = front && sx > 0 && sy > 0 && sx < W && sy < H;
        if (onScreen) {
            const float a = g.dying ? 0.4f : 1.f;
            const float bw = (g.tier == 3 ? 190.f : g.tier == 2 ? 140.f : 100.f) * S, bh = (g.tier == 3 ? 9.f : 7.f) * S;
            const ImVec2 p0(std::round(sx - bw * 0.5f), std::round(sy)), p1(p0.x + bw, p0.y + bh);
            const char* nm = g.name.c_str();
            const ImVec2 ts = FBd->CalcTextSizeA(12.f * S, FLT_MAX, 0.f, nm);
            hs::icon(bg, "biohazard", ImVec2(p0.x + 6.f * S, p0.y - 9.f * S), 12.f * S, withA(kRad, a));
            bg->AddText(FBd, 12.f * S, ImVec2(p0.x + 15.f * S + S, p0.y - 16.f * S + S), withA(kShadow, 0.8f * a), nm);
            bg->AddText(FBd, 12.f * S, ImVec2(p0.x + 15.f * S, p0.y - 16.f * S), withA(hs::kBone, a), nm);
            char hp[32]; std::snprintf(hp, sizeof(hp), "%.0f", std::ceil(g.hp));
            const ImVec2 hs_ = F->CalcTextSizeA(11.f * S, FLT_MAX, 0.f, hp);
            bg->AddText(F, 11.f * S, ImVec2(p1.x - hs_.x, p0.y - 15.f * S), withA(kDim, a), hp);
            (void)ts;
            bg->AddRectFilled(ImVec2(p0.x - S, p0.y - S), ImVec2(p1.x + S, p1.y + S), withA(IM_COL32(12, 13, 10, 255), 0.85f * a), 2.f * S);
            bg->AddRectFilled(p0, ImVec2(p0.x + bw * gsn.lag, p1.y), withA(IM_COL32(255, 236, 200, 255), 0.85f * a), 1.f * S);   // damage chunk
            const ImU32 fc = frac > 0.5f ? kRad : frac > 0.2f ? kAmber : kBad;
            bg->AddRectFilled(p0, ImVec2(p0.x + bw * frac, p1.y), withA(fc, a), 1.f * S);
            if (ctx.time - gsn.hitT < 0.12) bg->AddRect(ImVec2(p0.x - 2 * S, p0.y - 2 * S), ImVec2(p1.x + 2 * S, p1.y + 2 * S), withA(IM_COL32(255, 255, 255, 255), 0.7f), 2.f * S, 0, 1.2f * S);
            // sac pips: glowing = intact (up to 20)
            const int n = std::min(g.sacsMax, 20);
            if (n > 0) {
                const float pw = std::min(6.f * S, (bw - 2 * S) / n - S), y = p1.y + 3.f * S;
                for (int k = 0; k < n; ++k) {
                    const ImVec2 q0(p0.x + k * (pw + S), y);
                    bg->AddRectFilled(q0, ImVec2(q0.x + pw, y + 3.f * S), k < g.sacs ? withA(kRad, a) : withA(IM_COL32(60, 64, 40, 255), 0.8f * a), 1.f);
                }
            }
        } else if (!g.dying && dmin < 180.f) {
            // ---- off-screen arrow on the screen edge, pointing at the giant: icon + tier name + distance
            const float cx = W * 0.5f, cy = H * 0.5f, dx = sx - cx, dy = sy - cy, L = std::max(1.f, std::hypot(dx, dy));
            const float ux = dx / L, uy = dy / L, mx = W * 0.5f - 46.f * S, my = H * 0.5f - (uy < 0 ? arrowTop : 56.f * S);
            const float k = std::min(std::fabs(ux) > 1e-4f ? mx / std::fabs(ux) : 1e9f, std::fabs(uy) > 1e-4f ? my / std::fabs(uy) : 1e9f);
            const ImVec2 c(cx + ux * k, cy + uy * k);
            const float pulse = 0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 5.f);
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            fg->AddCircleFilled(c, 17.f * S, IM_COL32(21, 23, 15, 225), 24);
            fg->AddCircle(c, (17.f + 3.f * pulse) * S, withA(kBad, 0.45f + 0.45f * pulse), 24, 2.f * S);
            hs::icon(fg, "biohazard", c, 18.f * S, kRad);
            const ImVec2 tip(c.x + ux * 27.f * S, c.y + uy * 27.f * S), b1(c.x + ux * 19.f * S - uy * 7.f * S, c.y + uy * 19.f * S + ux * 7.f * S), b2(c.x + ux * 19.f * S + uy * 7.f * S, c.y + uy * 19.f * S - ux * 7.f * S);
            fg->AddTriangleFilled(tip, b1, b2, kBad);
            char t[48]; std::snprintf(t, sizeof(t), "%s %.0f m", g.name.c_str(), dmin < 1e8f ? dmin : 0.f);
            const ImVec2 ts = FBd->CalcTextSizeA(11.f * S, FLT_MAX, 0.f, t);
            const ImVec2 tp(std::clamp(c.x - ts.x * 0.5f, 4.f * S, W - ts.x - 4.f * S), c.y + (uy > 0.5f ? -36.f : 22.f) * S);
            fg->AddText(FBd, 11.f * S, ImVec2(tp.x + S, tp.y + S), withA(kShadow, 0.9f), t);
            fg->AddText(FBd, 11.f * S, tp, hs::kBone, t);
        }
    }
    giantSeen_ = keep;
    for (GiantSeen& x : giantSeen_) if (boss && x.id == boss->id) bossSeen = &x;
    // ---- boss bar (top centre, under the run banner's slot)
    if (boss && bossSeen) {
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        const float bw = std::min(560.f * S, W * 0.5f), bh = 12.f * S, y = 82.f * S;
        const ImVec2 p0(std::round(W * 0.5f - bw * 0.5f), y), p1(p0.x + bw, y + bh);
        const float frac = std::clamp(boss->hp / std::max(1.f, boss->hpMax), 0.f, 1.f);
        char t[96]; std::snprintf(t, sizeof(t), "%s", boss->name.c_str());
        const char* sub = boss->tier == 3 ? "12x zombie" : boss->tier == 2 ? "6x zombie" : "3x zombie";
        const ImVec2 ts = FBd->CalcTextSizeA(15.f * S, FLT_MAX, 0.f, t);
        fg->AddRectFilled(ImVec2(p0.x - 10 * S, p0.y - 26 * S), ImVec2(p1.x + 10 * S, p1.y + 10 * S), IM_COL32(14, 15, 11, 215), 6.f * S);
        fg->AddRect(ImVec2(p0.x - 10 * S, p0.y - 26 * S), ImVec2(p1.x + 10 * S, p1.y + 10 * S), withA(kRad, 0.35f), 6.f * S, 0, 1.f * S);
        hs::icon(fg, "biohazard", ImVec2(p0.x + 8 * S, p0.y - 13 * S), 16.f * S, kRad);
        fg->AddText(FBd, 15.f * S, ImVec2(p0.x + 22 * S, p0.y - 22 * S), hs::kBone, t);
        fg->AddText(F, 11.f * S, ImVec2(p0.x + 30 * S + ts.x, p0.y - 19 * S), kDim, sub);
        char hp[48]; std::snprintf(hp, sizeof(hp), "%.0f / %.0f  \xC2\xB7  sacs %d/%d", std::ceil(boss->hp), boss->hpMax, boss->sacs, boss->sacsMax);
        const ImVec2 hs_ = F->CalcTextSizeA(11.f * S, FLT_MAX, 0.f, hp);
        fg->AddText(F, 11.f * S, ImVec2(p1.x - hs_.x, p0.y - 19 * S), kDim, hp);
        fg->AddRectFilled(p0, p1, IM_COL32(32, 34, 26, 255), 2.f * S);
        fg->AddRectFilled(p0, ImVec2(p0.x + bw * bossSeen->lag, p1.y), IM_COL32(255, 236, 200, 230), 2.f * S);
        fg->AddRectFilled(p0, ImVec2(p0.x + bw * frac, p1.y), frac > 0.5f ? kRad : frac > 0.2f ? kAmber : kBad, 2.f * S);
        for (int k = 1; k < 10; ++k) fg->AddLine(ImVec2(p0.x + bw * k / 10.f, p0.y), ImVec2(p0.x + bw * k / 10.f, p1.y), IM_COL32(14, 15, 11, 150), 1.f);
        if (ctx.time - bossSeen->hitT < 0.12) fg->AddRect(ImVec2(p0.x - 2 * S, p0.y - 2 * S), ImVec2(p1.x + 2 * S, p1.y + 2 * S), IM_COL32(255, 255, 255, 180), 2.f * S, 0, 1.5f * S);
    }
}

} // namespace ttz::game
