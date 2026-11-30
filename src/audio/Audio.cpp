// Tiny Tiny Zombies audio: bank loading (stb_vorbis), software mixer, camera-height mix, horde aggregation.
// See Audio.h for the API and the mixing rules.
#include "audio/Audio.h"
#include "core/DevEnv.h"
#include "core/Vfs.h"
#include "audio/Music.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <map>
#include <random>
#include <cstring>
#include <vector>

#define STB_VORBIS_NO_PUSHDATA_API
#define STB_VORBIS_NO_STDIO_OFF
#include "stb_vorbis.c"
#undef L
#undef C
#undef R

namespace ttz::audio {
namespace {

constexpr int kRate = 48000;
constexpr int kMaxVoices = 48;
constexpr float kPi = 3.14159265f;

// camera-mix class: how a sound behaves when the camera rises
enum class Cls : uint8_t { Individual, Weapon, Big, Aggregate, Amb, Ui };

struct Clip { std::vector<int16_t> s; uint32_t frames = 0; };
struct Sound { std::string name; std::vector<Clip> var; int lastVar = -1; };

struct Voice {
    const Clip* clip = nullptr;
    int sound = -1;
    uint32_t pos = 0;
    bool loop = false, positional = false, alive = false;
    Bus bus = Bus::Sfx; Cls cls = Cls::Individual;
    int prio = 0;
    V3 p;
    float base = 1.f;                 // linear gain from table * intensity (loops: driven by targetLoop)
    float gl = 0, gr = 0, tl = 0, tr = 0;   // current / target channel gains
    float lpA = 1.f, zl = 0, zr = 0;  // one-pole lowpass
    float rate = 1.f, frac = 0.f;      // playback rate (engines: pitch follows load); 1 = the plain integer path
    V3 vel; bool moving = false;       // R20: a travelling one-shot (bomber flyover): p += vel * dt, doppler on `rate`
};

struct Map { const char* sound; Bus bus; Cls cls; float db; float minGap; int maxInst; int prio; };

const Map kMap[(size_t)Ev::Count] = {
    {"rifle_shot", Bus::Sfx, Cls::Weapon, -2, 0.035f, 10, 2},           // ShotRifle
    {"mg_sustained", Bus::Sfx, Cls::Weapon, -2, 0.6f, 3, 3},            // ShotMG (one burst covers ~0.8 s of rounds)
    {"sniper_suppressed", Bus::Sfx, Cls::Weapon, 0, 0.2f, 2, 3},        // ShotSniper
    {"carbine_shot", Bus::Sfx, Cls::Weapon, -2, 0.04f, 6, 2},           // ShotCarbine
    {"reload", Bus::Sfx, Cls::Individual, -3, 0.3f, 3, 1},
    {"empty_click", Bus::Sfx, Cls::Individual, -3, 0.3f, 2, 1},
    {"impact_flesh", Bus::Sfx, Cls::Individual, -8, 0.05f, 6, 0},
    {"impact_metal", Bus::Sfx, Cls::Individual, -8, 0.05f, 4, 0},
    {"impact_concrete", Bus::Sfx, Cls::Individual, -8, 0.05f, 4, 0},
    {"impact_wood", Bus::Sfx, Cls::Individual, -8, 0.05f, 4, 0},
    {"car_explosion", Bus::Sfx, Cls::Big, 0, 0.05f, 6, 5},              // Explosion (chain detection in emit)
    {"fire_whoosh", Bus::Sfx, Cls::Big, -4, 0.2f, 3, 3},
    {"zombie_aggro", Bus::Voice, Cls::Individual, -3, 0.25f, 4, 1},
    {"zattack_flesh", Bus::Sfx, Cls::Individual, -3, 0.2f, 4, 1},
    {"zombie_death", Bus::Voice, Cls::Individual, -4, 0.08f, 6, 1},
    {"zombie_reanimate", Bus::Voice, Cls::Individual, 0, 0.3f, 2, 2},
    {"roof_fall", Bus::Sfx, Cls::Individual, 0, 0.25f, 3, 2},
    {"gore_splat", Bus::Sfx, Cls::Individual, -5, 0.1f, 3, 1},
    {"", Bus::Sfx, Cls::Aggregate, 0, 0, 0, 0},                         // Footstep: aggregated into squad_march
    {"impact_flesh", Bus::Sfx, Cls::Individual, -10, 0.1f, 2, 0},       // BodyFall
    {"crate_thud", Bus::Sfx, Cls::Individual, -6, 0.1f, 3, 1},          // Landing (soldier / tower / wall piece)
    {"crate_thud", Bus::Sfx, Cls::Individual, 0, 0.1f, 3, 2},           // CrateLand
    {"container_land", Bus::Sfx, Cls::Big, -2, 0.5f, 2, 4},
    {"plane_flyover", Bus::Sfx, Cls::Big, 0, 5.f, 1, 4},
    {"chute_deploy", Bus::Sfx, Cls::Individual, -2, 0.15f, 3, 1},
    {"", Bus::Sfx, Cls::Weapon, 0, 0, 0, 0},                            // Flame: loop driven
    {"flame_stop", Bus::Sfx, Cls::Weapon, -2, 0.3f, 2, 2},
    {"vo_contact", Bus::Voice, Cls::Individual, -2, 8.f, 1, 3},      // R16: global spacing, callouts are seasoning
    {"vo_ammo", Bus::Voice, Cls::Individual, -2, 20.f, 1, 3},
    {"vo_kill", Bus::Voice, Cls::Individual, -2, 6.f, 1, 3},
    {"vo_panic", Bus::Voice, Cls::Individual, -2, 25.f, 1, 3},       // R16 #12 / #17: rare
    {"vo_orders", Bus::Voice, Cls::Individual, -2, 4.f, 1, 3},
    {"vo_hurt", Bus::Voice, Cls::Individual, -3, 3.f, 1, 2},
    {"vo_death", Bus::Voice, Cls::Individual, 0, 0.3f, 3, 3},
    {"radio_chirp", Bus::Voice, Cls::Individual, -6, 30.f, 1, 2},
    {"power_click", Bus::Sfx, Cls::Individual, -4, 0.4f, 2, 1},       // R19 #8: generators / lights switching: a soft relay click only
    {"power_click", Bus::Sfx, Cls::Individual, -4, 0.4f, 2, 1},       // R19 #8: generators / lights switching: a soft relay click only
    {"power_click", Bus::Sfx, Cls::Individual, -4, 0.4f, 2, 1},       // R19 #8: generators / lights switching: a soft relay click only
    {"tower_collapse", Bus::Sfx, Cls::Big, 0, 0.5f, 2, 4},
    {"tower_creak", Bus::Sfx, Cls::Individual, -4, 1.5f, 2, 1},
    {"alert_attack", Bus::Ui, Cls::Ui, 0, 3.f, 1, 5},
    {"alert_breach", Bus::Ui, Cls::Ui, 0, 3.f, 1, 5},
    {"alert_ammo", Bus::Ui, Cls::Ui, 0, 3.f, 1, 5},
    {"alert_casualty", Bus::Ui, Cls::Ui, 0, 2.f, 1, 5},
    {"sting_daynight", Bus::Ui, Cls::Ui, 0, 5.f, 1, 5},
    {"zattack_wood", Bus::Sfx, Cls::Individual, -3, 0.35f, 3, 1},
    {"zattack_metal", Bus::Sfx, Cls::Individual, -3, 0.35f, 3, 1},
    {"zattack_sandbag", Bus::Sfx, Cls::Individual, -3, 0.35f, 3, 1},
    {"tower_climb", Bus::Sfx, Cls::Individual, -2, 1.0f, 2, 1},
    {"veh_engine_start", Bus::Sfx, Cls::Individual, -3, 0.5f, 2, 2},   // VehicleStart
    {"veh_engine_stop", Bus::Sfx, Cls::Individual, -3, 0.5f, 2, 2},    // VehicleStop
    {"veh_door_open", Bus::Sfx, Cls::Individual, -6, 0.12f, 3, 1},     // VehicleDoorOpen (release balance: -3 -> -6, repeats on boarding)
    {"veh_door_close", Bus::Sfx, Cls::Individual, -5, 0.12f, 3, 1},    // VehicleDoorClose (release balance: -2 -> -5, was above a rifle shot)
    {"container_land", Bus::Sfx, Cls::Big, -9, 0.25f, 2, 3},           // VehicleRam (heavy metal crunch; release balance: was -3 at up to 2x, the loudest common event)
    {"gore_splat", Bus::Sfx, Cls::Individual, -2, 0.08f, 4, 1},        // VehicleRunOver
    // R20 (docs/AUDIO.md "R20 sounds")
    {"turret_mg", Bus::Sfx, Cls::Weapon, -4, 0.1f, 4, 3},              // ShotTurretMG: one round per cue; 500 rpm = 0.12 s
    {"runner_shriek", Bus::Voice, Cls::Individual, -3, 4.f, 1, 3},     // RunnerShriek: >= 4 s between AUDIBLE shrieks (doEmit)
    {"runner_step", Bus::Sfx, Cls::Individual, -6, 0.06f, 4, 0},       // RunnerFootfall: capped ~16 / s whatever the runner count
    {"bomber_flyover", Bus::Sfx, Cls::Big, 2, 5.f, 2, 5},              // BomberFlyover: travelling voice + doppler
    {"bomb_whistle", Bus::Sfx, Cls::Big, 2, 0.12f, 3, 4},             // BombWhistle: 1.6 s, ends at the impact
    {"bomb_blast", Bus::Sfx, Cls::Big, -2, 0.06f, 5, 5},               // BombBlast (+ debris rain once per stick)
    {"incendiary_whoosh", Bus::Sfx, Cls::Big, -2, 0.06f, 4, 5},        // IncendiaryBlast
    {"fire_pool", Bus::Sfx, Cls::Weapon, -3, 0.f, 0, 0},               // FirePool: managed loops (nearest 3), level x intensity
    {"zattack_flesh", Bus::Sfx, Cls::Individual, -1, 0.15f, 3, 1},    // RunnerBite: a runner's lunge + bite (own rate limit; R20)
    // Giants (docs/AUDIO.md "Giants"). Footfalls are rate-limited per tier AND share a 0.1 s gap across tiers (doEmit), so a
    // group of giants walking is at most ~10 thuds / s whatever their number; roars at most one voice per tier.
    {"giant_step_hulk", Bus::Sfx, Cls::Weapon, -4, 0.25f, 3, 1},       // GiantStepHulk
    {"giant_step_behemoth", Bus::Sfx, Cls::Weapon, -3, 0.3f, 3, 2},    // GiantStepBehemoth
    {"giant_step_colossus", Bus::Sfx, Cls::Big, -3, 0.45f, 2, 3},      // GiantStepColossus
    {"giant_roar_hulk", Bus::Voice, Cls::Weapon, -1, 2.f, 1, 3},       // GiantRoarHulk
    {"giant_roar_behemoth", Bus::Voice, Cls::Big, -2, 2.5f, 1, 3},     // GiantRoarBehemoth
    {"giant_roar_colossus", Bus::Voice, Cls::Big, -1, 3.f, 1, 4},      // GiantRoarColossus
    {"giant_slam_hulk", Bus::Sfx, Cls::Big, -3, 0.3f, 2, 4},           // GiantSlamHulk (the attack impact)
    {"giant_slam_behemoth", Bus::Sfx, Cls::Big, -2, 0.4f, 2, 4},       // GiantSlamBehemoth
    {"giant_slam_colossus", Bus::Sfx, Cls::Big, -1, 0.5f, 2, 5},       // GiantSlamColossus
    {"giant_fall_hulk", Bus::Sfx, Cls::Big, -3, 0.3f, 2, 4},           // GiantFallHulk (death: the body lands)
    {"giant_fall_behemoth", Bus::Sfx, Cls::Big, -2, 0.5f, 2, 4},       // GiantFallBehemoth
    {"giant_fall_colossus", Bus::Sfx, Cls::Big, -1, 1.f, 1, 5},        // GiantFallColossus
    {"giant_sac_burst", Bus::Sfx, Cls::Weapon, -2, 0.07f, 4, 2},       // GiantSacBurst (death pops are staggered 0.09 s)
    {"giant_drip", Bus::Sfx, Cls::Individual, -8, 0.6f, 1, 0},         // GiantDrip: very quiet, audible drips only (doEmit)
    {"giant_hit", Bus::Sfx, Cls::Individual, -6, 0.08f, 3, 1},         // GiantHit: meaty thwack, below the gun
    {"giant_core_burst", Bus::Sfx, Cls::Big, -2, 1.f, 2, 5},           // GiantCoreBurst (Colossus death)
    {"giant_pool", Bus::Sfx, Cls::Weapon, -4, 0.f, 0, 0},              // GiantPool: managed loops (nearest 2), level x intensity
};

const char* kEvNames[(size_t)Ev::Count] = {
    "ShotRifle", "ShotMG", "ShotSniper", "ShotCarbine", "Reload", "EmptyClick",
    "ImpactFlesh", "ImpactMetal", "ImpactConcrete", "ImpactWood", "Explosion", "FireWhoosh",
    "ZombieAggro", "ZombieAttack", "ZombieDeath", "ZombieReanimate", "ZombieFall", "Gore",
    "Footstep", "BodyFall", "Landing", "CrateLand", "ContainerLand", "PlaneFlyover", "ChuteDeploy", "Flame", "FlameStop",
    "CalloutContact", "CalloutAmmo", "CalloutKill", "CalloutPanic", "CalloutOrder", "SoldierHurt", "SoldierDeath", "Radio",
    "GenStart", "GenStop", "GenOutOfFuel", "StructureCollapse", "TowerCreak",
    "AlertAttack", "AlertBreach", "AlertAmmo", "AlertCasualty", "DayNight",
    "ZombieAttackWood", "ZombieAttackMetal", "ZombieAttackSandbag", "TowerClimb",
    "VehicleStart", "VehicleStop", "VehicleDoorOpen", "VehicleDoorClose", "VehicleRam", "VehicleRunOver",
    "ShotTurretMG", "RunnerShriek", "RunnerFootfall", "BomberFlyover", "BombWhistle", "BombBlast", "IncendiaryBlast", "FirePool", "RunnerBite",
    "GiantStepHulk", "GiantStepBehemoth", "GiantStepColossus", "GiantRoarHulk", "GiantRoarBehemoth", "GiantRoarColossus",
    "GiantSlamHulk", "GiantSlamBehemoth", "GiantSlamColossus", "GiantFallHulk", "GiantFallBehemoth", "GiantFallColossus",
    "GiantSacBurst", "GiantDrip", "GiantHit", "GiantCoreBurst", "GiantPool"};
static_assert(sizeof(kMap) / sizeof(kMap[0]) == (size_t)Ev::Count && sizeof(kEvNames) / sizeof(kEvNames[0]) == (size_t)Ev::Count,
              "kMap / kEvNames must have one row per Ev");

// managed loops (aggregation + ambience)
enum LoopId { L_HordeS, L_HordeM, L_HordeL, L_March, L_Day, L_Night, L_Flame, L_Count };
const char* kLoopSound[L_Count] = {"horde_small", "horde_medium", "horde_large", "squad_march", "amb_day", "amb_night", "flame_roar"};
const Bus kLoopBus[L_Count] = {Bus::Amb, Bus::Amb, Bus::Amb, Bus::Amb, Bus::Amb, Bus::Amb, Bus::Sfx};

struct State {
    bool enabled = false;
    SDL_AudioStream* stream = nullptr;
    std::vector<Sound> sounds;
    std::map<std::string, int> byName;
    Voice voices[kMaxVoices];
    float busGain[(size_t)Bus::Count] = {1.f, 1.f, 0.8f, 0.7f, 0.f};   // mix levels
    float busUser[(size_t)Bus::Count] = {1.f, 1.f, 1.f, 1.f, 1.f};    // settings menu
    float master = 0.9f;
    double now = 0;
    double lastPlay[(size_t)Ev::Count] = {};
    double uiLast = -1;
    V3 lis; float camH = 30.f, yaw = 0.f, hn = 0.3f;
    uint32_t live = 0, hordeNear = 0;
    bool night = false;
    float stepRate = 0;               // footsteps per second (EMA) -> squad_march loop
    uint32_t stepsThisFrame = 0;
    double lastFlame = -10; V3 flamePos; bool flameOn = false;
    std::vector<double> blasts;       // recent explosion times (chain detection)
    double lastChain = -10;
    int loopVoice[L_Count];
    float loopGain[L_Count] = {}, loopTarget[L_Count] = {};
    std::mt19937 rng{1234};
    std::vector<float> mixBuf;
    float limEnv = 1.f;
    MusicDirector music;
    float musicVol = 1.f, duck = 1.f;
    Stats st;
    // ---- threading (owner R16 #5 / #8): the mixer runs on SDL's audio thread. The game thread only queues commands and
    // updates the control block under `lock` (a few microseconds); nothing on the game thread waits for mixing.
    SDL_Mutex* lock = nullptr;
    struct Cmd { enum K : uint8_t { Emit, Ui } k; Ev e; int sound; V3 pos; float intensity; V3 vel{}; float seconds = 0.f; };
    std::vector<Cmd> cmds, cmdsAudio;
    struct Ctl {
        V3 lis; float camH = 30.f, yaw = 0.f;
        uint32_t hordeNear = 0, live = 0; bool night = false; uint32_t steps = 0;
        float busUser[(size_t)Bus::Count] = {1.f, 1.f, 1.f, 1.f, 1.f}; float master = 0.9f, musicVol = 1.f, musicOverride = -1.f;
        std::vector<V3> sirens;
        std::vector<EngineState> engines;
        std::vector<V3> generators;
    } ctl, ctlAudio;
    bool nightMain = false; double mainNow = 0;
    double lastAlertAny = -100;                 // global alert spacing (R16 #18)
    int sirenVoice[4] = {-1, -1, -1, -1};
    int engineVoice[3] = {-1, -1, -1};
    int genVoice[3] = {-1, -1, -1};
    float engineLoad[3] = {0, 0, 0};
    // R20
    struct Pool { V3 p; double t0, end; float k; };
    std::vector<Pool> pools;                    // burning fire pools (FirePool cues), nearest 3 play `fire_pool`
    int poolVoice[3] = {-1, -1, -1};
    std::vector<double> bombs;                  // recent HE bomb impacts (one debris rain per stick)
    double lastBombDebris = -10;
    // Giants
    std::vector<Pool> gpools;                   // glowing radiation pools (GiantPool cues), nearest 2 play `giant_pool`
    int gpoolVoice[3] = {-1, -1, -1};
    double lastGiantStep = -10;                 // shared footfall gap across the three tiers
};
State* S = nullptr;

float dbToLin(float db) { return std::pow(10.f, db / 20.f); }

bool loadOgg(const std::string& path, Clip& c) {
    int ch = 0, rate = 0;
    short* out = nullptr;
    std::vector<uint8_t> bytes;
    if (!vfs::read(path, bytes)) return false;
    int n = stb_vorbis_decode_memory(bytes.data(), (int)bytes.size(), &ch, &rate, &out);
    if (n <= 0 || !out) return false;
    c.frames = (uint32_t)n;
    c.s.resize((size_t)n * 2);
    for (int i = 0; i < n; ++i) {   // to 48 kHz stereo int16 (pipeline output already is; resample nearest otherwise)
        c.s[(size_t)i * 2] = out[(size_t)i * ch];
        c.s[(size_t)i * 2 + 1] = out[(size_t)i * ch + (ch > 1 ? 1 : 0)];
    }
    free(out);
    if (rate != kRate) {
        const double r = (double)rate / kRate;
        const uint32_t nf = (uint32_t)(n / r);
        std::vector<int16_t> o((size_t)nf * 2);
        for (uint32_t i = 0; i < nf; ++i) { uint32_t j = std::min<uint32_t>((uint32_t)(i * r), (uint32_t)n - 1); o[i * 2] = c.s[j * 2]; o[i * 2 + 1] = c.s[j * 2 + 1]; }
        c.s.swap(o); c.frames = nf;
    }
    return true;
}

void loadBank(const std::string& root) {
    namespace fs = std::filesystem;
    std::vector<fs::path> files;
    for (const std::string& p : vfs::list(root))   // public builds: the sealed pack
        if (fs::path(p).extension() == ".ogg") files.push_back(fs::path(p));
    std::sort(files.begin(), files.end());
    for (const fs::path& f : files) {
        std::string stem = f.stem().string();               // <id>_<n>
        const size_t us = stem.rfind('_');
        const std::string id = us == std::string::npos ? stem : stem.substr(0, us);
        Clip c;
        if (!loadOgg(f.string(), c)) { SDL_Log("audio: cannot decode %s", f.string().c_str()); continue; }
        auto [itn, fresh] = S->byName.try_emplace(id, (int)S->sounds.size());
        if (fresh) { S->sounds.push_back({}); S->sounds.back().name = id; }
        S->sounds[(size_t)itn->second].var.push_back(std::move(c));
        ++S->st.clips;
    }
    S->st.sounds = (int)S->sounds.size();
}

int findSound(const char* name) {
    auto it = S->byName.find(name);
    return it == S->byName.end() ? -1 : it->second;
}

const Clip* pickVar(int si) {
    Sound& s = S->sounds[(size_t)si];
    if (s.var.empty()) return nullptr;
    int v = (int)(S->rng() % s.var.size());
    if (s.var.size() > 1 && v == s.lastVar) v = (v + 1) % (int)s.var.size();   // no immediate repeat
    s.lastVar = v;
    return &s.var[(size_t)v];
}

// camera-height mix, distance falloff, pan and air absorption for one voice
void spatialise(Voice& v) {
    float g = v.base, pan = 0.f, cutoff = 20000.f;
    const float hn = S->hn;
    if (v.positional) {
        const float dx = v.p.x - S->lis.x, dz = v.p.z - S->lis.z;
        const float dy = v.moving ? v.p.y - S->lis.y : 0.f;   // R20: the bomber's altitude counts
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float ref = 10.f + 0.5f * S->camH;              // audible radius grows with camera height
        g *= 1.f / (1.f + (d / ref) * (d / ref));
        if (d > 0.5f) pan = std::clamp((dx * std::cos(S->yaw) - dz * std::sin(S->yaw)) / d, -1.f, 1.f) * std::min(1.f, d / 6.f);
        cutoff = 18000.f / (1.f + d / (3.f * ref));
    }
    switch (v.cls) {
        case Cls::Individual: g *= std::pow(1.f - hn, 1.6f) + 0.04f; cutoff = std::min(cutoff, 18000.f * (1.f - hn) * (1.f - hn) + 1400.f); break;
        case Cls::Weapon: g *= 0.3f + 0.7f * (1.f - hn); cutoff = std::min(cutoff, 16000.f * (1.f - hn) + 3000.f); break;
        case Cls::Aggregate: cutoff = std::min(cutoff, 9000.f * (1.f - hn) * (1.f - hn) + 1000.f); break;   // far swarm: muffled
        default: break;
    }
    const float a = (pan + 1.f) * kPi * 0.25f;
    v.tl = g * std::cos(a) * 1.4142f; v.tr = g * std::sin(a) * 1.4142f;
    v.lpA = 1.f - std::exp(-2.f * kPi * std::min(cutoff, 20000.f) / kRate);
}

// Voice allocation. Loops are never stolen. Important voices (prio >= 4: explosions, UI, alerts, collapses) are never
// stolen by less important ones: a victim must have a lower priority, and among those the quietest goes first.
int allocVoice(int prio, float loud) {
    int freeI = -1, worst = -1; float worstScore = 1e9f;
    for (int i = 0; i < kMaxVoices; ++i) {
        Voice& v = S->voices[i];
        if (!v.alive) { if (freeI < 0) freeI = i; continue; }
        if (v.loop || v.prio >= std::max(prio, 4)) continue;
        if (v.prio > prio || (v.prio == prio && v.tl + v.tr >= loud)) continue;
        const float score = v.prio * 10.f + (v.tl + v.tr);
        if (score < worstScore) { worstScore = score; worst = i; }
    }
    if (freeI >= 0) return freeI;
    if (worst >= 0) { ++S->st.stolen; if (S->voices[worst].prio >= 4) ++S->st.stolenImportant; return worst; }
    if (prio >= 4) ++S->st.droppedImportant;
    return -1;
}

int start(int si, Bus bus, Cls cls, float gain, int prio, bool positional, V3 p, bool loop, bool keepFar = false) {
    const Clip* c = pickVar(si);
    if (!c) return -1;
    Voice tmp; tmp.base = gain; tmp.positional = positional; tmp.p = p; tmp.cls = cls; tmp.bus = bus;
    spatialise(tmp);
    if (!loop && !keepFar && positional && tmp.tl + tmp.tr < 0.004f) { ++S->st.culledFar; return -1; }   // inaudible: not a voice
    const int i = allocVoice(prio, tmp.tl + tmp.tr);
    if (i < 0) { ++S->st.dropped; return -1; }
    Voice& v = S->voices[i];
    v = tmp; v.clip = c; v.sound = si; v.pos = loop ? (uint32_t)(S->rng() % std::max<uint32_t>(1, c->frames)) : 0;
    v.loop = loop; v.alive = true; v.prio = prio;
    v.gl = loop ? 0.f : v.tl; v.gr = loop ? 0.f : v.tr;
    ++S->st.started;
    int n = 0; for (const Voice& w : S->voices) n += w.alive;
    S->st.peakVoices = std::max(S->st.peakVoices, n);
    return i;
}

void playMapped(Ev e, V3 pos, float intensity, const char* override = nullptr) {
    const Map& m = kMap[(size_t)e];
    const char* name = override ? override : m.sound;
    const int si = findSound(name);
    if (si < 0) { ++S->st.missing; return; }
    int inst = 0;
    for (const Voice& v : S->voices) inst += v.alive && v.sound == si;
    if (inst >= m.maxInst) { ++S->st.rateLimited; return; }
    const bool positional = m.cls != Cls::Ui;
    start(si, m.bus, m.cls, dbToLin(m.db) * std::clamp(intensity, 0.2f, 2.f), m.prio, positional, pos, false);
}

void mix(int frames) {
    std::vector<float>& out = S->mixBuf;
    out.assign((size_t)frames * 2, 0.f);
    for (Voice& v : S->voices) {
        if (!v.alive) continue;
        const float bg = S->busGain[(size_t)v.bus] * S->busUser[(size_t)v.bus] * S->master;
        const float dl = (v.tl - v.gl) / frames, dr = (v.tr - v.gr) / frames;   // per-block linear ramp
        const int16_t* s = v.clip->s.data();
        if (v.rate != 1.f || v.moving) {   // resampled (linear interpolation): engines (loops), R20 flyover (one-shot)
            const uint32_t nf = v.clip->frames;
            for (int i = 0; i < frames && nf > 1; ++i) {
                if (!v.loop && v.pos + 1 >= nf) { v.alive = false; break; }
                const uint32_t a = v.pos % nf, b = (a + 1) % nf;
                const float l = (s[a * 2] + (s[b * 2] - s[a * 2]) * v.frac) * (1.f / 32768.f);
                const float r = (s[a * 2 + 1] + (s[b * 2 + 1] - s[a * 2 + 1]) * v.frac) * (1.f / 32768.f);
                v.zl += v.lpA * (l - v.zl); v.zr += v.lpA * (r - v.zr);
                v.gl += dl; v.gr += dr;
                out[(size_t)i * 2] += v.zl * v.gl * bg;
                out[(size_t)i * 2 + 1] += v.zr * v.gr * bg;
                v.frac += v.rate;
                const uint32_t adv = (uint32_t)v.frac;
                v.frac -= (float)adv;
                v.pos = (a + adv) % nf;
            }
            v.gl = v.tl; v.gr = v.tr;
            continue;
        }
        for (int i = 0; i < frames; ++i) {
            if (v.pos >= v.clip->frames) {
                if (v.loop) v.pos = 0; else { v.alive = false; break; }
            }
            const float l = s[v.pos * 2] * (1.f / 32768.f), r = s[v.pos * 2 + 1] * (1.f / 32768.f);
            v.zl += v.lpA * (l - v.zl); v.zr += v.lpA * (r - v.zr);
            v.gl += dl; v.gr += dr;
            out[(size_t)i * 2] += v.zl * v.gl * bg;
            out[(size_t)i * 2 + 1] += v.zr * v.gr * bg;
            ++v.pos;
        }
        v.gl = v.tl; v.gr = v.tr;
    }
    if (S->music.loaded()) {   // music bus, ducked under the battlefield (sfx + voices stay clearly audible)
        float pk = 0.f;
        for (int i = 0; i < frames * 2; ++i) pk = std::max(pk, std::fabs(out[(size_t)i]));
        const MusicConfig& mc = S->music.config();
        const float want = pk > mc.duckThreshold ? dbToLin(mc.duckDb * std::min(1.f, pk / 0.5f)) : 1.f;
        const float blk = (float)frames / kRate;
        S->duck += (want - S->duck) * (1.f - std::exp(-blk / (want < S->duck ? mc.duckAttack : mc.duckRelease)));
        S->music.render(out.data(), frames, S->musicVol * S->busUser[(size_t)Bus::Music] * S->master * S->duck);
    }
    for (int i = 0; i < frames; ++i) {   // master peak limiter (fast attack, 150 ms release), then soft clip
        const float pk = std::max(std::fabs(out[(size_t)i * 2]), std::fabs(out[(size_t)i * 2 + 1]));
        const float want = pk > 0.89f ? 0.89f / pk : 1.f;
        S->limEnv = want < S->limEnv ? want : S->limEnv + (1.f - S->limEnv) * (1.f / (0.15f * kRate));
        for (int c = 0; c < 2; ++c) { float& x = out[(size_t)i * 2 + c]; x = std::tanh(x * S->limEnv); }
    }
    S->st.framesMixed += (uint64_t)frames;
}

// R20: a travelling one-shot (bomber flyover). Distance / pan / lowpass follow the moving position (spatialise), the
// playback rate follows the radial speed (doppler, c = 343 m/s), smoothed over ~50 ms.
int playMoving(Ev e, V3 pos, V3 vel, float intensity) {
    const Map& m = kMap[(size_t)e];
    const int si = findSound(m.sound);
    if (si < 0) { ++S->st.missing; return -1; }
    int inst = 0;
    for (const Voice& v : S->voices) inst += v.alive && v.sound == si;
    if (inst >= m.maxInst) { ++S->st.rateLimited; return -1; }
    const int i = start(si, m.bus, m.cls, dbToLin(m.db) * std::clamp(intensity, 0.2f, 2.f), m.prio, true, pos, false, true);
    if (i >= 0) { S->voices[i].vel = vel; S->voices[i].moving = true; }
    return i;
}

void updateMoving(Voice& v, float dt) {
    v.p = v.p + v.vel * dt;
    const float dx = v.p.x - S->lis.x, dy = v.p.y - S->lis.y, dz = v.p.z - S->lis.z;
    const float d = std::max(1.f, std::sqrt(dx * dx + dy * dy + dz * dz));
    const float vr = (v.vel.x * dx + v.vel.y * dy + v.vel.z * dz) / d;   // > 0: moving away
    const float want = std::clamp(343.f / (343.f + vr), 0.75f, 1.33f);
    v.rate += (want - v.rate) * (1.f - std::exp(-dt / 0.05f));
}

// Burning / glowing pools: the nearest `n` (<= 3) pools of a list play `sound` loops. Level = kMap dB of `e` x intensity x
// envelope (`rise` s fade-in, the last `fall` s fade to nothing). R20 fire pools (FirePool: 3, 0.6 s, 5 s) and the giants'
// radiation pools (GiantPool: 2, 0.4 s, 3 s).
void updatePools(std::vector<State::Pool>& P, int* voices, int n, const char* sound, Ev e, double rise, double fall) {
    P.erase(std::remove_if(P.begin(), P.end(), [](const State::Pool& q) { return q.end <= S->now; }), P.end());
    int pick[3] = {-1, -1, -1}; float pd[3] = {1e18f, 1e18f, 1e18f};
    for (int i = 0; i < (int)P.size(); ++i) {
        const float dx = P[(size_t)i].p.x - S->lis.x, dz = P[(size_t)i].p.z - S->lis.z, d = dx * dx + dz * dz;
        for (int k = 0; k < n; ++k) if (d < pd[k]) { for (int j = n - 1; j > k; --j) { pd[j] = pd[j - 1]; pick[j] = pick[j - 1]; } pd[k] = d; pick[k] = i; break; }
    }
    const int si = findSound(sound);
    for (int k = 0; k < n; ++k) {
        int& vi = voices[k];
        if (pick[k] < 0 || si < 0) {   // burnt out: fade (~0.3 s) instead of a hard cut
            if (vi >= 0) {
                Voice& v = S->voices[vi];
                if (!v.alive || v.sound != si) { vi = -1; continue; }
                v.base *= 0.85f; spatialise(v);
                if (v.base < 0.01f) { v.alive = false; vi = -1; }
            }
            continue;
        }
        const State::Pool& q = P[(size_t)pick[k]];
        const float env = (float)(std::min(1.0, (S->now - q.t0) / rise) * std::clamp((q.end - S->now) / fall, 0.0, 1.0));
        const float g = dbToLin(kMap[(size_t)e].db) * q.k * env;
        if (vi < 0 || !S->voices[vi].alive || S->voices[vi].sound != si) vi = start(si, Bus::Sfx, Cls::Weapon, g, 3, true, q.p, true);
        if (vi < 0) continue;
        Voice& v = S->voices[vi];
        v.p = q.p; v.base = g;
        spatialise(v);
    }
}

void updateFirePools() { updatePools(S->pools, S->poolVoice, 3, "fire_pool", Ev::FirePool, 0.6, 5.0); }

// R20 runner shriek: only a shriek the listener can actually hear uses up the 4 s spacing ("within earshot")
bool audible(Ev e, V3 pos, float intensity, float thr) {
    const Map& m = kMap[(size_t)e];
    Voice t; t.base = dbToLin(m.db) * std::clamp(intensity, 0.2f, 2.f); t.positional = true; t.p = pos; t.cls = m.cls; t.bus = m.bus;
    spatialise(t);
    return t.tl + t.tr >= thr;
}

float smooth01(float x, float a, float b) { const float t = std::clamp((x - a) / (b - a), 0.f, 1.f); return t * t * (3.f - 2.f * t); }

void updateSirens(const std::vector<V3>& sirens) {
    int pick[4] = {-1, -1, -1, -1}; float pd[4] = {1e18f, 1e18f, 1e18f, 1e18f};
    for (int i = 0; i < (int)sirens.size(); ++i) {   // nearest four to the listener
        const float dx = sirens[(size_t)i].x - S->lis.x, dz = sirens[(size_t)i].z - S->lis.z, d = dx * dx + dz * dz;
        for (int k = 0; k < 4; ++k) if (d < pd[k]) { for (int j = 3; j > k; --j) { pd[j] = pd[j - 1]; pick[j] = pick[j - 1]; } pd[k] = d; pick[k] = i; break; }
    }
    const int si = findSound("siren_loop");
    for (int k = 0; k < 4; ++k) {
        int& vi = S->sirenVoice[k];
        if (pick[k] < 0 || si < 0) { if (vi >= 0) { S->voices[vi].alive = false; vi = -1; } continue; }
        if (vi < 0 || !S->voices[vi].alive || S->voices[vi].sound != si) vi = start(si, Bus::Sfx, Cls::Weapon, 0.55f, 9, true, sirens[(size_t)pick[k]], true);
        if (vi < 0) continue;
        Voice& v = S->voices[vi];
        v.p = sirens[(size_t)pick[k]]; v.base = 0.55f;
        spatialise(v);
    }
}

void updateGenerators(const std::vector<V3>& gens) {   // owner R18 #4: running generators hum (3D loops, nearest three)
    int pick[3] = {-1, -1, -1}; float pd[3] = {1e18f, 1e18f, 1e18f};
    for (int i = 0; i < (int)gens.size(); ++i) {
        const float dx = gens[(size_t)i].x - S->lis.x, dz = gens[(size_t)i].z - S->lis.z, d = dx * dx + dz * dz;
        for (int k = 0; k < 3; ++k) if (d < pd[k]) { for (int j = 2; j > k; --j) { pd[j] = pd[j - 1]; pick[j] = pick[j - 1]; } pd[k] = d; pick[k] = i; break; }
    }
    const int si = findSound("gen_run");
    for (int k = 0; k < 3; ++k) {
        int& vi = S->genVoice[k];
        if (pick[k] < 0 || si < 0) {   // stopped: fade the hum out (~0.3 s) instead of a hard cut
            if (vi >= 0) {
                Voice& v = S->voices[vi];
                if (!v.alive || v.sound != si) { vi = -1; continue; }
                v.base *= 0.85f; spatialise(v);
                if (v.base < 0.01f) { v.alive = false; vi = -1; }
            }
            continue;
        }
        if (vi < 0 || !S->voices[vi].alive || S->voices[vi].sound != si) vi = start(si, Bus::Sfx, Cls::Individual, 0.5f, 3, true, gens[(size_t)pick[k]], true);
        if (vi < 0) continue;
        Voice& v = S->voices[vi];
        v.p = gens[(size_t)pick[k]]; v.base = 0.5f;
        spatialise(v);
    }
}

void updateEngines(const std::vector<EngineState>& en, float dt) {
    int pick[3] = {-1, -1, -1}; float pd[3] = {1e18f, 1e18f, 1e18f};
    for (int i = 0; i < (int)en.size(); ++i) {   // nearest three to the listener
        const float dx = en[(size_t)i].pos.x - S->lis.x, dz = en[(size_t)i].pos.z - S->lis.z, d = dx * dx + dz * dz;
        for (int k = 0; k < 3; ++k) if (d < pd[k]) { for (int j = 2; j > k; --j) { pd[j] = pd[j - 1]; pick[j] = pick[j - 1]; } pd[k] = d; pick[k] = i; break; }
    }
    const int si = findSound("veh_engine");
    for (int k = 0; k < 3; ++k) {
        int& vi = S->engineVoice[k];
        if (pick[k] < 0 || si < 0) { if (vi >= 0) { S->voices[vi].alive = false; vi = -1; } S->engineLoad[k] = 0.f; continue; }
        const EngineState& e = en[(size_t)pick[k]];
        if (vi < 0 || !S->voices[vi].alive || S->voices[vi].sound != si) vi = start(si, Bus::Sfx, Cls::Individual, 0.4f, 3, true, e.pos, true);
        if (vi < 0) continue;
        float& L = S->engineLoad[k];   // smoothed: revs rise / fall over ~0.4 s
        L += (std::clamp(e.load, 0.f, 1.f) - L) * (1.f - std::exp(-dt / 0.4f));
        Voice& v = S->voices[vi];
        v.p = e.pos; v.base = 0.28f + 0.37f * L; v.rate = 0.82f + 0.55f * L;   // release balance: flat out 0.65 (was 0.82), a long bed
        spatialise(v);
    }
}

void updateLoops(float dt) {
    // R16 #11: the horde follows the zombies the camera actually sees (renderer readback) or that are near soldiers,
    // never the whole simulated population: no zombies in view -> silence.
    const float hn = S->hn, n = (float)S->hordeNear;
    float* T = S->loopTarget;
    // owner feedback: from far away the horde must get quieter and muffled, never louder. The swarm layer replaces the
    // individual voices as the camera rises, but the overall level falls with height (and spatialise() lowpasses it).
    const float far = 1.f - 0.45f * hn;
    T[L_HordeS] = smooth01(n, 0.f, 25.f) * (1.f - hn) * 0.8f;                       // a street group, close up
    T[L_HordeM] = smooth01(n, 15.f, 300.f) * (1.f - 0.6f * hn) * 0.75f * far;
    T[L_HordeL] = smooth01(n, 150.f, 2500.f) * (0.15f + 0.35f * hn) * far;        // the swarm roar from above
    T[L_March] = smooth01(S->stepRate, 6.f, 40.f) * (0.35f + 0.65f * hn) * 0.7f;   // a crowd on the move, not 2 soldiers
    T[L_Day] = S->night ? 0.f : 0.8f - 0.25f * hn;
    T[L_Night] = S->night ? 0.8f - 0.25f * hn : 0.f;
    const bool flame = S->now - S->lastFlame < 0.25;
    if (S->flameOn && !flame) playMapped(Ev::FlameStop, S->flamePos, 1.f);
    S->flameOn = flame;
    T[L_Flame] = flame ? 0.9f : 0.f;
    for (int l = 0; l < L_Count; ++l) {
        const float k = 1.f - std::exp(-dt / (l == L_Flame ? 0.05f : l <= L_HordeL ? 0.25f : 0.6f));   // horde follows the camera quickly
        S->loopGain[l] += (T[l] - S->loopGain[l]) * k;
        int& vi = S->loopVoice[l];
        if (vi < 0 && S->loopGain[l] > 0.01f) {
            const int si = findSound(kLoopSound[l]);
            if (si >= 0) vi = start(si, kLoopBus[l], l == L_Flame ? Cls::Weapon : Cls::Aggregate, 0.f, 9, l == L_Flame, S->flamePos, true);
        }
        if (vi < 0) continue;
        Voice& v = S->voices[vi];
        if (!v.alive || !v.loop) { vi = -1; continue; }
        if (S->loopGain[l] <= 0.005f && T[l] <= 0.f) { v.alive = false; vi = -1; continue; }
        v.base = S->loopGain[l]; v.p = S->flamePos;
        spatialise(v);
    }
}

// ---- audio-thread side ---------------------------------------------------------------------------------------------
constexpr float kAlertKindGap = 25.f, kAlertAnyGap = 10.f;   // R16 #18: alerts are rare, never a stream

void doEmit(Ev e, V3 pos, float intensity, V3 vel = {}, float seconds = 0.f) {
    switch (e) {   // music intensity inputs (only used in adaptive mode)
        case Ev::ShotRifle: case Ev::ShotMG: case Ev::ShotSniper: case Ev::ShotCarbine: case Ev::ShotTurretMG: S->music.note(MusicIn::Shot); break;
        case Ev::ZombieDeath: S->music.note(MusicIn::ZombieKill); break;
        case Ev::Explosion: case Ev::BombBlast: case Ev::IncendiaryBlast: case Ev::GiantCoreBurst: case Ev::GiantFallColossus:
            S->music.note(MusicIn::Explosion, intensity); break;
        case Ev::SoldierDeath: case Ev::AlertCasualty: S->music.note(MusicIn::Casualty); break;
        case Ev::AlertBreach: S->music.note(MusicIn::Breach); break;
        default: break;
    }
    if (e == Ev::Flame) { S->lastFlame = S->now; S->flamePos = pos; return; }
    if (e == Ev::DayNight) return;   // owner R19 #8 (third report): no jingle when the lights switch at dusk / dawn
    const bool alert = e == Ev::AlertAttack || e == Ev::AlertBreach || e == Ev::AlertAmmo || e == Ev::AlertCasualty;
    // owner R18 #5: the alert beeps are gone for good (they still feed the music director above); the HUD notices and
    // the diegetic sounds (death cry, impacts) carry the information
    if (alert) { ++S->st.rateLimited; return; }
    if (e == Ev::FirePool) {   // R20: a burning pool (loop managed by updateFirePools)
        if (findSound("fire_pool") < 0) { ++S->st.missing; return; }
        if (S->pools.size() >= 48) S->pools.erase(S->pools.begin());
        S->pools.push_back({pos, S->now, S->now + (seconds > 0.f ? (double)seconds : 15.0), std::clamp(intensity, 0.2f, 2.f)});
        return;
    }
    if (e == Ev::GiantPool) {   // Giants: a glowing radiation pool (loop managed by updatePools, nearest 2)
        if (findSound("giant_pool") < 0) { ++S->st.missing; return; }
        if (S->gpools.size() >= 64) S->gpools.erase(S->gpools.begin());
        S->gpools.push_back({pos, S->now, S->now + (seconds > 0.f ? (double)seconds : 12.0), std::clamp(intensity, 0.2f, 2.f)});
        return;
    }
    if (e == Ev::RunnerShriek && !audible(e, pos, intensity, 0.1f)) { ++S->st.culledFar; return; }   // out of earshot: free
    if (e == Ev::GiantDrip && !audible(e, pos, intensity, 0.01f)) { ++S->st.culledFar; return; }      // only drips you can hear
    const bool giantStep = e == Ev::GiantStepHulk || e == Ev::GiantStepBehemoth || e == Ev::GiantStepColossus;
    if (giantStep && S->now - S->lastGiantStep < 0.1) { ++S->st.rateLimited; return; }   // all tiers share 0.1 s
    double& last = S->lastPlay[(size_t)e];
    const double gap = alert ? kAlertKindGap : kMap[(size_t)e].minGap;
    if (S->now - last < gap || (alert && S->now - S->lastAlertAny < kAlertAnyGap)) { ++S->st.rateLimited; return; }
    last = S->now;
    if (alert) S->lastAlertAny = S->now;
    if (giantStep) S->lastGiantStep = S->now;
    if (e == Ev::Explosion) {
        auto& b = S->blasts;
        b.erase(std::remove_if(b.begin(), b.end(), [](double t) { return S->now - t > 2.0; }), b.end());
        b.push_back(S->now);
        if (b.size() >= 3 && S->now - S->lastChain > 3.0) {   // chain reaction: the deep layer is reserved for this
            S->lastChain = S->now;
            playMapped(e, pos, intensity, "chain_explosion");
            playMapped(e, pos, 0.8f, "debris_rain");
            return;
        }
        playMapped(e, pos, intensity);
        playMapped(Ev::FireWhoosh, pos, intensity * 0.8f);
        return;
    }
    if (e == Ev::BomberFlyover) { playMoving(e, pos, vel, intensity); return; }
    if (e == Ev::BombBlast) {   // R20: a stick of bombs (3+ within 2.5 s) adds one debris rain
        auto& b = S->bombs;
        b.erase(std::remove_if(b.begin(), b.end(), [](double t) { return S->now - t > 2.5; }), b.end());
        b.push_back(S->now);
        playMapped(e, pos, intensity);
        if (b.size() >= 3 && S->now - S->lastBombDebris > 3.0) { S->lastBombDebris = S->now; playMapped(e, pos, 0.9f, "debris_rain"); }
        return;
    }
    playMapped(e, pos, intensity);
}

// Advance the audio world by `frames` (commands, loops, music, voices) and mix into out (null: no device, just advance).
void process(int frames, float* out) {
    const State::Ctl& c = S->ctlAudio;
    for (size_t b = 0; b < (size_t)Bus::Count; ++b) S->busUser[b] = c.busUser[b];
    S->master = c.master; S->musicVol = c.musicVol; S->music.setOverride(c.musicOverride);
    S->lis = c.lis; S->camH = std::max(1.f, c.camH); S->yaw = c.yaw;
    S->hn = std::clamp(std::sqrt(std::max(0.f, (S->camH - 4.f) / 116.f)), 0.f, 1.f);
    S->hordeNear = c.hordeNear; S->live = c.live; S->night = c.night; S->music.setLiveZombies(c.live);
    for (const State::Cmd& m : S->cmdsAudio) {
        if (m.k == State::Cmd::Ui) { if (m.sound >= 0) start(m.sound, Bus::Ui, Cls::Ui, 1.f, 6, false, {}, false); }
        else doEmit(m.e, m.pos, m.intensity, m.vel, m.seconds);
    }
    S->cmdsAudio.clear();
    const float dtAll = (float)frames / kRate;
    const float rate = dtAll > 0 ? c.steps / dtAll : 0.f;
    S->stepRate += (rate - S->stepRate) * (1.f - std::exp(-dtAll / 1.0f));
    constexpr int kBlock = 256;   // ~5 ms sub-blocks: smooth gain ramps, O(voices) work per block
    for (int done = 0; done < frames; done += kBlock) {
        const int n = std::min(kBlock, frames - done);
        const float dt = (float)n / kRate;
        S->now += dt;
        updateLoops(dt);
        updateSirens(c.sirens);
        updateEngines(c.engines, dt);
        updateGenerators(c.generators);
        updateFirePools();
        updatePools(S->gpools, S->gpoolVoice, 2, "giant_pool", Ev::GiantPool, 0.4, 3.0);
        for (Voice& v : S->voices) if (v.alive && v.moving) updateMoving(v, dt);
        S->music.update(dt);
        for (Voice& v : S->voices) if (v.alive && !v.loop) spatialise(v);
        if (out) { mix(n); std::memcpy(out + (size_t)done * 2, S->mixBuf.data(), (size_t)n * 2 * sizeof(float)); }
        else {
            S->music.advance(n);
            for (Voice& v : S->voices) if (v.alive && !v.loop) { v.pos += (uint32_t)n; if (v.pos >= v.clip->frames) v.alive = false; }
        }
    }
}

void takeControl() {   // copy the game thread's control block and commands (short lock)
    SDL_LockMutex(S->lock);
    S->ctlAudio = S->ctl;
    S->ctl.steps = 0;
    S->cmdsAudio.insert(S->cmdsAudio.end(), S->cmds.begin(), S->cmds.end());
    S->cmds.clear();
    SDL_UnlockMutex(S->lock);
}

void SDLCALL audioCallback(void*, SDL_AudioStream* stream, int additional, int) {
    if (additional <= 0) return;
    const int frames = (additional + 7) / 8;   // stereo float
    static thread_local std::vector<float> buf;
    buf.assign((size_t)frames * 2, 0.f);
    takeControl();
    process(frames, buf.data());
    SDL_PutAudioStreamData(stream, buf.data(), frames * 8);
}

void push(const State::Cmd& c) {
    SDL_LockMutex(S->lock);
    if (S->cmds.size() < 4096) S->cmds.push_back(c);
    SDL_UnlockMutex(S->lock);
}

} // namespace

bool decodeOggStereo48k(const std::string& path, std::vector<int16_t>& pcm, uint64_t& frames) {
    Clip c;
    if (!loadOgg(path, c)) return false;
    pcm.swap(c.s); frames = c.frames;
    return true;
}

const char* evName(Ev e) { return (size_t)e < (size_t)Ev::Count ? kEvNames[(size_t)e] : "?"; }
const Stats& stats() { static Stats empty; return S ? S->st : empty; }
bool enabled() { return S && S->enabled; }

bool init(const std::string& assetsRoot, bool on, bool headless) {
    S = new State();
    for (int& v : S->loopVoice) v = -1;
    S->enabled = on; S->st.enabled = on;
    S->lock = SDL_CreateMutex();
    if (!on) { SDL_Log("audio: disabled (--no-audio)"); return true; }
    if (headless) SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    loadBank(assetsRoot);
    S->music.load((std::filesystem::path(assetsRoot).parent_path() / "music").string(), kRate);
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        SDL_Log("audio: SDL audio init failed (%s); events are still counted", SDL_GetError());
    } else {
        SDL_AudioSpec spec{SDL_AUDIO_F32, 2, kRate};
        S->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audioCallback, nullptr);
        if (S->stream) { SDL_ResumeAudioStreamDevice(S->stream); S->st.deviceOpen = true; }
        else SDL_Log("audio: cannot open playback device (%s)", SDL_GetError());
        const char* d = SDL_GetCurrentAudioDriver();
        S->st.driver = d ? d : "none";
    }
    SDL_Log("audio: driver %s, device %s, %d sounds / %d clips from %s (mixing on the audio thread)", S->st.driver.c_str(),
            S->st.deviceOpen ? "open" : "closed", S->st.sounds, S->st.clips, assetsRoot.c_str());
    return true;
}

