#pragma once
// Military asset library for the Military Asset Lab (`ttz --lab military`).
//
// Assets are voxel models (palette indices on a regular grid) plus infantry definitions: a body on the approved
// zombie body standard (10 segments, docs/CHARACTER_STANDARD.md) with attachments parented to body slots (helmet ->
// head, vest / backpack -> torso, weapon -> forearmR, ...), and an animation clip list. Props are standalone
// voxel models. Everything is meshed on load into the city vertex layout (CityMesh) and drawn with the city
// material / lighting / shadow path.
//
// Sources: assets/military/ (tools/convert_military.mjs, docs/MILITARY_ASSETS.md) when present; otherwise a
// built-in placeholder library (zombie module combos for the infantry bodies, simple voxel props) so the lab and
// its review workflow run before the authored assets exist.
#include "city/CityAsset.h"
#include "render/Math.h"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace ttz {

struct MilVoxelModel {
    std::string name;
    int nx = 0, ny = 0, nz = 0;
    float voxel = 0.1f;               // metres per voxel
    float pivot[3] = {0, 0, 0};       // model origin, in voxels (props: centre of the footprint at ground level)
    std::vector<uint8_t> vox;         // nx*ny*nz, x fastest then z then y; 0 empty, else palette index + 1
    uint8_t& at(int x, int y, int z) { return vox[((size_t)y * nz + z) * nx + x]; }
    uint8_t get(int x, int y, int z) const {
        if (x < 0 || y < 0 || z < 0 || x >= nx || y >= ny || z >= nz) return 0;
        return vox[((size_t)y * nz + z) * nx + x];
    }
};

struct MilAttachment {
    std::string name;                 // helmet, vest, backpack, weapon, muzzle ...
    int slot = 0;                     // body slot 0..9 (head, torso, uaL, faL, uaR, faR, thL, shL, thR, shR)
    int model = -1;
    float offset[3] = {0, 0, 0};      // from the slot pivot, body voxels (character space: +Y up, +Z forward, +X left)
    float quat[4] = {0, 0, 0, 1};
    bool fx = false;                  // effect attachment (muzzle flash): hidden unless triggered
};

// Authored clips (docs/MILITARY_ANIMS.md, assets/military/anims.{json,bin}): dense 30 Hz frames, linear interpolation.
// body frame (44 floats): rot[10][3] (Euler XYZ, zombie slot order), rootPos[3], rootRot[3], weaponMount[3], supportW,
// supportTarget[3], flags. canopy frame (12): pos[3], rot[3], radial, height, clamp, visible, shear x, z. crate (6): pos, rot.
enum { MB_ROT = 0, MB_ROOTPOS = 30, MB_ROOTROT = 33, MB_MOUNT = 36, MB_SUPPORTW = 39, MB_SUPPORT = 40, MB_FLAGS = 43, MB_STRIDE = 44 };
enum { MC_POS = 0, MC_ROT = 3, MC_RADIAL = 6, MC_HEIGHT = 7, MC_CLAMP = 8, MC_VISIBLE = 9, MC_SHEAR = 10, MC_STRIDE = 12 };
// weapon frame (7, death clips): pos[3] (grip, clip space m), rot[3] (Euler XYZ, clip space), attached 0/1. Used while body
// flag bit 7 (MB_FLAG_DROPPED) is set: the weapon was released (`weapon_drop`) and lies / falls on its own.
enum { MW_POS = 0, MW_ROT = 3, MW_ATTACHED = 6, MW_STRIDE = 7, MB_FLAG_SLUNG = 64, MB_FLAG_DROPPED = 128 };
struct MilFxEvent {
    float t = 0.f;
    std::string type;                             // muzzle_flash, tracer, shell_eject, suppressed, footstep, ...
    std::string fx;                               // rifle / mg / sniper
};
struct MilKeyClip {
    std::string name, cls, action;                // "<class>/<action>"
    float duration = 1.f, speed = 0.f, descentSpeed = 0.f;
    float delta[4] = {0, 0, 0, 0};
    bool loop = true, rootMotion = false;
    int frames = 0;
    std::vector<float> body, canopy, crate, weapon;   // frames * stride (empty = no such track)
    std::vector<MilFxEvent> events;
    // t in seconds (wrapped for loops, clamped otherwise); out has the track's stride; false if the track is absent
    bool sample(const std::vector<float>& track, int stride, float t, float* out) const;
    bool sampleBody(float t, float* out) const { return sample(body, MB_STRIDE, t, out); }
    bool sampleCanopy(float t, float* out) const { return sample(canopy, MC_STRIDE, t, out); }
    bool sampleCrate(float t, float* out) const { return sample(crate, 6, t, out); }
    bool sampleWeapon(float t, float* out) const { return sample(weapon, MW_STRIDE, t, out); }
};

