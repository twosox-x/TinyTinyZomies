#pragma once
// Balance / tuning values for the gameplay layer, loaded from config/balance.json.
// EVERY value is PROVISIONAL and UNAPPROVED (GAME_DESIGN.md 2 and 14b): the file carries "status": "UNAPPROVED" and the
// UI shows that label while it does. Code never hard-codes a balance number: add a field here and in the JSON.
// Owner: WS-D (economy / logistics / UI). Other workstreams add fields for their module in their own sub-struct.
#include "game/GameTypes.h"

#include <array>
#include <string>

namespace ttz::game {

struct WeaponStats {                 // GAME_DESIGN 14b: configurable weapon stats
    float damage = 0.6f;             // zombie health units per hit (a zombie spawns with health 1.0)
    float headshotChance = 0.15f;    // a hit that kills outright and severs the head (existing gore path)
    float range = 45.f;              // m, max engagement distance
    float accuracy = 0.8f;           // probability scale of a hit at half range (spread cone derived from it)
    float spreadDeg = 1.5f;          // cone half-angle at accuracy 1
    float fireInterval = 0.3f;       // s between rounds (the fire clip's playback rate is scaled to match, clamped)
    int magazine = 30;               // rounds
    int reserve = 180;               // rounds carried besides the magazine
    float reloadTime = 2.4f;         // s (the reload clip's rate is scaled to match, clamped)
    float noise = 1.0f;              // noise intensity per shot (NoiseEvent.intensity)
    float noiseRadius = 80.f;        // m
    float acquireTime = 0.4f;        // s from spotting a target to the first shot
    float acquireRange = 50.f;       // m, spotting distance (>= range: they track before they shoot)
};

struct SoldierStats {
    float health = 100.f;
    float walkSpeed = 1.3f, runSpeed = 3.8f;   // m/s (clip speeds; rate = v / clip speed keeps feet planted)
    float lowAmmoFraction = 0.25f;             // total rounds / full load below which the soldier seeks a supply point
    float resupplySearchRadius = 60.f;         // m
};

struct SquadDef {
    SoldierClass cls = SoldierClass::Rifleman;
    int size = 5;                     // GAME_DESIGN 3 (APPROVED composition): rifle 5, MG 3, sniper 1
    int price = 1000;
    float formationSpacing = 2.0f;    // m
    double upkeepPerMin = 0;          // $ / min while deployed, pro rata of the members alive (GAME_DESIGN 2a, UNAPPROVED)
};

struct EconomyConfig {
    double startFunding = 5000;
    double baseIncomePerMin = 300;
    double territoryIncomePerKm2PerMin = 0;    // B2
    std::array<double, 3> killReward = {5, 0, 0};   // per KillCause (Soldier, Explosion, Other)
    int containerPrice = 1500, airdropPrice = 400;
    // GAME_DESIGN 2a "pay for holding ground, not for farming" (every value UNAPPROVED):
    // bounty x 1 / (1 + kills of the last 60 s / killSoftCap) (diminishing returns, smooth: at a steady kill rate the
    // kill income approaches killReward x killSoftCap per minute) x 1 inside the supply zone (within supplyZoneRadius m of controlled territory, a garrison
    // or a landed container), x remoteKillFactor outside it.
    double killSoftCap = 40;          // kills per minute at which a bounty is worth half
    double remoteKillFactor = 0.25;   // bounty share paid for kills far from supply
    float supplyZoneRadius = 100.f;   // m
};

struct LogisticsConfig {
    std::array<int, kAmmoTypes> containerStock = {3000, 2000, 300, 1200};   // rounds per AmmoType (Fuel: flamethrower fuel units)
    std::array<int, kAmmoTypes> crateStock = {600, 400, 60, 300};
    int containerSlots = 4, crateSlots = 2;                   // soldiers collecting at once (others queue)
    float collectRadius = 1.2f;                               // m from a slot
    float airdropAltitude = 60.f;                             // m above the landing surface
    float airdropScatter = 4.f;                               // m
    int runnerCarryMagazines = 6;    // ammo runner: magazines of his class carried for squad mates beyond his own load
    float runnerTrigger = 0.45f;     // squad rounds / full load below which the runner goes (before anyone runs dry)
};

struct ZombieThreatConfig {          // zombies vs soldiers (HordeBridge)
    float attackReach = 0.9f;        // m, soldier capsule surface to zombie centre
    float damagePerSecond = 12.f;    // per attacking zombie
    float awarenessRadius = 60.f;    // m: zombies farther from any attractor do not chase (wander)
    float soldierAttraction = 1.0f;  // attractor strength of a soldier: multiplies the awareness reach (awarenessRadius x strength)
};

struct ReanimationConfig {          // GAME_DESIGN 14c (APPROVED rule): dead soldiers rise again as tougher zombies
    bool enabled = true;
    float delayMin = 8.f, delayMax = 20.f;   // s the body lies dead before it starts to rise (uniform per soldier)
    float riseTime = 1.6f;           // s of the get-up transition before the zombie agent takes over
    float healthMul = 4.f;           // zombie health x (a normal zombie spawns with 1.0): harder to kill
    // R19 #2 (owner: dead soldiers rise as SPECIAL soldier zombies, much harder to kill; values UNAPPROVED)
    float armour = 0.5f;             // body-round (and blast) damage multiplier: vest and uniform
    float critChance = 0.12f;        // chance a body round finds a gap and ignores the armour
    float helmetDeflect = 0.4f;      // chance the helmet stops a headshot (it then counts as a body round)
    float speedMul = 1.2f;           // walk / pursuit speed x a normal zombie's
};

// R20 runner zombies (docs/R20_APPROVED.md 2, owner-approved R20 Lab; values UNAPPROVED / proposal, balance.json "runner")
struct RunnerConfig {
    bool enabled = true;
    float rarity = 40.f;             // 1 in `rarity` generated zombies is a runner (spawn share 1 / rarity)
    float sprint = 4.8f;             // m/s pursuit speed (walker baseSpeed 1.6, soldier run 3.8)
    float hearingMul = 1.8f;         // x the walker's awareness reach
    float biteDamage = 12.f;         // hp per bite (one bite per 1.0 s attack, at 0.5 s; walkers: threat.damagePerSecond)
    float attackReach = 0.9f;        // m from the soldier capsule surface to the runner's body edge that starts an attack
};

struct StaminaConfig {               // soldiers run by default when they can; stamina limits sprinting
    float max = 100.f;
    float drainRun = 5.f;            // per s while running (100 -> 0 in 20 s)
    float regenWalk = 6.f;           // per s while walking
    float regenRest = 12.f;          // per s while standing (idle, engaging, reloading, ...)
    float minToRun = 15.f;           // below this a soldier walks until he has recovered to resumeRun
    float resumeRun = 40.f;
    float sprintScale = 1.15f;       // run speed x when threatened and fresh (clip rate follows: no foot sliding)
    float threatRadius = 30.f;       // m: zombies this close (or an attack) make it a high-stakes move
};

struct FortConfig {                  // B2 walls, territory, containers (GAME_DESIGN 5 / 14b / 14c); every value UNAPPROVED
    std::array<int, 2> wallPrice = {40, 110};         // per 4 m piece: cheap (1.6 m gabion), reinforced (2.4 m)
    std::array<float, 2> wallHealth = {600.f, 1800.f};
    std::array<float, 2> wallHeight = {1.6f, 2.4f};    // collision height above the ground (approved assets)
    float gatePriceMul = 3.f;        // gate piece price = wall piece price x this (PROPOSED gate)
    float wideGatePriceMul = 5.f;    // [GATE HOOK] R19 #11 vehicle gate (7 m) price = wall piece price x this (UNAPPROVED)
    float damagePerZombie = 1.0f;    // hp / s per zombie pressing on a piece beyond the threshold
    int pressureThreshold = 3;       // zombies a piece shrugs off (a few stragglers never breach)
    float buildTime = 0.6f;          // s: rise animation (collision is immediate; no construction delay yet)
    float territoryCell = 1.0f;      // m: territory raster
    float minRegionArea = 16.f;      // m^2: smaller pockets are not territory
    double incomePerHectarePerMin = 1000;   // controlled area -> passive income
    float clearDelay = 3.f;          // s an enclosed region must stay free of zombies before it is controlled
    float lossTime = 20.f;           // s zombies may stay inside a controlled region before ownership is lost (income paused meanwhile)
    bool containerNeedsTerritory = false;   // PROPOSED false: containers also close gaps (14c), so they cannot need territory
    float containerAltitude = 40.f;  // m above the landing surface
    float containerDescentSpeed = 7.f;       // m/s: heavier than a crate (two cargo canopies)
    float containerLandDuration = 1.0f;     // s from touchdown until it is usable
};

// Engineers (GAME_DESIGN 14d, APPROVED squad of 3; every value UNAPPROVED / PROPOSED): construction jobs (walls, gates,
// gates placed into walls) and car clearing are only possible within `radius` of an engineer squad and take time.
struct EngineerConfig {
    float radius = 40.f;             // m around an engineer squad (its post / anchor) where construction can be ordered
    float pieceTime = 6.f;           // engineer-seconds per 4 m wall piece (shorter pieces pro rata, min 30 %); 3 men: 2 s
    float gateTime = 9.f;            // engineer-seconds per gate (new, or converting a wall piece into a gate)
    float wideGateTime = 14.f;       // [GATE HOOK] R19 #11 engineer-seconds per vehicle gate (7 m) (UNAPPROVED)
    float carTime = 24.f;            // engineer-seconds to tow / dismantle one parked car
    int carPrice = 50;               // per car cleared (UNAPPROVED)
    float workRange = 3.2f;          // m from his work spot where an engineer works (crouch / collect loop)
    float carSearch = 3.f;           // m: a click selects the parked vehicle whose box is within this
};

struct BuildingConfig {              // B3a buildings (GAME_DESIGN 6 / 7 / 14b); every value UNAPPROVED / PROPOSED
    float captureTime = 5.f;         // s a squad must hold an entrance (no zombie inside / at the door) to capture
    float captureRadius = 7.f;       // m from an entrance (or inside the footprint) that counts as "at the building"
    float doorClearRadius = 6.f;     // m around the entrance that must be free of zombies (exact contact lists)
    float captureAdjacent = 3.f;     // R18 #12: m from the footprint (any side) that also counts as "at the building"
    std::array<int, 3> squadCapacity = {2, 3, 4};             // R18 #14: squads per garrison / hospital, small / medium / large
    std::array<float, 2> squadCapacityArea = {300.f, 1500.f}; // floor area (w x d x floors, m2): small < [0] <= medium < [1] <= large
    int garrisonPrice = 150;         // role cost (UNAPPROVED)
    int hospitalPrice = 250;         // role cost (UNAPPROVED)
    int garrisonAmmo = 600;          // rounds stocked in the garrison ammo stack (posted soldiers refill from it)
    int hospitalBeds = 4;            // unused since R18 #14 (hospital capacity per squad: squadCapacity)
    float healRate = 6.f;            // hp / s per patient (PROPOSED)
    float hospitalSearch = 150.f;    // m: wounded soldiers seek a hospital within this
    float dischargeFraction = 0.95f; // patients leave at this fraction of max health
    int maxFloors = 12;              // taller buildings are unsupported (towers: no usable firing floors yet)
    int windowFloors = 3;            // garrison windows only on floors 1..N (lower floors facing streets)
    float windowSpacing = 4.f;       // m between window positions along a facade
    float roofSpacing = 5.f;         // m between roof-edge positions
    int maxPositions = 12;           // firing positions per building (capacity cap)
    std::array<int, 3> barricadePrice = {30, 80, 60};            // planks, plate, sandbags (UNAPPROVED)
    std::array<float, 3> barricadeHealth = {300.f, 1200.f, 800.f};
    std::array<int, 3> windowCoverPrice = {150, 400, 300};       // all closed lower windows of one building, per type (UNAPPROVED)
    float breachDps = 4.f;           // hp / s per zombie pressing at a barricaded opening (CPU fallback until B3b)
    int nestPrice = 60;              // fort_window_nest / fort_roof_ring at a firing position (UNAPPROVED)
    float nestDamageScale = 0.6f;    // contact damage taken at a position with a nest (defence value, PROPOSED)
};

// B3b zombies in buildings (HordeVertical, GAME_DESIGN 7): every value UNAPPROVED. Barricade breach damage per zombie is
// BuildingConfig::breachDps (shared with B3a's fallback).
struct VerticalConfig {
    float walkSpeed = 1.1f;          // interior horizontal speed (m/s): door -> stair core
    float climbTimePerFloor = 4.5f;  // s per flight of stairs (one floor)
    float doorTime = 1.0f;           // s to squeeze through a door
    float hatchTime = 1.5f;          // s to climb out of the roof hatch
    int doorCapacity = 3;            // occupants in a doorway at once (more queue outside)
    int stairCapacity = 6;           // occupants on one flight at once (congestion at the stairs)
    int floorCapacity = 60;          // occupants on the soldiers' floor (fighting)
    int hatchCapacity = 2;
    float captureRadius = 1.2f;      // m around the door's street-side point
    float breachPerZombie = 4.0f;    // barricade health per second per battering zombie (game: BuildingConfig::breachDps)
    float defenderDps = 0.6f;        // zombie health per second per soldier on that floor (interior fight)
    int attackersPerSoldier = 3;     // at most this many occupants attack one soldier on its floor
    float entranceRadius = 1.5f;     // attractor footprint at a door
    float routeWeight = 0.5f;        // reach lost per metre of interior route (doors of tall buildings pull less far)
    float minReachFraction = 0.8f;
};

// Owner R16 #13 (UNAPPROVED values): infested buildings hold a horde that leaves in 4 waves on outside noise (BuildingHorde.h).
struct BuildingHordeConfig {
    float infestedFraction = 0.5f;   // share of buildings selected (seeded hash of the bake id)
    uint32_t seed = 1337u;
    // cap curve (R19 owner number: a small house holds at most 10): cap = minCap + (max - minCap) x t^2,
    // t = clamp((footprint m2 x floors - smallVolume) / (refVolume - smallVolume), 0, 1); kind House: at most houseMax
    int residentialMax = 1500;       // cap of the large residential blocks (per event)
    float residentialRefVolume = 3000.f;   // footprint m2 x floors at which a residential building reaches residentialMax
    int commercialMax = 600;         // shops / towers / other
    float commercialRefVolume = 6000.f;
    int minCap = 10;                 // residential minimum (small houses)
    int commercialMinCap = 5;
    float smallVolume = 400.f;       // m2 x floors up to which a building holds only the minimum
    int houseMax = 10;               // kind House never holds more
    int smallCap = 40;               // caps up to this: a short trickle from the door / ground-floor windows (no roof / all waves)
    float smallTrickleTime = 6.f;    // s per trickle wave of a small building (door, then windows: ~12 s in all)
    int upperWindowMinFloors = 3;    // airborne upper-window spawns only for buildings with at least this many floors
    float regenPerMinute = 0.02f;    // fraction of the cap refilled per minute while dormant (~50 min from empty)
    float wakeRadius = 60.f;         // m: a noise wakes infested buildings within min(noise radius, wakeRadius)
    float minWakeFraction = 0.05f;   // a building wakes only with at least this fraction of its cap inside
    float cooldown = 90.f;           // s after an event before the building can wake again
    float waveShare[4] = {0.03f, 0.27f, 0.35f, 0.35f};   // entrance / roof / windows / everywhere (fraction of the population)
    float waveTime[4] = {8.f, 18.f, 14.f, 18.f};         // s per wave (emission spread)
    int maxEmitters = 4;             // buildings emitting at once (others wait, alerted)
    float spawnBudgetPerSecond = 600.f;   // all emitters together
    int maxRequestsPerTick = 6;      // GPU spawn requests (one small rect at an opening each) per game tick
    int maxPendingSpawns = 12;       // do not queue more requests than this in CrowdSim (it takes up to 4 per sim step)
    float lodNear = 90.f;            // m from the camera target: emit every tick
    float lodFar = 180.f;            // beyond: paused (still counted); between: batched every lodInterval s
    float lodInterval = 1.0f;
};

// GAME_DESIGN 14d (APPROVED mechanic, values UNAPPROVED): corpses rot and give off poisonous gas (CorpseGas.h).
struct RotConfig {
    bool enabled = true;
    float delay = 45.f;              // s a corpse lies before it starts to rot (gas emission starts)
    float ramp = 120.f;              // s from the start of rot to full emission (the gas spreads further the longer they stay)
    float emitPerCorpse = 0.010f;    // gas units / s per fully rotten corpse into its 2 m cell
    float diffusion = 0.30f;         // fraction exchanged with the 4 neighbours per second (spread)
    float decay = 0.020f;            // fraction lost per second (open air); a cleared pile's gas fades in ~1-2 min
    float maxGas = 4.f;              // cell cap (gas units)
    float damageThreshold = 0.15f;   // gas level below which troops take no damage (faint haze is only a warning)
    float damagePerSecond = 1.5f;    // hp / s at gas level 1 (scales linearly, capped at maxDamagePerSecond)
    float maxDamagePerSecond = 5.f;
    float warnLevel = 0.10f;         // squad "gas" pip / UI warning above this level at a member
    float navAvoidLevel = 0.35f;     // soldier paths treat cells above this as expensive (NavGrid cost), not blocked
    float navCost = 6.f;             // extra A* cost per cell at gas level 1 (scaled, capped at 4 x)
    // R18 #15 decomposition (game days of the time-of-day clock): bodies and resting body parts start to decay
    // decayStartDays after they came to rest and are gone decayDays later (shrink, pile sinks, sink below the
    // ground, slot freed); both scaled per body by 1 +- decayJitter. decayDays <= 0: off.
    float decayStartDays = 2.5f;
    float decayDays = 5.5f;
    float decayJitter = 0.2f;
    float decaySettleSpeed = 0.5f;   // m/s: bodies / parts on a decaying pile settle down with it
};

// Flamethrower squad (GAME_DESIGN 14d; size PROPOSED 2, every value UNAPPROVED). Weapon stats (fuel tank = magazine, spare
// tanks = reserve, one fuel unit per spray tick = fireInterval) are in weapons.flamethrower like any other class.
struct FlameConfig {
    float coneDeg = 18.f;            // half angle of the flame cone
    float zombieDps = 1.6f;          // zombie health / s inside the cone (a zombie spawns with 1.0)
    float groundFireTime = 4.f;      // s a sprayed 2 m cell keeps burning (contained: fire never spreads)
    float groundFireDps = 0.5f;      // zombie health / s standing in ground fire (PROPOSED; CorpseGas::groundFire hit rays)
    float corpseIgnite = 0.6f;       // s of spray / ground fire a corpse needs to ignite
    float corpseBurnTime = 4.f;      // s a burning corpse burns before it is gone (removed from the corpse field and list)
    float seekRadius = 35.f;         // m: leash around the squad's post where it seeks rotting piles / gas on its own
    float seekInterval = 2.f;        // s between autonomous target picks
    int seekMinCorpses = 3;          // corpses in a 2 m cell (or gas above rot.warnLevel) worth a trip
    float standoff = 6.f;            // m from the pile to spray from
    float friendlyClearance = 1.2f;  // m: never spray while a squad mate / soldier is inside the cone + this margin
};

// GAME_DESIGN 14e structures and fuel (mechanics APPROVED; every value UNAPPROVED / PROPOSED; balance.json "structures").
// Towers (snipers / riflemen occupy the deck), generators (burn fuel from the base fuel stock), floodlights (lit while a
// running generator within cableRange powers them), fuel stores (base stock), fuel from cars (siphon / disassemble).
struct StructureConfig {
    int towerPrice = 200, generatorPrice = 150, lightPrice = 40, fuelStorePrice = 60;
    float towerTime = 60.f, generatorTime = 24.f, lightTime = 9.f, fuelStoreTime = 15.f;   // engineer-seconds to build
    float towerHealth = 2500.f;          // hp
    float towerDamagePerZombie = 2.0f;   // hp / s per zombie pressing on the base beyond the threshold
    int towerPressureThreshold = 4;      // zombies the base shrugs off
    float towerHalf = 1.75f;             // m: half side of the base footprint (obstacle; zombies heap up against it)
    float towerObstacleTop = 5.1f;       // m above the ground: obstacle height (the deck; zombie piles never reach it)
    float deckHeight = 5.1f;             // m: posts on the deck (soldier feet)
    int towerCapacity = 6;               // soldiers on the deck (owner r16 #4: a whole squad)
    float climbTime = 3.0f;              // s up / down the ladder
    float fallDamage = 40.f;             // hp lost by an occupant when his tower collapses
    float safeDescent = 25.f;            // m: an occupant out of ammo climbs down only with no zombie closer than this (PROPOSED)
    float generatorTank = 20.f;          // l in the generator's own tank (refilled from a fuel store within fuelLinkRange)
    float generatorBurn = 0.02f;         // l / s while running (base load)
    float burnPerLight = 0.006f;         // l / s per powered floodlight
    int generatorMaxLights = 4;          // floodlights one generator powers
    float cableRange = 25.f;             // m: floodlight placement / power range around a generator
    float fuelLinkRange = 30.f;          // m: a generator refills its tank from a fuel store within this
    bool lightsOnlyAtNight = true;       // PROPOSED: generators run (and burn fuel) only at night unless forced on
    // floodlight beam (owner R18 #20: was one 24 m / 3.0 point light that washed everything white): two soft point lights
    // along the facing at 0.45 / 0.95 x lightReach, lightRadius each (quadratic falloff), the far one at 75 % intensity;
    // lightCone = half angle (deg) of the ground wedge shown while placing / aiming (owner R18 #19)
    float lightRadius = 10.f, lightIntensity = 0.85f, lightHeight = 4.5f, lightReach = 12.f, lightCone = 30.f;
    float noiseIntensity = 0.5f;         // horde attractor strength of one running generator
    float noiseRadius = 40.f;            // m reach of one running generator
    float noiseStackRadius = 30.f;       // m: generators within this form one area; their noise adds up
    float noiseCap = 1.5f;               // max summed strength per area
    float noiseRadiusCap = 80.f;         // max reach per area (reach = noiseRadius x sqrt(sum / noiseIntensity))
    float noiseInterval = 1.0f;          // s between noise pulses
    float fuelStoreCapacity = 200.f;     // l per fuel store
    float fuelStoreStart = 40.f;         // l in a new fuel store
    float carFuel = 30.f;                // l in a parked car (intact / damaged); wrecks have none
    float siphonTime = 18.f;             // engineer-seconds to siphon one car
    int siphonPrice = 0;                 // per car siphoned
    float jerrycanLitres = 20.f;         // l one engineer carries per trip
    float deliverRange = 2.5f;           // m from the fuel store's delivery point
};

// Owner R16 #10 / #15: progression director + siren cars (Progression.*). All values UNAPPROVED.
struct ProgressionConfig {
    float hordeBase = 180.f;          // zombies in one roaming horde on night 0 (x growth^nights)
    float growthPerNight = 1.05f;     // owner: +5 % per night, compounding (night 10: x1.63, night 50: x11.5)
    float nightsPerExtraHorde = 5.f;  // hordes per night = 1 + nights / this (night 10: 3, night 50: 11)
    int maxHordeSize = 4000;          // one horde never exceeds this many agents
    int maxDirectorLive = 24000;      // live budget for director zombies (GPU capacity 65536 incl. ambient / buildings)
    float spawnDistance = 420.f;      // m from the noise hot spot where a night's hordes form (off screen, aggregate)
    float driftSpeedDay = 0.35f;      // m/s an off-screen horde creeps toward the hot spot by day
    float driftSpeedNight = 0.6f;     // ... and by night
    float arrivePull = 120.f;         // m: reach of the brief pull toward the hot spot when a horde materializes
    float arrivePullTime = 25.f;      // s
    float heatCell = 32.f;            // m: noise heat-map cell
    float heatHalfLife = 600.f;       // s of game time: player noise heat halves
    float nightSpeedMul = 1.25f;      // zombie run speed x at night (SimParams::baseSpeed)
    float nightAwarenessMul = 1.4f;   // alert radius x at night (HordeBridge awareness)
    float nightDamageMul = 1.3f;      // contact damage x at night (threat.damagePerSecond)
    // siren cars (CityVehicles::sirenFraction of police / ambulances)
    float sirenFraction = 0.3f;
    int sirenCrowd = 1000;            // zombies gathered around one siren car
    int sirenMaxCrowds = 3;           // crowds alive at once (3000 agents budget)
    float sirenRange = 260.f;         // m from the camera / play area a siren car must be to get its crowd
    float sirenInterval = 20.f;       // s between two crowd spawns (spread out, not all at once)
    float sirenAwareness = 45.f;      // m: the siren's persistent attractor reach
    // GAME_DESIGN 2a deployment pressure (UNAPPROVED): every deployed group draws extra zombies. n = soldiers alive within
    // pressureRadius of a squad; spawn rate = pressureMaxPerMin x (1 - exp(-n x pressurePerSoldier / pressureMaxPerMin))
    // (linear for a few soldiers, smoothly capped), spread over the squads of the group, spawned in batches every
    // pressureInterval s on a ring pressureSpawnDistance m out; plus a pull of reach pressureAttractBase +
    // pressureAttractPerSoldier x n (capped at pressureAttractMax m). Director only (off in exact-count tests).
    bool pressureEnabled = true;
    float pressureRadius = 60.f;
    float pressurePerSoldier = 8.f;   // zombies / min per soldier (low counts)
    float pressureMaxPerMin = 200.f;  // cap per group
    float pressureInterval = 10.f;
    float pressureSpawnDistance = 75.f;
    float pressureAttractBase = 40.f, pressureAttractPerSoldier = 5.f, pressureAttractMax = 120.f;
    int pressureMaxLive = 6000;       // live agents above which pressure spawns pause (besides the GPU budget)
};

// R20 abilities (docs/R20_APPROVED.md 3; prices / cooldowns PROPOSED, UNAPPROVED; balance.json "abilities").
// Index 0 Bombardment (HE), 1 Flame bombardment (incendiary). Flight numbers from tools/r20_lab/bomber_scene.js.
struct AbilityConfig {
    std::array<int, 2> price{600, 750};
    std::array<float, 2> cooldown{120.f, 150.f};
    float speed = 32.f;                 // m/s over the strip
    float approach = 150.f;             // m out where the glide starts
    float drag = 0.8f;                  // 1/s horizontal drag of a falling bomb
    int bombs = 10;
    float stripLength = 36.f, stripWidth = 9.f;   // aim line, m (bombs alternate +-2.4 m beside it)
    float corridorHalf = 21.f;          // m: (span 40 + 2) / 2
    float clearance = 3.5f, ceiling = 160.f;      // belly over the tallest roof in the strip window; refused above the ceiling (OWNER 160 m)
    float autoTurnMaxDeg = 90.f, autoTurnStepDeg = 5.f;
    float heScale = 1.6f, fireScale = 0.8f;       // engine blast volume scale per bomb
    float carRadius = 6.f;              // m: parked cars this close to an HE impact burn (wreck)
    float poolRadius = 3.4f, poolTime = 15.f;     // incendiary fire pool per bomb
};

struct BalanceConfig {
    std::string status = "UNAPPROVED";   // anything else must come from an owner decision
    std::array<WeaponStats, kSoldierClasses> weapon;   // per SoldierClass
    std::array<SoldierStats, kSoldierClasses> soldier;
    std::array<SquadDef, kSquadTypes> squad;       // per SquadType
    EconomyConfig economy;
    LogisticsConfig logistics;
    ZombieThreatConfig threat;
    FortConfig fort;
    ReanimationConfig reanimation;
    RunnerConfig runner;             // R20
    StaminaConfig stamina;
    BuildingConfig buildings;
    VerticalConfig vertical;             // B3b
    BuildingHordeConfig horde;           // R16 #13 infested buildings (BuildingHorde)
    EngineerConfig engineer;             // GAME_DESIGN 14d engineers (EngineerAI)
    RotConfig rot;                       // GAME_DESIGN 14d corpse rot gas (CorpseGas)
    FlameConfig flame;                   // GAME_DESIGN 14d flamethrower squad (FlameAI / CorpseGas)
    ProgressionConfig progression;       // owner R16 #10 / #15 (Progression)
    StructureConfig structures;          // GAME_DESIGN 14e towers, generators, lights, fuel (Structures / FuelLogistics)
    AbilityConfig abilities;             // R20 bombardment abilities (Abilities)
    bool load(const std::string& path, std::string* error = nullptr);   // missing keys keep the defaults above
    bool approved() const { return status == "APPROVED"; }
};

} // namespace ttz::game
