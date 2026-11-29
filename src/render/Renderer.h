#pragma once
// Scene renderer: GPU-instanced zombies and corpses (one indirect draw each, instance data read
// straight from the simulation buffers), instanced boxes for the sandbox, a ground pass with debug
// overlays, MSAA offscreen target -> resolve -> blit to the swapchain. ImGui is drawn by the app.
#include "assets/Model.h"
#include "gpu/GpuContext.h"
#include "render/Camera.h"
#include "render/CharacterRenderer.h"
#include "render/ShadowPass.h"
#include "render/TimeOfDay.h"
#include "sim/CrowdSim.h"
#include "sim/GpuTypes.h"
#include "sim/Sandbox.h"

#include <functional>
#include <string>
#include <vector>

namespace ttz {

constexpr int kMaxLights = 24;
constexpr int kMaxBlasts = 8;

struct FrameUniforms {   // std140, matches shaders/include/frame.glsl
    float viewProj[16];
    Vec4 camPos, sunDir, sunColor, skyColor, groundColor, fogColor, gridP;
    UVec4 gridDim;
    Vec4 modelP;
    Vec4 goals[4];
    Vec4 blasts[kMaxBlasts];
    Vec4 lightPos[kMaxLights];
    Vec4 lightCol[kMaxLights];
    Vec4 blastsP[kMaxBlasts];   // x effect scale
    Vec4 todP;                  // x night 0..1, y fire-light gain, z moon key light, w hours
    float shadowVP[16];         // world -> shadow map clip
    Vec4 shadowP;               // x on, y m / texel, z depth bias, w uv / texel
    Vec4 dofP;                  // x in-focus band (|d - focus| / d below it is sharp; zoom-adaptive DOF), y screen tilt-shift
                                // strength, z tilt-shift sharp half-height (NDC), w unused
    float shadowVP2[16];        // second shadow map layer (the next sun key, cross-faded; Renderer::shadowView)
    Vec4 shadowP2;              // x weight of shadowVP2, y layer of shadowVP, z layer of shadowVP2
    Vec4 mapP;                  // map edge fade (lighting.glsl finish): xz rect x0, z0, x1, z1 of the baked map; all 0 = off
    Vec4 cloudP;                // voxel cloud shadows (lighting.glsl cloudShadow): x strength (0 = off), y cell m, z coverage, w deck height m
    Vec4 cloudW;                // xy drift offset (m)
};

// Voxel explosion / fire volumes (shaders/include/fx_volume.glsl): pushed to vertex and fragment uniform slot 1.
constexpr int kMaxFxVolumes = 48;   // == MAX_FX_VOLUMES (shaders/include/fx_volume.glsl)
struct FxVolumeUniforms {   // std140
    Vec4 a[kMaxFxVolumes];  // xyz origin, w age (s)
    Vec4 b[kMaxFxVolumes];  // x scale (blast) / footprint length (wreck), y kind (0 blast, 1 wreck), z seed, w strength
    Vec4 c[kMaxFxVolumes];  // x voxel LOD bias, y max DDA steps
    UVec4 count;            // x volumes, y pass, z float bits: min voxel metres per metre of distance
};

struct RenderSettings {
    uint32_t debugFlags = 0;      // DBG_* bits (see frame.glsl)
    bool drawZombies = true, drawCorpses = true, drawBoxes = true, drawGround = true;
    // time of day (TimeOfDay.h): sun / moon, ambient, fog and exposure per hour; the app advances the clock
    TimeOfDaySettings tod;
    // light atmospheric fog from fogStart x camera distance on, exposure (x the time of day's) before the highlight roll-off
    float fogDensity = 0.0011f;
    float fogStart = 0.75f;          // x camera (pivot) distance: the area around the pivot stays clear
    float exposure = 1.0f;
    // miniature look: thin-lens depth of field focused on the RTS camera pivot (macro-lens shallow focus with bokeh
    // discs, see Renderer::postProcess / shaders/post_dof_*.frag), plus a small saturation / contrast boost
    bool tiltShift = true;           // miniature depth of field on / off (name kept for the lab's "+notilt")
    float dofStrength = 1.0f;        // 0..1 blend of the bokeh layers
    // [UI GFX HOOK] DOF cost (the look stays on every preset): 2 = half-res layers, 49-tap gather (High / Ultra);
    // 1 = half-res, 25-tap gather (Medium: ~half the gather + fill cost); 0 = quarter-res layers, 25-tap gather
    // (Low: ~1/8 of the gather cost). The blur radius, focus and composite are the same at every level.
    int dofQuality = 2;
    float dofAperture = 0.836f;       // CoC = aperture * (d - focus) / d, in units of the max blur radius (thin lens)
    float dofFocusOffset = 0.0f;     // focus distance = pivot distance * (1 + offset)
    float dofMaxBlur = 0.015f;       // max CoC radius, fraction of the screen height
    float dofHighlightGain = 2.062f;  // extra brightness of highlights in the blur (bokeh discs of lamps / windows / fire)
    float dofHighlightThreshold = 0.564f;  // display luma where the highlight boost starts
    float dofHexAperture = 0.0f;     // 0 = round bokeh, 1 = hexagonal (six aperture blades)
    bool dofDebug = false;           // show the CoC (red near, blue far)
    // zoom-adaptive DOF (RenderSettings::dofAt): the values above apply up to dofZoomNear (camera pivot distance, m);
    // towards dofZoomFar the aperture / max blur move to the *Far fractions, a small in-focus band opens (|d - focus| / d
    // below dofFarBand stays sharp) and a screen-space tilt-shift ramps in (dofFarTilt: CoC floor towards the top and
    // bottom of the frame beyond dofTiltSharp of the half height), so the zoomed-out city keeps a clear miniature look
    // (blurred top / bottom bands, shallow focus) while the centre stays readable. Smoothstep in between.
    bool dofZoomAdapt = true;
    float dofZoomNear = 70.f, dofZoomFar = 300.f;
    float dofFarAperture = 1.0f;     // x dofAperture at dofZoomFar
    float dofFarMaxBlur = 0.85f;     // x dofMaxBlur at dofZoomFar
    float dofFarBand = 0.04f;        // in-focus band at dofZoomFar (0 at dofZoomNear)
    float dofFarTilt = 0.8f;         // tilt-shift CoC at the frame's top / bottom edge at dofZoomFar (0 at dofZoomNear)
    float dofTiltSharp = 0.28f;      // tilt-shift: sharp centre band, fraction of the half height (NDC)
    // auto focus: the focus distance follows the scene under the screen centre (median of 5 rays marched through the
    // rendered frame's centre window read back a few frames late, else the city height grid; log-smoothed over dofFocusTime s), so a rooftop squad at the centre is sharp; off = pivot
    bool dofAutoFocus = true;
    float dofFocusTime = 0.1f;      // log-distance time constant (s): ~90 % of a refocus in 0.23 s
    struct DofAt { float aperture, maxBlur, band, tilt; };
    DofAt dofAt(float camDist) const {
        if (!dofZoomAdapt || dofZoomFar <= dofZoomNear) return {dofAperture, dofMaxBlur, 0.f, 0.f};
        float t = (camDist - dofZoomNear) / (dofZoomFar - dofZoomNear);
        t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
        t = t * t * (3.f - 2.f * t);
        return {dofAperture * (1.f + (dofFarAperture - 1.f) * t), dofMaxBlur * (1.f + (dofFarMaxBlur - 1.f) * t), dofFarBand * t,
                dofFarTilt * t};
    }
    float saturation = 1.18f, contrast = 1.06f, vignette = 0.12f;
    int characterModel = 1;          // 0 = phase-1 placeholder mesh, 1 = approved modular characters
    CharacterSettings chars;
    bool studioLighting = false;     // neutral sage studio (Zombie Lab comparison), no fog
    // map outskirts: everything fades into the dark past the edges of this xz rect (x0, z0, x1, z1; the baked city's
    // bounds, set by the app in city mode), see lighting.glsl finish(). x1 <= x0: off
    float mapRect[4] = {0.f, 0.f, 0.f, 0.f};
    bool shadows = true;             // key-light (sun / moon) shadows
    // shadow map (shaders/include/shadow.glsl): one depth map per frame from the key light, fitted to the visible
    // ground (within shadowRange of the pivot), texel-snapped; off = the legacy fixed-direction moon height field
    bool shadowMap = true;
    int shadowMapSize = 2048;        // texels per side (1024 / 2048 / 4096)
    // [UI GFX HOOK] Settings > Graphics Low (B's GPU survey): one layer (no cross-fade between sun keys) re-rendered every
    // shadowEvery frames (the last map is reused in between; its fit lags the camera by at most that many frames)
    bool shadowSingle = false;
    int shadowEvery = 1;
    float shadowRange = 170.f;       // max distance (m) from the pivot the map covers
    float shadowSoftness = 1.0f;     // PCF tap spacing in texels
    // voxel cloud shadows (lighting.glsl cloudShadow): sparse blocky clouds on a coarse grid drifting with the wind dim
    // the sun term only (ambient untouched); fade out with the sun's elevation, off by night (moon key light)
    bool clouds = true;
    float cloudStrength = 0.7f;      // sun dimmed by this under a cloud core (the stepped fringe: ~75 % of it)
    float cloudCell = 0.1f;          // m: cloud shadow voxel (the city bake voxel)
    float cloudCoverage = 0.3f;      // fraction of the map in cloud shadow
    float cloudSpeed = 0.8f;         // wind, m/s (render time: also drifts while the clock is paused)
    float cloudWindDeg = 35.f;       // wind heading (deg from +x towards +z)
    float cloudHeight = 220.f;       // deck height (m): shadows are projected along the sun
    bool drawParticles = true;       // blood, fire, smoke, debris
    // performance (debug panel "Performance" / --perf-off, see docs/OPTIMIZATION.md): attribute and cap explosion cost
    bool drawFxVolumes = true;       // voxel fireballs / smoke / wreck fires
    bool fxHalfRes = true;           // fx volumes ray-marched at 1 / fxResDiv resolution, composited with exact voxel edges
    int fxResDiv = 2;                // 2 = half, 4 = quarter resolution
    bool gasHalfRes = true;          // corpse gas voxel fog ray-marched at half resolution (offscreen), composited into
                                     // the scene pass with exact full-res occlusion (CorpseGasRender); off = full res
    float fxVoxelPx = 1.5f;          // min low-res pixels per voxel (voxel LOD 0.25 / 0.5 / 1 m by distance)
    float fxBudget = 0.6f;           // fx screen coverage (sum of volume areas / screen) at full quality; the farther
                                     // volumes beyond it go one voxel LOD coarser with fewer steps
    bool fireLights = true;          // burning-wreck point lights + explosion flash / fire lights
    int maxFireLights = 8;           // fire point lights per frame (clustered, off-screen culled)
    float renderScale = 1.0f;        // 3D resolution x the window's pixels (HiDPI: 0.5-0.75 cuts the fill cost 2-4x)
    bool perfLegacy = false;         // A/B: the explosion rendering before the budget work (full-res fx, fixed voxel LOD,
                                     // no budget / merging, 16 unculled fire lights, body parts cast shadows)
};

class Renderer {
public:
    bool init(GpuContext& gpu, const Model& zombie, const Sandbox& sb, const SimParams& p, SDL_GPUTextureFormat swapchainFormat);
    void shutdown();
    void setSandbox(const Sandbox& sb);
    // Baked city: moon-shadow height field computed from the city height grid (CityWorld), street-lamp lights,
    // and the tile renderer drawn inside the scene pass.
    void setShadowField(const std::vector<float>& field);
    void setLights(const std::vector<PointLight>& lights);   // + every extension's lights callback (below)
    // Moving simulation window (city): grid origin of the gore / shadow fields and the moon-shadow buffer to use
    // (owned by the caller; null = the renderer's own field).
    void setSimWindow(float originX, float originZ, SDL_GPUBuffer* shadowField) {
        sandbox_.originX = originX;
        sandbox_.originZ = originZ;
        shadowExt_ = shadowField;
    }
    void setCity(class CityRenderer* city) { city_ = city; }