struct MilClip {
    std::string name;
    int keyClip = -1;                 // >= 0: authored clip (MilitaryLibrary::keyClips), anim ignored
    uint32_t anim = 1;                // pose clip id (zombie_pose.glsl ANIM_*, 8 = rest pose)
    float length = 2.f;               // s
    float speed = 0.f;                // m/s (gait phase)
    bool loop = true;
    bool available = true;            // false: slot reserved for the upcoming infantry animation set
};

struct MilInfantry {
    std::string cls, variant;
    uint32_t lookX = 0, lookY = 0;    // body: 56-bit modular appearance (zombie body standard meshes)
    std::vector<MilAttachment> atts;
    std::vector<MilClip> clips;
    bool ownBody = false;             // authored soldier: body segments are attachments; the zombie-mesh body is hidden
    int muzzleAtt = -1;               // index into atts of the muzzle effect (or -1)
    int weaponAtt = -1;               // index into atts of the weapon (or -1)
    float muzzleW[3] = {0, 0, 0};     // muzzle in weapon space (m, grip origin, barrel +Z)
    std::string model;                // authored model name (infantry.json), anim clips bind by model / class
    std::string weaponKind;           // rifle / mg / sniper
    float support[3] = {0, 0, 0};     // weapon space (m)
    float paraSocket[3] = {0, 1.369f, -0.047f};   // model space: parachute harness socket
    float muzzle[3] = {0, 0, 0};      // muzzle position, body voxels from the forearmR pivot (FX hooks)
    bool hose = false;                // flamer: procedural hose from the tank (torso) to the gun
    float hoseFrom[3] = {0, 0, 0}, hoseTo[3] = {0, 0, 0}, hoseSag = 0.18f, hoseVoxel = 0.045f;   // body space / weapon space (m)
};

struct MilProp {
    std::string name, category;
    int model = -1;
    std::vector<std::pair<int, std::array<float, 3>>> parts;   // authored: (model, part pivot in model space, m)
    float footprint[2] = {1, 1};      // m (x, z)
};

