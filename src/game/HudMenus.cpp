// HUD v2 menus (part of GameUI; preview docs/ui_preview/screens_c.js "pause", "keys", "menu"): Esc pause menu as four
// plain words on a shade from the left, a settings column (music, UI scale, depth of field, clouds), a static key
// bindings page read from the real handlers, and a minimal main menu shown once at start in windowed runs only
// (never headless: scripted captures and tests start straight into play).
#include "game/GameUI.h"
#include "game/HudStyle.h"
#include "audio/Audio.h"   // [SOUND HOOK]

#include "app/App.h"
#include "game/Config.h"
#include "game/Economy.h"
#include "game/Progression.h"
#include "game/Soldiers.h"
#include "imgui.h"

#include <SDL3/SDL.h>
#include <fstream>
#include <sstream>
#include <string>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <utility>
#include <vector>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace ttz::game {

namespace {
float mS = 1.f;
constexpr ImGuiID kAppearId = 0x4D454E55u;   // menu fade-in tween
ImFont* mF = nullptr;    // Archivo medium
ImFont* mFB = nullptr;   // Archivo bold

ImU32 alphaOf(ImU32 c, float a) { return (c & 0x00FFFFFFu) | ((ImU32)(std::clamp(a, 0.f, 1.f) * (float)((c >> 24) & 0xFF)) << 24); }
ImVec2 msize(ImFont* f, float px, const char* t) { return f->CalcTextSizeA(px * mS, FLT_MAX, 0.f, t); }
void mtext(ImDrawList* dl, ImFont* f, float x, float y, ImU32 col, float px, const char* t) { hs::textShadow(dl, f, px * mS, ImVec2(x, y), col, t); }
bool mhit(const char* id, ImVec2 a, ImVec2 b, bool* hov) {
    ImGui::SetCursorScreenPos(a);
    const bool c = ImGui::InvisibleButton(id, ImVec2(std::max(1.f, b.x - a.x), std::max(1.f, b.y - a.y)));
    *hov = ImGui::IsItemHovered();
    return c;
}
void hoverTick(ImGuiID id, bool hov) {
    static ImGuiID last = 0;
    if (!hov) { if (last == id) last = 0; return; }
    if (last != id) { last = id; audio::ui("ui_hover"); }   // [UI SOUND via D's audio::ui]
}
// shade from the left: the world dims (base), then a horizontal gradient (x fraction, alpha stops) darkens the words' side
void shade(ImDrawList* dl, float base, std::initializer_list<std::pair<float, float>> stops, float a = 1.f) {
    const ImVec2 D = ImGui::GetIO().DisplaySize;
    dl->AddRectFilled(ImVec2(0, 0), D, IM_COL32(0, 0, 0, (int)(255 * base * a)));
    const std::pair<float, float>* prev = nullptr;
    for (const auto& st : stops) {
        if (prev) {
            const ImU32 c0 = IM_COL32(6, 7, 5, (int)(255 * prev->second * a)), c1 = IM_COL32(6, 7, 5, (int)(255 * st.second * a));
            dl->AddRectFilledMultiColor(ImVec2(std::round(D.x * prev->first), 0), ImVec2(std::round(D.x * st.first), D.y), c0, c1, c1, c0);
        }
        prev = &st;
    }
}
// text squeezed horizontally (the preview's font-stretch on the title), with the HUD drop shadow
void condText(ImDrawList* dl, ImFont* f, float x, float y, ImU32 col, float px, const char* t, float stretch) {
    const int v0 = dl->VtxBuffer.Size;
    hs::textShadow(dl, f, px * mS, ImVec2(x, y), col, t);
    for (int i = v0; i < dl->VtxBuffer.Size; ++i) dl->VtxBuffer[i].pos.x = x + (dl->VtxBuffer[i].pos.x - x) * stretch;
}
// a big plain word: hover lifts it (slides right a touch, brighter), `on` = gold with a pop when it switches on
bool word(ImDrawList* dl, const char* id, const char* label, float x, float y, float px, bool on, bool dim, ImU32 hovCol = IM_COL32(255, 255, 255, 255)) {
    const ImVec2 ts = msize(mFB, px, label);
    bool hov = false;
    const bool clicked = mhit(id, ImVec2(x - 6 * mS, y), ImVec2(x + ts.x + 14 * mS, y + ts.y), &hov);
    const ImGuiID gid = ImGui::GetID(id);
    hoverTick(gid, hov);
    if (clicked) hs::kick(gid);
    const float lift = hs::tween(gid, hov ? 1.f : 0.f, 16.f);
    const float pop = hs::springPop(hs::pulse(gid, 0.3f));
    const ImU32 col = on ? hs::kGold : hov ? hovCol : dim ? hs::kMute : hs::kBone;
    mtext(dl, mFB, x + lift * 6 * mS, y - (pop - 1.f) * ts.y * 0.5f, col, px * pop, label);
    return clicked;
}
// small text link ("Cancel", "Back")
bool link(ImDrawList* dl, const char* id, const char* label, float x, float y, ImU32 col, float px = 14.f, bool bold = false) {
    ImFont* lf = bold ? mFB : mF;
    const ImVec2 ts = msize(lf, px, label);
    bool hov = false;
    const bool c = mhit(id, ImVec2(x, y), ImVec2(x + ts.x, y + ts.y + 3 * mS), &hov);
    hoverTick(ImGui::GetID(id), hov);
    mtext(dl, lf, x, y, hov ? IM_COL32(255, 255, 255, 255) : col, px, label);
    if (hov) dl->AddLine(ImVec2(x, y + ts.y + 2 * mS), ImVec2(x + ts.x, y + ts.y + 2 * mS), alphaOf(IM_COL32(255, 255, 255, 255), 0.7f), 1.f * mS);
    return c;
}
// slider with a gliding fill; returns true while it changed this frame. `v` 0..1; `released` set when the drag ends.
bool slider(ImDrawList* dl, const char* id, float x, float y, float w, float& v, bool muted, bool* released = nullptr) {
    const float h = 18 * mS;
    bool hov = false;
    mhit(id, ImVec2(x, y), ImVec2(x + w, y + h), &hov);
    const ImGuiID gid = ImGui::GetID(id);
    hoverTick(gid, hov);
    bool changed = false;
    if (ImGui::IsItemActive()) {
        const float nv = std::clamp((ImGui::GetIO().MousePos.x - x) / w, 0.f, 1.f);
        changed = std::fabs(nv - v) > 1e-4f;
        v = nv;
    }
    if (released) *released = ImGui::IsItemDeactivated();
    const float shown = hs::tween(gid, v, 20.f);
    const float lift = hs::tween(gid + 1, hov || ImGui::IsItemActive() ? 1.f : 0.f, 16.f);
    const float cy = y + h * 0.5f, th = (3.f + lift) * mS;
    dl->AddRectFilled(ImVec2(x, cy - th * 0.5f), ImVec2(x + w, cy + th * 0.5f), IM_COL32(255, 255, 255, 40), th);
    const ImU32 fill = muted ? alphaOf(hs::kDim, 0.6f) : hs::kBone;
    dl->AddRectFilled(ImVec2(x, cy - th * 0.5f), ImVec2(x + w * shown, cy + th * 0.5f), fill, th);
    dl->AddCircleFilled(ImVec2(x + w * shown, cy + 1 * mS), (6.f + 2.f * lift) * mS, IM_COL32(0, 0, 0, 110));
    dl->AddCircleFilled(ImVec2(x + w * shown, cy), (6.f + 2.f * lift) * mS, muted ? hs::kDim : hs::kBone);
    return changed;
}
// on / off switch: a pill with a gliding knob, gold when on, pop when switched
bool toggle(ImDrawList* dl, const char* id, float x, float y, bool on) {
    const float w = 34 * mS, h = 18 * mS;
    bool hov = false;
    const bool c = mhit(id, ImVec2(x, y), ImVec2(x + w, y + h), &hov);
    const ImGuiID gid = ImGui::GetID(id);
    hoverTick(gid, hov);
    if (c) hs::kick(gid);
    const float k = hs::tween(gid, on ? 1.f : 0.f, 18.f);
    const float pop = hs::springPop(hs::pulse(gid, 0.3f));
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), on ? alphaOf(hs::kGold, 0.9f) : IM_COL32(255, 255, 255, hov ? 70 : 45), h * 0.5f);
    const float r = (h * 0.5f - 3 * mS) * pop;
    dl->AddCircleFilled(ImVec2(x + h * 0.5f + (w - h) * k, y + h * 0.5f), r, on ? hs::kInk : hs::kBone);
    return c;
}
bool speakerBtn(ImDrawList* dl, const char* id, float x, float y, bool muted) {
    const float s = 20 * mS;
    bool hov = false;
    const bool c = mhit(id, ImVec2(x, y - 1 * mS), ImVec2(x + s, y + s), &hov);
    const ImGuiID gid = ImGui::GetID(id);
    hoverTick(gid, hov);
    if (c) hs::kick(gid);
    const float pop = hs::springPop(hs::pulse(gid, 0.3f));
    hs::icon(dl, muted ? "speakerOff" : "speaker", ImVec2(x + s * 0.5f, y + s * 0.5f), s * pop, muted ? hs::kBad : hov ? hs::kBone : hs::kDim, true);
    return c;
}
void keycap(ImDrawList* dl, float& x, float y, const char* k) {
    const ImVec2 ts = msize(mFB, 12.f, k);
    const float w = std::max(20 * mS, ts.x + 12 * mS), h = 20 * mS;
    if (!dl) { x += w + 4 * mS; return; }
    dl->AddRectFilled(ImVec2(x, y + 2 * mS), ImVec2(x + w, y + h + 2 * mS), IM_COL32(120, 114, 96, 255), 3 * mS);
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), hs::kBone, 3 * mS);
    dl->AddText(mFB, 12.f * mS, ImVec2(x + (w - ts.x) * 0.5f, y + (h - ts.y) * 0.5f), hs::kInk, k);
    x += w + 4 * mS;
}
void sep(ImDrawList* dl, float& x, float y, const char* s) {
    if (dl) mtext(dl, mF, x, y + 2 * mS, hs::kMute, 13.f, s);
    x += msize(mF, 13.f, s).x + 4 * mS;
}
// a key row: keys as "Ctrl&1" (caps joined with a drawn +), "/" between alternatives, "-" for ranges. The caps end at
// `keyEnd` (right-aligned, so the eye reads down the keys), the text starts at descX and wraps at descW.
// dl == nullptr: only measures. Returns the width of the caps (measure) or the row height (draw).
float keyRow(ImDrawList* dl, float keyEnd, float y, float descX, float descW, const char* keys, const char* desc) {
    if (dl) { const float kw = keyRow(nullptr, 0.f, 0.f, 0.f, 0.f, keys, desc); keyEnd -= kw; }
    const float x = keyEnd;
    char buf[96]; std::snprintf(buf, sizeof(buf), "%s", keys);
    float cx = x;
    char* p = buf;
    while (*p) {
        char* q = p;
        while (*q && *q != '&' && *q != '/' && *q != '~') ++q;
        const char d = *q; *q = 0;
        if (*p) keycap(dl, cx, y, p);
        if (d == '&') sep(dl, cx, y, "+");
        else if (d == '/') sep(dl, cx, y, "/");
        else if (d == '~') sep(dl, cx, y, "-");
        p = d ? q + 1 : q;
    }
    if (!dl) return cx - x - 4 * mS;
    const float px = 14.f * mS;
    const ImVec2 ds = mF->CalcTextSizeA(px, FLT_MAX, descW, desc);
    dl->AddText(mF, px, ImVec2(descX, y + 3 * mS + 1 * mS), IM_COL32(0, 0, 0, 170), desc, nullptr, descW);
    dl->AddText(mF, px, ImVec2(descX, y + 3 * mS), hs::kBone, desc, nullptr, descW);
    return std::max(29.f * mS, ds.y + 12 * mS);
}
struct KRow { const char* keys; const char* desc; };
struct KGroup { const char* title; const char* icon; std::vector<KRow> rows; };
// the real bindings (GameUI.cpp handleEvent, HudBar.cpp actionHotkey, FortUI.cpp, BuildingGame.cpp, App.cpp)
const std::vector<KGroup>& keyGroups() {
    static const std::vector<KGroup> g = {
        {"Dock", "crate", {{"1~7", "Pick a counter in the open category"}, {"Tab/Shift&Tab", "Next / previous category"}}},
        {"Squads", "troops", {{"Ctrl&1~9", "Select squad n; Shift adds"}, {".", "Next squad"}, {"H", "Halt"}, {"P", "Pace: auto, run, walk"},
                              {"G", "Garrison a building"}}},
        {"Placing", "build", {{"Wheel", "Rotate (fine)"}, {"Shift+Wheel", "Rotate 15\xC2\xB0"}, {"Enter", "Finish wall"}, {"Backspace", "Remove last point"},
                              {"Shift", "Snap wall to 15\xC2\xB0"}, {"Ctrl&Z", "Undo build"}, {"Esc", "Cancel"}}},
        {"Camera", "eye", {{"W/A/S/D", "Pan (or arrow keys)"}, {"Shift", "Pan faster"}, {"Q/E", "Turn"}, {"Wheel", "Zoom"},
                           {"Right drag", "Pan"}, {"Alt&Left drag", "Rotate"}}},
        {"System", "cog", {{"Esc", "Cancel, then deselect, then pause"}, {"Space", "Pause"}, {"+/-", "Game speed"}, {"F12", "Screenshot"},
                           {"F1", "Hide the interface"}}},
    };
    return g;
}
} // namespace

