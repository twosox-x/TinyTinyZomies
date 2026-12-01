// App side of the B3a buildings: window loading, UI hooks, props, script verbs / metrics. See BuildingGame.h.
#include "debug/Profiler.h"
#include "game/BuildingGame.h"

#include "app/App.h"
#include "game/Config.h"
#include "game/GameScript.h"
#include "game/GameUI.h"
#include "game/GameWorld.h"
#include "game/Economy.h"
#include "game/HudStyle.h"
#include "game/NavGrid.h"
#include "lab/MilitaryRenderer.h"
#include "render/TimeOfDay.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ttz::game {

namespace {
float fa(const std::vector<std::string>& a, size_t k, float def = 0.f) { return k < a.size() ? (float)std::atof(a[k].c_str()) : def; }
const Squad* squadNo(const GameContext& ctx, int n) {
    if (!ctx.squads || n < 1 || n > (int)ctx.squads->squads.size()) return nullptr;
    return &ctx.squads->squads[(size_t)n - 1];
}
BarricadeType barricadeOf(const std::string& s) {
    return s == "planks" ? BarricadeType::Planks : s == "plate" ? BarricadeType::Plate : s == "sandbags" ? BarricadeType::Sandbags : BarricadeType::None;
}
void printBuilding(const BuildingRegistry& reg, BuildingId id) {
    const Building* B = reg.get(id);
    if (!B) { std::printf("  building: none\n"); return; }
    const V3 c = B->centre();
    std::printf("  building %u (bake %08x): %s, %d floors (%.1f m), %.1f x %.1f m at (%.1f %.1f), roof %.1f%s, top %.1f; %s%s%s; %s %.0f%%, role %s, cap %d\n",
                id.v, B->bakeId, kindName(B->kind), (int)B->floors, B->floorHeight, B->w, B->d, c.x, c.z, B->roofY, B->flatRoof ? " (flat)" : " (pitched)",
                B->topY, B->supported ? "supported" : "UNSUPPORTED", B->supported ? "" : ": ", B->unsupportedWhy, captureName(B->capture),
                B->captureProgress * 100.f, roleName(B->role), B->capacity);
    for (size_t k = 0; k < B->openings.size(); ++k) {
        const Opening& o = B->openings[k];
        std::printf("    opening %zu: %s floor %d at (%.1f %.1f %.1f) n (%.2f %.2f) %.2f x %.2f m%s barricade %s %.0f/%.0f\n", k,
                    o.type == OpeningType::Door ? "door" : o.type == OpeningType::Window ? "window" : "roof hatch", o.floor == kRoofFloor ? -1 : (int)o.floor,
                    o.pos.x, o.pos.y, o.pos.z, o.nx, o.nz, o.width, o.height, o.art ? " (art door)" : "", barricadeName(o.barricade), o.barricadeHealth, o.barricadeMax);
    }
    std::printf("    %zu art doors, %zu glass rects, %zu window covers (%s), defence L%d%s\n", B->doorArt.size(), B->glass.size(), B->covers.size(),
                barricadeName(B->coverType), (int)B->defence, B->doorAdded ? ", entrance added" : "");
    for (size_t k = 0; k < B->firing.size(); ++k) {
        const FiringPosition& f = B->firing[k];
        std::printf("    firing %zu: %s floor %d at (%.1f %.1f %.1f) yaw %.0f%s%s\n", k, f.kind == FiringKind::Window ? "window" : "roof edge",
                    f.floor == kRoofFloor ? -1 : (int)f.floor, f.pos.x, f.pos.y, f.pos.z, f.yaw * 57.2958f, f.occupant.valid() ? " occupied" : "", f.nest ? " nest" : "");
    }
}
bool project(const AppState& app, V3 p, ImVec2& out) {
    float x, y;
    if (!GameUI::worldToScreen(app, p, x, y)) return false;
    out = ImVec2(x, y);
    return true;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
bool syncBuildings(AppState& app, BuildingPlay& bp, const std::vector<float>& h, const BalanceConfig& cfg, const std::function<void(const TileCPU&)>& onTile,
                   double budgetMs) {
    const Sandbox& sb = app.sandbox;
    if (!app.city.loaded() || h.size() != (size_t)sb.gridW * (size_t)sb.gridH) return true;
    const double c0 = threadCpuMs();
    const float x0 = sb.originX, z0 = sb.originZ, x1 = x0 + sb.gridW * sb.cellSize, z1 = z0 + sb.gridH * sb.cellSize;
    const CityAsset& C = app.city;
    const int i0 = std::max(0, (int)std::floor((x0 - 64.f - C.x0) / C.tileSize)), i1 = std::min(C.ni - 1, (int)std::floor((x1 + 64.f - C.x0) / C.tileSize));
    const int j0 = std::max(0, (int)std::floor((z0 - 64.f - C.z0) / C.tileSize)), j1 = std::min(C.nj - 1, (int)std::floor((z1 + 64.f - C.z0) / C.tileSize));
    BuildingRegistry& reg = bp.registry();
    {   // glass materials of the palette: window posts are read from the facade art (Buildings.cpp readGlass)
        std::vector<uint8_t> glass(256, 0);
        for (size_t m = 0; m < C.materials.size() && m < 256; ++m) glass[m] = (C.materials[m].flags & MAT_GLASS) ? 1 : 0;
        reg.setGlassMaterials(glass);
        // door leaves of the facade art (city_arch: DOOR_*, WOOD / SHUTTER_* doors, BRONZE revolving / lobby doors);
        // Buildings.cpp keeps only rects from the ground that are door sized
        std::vector<uint8_t> door(256, 0);
        for (size_t m = 0; m < C.materials.size() && m < 256; ++m) {
            const std::string& n = C.materials[m].name;
            door[m] = !glass[m] && n.find("BENCH") == std::string::npos && (n.find("DOOR") != std::string::npos || n.find("WOOD") != std::string::npos ||
                                    n.find("SHUTTER") != std::string::npos || n.find("BRONZE") != std::string::npos) ? 1 : 0;
        }
        reg.setDoorMaterials(door);
    }
    const size_t before = reg.size();
    int added = 0;
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i)
            if (!reg.hasTile(i, j)) {   // decoded once per tile (the sim window's cache belongs to its worker thread)
                if (budgetMs >= 0.0 && added > 0 && threadCpuMs() - c0 > budgetMs) return false;   // the rest next frame
                TileCPU t;
                if (!app.simWindow.takeTile(i, j, t)) app.city.decodeTileNow(i, j, t);   // R21: prefetched by the window's worker
                t.i = i; t.j = j;
                reg.addTile(t);
                if (onTile) onTile(t);
                ++added;
            }
    auto heightAt = [&](float x, float z) -> float {
        const int ci = (int)std::floor((x - x0) / sb.cellSize), cj = (int)std::floor((z - z0) / sb.cellSize);
        if (ci < 0 || cj < 0 || ci >= sb.gridW || cj >= sb.gridH) return std::nanf("");
        return h[(size_t)cj * sb.gridW + ci];
    };
    reg.prepare(heightAt, cfg.buildings);
    if (reg.size() != before)
        SDL_Log("game: buildings: %zu loaded (%d supported) from the tiles under the window", reg.size(), reg.supportedCount());
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
namespace {
void footprintOutline(const AppState& app, const Building& B, float y, ImU32 col, float thick) {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImVec2 p[5];
    for (int c = 0; c < 5; ++c) {
        const int k = c % 4;
        const float u = (k == 1 || k == 2) ? B.w : 0.f, v = (k >= 2) ? B.d : 0.f;
        if (!project(app, B.toWorld(u, v, y), p[c])) return;
    }
    dl->AddPolyline(p, 5, col, 0, thick);
}

void drawPanel(AppState& app, const GameContext& ctx, BuildingPlay& bp, GameUI& ui) {
    BuildingRegistry& reg = bp.registry();
    // capture progress / role tags over buildings near squads (subtle)
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    for (uint32_t b = 0; b < (uint32_t)reg.size(); ++b) {
        const Building& B = *reg.get(BuildingId{b});
        const bool show = B.capture == CaptureState::Capturing || B.capture == CaptureState::Contested || B.role != BuildingRole::None || bp.selected.v == b;
        if (!show) continue;
        ImVec2 s;
        if (!project(app, B.toWorld(B.w * 0.5f, B.d * 0.5f, B.roofY + 2.5f), s)) continue;
        if (bp.selected.v == b && bp.selected.valid()) continue;   // its card is open: the card says it (no label behind the card)
        if (B.capture == CaptureState::Capturing || B.capture == CaptureState::Contested) {
            // v2: thin shadowed progress rail + flag icon, red when contested
            const ImU32 c = B.capture == CaptureState::Contested ? hs::kBad : hs::kGold;
            dl->AddRectFilled(ImVec2(s.x - 21, s.y - 1), ImVec2(s.x + 23, s.y + 4), hs::kShadow, 2.f);
            dl->AddRectFilled(ImVec2(s.x - 22, s.y - 2), ImVec2(s.x + 22, s.y + 2), IM_COL32(21, 23, 15, 200), 2.f);
            dl->AddRectFilled(ImVec2(s.x - 22, s.y - 2), ImVec2(s.x - 22 + 44 * B.captureProgress, s.y + 2), c, 2.f);
            hs::icon(dl, "flag", ImVec2(s.x - 30, s.y), 12.f, c, true);
            ui.worldLabel(s.x, s.y - 20, B.capture == CaptureState::Contested ? "Contested" : "Capturing", c,
                          B.capture == CaptureState::Contested ? GameUI::kLabelAlert : GameUI::kLabelStatus, true);
        } else if (B.role != BuildingRole::None) {
            char t[64];   // R18 #14: capacity per squad
            std::snprintf(t, sizeof(t), "%s · %d/%d squads%s", B.role == BuildingRole::Garrison ? "Garrison" : "Hospital",
                          bp.squadsIn(ctx, BuildingId{b}), B.capacity, B.zombiesInside > 0 ? " !" : "");
            const ImU32 c = B.zombiesInside > 0 ? hs::kBad : B.role == BuildingRole::Garrison ? hs::kBone : hs::kOk;
            ui.worldLabel(s.x, s.y - 8, t, c, bp.selected.v == b ? GameUI::kLabelSelected : GameUI::kLabelStatus, true);
        }
    }
    if (!bp.selected.valid()) return;
    const Building* Bp = reg.get(bp.selected);
    if (!Bp) { bp.selected = {}; return; }
    const Building& B = *Bp;
    footprintOutline(app, B, B.roofY + 0.1f, B.supported ? IM_COL32(232, 224, 190, 200) : IM_COL32(220, 90, 60, 200), 2.f);
    footprintOutline(app, B, B.y0 + 0.1f, IM_COL32(232, 224, 190, 90), 1.f);
    for (const Opening& o : B.openings) {
        ImVec2 s;
        // open doors only: no ring marker over a barricade (owner round 16)
        if (o.type != OpeningType::Door || !o.open() || !project(app, o.pos + V3{0, 1.2f, 0}, s)) continue;
        dl->AddCircle(s, 6.f, o.open() ? IM_COL32(232, 224, 190, 200) : IM_COL32(200, 150, 80, 230), 12, 2.f);
    }
    for (const FiringPosition& f : B.firing) {
        ImVec2 s;
        if (!project(app, f.pos + V3{0, 1.0f, 0}, s)) continue;
        dl->AddRect(ImVec2(s.x - 3, s.y - 3), ImVec2(s.x + 3, s.y + 3), f.occupant.valid() ? IM_COL32(120, 200, 90, 230) : IM_COL32(232, 224, 190, 140));
    }
    const ImGuiIO& io = ImGui::GetIO();
    // preview "objects" world card: a compact dark glass card anchored above the building (tail pointing at the roof),
    // clamped on screen; falls back to the left panel column when the roof is off screen. Fixed width, height follows
    // the role (it never changes while the state stays the same).
    const HudLayout& L = ui.layout();
    const float S = L.scale;
    const float cardW = 176.f * S;
    {
        ImVec2 s;
        const bool on = project(app, B.toWorld(B.w * 0.5f, B.d * 0.5f, B.roofY + 0.5f), s) && s.x > 0 && s.y > 0 && s.x < io.DisplaySize.x && s.y < io.DisplaySize.y;
        if (on) {
            const float x = std::clamp(s.x - cardW * 0.5f, 8.f * S, std::max(8.f * S, io.DisplaySize.x - cardW - 8.f * S));
            const float y = std::max(s.y - 14.f * S, L.topBarBottom + 220.f * S);
            ImGui::SetNextWindowPos(ImVec2(x, std::min(y, io.DisplaySize.y - 8.f * S)), ImGuiCond_Always, ImVec2(0.f, 1.f));
        } else {
            ImGui::SetNextWindowPos(ImVec2(L.panelX, L.panelBottom), ImGuiCond_Always, ImVec2(0.f, 1.f));
        }
        ImGui::SetNextWindowSizeConstraints(ImVec2(cardW, 0.f), ImVec2(cardW, io.DisplaySize.y * 0.8f));
    }
    auto v4 = [](ImU32 c, float a = -1.f) { ImVec4 v = ImGui::ColorConvertU32ToFloat4(c); if (a >= 0.f) v.w = a; return v; };
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.067f, 0.075f, 0.055f, 0.95f));   // --tok-glass, near opaque (A R18: no pins showing through)
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, v4(hs::kBone));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, v4(hs::kDim));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4.f * S);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.f * S, 7.f * S));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(5.f * S, 5.f * S));
    ImGui::PushFont(hudFontBold(), hs::fontPx(12.f, S));
    auto finish = [&ui] {
        const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
        ui.addHudRect(wp.x, wp.y, wp.x + ws.x, wp.y + ws.y);   // A R18: squad pins and labels move off the open card
        ImGui::End();
        ImGui::PopFont();
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(4);
    };
    ImGui::Begin("##building", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoScrollbar);
    ImDrawList* wl = ImGui::GetWindowDrawList();
    const float lh = ImGui::GetTextLineHeight();
    const float innerW = cardW - 16.f * S;
    // an icon in front of the next item on the line
    auto ic = [&](const char* name, ImU32 col, float sz = 16.f) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = std::max(lh, sz * S);
        hs::icon(wl, name, ImVec2(p.x + sz * S * 0.5f, p.y + h * 0.5f), sz * S, col, true);
        ImGui::Dummy(ImVec2(sz * S, h));
        ImGui::SameLine(0.f, 4.f * S);
    };
    auto tip = [S](const char* t) {   // the HUD tooltip look (HudBar tipBegin): dark glass, Archivo, same padding
        if (!ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) return;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(9 * S, 7 * S));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4 * S);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.07f, 0.08f, 0.05f, 0.96f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.945f, 0.918f, 0.847f, 1.f));
        ImGui::BeginTooltip();
        ImGui::PushFont(hudFont(), hs::fontPx(13.f, S));
        ImGui::TextUnformatted(t);
        ImGui::PopFont();
        ImGui::EndTooltip();
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(2);
    };
    // slot dots (filled = taken), 6 per row like the preview
    auto dots = [&](int n, int total, ImU32 col) {
        total = std::clamp(total, 0, 24);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float r = 3.f * S, gap = 2.f * S;
        const int rows = std::max(1, (total + 5) / 6);
        const float h = std::max(lh, rows * (2.f * r + gap) - gap);
        const float y0 = p.y + h * 0.5f - (rows * (2.f * r + gap) - gap) * 0.5f;
        for (int k = 0; k < total; ++k) {
            const ImVec2 c(p.x + r + (k % 6) * (2.f * r + gap), y0 + r + (k / 6) * (2.f * r + gap));
            if (k < n) wl->AddCircleFilled(c, r, col, 12);
            else wl->AddCircle(c, r - 0.5f, IM_COL32(255, 255, 255, 90), 12, 1.f * S);
        }
        ImGui::Dummy(ImVec2(std::max(1.f, std::min(total, 6) * (2.f * r + gap)), h));
    };
    // level pips (9 x 5 pt)
    auto pips = [&](int lvl, int max, ImU32 col) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = 9.f * S, h = 5.f * S, gap = 2.f * S;
        for (int k = 0; k < max; ++k) {
            const ImVec2 a(p.x + k * (w + gap), p.y + lh * 0.5f - h * 0.5f);
            wl->AddRectFilled(a, ImVec2(a.x + w, a.y + h), k < lvl ? col : IM_COL32(255, 255, 255, 36), 1.f * S);
        }
        ImGui::Dummy(ImVec2(max * (w + gap), lh));
    };
    auto num = [&](const char* t, ImU32 col) { ImGui::PushStyleColor(ImGuiCol_Text, v4(col)); ImGui::TextUnformatted(t); ImGui::PopStyleColor(); };
    // a dim row label in a fixed column (rows line up: "Squads 2/2 ●●", "Ammo 600 ▪▪▪▪", "Doors ▪▪▪  + $80")
    auto lab = [&](const char* t, float colW = 44.f) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::PushFont(hudFont(), hs::fontPx(11.f, S));
        const ImVec2 ts = ImGui::CalcTextSize(t);
        wl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x, p.y + (lh - ts.y) * 0.5f), hs::kDim, t);
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(std::max(colW * S, ts.x + 4.f * S), lh));
        ImGui::SameLine(0.f, 0.f);
    };
    const double funds = ctx.economy ? ctx.economy->funding() : 1e18;
    // a token button (InvisibleButton + hs::token); `id` keeps the old button labels as IDs. Stays clickable when
    // greyed out: the request refuses with its own message (sound, notice), exactly as before.
    auto tokBtn = [&](const char* id, const char* icon, float size, const char* key, bool off, bool on, const char* why) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const bool hit = ImGui::InvisibleButton(id, ImVec2(size * S, size * S));
        const ImGuiID tid = ImGui::GetItemID();
        const bool hov = ImGui::IsItemHovered();
        if (hit) hs::kick(tid);
        hs::Tok t;
        t.size = size; t.key = key; t.off = off; t.on = on;
        t.lift = app.window ? hs::tween(tid, hov && !off ? 1.f : 0.f) : 0.f;
        t.press = hov && ImGui::IsMouseDown(0) ? 1.f : 0.f;
        t.pop = app.window ? hs::pulse(tid, 0.3f) : 0.f;
        hs::token(wl, ImVec2(p.x + size * S * 0.5f, p.y + size * S * 0.5f), t, icon, S);
        if (why && *why) tip(why);
        return hit;
    };
    // an action slot: token with the price (gold, red when it can't be paid) under it
    float slotX = 0.f;
    auto slot = [&](const char* id, const char* icon, const char* key, int price, bool on, const char* why) {
        if (slotX > 0.f) ImGui::SameLine(0.f, 5.f * S);
        ImGui::BeginGroup();
        const bool poor = price > 0 && funds < (double)price;
        char w[128];
        std::snprintf(w, sizeof(w), "%s%s", why, poor ? "\nNot enough funds" : "");
        const bool hit = tokBtn(id, icon, 32.f, key, poor, on, w);
        if (price > 0) {
            char c[24];
            std::snprintf(c, sizeof(c), "$%d", price);
            ImGui::PushFont(hudFontBold(), hs::fontPx(10.5f, S));
            const ImVec2 ts = ImGui::CalcTextSize(c);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, (32.f * S - ts.x) * 0.5f));
            num(c, poor ? hs::kBad : hs::kGold);
            ImGui::PopFont();
        }
        ImGui::EndGroup();
        slotX += 1.f;
        return hit;
    };
    // title row: role icon + name + key stat (flag + floors) right-aligned
    {
        const char* hi = B.role == BuildingRole::Garrison ? "garrison" : B.role == BuildingRole::Hospital ? "hospital" : "fort";
        ic(hi, hs::kBone);
        char nm[48];
        std::snprintf(nm, sizeof(nm), "%s", B.role == BuildingRole::Hospital ? "Hospital" : kindName(B.kind));
        if (nm[0] >= 'a' && nm[0] <= 'z') nm[0] = (char)(nm[0] - 'a' + 'A');
        ImGui::PushFont(hudFontBold(), hs::fontPx(13.f, S));
        ImGui::TextUnformatted(nm);
        ImGui::PopFont();
        char fl[16];
        std::snprintf(fl, sizeof(fl), "%d", (int)B.floors);
        ImGui::PushFont(hudFontBold(), hs::fontPx(12.f, S));
        const float fw = 13.f * S + 3.f * S + ImGui::CalcTextSize(fl).x;
        ImGui::SameLine(std::max(ImGui::GetCursorPosX(), 8.f * S + innerW - fw));
        const ImU32 fc = B.capture == CaptureState::Captured ? hs::kOk : B.capture == CaptureState::Contested ? hs::kBad : hs::kDim;
        ImGui::BeginGroup();
        ic("flag", fc, 13.f);
        num(fl, fc);
        ImGui::EndGroup();
        ImGui::PopFont();
        char ft[64];
        std::snprintf(ft, sizeof(ft), "%d floor%s · %s", (int)B.floors, B.floors > 1 ? "s" : "", captureName(B.capture));
        tip(ft);
    }
    if (!B.supported) {
        ic("alert", hs::kBad);
        num("Can't be used", hs::kBad);
        finish();
        return;
    }
    if (B.zombiesInside > 0) {
        char z[48];
        std::snprintf(z, sizeof(z), "%d zombie%s inside", B.zombiesInside, B.zombiesInside > 1 ? "s" : "");
        ic("zombie", hs::kBad);
        num(z, hs::kBad);
    }
    const BuildingConfig& bc = ctx.cfg->buildings;
    if (B.capture != CaptureState::Captured) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = 5.f * S;
        wl->AddRectFilled(p, ImVec2(p.x + innerW, p.y + h), IM_COL32(255, 255, 255, 30), 1.f * S);
        wl->AddRectFilled(p, ImVec2(p.x + innerW * std::clamp(B.captureProgress, 0.f, 1.f), p.y + h), B.capture == CaptureState::Contested ? hs::kBad : hs::kGold, 1.f * S);
        ImGui::Dummy(ImVec2(innerW, h));
        // R18 #12: why capture does not progress, as a status line (icon + short headline) and a dim hint under it
        const int why = bp.captureBlock(bp.selected);
        const char* icn; ImU32 col; const char* head; const char* hint;
        if (B.capture == CaptureState::Contested || why) {
            icn = why == 2 ? "door" : "zombie"; col = hs::kBad;
            head = why == 2 ? "Zombies at the entrance" : "Zombies inside";
            hint = why == 2 ? "Clear the doorway to capture" : "Clear them out to capture";
        } else if (B.capture == CaptureState::Capturing) {
            icn = "hourglass"; col = hs::kGold; head = "Capturing"; hint = "Keep a squad next to it";
        } else {
            icn = "flag"; col = hs::kDim; head = "Not captured"; hint = "Move a squad next to it";
        }
        ImGui::Dummy(ImVec2(1.f, 2.f * S));
        ImGui::PushFont(hudFontBold() ? hudFontBold() : hudFont(), hs::fontPx(12.f, S));
        ic(icn, col, 14.f);
        num(head, col);
        ImGui::PopFont();
        ImGui::PushFont(hudFont(), hs::fontPx(11.f, S));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 18.f * S);
        ImGui::TextDisabled("%s", hint);
        ImGui::PopFont();
        finish();
        return;
    }
    char t[96];
    const Selection& sel = ui.selectionConst();
    const int squadsIn = bp.squadsIn(ctx, bp.selected);   // R18 #14: capacity per squad (a squad enters whole)
    if (B.role == BuildingRole::Garrison) {
        // squads as slot dots (taken = bone), ammo stock beside
        int manned = 0;
        for (const FiringPosition& f : B.firing) manned += f.occupant.valid() ? 1 : 0;
        std::snprintf(t, sizeof(t), "%d/%d", squadsIn, B.capacity);
        ImGui::BeginGroup(); ic("troops", hs::kDim); lab("Squads"); num(t, squadsIn >= B.capacity ? hs::kGold : hs::kBone); ImGui::EndGroup();
        tip("Squads inside (a squad always enters whole)");
        ImGui::SameLine(0.f, 6.f * S);
        dots(squadsIn, B.capacity, hs::kBone);
        std::snprintf(t, sizeof(t), "Squads: %d of %d · positions: %d of %d manned", squadsIn, B.capacity, manned, (int)B.firing.size());
        tip(t);
        std::snprintf(t, sizeof(t), "%d", bp.ammoStock(bp.selected));
        ImGui::BeginGroup(); ic("ammo", hs::kDim); lab("Ammo"); num(t, hs::kBone); ImGui::EndGroup();
        tip("Ammo stock");
        ImGui::SameLine(0.f, 6.f * S);
        pips(std::min(bp.ammoStock(bp.selected), 4), 4, hs::kBone);
        tip("Ammo stock");
    } else if (B.role == BuildingRole::Hospital) {
        std::snprintf(t, sizeof(t), "%d/%d", squadsIn, B.capacity);
        ImGui::BeginGroup(); ic("medic", hs::kOk); lab("Squads"); num(t, squadsIn >= B.capacity ? hs::kGold : hs::kBone); ImGui::EndGroup();
        std::snprintf(t, sizeof(t), "Squads: %d of %d · %d patients · heals %.0f HP/s per patient", squadsIn, B.capacity, (int)B.patients.size(), bc.healRate);
        tip(t);
        ImGui::SameLine(0.f, 6.f * S);
        dots(squadsIn, B.capacity, hs::kOk);
        tip(t);
    }
    // upgrades: three tracks (doors / windows / roof nests), pips 0..3 and a "+" token with the next price
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        wl->AddLine(ImVec2(p.x, p.y + 1.f * S), ImVec2(p.x + innerW, p.y + 1.f * S), IM_COL32(255, 255, 255, 26), 1.f * S);
        ImGui::Dummy(ImVec2(innerW, 2.f * S));
    }
    int doorLv = 0, winLv = 0, nests = 0;
    for (const Opening& o : B.openings) {
        if (o.type == OpeningType::Door) doorLv = std::max(doorLv, (int)o.barricade);
        else if (o.type == OpeningType::Window) winLv = std::max(winLv, (int)o.barricade);
    }
    for (const FiringPosition& f : B.firing) nests += f.nest ? 1 : 0;
    static const char* lvNames[4] = {"none", "planks", "steel plate", "sandbags"};
    static const char* trIcon[3] = {"door", "window", "nest"};
    static const char* trName[3] = {"Doors", "Windows", "Roof nests"};
    static const char* oldId[3][3] = {{"Doors: planks##d0", "Doors: plate##d1", "Doors: sandbags##d2"},
                                      {"Windows: planks##w0", "Windows: plate##w1", "Windows: sandbags##w2"},
                                      {"Window nests / roof rings##n", "Window nests / roof rings##n", "Window nests / roof rings##n"}};
    const int nestMax = std::max(1, (int)B.firing.size());
    for (int tr = 0; tr < 3; ++tr) {
        const int lv = tr == 0 ? doorLv : tr == 1 ? winLv : std::min(nests, 3);
        const bool max = tr < 2 ? lv >= 3 : nests >= nestMax;
        const int price = max ? 0 : tr == 0 ? bc.barricadePrice[(size_t)lv] : tr == 1 ? bc.windowCoverPrice[(size_t)lv] : bc.nestPrice;
        const bool poor = !max && funds < (double)price;
        ImGui::PushID(tr);
        ImGui::BeginGroup();
        ic(trIcon[tr], hs::kDim);
        static const char* trShort[3] = {"Doors", "Windows", "Nests"};
        lab(trShort[tr]);
        if (tr < 2) std::snprintf(t, sizeof(t), "%s: %s", trName[tr], lvNames[lv]);
        else std::snprintf(t, sizeof(t), "%s: %d of %d positions", trName[tr], nests, (int)B.firing.size());
        ImGui::EndGroup();
        tip(t);
        ImGui::SameLine(0.f, 3.f * S);
        pips(lv, 3, hs::kOk);
        tip(t);
        // right-aligned "+" and price
        ImGui::SameLine(8.f * S + innerW - 22.f * S - 4.f * S - 30.f * S);
        char w[96];
        if (max) std::snprintf(w, sizeof(w), "%s: fully upgraded", trName[tr]);
        else if (tr < 2) std::snprintf(w, sizeof(w), "Upgrade %s to %s%s", tr == 0 ? "doors" : "windows", lvNames[lv + 1], poor ? "\nNot enough funds" : "");
        else std::snprintf(w, sizeof(w), "Add a nest at a firing position%s", poor ? "\nNot enough funds" : "");
        const ImVec2 pp = ImGui::GetCursorScreenPos();
        if (tokBtn(oldId[tr][std::min(lv, 2)], "none", 22.f, nullptr, max || poor, false, w) && !max) {
            if (tr == 0) bp.request({BuildingPlay::Act::BarricadeDoors, bp.selected, {}, lv + 1});
            else if (tr == 1) bp.request({BuildingPlay::Act::BarricadeWindows, bp.selected, {}, lv + 1});
            else bp.request({BuildingPlay::Act::Nest, bp.selected, {}, 0});
        }
        {   // the "+" glyph on the token
            const ImVec2 c(pp.x + 11.f * S, pp.y + 11.f * S);
            const ImU32 pc = max || poor ? hs::kMute : hs::kBone;
            const float a = 4.5f * S, th = 2.f * S;
            wl->AddRectFilled(ImVec2(c.x - a, c.y - th * 0.5f), ImVec2(c.x + a, c.y + th * 0.5f), pc);
            wl->AddRectFilled(ImVec2(c.x - th * 0.5f, c.y - a), ImVec2(c.x + th * 0.5f, c.y + a), pc);
        }
        if (!max) {
            ImGui::SameLine(0.f, 4.f * S);
            std::snprintf(t, sizeof(t), "$%d", price);
            ImGui::PushFont(hudFontBold(), hs::fontPx(10.5f, S));
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (22.f * S - ImGui::GetTextLineHeight()) * 0.5f);
            num(t, poor ? hs::kBad : hs::kGold);
            ImGui::PopFont();
        }
        ImGui::PopID();
    }
    // actions as tokens: Garrison [G], Leave, Fortify, switch role
    ImGui::Dummy(ImVec2(1.f, 1.f * S));
    if (B.role == BuildingRole::Garrison) {
        char gt[64];
        std::snprintf(gt, sizeof(gt), "Garrison full: %d/%d squads", squadsIn, B.capacity);
        if (slot("Garrison selected squads (G)", "garrison", "G", 0, false, sel.squads.empty() ? "Garrison: select a squad first" : squadsIn >= B.capacity ? gt : "Garrison: send the selected squad in (whole squad)"))
            for (const SquadId& s : sel.squads) bp.request({BuildingPlay::Act::Garrison, bp.selected, s, 0});
        if (slot("Leave", "exit", nullptr, 0, false, "Leave: everyone out")) bp.request({BuildingPlay::Act::Release, bp.selected, {}, 0});
    }
    if (B.defence < 3) {
        static const char* lv[3] = {"planks on doors and lower windows", "steel plates, entrance sandbags, roof positions", "heavy plating, door perimeter, roof nests"};
        const int price = BuildingPlay::fortifyPrice(bc, B);
        std::snprintf(t, sizeof(t), "Fortify to level %d: %s", B.defence + 1, lv[B.defence]);
        if (slot("Fortify##next", "build", nullptr, price, false, t)) bp.request({BuildingPlay::Act::Fortify, bp.selected, {}, 0});
    }
    if (B.role != BuildingRole::Hospital) {
        if (slot("Hospital##role", "hospital", nullptr, bc.hospitalPrice, false, "Switch to hospital (empties the positions)"))
            bp.request({BuildingPlay::Act::Role, bp.selected, {}, (int)BuildingRole::Hospital});
    }
    if (B.role != BuildingRole::Garrison) {
        if (slot("Garrison##role", "garrison", nullptr, bc.garrisonPrice, false, "Switch to garrison"))
            bp.request({BuildingPlay::Act::Role, bp.selected, {}, (int)BuildingRole::Garrison});
    }
    finish();
}
} // namespace

