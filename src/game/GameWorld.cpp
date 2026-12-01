// GameWorld: integration of the gameplay modules (WS-D owns this file). Tick order: see GameWorld.h.
#include "game/GameWorld.h"
#include "game/GiantsCombat.h"
#include "game/Runners.h"   // R20 HUD adapter (runnersClosing)
#include "audio/GameAudioBridge.h"   // [SOUND HOOK]
#include "audio/Audio.h"             // [SOUND HOOK] sirens

#include "app/App.h"
#include "game/BuildingGame.h"
#include "debug/Profiler.h"
#include "lab/MilitaryAssets.h"

#include "city/Json.h"

#include <SDL3/SDL.h>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <ctime>

namespace ttz::game {
// 14e structures + fuel (StructuresGame.cpp: App side of Structures / FuelLogistics)
void installStructures(GameWorld& w, AppState& app);
void installStructureHover(GameWorld& w);
bool structureCommand(GameWorld& w, AppState& app, const Command& c);
uint32_t fuelCarAt(GameWorld& w, AppState& app, float x, float z, float r, Obb& box);   // R19 #7 (StructuresGame.cpp)
void drawStructures(MilitaryRenderer& mil, GameWorld& w, float frameDt);
// [VEHICLES HOOK] 14f vehicles (VehiclesGame.cpp)
void installVehicles(GameWorld& w, AppState& app);
bool vehicleInsidePose(GameWorld& w, uint32_t soldier, float alpha, V3& pos, float& yaw);   // [VEHICLES HOOK] R20
bool vehicleCommand(GameWorld& w, AppState& app, const Command& c);
void drawVehicles(MilitaryRenderer& mil, GameWorld& w, float frameDt);
void drawGiantsDebug(MilitaryRenderer& mil, GameWorld& w, float frameDt);   // Giants G1 debug boxes (GiantRender.cpp)

namespace {
// Clip timings for the deploy / crate timelines from the approved clips (Deploy / Logistics stay library-free so the
// headless self-test can link them without the renderer).
void timingFromLibrary(const MilitaryLibrary& lib, DeployTiming& t, Logistics& lg) {
    static const char* cls[4] = {"rifleman", "mg", "sniper", "flamer"};   // flamer: approved specialist assets (14d)
    for (int c = 0; c < 4; ++c) {
        t.variants[(size_t)c].clear();
        for (size_t i = 0; i < lib.infantry.size(); ++i) if (lib.infantry[i].cls == cls[c]) t.variants[(size_t)c].push_back((int)i);
        for (const MilKeyClip& k : lib.keyClips) {
            if (k.cls != cls[c]) continue;
            if (k.action == "para_descent" && k.descentSpeed > 0.5f) t.descentSpeed[(size_t)c] = k.descentSpeed;
            if (k.action == "para_land") t.landDuration[(size_t)c] = k.duration;
            if (k.action == "para_recover") t.recoverDuration[(size_t)c] = k.duration;
        }
    }
    for (const MilKeyClip& k : lib.keyClips) {
        if (k.cls != "crate") continue;
        if (k.action == "descent" && k.descentSpeed > 0.5f) t.crateDescentSpeed = k.descentSpeed;
        if (k.action == "land") t.crateLandDuration = k.duration;
    }
    lg.crateDescentSpeed = t.crateDescentSpeed;
    lg.crateLandDuration = t.crateLandDuration;
}
} // namespace

bool GameWorld::init(AppState& app, const GameOptions& opt) {
    opt_ = opt;
    app_ = &app;
    std::string err;
    if (!cfg_.load(opt.balancePath, &err)) SDL_Log("game: %s (using built-in UNAPPROVED defaults)", err.c_str());
    SDL_Log("game: balance %s (%s)", opt.balancePath.c_str(), cfg_.status.c_str());
    {   // R21: gun Humvee turret ammo (balance.json "gunHumvee", UNAPPROVED); missing keys keep VehicleConfig's defaults
        std::ifstream f(opt.balancePath);
        std::stringstream ss; ss << f.rdbuf();
        const std::string text = ss.str();
        json::Value root;
        json::Parser ps(text);
        if (!text.empty() && ps.parse(root) && root["gunHumvee"].type == json::Value::Object) {
            const json::Value& g = root["gunHumvee"];
            VehicleConfig& C = vehicles_.cfg;
            auto rd = [&](const char* k, float& v) { if (g.has(k)) v = (float)g[k].n(v); };
            float mag = (float)C.turretMagazine, res = (float)C.turretReserve;
            rd("magazine", mag); rd("reserve", res);
            C.turretMagazine = std::max(1, (int)mag); C.turretReserve = std::max(0, (int)res);
            rd("reloadTime", C.turretReload); rd("lowAmmoFraction", C.turretLowAmmo);
            rd("resupplyReach", C.turretResupplyReach); rd("collectTime", C.turretCollectTime);
        }
    }
    if (!horde_.init(app.gpu, app.sim)) return false;
    horde_.setAwarenessRadius(cfg_.threat.awarenessRadius);
    horde_.setAttackReach(cfg_.threat.attackReach);
    horde_.setThreatRadius(ai_.tuning.scanRadius);   // exact nearest-zombie lists for targeting
    horde_.setSync(opt.syncReadback);
    {   // R19 #2: soldier zombies (risen soldiers) armour / crit / helmet / speed on the GPU (sim_predict)
        const ReanimationConfig& rc = cfg_.reanimation;
        app.sim.setSoldierZombie(std::clamp(rc.armour, 0.05f, 1.f), std::clamp(rc.critChance, 0.f, 1.f), std::clamp(rc.helmetDeflect, 0.f, 1.f),
                                 std::clamp(rc.speedMul, 0.25f, 3.f));
    }
    {   // R20 runner zombies (sim_spawn share, sim_predict sprint / hearing, attack reach; balance.json "runner")
        const RunnerConfig& rn = cfg_.runner;
        app.sim.setRunner(rn.enabled && rn.rarity >= 1.f ? 1.f / rn.rarity : 0.f, std::clamp(rn.sprint, 0.5f, 12.f),
                          std::clamp(rn.hearingMul, 1.f, 5.f), std::clamp(rn.attackReach, 0.1f, 3.f));
    }
    if (vertical_.init(app.gpu, app.sim, horde_)) {   // B3b: building-local zombie navigation (GAME_DESIGN 7)
        horde_.setVertical(true);
        vertical_.setSync(opt.syncReadback);
        vertical_.cfg = cfg_.vertical;
        vertical_.awareness = cfg_.threat.awarenessRadius;
        BuildingRegistry& reg = buildings_.registry();
        vertical_.buildings = &reg.all();
        vertical_.lookup = [&reg](float x, float z) { return reg.at(x, z); };
        vertical_.damageBarricade = [&reg](BuildingId b, uint16_t op, float dmg) { reg.damageBarricade(b, op, dmg); };
        vertical_.setZombieCounts = [&reg](BuildingId b, int in, int roof, const int16_t* pf, int n) { reg.setZombieCounts(b, in, roof, pf, n); };
    } else SDL_Log("game: vertical horde unavailable (game_vertical pipeline)");
    bhorde_.cfg = cfg_.horde; bhorde_.enabled = opt.script.empty(); bhorde_.surface = [this](float x, float z) { return nav_.ready() ? nav_.surface(x, z) : NAN; };   // R16 #13 (scripts: opt-in, `hordes on`)
    fort_.init(app, cfg_);                                     // B2: walls, territory, containers as obstacles
    setWallEnvBuildings(&buildings_.registry());              // 14e: exact facades for wall sealing
    if (gas_.init(app.gpu, app.sim)) {                         // 14d: corpse rot gas + flame fire
        gas_.configure(cfg_.rot, cfg_.flame);
        gas_.setSync(opt.syncReadback);
        ctx_.gas = &gas_;
    } else SDL_Log("game: corpse gas unavailable (game_gas pipelines)");
    ctx_.flame = &flame_;
    rebuildNav(app);
    economy_.reset(cfg_);
    progression_.reset(cfg_.progression, app.opt.count < 0);   // owner R16 #10 / #15: density-populated game only
    ctx_.cfg = &cfg_;
    ctx_.soldiers = &soldiers_;
    ctx_.squads = &squads_;
    ctx_.nav = &nav_;
    ctx_.horde = &horde_;
    ctx_.animator = &animator_;
    ctx_.economy = &economy_;
    ctx_.progression = &progression_;   // [UI HOOK] HUD day counter
    ctx_.vehicles = &vehicles_;         // [UI HOOK] HUD vehicle panel
    ctx_.logistics = &logistics_;
    ctx_.deploy = &deploy_;
    ctx_.registry = &buildings_.registry();
    ctx_.walls = &fort_.walls();
    ctx_.territory = &fort_.territory();
    ctx_.engineers = &engineers_;                              // 14d: construction radius, jobs, car clearing
    engineers_.ai = &ai_;
    engineers_.removeVehicle = [&app](uint32_t v) { app.vehicles.removeVehicle(v); };
    // owner r16 #6 / #7: the first parked car on a line (shots, flame cone), and setting one on fire (fuse -> blast)
    auto carOnLine = [&app](V3 a, V3 b) -> uint32_t {
        const float L = std::hypot(b.x - a.x, b.z - a.z);
        for (float t = 1.0f; t < L - 0.8f; t += 0.6f) {
            const float x = a.x + (b.x - a.x) * t / L, z = a.z + (b.z - a.z) * t / L;
            const uint32_t v = app.vehicles.parkedAt(x, z, 0.3f);
            if (v != UINT32_MAX) return v;
        }
        return UINT32_MAX;
    };
    auto igniteCar = [&app](uint32_t v) -> bool {
        if (v >= app.vehicles.count()) return false;
        Vehicle& c = app.vehicles.vehicle(v);
        if (c.removed || c.drained || c.state == VehState::Burning || c.state == VehState::Wrecked) return false;
        c.state = VehState::Burning;
        c.fuse = 1.5f;
        return true;
    };
    giants_.init(*this, app, opt.balancePath);                 // Giants (session B)
    combat_.carOnLine = carOnLine; combat_.igniteCar = igniteCar;
    ai_.igniteCar = igniteCar;
    // owner r18 #6: burning cars (about to explode) are danger zones; posted / boarded soldiers take no blast damage
    ai_.dangerZones = [&app](std::vector<V3>& out) {
        for (uint32_t i = 0; i < app.vehicles.count() && out.size() < 32; ++i) {
            const Vehicle& c = app.vehicles.vehicle(i);
            if (c.state == VehState::Burning && !c.removed) out.push_back({c.p[0], c.p[1], c.p[2]});
        }
    };
    combat_.sheltered = [this](uint32_t i) { return vehicles_.inside(i) || soldiers_.post[i] != POST_NONE; };
    // r17: engineers repair damaged Humvees (EngineerAI external jobs, owner 3)
    engineers_.vehicleJobs = [this](const GameContext&, std::vector<EngineerAI::ExternalJob>& out) {
        const VehicleConfig& C = vehicles_.cfg;
        for (const GameVehicle& v : vehicles_.all()) {
            if (v.phase != VehiclePhase::Ready || v.hp <= 0.f || v.hp >= C.hp || v.driving) continue;
            const bool ordered = engineers_.vehicleOrdered(v.id);
            if (!ordered && !engineers_.vehicleInRepair(v.id) && v.hp >= 0.9f * C.hp) continue;   // below 90 %, then kept until full
            EngineerAI::ExternalJob j;
            j.owner = 3; j.id = (uint32_t)v.id; j.repair = true; j.anim = 3;
            j.box.cx = v.pos.x; j.box.cz = v.pos.z; j.box.hx = 0.5f * vehicles_.def.width; j.box.hz = 0.5f * vehicles_.def.length; j.box.yaw = v.yaw;
            j.box.top = vehicles_.def.height;
            j.progress = std::clamp(v.hp / C.hp, 0.f, 0.999f);
            j.time = std::max(1.f, C.repairTime);
            j.urgency = 1.f - j.progress;
            out.push_back(j);
        }
    };
    engineers_.vehicleWork = [this](GameContext&, const EngineerAI::ExternalJob& j, float add) {
        GameVehicle* v = vehicles_.get((int)j.id);
        if (!v || v->phase != VehiclePhase::Ready || v->hp <= 0.f) return 1.f;
        const float mx = vehicles_.cfg.hp;
        v->hp = std::min(mx, v->hp + add * mx);
        return v->hp >= mx ? 1.f : v->hp / mx;
    };
    flame_.carOnLine = carOnLine; flame_.igniteCar = igniteCar;
    buildings_.addObstacle = [&app](float cx, float cz, float hx, float hz, float yaw, float top) { return app.vehicles.addObstacle(cx, cz, hx, hz, yaw, top); };
    buildings_.carNear = [&app](float x, float z, float r) { return app.vehicles.parkedAt(x, z, r) != UINT32_MAX; };
    buildings_.carBoxes = [&app](float x0, float z0, float x1, float z1, std::vector<std::array<float, 5>>& o) {   // parkedAt's set
        o.clear();
        for (uint32_t i = 0; i < app.vehicles.count(); ++i) {
            const Vehicle& v = app.vehicles.vehicle(i);
            if (v.removed || v.active || v.health < -1e8f || v.p[0] < x0 - 8.f || v.p[0] > x1 + 8.f || v.p[2] < z0 - 8.f || v.p[2] > z1 + 8.f) continue;
            float cx, cz, hx, hz, yaw;
            app.vehicles.groundBox(i, cx, cz, hx, hz, yaw);
            o.push_back({cx, cz, hx, hz, yaw});
        }
    };
    buildings_.removeObstacle = [&app](uint32_t id) { app.vehicles.removeObstacle(id); };
    buildings_.bakedTop = [&app](float x, float z) { return app.vehicles.groundAt(x, z); };
    buildings_.propBoxes = [&app](float x0, float z0, float x1, float z1, std::vector<std::array<float, 5>>& o) { app.cityRenderer.propBoxes(x0, z0, x1, z1, o); };
    buildings_.resident = [&app](float x0, float z0, float x1, float z1) { return app.vehicles.windowCovers(x0, z0, x1, z1); };
    ai_.workHook = [this](GameContext& c, uint32_t i) { return engineers_.work(c, i); };
    // move-to-while-firing: tower ladder walks, Humvee boarding (SoldierAI::commitMove)
    structures_.commitMove = vehicles_.commitMove = [this](SoldierId s, V3 to) { ai_.commitMove(ctx_, s, to); };
    structures_.clearMove = vehicles_.clearMove = [this](SoldierId s) { ai_.clearMove(s); };
    ai_.workFirstHook = [this](const GameContext& c, uint32_t i, V3 t, float d) { return engineers_.keepWorking(c, i, t, d); };
    installStructures(*this, app);                             // 14e: tower / generator / light / fuel jobs, car fuel, UI
    installVehicles(*this, app);                               // [VEHICLES HOOK] 14f
    abilities_.init(*this);                                    // R20 abilities + the HUD hooks (UiR20.h)
    installAbilityHooks(*this);
    // R20 HUD (src/game/UiR20.h): runners closing on a squad (B: game/Runners.h runnersClosing, harvested runner list)
    ui_.giants.list = [this](const GameContext&, std::vector<UiGiant>& out) {   // giants (B) -> HUD (E)
        std::vector<GiantHudRow> rows;
        giantsHudList(giants_, rows);
        for (const GiantHudRow& r : rows) {
            if (!r.alive && !r.dying) continue;
            UiGiant g;
            g.id = (int)r.id; g.tier = std::clamp(r.tier, 1, 3); g.name = r.name;
            g.height = giantSpec((GiantTier)g.tier).h; g.pos = {r.head.x, r.head.y - g.height, r.head.z};   // bar at pos + 1.06 height
            g.hp = r.hp; g.hpMax = r.hpMax; g.sacs = r.sacs; g.sacsMax = r.sacsMax; g.dying = r.dying;
            out.push_back(g);
        }
    };
    ui_.r20.runners.closing = [](const GameContext& c, UiRunnerAlert& o) { RunnerAlert a; if (!runnersClosing(c, a)) return false; o.count = a.count; o.nearest = a.nearest; o.distance = a.distance; return true; };
    ctx_.events = &events_;
    ctx_.animEvents = &animEvents_;
    if (!opt.script.empty()) {
        if (!script_.load(opt.script, &err)) { SDL_Log("game: script: %s", err.c_str()); return false; }
        SDL_Log("game: script %s", opt.script.c_str());
    }
    if (!render_.init(app)) SDL_Log("game: soldier renderer unavailable");
    if (ctx_.gas && !gasRender_.init(app, gas_)) SDL_Log("game: gas renderer unavailable");
    render_.insidePose = [this](uint32_t i, float al, V3& pos, float& yaw) { return vehicleInsidePose(*this, i, al, pos, yaw); };   // [VEHICLES HOOK] R20 gunner
    render_.extraDraw = [this](MilitaryRenderer& mil, float fdt) { fort_.draw(mil, ctx_, fdt); drawBuildingProps(mil, ctx_, buildings_, app_); drawStructures(mil, *this, fdt); drawVehicles(mil, *this, fdt); drawAbilities(mil, *this, fdt);
        drawGiants(mil, giants_.fx(), tickAlpha()); giantFxDraw(mil, giants_.fx(), *app_, fdt); drawGiantsDebug(mil, *this, fdt); };   // [GIANT ASSETS] giants (GiantsGame.cpp); G1 debug boxes (off by default)
    // B3a buildings: BLDG records of the tiles under the window, UI hooks, hospital seeking (SoldierAI hook)
    syncBuildings(app, buildings_, fort_.navHeights(app), cfg_, [this, &app](const TileCPU& t) { fuel_.lots.addTile(t, app.city.materials); });
    // R21: the lot cars of tiles a window move exposes are found on the sim window's worker (LotCars::scan is pure)
    app.simWindow.setPrefetchHook([mats = app.city.materials](TileCPU& t) { t.derived = LotCars::scan(t, mats); });
    installBuildingUI(ui_, buildings_);
    ai_.medicalSeek = [this](GameContext& c, uint32_t i) { return buildings_.medicalSeek(c, i); };
    render_.droppedWeapons = &reanim_.weapons();
    render_.reanimation = &reanim_;
    if (const MilitaryLibrary* lib = render_.library()) {
        animator_.init(*lib);
        animator_.configure(cfg_);   // fire / reload clip rates matched to the weapon stats
        timingFromLibrary(*lib, deploy_.timing, logistics_);
        {   // 14d engineers: approved "engineer" infantry when it exists, else the placeholder rifleman variant (never a rifleman)
            DeployTiming& t = deploy_.timing;
            std::vector<int> approved, placeholder;
            for (size_t i = 0; i < lib->infantry.size(); ++i) {
                if (lib->infantry[i].cls == "engineer") approved.push_back((int)i);
                else if (lib->infantry[i].variant.find("Engineer") != std::string::npos) placeholder.push_back((int)i);
            }
            t.engineerVariants = approved.empty() ? placeholder : approved;
            std::vector<int>& rv = t.variants[(size_t)SoldierClass::Rifleman];
            rv.erase(std::remove_if(rv.begin(), rv.end(), [&](int i) { return lib->infantry[(size_t)i].variant.find("Engineer") != std::string::npos; }), rv.end());
        }
        // 14d flamethrowers: the approved "flamer" infantry (specialists.json); the rifleman placeholder only if absent
        if (deploy_.timing.variants[(size_t)SoldierClass::Flamethrower].empty()) FlameAI::usePlaceholderAssets(deploy_.timing);
        SDL_Log("game: deploy timeline from clips: descent %.1f m/s, land %.2f s, recover %.2f s; crate %.1f m/s",
                deploy_.timing.descentSpeed[0], deploy_.timing.landDuration[0], deploy_.timing.recoverDuration[0], deploy_.timing.crateDescentSpeed);
    }
    // the sandbox has no gameplay tools in --game, and no scenario goal: zombies mill about until noise / soldiers draw them
    app.sim.setGoals({});
    // the first-play tip ("Deploy a squad", HudBar drawTips) gives the opening instruction
    SDL_Log("game: --game mode ready (Milestone B1)");
    return true;
}

void GameWorld::shutdown(AppState& app) {
    app.simWindow.setPrefetchHook({});
    if (navThread_.joinable()) navThread_.join();
    navNext_.reset();
    navBuilding_ = false;
    shutdownBuildingRender(app);   // B3a / 14e garrison window rooms
    gasRender_.shutdown(app);
    gas_.shutdown();
    render_.shutdown(app);
    fort_.shutdown();
    vertical_.shutdown();
    horde_.shutdown();
}

void GameWorld::rebuildNav(AppState& app, const std::vector<float>* heights) {
    const Sandbox& sb = app.sandbox;
    const std::vector<float>& h = heights ? *heights : fort_.navHeights(app);   // sim heights, gate passages lowered (B2)
    if (h.size() != (size_t)sb.gridW * (size_t)sb.gridH) return;
    nav_.setMask(fort_.navMask());                     // 14e: car roofs / wall tops never walkable, blueprints reserved
    nav_.build(h, sb.gridW, sb.gridH, sb.originX, sb.originZ, sb.cellSize);
    nav_.setShotHeights(app.vehicles.simHeights());   // rounds stop at the zombies' grid (gates included)
    navOx_ = sb.originX; navOz_ = sb.originZ;
    navDirty_ = false;
    navBuiltAt_ = ctx_.time;
}

void GameWorld::startNavBuild(AppState& app, const std::vector<float>& h) {
    if (navBuilding_) finishNavBuild(app);   // a move while the previous grid is still building (rare): wait for it
    const Sandbox& sb = app.sandbox;
    if (h.size() != (size_t)sb.gridW * (size_t)sb.gridH) { rebuildNav(app, &h); return; }
    navNext_ = std::make_unique<NavGrid>();
    navNext_->setMask(fort_.navMask());
    navNextReady_.store(false);
    navBuilding_ = true;
    navThread_ = std::thread([n = navNext_.get(), h = h, shot = app.vehicles.simHeights(), gw = sb.gridW, gh = sb.gridH, ox = sb.originX,
                              oz = sb.originZ, cell = sb.cellSize, ready = &navNextReady_] {
        n->build(h, gw, gh, ox, oz, cell);
        n->setShotHeights(shot);
        ready->store(true, std::memory_order_release);
    });
    navOx_ = sb.originX; navOz_ = sb.originZ;
    navDirty_ = false;
    navBuiltAt_ = ctx_.time;
}

void GameWorld::finishNavBuild(AppState& app) {
    if (!navBuilding_) return;
    navThread_.join();
    nav_.adoptGrid(std::move(*navNext_));
    navNext_.reset();
    navBuilding_ = false;
    nav_.setMask(fort_.navMask());   // blueprint reservations changed meanwhile (patchNav sets them on the live grid)
}

bool GameWorld::handleEvent(AppState& app, const SDL_Event& e) { return ui_.handleEvent(app, ctx_, e, commands_); }

void GameWorld::applyCommands(AppState& app) {
    commands_.take(applying_);
    for (const Command& c : applying_) {
        switch (c.type) {
        case CommandType::Select: ui_.selection().squads = c.squads; break;
        case CommandType::RepairVehicle: {   // r17: engineers repair the Humvee at pos (player job)
            const int vid = vehicles_.at(c.pos.x, c.pos.z, 2.f);
            GameVehicle* v = vid >= 0 ? vehicles_.get(vid) : nullptr;
            const char* why = nullptr;
            if (!v || v->phase != VehiclePhase::Ready) ui_.notify("No vehicle there", true, ctx_.time);
            else if (v->hp >= vehicles_.cfg.hp) ui_.notify("The vehicle is not damaged", false, ctx_.time);
            else if (!engineers_.orderVehicleRepair(ctx_, v->id, v->pos, &why)) ui_.notify(std::string("Repair: ") + (why ? why : "refused"), true, ctx_.time);
            break;
        }
        case CommandType::ShootCar:     // owner r16 #15: right-click a car -> "Shoot to destroy" / "Take fuel"
        case CommandType::TakeFuel: {
            Obb box;
            const uint32_t v = c.type == CommandType::TakeFuel ? fuelCarAt(*this, app, c.pos.x, c.pos.z, 3.f, box)   // R19 #7: lot cars too
                                                               : app.vehicles.parkedAt(c.pos.x, c.pos.z, 3.f);
            if (v == UINT32_MAX) { ui_.notify("No car there", true, ctx_.time); break; }
            if (c.type == CommandType::ShootCar) app.vehicles.groundBox(v, box.cx, box.cz, box.hx, box.hz, box.yaw);
            const V3 car{box.cx, c.pos.y, box.cz};
            for (const SquadId& id : c.squads) {
                Squad* s = squads_.get(id);
                if (!s) continue;
                if (c.type == CommandType::ShootCar) { if (!ai_.orderShootCar(ctx_, id, v, car)) ui_.notify("This squad cannot shoot cars", true, ctx_.time); continue; }
                std::vector<uint32_t> mem;
                for (const SoldierId& m : s->members) if (soldiers_.valid(m)) mem.push_back(m.index);
                const char* why = nullptr;
                if (!fuel_.takeFuel(ctx_, structures_, v, car, mem, &why)) ui_.notify(std::string("Take fuel: ") + (why ? why : "refused"), true, ctx_.time);
            }
            break;
        }
        case CommandType::Move:
        case CommandType::Stop:
            if (c.type == CommandType::Move && vehicles_.handleMove(ctx_, c.squads, c.pos)) break;   // [VEHICLES HOOK] squads aboard drive
            for (const SquadId& id : c.squads)
                if (Squad* s = squads_.get(id)) {
                    s->order.active = c.type == CommandType::Move;
                    s->order.dest = c.type == CommandType::Move ? c.pos : s->order.dest;
                    if (c.type == CommandType::Move) { s->order.facing = c.facing; s->order.run = c.run; s->order.walk = c.walk && !c.run; }
                    ++s->order.serial;
                }
            break;
        case CommandType::BuySquad: {   // 2: confirm -> charge once -> drop (an invalid spot is refused without charge)
            DropPlan plan = deploy_.plan(ctx_, c.squadType, c.pos);
            const char* what = c.squadType == SquadType::Rifle ? "rifle squad" : c.squadType == SquadType::MachineGun ? "mg squad"
                             : c.squadType == SquadType::Flamethrower ? "flamethrower squad" : c.squadType == SquadType::Engineer ? "engineer squad" : "sniper";
            if (!plan.valid) { ++refused_; ui_.notify(std::string("Drop refused: ") + plan.reason, true, ctx_.time); break; }
            if (!economy_.spend(plan.price, what, ctx_.time)) { ++refused_; ui_.notify("Not enough funding", true, ctx_.time); break; }
            SquadId id = deploy_.execute(ctx_, c.squadType, plan);
            if (id.index >= squadStarts_.size()) squadStarts_.resize(id.index + 1);
            if (const Squad* s = squads_.get(id)) {
                int ammo = 0;
                for (const SoldierId& m : s->members) ammo += soldiers_.mag[m.index] + soldiers_.reserve[m.index];
                squadStarts_[id.index].ammo = ammo;
                char t[96];
                std::snprintf(t, sizeof(t), "%s %u inbound%s", c.squadType == SquadType::Rifle ? "Rifle squad" : c.squadType == SquadType::MachineGun ? "MG squad"
                              : c.squadType == SquadType::Flamethrower ? "Flamethrowers" : c.squadType == SquadType::Engineer ? "Engineers" : "Sniper",
                              s->number, plan.rooftop ? " (rooftop drop)" : "");
                ui_.notify(t, false, ctx_.time);
            }
            break;
        }
        case CommandType::BuyContainer: {
            const char* why = "";
            if (!logistics_.canPlaceContainer(ctx_, c.pos, c.facing, &why) || !fort_.containerAllowed(ctx_, c.pos, &why)) { ++refused_; ui_.notify(std::string("Container refused: ") + why, true, ctx_.time); break; }
            if (!economy_.spend(cfg_.economy.containerPrice, "container", ctx_.time)) { ++refused_; ui_.notify("Not enough funding", true, ctx_.time); break; }
            logistics_.placeContainer(ctx_, c.pos, c.facing);
            ui_.notify("Ammo container placed", false, ctx_.time);
            break;
        }
        case CommandType::BuyAirdrop: {
            const char* why = "";
            if (!logistics_.canAirdrop(ctx_, c.pos, &why)) { ++refused_; ui_.notify(std::string("Airdrop refused: ") + why, true, ctx_.time); break; }
            if (!economy_.spend(cfg_.economy.airdropPrice, "airdrop", ctx_.time)) { ++refused_; ui_.notify("Not enough funding", true, ctx_.time); break; }
            logistics_.airdrop(ctx_, c.pos);
            ui_.notify("Ammo drop inbound", false, ctx_.time);
            break;
        }
        case CommandType::ClearCar: {   // 14d: engineers tow / dismantle a parked vehicle (charged once, then a job)
            const uint32_t v = app.vehicles.parkedAt(c.pos.x, c.pos.z, cfg_.engineer.carSearch);
            Obb b;
            if (v != UINT32_MAX) { app.vehicles.groundBox(v, b.cx, b.cz, b.hx, b.hz, b.yaw); b.top = 2.f; }
            const char* why = v == UINT32_MAX ? "no parked vehicle there" : engineers_.carOrdered(v) ? "already being cleared"
                            : !engineers_.inRange(ctx_, b.cx, b.cz) ? "outside engineer range" : nullptr;
            if (why) { ++refused_; ui_.notify(std::string("Clearing refused: ") + why, true, ctx_.time); break; }
            if (!economy_.spend(cfg_.engineer.carPrice, "clear car", ctx_.time)) { ++refused_; ui_.notify("Not enough funding", true, ctx_.time); break; }
            engineers_.orderCar(ctx_, v, b, &why);
            ui_.notify("Engineers: clearing the vehicle", false, ctx_.time);
            break;
        }
        case CommandType::UndoBuild: {
            std::string msg;
            ui_.notify(msg, !fort_.undo(ctx_, economy_, msg), ctx_.time);
            break;
        }
        case CommandType::BuildGate:
        case CommandType::BuildWall: {   // B2: plan (validated) -> charge once -> build; refused plans cost nothing
            std::string msg;
            if (!fort_.build(app, ctx_, c, economy_, msg)) { ++refused_; ui_.notify("Wall refused: " + msg, true, ctx_.time); break; }
            ui_.notify(msg, false, ctx_.time);
            break;
        }
        case CommandType::BuildStructure:
        case CommandType::AimStructure:
        case CommandType::OccupyTower:
        case CommandType::SiphonCar:
        case CommandType::Dismantle:   // owner R19 #6
            if (!structureCommand(*this, app, c)) ++refused_;   // 14e (StructuresGame.cpp)
            break;
        case CommandType::BuyVehicle:   // [VEHICLES HOOK] 14f
        case CommandType::BoardVehicle:
        case CommandType::UnloadVehicle:
        case CommandType::VehicleMode:
        case CommandType::VehicleClearCar:
            if (!vehicleCommand(*this, app, c)) ++refused_;
            break;
        case CommandType::CallAbility: {   // R20: plan (validated) -> charge once -> bomber run; refused orders cost nothing
            std::string why;
            const AbilityKind k = c.count == 1 ? AbilityKind::FlameBombard : AbilityKind::Bombard;
            if (!abilities_.order(k, c.pos, c.facing, &why)) { ++refused_; ui_.notify((k == AbilityKind::Bombard ? "Bombardment: " : "Flame bombardment: ") + why, true, ctx_.time); break; }
            ui_.notifyAt(k == AbilityKind::Bombard ? "Bomber inbound" : "Bomber inbound (incendiary)", false, ctx_.time, c.pos);
            break;
        }
        case CommandType::Spawn:
            app.sim.requestSpawn({c.pos.x - c.facing, c.pos.z - c.facing, c.pos.x + c.facing, c.pos.z + c.facing}, (uint32_t)c.count);
            break;
        }
    }
    applying_.clear();
}

namespace {
// r18: the weakest noise that wakes an infested building: gunfire (rifle 1.0, MG 1.6), flame (1.8), a Humvee in Fast
// mode (1.4); not quiet driving (0.15), landings (0.3), construction (0.4 / 0.8), crates (0.6), suppressed snipers (0.1)
constexpr float kWakeNoise = 0.9f;
}

const char* const GameWorld::kTickSectionNames[GameWorld::kTickSections] = {
    "orders+ai", "animator", "buildings", "structures+vehicles", "combat", "vertical", "bhorde", "postcombat+gas",
    "logistics", "fort", "economy+progression", "script", "audio"};

void GameWorld::tick(AppState& app) {
    const double t0 = nowMs();
    // B polish: per-section CPU (max since the last tickSectionsReset; spike hunting). Thread CPU time, not wall clock:
    // on a shared machine a preempted thread shows wall-clock spikes that are not game cost.
    auto cpuMs = []() { timespec ts{}; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts); return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6; };
    double tl = cpuMs();
    auto lap = [&](int k) {
        const double t = cpuMs();
        secLast_[k] = t - tl;
        secMax_[k] = std::max(secMax_[k], secLast_[k]);
        tl = t;
    };
    events_.shots.clear(); events_.kills.clear(); events_.noise.clear();   // per tick (fx: per frame, see preSim)
    animEvents_.clear();
    applyCommands(app);                                        // a
    horde_.takeKills(events_.kills);                           // b
    for (const KillEvent& k : events_.kills) economy_.creditKill(k, ctx_.time);
    abilities_.noteKills(events_.kills);                       // R20: kills in a bombed strip
    if (horde_.killsOverflowed() > overflowSeen_) {            // ring overflow: paid anonymously, never lost
        economy_.creditAnonymousKills(horde_.killsOverflowed() - overflowSeen_, ctx_.time);
        overflowSeen_ = horde_.killsOverflowed();
    }
    deploy_.tick(ctx_);                                        // c
    ui_.updateEndgame(ctx_);                                   // [UI ENDGAME HOOK] loss rule: everyone dead and broke
    buildings_.preAi(ctx_);                                    // c'' B3a: a new order releases garrisoned soldiers
    structures_.preAi(ctx_);                                   // c'' 14e: a new order brings tower posts down the ladder
    vehicles_.preAi(ctx_);                                     // [VEHICLES HOOK] 14f: passengers pinned, boarders
    engineers_.tick(ctx_);                                     // c3 14d: construction jobs -> engineer work spots
    ai_.tick(ctx_);                                            // d
    engineers_.postAi(ctx_);                                   // d2 14d: work clip for engineers at work
    flame_.tick(ctx_);                                         // d3 14d: flamethrowers seek / spray corpse piles
    reanim_.tick(ctx_, &animator_);                            // d': dead soldiers rise as zombies (GAME_DESIGN 14c)
    lap(0);
    for (uint32_t i = 0; i < (uint32_t)soldiers_.capacity(); ++i) {   // e
        if (!soldiers_.used[i]) continue;
        float root[3] = {0, 0, 0};
        animator_.tick(i, soldiers_.infantry[i], soldiers_.anim[i], ctx_.dt, animEvents_, root);
        const V3 before = soldiers_.pos[i];
        SoldierAnimator::applyRootMotion(soldiers_.pos[i], soldiers_.yaw[i], root);   // turns, para_land offset
        if ((root[0] != 0.f || root[1] != 0.f) && nav_.ready() && soldiers_.state[i] != SoldierState::Descending) {
            // committed root motion never carries a body off a roof edge or into a wall: keep it on the walkable surface
            V3& p = soldiers_.pos[i];
            if (!nav_.walkLine(before, p) && nav_.walkable(before.x, before.z)) { p.x = before.x; p.z = before.z; }
            p.y = nav_.surface(p.x, p.z);
        }
    }
    deploy_.onAnimEvents(ctx_);                                // c': touchdown / canopy_ground / weapon_draw of this tick
    lap(1);
    buildings_.tick(ctx_);                                     // e' B3a: capture, entering, posts pinned, hospital, barricades
    {
        std::vector<BuildingNotice> bn;
        buildings_.takeNotices(bn);
        for (const BuildingNotice& n : bn) ui_.notify(n.text, n.bad, ctx_.time);
    }
    lap(2);
    {   // 14e: towers (climb, posts, base pressure), generators / lights / noise, fuel carriers
        const float h = app.renderSettings.tod.hours;
        structures_.night = h >= 18.f || h < 6.f;
        structures_.tick(ctx_);
        fuel_.tick(ctx_, structures_);
        // r18 (owner: infested buildings wake on REAL player noise only): of the structures' noise only a collapse (3 s
        // event) wakes them, never the generator hum (recurring ~1 s pulses) or a structure finishing
        for (const NoiseEvent& n : structures_.noise()) { combat_.addNoise(n); if (n.duration >= 2.5f) bhorde_.noise(n); }
        structures_.noise().clear();
        vehicles_.tick(ctx_);                                  // [VEHICLES HOOK] 14f: airdrop, boarding, driving, noise
        for (const NoiseEvent& n : vehicles_.noise()) { combat_.addNoise(n); if (n.intensity >= kWakeNoise) bhorde_.noise(n); }   // Fast mode only
        vehicles_.noise().clear();
        { std::vector<Vehicles::Notice> vn; vehicles_.takeNotices(vn); for (const auto& n : vn) ui_.notifyAt(n.text, n.bad, ctx_.time, n.pos); }
        std::vector<StructureNotice> sn;
        structures_.takeNotices(sn);
        for (const StructureNotice& n : sn) ui_.notifyAt(n.text, n.bad, ctx_.time, n.pos);
        for (const auto& n : fuel_.notices()) ui_.notify(n.first, n.second, ctx_.time);
        fuel_.notices().clear();
        structures_.preCombat(ctx_, combat_.extraCapsules);
        vehicles_.preCombat(ctx_, combat_.extraCapsules, combat_.extraHits);   // [VEHICLES HOOK] 14f: body capsules, run-over rays
    }
    lap(3);
    giants_.tick(ctx_, (float)ctx_.dt);                       // Giants (session B): spawn / combat / movement / world hooks, poses
    giants_.fx().tick(ctx_);                                   // [GIANT FX] (D) events -> draw queue / audio, radiation pools hurt soldiers
    buildings_.preCombat(ctx_);
    abilities_.tick();                                         // R20 bomber runs, falling bombs, impacts (blasts reach Combat now)
    combat_.tick(ctx_);                                        // f (also j: uploads soldiers / hits / attractors)
    giantsAfterCombat(ctx_, giants_);                         // [GIANTS HOOK] G3: this tick's rounds vs giants, noise they hear
    runners_.tick(ctx_);                                       // f' R20: runner shriek events (harvested runner list)
    lap(4);
    vertical_.tick(horde_.uploadedSoldiers(), ctx_.time);     // f'' B3b: active buildings, door attractors, interior fights
    lap(5);
    // R16 #13: gunfire wakes infested buildings (r18: not landings, construction, crates, car clearing, suppressed sniper)
    for (const NoiseEvent& n : events_.noise) if (n.intensity >= kWakeNoise) bhorde_.noise(n);
    bhorde_.tick(buildings_.registry(), app.sim, app.camera.target(), (float)ctx_.dt, ctx_.time);
    lap(6);
    buildings_.postCombat(ctx_);                               // f' nests: contact damage scaled (defence value)
    for (const NoiseEvent& n : flame_.noise()) { combat_.addNoise(n); if (n.intensity >= kWakeNoise) bhorde_.noise(n); }   // f3 14d: flamethrower noise, gas damage / warnings
    flame_.noise().clear();
    if (ctx_.gas) {
        gas_.tick(ctx_);
        nav_.setCostLayer(&gas_.navCost(), gas_.width(), gas_.height(), gas_.originX(), gas_.originZ(), gas_.cellSize(), cfg_.rot.navCost);
        for (size_t k = 0; k < squads_.squads.size() && k < 64; ++k) {
            const Squad& s = squads_.squads[k];
            const bool g = (s.flags & SQ_GAS) != 0;
            if (g && !(gasWarned_ >> k & 1u)) {
                char t[96];
                std::snprintf(t, sizeof(t), "Squad %u is standing in corpse gas", s.number);
                ui_.notify(t, true, ctx_.time);
            }
            gasWarned_ = g ? gasWarned_ | (1ull << k) : gasWarned_ & ~(1ull << k);
        }
    }
    lap(7);
    logistics_.tick(ctx_);                                     // g
    lap(8);
    fort_.tick(app, ctx_);                                     // g' B2: walls, breaches, obstacles, territory, income rate
    {
        std::vector<TerritoryNotice> tn;
        fort_.takeNotices(tn);
        for (const TerritoryNotice& n : tn) ui_.notify(n.text, n.bad, ctx_.time);
        for (const TerritoryNotice& n : tn) if (n.bad && n.text.find("reach") != std::string::npos) events_.cues.push_back({AudioCueKind::AlertBreach, {n.x, 0.f, n.z}, 1.f});   // [SOUND HOOK] real breaches only (R16 #18)
    }
    lap(9);
    economy_.tick(ctx_);                                       // h
    progression_.tick(app, ctx_, events_, horde_, cfg_);       // h' owner R16 #10 / #15: nights, heat map, hordes, sirens
    {
        sirenPos_.clear();
        std::vector<uint32_t> sc;
        app.vehicles.sirenCars(sc);
        for (uint32_t i : sc) { const Vehicle& v = app.vehicles.vehicle(i); sirenPos_.push_back({v.p[0], v.p[1], v.p[2]}); }
        audio::setSirens(sirenPos_);                           // [SOUND HOOK] live siren cars (destroyed ones drop out)
        std::vector<audio::EngineState> eng;                   // [VEHICLES HOOK] 14f: running Humvee engines (crew aboard)
        for (const GameVehicle& v : vehicles_.all())
            if (v.phase == VehiclePhase::Ready && !v.crew.empty()) eng.push_back({v.pos, std::clamp(std::fabs(v.sim.speed) / 16.f + (v.driving ? 0.15f : 0.f), 0.f, 1.f)});
        audio::setEngines(eng);
        std::vector<V3> gens;                                  // [SOUND HOOK] R18 #4: running generators hum
        for (const Structure& st : structures_.all()) if (st.kind == StructureKind::Generator && st.running) gens.push_back({st.pos.x, st.pos.y + 0.5f, st.pos.z});
        audio::setGenerators(gens);
    }
    lap(10);
    if (script_.loaded() && !script_.tick(*this, ctx_.time)) finished_ = true;   // i
    lap(11);
    audio::bridgeTick(app, events_, soldiers_, horde_.contacts());                           // [SOUND HOOK] TickEvents -> audio (consumes cues)
    lap(12);
    ctx_.time += kTickDt;
    ++ctx_.tick;
    tickMs_ = nowMs() - t0;
}