// ---- persisted settings: <SDL pref path>/settings.json (volumes, mutes, UI scale, DOF, clouds) ---------------------
// Windowed runs only: headless tests and captures always start from the defaults.
static std::string settingsFile() {
    char* d = SDL_GetPrefPath("TinyTinyZombies", "TinyTinyZombies");
    if (!d) return std::string();
    std::string p = std::string(d) + "settings.json";
    SDL_free(d);
    return p;
}
int savedGfxPreset() {   // [UI GFX HOOK] App, before Renderer::init: the saved preset (High when none)
    std::ifstream f(settingsFile());
    if (!f.good()) return 2;
    std::stringstream ss; ss << f.rdbuf(); const std::string j = ss.str();
    const size_t p = j.find("\"gfx\""), c = p == std::string::npos ? p : j.find(':', p);
    return c == std::string::npos ? 2 : std::clamp((int)std::lround(std::strtof(j.c_str() + c + 1, nullptr)), -1, 3);
}
std::string GameUI::settingsText(const AppState& app) const {
    std::ostringstream o;
    o << "{\n  \"version\": 1,\n  \"volume\": [";
    for (int k = 0; k < 6; ++k) o << (k ? ", " : "") << busVol_[k];
    o << "],\n  \"mute\": [";
    for (int k = 0; k < 6; ++k) o << (k ? ", " : "") << (busMute_[k] ? 1 : 0);
    o << "],\n  \"uiScale\": " << uiScaleUser_
      << ",\n  \"clouds\": " << (app.renderSettings.clouds ? 1 : 0)
      << ",\n  \"gfx\": " << gfxPreset_
      << ",\n  \"colourBlind\": " << (hs::colourBlind() ? 1 : 0) << ",\n  \"tips\": " << (tipsOff_ ? 0 : 1) << ",\n  \"tipsSeen\": " << tipsSeen_ << "\n}\n";
    return o.str();
}
// graphics quality presets (Settings > Graphics), wired to the existing RenderSettings; applied live (MSAA: at launch)
namespace {
struct GfxP { float scale; int mapSize; bool single; int every; int dofQ; bool clouds, gasHalf, fxHalf; int fxDiv, lights, msaa; };
const GfxP kGfx[4] = {
    {0.6f, 0, true, 3, 0, false, true, true, 4, 4, 1},         // Low (owner R18 #18): shadows OFF, 60 % 3D resolution, no
                                                                  // clouds, no MSAA, DOF at quarter res (DOF is ON on every preset)
    {0.8f, 1024, false, 1, 1, true, true, true, 2, 6, 2},      // Medium: 80 %, 1024 shadows, MSAA 2x
    {1.0f, 2048, false, 1, 2, true, true, true, 2, 8, 4},      // High (default: the engine defaults), MSAA 4x
    {1.0f, 4096, false, 1, 2, true, false, false, 2, 12, 4},   // Ultra: full-res gas / explosions, 4096 shadow map
};
}
static void applyGfx(AppState& app, int q) {
    if (q < 0 || q > 3) return;
    RenderSettings& rs = app.renderSettings;
    // GPU survey: Low draws the city's LOD1 from 120 m (engine default 210)
    app.cityRenderer.settings.lod1Dist = q == 0 ? 120.f : 210.f;
    const GfxP& p = kGfx[q];
    rs.renderScale = p.scale; rs.shadows = p.mapSize > 0; rs.shadowMap = p.mapSize > 0; rs.shadowMapSize = std::max(p.mapSize, 1024);
    rs.shadowSingle = p.single; rs.shadowEvery = p.every;
    rs.tiltShift = true;   // owner R18 #18: DOF is the game's look, never a setting (--perf-off dof stays for tests)
    rs.dofQuality = p.dofQ;   // GPU survey: 0 quarter-res / 25 taps (Low), 1 half-res (Medium), 2 full (High / Ultra)
    rs.clouds = p.clouds; rs.gasHalfRes = p.gasHalf; rs.fxHalfRes = p.fxHalf; rs.fxResDiv = p.fxDiv;
    rs.maxFireLights = p.lights;
}
int gfxMsaa(int preset) { return preset >= 0 && preset <= 3 ? kGfx[preset].msaa : 4; }
static void applyAudio(const float* vol, const bool* mute) {
    static const audio::Bus kBus[6] = {audio::Bus::Count, audio::Bus::Sfx, audio::Bus::Voice, audio::Bus::Amb, audio::Bus::Ui, audio::Bus::Music};
    for (int k = 0; k < 6; ++k) {
        const float v = mute[k] ? 0.f : vol[k];
        if (k == 0) audio::setMasterVolume(v); else audio::setBusVolume(kBus[k], v);
    }
}
void GameUI::loadSettings(AppState& app) {
    settingsLoaded_ = true;
    const std::string path = settingsFile();
    std::ifstream f(path);
    // the command line's render options (--render-scale, --perf-off, --gas/fx-full-res) win over the preset
    const bool cliGfx = app.opt.renderScale != 1.f || !app.opt.perfOff.empty() || app.opt.gasFullRes || app.opt.fxFullRes;
    if (!f.good()) { if (!cliGfx) applyGfx(app, gfxPreset_); settingsSnap_ = settingsText(app); return; }
    std::stringstream ss; ss << f.rdbuf(); const std::string j = ss.str();
    auto arr = [&](const char* key, float* out, int n) {   // tiny reader for this file's own format
        const size_t p = j.find(std::string("\"") + key + "\"");
        if (p == std::string::npos) return;
        size_t q = j.find('[', p);
        for (int k = 0; k < n && q != std::string::npos; ++k) { out[k] = std::strtof(j.c_str() + q + 1, nullptr); q = j.find(',', q + 1); if (q != std::string::npos && q > j.find(']', p)) break; }
    };
    auto num = [&](const char* key, float def) {
        const size_t p = j.find(std::string("\"") + key + "\"");
        if (p == std::string::npos) return def;
        const size_t c = j.find(':', p);
        return c == std::string::npos ? def : std::strtof(j.c_str() + c + 1, nullptr);
    };
    float vol[6] = {1, 1, 1, 1, 1, 1}, mute[6] = {0, 0, 0, 0, 0, 0};
    arr("volume", vol, 6); arr("mute", mute, 6);
    for (int k = 0; k < 6; ++k) { busVol_[k] = std::clamp(vol[k], 0.f, 1.f); busMute_[k] = mute[k] > 0.5f; }
    applyAudio(busVol_, busMute_);
    uiScaleUser_ = std::clamp(num("uiScale", 0.f), 0.f, 2.f);
    if (uiScaleUser_ >= 0.75f) ImGui::GetStyle().FontScaleMain = uiScaleUser_;
    gfxPreset_ = std::clamp((int)std::lround(num("gfx", 2.f)), -1, 3);
    if (!cliGfx) applyGfx(app, gfxPreset_ < 0 ? 2 : gfxPreset_);   // custom: High, then the toggles below
    app.renderSettings.clouds = num("clouds", app.renderSettings.clouds ? 1.f : 0.f) > 0.5f;
    tipsOff_ = num("tips", 1.f) < 0.5f;
    hs::setColourBlind(num("colourBlind", 0.f) > 0.5f);
    tipsSeen_ = (uint32_t)std::max(0.f, num("tipsSeen", 0.f));
    settingsSnap_ = settingsText(app);
    std::printf("settings: loaded %s\n", path.c_str());
}
void GameUI::saveSettings(AppState& app) {
    const std::string t = settingsText(app);
    if (t == settingsSnap_) return;
    const std::string path = settingsFile();
    if (path.empty()) return;
    std::ofstream f(path, std::ios::trunc);
    if (f.good()) { f << t; settingsSnap_ = t; }
}

