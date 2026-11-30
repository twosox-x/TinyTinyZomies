#pragma once
// RTS interface (WS-D), Dear ImGui styled for the miniature look (GAME_DESIGN 11 / 14b), drawn after the 3D scene.
// B1 essentials:
//   top bar     : funding, income / min, kills, (territory: B2), "UNAPPROVED balance" tag while cfg.status says so
//   purchase    : rifle / MG / sniper squad, ammo container, airdrop (price, disabled when unaffordable)
//   selection   : selected squad(s): composition, per-soldier health and ammo bars, state
//   markers     : screen-space squad markers over each squad (class glyph so MG squads read at 100-150 m, status
//                 icons: low / out of ammo, casualties, moving, resupplying, under attack), drawn on the ImGui
//                 background draw list, culled and size-clamped
//   previews    : drop / container / airdrop placement ring projected on the ground, green / red with the refusal
//                 reason (Deploy::plan, Logistics::can*)
//   input       : produces Commands only (CommandQueue); never mutates game state directly
// Minimal clutter: no panels besides these; the debug panel (F1) stays available.
//
// Hotkeys (--game): Z rifle squad, X MG squad, C sniper, V ammo container, B ammo airdrop, T rotate the container,
// H halt (stop) the selection, Tab next squad, 1..9 select squad N, Esc cancel tool / clear selection.
#include "game/Commands.h"
#include "game/GameContext.h"
#include "game/UiActions.h"
#include "game/UiR20.h"
#include "game/UiGiants.h"

#include <functional>
#include <set>
#include <string>
#include <vector>

union SDL_Event;

namespace ttz {
struct AppState;
}