void GameWorld::preSim(AppState& app, SDL_GPUCommandBuffer* cmd, double frameDt) {
    events_.fx.clear();                                        // FX of every tick of this frame reach the renderer
    // navigation follows the window (moved) and vehicle changes (rows uploaded), at most once per second
    const Sandbox& sb = app.sandbox;
    if (navBuilding_ && navNextReady_.load(std::memory_order_acquire)) finishNavBuild(app);   // R21: the new window's grid
    const bool moved = sb.originX != navOx_ || sb.originZ != navOz_;
    if (moved) {
        // R21 (camera fly-around lag): --game-sync keeps the old synchronous move (determinism); real-time play builds
        // the NavGrid on a thread and registers the new tiles' buildings a few per frame (prepared once all are in)
        const bool sync = opt_.syncReadback || app.opt.syncWindowMove;
        const double c0 = threadCpuMs();
        fort_.windowMoved(app);
        const std::vector<float>& nh = fort_.navHeights(app);   // once (rebuildNav / syncBuildings read the same heights)
        const double c1 = threadCpuMs();
        if (sync) rebuildNav(app, &nh);
        else startNavBuild(app, nh);
        const double c2 = threadCpuMs();
        bldgPending_ = !syncBuildings(app, buildings_, nh, cfg_, [this, &app](const TileCPU& t) { fuel_.lots.addTile(t, app.city.materials); },
                                      sync ? -1.0 : kBuildingBudgetMs);
        const double c3 = threadCpuMs();
        SDL_Log("game: window move, main-thread CPU ms: fort heights %.1f, nav %.1f, buildings %.1f%s", c1 - c0, c2 - c1, c3 - c2,
                bldgPending_ ? " (more next frames)" : "");
    } else if (navBuilding_) {   // R21: rows are collected for the new grid (flushed once it is in); the live grid keeps its mask
        std::vector<uint8_t> keep = nav_.mask();
        fort_.patchNav(app, nav_);
        nav_.mask().swap(keep);
    } else fort_.patchNav(app, nav_);   // rows the vehicles / walls changed: local NavGrid patches (B2: no global rebuilds)
    if (bldgPending_ && !moved) {   // R21: the rest of the last move's tiles, within the per-frame budget
        bldgPending_ = !syncBuildings(app, buildings_, fort_.navHeightsCached(), cfg_,
                                      [this, &app](const TileCPU& t) { fuel_.lots.addTile(t, app.city.materials); }, kBuildingBudgetMs);
    }
    if (!app.paused) {
        accumulator_ += frameDt * app.simSpeed;
        int n = 0;
        while (accumulator_ >= kTickDt && n < kMaxTicksPerFrame) {
            if (n == 0 && !navBuilding_) fort_.flushNav(app, nav_);   // R18 #16: this frame's (and earlier tick-less frames') nav rows, one patch per tick
            tick(app); accumulator_ -= kTickDt; ++n;
        }
        if (accumulator_ > kTickDt) accumulator_ = 0.0;     // cannot keep up: drop game time like the sim does
    } else if (!navBuilding_) fort_.flushNav(app, nav_);       // paused: no tick to wait for

    horde_.preSim(cmd);
}