// assets/military/vehicles.json "vehicles" block (tools/vehicle_lab/humvee_model.js via tools/convert_military.mjs).
// Model space metres (Y up, front +Z, left +X, base at y = 0), angles in radians. The variant / chute props are
// ordinary MilitaryLibrary::props (findProp), each part a separate model with its pivot.
struct MilVehicleDef {
    std::string name;                 // "humvee"
    // dims: L, W, H, wheelBase, track, wheelRadius, groundClearance, Wmirrors, Hturret (m)
    enum { D_L = 0, D_W, D_H, D_WHEELBASE, D_TRACK, D_WHEEL_RADIUS, D_GROUND_CLEARANCE, D_W_MIRRORS, D_H_TURRET, D_COUNT };
    float dims[D_COUNT] = {};
    int capacity = 0;                 // occupants (driver included); 0 = number of seats
    struct Seat { std::string name; float pos[3] = {0, 0, 0}; float yaw = 0.f; std::string door, pose; };   // door "" = none
    struct Door {
        std::string part, seat;
        int side = 1;                 // +1 left (+X), -1 right
        float openAngle = 0.f;        // rotate Y about the hinge (part pivot)
        float entry[3] = {0, 0, 0}, hinge[3] = {0, 0, 0};
        bool jammed = false, missing = false;   // clean variant (see variantDoors)
    };
    struct Wheel { std::string part; float pos[3] = {0, 0, 0}; float radius = 0.45f; bool steer = false; };
    std::vector<Seat> seats;
    std::vector<Door> doors;
    std::vector<Wheel> wheels;
    std::string hatchPart; float hatchAxis[3] = {1, 0, 0}; float hatchOpenAngle = 0.f;   // hatchPart "" = none
    std::string turretPart; float turretRadius = 0.f;                                     // turretPart "" = none
    std::vector<std::array<float, 3>> headLights, tailLights;
    float chuteRig[4][3] = {};        // lift-ring tops FL, FR, RL, RR
    float chuteTilt[4][3] = {};       // suggested Euler XYZ per canopy
    std::vector<std::string> variants, chutes;   // prop names: variants[damage], chutes[rig]
    // per variant (parallel to variants): door flags / entry, flat tyres
    struct VariantDoor { std::string part; float openAngle = 0.f; float entry[3] = {0, 0, 0}; bool jammed = false, missing = false; };
    std::vector<std::vector<VariantDoor>> variantDoors;
    std::vector<bool> variantWheelsFlat;
    // [GUN HUMVEE ASSETS] R20 gun Humvee (findVehicle("humvee_gun"), tools/r20_lab/gun_humvee_model.js, docs/R20_APPROVED.md 1):
    // vehicles.json "turret" block. Part `turretPartName` (parent body, pivot = ringCentre, traverse = rotate Y) and part
    // `gunPartName` (parent turret, pivot = trunnion, elevation = rotate X, negative = up, gunMinPitch..gunMaxPitch).
    //   ringCentre : model space (body rest pose)          trunnion   : turret frame (from ringCentre)
    //   muzzle     : gun frame (from the trunnion, +Z bore)  gunnerFeet : turret frame (from ringCentre)
    bool hasTurret = false;
    std::string turretPartName, gunPartName;
    V3 ringCentre, trunnion, muzzle, gunnerFeet;
    float gunMinPitch = 0.f, gunMaxPitch = 0.f;        // rad (min = most raised: negative = up)
    float traverseMin = 0.f, traverseMax = 0.f;        // rad (-pi..pi: free 360)
    float rpm = 0.f;
    struct Crew { std::string role, cls, seat; };      // driver / engineer / driver, gunner / mg / turret
    std::vector<Crew> crew;
};

struct MilitaryLibrary {
    std::vector<CityMaterial> palette;   // city material model (linear albedo, emissive, roughness, flags)
    std::vector<MilVoxelModel> models;
    std::vector<CityMesh> premeshed;     // parallel to models: authored meshes (.ttzm parts); empty = mesh the voxels
    std::vector<MilInfantry> infantry;
    std::vector<MilProp> props;
    std::vector<MilVehicleDef> vehicles;   // assets/military/vehicles.json (empty if absent)
    const MilVehicleDef* findVehicle(const std::string& name) const;   // nullptr if unknown
    std::vector<MilKeyClip> keyClips;
    struct Slung { std::string cls; float grip[3]; float rot[3]; };
    std::vector<Slung> slungMounts;
    std::vector<Slung> stowMounts;    // specialist_anims.json stowMount[class]: weapon on the back while flag bit 12 is set
    int toolModels[16] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};   // flags bits 8..11 -> held tool model
    int hoseModel = -1;               // one hose voxel (flamers)
    std::unordered_map<std::string, int> ttzmPalette;   // "name/rgba/flags" -> palette index (shared between .ttzm files)
    struct Transition { std::string from, to; float s; bool sync; };
    std::vector<Transition> transitions;   // anims.json transitions (cross-fade seconds, phase sync)
    float transitionTime(const std::string& from, const std::string& to, bool& sync) const;
    int handItemModels[6] = {-1, -1, -1, -1, -1, -1};   // flags bits 0..3: none, rifle mag, MG box, sniper mag, ammo can, belt end   // anims.json slungMount[class]: weapon on the torso while flag bit 6 is set
    std::string animSource;           // anims.json status
    int findClip(const std::string& cls, const std::string& action) const;
    bool loadAnims(const std::string& dir, const std::string& stem = "anims");
    void loadHoses(const std::string& specialistsJson);
    // GAME_DESIGN 14d engineers, PLACEHOLDER until the approved engineer assets exist: a rifleman variant (class stays
    // "rifleman": its clips) with an orange helmet cover and a hi-vis vest, variant name "Engineer (placeholder)".
    // Skipped when the library already has an infantry class "engineer" (approved assets: the game uses those).
    // GAME_DESIGN 14e structures, PLACEHOLDER until the owner approves assets/military/structures.* (PENDING REVIEW):
    // coarse 0.25 m voxel props "ph_tower", "ph_generator", "ph_floodlight", "ph_floodlight_lamp" (emissive lens, drawn
    // while powered), "ph_fuel_store", "ph_jerrycan". The game swaps to the authored props in one place
    // (StructuresGame.cpp kStructureAssetsApproved).
    void addStructurePlaceholders();
    void addEngineerPlaceholder();   // assets/military/anims.{json,bin}: per-class clips appended to the infantry
    // lab-only helper models (scale ruler, ground grid, parachute demo, tracer)
    enum { FX_FLASH_RIFLE = 0, FX_FLASH_RIFLE_HALF, FX_FLASH_MG, FX_FLASH_MG_SMALL, FX_TRACER, FX_CASING, FX_PUFF_S, FX_PUFF_M, FX_PUFF_L,
           FX_DUST, FX_DUST_L, FX_STREAK,
           FX_FLASH_R0, FX_FLASH_R1, FX_FLASH_R2,   // rifle muzzle flash, 3 frames (crisp emissive voxel star + cone)
           FX_FLASH_M0, FX_FLASH_M1, FX_FLASH_M2,   // MG muzzle flash, 3 frames
           FX_COUNT };
    int fxModels[FX_COUNT] = {};      // docs/MILITARY_ANIMS.md 6: voxel FX meshes
    // flamethrower embers (GAME_DESIGN 14d, MilitaryRenderer::fxFlame; the flame itself is an fx volume): core / flame / soot
    int flameModels[3] = {-1, -1, -1};
    int flashModel = -1, rulerModel = -1, gridModel = -1, chuteOpenModel = -1, chuteCollapsedModel = -1, dropCrateModel = -1, tracerModel = -1;
    bool placeholder = true;
    std::string source;

    // assets/military/ (format per docs/MILITARY_ASSETS.md); false if absent or unreadable
    bool load(const std::string& dir, float bodyVoxel);
    void buildPlaceholders(float bodyVoxel);
    void buildLabHelpers();