static void relaunch(AppState& app, bool skipMenu);   // below (Restart / Main menu / New game)
void GameUI::drawMenus(AppState& app) {
    if (!settingsLoaded_ && app.window) loadSettings(app);
    if (gfxForce_ >= 0 && gfxForce_ <= 3) {
        gfxPreset_ = gfxForce_; applyGfx(app, gfxPreset_);
        const RenderSettings& r = app.renderSettings;
        std::printf("settings: graphics preset %d (scale %.2f, shadow map %d/%d, dof %d, clouds %d, gas half %d, fx half %d/%d, lights %d, dof q%d, lod1 %.0f m)\n",
                    gfxPreset_, r.renderScale, r.shadowMap ? 1 : 0, r.shadowMapSize, r.tiltShift ? 1 : 0, r.clouds ? 1 : 0,
                    r.gasHalfRes ? 1 : 0, r.fxHalfRes ? 1 : 0, r.fxResDiv, r.maxFireLights, r.dofQuality, app.cityRenderer.settings.lod1Dist);
    }
    gfxForce_ = -2;
    if (app.window && settingsLoaded_ && (pauseMenu_ || mainMenu_) && pausePage_ == 1 && !ImGui::IsMouseDown(0)) saveSettings(app);   // on change, after the drag
    {   // tips seen during play are saved too (writes only when the text changed)
        static double lastSave = 0.0;
        if (app.window && settingsLoaded_ && ImGui::GetTime() - lastSave > 5.0) { lastSave = ImGui::GetTime(); saveSettings(app); }
    }
    // the main menu: once at the start of a windowed game (app.window null = headless: never; --skip-menu: never)
    if (!mainMenuDone_) { mainMenuDone_ = true; if (app.window && !app.opt.skipMenu) { mainMenu_ = true; menuConfirm_ = 0; pausePage_ = 0; } }
    app.menuDrift = mainMenu_ && app.window;   // [UI MENU HOOK] App: slow camera orbit, no camera input
    if (!mainMenu_) {
        if (pauseMenu_ && !app.paused && !menuForced_) pauseMenu_ = false;   // unpaused elsewhere (Space)
        if (!pauseMenu_) menuForced_ = false;
        if (pauseMenu_ != pauseWasOpen_) {
            audio::ui(pauseMenu_ ? "ui_pause_open" : "ui_pause_close");   // [UI SOUND via D's audio::ui]
            pauseWasOpen_ = pauseMenu_;
            pausePage_ = 0; menuConfirm_ = 0;
        }
        if (!pauseMenu_) { if (app.window) hs::tween(kAppearId, 0.f, 1000.f); return; }   // the next open fades in again
    }
    const ImGuiStyle& st = ImGui::GetStyle();
    const ImGuiIO& io = ImGui::GetIO();
    mS = std::max(0.5f, st.FontScaleMain * st.FontScaleDpi * io.FontGlobalScale * std::clamp(0.5f + io.DisplaySize.y / 1440.f, 1.f, 1.75f));   // same resolution factor as the HUD (HudBar.cpp)
    ImFontAtlas* at = io.Fonts;
    mF = hudFont() ? hudFont() : at && at->Fonts.Size > 1 ? at->Fonts[1] : ImGui::GetFont();
    mFB = hudFontBold() ? hudFontBold() : mF;
    const ImVec2 D = io.DisplaySize;

    // one full-screen pane on top: the world and the HUD behind it can't be clicked while a menu is open
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(D, ImGuiCond_Always);
    ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    const bool open = ImGui::Begin(mainMenu_ ? "##hud_mainmenu" : "##hud_pause", nullptr,
                                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                                       ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar(2);
    if (!open) { ImGui::End(); return; }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool windowed = app.window != nullptr;
    // fade in on open (headless: at rest)
    const float appear = windowed ? hs::tween(kAppearId, 1.f, 9.f) : 1.f;
    if (mainMenu_ && !menuForced_) app.paused = true;   // nothing moves behind the main menu until New game

    const float left = std::round(D.x * (mainMenu_ && pausePage_ == 0 ? 0.075f : 0.0625f));
    const float top = std::round(D.y * 0.19f);
    const float smallT = pausePage_ == 1 ? 1.f : 0.f;   // words shrink beside settings (headless: at rest)
    const float small = windowed ? hs::tween(ImGui::GetID("##menu_small"), smallT, 14.f) : smallT;

    if (pausePage_ == 3) {   // ---- how to play: the essentials on one page (release) ---------------------------------------
        shade(dl, 0.5f, {{0.f, 0.5f}, {1.f, 0.5f}}, appear);
        const float hy = std::round(D.y * 0.085f);
        condText(dl, mFB, left, hy, hs::kBone, 30.f, "How to play", 0.94f);
        {   // Esc back, top right
            const char* bk = "back";
            const float bw = msize(mF, 13.f, bk).x;
            float kx = D.x - left - bw - 8 * mS - msize(mFB, 12.f, "Esc").x - 12 * mS;
            const float ky = hy + 6 * mS;
            keycap(dl, kx, ky, "Esc");
            if (link(dl, "##howto_back", bk, kx + 4 * mS, ky + 3 * mS, hs::kDim, 13.f)) { audio::ui("ui_select"); pausePage_ = 0; }
        }
        struct Sec { const char* icon; const char* title; const char* body; };
        static const Sec kSec[8] = {
            {"moon", "Survive", "Hold the city as long as you can. Every night a horde gathers where you made the most noise, and it grows night after night. The run ends when every squad is down and there is no money for another."},
            {"airdrop", "Deploy", "Pick a squad in the bar at the bottom (1\xE2\x80\x93" "7) and click a street or a flat roof: it parachutes in. Rifle squads, MG squads, snipers, flamethrowers and engineers each do one job well."},
            {"target", "Command", "Click a squad's marker to select it (Ctrl+1\xE2\x80\x93" "9, or drag a box for several). Right-click the ground to move; P switches the pace. Squads open fire on their own; H halts them."},
            {"ammo", "Supply", "Inside the supply zone kills pay in full and squads resupply. Drop ammo crates or place ammo containers (Supplies) so soldiers can fetch rounds."},
            {"wall", "Build and earn", "Engineers build walls, towers, generators and floodlights (Structures) and clear cars (Engineering). A walled, cleared area pays income every minute."},
            {"vehicle", "Vehicles and buildings", "Board a Humvee to move fast; the gun Humvee's turret fires on its own. Garrison a building (G) and barricade its doors and windows."},
            {"bomber", "Abilities", "Call a bombardment from the Abilities tab: click to mark the strip and turn the run with the mouse wheel. Keep your own soldiers clear."},
            {"biohazard", "Threats", "Runners sprint and shriek. Corpses rot into poison gas: burn the piles with flamethrowers. Giants smash walls and cars; their uranium sacs burst as they are shot."},
        };
        const int cols = D.x / std::max(1.f, mS) < 1100.f ? 2 : 4;
        const float gap = 28 * mS, colW = (D.x - 2 * left - (cols - 1) * gap) / cols, px = 13.5f * mS;
        float rowY = hy + 64 * mS;
        for (int r = 0; r < 8 / cols; ++r) {
            float rowH = 0.f;
            for (int c = 0; c < cols; ++c) {
                const Sec& q = kSec[r * cols + c];
                const float gx = left + c * (colW + gap);
                hs::icon(dl, q.icon, ImVec2(gx + 9 * mS, rowY + 10 * mS), 17 * mS, hs::kGold, true);
                mtext(dl, mFB, gx + 25 * mS, rowY, hs::kBone, 17.f, q.title);
                const float by = rowY + 30 * mS;
                dl->AddText(mF, px, ImVec2(gx + mS, by + mS), IM_COL32(0, 0, 0, 160), q.body, nullptr, colW);
                dl->AddText(mF, px, ImVec2(gx, by), alphaOf(hs::kBone, 0.86f), q.body, nullptr, colW);
                rowH = std::max(rowH, 30 * mS + mF->CalcTextSizeA(px, FLT_MAX, colW, q.body).y);
            }
            rowY += rowH + 30 * mS;
        }
        {   // footer: the keys worth knowing first
            float fx = left, fy = rowY;
            keycap(dl, fx, fy, "Space"); mtext(dl, mF, fx + 4 * mS, fy + 3 * mS, hs::kDim, 13.f, "pause"); fx += msize(mF, 13.f, "pause").x + 22 * mS;
            keycap(dl, fx, fy, "F1"); mtext(dl, mF, fx + 4 * mS, fy + 3 * mS, hs::kDim, 13.f, "hide the interface"); fx += msize(mF, 13.f, "hide the interface").x + 22 * mS;
            if (link(dl, "##howto_keys", "All key bindings", fx, fy + 3 * mS, hs::kBone, 13.f)) { audio::ui("ui_select"); pausePage_ = 2; }
        }
        ImGui::End();
        return;
    }

    if (pausePage_ == 2) {   // ---- key bindings: a full reference page over the dimmed world ----------------------------
        shade(dl, 0.5f, {{0.f, 0.45f}, {1.f, 0.45f}}, appear);
        const float hy = std::round(D.y * 0.085f);
        condText(dl, mFB, left, hy, hs::kBone, 30.f, "Key bindings", 0.94f);
        {   // Esc back, top right
            const char* bk = "back";
            const float bw = msize(mF, 13.f, bk).x;
            float kx = D.x - left - bw - 8 * mS - msize(mFB, 12.f, "Esc").x - 12 * mS;
            const float ky = hy + 6 * mS;
            float kx0 = kx;
            keycap(dl, kx0, ky, "Esc");
            if (link(dl, "##keys_back", bk, kx0 + 4 * mS, ky + 3 * mS, hs::kDim, 13.f)) { audio::ui("ui_select"); pausePage_ = 0; }
        }
        const auto& G = keyGroups();
        const int colOf[5] = {0, 0, 1, 2, 2};
        const float gap = 24 * mS, colW = (D.x - 2 * left - 2 * gap) / 3.f;
        float keyW[3] = {0, 0, 0};   // per column: the widest run of caps, so the text never sits on a key
        for (size_t gi = 0; gi < G.size(); ++gi)
            for (const KRow& r : G[gi].rows) keyW[colOf[gi]] = std::max(keyW[colOf[gi]], keyRow(nullptr, 0, 0, 0, 0, r.keys, r.desc));
        const float y0 = hy + 56 * mS;
        float colY[3] = {y0, y0, y0};
        for (size_t gi = 0; gi < G.size(); ++gi) {
            const int c = colOf[gi];
            const float gx = left + c * (colW + gap);
            float& gy = colY[c];
            hs::icon(dl, G[gi].icon, ImVec2(gx + 8 * mS, gy + 10 * mS), 16 * mS, hs::kDim, true);
            mtext(dl, mFB, gx + 23 * mS, gy, hs::kBone, 17.f, G[gi].title);
            gy += 30 * mS;
            const float kw = std::min(keyW[c], colW * 0.55f);
            const float keyEnd = gx + std::max(kw, 60 * mS) + 4 * mS, descX = keyEnd + 12 * mS;
            for (const KRow& r : G[gi].rows) gy += keyRow(dl, keyEnd, gy, descX, std::max(40 * mS, gx + colW - descX), r.keys, r.desc);
            gy += 18 * mS;
        }
        ImGui::End();
        return;
    }

    if (mainMenu_) {
        // vignette: dark on the left behind the words, the edges darkened
        shade(dl, 0.f, {{0.f, 0.82f}, {0.3f, 0.5f}, {0.52f, 0.f}}, appear);
        const float eh = D.y * 0.28f, ew = D.x * 0.2f;
        const ImU32 e0 = IM_COL32(0, 0, 0, (int)(150 * appear)), e1 = IM_COL32(0, 0, 0, 0);
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(D.x, eh), e0, e0, e1, e1);
        dl->AddRectFilledMultiColor(ImVec2(0, D.y - eh), D, e1, e1, e0, e0);
        dl->AddRectFilledMultiColor(ImVec2(D.x - ew, 0), D, e1, e0, e0, e1);
        if (pausePage_ == 1) shade(dl, 0.f, {{0.f, 0.6f}, {0.46f, 0.7f}, {0.62f, 0.4f}, {0.8f, 0.f}}, appear);
    } else {
        shade(dl, 0.3f, pausePage_ == 1 ? std::initializer_list<std::pair<float, float>>{{0.f, 0.94f}, {0.46f, 0.88f}, {0.62f, 0.5f}, {0.8f, 0.f}}
                                       : std::initializer_list<std::pair<float, float>>{{0.f, 0.93f}, {0.22f, 0.82f}, {0.4f, 0.35f}, {0.55f, 0.f}}, appear);
    }

    // ---- the words (pause: Resume / Settings / How to play / Key bindings / Quit; main: New game or Continue / ...) ----
    float y;
    if (mainMenu_ && pausePage_ == 0) {   // title: "Tiny" + small "tiny", big condensed "Zombies" with a figure, tagline
        const float ty = std::round(D.y * 0.17f);
        const float lw = std::min(460.f * mS, D.x * 0.42f);
        if (const float lh = hs::logo(dl, ImVec2(left - 6 * mS, ty), lw); lh > 0.f) {   // owner logo (assets/ui/logo.png)
            mtext(dl, mFB, left + 5 * mS, ty + lh + 8 * mS, hs::kDim, 13.f, "Night of the Mini Dead");
            y = std::round(std::max(D.y * 0.5f, ty + lh + 40 * mS));
        } else {
        condText(dl, mFB, left + 4 * mS, ty, hs::kBone, 30.f, "Tiny", 0.9f);
        const float tw = msize(mFB, 30.f, "Tiny").x * 0.9f;
        condText(dl, mFB, left + 4 * mS + tw + 8 * mS, ty + 30 * mS * 0.27f, hs::kBone, 21.f, "tiny", 0.9f);
        const float zy = ty + 26 * mS;
        condText(dl, mFB, left, zy, hs::kBone, 104.f, "Zombies", 0.86f);
        const ImVec2 zs = msize(mFB, 104.f, "Zombies");
        hs::icon(dl, "zombie", ImVec2(left + zs.x * 0.86f + 16 * mS, zy + zs.y * 0.86f - 22 * mS), 28 * mS, hs::kBone, true);
        mtext(dl, mFB, left + 5 * mS, zy + zs.y * 0.86f + 6 * mS, hs::kDim, 13.f, "Night of the Mini Dead");
        y = std::round(D.y * 0.5f);
        }
    } else {
        if (!mainMenu_) {
            hs::icon(dl, "pause", ImVec2(left + 6 * mS, top + 7 * mS), 12 * mS, hs::kDim, true);
            mtext(dl, mFB, left + 18 * mS, top, hs::kDim, 13.f, "Paused");
        }
        y = top + (mainMenu_ ? 0.f : 27 * mS);
    }
    // entries: kind 0 = the first word (Resume / Continue / New game), 1 = opens a page, 2 = Quit (confirm), 3 = New game while a game
    // runs (confirm: abandon it)
    struct Entry { const char* label; int kind; int page; };
    std::vector<Entry> items;
    if (mainMenu_) {
        items.push_back({gameRunning_ ? "Continue" : "New game", 0, 0});
        if (gameRunning_) items.push_back({"New game", 3, 0});
    } else items.push_back({"Resume", 0, 0});
    items.push_back({"Settings", 1, 1}); items.push_back({"How to play", 1, 3}); items.push_back({"Key bindings", 1, 2});
    items.push_back({mainMenu_ ? "Quit" : windowed ? "Quit to menu" : "Quit", 2, 0});
    char cont[48] = "";
    if (mainMenu_ && gameRunning_) {   // Continue shows where the running game is (in-game clock)
        const float hr = std::isfinite(app.renderSettings.tod.hours) ? app.renderSettings.tod.hours : 12.f;
        std::snprintf(cont, sizeof(cont), "Game in progress \xC2\xB7 %02d:%02d", (int)hr % 24, (int)((hr - std::floor(hr)) * 60.f));
    }
    const float big = mainMenu_ ? 26.f : 32.f;
    const float px = big + (15.f - big) * small;
    const float step = (mainMenu_ ? 37.f + (22.f - 37.f) * small : 48.f + (22.f - 48.f) * small) * mS;
    for (int i = 0; i < (int)items.size(); ++i) {
        const Entry& E = items[(size_t)i];
        char id[32]; std::snprintf(id, sizeof(id), mainMenu_ ? "##mm_%d" : "##pm_%d", i);
        const bool on = (E.kind == 1 && pausePage_ == E.page) || (E.kind == 2 && menuConfirm_ == 1) || (E.kind == 3 && menuConfirm_ == 2) ||
                        (mainMenu_ && i == 0 && !pausePage_ && !menuConfirm_);   // main menu: the first entry is the gold default
        const bool dim = (pausePage_ || menuConfirm_) && !on;
        if (word(dl, id, E.label, left, y, px, on, dim, mainMenu_ ? hs::kGold : IM_COL32(255, 255, 255, 255))) {
            if (i != 0 || mainMenu_) audio::ui("ui_select");   // [UI SOUND via D's audio::ui] (Resume: the close sound)
            if (E.kind == 0) {
                if (mainMenu_) { mainMenu_ = false; menuForced_ = false; menuConfirm_ = 0; pausePage_ = 0; pauseMenu_ = false; pauseWasOpen_ = false; app.paused = false; app.menuDrift = false; }
                else { pauseMenu_ = false; app.paused = false; }   // the close sound plays on the transition
            } else if (E.kind == 2) { menuConfirm_ = menuConfirm_ == 1 ? 0 : 1; pausePage_ = 0; }
            else if (E.kind == 3) { menuConfirm_ = menuConfirm_ == 2 ? 0 : 2; pausePage_ = 0; }
            else { pausePage_ = pausePage_ == E.page ? 0 : E.page; menuConfirm_ = 0; }
        }
        y += step;
        if (i == 0 && cont[0]) { mtext(dl, mF, left + 2 * mS, y - step * 0.32f, hs::kDim, 12.f, cont); y += 10 * mS; }
        if ((E.kind == 2 && menuConfirm_ == 1) || (E.kind == 3 && menuConfirm_ == 2)) {   // inline confirm, in place under the word
            const bool ng = E.kind == 3;
            const char* q = ng ? "Abandon the current game?" : mainMenu_ ? "Quit to desktop?" : windowed ? "Quit to menu? Unsaved progress is lost." : "Quit the game?";
            const char* yes = ng ? "New game" : "Quit";
            const float qpx = 13.f * mS, qw = 220 * mS;
            const ImVec2 qs = mF->CalcTextSizeA(qpx, FLT_MAX, qw, q);
            const float qx = left + 6 * mS, qy = y - 4 * mS;
            dl->AddText(mF, qpx, ImVec2(qx, qy + 1 * mS), IM_COL32(0, 0, 0, 170), q, nullptr, qw);
            dl->AddText(mF, qpx, ImVec2(qx, qy), hs::kDim, q, nullptr, qw);
            const float by = qy + qs.y + 6 * mS;
            if (link(dl, ng ? "##mm_ngyes" : mainMenu_ ? "##mm_yes" : "##pm_yes", yes, qx, by, hs::kBad, 15.f, true)) {
                audio::ui("ui_select");
                if (ng) { if (settingsLoaded_) saveSettings(app); relaunch(app, true); menuConfirm_ = 0; }   // no in-process reset: a fresh run
                else if (mainMenu_ || !windowed) app.quit = true;
                else { gameRunning_ = true; mainMenu_ = true; pauseMenu_ = false; pauseWasOpen_ = false; menuConfirm_ = 0; pausePage_ = 0; }
            }
            const float qw2 = msize(mFB, 15.f, yes).x;
            mtext(dl, mF, qx + qw2 + 8 * mS, by, hs::kMute, 15.f, "\xC2\xB7");
            if (link(dl, ng ? "##mm_ngno" : mainMenu_ ? "##mm_no" : "##pm_no", "Cancel", qx + qw2 + 22 * mS, by, hs::kBone, 15.f, true)) { audio::ui("ui_select"); menuConfirm_ = 0; }
            y += qs.y + 30 * mS;   // room for the confirm before the next word
        }
    }
    if (mainMenu_ && pausePage_ == 0) {
        char ver[48]; std::snprintf(ver, sizeof(ver), "v%s", "0.15");
        mtext(dl, mFB, 14 * mS, D.y - 10 * mS - msize(mFB, 11.f, ver).y, alphaOf(hs::kBone, 0.4f), 11.f, ver);
    }

    if (pausePage_ == 1) {   // ---- settings column (fixed size) ------------------------------------------------
        const float cx = left + 254 * mS;
        float sy = top + 18 * mS;
        const float labelW = 149 * mS, sw = 215 * mS, rowH = 30.5f * mS;
        auto head = [&](const char* t) { mtext(dl, mFB, cx, sy, hs::kBone, 18.f, t); sy += 31 * mS; };
        auto label = [&](const char* t, float dx = 0.f) { mtext(dl, mF, cx + dx, sy, alphaOf(hs::kBone, 0.85f), 13.5f, t); };
        auto value = [&](const char* t, ImU32 c) { const ImVec2 vs = msize(mFB, 13.f, t); mtext(dl, mFB, cx + labelW + 20 * mS + sw + 51 * mS - vs.x, sy, c, 13.f, t); };
        head("Audio");
        // master + the 5 mixer buses (audio::setMasterVolume / setBusVolume). Slider 0..100 % = 0..1 linear; the speaker mutes
        static const char* kNames[6] = {"Master", "Effects", "Voices / radio", "Ambience", "UI", "Music"};
        static const audio::Bus kBus[6] = {audio::Bus::Count, audio::Bus::Sfx, audio::Bus::Voice, audio::Bus::Amb, audio::Bus::Ui, audio::Bus::Music};
        for (int k = 0; k < 6; ++k) {
            auto apply = [&]() {
                const float v = busMute_[k] ? 0.f : busVol_[k];
                if (k == 0) audio::setMasterVolume(v); else audio::setBusVolume(kBus[k], v);
            };
            char sid[32], mid[32];
            std::snprintf(sid, sizeof(sid), "##set_vol%d", k); std::snprintf(mid, sizeof(mid), "##set_mute%d", k);
            label(kNames[k]);
            if (speakerBtn(dl, mid, cx + labelW - 4 * mS, sy - 2 * mS, busMute_[k])) { busMute_[k] = !busMute_[k]; apply(); audio::ui("ui_select"); }
            if (slider(dl, sid, cx + labelW + 20 * mS, sy - 1 * mS, sw, busVol_[k], busMute_[k]) && !busMute_[k]) apply();
            char pct[16]; std::snprintf(pct, sizeof(pct), "%d", (int)std::lround(busVol_[k] * 100.f));
            value(busMute_[k] ? "muted" : pct, busMute_[k] ? hs::kMute : hs::kBone);
            sy += rowH;
        }
        sy += 13 * mS;

        head("Display");
        label("UI scale");
        // applied when the drag ends: the whole HUD rescales with FontScaleMain (S), so not under the cursor mid-drag
        const float lo = 0.75f, hi = 2.0f;
        const float cur = uiScaleDrag_ > 0.f ? uiScaleDrag_ : ImGui::GetStyle().FontScaleMain;
        float t = std::clamp((cur - lo) / (hi - lo), 0.f, 1.f);
        bool rel = false;
        if (slider(dl, "##set_uiscale", cx + labelW + 20 * mS, sy - 1 * mS, sw, t, false, &rel)) uiScaleDrag_ = std::round((lo + t * (hi - lo)) * 20.f) / 20.f;
        if (rel && uiScaleDrag_ > 0.f) { ImGui::GetStyle().FontScaleMain = uiScaleUser_ = uiScaleDrag_; uiScaleDrag_ = -1.f; audio::ui("ui_select"); }
        char sc[16]; std::snprintf(sc, sizeof(sc), "%d%%", (int)std::lround((uiScaleDrag_ > 0.f ? uiScaleDrag_ : ImGui::GetStyle().FontScaleMain) * 100.f));
        value(sc, hs::kBone);
        sy += rowH + 13 * mS;

        {   // quality presets on the heading's line (no extra row: the column is fixed size)
            static const char* kQ[4] = {"Low", "Medium", "High", "Ultra"};
            float qx = cx + labelW + 20 * mS;
            for (int q = 0; q < 4; ++q) {
                char id[24]; std::snprintf(id, sizeof(id), "##set_gfx%d", q);
                if (word(dl, id, kQ[q], qx, sy + 3 * mS, 13.f, gfxPreset_ == q, false)) {
                    gfxPreset_ = q; applyGfx(app, q); audio::ui("ui_select");
                }
                qx += msize(mFB, 13.f, kQ[q]).x + 16 * mS;
            }
        }
        head("Graphics");
        label("Cloud shadows");
        if (toggle(dl, "##set_clouds", cx + labelW - 4 * mS, sy - 1 * mS, app.renderSettings.clouds)) { app.renderSettings.clouds = !app.renderSettings.clouds; gfxPreset_ = -1; audio::ui("ui_select"); }
        sy += rowH;
        label("Colour-blind palette");
        if (toggle(dl, "##set_cb", cx + labelW - 4 * mS, sy - 1 * mS, hs::colourBlind())) { hs::setColourBlind(!hs::colourBlind()); audio::ui("ui_select"); }
        sy += rowH;
        label("First-play tips");
        if (toggle(dl, "##set_tips", cx + labelW - 4 * mS, sy - 1 * mS, !tipsOff_)) { tipsOff_ = !tipsOff_; if (!tipsOff_) { tipsSeen_ = 0; tipCur_ = -1; } audio::ui("ui_select"); }   // on again: replay all tips
        sy += rowH + 13 * mS;
        if (link(dl, "##set_keys", "All key bindings", cx, sy, hs::kDim, 13.f)) { audio::ui("ui_select"); pausePage_ = 2; }
        if (gfxPreset_ >= 0 && gfxMsaa(gfxPreset_) != app.renderer.msaaSamples())   // MSAA is fixed when the renderer starts
            mtext(dl, mF, cx, sy + 24 * mS, alphaOf(hs::kGold, 0.85f), 12.f, "Anti-aliasing changes on the next launch");
    }
    ImGui::End();
}