    // flash + fire light + a voxel fireball / smoke / dust volume (scale: effect size, 1 car .. 2.2 fuel tanker)
    void addBlast(float x, float y, float z, float scale = 1.f);
    void setFireVolumes(const std::vector<FireVolume>& fires) { fires_ = fires; }   // burning wrecks, this frame
    void setFlameVolumes(const std::vector<FlameVolume>& f) { flames_ = f; }        // flamethrower streams / ground fire (14d)
    void update(float dt);   // ages blast effects
    uint32_t fxVolumesDrawn() const { return fxDrawn_; }

    // Renders the scene into the internal target, then blits into `target` (swapchain) if given.
    // outW / outH: size of `target` when it differs from the render size (RenderSettings::renderScale; linear upscale)
    void render(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target, uint32_t w, uint32_t h, const Camera& cam,
                const CrowdSim& sim, double time, const RenderSettings& rs, CharacterRenderer* chars = nullptr,
                uint32_t outW = 0, uint32_t outH = 0);
    struct FxStats { uint32_t volumes = 0, coarse = 0, merged = 0, lights = 0, lightsCulled = 0; float coverage = 0; };
    const FxStats& fxStats() const { return fxStats_; }
    bool mergeBlasts = true;   // chain-reaction blasts inside a young fireball grow it (set per frame from perfLegacy)
    // Split variant for profiling: record the character compute passes only / the scene pass only.
    void prepareCharacters(SDL_GPUCommandBuffer* cmd, uint32_t w, uint32_t h, const Camera& cam, const CrowdSim& sim,
                           double time, const RenderSettings& rs, CharacterRenderer* chars);
    uint32_t drawCalls(const RenderSettings& rs, const CharacterRenderer* chars) const;
    // Key-light shadow map for this frame: the light's view-projection (fitted to the camera's visible ground).
    // Returns false when no shadow map is drawn (studio lighting / shadows off / key light below the horizon).
    // The app calls it before CityRenderer::update so the city can cull its casters with the same box.
    bool shadowView(const Camera& cam, float aspect, const RenderSettings& rs, M4& lightVP, float* texelMetres = nullptr) const;
    uint32_t shadowDrawCalls() const { return shadowDraws_; }
    TimeOfDayLight lightAt(const RenderSettings& rs) const { return evalTimeOfDay(rs.tod); }
    uint32_t zombieIndexCount() const { return zombieIndexCount_; }
    // Synchronous screenshot of the last rendered frame (PNG).
    bool saveScreenshot(const std::string& path);
    SDL_GPUTexture* finalTexture() const { return final_; }   // the image saveScreenshot reads (headless HUD overlays draw into it)
    int msaaSamples() const;
    SDL_GPUSampleCount sampleCount() const { return samples_; }   // the scene pass's: every scene-pass pipeline must match

private:
    void ensureTargets(uint32_t w, uint32_t h, uint32_t dofDiv = 2);
    SDL_GPUGraphicsPipeline* makePipeline(const char* vs, const char* fs, bool modelVertex, bool cubeVertex, bool cull, bool cullFront = false,
                                          SDL_GPUGraphicsPipeline** shadowOut = nullptr);

