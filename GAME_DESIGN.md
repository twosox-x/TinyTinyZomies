# Tiny Tiny Zombies — Game Design

Status legend: **APPROVED** = decided by the owner. **PROPOSED** = implementation idea awaiting owner review. **OPEN** = needs an owner decision. Balance values are never approved unless marked so.

## 0. Development gate (APPROVED)
Phase 7 runs in two stages. **Stage A** (military assets and animations) must be explicitly approved by the owner before any **Stage B** (gameplay) work starts. Silence, a successful build or the team's own judgement is not approval. Approval is recorded in `docs/ASSET_APPROVALS.md`.

## 1. Pillars (APPROVED)
- Endless military RTS / zombie apocalypse sandbox. No missions, campaign, timed rounds, forced wave breaks, victory screens, evacuation objective or formal ending.
- The player is a commander and controls no individual character.
- The player can lose soldiers, buildings and territory without the game ending.
- Both quiet, controlled operations and huge chaotic battles must be viable.
- Look: a living miniature voxel military diorama, matching the approved city, zombies, explosions and gore.
- References only, never to be recreated: Zombies Aren't Real (gameplay), Night of the Mini Dead (visuals), World War Z (hordes).

## 2. Economy (APPROVED rules; values OPEN)
- There is a single currency: military funding.
- Income comes from three sources:
  - base passive income over time;
  - passive income that grows with controlled territory;
  - bonuses for killing zombies.
- Everything is available from the start. There are no research trees, experience unlocks, tech progression or level gates. Progression is purely economic.
- Squads are bought with a one-time payment. There are no salaries or upkeep.
- Ammunition, reinforcements and construction cost money.
- All prices, rates, bonuses and stats are configurable. No final values are approved.

## 2a. Holding ground over farming (PROPOSED 2026-11-29, owner R18 play test; every value UNAPPROVED)
Owner R18: one MG squad deep in the city never ran out of ammo and earned +10k / min from kills alone. Causes found:
soldiers and their ammo runner looked for supplies within 250 m (most of the 384 m simulated window), so one container
fed a squad anywhere; kill bounties were linear in the kill rate, and siren crowds / waking buildings deliver kills
faster than anything else pays. The rules below make territory and supply lines the economy, and kills a bonus.
- **Supply zone.** Ground within `economy.supplyZoneRadius` (100 m) of controlled territory, a garrison or a landed
  ammunition container. Crates do not count (consumables, not a base).
- **Kill bounty.** A kill pays `killReward` x 1 / (1 + kills of the last 60 s / `killSoftCap`) (40): the first kills of
  a minute pay in full, a mass kill much less. At a steady R kills / min a kill pays 1 / (1 + R / 40), so kill income
  is R x 3 / (1 + R / 40) $ / min, approaching 3 x 40 = 120 $ / min (190 kills / min ~ 99, 1000 kills / min ~ 115)
  instead of growing without bound (old: 570 and 3000). Outside the supply zone a kill pays `remoteKillFactor` (25 %)
  of that (at most ~30 $ / min). Holding even a small walled block (0.16 ha: 640 $ / min) out-earns any kill rate.
- **Real ammunition.** Soldiers and ammo runners fetch only from supplies within `resupplySearchRadius` (80 m). A squad
  far from its containers, crates and garrisons runs dry and must be ordered back or supplied (airdrop, container).
- **Upkeep.** Every deployed squad costs `squads.*.upkeepPerMin` (rifle 30, MG 45, sniper 15, flamethrower 35,
  engineer 25 $ / min), pro rata of its members alive; it never takes funding below 0. This amends the "no salaries or
  upkeep" rule of section 2 and needs the owner's approval (set the values to 0 to switch it off).