private:
    void basePalette();
    bool loadTtzm(const std::string& json, const std::string& bin, bool infantryFile, float bodyVoxel);
    void loadVehicles(const std::string& vehiclesJson);
};

// Visible-face voxel mesher (one quad per exposed voxel face, explicit indices), model space in metres:
// (v - pivot) * voxel. Material ids = palette index.
// ---- clip playback (CPU, shared by the lab and the game's SoldierAnimator: ONE implementation) -------------------
// Cross-fade per the anims.json transition table (phase-matched locomotion), root motion committed when a finished
// one-shot root-motion clip is left (or a looping one wraps). Events are crossed by the playhead (also across wraps).
struct MilPlayback {
    int clip = 0;                     // MilInfantry::clips index
    float t = 0.f, rate = 1.f;
    int prevClip = -1;                // cross-fade source (keeps playing underneath for blendDur)
    float prevT = 0.f, blend = 0.f, blendDur = 0.f;
    float prevDelta[4] = {0, 0, 0, 0};   // root motion already committed while the previous clip still blends out
};
struct MilAdvance {                   // what one milAdvance step did
    const MilKeyClip* key = nullptr;  // authored clip of the current clip (nullptr: none)
    float prev = 0.f;                 // playhead before the step
    bool wrapped = false;             // a looping clip wrapped during the step
    bool crossed(float et, float now) const { return wrapped ? (et > prev || et <= now) : (et > prev && et <= now); }
};
// pos / yaw: the agent frame that root motion moves (world, or a local accumulator starting at 0 / 0).
void milCommitRootMotion(V3& pos, float& yaw, const MilKeyClip& k);
void milSwitchClip(const MilitaryLibrary& lib, const MilInfantry& inf, MilPlayback& p, V3& pos, float& yaw, int clip);
MilAdvance milAdvance(const MilitaryLibrary& lib, const MilInfantry& inf, MilPlayback& p, V3& pos, float& yaw, float step);
int milClipByAction(const MilInfantry& inf, const char* action);   // exact name first, then substring; -1 none

CityMesh meshVoxelModel(const MilVoxelModel& m);
void eulerXYZToQuat(const float e[3], float q[4]);   // q = qx * qy * qz (zombie_pose.glsl qeulerXYZ)

} // namespace ttz