void installBuildingUI(GameUI& ui, BuildingPlay& bp) {
    GameUI* u = &ui;
    BuildingPlay* b = &bp;
    ui.buildingClick = [b](AppState& app, const GameContext& ctx, float x, float y) {
        V3 p;
        if (!GameUI::pickGround(app, ctx, x, y, p)) { b->selected = {}; return false; }
        const BuildingId id = b->registry().at(p.x, p.z, 0.8f);
        b->selected = id;
        return id.valid();
    };
    ui.buildingKey = [b, u](AppState&, const GameContext&, const SDL_Event& e) {
        if (!b->selected.valid()) return false;
        if (e.key.key == SDLK_ESCAPE && u->tool() == Tool::Select) { b->selected = {}; return true; }
        if (e.key.key == SDLK_G) {
            for (const SquadId& s : u->selectionConst().squads) b->request({BuildingPlay::Act::Garrison, b->selected, s, 0});
            return true;
        }
        return false;
    };
    ui.buildingDraw = [b, u](AppState& app, const GameContext& ctx) { drawPanel(app, ctx, *b, *u); };
    // HUD 2: context action of the squad selection while a garrison building is selected (same as G)
    UiSelectionAction g;
    g.id = "sel.garrison"; g.label = "Garrison"; g.icon = UiIcon::Garrison; g.hotkeyLabel = "G"; g.order = 50;
    g.visible = [b](const UiCtx& c) {
        const Building* B = b->selected.valid() ? b->registry().get(b->selected) : nullptr;
        return B && B->role == BuildingRole::Garrison && !c.ui.selectionConst().squads.empty();
    };
    g.onSelect = [b](const UiCtx& c) { for (const SquadId& s : c.ui.selectionConst().squads) b->request({BuildingPlay::Act::Garrison, b->selected, s, 0}); };
    g.tooltip = [](const UiCtx&) { return std::string("Garrison: send the selected squad into this building"); };
    ui.registerSelectionAction(g);
}

