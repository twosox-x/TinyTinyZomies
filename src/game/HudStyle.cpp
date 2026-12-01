// HUD v2 "Counters" style. See HudStyle.h.
#include "game/HudStyle.h"
#include "core/Vfs.h"

#include "game/UiActions.h"

#include "imgui.h"
#include <SDL3/SDL.h>
#include "stb_image.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>

namespace ttz::game {
constexpr float kPi = 3.14159265f;

namespace {
ImFont* gFont = nullptr;
ImFont* gBold = nullptr;
ImFontAtlas* gAtlas = nullptr;
ImFontAtlasRectId gLogo = ImFontAtlasRectId_Invalid;
float gLogoAspect = 0.36f;
std::unordered_map<std::string, ImFontAtlasRectId> gIcons;
// visible pixels of each icon (alpha > 24), fractions of its cell: x0 y0 x1 y1. icon() draws this box with its optical
// centre on the point it is given and scaled to a common size, so every glyph sits optically centred whatever its padding in the cell
struct IcBox { float x0 = 0, y0 = 0, x1 = 1, y1 = 1, ox = 0.5f, oy = 0.5f; };   // ox, oy: optical centre
std::unordered_map<std::string, IcBox> gBoxes;
constexpr float kIconFit = 0.86f;   // the visible glyph's longer side = 86 % of the size asked for
float gDt = 0.016f, gTime = 0.f;
struct Tw { float v = 0; float kickT = -100.f; };
std::unordered_map<ImGuiID, Tw> gTw;
} // namespace

// same lookup as the rest of the game (App.cpp dataPath): cwd, next to the executable (build/assets), then the source tree
std::string uiPath(const char* rel) {
    SDL_PathInfo info;
    if (SDL_GetPathInfo(rel, &info)) return rel;
    const char* base = SDL_GetBasePath();
    std::string p = std::string(base ? base : "") + rel;
    if (SDL_GetPathInfo(p.c_str(), &info)) return p;
#ifdef TTZ_SOURCE_DIR
    std::string q = std::string(TTZ_SOURCE_DIR) + "/" + rel;
    if (SDL_GetPathInfo(q.c_str(), &info)) return q;
#endif
    return rel;
}

void hudStyleLoad(ImFontAtlas* atlas) {
    gAtlas = atlas;
    const std::string fMed = uiPath("assets/ui/Archivo-SemiCondensed-Medium.ttf"), fBold = uiPath("assets/ui/Archivo-SemiCondensed-Bold.ttf");
    const std::string pIdx = uiPath("assets/ui/icons.txt"), pPng = uiPath("assets/ui/icons.png");
    ImFontConfig fc; fc.OversampleH = 2;
    auto font = [&](const std::string& path) -> ImFont* {   // via the VFS (public builds: the sealed pack); the atlas owns the copy
        std::vector<uint8_t> b;
        if (!vfs::read(path, b) || b.empty()) return nullptr;
        void* m = IM_ALLOC(b.size()); std::memcpy(m, b.data(), b.size());
        return atlas->AddFontFromMemoryTTF(m, (int)b.size(), 15.f, &fc);
    };
    if ((gFont = font(fMed)) == nullptr) std::fprintf(stderr, "hud: WARNING font not found (%s): default HUD font\n", fMed.c_str());
    gBold = font(fBold);
    // icon atlas: white silhouettes, CELL px cells, names in icons.txt
    std::string idxText;
    std::vector<uint8_t> pngBytes;
    const bool haveIdx = vfs::readText(pIdx, idxText) && vfs::read(pPng, pngBytes);
    std::istringstream idx(idxText);
    int w = 0, h = 0, n = 0;
    unsigned char* px = haveIdx ? stbi_load_from_memory(pngBytes.data(), (int)pngBytes.size(), &w, &h, &n, 4) : nullptr;
    if (!px) { std::fprintf(stderr, "hud: WARNING icon atlas not found (%s): drawn fallback icons\n", pPng.c_str()); return; }
    int cell = 96, cols = 16;
    std::string line;
    while (std::getline(idx, line)) {
        if (line.rfind("# cell", 0) == 0) { std::sscanf(line.c_str(), "# cell %d cols %d", &cell, &cols); continue; }
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line); int i; std::string name; ls >> i >> name;
        if (name.empty()) continue;
        ImFontAtlasRect r;
        const ImFontAtlasRectId id = atlas->AddCustomRect(cell, cell, &r);
        if (id == ImFontAtlasRectId_Invalid) continue;
        ImTextureData* tex = atlas->TexData;
        const int sx = (i % cols) * cell, sy = (i / cols) * cell;
        {   // visible bounds
            int bx0 = cell, by0 = cell, bx1 = -1, by1 = -1;
            double m = 0, mx = 0, my = 0;   // alpha-weighted centre of mass
            for (int y = 0; y < cell; ++y)
                for (int x = 0; x < cell; ++x) {
                    const int al = px[((sy + y) * w + (sx + x)) * 4 + 3];
                    if (al > 24) { bx0 = std::min(bx0, x); by0 = std::min(by0, y); bx1 = std::max(bx1, x); by1 = std::max(by1, y); }
                    m += al; mx += al * (x + 0.5); my += al * (y + 0.5);
                }
            IcBox b;
            if (bx1 >= bx0) {
                b.x0 = (float)bx0 / cell; b.y0 = (float)by0 / cell; b.x1 = (float)(bx1 + 1) / cell; b.y1 = (float)(by1 + 1) / cell;
                // optical centre: halfway between the bounds' centre and the centre of mass (a diagonal rifle's heavy
                // stock would otherwise read as sitting low-left), kept inside the middle of the bounds
                const float cx = m > 0 ? (float)(mx / m) / cell : 0.5f * (b.x0 + b.x1), cy = m > 0 ? (float)(my / m) / cell : 0.5f * (b.y0 + b.y1);
                b.ox = 0.5f * (0.5f * (b.x0 + b.x1) + cx);
                b.oy = 0.5f * (0.5f * (b.y0 + b.y1) + cy);
            }
            gBoxes[name] = b;
        }
        for (int y = 0; y < cell; ++y)
            for (int x = 0; x < cell; ++x) {
                const unsigned char* s = px + ((sy + y) * w + (sx + x)) * 4;
                unsigned char* d = (unsigned char*)tex->GetPixelsAt(r.x + x, r.y + y);
                if (tex->BytesPerPixel == 4) { d[0] = 255; d[1] = 255; d[2] = 255; d[3] = s[3]; }
                else d[0] = s[3];
            }
        gIcons[name] = id;
    }
    stbi_image_free(px);
    {   // the game logo (assets/ui/logo.png, owner pixel art): RGBA into the atlas, 2x nearest so it stays crisp
        int lw = 0, lh = 0, ln = 0;
        std::vector<uint8_t> lb;
        unsigned char* lp = vfs::read(uiPath("assets/ui/logo.png"), lb) ? stbi_load_from_memory(lb.data(), (int)lb.size(), &lw, &lh, &ln, 4) : nullptr;
        if (lp && atlas->TexData && atlas->TexData->BytesPerPixel == 4) {
            const int k = 2;
            ImFontAtlasRect r;
            const ImFontAtlasRectId id = atlas->AddCustomRect(lw * k, lh * k, &r);
            if (id != ImFontAtlasRectId_Invalid) {
                for (int y = 0; y < lh * k; ++y)
                    for (int x = 0; x < lw * k; ++x) {
                        const unsigned char* s = lp + ((y / k) * lw + (x / k)) * 4;
                        unsigned char* d = (unsigned char*)atlas->TexData->GetPixelsAt(r.x + x, r.y + y);
                        d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3];
                    }
                gLogo = id; gLogoAspect = (float)lh / (float)lw;
            }
        } else std::fprintf(stderr, "hud: WARNING logo not loaded (assets/ui/logo.png)\n");
        if (lp) stbi_image_free(lp);
    }
}
ImFont* hudFont() { return gFont; }
ImFont* hudFontBold() { return gBold; }