    GpuContext* gpu_ = nullptr;
    SDL_GPUTextureFormat swapFormat_ = SDL_GPU_TEXTUREFORMAT_INVALID;
    SDL_GPUSampleCount samples_ = SDL_GPU_SAMPLECOUNT_1;
public:
    int msaaWanted = 4;   // [UI GFX HOOK] set before init(): 1 / 2 / 4 (Settings > Graphics preset, applied at launch)
private:
    SDL_GPUGraphicsPipeline *pZombie_ = nullptr, *pCorpse_ = nullptr, *pBox_ = nullptr, *pGround_ = nullptr, *pParticle_ = nullptr, *pFx_ = nullptr,
                            *pFxNear_ = nullptr;
    SDL_GPUBuffer *zombieVB_ = nullptr, *zombieIB_ = nullptr, *cubeVB_ = nullptr, *cubeIB_ = nullptr, *boxes_ = nullptr,
                  *shadowH_ = nullptr;
    void buildShadowField(const Sandbox& sb);
    // key-light shadow map
    SDL_GPUTexture* shadowTex_ = nullptr;
    SDL_GPUSampler* shadowCmp_ = nullptr;
    SDL_GPUGraphicsPipeline* pBoxShadow_ = nullptr;
    uint32_t shadowSize_ = 0, shadowDraws_ = 0;
    mutable float shadowHx_[2] = {0.f, 0.f}, shadowHy_[2] = {0.f, 0.f};   // per layer shadow fit half extents (size hysteresis)
    // smooth sun: the shadow map's two layers hold the sun at neighbouring clock keys (k * kShadowKeyH), re-rendered on
    // alternate frames and cross-faded by the receivers (shadowView)
    static constexpr float kShadowKeyH = 1.f / 150.f;
    static constexpr int kShadowKeys = 3600;   // keys per 24 h (even: key parity = layer across midnight)
    uint64_t shadowFrame_ = 0;
    int layerKey_[2] = {-1, -1};
    double cloudTime_ = -1.0;            // render time of the last frame (cloud drift integrates speed x dt)
    float cloudOff_[2] = {0.f, 0.f};     // cloud drift offset (m)
    M4 layerVP_[2];
    static int shadowKeyFor(float hours, int layer) {   // the key of `layer` among the two around the clock
        const float h = std::fmod(std::fmod(hours, 24.f) + 24.f, 24.f);
        const int n = (int)std::floor(h / kShadowKeyH) % kShadowKeys;
        return (n & 1) == layer ? n : (n + 1) % kShadowKeys;
    }
    void ensureShadowMap(uint32_t size);
    SDL_GPUBuffer* shadowExt_ = nullptr;
    SDL_GPUBuffer* lampDummy_ = nullptr;   // empty street-lamp grid (no city)
    SDL_GPUBuffer* shadow() const { return shadowExt_ ? shadowExt_ : shadowH_; }
    SDL_GPUTexture *palette_ = nullptr, *colorMS_ = nullptr, *depth_ = nullptr, *resolved_ = nullptr;
    SDL_GPUSampler* nearest_ = nullptr;
    // post-processing: half-res blur ping-pong, final composite (blitted to the swapchain, read by screenshots)
    // miniature DOF: half-res prefilter (colour + CoC), near-CoC tile max + dilation, gather / fill ping-pong (far and
    // near field as two render targets each), full-res composite
    SDL_GPUGraphicsPipeline *pDofPre_ = nullptr, *pDofTile_ = nullptr, *pDofDilate_ = nullptr, *pDofGather_ = nullptr,
                            *pDofFill_ = nullptr, *pComposite_ = nullptr;
    SDL_GPUTexture *dofPre_ = nullptr, *dofBgA_ = nullptr, *dofFgA_ = nullptr, *dofBgB_ = nullptr, *dofFgB_ = nullptr,
                   *dofTile_ = nullptr, *dofTileD_ = nullptr, *final_ = nullptr;
    SDL_GPUSampler* linear_ = nullptr;
    SDL_GPUGraphicsPipeline* makePostPipeline(const char* fs, uint32_t targets = 1, bool hdr = false);
    void postProcess(SDL_GPUCommandBuffer* cmd, uint32_t w, uint32_t h, const RenderSettings& rs);
    uint32_t zombieIndexCount_ = 0, boxCount_ = 0, targetW_ = 0, targetH_ = 0;
    int variantRows_ = 1;
    float modelHeight_ = 1.7f;
    SimParams params_;
    Sandbox sandbox_;
    class CityRenderer* city_ = nullptr;
    struct Blast { float x, y, z, age, scale; };
    std::vector<Blast> blasts_;
    struct FxBlast { float x, y, z, age, scale, seed; };
    std::vector<FxBlast> fxBlasts_;   // voxel fireball volumes (live ~7-10 s, see fxLife in fx_volume.glsl)
    std::vector<FireVolume> fires_;
    std::vector<FlameVolume> flames_;
    uint32_t fxSeed_ = 1;
    FxStats fxStats_;
    uint32_t fxMerged_ = 0;
    // reduced-resolution fx volumes: colour + hit voxel + depth targets, and the full-res composite (MSAA scene pass)
    SDL_GPUGraphicsPipeline *pFxHalf_ = nullptr, *pFxHalfNear_ = nullptr, *pFxComp_ = nullptr;
    SDL_GPUTexture *fxCol_ = nullptr, *fxVox_ = nullptr, *fxDepth_ = nullptr;
    uint32_t fxW_ = 0, fxH_ = 0;
    void ensureFxTargets(uint32_t w, uint32_t h);
    float dofMaxBlurEff_ = 0.015f;   // this frame's max blur (zoom-adaptive)
    uint32_t dofDiv_ = 2;            // DOF layer resolution divisor (RenderSettings::dofQuality: 2 half, 4 quarter)
    float focusDist_ = -1.f;          // smoothed auto-focus distance (m), < 0 = not yet measured
    double focusTime_ = 0.0;
    V3 focusEye_{};
    float measureFocus(const Camera& cam, uint32_t w, uint32_t h) const;   // scene distance under the screen centre
    // auto focus from the rendered frame: a small window at the screen centre of the resolved scene (its alpha is the
    // thin-lens CoC code, which inverts to a view distance given that frame's focus / aperture / band) is downloaded
    // every frame into a ring of transfer buffers and read kFocusLag frames later (no stall). Sees everything that is
    // drawn (soldiers, trees, cars, roof props), unlike the coarse 4 m height grid of measureFocus (the fallback).
    static constexpr int kFocusSlots = 4, kFocusLag = 3;
    struct FocusSlot {
        SDL_GPUTransferBuffer* tb = nullptr;
        uint64_t frame = 0;
        bool valid = false;
        uint32_t side = 0;
        float focus = 0.f, aperture = 0.f, band = 0.f;
    };
    FocusSlot focusRb_[kFocusSlots];
    uint64_t focusFrame_ = 0, focusCutFrame_ = 0;
    float focusUsed_ = 0.f, focusAperture_ = 0.f, focusBand_ = 0.f;   // this frame's thin-lens parameters (finishA)
    bool focusRecord_ = false;
    void recordFocusReadback(SDL_GPUCommandBuffer* cmd, uint32_t w, uint32_t h);
    bool readFocusWindow(float& out);   // nearest significant surface in the centre window (m), false = no data
    uint32_t fxDrawn_ = 0;            // voxel volumes drawn last frame (blasts + wreck fires)
public:
    // Optional extensions (Military Asset Lab): compute work recorded before the scene pass, and draws inside the scene
    // pass after the characters (frame uniforms in slot 0; buffers: gore decals, moon-shadow field, corpse heights).
    std::function<void(SDL_GPUCommandBuffer*)> extPrepare;
    std::function<void(SDL_GPURenderPass*, SDL_GPUCommandBuffer*, SDL_GPUBuffer*, SDL_GPUBuffer*, SDL_GPUBuffer*)> extDraw;
    std::function<void(SDL_GPURenderPass*, SDL_GPUCommandBuffer*)> extShadowDraw;   // casters into the shadow pass (depth only)
    // Several clients at once (Military lab, game soldiers, ...): each registers its own set; called in registration
    // order after the single legacy hooks above. lights: appends point lights when the App sets the frame's lights.
    struct Extension {
        std::function<void(SDL_GPUCommandBuffer*)> prepare;
        std::function<void(SDL_GPURenderPass*, SDL_GPUCommandBuffer*, SDL_GPUBuffer*, SDL_GPUBuffer*, SDL_GPUBuffer*)> draw;
        std::function<void(SDL_GPURenderPass*, SDL_GPUCommandBuffer*)> shadowDraw;
        std::function<void(std::vector<PointLight>&)> lights;
        // own offscreen passes after the frame uniforms are pushed (slot 0) and before the scene pass; w, h: scene size
        std::function<void(SDL_GPUCommandBuffer*, uint32_t, uint32_t)> offscreen;
    };
    int addExtension(Extension e);    // returns an id for removeExtension
    const M4& frameViewProj() const { return frameViewProj_; }   // this frame's view-projection (valid from offscreen on)
    void removeExtension(int id);
private:
    std::vector<std::pair<int, Extension>> exts_;
    M4 frameViewProj_{};
    int nextExt_ = 1;
public:
    bool skipCharacterPrepare_ = false;   // benchmark: prepare recorded separately for timing
};

} // namespace ttz