// ---------------------------------------------------------------------------------------------------------------------
// Garrison window posts (GAME_DESIGN 14e): every window a posted soldier fires from is opened. The facade art keeps its
// mesh; CityRenderer discards the tile fragments inside the opening (city.frag cutouts) and a small room is drawn behind
// it: a reveal (wall thickness) lining the opening, floor boards, plaster walls with a dado and skirting, a ceiling with
// a lamp, a sandbag sill (unless a window nest is built there) and an ammo crate. Interior materials glow warm at night
// (CityRenderer interior palette) and the nearest rooms add a warm point light, so the soldier is lit from inside. The
// room mesh is rebuilt only when the set of opened windows changes; leaving soldiers close their window again.
namespace {
struct OpenWin { uint32_t b; uint16_t k; };
struct RoomState {
    AppState* app = nullptr;
    CityRenderer::GpuMesh mesh;
    uint64_t sig = 0;
    int ext = -1;
    std::vector<PointLight> lights;       // interior lights of the opened rooms (centre of each room, under the lamp)
};
RoomState g_rooms;

struct RoomBuilder {
    CityMesh m;
    V3 o;
    void quad(V3 a, V3 b, V3 c, V3 d, V3 n, int mat) {   // a b c d around the face; wound so n is the front side
        const V3 cr = cross(b - a, c - a);
        const bool flip = dot(cr, n) < 0.f;
        const uint32_t base = (uint32_t)m.verts.size();
        const V3 pts[4] = {a, b, c, d};
        for (const V3& p : pts) {
            CityVertex v{};
            const V3 q = p - o;
            v.x = (int16_t)std::lround(q.x / m.scaleXZ); v.y = (int16_t)std::lround(q.y / m.scaleY); v.z = (int16_t)std::lround(q.z / m.scaleXZ);
            v.nx = (int8_t)std::lround(n.x * 127.f); v.ny = (int8_t)std::lround(n.y * 127.f); v.nz = (int8_t)std::lround(n.z * 127.f);
            v.mat = (uint8_t)(CityRenderer::kInteriorMat + mat);
            m.verts.push_back(v);
            for (int k = 0; k < 3; ++k) { m.bmin[k] = std::min(m.bmin[k], (&p.x)[k]); m.bmax[k] = std::max(m.bmax[k], (&p.x)[k]); }
        }
        const uint32_t i0[6] = {0, 1, 2, 0, 2, 3}, i1[6] = {0, 2, 1, 0, 3, 2};
        for (int k = 0; k < 6; ++k) m.idx.push_back(base + (flip ? i1[k] : i0[k]));
    }
};

// Room of one window post. Frame: n out of the facade, t along it, y up; s / o / y offsets from the opening's bottom centre.
void buildRoom(RoomBuilder& R, const FiringPosition& f, uint32_t seed) {
    const V3 n{std::sin(f.yaw), 0, std::cos(f.yaw)}, t{n.z, 0, -n.x}, up{0, 1, 0};
    const V3 w0 = f.win;
    auto P = [&](float s, float o, float y) { return V3{w0.x + t.x * s + n.x * o, y, w0.z + t.z * s + n.z * o}; };
    const float hw = f.winHalfW + 0.02f, A = w0.y - 0.02f, Bt = w0.y + f.winH + 0.02f;
    const float T = 0.25f, o0 = f.realWindow ? 0.01f : 0.14f;   // reveal depth; derived windows reach the wall plane
    const float RW = f.roomHalfW, D = f.roomDepth, F = f.roomFloor, C = f.roomCeil, ob = -T - D;
    // reveal
    R.quad(P(-hw, o0, A), P(hw, o0, A), P(hw, -T, A), P(-hw, -T, A), up, 8);
    R.quad(P(-hw, o0, Bt), P(hw, o0, Bt), P(hw, -T, Bt), P(-hw, -T, Bt), up * -1.f, 8);
    R.quad(P(-hw, o0, A), P(-hw, -T, A), P(-hw, -T, Bt), P(-hw, o0, Bt), t, 8);
    R.quad(P(hw, o0, A), P(hw, -T, A), P(hw, -T, Bt), P(hw, o0, Bt), t * -1.f, 8);
    // floor (lighter near the window), ceiling + lamp
    const float om = -T - std::min(1.0f, 0.5f * D);
    R.quad(P(-RW, -T, F), P(RW, -T, F), P(RW, om, F), P(-RW, om, F), up, 0);
    R.quad(P(-RW, om, F), P(RW, om, F), P(RW, ob, F), P(-RW, ob, F), up, 1);
    R.quad(P(-RW, -T, C), P(RW, -T, C), P(RW, ob, C), P(-RW, ob, C), up * -1.f, 4);
    const float lo = -T - 0.5f * D;
    R.quad(P(-0.22f, lo + 0.22f, C - 0.01f), P(0.22f, lo + 0.22f, C - 0.01f), P(0.22f, lo - 0.22f, C - 0.01f), P(-0.22f, lo - 0.22f, C - 0.01f), up * -1.f, 5);
    // walls: skirting, dado, plaster (back wall darker; side walls darker towards the back)
    const float y1 = F + 0.1f, y2 = F + 0.95f;
    R.quad(P(-RW, ob, F), P(RW, ob, F), P(RW, ob, y1), P(-RW, ob, y1), n, 9);
    R.quad(P(-RW, ob, y1), P(RW, ob, y1), P(RW, ob, y2), P(-RW, ob, y2), n, 10);
    R.quad(P(-RW, ob, y2), P(RW, ob, y2), P(RW, ob, C), P(-RW, ob, C), n, 3);
    for (int sd = -1; sd <= 1; sd += 2) {
        const float s = RW * (float)sd;
        const V3 nn = t * (float)-sd;
        R.quad(P(s, -T, F), P(s, ob, F), P(s, ob, y1), P(s, -T, y1), nn, 9);
        R.quad(P(s, -T, y1), P(s, ob, y1), P(s, ob, y2), P(s, -T, y2), nn, 10);
        R.quad(P(s, -T, y2), P(s, om, y2), P(s, om, C), P(s, -T, C), nn, 2);
        R.quad(P(s, om, y2), P(s, ob, y2), P(s, ob, C), P(s, om, C), nn, 3);
    }
    // front wall (room side): closes the room around the reveal (seen from the room's back only, cheap)
    R.quad(P(-RW, -T, F), P(RW, -T, F), P(RW, -T, A), P(-RW, -T, A), n * -1.f, 2);
    R.quad(P(-RW, -T, Bt), P(RW, -T, Bt), P(RW, -T, C), P(-RW, -T, C), n * -1.f, 2);
    // a small olive ammo crate in a back corner
    {
        const float cs = (seed & 1) ? -RW + 0.42f : RW - 0.42f, co = ob + 0.32f, h = 0.34f;
        const float a = 0.3f, b = 0.2f;
        R.quad(P(cs - a, co - b, F + h), P(cs + a, co - b, F + h), P(cs + a, co + b, F + h), P(cs - a, co + b, F + h), up, 11);
        R.quad(P(cs - a, co + b, F), P(cs + a, co + b, F), P(cs + a, co + b, F + h), P(cs - a, co + b, F + h), n, 11);
        R.quad(P(cs - a, co - b, F), P(cs - a, co + b, F), P(cs - a, co + b, F + h), P(cs - a, co - b, F + h), t * -1.f, 7);
        R.quad(P(cs + a, co - b, F), P(cs + a, co + b, F), P(cs + a, co + b, F + h), P(cs + a, co - b, F + h), t, 7);
    }
    // no sill props: the owner wants the open window clear (soldier + room only)
}

void updateRooms(AppState& app, const GameContext& ctx, const BuildingPlay& bp, MilitaryRenderer& mil) {
    RoomState& S = g_rooms;
    S.app = &app;
    const BuildingRegistry& reg = bp.registry();
    std::vector<OpenWin> open;
    if (const SoldierPool* P = ctx.soldiers)
        for (uint32_t i = 0; i < (uint32_t)P->capacity(); ++i) {
            if (!P->used[i] || P->post[i] != POST_FIRING) continue;
            const Building* B = reg.get(BuildingId{P->building[i]});
            if (!B) continue;
            for (size_t k = 0; k < B->firing.size(); ++k) {
                const FiringPosition& f = B->firing[k];
                if (f.kind != FiringKind::Window || f.winHalfW <= 0.f) continue;
                const float dx = P->pos[i].x - f.pos.x, dz = P->pos[i].z - f.pos.z;
                if (dx * dx + dz * dz < 0.09f && std::fabs(P->pos[i].y - f.pos.y) < 0.5f) { open.push_back({P->building[i], (uint16_t)k}); break; }
            }
        }
    std::sort(open.begin(), open.end(), [](const OpenWin& a, const OpenWin& b) { return a.b != b.b ? a.b < b.b : a.k < b.k; });
    open.erase(std::unique(open.begin(), open.end(), [](const OpenWin& a, const OpenWin& b) { return a.b == b.b && a.k == b.k; }), open.end());
    // facade cutouts (every frame: cheap) and the warm interior lights
    std::vector<float> cut;
    uint64_t sig = 1469598103934665603ull;
    S.lights.clear();
    for (const OpenWin& w : open) {
        const FiringPosition& f = reg.get(BuildingId{w.b})->firing[w.k];
        const float nx = std::sin(f.yaw), nz = std::cos(f.yaw);
        const float hh = 0.5f * f.winH;
        const float box[8] = {f.win.x, f.win.y + hh, f.win.z, f.winHalfW - 0.01f, nx, nz, hh - 0.01f, 0.25f + f.roomDepth + 0.05f};
        if (cut.size() / 8 < (size_t)CityRenderer::kMaxCutouts) cut.insert(cut.end(), box, box + 8);
        sig = (sig ^ ((uint64_t)w.b << 17 ^ w.k ^ (f.nest ? 1ull << 40 : 0ull))) * 1099511628211ull;
        const float lo = 0.25f + 0.5f * f.roomDepth;
        S.lights.push_back({f.win.x - nx * lo, f.roomCeil - 0.45f, f.win.z - nz * lo, 3.4f, 1.f, 0.72f, 0.42f, 1.5f});
    }
    app.cityRenderer.setCutouts(cut.data(), (uint32_t)(cut.size() / 8));
    if (sig != S.sig) {
        S.sig = sig;
        app.cityRenderer.releaseMesh(S.mesh);
        if (!open.empty()) {
            RoomBuilder R;
            const FiringPosition& f0 = reg.get(BuildingId{open[0].b})->firing[open[0].k];
            R.o = {std::floor(f0.win.x), std::floor(f0.win.y), std::floor(f0.win.z)};
            R.m.scaleXZ = 1.f / 64.f; R.m.scaleY = 1.f / 64.f;
            R.m.origin[0] = R.o.x; R.m.origin[1] = R.o.y; R.m.origin[2] = R.o.z;
            for (int k = 0; k < 3; ++k) { R.m.bmin[k] = 1e9f; R.m.bmax[k] = -1e9f; }
            for (const OpenWin& w : open) buildRoom(R, reg.get(BuildingId{w.b})->firing[w.k], w.b * 7u + w.k);
            for (int k = 0; k < 3; ++k) { R.m.bmin[k] -= (&R.o.x)[k]; R.m.bmax[k] -= (&R.o.x)[k]; }   // model space bounds
            S.mesh = app.cityRenderer.uploadExternalMesh(R.m, "garrisonRooms");
        }
    }
    if (S.mesh.vb) { const float q[4] = {0, 0, 0, 1}; mil.addCityMesh(&S.mesh, {0, 0, 0}, q); }
    if (S.ext < 0) {   // interior lights at night, nearest to the camera first (a few: the frame's light budget is shared)
        Renderer::Extension e;
        e.lights = [](std::vector<PointLight>& out) {
            RoomState& St = g_rooms;
            if (!St.app || St.lights.empty()) return;
            const float night = evalTimeOfDay(St.app->renderSettings.tod).night;
            if (night < 0.05f) return;
            const V3 eye = St.app->camera.eye();
            std::vector<PointLight> l = St.lights;
            std::sort(l.begin(), l.end(), [&](const PointLight& a, const PointLight& b) {
                return (a.x - eye.x) * (a.x - eye.x) + (a.z - eye.z) * (a.z - eye.z) < (b.x - eye.x) * (b.x - eye.x) + (b.z - eye.z) * (b.z - eye.z);
            });
            for (size_t k = 0; k < l.size() && k < 6; ++k) { l[k].intensity *= night; out.push_back(l[k]); }
        };
        S.ext = app.renderer.addExtension(e);
    }
}
} // namespace