- **Deployment pressure.** Every group of soldiers draws zombies: with n soldiers within `progression.pressureRadius`
  (60 m) of a squad, the group draws `pressureMaxPerMin` x (1 - exp(-n x `pressurePerSoldier` / `pressureMaxPerMin`))
  zombies / min (3 soldiers ~23, 9 ~61, 15 ~90, 30 ~140, cap 200), spawned on a ring `pressureSpawnDistance` (75 m) out
  every `pressureInterval` s, plus a pull of 40 + 5 x n m (cap 120 m). Bigger deployments are found faster.
- Unchanged (owner-fixed): 1500 / 600 zombies per infested building, about half of the buildings infested, 30 % siren
  cars with crowds of about 1000.
- HUD income tooltip: base + territory + kills - upkeep = income (Economy::incomeBreakdown).

## 3. Infantry (APPROVED)

| Squad | Composition | Role |
|---|---|---|
| Rifle squad | 5 riflemen | General purpose: clearing and defence |
| Machine gun squad | 3 machine gunners | Sustained fire against dense hordes. High ammo use, loud |
| Sniper | 1 suppressed sniper | Quiet removal of isolated zombies. Can use rooftops. Much less noise |

- Squads are bought whole and are the unit of control.
- Every soldier has their own position, health, ammunition, animation state and behaviour. Soldiers die individually; the squad survives while members remain.
- Squads arrive by visible parachute drop at the chosen destination. They never spawn instantly on the ground.
- AI is autonomous. Soldiers detect, select targets, aim, fire, reload, manage ammo, navigate, collect ammo, return to supply points and respond to threats.
- The player orders squad movement. Orders stay responsive.
- AI must not get stuck, flip between targets or abandon orders. It uses a lightweight state machine.

## 4. Logistics (APPROVED)
- Ammunition is finite and physical. There is no global or magical refill, and no teleporting ammo into soldiers.
- **Central ammunition supply container:** bought and placed inside controlled territory. It is a separate physical asset, not a building role. Soldiers walk to it to refill.
- **Local ammunition airdrops:** bought and dropped near units. Crates descend by parachute and nearby soldiers collect from them.
- Supply inventories are tracked consistently.

## 5. Territory and walls (APPROVED)
- Walls are a free-form construction system: click or drag a path, preview it with its cost, then confirm.
  - Walls connect logically: no gaps, no overlaps, no invalid placement.
  - Walls physically block zombies. Navigation reacts to new and destroyed sections.
  - Hordes can overwhelm walls; walls are not invulnerable.
- A territory is **controlled** when its perimeter is fully enclosed **and** no living zombies remain inside it.
  - Shapes can be irregular, and there can be several separate controlled areas.
  - Territory is recalculated on build, destroy and breach.
  - Controlled territory raises passive income.
- **OPEN:** how income is temporarily lost and recovered after a breach. This must be proposed to the owner.
- **PROPOSED (B2, awaiting owner approval) — breach and income rule:**
  - A wall breach that opens the perimeter removes the territory at once (no income) until the gap is closed again
    and the area is cleared.
  - Zombies inside a controlled territory (perimeter still closed: climbed over, or a squad let them in) pause its
    income immediately ("threatened"). If they are still inside after 20 s (`fort.lossTime`), control is lost; it
    returns once the area has been free of zombies for 3 s (`fort.clearDelay`). Clearing them before then resumes the
    income without loss.
  - Income is proportional to the controlled area (`fort.incomePerHectarePerMin`, UNAPPROVED value 1,000 per hectare
    per minute). Values are provisional.
- **PROPOSED (B2, awaiting owner approval) — gates:** a gate is a 4 m wall piece (1.6 m or 2.4 m) that soldiers walk
  through and zombies cannot pass. It counts as closed for territory. Its leaves open while a soldier is near, purely
  visually. It costs 3x a wall piece (UNAPPROVED). Zombies attack gates like any wall piece. Gates have no lock and no
  "open for a sortie" control yet.