// ---- [UI ENDGAME] game over + run summary -------------------------------------------------------------------------
// Loss rule (no other exists in the game): a squad was deployed, now no soldier is alive (on foot, garrisoned, in a
// vehicle or under a canopy all count) and the funds are below the cheapest squad, for 3 s of game time. The base
// income would pay for a squad again later, but the run is judged at the moment the force is wiped out and broke.
// Restart / Main menu relaunch the process (no in-process world reset exists); headless: logged only.
static void relaunch(AppState& app, bool skipMenu) {
    if (!app.window) { std::printf("game over: relaunch%s (headless: not executed)\n", skipMenu ? " --skip-menu" : ""); return; }
#ifndef _WIN32
    if (!app.opt.exePath.empty()) {
        std::vector<std::string> a{app.opt.exePath};
        for (const std::string& s : app.opt.args) if (s != "--skip-menu") a.push_back(s);
        if (skipMenu) a.push_back("--skip-menu");
        std::vector<char*> v;
        for (std::string& s : a) v.push_back(s.data());
        v.push_back(nullptr);
        std::fflush(stdout);
        execv(v[0], v.data());
        std::printf("game over: relaunch failed (%s)\n", app.opt.exePath.c_str());
    }
#endif
    app.quit = true;   // fallback: close (start the game again by hand)
}