namespace ttz::game {
struct Obb;
struct Squad;
// owner R18: objects rotate with the mouse wheel only, fine steps (4 deg per notch, proportional for smooth trackpads);
// Shift + wheel snaps to the next 15 deg. Returns the new yaw (radians, 0..2pi).
float wheelRotate(float yaw, const union SDL_Event& e);


enum class Tool : uint8_t { Select, BuyRifle, BuyMG, BuySniper, PlaceContainer, Airdrop, BuildWall /* B2 */, BuyFlame /* 14d */,
                           BuyEngineer /* 14d */, ClearCar /* 14d: engineers remove a parked vehicle */,
                           Target /* UI: a selection / hover action waits for a ground click (beginTargeting) */ };

struct UiNotice { std::string text; double time = 0; bool bad = false; bool hasPos = false; V3 pos; uint32_t repeat = 1; };

// Screen rectangles of the HUD (pixels), refreshed every draw: features place their own panels with these so nothing
// overlaps the command bar (BuildingGame's panel sits above the selection panel).
struct HudLayout {
    float scale = 1.f;                 // UI scale (DPI / --ui-scale)
    float topBarBottom = 0.f;          // y below the top bar
    float barX0 = 0, barY0 = 0, barX1 = 0, barY1 = 0;   // command bar (tabs + cards)
    float panelX = 0;                  // left edge of the selection panel column
    float panelBottom = 0;             // y the next panel above the selection panel must end at
    float panelMaxW = 420.f;           // max width of a left-column panel
};

class GameUI {
public:
    // Input first (App::handleEvent forwards here before its own handling). True = consumed.
    bool handleEvent(AppState& app, const GameContext& ctx, const SDL_Event& e, CommandQueue& out);
    void draw(AppState& app, const GameContext& ctx, CommandQueue& out);
    Selection& selection() { return sel_; }
    Tool tool() const { return tool_; }
    void setTool(Tool t) { tool_ = t; }
    void notify(const std::string& text, bool bad, double time);
    void notifyAt(const std::string& text, bool bad, double time, V3 pos);   // clickable: jumps the camera to pos
    // ---- HUD registration API (UiActions.h; docs/GAMEPLAY_ARCHITECTURE.md "UI") ----
    void registerAction(UiAction a);
    void registerAction(UiCategory cat, const std::string& id, UiIcon icon, const std::string& label, std::function<int(const UiCtx&)> cost,
                        int hotkey, std::function<void(const UiCtx&)> onSelect, std::function<bool(const UiCtx&, std::string*)> enabled = {},
                        std::function<std::string(const UiCtx&)> tooltip = {});
    void unregisterAction(const std::string& id);
    void registerSelectionAction(UiSelectionAction a);
    void registerHoverProvider(const std::string& id, UiHoverProvider p);
    const std::vector<UiAction>& actions() const { return actions_; }
    void ensureBuiltinActions() { registerBuiltinActions(); }   // normally lazy (first draw / event); scripts / tests
    // Scripts / tests: run a registered action as if its card (or selection button) was clicked. False: unknown id.
    bool invokeAction(AppState& app, const GameContext& ctx, CommandQueue& out, const std::string& id);
    // Scripts / tests: click entry `k` of the world hover menu at a world point (the same providers / onClick as the
    // mouse path). Returns the entry label ("" = no menu / no such entry); `why` = the refusal when it is disabled.
    std::string clickHoverEntry(AppState& app, const GameContext& ctx, CommandQueue& out, V3 at, size_t k, std::string* why = nullptr);
    // The hovered object's primary entry (UiHoverMenu::primary) for a click on the object itself: runs it, or notifies
    // why it is refused. False when no provider owns an object with a primary entry there.
    bool hoverPrimary(AppState& app, const GameContext& ctx, CommandQueue& out, V3 ground, float sx, float sy);
    // Owner R18 #17: parked-car menus (UiHoverMenu::key >> 32 == 1, providers "car.*") never open on hover; a left
    // click on the car (or a right click with squads selected) pins the menu there until a click elsewhere, Esc, or
    // the car / menu is gone. False when no car menu exists at that ground point.
    bool openCarMenu(AppState& app, const GameContext& ctx, CommandQueue& out, V3 ground);
    bool carMenuOpen() const { return carPin_ || (hoverOpen_ && (hoverMenu_.key >> 32) == 1); }
    void closeCarMenu() { if (carPin_) { carPin_ = false; hoverOpen_ = false; } }
    void setCategory(UiCategory c) { tab_ = c; }
    UiCategory category() const { return tab_; }
    // A context action that needs a ground point: the next LMB on the ground calls fn (RMB / Esc cancel).
    void beginTargeting(const std::string& label, const std::string& hint, std::function<void(const UiCtx&, V3)> fn);
    // owner R18 #19: a rotatable targeting (floodlights). Call right after beginTargeting: the wheel turns targetYaw()
    // 15 deg (T 90); `preview` draws over the cursor ring every frame (cursor ground point, yaw); `onRotate` (optional)
    // runs on every turn (aiming a placed floodlight: the light turns live).
    using TargetPreview = std::function<void(const AppState&, V3 cursor, float yaw)>;
    void setTargetRotation(float yaw, TargetPreview preview, std::function<void(const UiCtx&, float)> onRotate = {}) {
        targetRot_ = true; targetYaw_ = yaw; targetPreview_ = std::move(preview); targetOnRotate_ = std::move(onRotate);
    }
    float targetYaw() const { return targetYaw_; }
    bool rotateTarget(AppState& app, const GameContext& ctx, CommandQueue& out, float deltaRad);   // false: no rotatable target
    void placeAt(AppState& app, const GameContext& ctx, V3 p, CommandQueue& out);   // a placement click at p (scripts too)
    const HudLayout& layout() const { return layout_; }
    // ---- World labels (decluttered): text over the 3D view is collected per frame and placed by priority; a label
    // that would overlap a higher-priority one tries a nudge, else is dropped; identical text close by is merged; labels
    // fade with zoom (minor ones first) and never cover the HUD panels. Priorities: kLabelCursor 100 (placement /
    // cursor), kLabelAlert 80 (breach, contested), kLabelSelected 60, kLabelStatus 40 (jobs, roles), kLabelInfo 20
    // (regions, radius hints), kLabelMinor 10 (squad numbers, stock counts).
    enum : int { kLabelMinor = 10, kLabelInfo = 20, kLabelStatus = 40, kLabelSelected = 60, kLabelAlert = 80, kLabelCursor = 100 };
    void worldLabel(float sx, float sy, const std::string& text, uint32_t col, int priority, bool centred = false, bool plate = true);
    // Sticky move pace for RMB orders chosen in the selection panel (0 auto, 1 run, 2 walk); Shift / Ctrl still override.
    int movePace = 0;
    // Scripted previews / captures: show the placement preview of `t` at a world point (no mouse needed).
    void forcePreview(Tool t, V3 pos) { tool_ = t; forced_ = true; forcedPos_ = pos; }
    void clearForcedPreview() { forced_ = false; tool_ = Tool::Select; }
    void clearForcedFlag() { forced_ = false; }
    // Height-grid pick (street, roof) under a screen point; false when the ray leaves the grid.
    static bool pickGround(const AppState& app, const GameContext& ctx, float sx, float sy, V3& out);
    static bool worldToScreen(const AppState& app, V3 p, float& sx, float& sy);   // scripts: synthetic mouse input
    // ---- Card keys: 1-7 = the cards of the active tab, Tab / Shift+Tab = tabs (owner round 15 #11; no letter keys).
    // B2 wall tool (FortUI.cpp): cheap wall, reinforced wall, gate (PROPOSED). Click adds points (snapped to
    // the 1 m grid / existing joints), drag = straight run in whole 4 m pieces (Ctrl: 1 m steps), Enter / double-click /
    // closing the loop confirms, Backspace undoes a point, Esc cancels. Container: the wheel rotates it (4 deg a notch, Shift 15).
    // 14d engineers (FortUI.cpp): engineers card, clear car (click it), single gate (click; wheel
    // rotates it; over a wall it replaces that part, next to a wall end it continues it), Ctrl+Z undoes the
    // newest unfinished placement. Wall tool: Shift snaps the direction to 15 deg steps (and 0 / 45 / 90 deg relative to
    // the previous leg / the wall it starts on snap magnetically within 4 deg); guide lines and a 1 m grid near the cursor.
    // owner R19 #12: double-click a unit (squad pin / soldier) or a Humvee: the camera follows it until the player moves
    // the camera (App [UI FOLLOW HOOK]: any pan / rotate / zoom input calls stopFollow) or presses Esc
    bool followPos(const GameContext& ctx, V3& out);   // false: nothing followed (or it is gone)
    void stopFollow() { followKind_ = 0; }
    void followSquad(const Squad& q);   // GameScript 'ui follow N' (same as a double-click)
    bool following() const { return followKind_ != 0; }
    // ---- R20 HUD (docs/R20_APPROVED.md, src/game/UiR20.h): gameplay fills the hooks; r20Stub = preview stub data
    struct R20Hooks { UiAbilityHooks abilities; UiGunHooks gun; UiRunnerHooks runners; } r20;
    bool r20Stub = false;   // GameScript 'ui r20stub on': abilities / gun Humvee / runner stub data (captures before C/D/B land)
    bool abilityTargeting() const { return !abilityTarget_.empty() && tool_ == Tool::Target; }
    // release: a category tab with nothing behind it is hidden (Abilities until the abilities gameplay fills r20.abilities)
    bool tabShown(UiCategory c) const { return c != UiCategory::Abilities || (bool)r20.abilities.list || r20Stub; }
    // ---- giants HUD (docs/GIANTS_APPROVED.md 6): gameplay fills the hook; giantStub = preview giants (GameScript 'ui giant')
    UiGiantHooks giants;
    std::vector<UiGiant> giantStub;
    static bool projectAny(const AppState& app, V3 p, float& sx, float& sy);   // screen point even off-screen / behind (arrows)
    // R20 (A / D): the gun Humvee's hybrid crew squad: 0 no, 1 aboard (or boarding) a gun Humvee, 2 on foot after bailing out
    int gunCrewState(const GameContext& ctx, const Squad& s) const;
    // release (A): a freshly landed squad shows no "Out of supply" for its first 90 s (the supply tip explains it once instead)
    double landedFor(const GameContext& ctx, const Squad& s) const;
    bool supplyWarn(const GameContext& ctx, const Squad& s) const;   // the "Out of supply" tag: out of the zone, landed > 90 s, not aboard a gun Humvee
    std::string squadLabel(const GameContext& ctx, const Squad& s) const;   // "Rifle squad 1", "Gun crew 1", "Gun crew 1 (on foot)"
        bool rotatesWithQE() const { return false; }   // owner R18: placements rotate with the wheel only; Q / E always turn the camera
    bool pauseMenuOpen() const { return pauseMenu_; }
    void pickSeat(int seat) { vehPickForce_ = seat; }
    void forceGameOver() { endEnabled_ = true; endForceReq_ = true; }   // GameScript 'ui gameover' (captures)
    void enableEndgame(bool on) { endEnabled_ = on; }   // GameScript 'ui endgame on': the loss rule shows its screen headless too
    bool gameOver() const { return over_; }
    float loadingForce = -1.f;   // GameScript 'ui loading F' (captures of the loading screen)
    void forceGfx(int q) { gfxForce_ = q; }   // GameScript 'ui gfx 0..3' (applied at the next drawMenus)
    void forceTips(bool on) { tipsForce_ = on; if (on) { tipsSeen_ = 0; tipCur_ = -1; } }   // GameUI script 'ui tips on|off'   // GameScript 'ui seat K' (Humvee unload picker captures)
    // script / capture hook: open the pause menu on a page (0 words, 1 settings, 2 key bindings) without pausing the
    // simulation clock; page < 0 closes it (GameScript 'ui menu pause|settings|keys|off')
    void openMenu(int page) { mainMenu_ = false; mainMenuDone_ = true; menuForced_ = page >= 0; pauseMenu_ = page >= 0; pauseWasOpen_ = pauseMenu_; pausePage_ = page < 0 ? 0 : page; }   // no open-transition reset of the page
    float gateYaw() const { return gateYaw_; }
    void setWallMode(uint8_t type, bool gate, bool wide = false) { tool_ = Tool::BuildWall; wallType_ = type; wallGate_ = gate; wallWide_ = gate && wide; wallPts_.clear(); forced_ = false; }   // [GATE HOOK] wide: R19 #11 vehicle gate
    void forceWallPreview(const std::vector<V3>& pts, uint8_t type, bool gate);   // scripts / captures
    float containerYaw() const { return containerYaw_; }
    // ---- B3a buildings (BuildingGame.cpp installs these): a left click that hits no squad goes to buildingClick
    // (true: a building was selected, the squad selection is kept so "Garrison" can use it); extra keys / panel.
    std::function<bool(AppState&, const GameContext&, float, float)> buildingClick;
    std::function<bool(AppState&, const GameContext&, const SDL_Event&)> buildingKey;
    std::function<void(AppState&, const GameContext&)> buildingDraw;
    std::function<bool(const Obb&)> isDismantleJob;   // R19 #6 (StructuresGame): an engineer job box is a dismantle order
    const Selection& selectionConst() const { return sel_; }
private:
    void selectAt(AppState& app, const GameContext& ctx, float x, float y, bool additive, CommandQueue& out);
    void selectBox(AppState& app, const GameContext& ctx, float x0, float y0, float x1, float y1, bool additive, CommandQueue& out);
    void drawTopBar(AppState& app, const GameContext& ctx);
    void drawBuildBar(AppState& app, const GameContext& ctx, CommandQueue& out);
    void drawSelection(AppState& app, const GameContext& ctx, CommandQueue& out);
    void drawMarkers(AppState& app, const GameContext& ctx);
    void drawSupplyZone(AppState& app, const GameContext& ctx);   // GAME_DESIGN 2a: zone edge (squad selected / income tip)
    int supplyTipFrame_ = -10;
    // R20 HUD state
    std::string abilityTarget_;     // ability being aimed (Tool::Target)
    float runHeading_ = 0.f;        // the run heading the wheel turns (rad)
    double runnerAlertT_ = -1e9;    // last "Runners!" alert (one per wave)
    struct StubRun { double callT = -1e9; std::string id; V3 target{}; } stubRun_;
    double stubCool_[2] = {-1e9, -1e9};
    void registerAbilityActions();
    void drawAbilityBanner(AppState& app, const GameContext& ctx);
    void drawRunnerAlerts(AppState& app, const GameContext& ctx);
    void drawRunPlan(const AppState& app, const GameContext& ctx, const UiRunPlan& p, bool fire);
    bool abilityList(const GameContext& ctx, std::vector<UiAbility>& out);
    bool abilityPlan(const GameContext& ctx, const std::string& id, V3 target, float heading, UiRunPlan& out);
    bool abilityStatus(const GameContext& ctx, UiRunStatus& out);
    bool gunView(const GameContext& ctx, int vehicleId, UiGunVehicle& out);
    mutable std::vector<std::pair<uint32_t, double>> landedAt_;   // squad (packed id) -> game time it first stood on the ground
    mutable std::set<uint32_t> gunCrews_;   // squads that crewed a gun Humvee (packed ids): "(on foot)" after a bail-out
    struct GiantSeen { int id = 0; float lag = 1.f; float shownHp = 1.f; double alertT = -1e9; double hitT = -1e9; };
    std::vector<GiantSeen> giantSeen_;
    void drawGiants(AppState& app, const GameContext& ctx);
    const GameContext* r20Ctx_ = nullptr;   // for the targeting preview (AppState-only callback)
    int followKind_ = 0;            // 0 none, 1 squad, 2 vehicle
    SquadId followSquad_{};
    int followVeh_ = 0;
    std::string followName_;
    void drawFollowChip(AppState& app);
    // R19 #13: controlled-zone outline, cached per territory version (FortUI.cpp drawTerritory)
    struct ZoneShape { float y = 0; std::vector<std::vector<float>> loops; std::vector<int> fill; };   // xz pairs; fill: triangles (indices into loops[0])
    std::vector<ZoneShape> zones_;   // per region slot
    uint64_t zonesVersion_ = ~0ull;
    void drawPreview(AppState& app, const GameContext& ctx);
    void drawNotices(AppState& app, const GameContext& ctx);
    // HUD 2 (HudBar.cpp): command bar, selection panel, top bar, feed, hover menus, placement banner
    void registerBuiltinActions();
    bool actionHotkey(AppState& app, const GameContext& ctx, const SDL_Event& e, CommandQueue& out);
    void drawPlacementBanner(AppState& app, const GameContext& ctx, CommandQueue& out);
    void drawHoverMenu(AppState& app, const GameContext& ctx, CommandQueue& out);
    void watchEvents(const GameContext& ctx);
    void registerFortActions();   // FortUI.cpp: walls / gate / engineers / clear car cards
    struct WorldLabel { float x, y; std::string text; uint32_t col; int prio; bool centred, plate; };
    std::vector<WorldLabel> labels_;
    bool pauseMenu_ = false;        // Esc with nothing to cancel: Resume / Quit (HudBar.cpp drawPauseMenu)
    float selScroll_ = 0.f;         // selection panel member list scroll (fixed-size panel)
    void drawPauseMenu(AppState& app);
    // v2 menus (HudMenus.cpp): pause words + settings column + key bindings page, minimal main menu (windowed only)
    void drawMenus(AppState& app);
    // [UI ENDGAME] game over + run summary (HudMenus.cpp): every soldier dead and funds below the cheapest squad
    void drawEndgame(AppState& app, const GameContext& ctx);
public:
    void updateEndgame(const GameContext& ctx);   // GameWorld::tick [UI ENDGAME HOOK]
private:
    bool over_ = false, endShown_ = false, endForceReq_ = false, endEnabled_ = false, everDeployed_ = false;
    double lossSince_ = -1.0, firstDeployAt_ = -1.0;
    struct RunStats { int day = 0; uint64_t kills = 0, biggestNight = 0; double earned = 0, lasted = 0; int squads = 0; } end_;
    uint64_t peakWave_ = 0;
    int squadsSeen_ = 0;
    void drawVehiclePanel(AppState& app, const GameContext& ctx, CommandQueue& out);   // 14f Humvee (HudBar.cpp)
    int pausePage_ = 0;             // 0 words, 1 settings, 2 key bindings
    int menuConfirm_ = 0;           // 1: inline "quit?" confirm open
    bool pauseWasOpen_ = false;     // open / close sounds on transitions (Esc toggles pauseMenu_ in GameUI.cpp)
    bool mainMenu_ = false, mainMenuDone_ = false;   // main menu once at start (windowed, unless --skip-menu; headless only via 'ui menu main')
public:
    // script / capture hook (GameScript 'ui menu main'): the main menu without pausing the simulation clock
    bool gameRunning_ = false;      // a game was started: the main menu offers Continue
    void openMenuConfirm(int c) { menuConfirm_ = c; }   // captures: 1 quit, 2 new game (abandon)
    void openMainMenu() { gameRunning_ = true; mainMenu_ = true; mainMenuDone_ = true; menuForced_ = true; pauseMenu_ = false; pauseWasOpen_ = false; pausePage_ = 0; menuConfirm_ = 0; }
private:
    float busVol_[6] = {1.f, 1.f, 1.f, 1.f, 1.f, 1.f}, uiScaleDrag_ = -1.f;   // pause settings: master + 5 audio buses
    bool busMute_[6] = {false, false, false, false, false, false};
    std::vector<SoldierId> vehPick_;   // Humvee unload picker: crew chosen to get out (empty = everyone)
    int vehPickVeh_ = -1;
    uint32_t tipsSeen_ = 0;            // first-play tips already shown (bit per tip; saved in settings.json)
    bool tipsOff_ = false, tipsForce_ = false;   // Settings: tips off; script 'ui tips on' (headless captures)
    int tipCur_ = -1; double tipShownAt_ = 0;
    int vehPickForce_ = -1;            // script / capture: toggle this seat once (GameScript 'ui seat K')
    bool menuForced_ = false;       // opened by a script (stays open while the sim runs)
    bool settingsLoaded_ = false;   // settings.json applied (windowed runs only)
    float uiScaleUser_ = 0.f;       // 0 = automatic (display scale), else the user's UI scale
    std::string settingsSnap_;      // last saved settings text (save on change)
    int gfxForce_ = -2;
    int gfxPreset_ = 2;             // Settings graphics quality: 0 Low, 1 Medium, 2 High (default: engine defaults), 3 Ultra, -1 custom
    void loadSettings(AppState& app);
    void saveSettings(AppState& app);
    std::string settingsText(const AppState& app) const;
    const UiAction* cardForDigit(int n) const;   // n-th (0-based) card of the active tab (number keys)
    int digitOf(const UiAction& a) const;        // its number key 1-9 (0: none)
    std::vector<float> hudRects_;   // x0 y0 x1 y1 of this frame's HUD panels (labels never cover them)
public:
    void addHudRect(float x0, float y0, float x1, float y1) { hudRects_.insert(hudRects_.end(), {x0, y0, x1, y1}); }   // cards (BuildingGame): pins / labels keep off
private:
    std::vector<float> tokenRects_; // x0 y0 x1 y1 of this frame's squad pins (world labels move above them, A R18)
    void flushWorldLabels(AppState& app);
    // R16 squad pins (preview screens_b TTZ.marker "squad"): collected in drawMarkers, drawn after the HUD panels are
    // known (drawSquadPins, background list, pushed out of hudRects_); x, y = the stem foot on screen.
    struct SquadPin { float x, y, hp; const char* icon; uint32_t number; bool sel, hit; uint8_t ammo; bool gas; std::string name; bool noSupply = false; };
    std::vector<SquadPin> pins_;
    void drawSquadPins(AppState& app);
    std::vector<UiAction> actions_;
    std::vector<UiSelectionAction> selActions_;
    std::vector<std::pair<std::string, UiHoverProvider>> hover_;
    bool builtins_ = false;
    UiCategory tab_ = UiCategory::Units;
    float tabAnim_ = 0.f, barScroll_ = 0.f, barScrollGoal_ = 0.f, panelAnim_ = 0.f;
    HudLayout layout_;
    std::string targetLabel_, targetHint_;
    std::function<void(const UiCtx&, V3)> targetFn_;
    bool targetRot_ = false;
    float targetYaw_ = 0.f;
    TargetPreview targetPreview_;
    std::function<void(const UiCtx&, float)> targetOnRotate_;
    UiHoverMenu hoverMenu_;
    bool hoverOpen_ = false;
    bool carPin_ = false;            // R18 #17: a clicked car menu, pinned at carPinG_ while its key stays carPinKey_
    uint64_t carPinKey_ = 0;
    V3 carPinG_{};
    double hoverSeen_ = -100, hoverOverMenu_ = -100;
    std::vector<uint32_t> prevFlags_;
    std::vector<size_t> seenRubble_;
    size_t rubbleCount_ = 0;
    std::vector<int> prevAlive_;
    std::vector<double> lastAttackNote_;
    double fundShown_ = -1, fundFlashT_ = -100;
    int fundFlashDir_ = 0;
    float tabIndX_ = -1, tabIndW_ = 0;
    std::set<std::string> wasActive_;   // v2 HUD: cards that were active last frame (pop when switched on)
    std::string revealId_;
public:
    std::string forceTip;            // scripts / captures: show this card's tooltip (headless shots have no mouse)
    bool forceHover = false;         // scripts / captures: the hover menu at the forced preview position
private:
    // B2 (FortUI.cpp)
    bool wallEvent(AppState& app, const GameContext& ctx, const SDL_Event& e, CommandQueue& out);
    void confirmWall(const AppState& app, const GameContext& ctx, CommandQueue& out);
    void drawWallPreview(AppState& app, const GameContext& ctx);
    void drawTerritory(AppState& app, const GameContext& ctx);
    bool constructionKey(AppState& app, const GameContext& ctx, const SDL_Event& e, CommandQueue& out);   // 14d (FortUI.cpp)
    bool clearCarCheck(const AppState& app, const GameContext& ctx, V3 p, const char** why) const;
    void drawClearPreview(AppState& app, const GameContext& ctx);
    void drawEngineerZones(AppState& app, const GameContext& ctx);
    void drawConstruction(AppState& app, const GameContext& ctx);
    V3 angleSnap(const GameContext& ctx, V3 from, V3 to, bool force) const;
    float gateYaw_ = 0.f;
    uint8_t wallType_ = 0;
    bool wallGate_ = false;
    bool wallWide_ = false;   // [GATE HOOK] R19 #11 vehicle gate tool (single placement, wheel rotation)
    std::vector<V3> wallPts_;
    bool wallDown_ = false, wallDragging_ = false;
    float wallDownX_ = 0, wallDownY_ = 0;
    void drawAiDebug(AppState& app, const GameContext& ctx);   // F6: what each soldier thinks (target line, state, stamina)

    Selection sel_;
    Tool tool_ = Tool::Select;
    bool rmbDown_ = false;
    float rmbX_ = 0, rmbY_ = 0, rmbTravel_ = 0;
    bool lmbDown_ = false, boxing_ = false;
    float boxX0_ = 0, boxY0_ = 0, boxX1_ = 0, boxY1_ = 0;
    float containerYaw_ = 0.f;
    bool forced_ = false;
public:
    bool aiDebug = false;            // F6 overlay (scripts: "key f6"); public so tests / screenshots can turn it on
private:
    V3 forcedPos_;
    V3 orderMarker_;
    double orderMarkerT_ = -100;
    std::vector<UiNotice> notices_;
    double now_ = 0;
};

} // namespace ttz::game