void emit(Ev e, V3 pos, float intensity) { emit(e, pos, intensity, V3{}, 0.f); }

void emit(Ev e, V3 pos, float intensity, V3 vel, float seconds) {
    if (!S || (size_t)e >= (size_t)Ev::Count) return;
    ++S->st.emitted[(size_t)e];
    static const bool cueLog = TTZ_DEV_ENV("TTZ_CUELOG") != nullptr;   // R19 #8: log every sound event and what plays
    if (cueLog && e != Ev::Footstep) {
        const bool silent = e == Ev::DayNight || e == Ev::AlertAttack || e == Ev::AlertBreach || e == Ev::AlertAmmo || e == Ev::AlertCasualty;
        SDL_Log("audio-event %s -> %s at %.1f %.1f", kEvNames[(size_t)e], silent ? "(silent)" : kMap[(size_t)e].sound, pos.x, pos.z);
    }
    if (!S->enabled) return;
    if (e == Ev::Footstep) { SDL_LockMutex(S->lock); ++S->ctl.steps; SDL_UnlockMutex(S->lock); return; }
    push({State::Cmd::Emit, e, -1, pos, intensity, vel, seconds});
}

void ui(const char* name) {
    if (!S) return;
    static const bool uiLog = TTZ_DEV_ENV("TTZ_CUELOG") != nullptr;
    if (uiLog) SDL_Log("audio-ui %s", name);
    ++S->st.uiPlayed;
    if (!S->enabled) return;
    const int si = findSound(name);   // the bank is read-only after init
    if (si < 0) { ++S->st.missing; return; }
    push({State::Cmd::Ui, Ev::Count, si, {}, 1.f});
}