- **PROPOSED (B2) — containers and territory:** an ammo container can be placed anywhere valid, not only inside
  controlled territory, because owner decision 14c makes containers usable to close gaps in a perimeter. Section 4's
  "inside controlled territory" rule becomes a switch (`fort.containerNeedsTerritory`, default off).

## 6. Buildings (APPROVED)
- Existing city buildings can be captured and given a role.
- Only two roles are approved:
  - **Garrison:** soldiers occupy the building and fire from suitable positions.
  - **Hospital:** treats wounded soldiers. **OPEN:** healing rate, capacity and behaviour need owner approval.
- No other roles are allowed: no factories, labs, workshops or resource buildings.
- Buildings can be fortified independently of perimeter walls, with barricades and reinforcements.

## 7. Vertical play (APPROVED)
- Soldiers can occupy rooftops and suitable interior positions.
- Zombies can approach and enter accessible buildings, breach barricades, move through interiors and between floors, reach rooftops and attack soldiers there. No position is invulnerable.
- Fortifications change access and defensive value.
- **PROPOSED (to be designed in Stage B):** building-local navigation with floor connectivity and explicit vertical transitions on top of the existing 2D height-grid sim. The current grid does not represent interiors.

## 8. Noise and threat (APPROVED)
- Zombie pressure is driven mainly by controlled-territory size and by the noise of player operations.
- Noise is spatial: gunfire and explosions attract zombies. Suppressed fire is much quieter, so quiet play stays viable.
- There are no numbered waves, and arbitrary time-based escalation must not be the main driver.

## 9. Horde (APPROVED)
- Keep the approved GPU horde simulation:
  - crowd flow and pressure;
  - accumulation at barriers;
  - reactions to explosions;
  - dismemberment;
  - persistent corpses and corpse-pile climbing.
- There is no per-zombie CPU pathfinding.
- Any gap between intended and actual behaviour must be verified and reported, not assumed.

## 10. World persistence (APPROVED goal; architecture PROPOSED)
- Moving the camera must not freeze operations or work as an exploit.
- Simulation level of detail: full detail near the action, reduced frequency for distant squads, aggregated distant zombies, persistent military/territory/ammo state.
- The architecture must be presented to the owner before invasive simulation changes.

## 11. UI (APPROVED)
- A clean RTS interface in the miniature style. It shows:
  - funding and income rate;
  - controlled territory and kills;
  - purchase, construction and supply options;
  - the selected squad's composition, health and ammo;
  - building roles.
- Readable previews for walls, drops and deployment, and clear feedback when something is invalid.
- Minimal clutter: the city and the action come first.

## 12. Performance (APPROVED)
- 60 FPS on the owner's Mac.
- Use instancing, shared meshes, spatial partitioning, local navigation updates, event-driven territory updates, simulation LOD and culling.
- Avoid global per-frame rebuilds, per-zombie CPU pathfinding, unbounded allocations and synchronous readbacks.
- Profile before optimising. Never extrapolate Linux software-renderer timings.

## 13. Out of scope this phase (APPROVED)
Military vehicles, tanks, helicopters, artillery, multiplayer, campaigns, story missions, tech trees, player-controlled characters, any extra infantry classes, any extra building roles.

## 14. Stage B order (APPROVED recommendation)
1. Infantry entities and squads
2. Parachute deployment
3. Selection and move orders
4. Autonomous combat and animation integration
5. Health, ammo and casualties
6. Supply container and airdrops
7. Walls and dynamic navigation
8. Territory and funding
9. Building capture and fortification
10. Vertical navigation and rooftops
11. Garrison and hospital
12. Noise and escalation
13. UI
14. Off-screen persistence
15. Integration, optimisation and polish