void GameWorld::postSim(AppState& app, SDL_GPUCommandBuffer* cmd) {
    horde_.postSim(cmd, app.frameIndex); vertical_.postSim(cmd); fort_.postSim(cmd);
    if (ctx_.gas) {
        // R18 #15 decay runs on game days: the time-of-day clock's current rate (speed x hours per second)
        const TimeOfDaySettings& tod = app.renderSettings.tod;
        gas_.setClockRate(tod.paused || tod.cycleMinutes() <= 0.f ? 0.0 : (double)tod.speed * tod.hoursPerSecond(tod.hours) / 24.0);
        gas_.postSim(cmd);   // 14d: after the horde's field passes (damage queue of the last step's sort)
    }
}

void GameWorld::render(AppState& app, float frameDt) {
    render_.setSelection(ui_.selection().squads);   // in-world selection rings (WS-B); GameUI draws the screen-space status
    render_.update(app, ctx_, frameDt, (float)(accumulator_ / kTickDt), events_.fx);
    gasRender_.noteFlames(events_.fx, app.sim.simTime(), cfg_.weapon[(size_t)SoldierClass::Flamethrower].range);   // 14d voxel flame volumes
}

void GameWorld::drawUI(AppState& app) {
    ui_.draw(app, ctx_, commands_);
    if (!structUi_) { installStructureHover(*this); structUi_ = true; }   // 14e: after GameUI's built-in hover menus
}

void GameWorld::afterSubmit(AppState& app) {
    horde_.harvest(); vertical_.harvest(); fort_.afterSubmit(opt_.syncReadback);
    if (ctx_.gas) gas_.harvest();
}

} // namespace ttz::game