void shutdownBuildingRender(AppState& app) {
    RoomState& S = g_rooms;
    if (S.ext >= 0) app.renderer.removeExtension(S.ext);
    app.cityRenderer.setCutouts(nullptr, 0);
    app.cityRenderer.releaseMesh(S.mesh);
    S = RoomState{};
}

namespace {
// Approved prop scaled to fit an opening (kind 2 deformed-prop instances: xz scale sxz, height scale sy; the prop's
// local +z points out of the facade, its back face at z = 0 sits on the given plane point).
// tint: 0 none, 1 light tan (planks), 2 plate grey, 3 heavy steel, 4 dark backing board, 5 warm work light (emissive), 6 khaki sandbags - draw-time palette in shaders/city.vert (pos.w = 4 + tint)
void putScaled(MilitaryRenderer& mil, int prop, V3 o, float yaw, float sxz, float sy, int tint = 0) {
    const MilitaryLibrary& lib = mil.library();
    if (prop < 0 || prop >= (int)lib.props.size()) return;
    const MilProp& P = lib.props[(size_t)prop];
    auto put = [&](int m, std::array<float, 3> pv) {
        const float c = std::cos(yaw), sn = std::sin(yaw);
        const float px = pv[0] * sxz, py = pv[1] * sy, pz = pv[2] * sxz;
        MilitaryRenderer::Inst gi{};
        gi.pos[0] = o.x + px * c + pz * sn; gi.pos[1] = o.y + py; gi.pos[2] = o.z - px * sn + pz * c;
        gi.pos[3] = tint > 0 ? 4.f + (float)tint : 2.f;
        gi.quat[0] = 0; gi.quat[1] = std::sin(0.5f * yaw); gi.quat[2] = 0; gi.quat[3] = std::cos(0.5f * yaw);
        gi.paint[0] = sxz; gi.paint[1] = std::max(0.02f, sy); gi.paint[2] = 0.f; gi.paint[3] = -1e4f;
        mil.addInstance(m, gi);
    };
    if (P.parts.empty()) { put(P.model, {0, 0, 0}); return; }
    for (const auto& pr : P.parts) put(pr.first, pr.second);
}
// A single board cut from the approved plank panel (height scaled to one plank), rolled about the facade normal and
// centred on `c` (world): the boards nailed across a window frame. Same draw-time tint path as putScaled.
void putBoard(MilitaryRenderer& mil, int prop, V3 c, float yaw, float roll, float len, float boardH, int tint) {
    const MilitaryLibrary& lib = mil.library();
    if (prop < 0 || prop >= (int)lib.props.size()) return;
    const MilProp& P = lib.props[(size_t)prop];
    const float sxz = len / 1.6f, sy = boardH / 2.05f;   // barricade_window_planks: 1.6 x 2.05 m, origin at the bottom centre
    const float qy[4] = {0.f, std::sin(0.5f * yaw), 0.f, std::cos(0.5f * yaw)}, qr[4] = {0.f, 0.f, std::sin(0.5f * roll), std::cos(0.5f * roll)};
    float q[4];   // q = qy * qr (roll in the prop frame, then yaw)
    q[0] = qy[3] * qr[0] + qy[0] * qr[3] + qy[1] * qr[2] - qy[2] * qr[1];
    q[1] = qy[3] * qr[1] - qy[0] * qr[2] + qy[1] * qr[3] + qy[2] * qr[0];
    q[2] = qy[3] * qr[2] + qy[0] * qr[1] - qy[1] * qr[0] + qy[2] * qr[3];
    q[3] = qy[3] * qr[3] - qy[0] * qr[0] - qy[1] * qr[1] - qy[2] * qr[2];
    auto rot = [&](float x, float y, float z) {   // v + 2 q.xyz x (q.xyz x v + w v)
        const float tx = q[1] * z - q[2] * y + q[3] * x, ty = q[2] * x - q[0] * z + q[3] * y, tz = q[0] * y - q[1] * x + q[3] * z;
        return V3{x + 2.f * (q[1] * tz - q[2] * ty), y + 2.f * (q[2] * tx - q[0] * tz), z + 2.f * (q[0] * ty - q[1] * tx)};
    };
    const V3 off = rot(0.f, 0.5f * boardH, 0.f);   // the board's centre relative to its origin
    auto put = [&](int m, std::array<float, 3> pv) {
        const V3 r = rot(pv[0] * sxz, pv[1] * sy, pv[2] * sxz);
        MilitaryRenderer::Inst gi{};
        gi.pos[0] = c.x - off.x + r.x; gi.pos[1] = c.y - off.y + r.y; gi.pos[2] = c.z - off.z + r.z;
        gi.pos[3] = 4.f + (float)tint;
        for (int k = 0; k < 4; ++k) gi.quat[k] = q[k];
        gi.paint[0] = sxz; gi.paint[1] = std::max(0.02f, sy); gi.paint[2] = 0.f; gi.paint[3] = -1e4f;
        mil.addInstance(m, gi);
    };
    if (P.parts.empty()) { put(P.model, {0, 0, 0}); return; }
    for (const auto& pr : P.parts) put(pr.first, pr.second);
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
void drawBuildingProps(MilitaryRenderer& mil, const GameContext& ctx, const BuildingPlay& bp, AppState* app) {
    struct Ids {
        bool init = false;
        int flag[2], banner[2], barricade[2][3], nest, ring, roofPos, ammo, antenna, awning, stretcher, crate, cot, steel, slit, lamp, heavy, post, container, bags[2][4][3];
    };
    static Ids P;
    if (!P.init) {
        P.init = true;
        P.flag[0] = mil.findProp("garrison_flag"); P.flag[1] = mil.findProp("hospital_flag");
        P.banner[0] = mil.findProp("garrison_banner"); P.banner[1] = mil.findProp("hospital_banner");
        const char* kinds[3] = {"planks", "plate", "sandbags"};
        for (int k = 0; k < 3; ++k) {
            char n[64];
            std::snprintf(n, sizeof(n), "barricade_door_%s", kinds[k]); P.barricade[0][k] = mil.findProp(n);
            std::snprintf(n, sizeof(n), "barricade_window_%s", kinds[k]); P.barricade[1][k] = mil.findProp(n);
        }
        P.nest = mil.findProp("fort_window_nest"); P.ring = mil.findProp("fort_roof_ring"); P.roofPos = mil.findProp("garrison_roof_position");
        P.ammo = mil.findProp("garrison_ammo_stack"); P.antenna = mil.findProp("garrison_antenna");
        P.awning = mil.findProp("hospital_awning"); P.stretcher = mil.findProp("hospital_stretcher"); P.crate = mil.findProp("hospital_crate");
        P.cot = mil.findProp("hospital_cot");
        P.steel = mil.findProp("fort_steel_plate"); P.slit = mil.findProp("fort_slit_wall"); P.lamp = mil.findProp("crate_ammo");
        for (int h = 0; h < 2; ++h)   // runtime sandbag segments (MilitaryRenderer::buildFortBags)
            for (int n = 0; n < 4; ++n)
                for (int v = 0; v < 3; ++v) {
                    char nm[48];
                    std::snprintf(nm, sizeof(nm), "fort_bags_%s_%d_%d", h ? "hi" : "lo", n + 1, v);
                    P.bags[h][n][v] = mil.findProp(nm);
                }
        P.heavy = mil.findProp("wall_reinforced_straight"); P.post = mil.findProp("wall_reinforced_corner"); P.container = mil.findProp("container_supply");
    }
    // approved prop sizes (assets/military/props.json bounds): x width, height; back face at z = 0
    static const float kDoorW[3] = {1.7f, 1.4f, 1.4f}, kDoorH = 2.65f, kWinW[3] = {1.6f, 1.3f, 1.3f}, kWinH = 2.05f, kSteelW = 1.3f, kSteelH = 2.0f;
    if (app) updateRooms(*app, ctx, bp, mil);
    const BuildingRegistry& reg = bp.registry();
    // barricaded openings per building (ascending), rebuilt when the registry changes: every write to an opening
    // (prepare, setBarricade, a barricade breaking in damageBarricade) bumps BuildingRegistry::version(); damage that
    // leaves a barricade standing does not change open(). Saves walking every window opening of the city each frame.
    static struct { const BuildingRegistry* reg = nullptr; uint64_t version = ~0ull; size_t n = 0; std::vector<uint32_t> first; std::vector<uint16_t> ops; } C;
    if (C.reg != &reg || C.version != reg.version() || C.n != reg.size()) {
        C.reg = &reg; C.version = reg.version(); C.n = reg.size();
        C.first.assign(reg.size() + 1, 0); C.ops.clear();
        for (uint32_t b = 0; b < (uint32_t)reg.size(); ++b) {
            C.first[b] = (uint32_t)C.ops.size();
            const Building& B = *reg.get(BuildingId{b});
            for (size_t k = 0; k < B.openings.size(); ++k)
                if (!B.openings[k].open() && B.openings[k].type != OpeningType::RoofHatch) C.ops.push_back((uint16_t)k);
        }
        C.first[reg.size()] = (uint32_t)C.ops.size();
    }
    for (uint32_t b = 0; b < (uint32_t)reg.size(); ++b) {
        const Building& B = *reg.get(BuildingId{b});
        if (!B.prepared) continue;
        // barricades: door barricades scaled into the door opening (the door leaf of the facade art: its plane, width and
        // height), flush 1 cm in front of the leaf; window barricades on the window openings the same way
        for (uint32_t q = C.first[b]; q < C.first[b + 1]; ++q) {
            const Opening& o = B.openings[C.ops[q]];
            const int t = (int)o.barricade - 1;
            const float yaw = std::atan2(o.nx, o.nz);
            const bool door = o.type == OpeningType::Door;
            const float pw = door ? kDoorW[t] : kWinW[t], ph = door ? kDoorH : kWinH;
            const float sx = (o.width + 0.04f) / pw, sy = (o.height + 0.03f) / ph;
            const float pr = t == 2 ? 0.01f : 0.04f;   // planks / plates slightly proud of the wall (no z-fight)
            putScaled(mil, P.barricade[door ? 0 : 1][t], {o.pos.x + o.nx * pr, o.pos.y - 0.01f, o.pos.z + o.nz * pr}, yaw, sx, sy, t == 0 ? 1 : t == 1 ? 2 : 0);
            if (t == 0)   // dark backing board behind the planks: lit glass / doors never show through the plank gaps (night)
                putScaled(mil, P.barricade[door ? 0 : 1][1], {o.pos.x + o.nx * 0.012f, o.pos.y - 0.01f, o.pos.z + o.nz * 0.012f}, yaw,
                          (o.width + 0.02f) / (door ? kDoorW[1] : kWinW[1]), (o.height + 0.02f) / ph, 4);
        }
        // closed lower windows (Building::covers): sized to the glass rect, slightly proud of the glass. Defence levels:
        // L1 light-tan planks on the ground floor, L2 grey plates there, L3 heavy steel on the ground floor and planks
        // on the first floor (firing windows are never covers). Without a defence level (the window upgrade alone) the
        // bought cover type on both floors.
        if (B.coverType != BarricadeType::None) {
            for (const WindowCover& c : B.covers) {
                int t = (int)B.coverType - 1;
                if (B.defence >= 1 && B.defence < 3 && c.floor > 0) continue;
                if (B.defence >= 3 && c.floor > 0) t = 0;
                const float yaw = std::atan2(c.nx, c.nz);
                const bool steel = B.defence >= 3 && c.floor == 0 && P.steel >= 0;
                const float pw = steel ? kSteelW : kWinW[t], ph = steel ? kSteelH : kWinH;
                const float sx = (2.f * c.halfW + 0.03f) / pw, sy = (c.h + 0.03f) / ph;
                const float pr = t == 0 && !steel ? 0.04f : 0.015f;
                putScaled(mil, steel ? P.steel : P.barricade[1][t], {c.c.x + c.nx * pr, c.c.y - 0.015f, c.c.z + c.nz * pr}, yaw, sx, sy,
                          steel ? 3 : t == 0 ? 1 : t == 1 ? 2 : 0);
                if (t == 0 && !steel)   // dark backing board behind the planks (no lit glass through the gaps at night)
                    putScaled(mil, P.barricade[1][1], {c.c.x + c.nx * 0.012f, c.c.y - 0.015f, c.c.z + c.nz * 0.012f}, yaw,
                              (2.f * c.halfW + 0.01f) / kWinW[1], (c.h + 0.01f) / kWinH, 4);
                if (t == 0 && !steel && c.floor == 0) {   // boards nailed across the frame by hand, proud of the plank panel
                    // pattern per window (stable hash of its place): an X, three rough horizontals, or a diagonal brace over
                    // two horizontals; each board a little off square. Boards that cross sit 1 cm in front of the first
                    // layer (no overlap); every board stays within the panel's width + 6 cm (nailed to the frame).
                    const float w = 2.f * c.halfW, h = c.h;
                    const uint32_t hs = (uint32_t)std::lround(c.c.x * 7.f) * 73856093u ^ (uint32_t)std::lround(c.c.z * 7.f) * 19349663u ^ (uint32_t)std::lround(c.c.y * 3.f) * 83492791u;
                    auto jit = [&](int i) { return ((float)((hs >> (3 * i)) & 7u) / 7.f - 0.5f); };   // -0.5 .. 0.5
                    const int pat = (int)((hs >> 20) % 3u);
                    const float d1 = 0.04f + 0.15f * (2.f * c.halfW + 0.03f) / kWinW[0] + 0.01f;
                    const V3 m{c.c.x, c.c.y + 0.5f * h, c.c.z};
                    auto board = [&](float dy, float roll, float len, float d) {
                        putBoard(mil, P.barricade[1][0], {m.x + c.nx * d, m.y + dy, m.z + c.nz * d}, yaw, roll, len, 0.2f, 1);
                    };
                    const float th = 0.15f * std::hypot(w, h) / 1.6f;
                    if (pat == 0) {   // X
                        const float ang = std::atan2(h, w) + 0.05f * jit(0), len = std::max(0.4f, std::hypot(w, h) - 0.25f);
                        board(0.f, ang, len, d1);
                        board(0.f, -ang + 0.05f * jit(1), len, d1 + th + 0.01f);
                    } else {          // horizontals (3, or 2 under a diagonal brace)
                        const int nh = pat == 1 ? 3 : 2;
                        for (int i = 0; i < nh; ++i) {
                            const float fy = nh == 3 ? (i - 1) * 0.31f : (i == 0 ? -0.3f : 0.3f);
                            const float roll = 0.07f * jit(2 + i), len = w + 0.06f - 0.2f * std::fabs(std::sin(roll)) * w;
                            board(fy * h + 0.04f * jit(5 + i) * h, roll, len, d1);
                        }
                        if (pat == 2) {
                            const float ang = std::atan2(0.6f * h, w) * (jit(7) > 0.f ? 1.f : -1.f), len = std::max(0.4f, std::hypot(w, 0.6f * h) - 0.15f);
                            board(0.f, ang, len, d1 + 0.15f * (w + 0.06f) / 1.6f + 0.01f);
                        }
                    }
                }
            }
        }
        // entrance sandbags / L3 perimeter: placed (clearance checked, re-placed) and stamped by BuildingPlay::fortify
        for (const Building::FortPiece& p : B.fortPieces) {
            if (p.kind == 2) {   // work light: a small warm lamp housing (approved crate scaled down, emissive tint 5)
                putScaled(mil, P.lamp, p.pos, p.yaw, p.scale, p.sy, 5);
                if (app) g_rooms.lights.push_back({p.pos.x, p.pos.y + 0.8f, p.pos.z, 8.f, 1.f, 0.78f, 0.5f, 0.9f});   // owner R18 #20: was 10 m / 3.0 (washed out)
                continue;
            }
            if (p.kind == 7 || p.kind == 8) {   // hand-laid sandbag segment, 2 cm into the ground (no seam, no z-fight)
                mil.addProp(P.bags[p.kind - 7][std::clamp((int)p.n, 1, 4) - 1][p.var % 3], {p.pos.x, p.pos.y - 0.02f, p.pos.z}, p.yaw);
                continue;
            }
            if (p.kind == 4) { putScaled(mil, P.heavy, p.pos, p.yaw, p.scale, p.sy); continue; }   // reinforced wall (perimeter / chicane)
            if (p.kind == 6) { mil.addProp(P.container, p.pos, p.yaw); continue; }                // supply container (corner strongpoint)
            if (p.kind == 5) { mil.addProp(P.post, p.pos, p.yaw); continue; }                       // reinforced corner post
            if (p.kind == 3) { putScaled(mil, P.lamp, p.pos, p.yaw, p.scale, p.sy); continue; }   // crates piled at a sealed door
            const int prop = p.kind == 0 ? P.roofPos : P.slit;
            const float sy = p.kind == 0 ? p.scale : p.sy;
            putScaled(mil, prop, p.pos, p.yaw, p.scale, sy, 6);   // khaki draw-time tint: the walls stand out from the pavement
        }
        // nests / roof rings at firing positions; occupied roof edges get the approved sandbag roof position. Window
        // nests stand on the room floor behind the reveal (front course against the wall, the soldier inside the U);
        // roof posts are set back from the edge (Buildings.cpp): the ring around him / the U position in front of him
        for (const FiringPosition& f : B.firing) {
            // nothing to draw at this post (no nest, nobody posted, below L2): skip before the trigonometry (most posts
            // of the city, every frame)
            if (!f.nest && !f.occupant.valid() && B.defence < 2) continue;
            const float c = std::sin(f.yaw), s = std::cos(f.yaw);
            if (f.kind == FiringKind::Window) {
                // sandbag sills only where a soldier is posted; an unmanned firing window gets a plate (L2+) instead
                if (f.nest && f.occupant.valid()) mil.addProp(P.nest, {f.win.x - c * 0.6f, f.roomFloor, f.win.z - s * 0.6f}, f.yaw);
                else if (!f.occupant.valid() && B.defence >= 2 && f.winHalfW > 0.f)
                    putScaled(mil, P.barricade[1][1], {f.win.x + c * 0.015f, f.win.y - 0.015f, f.win.z + s * 0.015f}, f.yaw,
                              (2.f * f.winHalfW + 0.03f) / kWinW[1], (f.winH + 0.03f) / kWinH, 2);
            } else if (f.nest && f.ringFits) putScaled(mil, P.ring, {f.pos.x - c * 0.9f, f.pos.y, f.pos.z - s * 0.9f}, f.yaw, 1.f, 1.f, 6);
            else if (f.nest || f.occupant.valid() || B.defence >= 2) putScaled(mil, P.roofPos, {f.pos.x - c * 0.3f, f.pos.y, f.pos.z - s * 0.3f}, f.yaw, 1.f, 1.f, 6);
            if (f.kind == FiringKind::RoofEdge && B.defence >= 3 && app)   // L3 roof post work light (light only, no lamp mesh)
                g_rooms.lights.push_back({f.pos.x - c * 0.9f, f.pos.y + 1.6f, f.pos.z - s * 0.9f, 6.f, 1.f, 0.78f, 0.5f, 0.7f});   // R18 #20: was 7 m / 2.2
        }
        if (B.role == BuildingRole::None) continue;
        const int r = B.role == BuildingRole::Garrison ? 0 : 1;
        const float yawFront = std::atan2(-B.e2x, -B.e2z);
        // flag: on the roof's front corner (flat roofs) or beside the front door (houses)
        if (B.flatRoof) mil.addProp(P.flag[r], B.toWorld(1.0f, 1.0f, B.roofY), yawFront);
        else mil.addProp(P.flag[r], B.toWorld(-0.8f, -1.2f, B.y0), yawFront);
        // no facade banner: it covered windows (owner). The roof / door flag marks the building.
        int door = -1;
        for (size_t k = 0; k < B.openings.size(); ++k) if (B.openings[k].type == OpeningType::Door) { door = (int)k; break; }
        if (r == 0) {
            if (B.flatRoof) {
                const V3 hatch = B.toWorld(B.stairU, B.stairV, B.roofY);
                mil.addProp(P.ammo, hatch + V3{B.e1x * 1.2f, 0, B.e1z * 1.2f}, yawFront);
                mil.addProp(P.antenna, B.toWorld(B.w - 1.2f, B.d - 1.2f, B.roofY), yawFront);
            } else if (door >= 0) {
                const Opening& o = B.openings[(size_t)door];
                mil.addProp(P.ammo, {o.pos.x + o.nx * 0.8f + B.e1x * 1.6f, o.pos.y, o.pos.z + o.nz * 0.8f + B.e1z * 1.6f}, yawFront);
            }
        } else if (door >= 0) {
            const Opening& o = B.openings[(size_t)door];
            const float yaw = std::atan2(o.nx, o.nz);
            mil.addProp(P.awning, {o.pos.x + o.nx * 2.0f, o.pos.y, o.pos.z + o.nz * 2.0f}, yaw);
            mil.addProp(P.stretcher, {o.pos.x + o.nx * 1.6f + B.e1x * 2.6f, o.pos.y, o.pos.z + o.nz * 1.6f + B.e1z * 2.6f}, yaw + 1.5708f);
            mil.addProp(P.crate, {o.pos.x + o.nx * 1.0f - B.e1x * 2.4f, o.pos.y, o.pos.z + o.nz * 1.0f - B.e1z * 2.4f}, yaw);
            mil.addProp(P.cot, {o.pos.x + o.nx * 3.2f - B.e1x * 1.8f, o.pos.y, o.pos.z + o.nz * 3.2f - B.e1z * 1.8f}, yaw + 1.5708f);
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
bool buildingVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    const std::vector<std::string>& a = L.args;
    BuildingPlay& bp = w.buildings();
    BuildingRegistry& reg = bp.registry();
    GameContext& ctx = w.context();
    const std::string& v = L.verb;
    if (v == "bselect") {
        if (a.size() < 2) { err = "bselect X Z"; return true; }
        bp.selected = reg.at(fa(a, 0), fa(a, 1), 1.0f);
        printBuilding(reg, bp.selected);
        return true;
    }
    if (v == "binfo") { printBuilding(reg, bp.selected); return true; }
    if (v == "blist") {
        const float R = fa(a, 0, 150.f);
        float cx = 0, cz = 0;
        if (AppState* app = w.app()) { cx = app->camera.target().x; cz = app->camera.target().z; }
        std::vector<BuildingId> ids;
        reg.inRect(cx - R, cz - R, cx + R, cz + R, ids);
        int sup = 0, uns = 0;
        for (BuildingId id : ids) {
            const Building& B = *reg.get(id);
            if (!B.prepared) continue;
            const V3 c = B.centre();
            std::printf("  %4u %-11s %2d fl %5.1f x %5.1f at (%7.1f %7.1f) %s%s pos %zu\n", id.v, kindName(B.kind), (int)B.floors, B.w, B.d, c.x, c.z,
                        B.supported ? "supported" : "UNSUPPORTED: ", B.supported ? "" : B.unsupportedWhy, B.firing.size());
            (B.supported ? sup : uns)++;
        }
        std::printf("  buildings near (%.0f %.0f) R %.0f: %d supported, %d unsupported\n", cx, cz, R, sup, uns);
        return true;
    }
    if (v == "bdoor") {
        const Squad* s = squadNo(ctx, (int)fa(a, 0));
        const Building* B = reg.get(bp.selected);
        if (!s || !B) { err = "bdoor N (select a building first)"; return true; }
        const int d = reg.nearestEntrance(bp.selected, B->centre().x, B->centre().z);
        Command c;
        c.type = CommandType::Move;
        c.squads = {s->id};
        c.pos = BuildingPlay::doorExit(*B, d);
        const Opening& o = B->openings[(size_t)std::max(0, d)];
        c.pos.x += o.nx * 2.f; c.pos.z += o.nz * 2.f;   // formation slots in front of the door
        c.facing = std::atan2(-o.nx, -o.nz);
        w.commands().push(c);
        return true;
    }
    if (v == "brole") {
        if (a.empty()) { err = "brole garrison|hospital"; return true; }
        bp.request({BuildingPlay::Act::Role, bp.selected, {}, a[0] == "hospital" ? (int)BuildingRole::Hospital : (int)BuildingRole::Garrison});
        return true;
    }
    if (v == "bgarrison") {
        const Squad* s = squadNo(ctx, (int)fa(a, 0));
        if (!s) { err = "bgarrison N"; return true; }
        bp.request({BuildingPlay::Act::Garrison, bp.selected, s->id, 0});
        return true;
    }
    if (v == "brelease") { bp.request({BuildingPlay::Act::Release, bp.selected, {}, 0}); return true; }
    if (v == "bbarricade") {
        if (a.size() < 2 || barricadeOf(a[1]) == BarricadeType::None) { err = "bbarricade doors|windows planks|plate|sandbags"; return true; }
        bp.request({a[0] == "windows" ? BuildingPlay::Act::BarricadeWindows : BuildingPlay::Act::BarricadeDoors, bp.selected, {}, (int)barricadeOf(a[1])});
        return true;
    }
    if (v == "bnest") { bp.request({BuildingPlay::Act::Nest, bp.selected, {}, 0}); return true; }
    if (v == "bfortify") { bp.request({BuildingPlay::Act::Fortify, bp.selected, {}, !a.empty() && a[0] == "free" ? 1 : 0}); return true; }   // free: TEST HOOK
    if (v == "bcamera") {   // camera on the selected building's front: bcamera DIST [PITCH] [YAWOFF]
        const Building* B = reg.get(bp.selected);
        AppState* app = w.app();
        if (!B || !app) { err = "bcamera DIST (select a building first)"; return true; }
        const V3 c = B->toWorld(B->w * 0.5f, B->d * 0.5f, B->y0);
        const float yaw = std::atan2(-B->e2x, -B->e2z) + fa(a, 2, 0.5f);
        const V3 f = B->toWorld(B->w * 0.5f, 0.f, B->y0);   // the front facade's foot (doors, lower windows)
        app->camera.setImmediate({f.x, B->y0 + fa(a, 3, 2.f), f.z}, yaw, fa(a, 1, 0.75f), fa(a, 0, 50.f));
        (void)c;
        return true;
    }
    if (v == "bdamage") {   // TEST HOOK
        const Building* B = reg.get(bp.selected);
        if (!B) { err = "no building selected"; return true; }
        for (size_t k = 0; k < B->openings.size(); ++k)
            if (B->openings[k].type == OpeningType::Door && !B->openings[k].open()) { reg.damageBarricade(bp.selected, (uint16_t)k, fa(a, 0, 1e9f)); return true; }
        err = "no barricaded door";
        return true;
    }
    if (v == "bcapture") {   // TEST HOOK: the selected building counts as captured (screenshots / fortification tests)
        Building* B = reg.mut(bp.selected);
        if (!B) { err = "no building selected"; return true; }
        B->capture = CaptureState::Captured;
        B->captureProgress = 1.f;
        return true;
    }
    if (v == "bzombies") {   // TEST HOOK: what B3b would report
        const int n = (int)fa(a, 0);
        bp.forceZombiesInside(bp.selected, n);
        return true;
    }
    return false;
}

bool buildingMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) {
    BuildingPlay& bp = w.buildings();
    const BuildingRegistry& reg = bp.registry();
    const GameContext& ctx = w.context();
    const SoldierPool& P = *ctx.soldiers;
    if (m == "buildings") { out = (double)reg.size(); return true; }
    if (m == "buildings_supported") { out = reg.supportedCount(); return true; }
    if (m == "buildings_prepared") { out = 0; for (const Building& B : reg.all()) out += B.prepared ? 1 : 0; return true; }
    if (m == "posted_rounds" || m == "posted_min_y" || m == "posted_roof" || m == "posted_window") {
        out = m == "posted_min_y" ? 1e9 : 0;
        for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
            if (!P.used[i] || P.post[i] != POST_FIRING) continue;
            const Building* B = reg.get(BuildingId{P.building[i]});
            const float fy = B ? P.pos[i].y - B->y0 : 0.f;
            if (m == "posted_rounds") out += P.rounds[i];
            else if (m == "posted_min_y") out = std::min(out, (double)fy);
            else if (B) {
                const bool roof = B->flatRoof && P.pos[i].y >= B->roofY - 0.6f;
                out += (m == "posted_roof") == roof ? 1 : 0;
            }
        }
        if (m == "posted_min_y" && out > 1e8) out = -1;
        return true;
    }
    if (m == "squad_goal") {   // r18 #13: the farthest member from his own move goal (formation slot), m
        if (k >= a.size()) { err = m + " N"; return false; }
        const Squad* s = squadNo(ctx, std::atoi(a[k++].c_str()));
        if (!s) { err = "no squad"; return false; }
        out = 0;
        for (const SoldierId& id : s->members)
            if (P.valid(id) && P.alive(id.index))
                out = std::max(out, (double)std::hypot(P.pos[id.index].x - P.goal[id.index].x, P.pos[id.index].z - P.goal[id.index].z));
        return true;
    }
    if (m == "squad_posted" || m == "squad_inside" || m == "squad_maxhp" || m == "squad_hp") {
        if (k >= a.size()) { err = m + " N"; return false; }
        const Squad* s = squadNo(ctx, std::atoi(a[k++].c_str()));
        if (!s) { err = "no squad"; return false; }
        out = 0;
        for (const SoldierId& id : s->members) {
            if (!P.valid(id) || !P.alive(id.index)) continue;
            const uint32_t i = id.index;
            if (m == "squad_posted") out += P.post[i] == POST_FIRING ? 1 : 0;
            else if (m == "squad_inside") out += P.post[i] == POST_INSIDE ? 1 : 0;
            else if (m == "squad_maxhp") out += P.maxHealth[i];
            else out += P.health[i];
        }
        return true;
    }
    if (m == "fort_inside") { out = bp.fortInside(ctx); return true; }          // r18 #13: soldiers inside a fort piece now
    if (m == "fort_inside_max") { out = bp.fortInsideMax(); return true; }      // ... the most at any tick so far
    if (m == "fort_stuck") { out = bp.fortStuck(ctx); return true; }            // ... on an unwalkable cell next to one
    if (m == "fort_pushed") { out = bp.fortPushed(); return true; }
    if (m == "fort_repaths") { out = bp.fortRepaths(); return true; }
    if (m == "bstat") {
        if (k >= a.size()) { err = "bstat FIELD"; return false; }
        const std::string f = a[k++];
        const BuildingPlay::Stats& s = bp.stats();
        if (f == "captured") out = s.captured; else if (f == "entered") out = s.entered; else if (f == "posted") out = s.posted;
        else if (f == "admitted") out = s.admitted; else if (f == "discharged") out = s.discharged; else if (f == "healed") out = s.healed;
        else if (f == "barricades") out = s.barricades; else if (f == "breached") out = s.breached; else if (f == "nests") out = s.nests;
        else if (f == "released") out = s.released; else if (f == "ammo") out = s.ammoIssued;
        else { err = "unknown bstat " + f; return false; }
        return true;
    }
    if (m == "building") {
        if (k >= a.size()) { err = "building FIELD"; return false; }
        const std::string f = a[k++];
        const Building* B = reg.get(bp.selected);
        if (!B) { err = "no building selected"; return false; }
        out = 0;
        if (f == "capture") out = (double)B->capture;
        else if (f == "progress") out = B->captureProgress;
        else if (f == "blocked") out = bp.captureBlock(bp.selected);   // R18 #12: 0 none, 1 zombies inside, 2 at the entrance
        else if (f == "role") out = (double)B->role;
        else if (f == "garrison") out = (double)B->garrison.size();
        else if (f == "patients") out = (double)B->patients.size();
        else if (f == "capacity") out = B->capacity;   // R18 #14: squads (garrison / hospital)
        else if (f == "squads") out = bp.squadsIn(ctx, bp.selected);
        else if (f == "positions") out = (double)B->firing.size();
        else if (f == "supported") out = B->supported ? 1 : 0;
        else if (f == "floors") out = B->floors;
        else if (f == "inside") out = B->zombiesInside;
        else if (f == "ammo") out = bp.ammoStock(bp.selected);
        else if (f == "posted") { for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) out += P.used[i] && P.post[i] == POST_FIRING && P.building[i] == bp.selected.v ? 1 : 0; }
        else if (f == "barricades") { for (const Opening& o : B->openings) out += o.open() ? 0 : 1; out += B->coverType != BarricadeType::None ? (double)B->covers.size() : 0.0; }
        else if (f == "covers") out = (double)B->covers.size();
        else if (f == "covered") out = B->coverType != BarricadeType::None ? (double)B->covers.size() : 0.0;
        else if (f == "defence") out = B->defence;
        else if (f == "doorart") { for (const Opening& o : B->openings) out += o.type == OpeningType::Door && o.art ? 1 : 0; }
        else if (f == "dooradded") out = B->doorAdded ? 1 : 0;
        else if (f == "facades") {   // facades with at least one window post
            int m = 0;
            for (const FiringPosition& p : B->firing)
                if (p.kind == FiringKind::Window) {
                    const float ox = std::sin(p.yaw), oz = std::cos(p.yaw);
                    const float d[4] = {-(ox * B->e2x + oz * B->e2z), ox * B->e1x + oz * B->e1z, ox * B->e2x + oz * B->e2z, -(ox * B->e1x + oz * B->e1z)};
                    int sd = 0;
                    for (int q = 1; q < 4; ++q) if (d[q] > d[sd]) sd = q;
                    m |= 1 << sd;
                }
            out = (double)((m & 1) + ((m >> 1) & 1) + ((m >> 2) & 1) + ((m >> 3) & 1));
        }
        else if (f == "cover_on_firing") {   // covers overlapping a firing window (must be 0)
            for (const WindowCover& c : B->covers)
                for (const FiringPosition& p : B->firing) {
                    if (p.kind != FiringKind::Window) continue;
                    const float ox = std::sin(p.yaw), oz = std::cos(p.yaw);
                    if (ox * c.nx + oz * c.nz < 0.9f) continue;
                    const float tx = c.nz, tz = -c.nx;
                    const float ds = (p.win.x - c.c.x) * tx + (p.win.z - c.c.z) * tz, dn = (p.win.x - c.c.x) * c.nx + (p.win.z - c.c.z) * c.nz;
                    const bool yOv = p.win.y < c.c.y + c.h && p.win.y + p.winH > c.c.y;
                    if (std::fabs(dn) < 0.5f && std::fabs(ds) < p.winHalfW + c.halfW - 0.02f && yOv) out += 1;
                }
        }
        else if (f == "cover_low") {   // covers above the first floor (must be 0)
            for (const WindowCover& c : B->covers) out += c.floor > 1 ? 1 : 0;
        }
        else if (f == "nests") { for (const FiringPosition& p : B->firing) out += p.nest ? 1 : 0; }
        else if (f == "fortpieces") out = (double)B->fortPieces.size();
        else if (f == "fortpending") out = B->fortLevel < B->defence ? 1 : 0;
        else if (f == "fortlane") out = bp.fortLane(ctx, *B) ? 1 : 0;   // kept door reachable from outside the position (NavGrid)
        else if (f == "fortpockets") out = bp.fortPockets(ctx, *B);   // r18 #13: walkable cells beside pieces cut off the way in
        else if (f == "doors" || f == "windows") { for (const Opening& o : B->openings) out += o.type == (f == "doors" ? OpeningType::Door : OpeningType::Window) ? 1 : 0; }
        else if (f == "roofpos") { for (const FiringPosition& p : B->firing) out += p.kind == FiringKind::RoofEdge ? 1 : 0; }
        else { err = "unknown building field " + f; return false; }
        return true;
    }
    return false;
}

} // namespace ttz::game