## 14b. Phase 7B additions (APPROVED 2026-11-27)
- Core loop: deploy soldiers → eliminate zombies → secure territory → increase funding → expand the army → secure more territory. Bigger operations make more noise and draw more zombies.
- Spending: squads, walls, building fortifications, ammo containers, ammo airdrops, replacement forces.
- Provisional balance values may be used for playtesting, but must be labelled UNAPPROVED. Duplicate kill rewards and obvious exploits must be prevented.
- Deployment sequence:
  1. placement preview;
  2. purchase confirmation and funding deduction;
  3. parachute descent;
  4. landing;
  5. canopy collapse and dissolve;
  6. recovery;
  7. squad formation;
  8. autonomous behaviour.
  Street and rooftop drops are allowed; invalid spots (inside solid geometry) are refused.
- Soldiers seek medical treatment when appropriate. AI must avoid endless target switching, getting stuck, oscillation, constantly interrupted animations, leaving positions without reason, and chasing distant zombies.
- Configurable weapon stats: damage, range, accuracy, fire rate, magazine capacity, reserve ammo, reload duration, noise intensity, target acquisition.
- Fire and reload events are synced to the approved animations. Hits use the existing zombie damage, blood, dismemberment and death systems.
- Container and crate inventories are finite. Several soldiers can share one supply point without getting stuck.
- Walls use the approved 1.6 m and 2.4 m gabion assets. Construction:
  - click and drag, with placement and cost previews;
  - segments and corners connect automatically, and placement is validated;
  - walls have health, collision, destruction and breaches;
  - navigation updates are local and event-driven.
  - **OPEN:** gate mechanics must be proposed to the owner before they become final design.
- Territory feedback states: unsecured / enclosed but uncleared / controlled / breached or threatened. Overlays must be subtle.
- Garrison flag: olive chevron. Hospital: green cross on white.
- Vertical play: start with one representative test building, then roll out to compatible buildings. Unsupported buildings must be documented.
- Noise events have configurable intensity, radius and duration. Spawn rates, noise propagation and territory-pressure curves are configurable.
- Horde: corpse piles, climbing and crawlers where supported. Walls must not be infinitely effective under mass pressure. Infantry combat integrates with vehicle chain explosions.
- Off-screen persistence: rendering and simulation are separate. **PROPOSED:** the architecture must be presented to the owner before invasive changes.
- UI shows:
  - funding, income rate, territory and kills;
  - purchase, wall and supply options;
  - the selected squad's composition, health and ammo;
  - building roles and warnings;
  - subtle squad status markers (low or out of ammo, casualties, moving, resupplying, under attack);
  - squad identification markers so machine-gun squads can be told from rifle squads at distance.
- No game-over screen: losses never end the game.
- Stress tests: 10 / 50 / 100 / 250 / 500 / 1,000 soldiers with growing hordes. These are not gameplay limits.
- Milestones:
  - **B1:** combat loop (squads, deploy, selection, orders, combat, health, ammo, resupply, funding, kills, essential UI).
  - **B2:** walls and territory.
  - **B3:** buildings and vertical play.
  - **B4:** noise, pressure, persistence, full UI, stress tests and polish.

## 14c. Owner decisions 2026-11-27 (APPROVED)
- Right mouse: a click is a move order, a drag pans the camera.
- Explosion kills pay a kill reward. The value is provisional.
- Dead soldiers rise again as tougher zombies (harder to kill). This is not instant: they lie dead first, then get up.
- Empty supply crates disappear.
- Soldiers move faster and have stamina. They prefer running in high-stakes situations, and walk only when exhausted or wounded (for example while heading to medical care).
- Ammo runner: in multi-soldier squads, one soldier fetches ammo from a container or crate and hands it out to squadmates, while the rest hold position and keep fighting. The others only go themselves as a fallback. The sniper resupplies himself.
- Ammo containers never disappear and can be used to wall things off: they are physical obstacles. They rotate during placement and arrive by parachute.

## 14d. Owner decisions 2026-11-27 evening (APPROVED)
- Day/night: 20 minutes of day, then 7 minutes of night (updated by owner; replaces 30/15).
- New squad, **Engineers (3)**:
  - They build walls, gates and fortifications. The player can no longer build instantly or anywhere: construction is limited to an area around the engineer squads.
  - Engineers can remove (clear) cars.