void GameUI::updateEndgame(const GameContext& ctx) {   // [UI ENDGAME] the loss rule, once per game tick
    if (!over_ && ctx.soldiers && ctx.economy && ctx.cfg) {
        const size_t alive = ctx.soldiers->liveCount();
        if (alive > 0 && !everDeployed_) { everDeployed_ = true; firstDeployAt_ = ctx.time; }
        if (ctx.progression && ctx.progression->stats().night) peakWave_ = std::max(peakWave_, ctx.progression->stats().wavePopulation);   // nights that came
        double cheapest = 1e18;
        for (const SquadDef& q : ctx.cfg->squad) cheapest = std::min(cheapest, (double)q.price);
        const bool losing = everDeployed_ && alive == 0 && ctx.economy->funding() < cheapest;
        if (!losing) lossSince_ = -1.0;
        else if (lossSince_ < 0.0) lossSince_ = ctx.time;
        else if (ctx.time - lossSince_ >= 3.0) over_ = true;
        if (endForceReq_) over_ = true;   // 'ui gameover'
        if (over_) {   // the run, as it ended
            end_ = RunStats{};
            if (ctx.progression) end_.day = std::max(1, ctx.progression->stats().day);
            else end_.day = 1;
            if (ctx.economy) {
                end_.kills = ctx.economy->kills();
                end_.earned = ctx.economy->totalByKind(LedgerKind::PassiveIncome) + ctx.economy->totalByKind(LedgerKind::TerritoryIncome) +
                                      ctx.economy->totalByKind(LedgerKind::KillReward);
            }
            end_.biggestNight = peakWave_;
            end_.lasted = firstDeployAt_ >= 0.0 ? ctx.time - firstDeployAt_ : ctx.time;
            std::printf("game over: day %d, kills %llu, biggest night %llu, earned %.0f, lasted %.0f s\n", end_.day, (unsigned long long)end_.kills,
                            (unsigned long long)end_.biggestNight, end_.earned, end_.lasted);
        }
    }
}