void uiAction(const std::string& id, bool ok) {
    if (!ok) { ui("ui_refused"); return; }
    if (id.rfind("unit.", 0) == 0) {   // squad cards: per-class chirp
        const std::string c = id.substr(5);
        const std::string n = "ui_squad_" + std::string(c == "rifle" ? "rifle" : c == "mg" ? "mg" : c == "sniper" ? "sniper" : c == "engineer" ? "engineer" : "flame");
        ui(n.c_str()); return;
    }
    if (id == "sel.garrison") { ui("ui_order_garrison"); return; }
    if (id == "sel.burn") { ui("ui_order_attack"); return; }
    if (id.rfind("sel.", 0) == 0) { ui("ui_order_move"); return; }
    ui("ui_select");
}

#define TTZ_CTL(stmt) do { if (!S) break; SDL_LockMutex(S->lock); stmt; SDL_UnlockMutex(S->lock); } while (0)
void setHorde(uint32_t live) { TTZ_CTL(S->ctl.live = live); }
void setHordeNear(uint32_t n) { TTZ_CTL(S->ctl.hordeNear = n); }
void setSirens(const std::vector<V3>& positions) { TTZ_CTL(S->ctl.sirens = positions); }
void setEngines(const std::vector<EngineState>& engines) { TTZ_CTL(S->ctl.engines = engines); }
void setGenerators(const std::vector<V3>& positions) { TTZ_CTL(S->ctl.generators = positions); }
void setBusVolume(Bus b, float v) { if ((size_t)b < (size_t)Bus::Count) TTZ_CTL(S->ctl.busUser[(size_t)b] = std::clamp(v, 0.f, 2.f)); }
float getBusVolume(Bus b) { return S && (size_t)b < (size_t)Bus::Count ? S->ctl.busUser[(size_t)b] : 1.f; }
void setMasterVolume(float v) { TTZ_CTL(S->ctl.master = 0.9f * std::clamp(v, 0.f, 2.f)); }
float getMasterVolume() { return S ? S->ctl.master / 0.9f : 1.f; }
void setMusicVolume(float v) { TTZ_CTL(S->ctl.musicVol = std::clamp(v, 0.f, 2.f)); }
void setMusicIntensity(float v) { TTZ_CTL(S->ctl.musicOverride = v); }
float musicIntensity() { return S ? S->music.intensity() : 0.f; }
void setNight(bool night) {
    if (!S) return;
    if (night != S->nightMain && S->mainNow > 1.0) emit(Ev::DayNight, S->ctl.lis);
    S->nightMain = night;
    TTZ_CTL(S->ctl.night = night);
}