- Gates can be placed on their own and connect to walls.
- New mechanic, **corpse rot**: corpses start rotting and give off poisonous gas that slowly damages nearby troops. The gas spreads further the longer corpses stay.
- New squad, **Flamethrower**: burns corpses. Burnt corpses are gone and stop the gas. Squad size is PROPOSED at 2.
- Engineer and flamethrower models and animations go through the same visual approval as the other squads.

## 14e. Owner decisions 2026-11-28 (APPROVED)
- Rooftops: deploying units and dropping supplies on roofs must be effortless. Units on roofs respect roof collisions, pathfind properly and keep back from the edge. They use roof supply crates sensibly.
- Garrison look: soldiers appear in opened windows, with the window removed and a small simple room inside (floor and walls) they shoot from. More soldiers inside means more windows open. Rooftop fortification setups stay, but set back from the edge and grounded.
- Walls meet building facades with no gap, so enclosures feel sealed. The build grid is finer.
- Engineers need better pathfinding and awareness of what they build: no getting stuck on cars or behind walls.
- Gas: no grid overlay. The gas particles are more noticeable.
- Tracers: about 20% slower, thinner, and visible from the muzzle to the target.
- Flamethrowers spray longer. Fire puddles behave like fire, never render on top of cars, and keep lighting while they burn. Flamethrowers can burn corpses next to walls and between cars.
- UI: thin and unobtrusive but more dynamic, visual and tactical. It has categories (Units / Structures / Supplies / Vehicles, the last one later), no clipped buttons, and the unit info panel never overlaps the menu.
- New structures:
  - **Defense towers** that snipers can occupy.
  - **Placeable lights** that need a **generator**, which needs **fuel**.
- New fuel logistics: with engineers selected, hovering a car offers "siphon fuel" (deliver it to base) or "disassemble" (which also empties the fuel). A car emptied of fuel can no longer explode.

- Towers: zombies attack the base rather than climbing, but a large horde forms a wall or heap around it (APPROVED 2026-11-28).
- Generators make noise that attracts zombies, and noise in one area stacks (APPROVED).
- Soldiers path through real gaps between cars instead of detouring around blocks.
- Windows reflect the sun by day, clearly visible at RTS views.

## 14f. Vehicles: Humvee (owner spec 2026-11-28; models first, gameplay later)

Owner's words, condensed. These are the rules for when the vehicle is implemented in game. Step 1 is the model only.
- **Step 1 (now): models and animation preview.** Voxel-art Humvee in the approved miniature style, built in the military lab like the soldiers, then reviewed by the owner before anything goes into the game.
  - **Airdrop:** the Humvee parachutes down under FOUR large parachutes, using the canopy style of the approved parachutes, dissolving after landing.
  - **Suspension:** reacts visibly and a bit exaggerated (absurd miniature): squat when accelerating hard, nose dive when braking, body roll in turns, bounce over kerbs and bumps, settle after stops.
  - **Doors** that open and close; get-in and get-out animations for soldiers.
- **Capacity:** one driver plus passengers, up to one squad (5 is the largest squad) of any type.
- **Driver:** can step out to disassemble cars in front of the vehicle to clear obstacles.
- **Driving modes, switchable:**
  - **Fast:** very responsive; can ram through cars, street lamps and city decorations. Every collision damages the Humvee, more the more it breaks.
  - **Quiet:** low noise for the horde; does not ram.
- **Damage:** repaired by engineers. At zero health the Humvee explodes and everyone inside dies.
- **Boarding:** units open doors to get in and out, with animations. The player picks which units get in and which get out.
- **Owner answers 2026-11-28 (to the vehicle session):**
  - This Humvee is TRANSPORT ONLY: no turret weapon, no gunner position. A roof-MG variant comes later.
  - Colour: desert tan.
  - Six aboard (driver + a squad of up to 5), all inside the cabin and hidden while aboard.
  - Suspension: keep it, slightly more exaggerated.
  - The open cargo bed stays (no change requested).