void GameUI::drawEndgame(AppState& app, const GameContext& ctx) {
    const bool windowed = app.window != nullptr;
    if (!over_) return;
    static double shownAt = 0.0;
    if (!endShown_) {
        endShown_ = true;
        shownAt = ImGui::GetTime();
        audio::ui("sting_gameover");   // [UI SOUND via D's audio::ui] game-over stinger (sound design session)
        if (windowed && settingsLoaded_) saveSettings(app);
    }
    if (!windowed && !endEnabled_) return;   // headless tests: the rule is logged, the run continues (scripts: 'ui endgame on')
    if (windowed) app.paused = true;   // headless scripts keep their clock (the screen is a capture there)
    pauseMenu_ = false; pauseWasOpen_ = false; pausePage_ = 0; menuConfirm_ = 0;

    const ImGuiStyle& st = ImGui::GetStyle();
    const ImGuiIO& io = ImGui::GetIO();
    mS = std::max(0.5f, st.FontScaleMain * st.FontScaleDpi * io.FontGlobalScale * std::clamp(0.5f + io.DisplaySize.y / 1440.f, 1.f, 1.75f));
    mF = hudFont() ? hudFont() : io.Fonts && io.Fonts->Fonts.Size > 1 ? io.Fonts->Fonts[1] : ImGui::GetFont();
    mFB = hudFontBold() ? hudFontBold() : mF;
    const ImVec2 D = io.DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(D, ImGuiCond_Always);
    ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    const bool open = ImGui::Begin("##hud_gameover", nullptr,
                                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                                       ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar(2);
    if (!open) { ImGui::End(); return; }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // reveal: the shade fades in, the title drops in, the numbers count up one after another (headless: at rest)
    const float t = windowed ? (float)(ImGui::GetTime() - shownAt) : 10.f;
    auto ease = [](float x) { x = std::clamp(x, 0.f, 1.f); return 1.f - (1.f - x) * (1.f - x) * (1.f - x); };
    const float appear = ease(t / 0.6f);
    shade(dl, 0.35f, {{0.f, 0.95f}, {0.38f, 0.86f}, {0.62f, 0.35f}, {0.85f, 0.f}}, appear);
    {   // a red bleed from the bottom edge
        const float eh = D.y * 0.35f;
        const ImU32 e0 = IM_COL32(90, 14, 10, (int)(110 * appear)), e1 = IM_COL32(90, 14, 10, 0);
        dl->AddRectFilledMultiColor(ImVec2(0, D.y - eh), D, e1, e1, e0, e0);
    }
    const float left = std::round(D.x * 0.075f);
    float y = std::round(D.y * 0.16f);
    {
        const float a = ease((t - 0.1f) / 0.5f);
        hs::icon(dl, "kills", ImVec2(left + 8 * mS, y + 8 * mS), 15 * mS, alphaOf(hs::kBad, a), true);
        mtext(dl, mFB, left + 22 * mS, y, alphaOf(hs::kBad, a), 13.f, "Game over");
        y += 22 * mS;
        const float drop = (1.f - a) * -18.f * mS;
        condText(dl, mFB, left - 4 * mS, y + drop, alphaOf(hs::kBone, a), 104.f, "Overrun", 0.86f);
        y += msize(mFB, 104.f, "Overrun").y * 0.9f + 6 * mS;
        char sub[96];
        std::snprintf(sub, sizeof(sub), "Every squad is down and there's no money for another. The city fell on day %d.", end_.day);
        mtext(dl, mF, left + 2 * mS, y, alphaOf(hs::kDim, a), 15.f, sub);
        y += 52 * mS;
    }
    {   // the run in four numbers, counting up
        auto group = [](uint64_t v) { std::string s = std::to_string(v); for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, ","); return s; };
        const int lastMin = (int)(end_.lasted / 60.0);
        char held[32];
        if (lastMin >= 60) std::snprintf(held, sizeof(held), "%dh %02dm", lastMin / 60, lastMin % 60);
        else if (end_.lasted < 60.0) std::snprintf(held, sizeof(held), "%d s", (int)end_.lasted);
        else std::snprintf(held, sizeof(held), "%d min", lastMin);
        struct Stat { const char* label; const char* icon; double value; int kind; };   // kind: 0 number, 1 money, 2 text
        const Stat S[4] = {{"Zombies killed", "kills", (double)end_.kills, 0},
                           {"Biggest night horde", "zombie", (double)end_.biggestNight, 0},
                           {"Money earned", "funds", end_.earned, 1},
                           {"Held out", "hourglass", 0.0, 2}};
        const float colW = 230 * mS, rowH = 74 * mS;
        for (int i = 0; i < 4; ++i) {
            const float x = left + (i % 2) * colW, yy = y + (i / 2) * rowH;
            const float k = ease((t - 0.45f - 0.18f * i) / 0.9f);
            if (k <= 0.f) continue;
            char v[48];
            if (S[i].kind == 2) std::snprintf(v, sizeof(v), "%s", held);
            else if (S[i].kind == 0 && i == 1 && end_.biggestNight == 0) std::snprintf(v, sizeof(v), "\xE2\x80\x94");
            else {
                const std::string g = group((uint64_t)std::llround(S[i].value * k));
                std::snprintf(v, sizeof(v), "%s%s", S[i].kind == 1 ? "$" : "", g.c_str());
            }
            const float pop = hs::springPop(std::clamp(1.f - (t - 0.45f - 0.18f * i - 0.9f) / 0.3f, 0.f, 1.f) * (k >= 1.f ? 1.f : 0.f));
            hs::icon(dl, S[i].icon, ImVec2(x + 10 * mS, y + (i / 2) * rowH + 19 * mS), 18 * mS, alphaOf(i == 0 ? hs::kGold : hs::kDim, k), true);
            mtext(dl, mFB, x + 28 * mS, yy + (1.f - pop) * 6 * mS, alphaOf(i == 0 ? hs::kGold : hs::kBone, k), 34.f * pop, v);
            mtext(dl, mF, x + 29 * mS, yy + 44 * mS, alphaOf(hs::kDim, k), 12.5f, S[i].label);
        }
        y += 2 * rowH + 26 * mS;
    }
    {   // Restart (gold default) · Main menu · Quit
        const float a = ease((t - 1.4f) / 0.5f);
        if (a > 0.f) {
            const char* W[3] = {"Restart", "Main menu", "Quit"};
            for (int i = 0; i < 3; ++i) {
                char id[24]; std::snprintf(id, sizeof(id), "##go_%d", i);
                if (word(dl, id, W[i], left, y, 26.f, i == 0, false, i == 0 ? hs::kGold : IM_COL32(255, 255, 255, 255)) && a >= 0.99f) {
                    audio::ui("ui_select");
                    if (settingsLoaded_) saveSettings(app);
                    if (i == 0) relaunch(app, true);
                    else if (i == 1) relaunch(app, false);
                    else app.quit = true;
                }
                y += 37 * mS;
            }
        }
    }
    ImGui::End();
}