void frame(V3 camTarget, float camHeight, float camYaw, float dt) {
    if (!S || !S->enabled) return;
    dt = std::clamp(dt, 0.f, 0.25f);
    S->mainNow += dt;
    TTZ_CTL(S->ctl.lis = camTarget; S->ctl.camH = camHeight; S->ctl.yaw = camYaw);
    if (!S->stream) {   // no device: run the audio world here (same code, no mixing)
        takeControl();
        process((int)(dt * kRate), nullptr);
    }
}

void shutdown() {
    if (!S) return;
    if (S->stream) { SDL_DestroyAudioStream(S->stream); S->stream = nullptr; }   // stops the audio thread first
    const Stats& s = S->st;
    std::string line;
    for (size_t i = 0; i < (size_t)Ev::Count; ++i)
        if (s.emitted[i]) { line += kEvNames[i]; line += '='; line += std::to_string(s.emitted[i]); line += ' '; }
    SDL_Log("audio: stats enabled=%d driver=%s device=%d sounds=%d clips=%d started=%llu ui=%llu rateLimited=%llu culledFar=%llu "
            "stolen=%llu dropped=%llu missing=%llu peakVoices=%d mixedSec=%.1f stolenImportant=%llu droppedImportant=%llu", (int)s.enabled, s.driver.c_str(), (int)s.deviceOpen,
            s.sounds, s.clips, (unsigned long long)s.started, (unsigned long long)s.uiPlayed, (unsigned long long)s.rateLimited,
            (unsigned long long)s.culledFar, (unsigned long long)s.stolen, (unsigned long long)s.dropped, (unsigned long long)s.missing,
            s.peakVoices, s.framesMixed / (double)kRate, (unsigned long long)s.stolenImportant, (unsigned long long)s.droppedImportant);
    SDL_Log("audio: events %s", line.empty() ? "(none)" : line.c_str());
    if (S->music.loaded()) {
        std::string m;
        for (const MusicTrack& t : S->music.tracks()) { char b[96]; std::snprintf(b, sizeof(b), "%s=%.1fs ", t.id.c_str(), t.secondsPlayed); m += b; }
        SDL_Log("audio: music %sactive=%s", m.c_str(), S->music.tracks()[(size_t)S->music.activeTrack()].id.c_str());
    }
    if (S->enabled) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    if (S->lock) SDL_DestroyMutex(S->lock);
    delete S; S = nullptr;
}

} // namespace ttz::audio