- **Status:** model APPROVED 2026-11-28; in-game implementation authorised the same day (session D leads).

## 15. Progress and known limitations
- 2026-11-27: Engineers (14d) implemented (docs/GAMEPLAY_ARCHITECTURE.md 12): engineer squad of 3 (buy, parachute;
  approved engineer model, tools and work clips since the final stabilisation pass), construction only
  within a radius of an engineer squad (PROPOSED 40 m, UNAPPROVED), walls / gates as blueprints built over time by the
  engineers (shared job queue, progress bars), Ctrl+Z undoes the newest unfinished placement (refund), engineers clear
  parked cars (removed for good, UNAPPROVED price / time). Wall placement: snap onto the middle of a wall (T, split),
  auto-fill end pieces (1 m steps), 15 / 45 / 90 deg angle snapping, butting against facades, per-piece conflict
  reasons, loop-closure highlight, grid and guide lines. Gates are placed on their own (J), into walls or onto joints.
  PROPOSED (owner approval pending): radius around the squad's post; jobs dropped on a player move order; undo only
  for unfinished parts; cars first in the queue; auto-fill pieces priced pro rata; a gate into a wall is a conversion
  (the wall stands until the gate is fitted). Known limits: barricades / window nests in buildings (B3a) are still
  bought instantly and anywhere; no box selection for several cars (click each, Shift keeps the tool); the work clip
  uses the approved build / car-clearing clips.
- 2026-11-27: Milestone B3a (buildings) implemented: buildings baked as records (BLDG), building selection, capture
  (PROPOSED: a squad at the entrance with no zombie inside or at the door), roles Garrison (olive chevron flag) and
  Hospital (green cross on white) with UNAPPROVED prices, garrison soldiers entering by the door and firing from windows
  and roof edges, hospital treatment (beds / heal rate PROPOSED), barricades on doors / windows and window nests /
  roof rings (approved props). Tested on a downtown mid-rise and a suburban house, then enabled for every supported
  building. Unsupported: towers (> 12 floors), mid-rises over 12 floors, buildings whose entrance opens onto no street,
  footprints under 4 m, buildings without an open facade (docs/GAMEPLAY_ARCHITECTURE.md 8).
- 2026-11-27: Milestone B2 (walls and territory) implemented. Free-form gabion walls (1.6 m and 2.4 m) with click
  and drag placement, snapping, automatic joints, previews with cost and refusal reasons, health, zombie pressure
  damage, breaches and rubble. Walls are physical obstacles for zombies, and soldier navigation updates locally.
  Containers arrive by parachute, never disappear and close perimeter gaps. Territory regions are irregular, multiple
  and event-driven, with zombie counts on the GPU, states, income and a subtle perimeter overlay. Gates and the
  breach and income rule are PROPOSED. Known limits:
  - Soldiers cannot shoot over walls taller than the muzzle: hit rays stop at static heights. Firing positions are B3.
  - Explosions do not damage walls.
  - A wall cannot be split mid-piece: T junctions attach to existing joints, which are every 4 m or less.
  - Territory needs the GPU counts; without them, regions stay "uncleared".
- 2026-11-27: Milestone B1 playable (combat loop). Owner feedback: weapon tracers and brighter muzzle flashes; trees and props must not vanish when zoomed out; LOD near the focus area is too aggressive; sniper roof drops fail and a sniper landed inside a building; zombies should roam realistically instead of standing in tight clumps.
- 2026-11-27: Stage A approved by the owner. Stage B started on branch phase7b-gameplay.
- 2026-11-26: Stage A started. Building the Military Asset Lab and the model set. No gameplay implemented.