// ---- [UI LOADING] the loading screen: drawn by App between init stages (windowed), ImGui frame of its own ----------
void drawLoadingScreen(float frac, const char* stage) {
    const ImGuiStyle& st = ImGui::GetStyle();
    const ImGuiIO& io = ImGui::GetIO();
    mS = std::max(0.5f, st.FontScaleMain * st.FontScaleDpi * io.FontGlobalScale * std::clamp(0.5f + io.DisplaySize.y / 1440.f, 1.f, 1.75f));
    mF = hudFont() ? hudFont() : io.Fonts && io.Fonts->Fonts.Size > 1 ? io.Fonts->Fonts[1] : ImGui::GetFont();
    mFB = hudFontBold() ? hudFontBold() : mF;
    const ImVec2 D = io.DisplaySize;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->AddRectFilled(ImVec2(0, 0), D, IM_COL32(10, 11, 8, 255));
    const float eh = D.y * 0.5f;   // a faint warm glow from the bottom (night city)
    dl->AddRectFilledMultiColor(ImVec2(0, D.y - eh), D, IM_COL32(40, 30, 14, 0), IM_COL32(40, 30, 14, 0), IM_COL32(40, 30, 14, 120), IM_COL32(40, 30, 14, 120));
    const float left = std::round(D.x * 0.075f), base = std::round(D.y * 0.78f);
    const float ty = base - 150 * mS;
    condText(dl, mFB, left + 4 * mS, ty, hs::kBone, 30.f, "Tiny", 0.9f);
    const float tw = msize(mFB, 30.f, "Tiny").x * 0.9f;
    condText(dl, mFB, left + 4 * mS + tw + 8 * mS, ty + 30 * mS * 0.27f, hs::kBone, 21.f, "tiny", 0.9f);
    condText(dl, mFB, left, ty + 26 * mS, hs::kBone, 104.f, "Zombies", 0.86f);
    const float bw = 420 * mS, by = base + 18 * mS;
    const float f = std::clamp(frac, 0.f, 1.f);
    dl->AddRectFilled(ImVec2(left + 2 * mS, by), ImVec2(left + 2 * mS + bw, by + 3 * mS), IM_COL32(255, 255, 255, 30), 2 * mS);
    dl->AddRectFilled(ImVec2(left + 2 * mS, by), ImVec2(left + 2 * mS + bw * f, by + 3 * mS), hs::kGold, 2 * mS);
    char pct[16]; std::snprintf(pct, sizeof(pct), "%d%%", (int)std::lround(f * 100.f));
    mtext(dl, mF, left + 2 * mS, by + 12 * mS, hs::kDim, 13.f, stage ? stage : "");
    mtext(dl, mFB, left + 2 * mS + bw - msize(mFB, 13.f, pct).x, by + 12 * mS, hs::kBone, 13.f, pct);
}

} // namespace ttz::game