namespace hs {
const ImU32 kTok = IM_COL32(26, 29, 23, 235), kTokHi = IM_COL32(37, 42, 32, 240), kBone = IM_COL32(241, 234, 216, 255),
            kDim = IM_COL32(168, 162, 141, 255), kMute = IM_COL32(109, 106, 93, 255), kGold = IM_COL32(244, 183, 64, 255),
            kWarn = IM_COL32(246, 166, 35, 255), kToxic = IM_COL32(200, 232, 62, 255), kInfo = IM_COL32(124, 198, 226, 255), kInk = IM_COL32(21, 23, 15, 255),
            kShadow = IM_COL32(0, 0, 0, 190);
// status colours: switchable for colour-blind players (Settings, saved as "colourBlind"): Okabe-Ito sky blue / vermillion
ImU32 kOk = IM_COL32(143, 212, 106, 255), kBad = IM_COL32(255, 91, 71, 255);
static bool gColourBlind = false;
void setColourBlind(bool on) {
    gColourBlind = on;
    kOk = on ? IM_COL32(86, 180, 233, 255) : IM_COL32(143, 212, 106, 255);
    kBad = on ? IM_COL32(213, 94, 0, 255) : IM_COL32(255, 91, 71, 255);
}
bool colourBlind() { return gColourBlind; }

float fontPx(float pt, float S) {
    const ImGuiStyle& st = ImGui::GetStyle();
    return pt * S / std::max(0.01f, st.FontScaleMain * st.FontScaleDpi);
}
bool atlasReady() { return !gIcons.empty(); }
float logo(ImDrawList* dl, ImVec2 p0, float width) {   // returns the drawn height (0: no logo, callers draw text)
    if (!gAtlas || gLogo == ImFontAtlasRectId_Invalid) return 0.f;
    ImFontAtlasRect r;
    if (!gAtlas->GetCustomRect(gLogo, &r)) return 0.f;
    const float h = width * gLogoAspect;
    dl->AddImage(gAtlas->TexRef, p0, ImVec2(p0.x + width, p0.y + h), r.uv0, r.uv1, IM_COL32_WHITE);
    return h;
}
bool icon(ImDrawList* dl, const char* name, ImVec2 c, float size, ImU32 col, bool shadow) {
    if (!gAtlas || !name) return false;
    auto it = gIcons.find(name);
    if (it == gIcons.end()) return false;
    ImFontAtlasRect r;
    if (!gAtlas->GetCustomRect(it->second, &r)) return false;
    const IcBox& b = gBoxes[name];
    const float bw = b.x1 - b.x0, bh = b.y1 - b.y0, k = size * kIconFit / std::max(0.01f, std::max(bw, bh));
    const ImVec2 p0(c.x - (b.ox - b.x0) * k, c.y - (b.oy - b.y0) * k), p1(p0.x + bw * k, p0.y + bh * k);   // optical centre on c
    const ImVec2 u0(r.uv0.x + (r.uv1.x - r.uv0.x) * b.x0, r.uv0.y + (r.uv1.y - r.uv0.y) * b.y0);
    const ImVec2 u1(r.uv0.x + (r.uv1.x - r.uv0.x) * b.x1, r.uv0.y + (r.uv1.y - r.uv0.y) * b.y1);
    dl->PushTexture(gAtlas->TexRef);
    if (shadow) {
        const ImU32 sc = IM_COL32(0, 0, 0, (int)(((col >> 24) & 0xFF) * 0.75f));
        dl->AddImage(gAtlas->TexRef, ImVec2(p0.x + 1, p0.y + 1), ImVec2(p1.x + 1, p1.y + 1), u0, u1, sc);
    }
    dl->AddImage(gAtlas->TexRef, p0, p1, u0, u1, col);
    {   // automated check (owner R18 "icons not centred"): the drawn glyph's centre must be the point asked for
        const float ex = std::fabs(p0.x + (b.ox - b.x0) * k - c.x), ey = std::fabs(p0.y + (b.oy - b.y0) * k - c.y);
        static int warned = 0;
        if ((ex > 0.5f || ey > 0.5f) && warned++ < 5) std::fprintf(stderr, "hud: WARNING icon %s off centre by %.2f, %.2f px\n", name, ex, ey);
    }
    dl->PopTexture();
    return true;
}

const char* iconName(UiIcon i) {
    switch (i) {
    case UiIcon::Rifle: return "rifle";            case UiIcon::MachineGun: return "mg";
    case UiIcon::Sniper: return "sniper";          case UiIcon::Flamethrower: return "flame";
    case UiIcon::Engineer: return "engineer";      case UiIcon::Container: return "container";
    case UiIcon::Airdrop: return "airdrop";        case UiIcon::Wall: return "wall";
    case UiIcon::WallTall: return "wallTall";      case UiIcon::Gate: return "gate";
    case UiIcon::ClearCar: return "disassemble";   case UiIcon::Tower: return "tower";
    case UiIcon::Light: return "light";            case UiIcon::Generator: return "generator";
    case UiIcon::Fuel: return "fuel";              case UiIcon::Crate: return "crate";
    case UiIcon::Barricade: return "barricade";    case UiIcon::Garrison: return "garrison";
    case UiIcon::Hospital: return "hospital";      case UiIcon::Vehicle: return "vehicle";
    case UiIcon::Siphon: return "siphon";          case UiIcon::Disassemble: return "disassemble";
    case UiIcon::Dismantle: return "wrench";
    case UiIcon::Bombard: return "bombRun";   // R20
    case UiIcon::FireBomb: return "fireZone";   // R19 #6
    case UiIcon::Halt: return "halt";              case UiIcon::Run: return "run";
    case UiIcon::Walk: return "walk";              case UiIcon::Burn: return "burn";
    case UiIcon::Build: return "build";            case UiIcon::Undo: return "undo";
    case UiIcon::ShootCar: return "target";        case UiIcon::TakeFuel: return "fuel";
    default: return nullptr;
    }
}

// rings and tokens draw with the pane's clip rect widened by this margin (ring stroke + glow + hover lift): a panel
// edge never cuts a ring (owner R16 "circles are cropped"); anything still outside is reported once by checkUnclipped
static float clipMargin(float S) { return 12.f * S; }
static void checkUnclipped(const ImVec4& cr, float m, ImVec2 p0, ImVec2 p1, const char* what) {
    static int warned = 0;
    if (ImGui::IsWindowAppearing()) return;   // an auto-sized window's first frame (not placed / sized yet): not a real clip
    if (warned < 8 && (p0.x < cr.x - m || p0.y < cr.y - m || p1.x > cr.z + m || p1.y > cr.w + m)) {
        ++warned; std::fprintf(stderr, "hud: WARNING %s clipped at (%.0f, %.0f)-(%.0f, %.0f)\n", what, p0.x, p0.y, p1.x, p1.y);
    }
}
void ring(ImDrawList* dl, ImVec2 c, float r, float thick, float frac, ImU32 col) {
    const ImVec4 cr = dl->_ClipRectStack.Size ? dl->_ClipRectStack.back() : ImVec4(-1e9f, -1e9f, 1e9f, 1e9f);
    const float m = std::max(thick + 2.f, 12.f);
    dl->PushClipRect(ImVec2(cr.x - m, cr.y - m), ImVec2(cr.z + m, cr.w + m), false);
    checkUnclipped(cr, m, ImVec2(c.x - r - thick, c.y - r - thick), ImVec2(c.x + r + thick, c.y + r + thick), "ring");
    struct Pop { ImDrawList* d; ~Pop() { d->PopClipRect(); } } pop{dl};
    dl->AddCircle(c, r, IM_COL32(0, 0, 0, 150), 40, thick);
    frac = std::clamp(frac, 0.f, 1.f);
    if (frac <= 0.f) return;
    const float a0 = -kPi * 0.5f;
    dl->PathArcTo(c, r, a0, a0 + frac * 2.f * kPi, 40);
    dl->PathStroke(col, 0, thick);
}

void textShadow(ImDrawList* dl, ImFont* f, float px, ImVec2 p, ImU32 col, const char* t) {
    const ImU32 sc = IM_COL32(0, 0, 0, (int)(((col >> 24) & 0xFF) * 0.85f));
    dl->AddText(f, px, ImVec2(p.x, p.y + 1), sc, t);
    dl->AddText(f, px, ImVec2(p.x + 1, p.y + 1), IM_COL32(0, 0, 0, (int)(((col >> 24) & 0xFF) * 0.45f)), t);
    dl->AddText(f, px, p, col, t);
}

void token(ImDrawList* dl, ImVec2 c, const Tok& t, const char* iconN, float S) {
    const float pop = springPop(t.pop);
    const float sz = t.size * S * (1.f - 0.12f * t.press) * pop;
    c.y += (-2.f * t.lift + 1.f * t.press) * S;
    c.x += shakeX(t.shake) * S;
    const float h = sz * 0.5f, rnd = t.round ? h : 4.f * S;
    const ImVec2 a(c.x - h, c.y - h), b(c.x + h, c.y + h);
    const ImVec4 cr0 = dl->_ClipRectStack.Size ? dl->_ClipRectStack.back() : ImVec4(-1e9f, -1e9f, 1e9f, 1e9f);
    const float mTok = clipMargin(S);
    dl->PushClipRect(ImVec2(cr0.x - mTok, cr0.y - mTok), ImVec2(cr0.z + mTok, cr0.w + mTok), false);
    checkUnclipped(cr0, mTok, ImVec2(a.x - 6 * S, a.y - 6 * S), ImVec2(b.x + 6 * S, b.y + 6 * S), "token");
    ImU32 face = t.on ? kGold : (t.lift > 0.5f && !t.off ? kTokHi : kTok);
    // drop shadow, face, top highlight, bottom bevel
    dl->AddRectFilled(ImVec2(a.x, a.y + 2 * S + 2 * S * t.lift), ImVec2(b.x, b.y + 2 * S + 2 * S * t.lift), IM_COL32(0, 0, 0, 110), rnd);
    dl->AddRectFilled(a, b, face, rnd);
    if (!t.round) {
        dl->AddLine(ImVec2(a.x + rnd, a.y + 1), ImVec2(b.x - rnd, a.y + 1), IM_COL32(255, 255, 255, 24), 1.f);
        dl->AddLine(ImVec2(a.x + rnd, b.y - 1), ImVec2(b.x - rnd, b.y - 1), IM_COL32(0, 0, 0, 110), 2.f);
    }
    if (t.on) dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1), IM_COL32(244, 183, 64, (int)(70 + 50 * std::sin(gTime * 2.6f))), rnd, 0, 3.f * S);
    if (t.ring >= 0.f) ring(dl, c, h + 2.f * S, (t.size < 36 ? 2.f : 3.f) * S, t.ring, t.ringCol ? t.ringCol : (t.ring > 0.6f ? kOk : t.ring > 0.3f ? kWarn : kBad));
    const ImU32 ic = t.on ? kInk : t.off ? kMute : kBone;
    const bool keyed = t.key && *t.key;
    const bool small = t.size < 34.f;
    // the glyph is centred on the token (owner R18: never nudged); keyed tokens: a touch smaller so the corner badge stays clear
    const float iconF = keyed ? (small ? 0.5f : 0.58f) : 0.62f;
    const ImVec2 ic0 = c;
    if (iconN && !icon(dl, iconN, ic0, sz * iconF, ic)) {   // atlas missing: a drawn diamond instead of an empty face
        const float r = sz * 0.2f;
        dl->AddQuadFilled(ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y), ic);
    }
    if (t.off) dl->AddLine(ImVec2(c.x - h * 0.55f, c.y + h * 0.45f), ImVec2(c.x + h * 0.55f, c.y - h * 0.45f), kBad, 2.f * S);
    ImFont* f = gBold ? gBold : ImGui::GetFont();
    // corner badges sit half outside the token with their own dark rim; the clip rect is widened for them so a pane
    // edge never cuts a badge (owner R16: clipped "H" / squad number), and any badge still clipped is reported once
    const ImVec4 cr = cr0;
    const float m = mTok;
    dl->PushClipRect(ImVec2(cr.x - m, cr.y - m), ImVec2(cr.z + m, cr.w + m), false);
    auto checkClip = [&](ImVec2 p0, ImVec2 p1, const char* what) {
        static int warned = 0;
        if (!ImGui::IsWindowAppearing() && warned < 8 && (p0.x < cr.x - m || p0.y < cr.y - m || p1.x > cr.z + m || p1.y > cr.w + m)) {
            ++warned; std::fprintf(stderr, "hud: WARNING %s badge clipped at (%.0f, %.0f)\n", what, p0.x, p0.y);
        }
    };
    if (t.key && *t.key) {   // key badge fully INSIDE the top-left corner (the glyph stays centred, a touch smaller)
        const float px = 9.5f * S; const ImVec2 ts = f->CalcTextSizeA(px, FLT_MAX, 0, t.key);
        const float kw = std::max(12 * S, ts.x + 5 * S), kh = 12 * S, in = t.round ? h * 0.22f : 2 * S;
        const ImVec2 ka(a.x + in, a.y + in), kb(ka.x + kw, ka.y + kh);
        dl->AddRectFilled(ImVec2(ka.x - 1, ka.y - 1), ImVec2(kb.x + 1, kb.y + 1), IM_COL32(0, 0, 0, 170), 3 * S);
        dl->AddRectFilled(ka, kb, t.off ? kMute : kBone, 2 * S);
        dl->AddText(f, px, ImVec2((ka.x + kb.x - ts.x) * 0.5f, (ka.y + kb.y - ts.y) * 0.5f), kInk, t.key);
        checkClip(ka, kb, "key");
    }
    if (t.num && *t.num) {
        const float px = 10.f * S; const ImVec2 ts = f->CalcTextSizeA(px, FLT_MAX, 0, t.num);
        const float nw = ts.x + 6 * S, nh = 13 * S;
        const ImVec2 nb(b.x + nw * 0.35f, b.y + nh * 0.35f), na(nb.x - nw, nb.y - nh);
        dl->AddRectFilled(ImVec2(na.x - 1, na.y - 1), ImVec2(nb.x + 1, nb.y + 1), IM_COL32(0, 0, 0, 160), 3 * S);
        dl->AddRectFilled(na, nb, IM_COL32(12, 13, 10, 255), 2 * S);
        dl->AddText(f, px, ImVec2(na.x + 3 * S, (na.y + nb.y - ts.y) * 0.5f), kBone, t.num);
        checkClip(na, nb, "number");
    }
    dl->PopClipRect();   // badge widen
    dl->PopClipRect();   // token widen
}

void frame(float dt) { gDt = std::clamp(dt, 0.f, 0.1f); gTime += gDt; }
float tween(ImGuiID id, float target, float rate) {
    Tw& t = gTw[id];
    t.v += (target - t.v) * std::min(1.f, gDt * rate);
    return t.v;
}
void kick(ImGuiID id) { gTw[id ^ 0x9E3779B9u].kickT = gTime; }
float pulse(ImGuiID id, float seconds) {
    auto it = gTw.find(id ^ 0x9E3779B9u);
    if (it == gTw.end()) return 0.f;
    const float e = (gTime - it->second.kickT) / seconds;
    return e < 0.f || e > 1.f ? 0.f : 1.f - e;
}
float springPop(float p) {   // p: 1 -> 0 over the pulse; overshoot then settle
    if (p <= 0.f) return 1.f;
    const float t = 1.f - p;
    return 1.f + 0.22f * std::sin(t * kPi) * (1.f - t) * 1.6f;
}
float shakeX(float p) { return p <= 0.f ? 0.f : std::sin((1.f - p) * 30.f) * 4.f * p; }
} // namespace hs

} // namespace ttz::game
