// SpeedForce: a ViceHook plugin for GTA VI. A combo turns Jason into the VicePeds character "Flash" and switches on a
// speed mode of its own (steering, braking, obstacle look-ahead); the same combo turns it back.
//
// Layout (so later features slot in without touching the rest):
//   common.h / util.cpp  config (SpeedForce.ini), log (SpeedForce.log), small math and game helpers
//   swap.cpp             the character change (VicePeds' protocol: CHANGE_PLAYER_PED into a spawned Flash ped)
//   movement.cpp         the speed mode: input -> heading and speed -> force on the ped, look-ahead, no ragdoll
//   main.cpp             the script loop, input, combo, hotkeys, overlay (status, flash, debug)
// Planned, not built yet: wall running (movement: a "surface" state next to ground/air), the lightning trail (a
// module fed with the ped's positions each frame), slow motion for the world (SET_TIME_SCALE with the player's own
// speed scaled up to match).
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <string>
#include "natives.h"
#include "worker.h"

namespace sf {
constexpr const char* kVersion = "1.3.0";

struct Config {
    // [transform]
    int comboPresses = 5;
    float comboWindow = 1.5f;
    bool requireSprint = true;
    bool swapCharacter = true;
    bool fallbackOwn = true;  // [transform] fallback_own: no Flash to be had (VicePeds off) -> the speed mode as the own character
    uint64_t flashModel = 0xF999D1F78C5B3D8Bull;  // csw_flash_10, the VicePeds character "Flash"
    bool flashEffect = true;
    bool camOnlySmooth = true;     // the speed camera only while our ticks run on every frame (else it stutters)
    bool selfTest = false;         // [debug] self_test: find what costs the ticks, once, while standing
    bool leanPivotFeet = true;     // lean about the feet (with sparse ticks: about the hips, so the camera's target stays put)
    bool camSmoothHeight = true;   // Phase 8: the speed camera does not follow every bump
    float camHeightTime = 0.18f;   // seconds
    // [effects]
    bool fxOn = true, fxOverlay = true, fxBolts = true, fxTrails = true, fxVignette = true, fxLights = true, fxSparks = false;
    bool fxTrailGlow = true;       // [effects] trail_glow: the soft glow at the body the streaks start in
    float fxTrailWidth = 1.f, fxTrailBright = 1.f;
    bool fxBodyParticles = false, fxShake = true, fxLevelPulse = true;
    int fxQuality = 2;             // 1 low, 2 medium, 3 high
    float fxBoltAmount = 1.f, fxBlue = 0.05f, fxTrailLength = 1.f, fxVignetteStrength = 1.f, fxLightStrength = 1.f;
    float fxBlood = 1.f;           // [effects] blood: 0 none .. 2
    int fxColor = 0;  // tone.h's order: orange, red, yellow, blue, purple, green, white, black, custom
    int fxTrailColor = -1;  // the trail's: -1 the lightning's
    uint32_t fxRgb = 0xFF8000, fxTrailRgb = 0xFF8000;  // the custom ones
    // [hud]
    bool hudOn = true, hudBanners = true;
    float hudX = 0.87f, hudY = 0.86f, hudScale = 1.f, hudBannerY = 0.20f;
    // [sound]
    bool sndOn = true;
    float sndMaster = 0.8f, sndCrackle = 0.5f, sndWind = 0.7f, sndBang = 1.0f, sndLevel = 0.8f, sndZap = 0.45f;
    bool seamless = true;          // Phase 4: a change while running keeps the run going
    bool prepareAhead = true;      // the Flash ped and the carrier are made ahead (hidden), so the change takes no time
    bool keepWeapons = true;       // Flash gets the weapons the own character carries, with their ammunition
    bool keepWanted = true;        // the stars stay the same through a change of the figure
    bool police = true;       // [police] war: the police know him as Flash and shoot at him
    bool policeNormal = true;  // from three stars on also while the speed mode is off (without a gun in his hand the game's police only ask him to surrender, even at six)
    bool policeCrimes = true;  // what he does with his powers is reported by those who see it
    int policeMax = 6;         // ... up to so many stars
    bool policeJerk = false;     // every bullet throws his body about (user, 2026-12-27: "turn ragdoll off again": under fire it looks like one)
    bool policeRedEdge = false;  // the red edge of the screen at every hit (user, 2026-12-27: far too much once they really shoot)
    bool godMode = false;      // [player] god_mode: nothing hurts the player, as Flash or not, with the speed mode or without it
    int policeHits = 1;        // their bullets: 0 as the game has it, 1 felt whatever God Mode another mod has on, 2 they hurt in spite of it

    bool policeBackup = true; // ... and more and more of them come
    float policeStrength = 1.f;  // how many, against the usual number
    bool ownFollows = true;        // the parked own character stays under Flash's feet (far from the player, it makes the game run mods on a third of the frames)
    float ownBelow = 8.f;          // this far below Flash, m
    float chargeTime = 0.7f;       // a change from standing: this long a charge-up first (0 = none)
    float statusX = 0.015f, statusY = 0.735f;
    // [levels]
    bool levels = true;            // one press of the combo button cycles level 1 -> 2 -> 3 -> 1
    float singlePressDelay = 0.4f; // a lone press counts only after this long without another one
    float levelKmh[3] = {200.f, 350.f, 500.f};
    float levelFx[3] = {0.45f, 0.7f, 1.0f};  // effect strength of each level (lightning, streaks, pulse, sound)
    float levelEase = 1.2f;        // seconds for the speed limit to settle on a new level
    int startLevel = 1;
    // [everyday] level 0: a calm pace for the city. [boost] he walks and sprints as anybody, and runs while R2 is held
    bool everyOn = true;
    float everyKmh = 100.f, everyAccel = 3.5f, everyRoad = 0.4f, everyFx = 0.3f;
    bool boostOn = false;
    // [speed]
    float maxSpeedKmh = 500.f;
    float accelTime = 2.0f;        // 0 to about 95 % of max
    float releaseStopTime = 0.6f;  // max to 0 with nothing held
    float brakeStopTime = 0.3f;    // max to 0 with the brake
    // [steering]
    float steerRate = 90.f;        // degrees per second at full A/D or full stick
    float steerRamp = 0.2f;        // seconds for A/D to reach full steering
    float steerAtMax = 0.6f;       // steering rate factor at max speed
    float gripRate = 300.f;        // degrees per second the run direction follows the wanted one
    float gripAtMax = 0.8f;
    float stickDeadzone = 0.1f;
    bool mouseSteers = true;       // turning the camera turns the run direction
    // [physics]
    float forcePerUnit = 0.8f;     // m/s per unit of force on the ground (Kerosene measured it, 2026-12-02)
    float maxForce = 150.f;
    float integralGain = 2.5f;
    float animRateMax = 1.15f;     // the game drops move rates above 1.15
    float turnEase = 8.f;
    float padSteerDead = 7.f;      // degrees of stick tilt around straight ahead that stay exactly straight
    float padSteerCurve = 1.5f;    // stick steering response (1 = straight, 2 = squared)
    float steerAtSlow = 1.5f;      // steering rate factor at walking pace (steer_at_max: at 500 km/h)
    float stickSmooth = 0.06f;     // stick_smooth: seconds; takes the tremor out of the thumb, big movements pass at once
    bool stickCentre = true;       // stick_centre: the stick's own middle is learned while it rests (drift)
    bool straighten = true;        // straighten: let go of the stick, and the turn ends at once instead of running on
    float roadHelp = 0.f;          // road_help: 0 off .. 1: holds him gently on the road while he runs along it
    float legBoost = 0.f;
    bool research = false;         // [research] enabled: look for the move rate in memory
    float legTry = 3.f;
    float researchWrite = 0.f;     // [research] write
    float researchSprint = 0.f;    // [research] sprint
    bool camEnabled = true;        // [camera] speed camera
    float camStartKmh = 60.f;      // effect starts here
    float camFullKmh = 300.f;      // full effect here
    bool roomGuard = true;         // [speed] room_guard: slower while the game has hardly any room left for the loaded world
    float roomWorld = 0.80f, roomWorldScale = 1.f;  // room_world, room_world_scale: in slow motion the world runs this fast from there on, until it has emptied
    float roomFrom = 0.90f, roomTo = 0.97f;  // room_from, room_to: how full it is when he begins to slow down, and when he is slowest
    float camFovExtra = 12.f;      // degrees added to the field of view at full effect
    float camPullBack = 3.0f;      // metres further back at full effect
    float camHeight = 0.5f;        // metres higher at full effect
    float camDistFullKmh = 110.f;  // the distance is all there from this speed on (the field of view goes on to full_kmh)
    float camHold = 1.5f;          // seconds the distance stays after the speed drops (hitting something), before it eases in
    bool camPitchLimit = true;     // the view is kept from tipping far up or down by itself
    float camPitchMin = -30.f, camPitchMax = 8.f;  // degrees: looking down at most, looking up at most
    // 0.9.0
    bool infiniteSprint = true;    // [speed] infinite_sprint: the stamina never runs out in the speed mode
    bool fxBoltDepth = true, fxBoltBody = false;  // [effects] bolt_depth: the body hides what is behind it; bolt_body (tests): show that body
    float fxBoltWidth = 1.f, fxBoltBright = 1.f, fxBoltGlow = 1.f;
    float fxLightBase = 0.f;       // [effects] light_base: the share of the body light that is always on (0: only the lightning lights)
    bool fxTint = true;            // [effects] screen_tint: a faint orange filter over the picture while running
    float fxTintStrength = 1.f;
    // [speedster]
    bool spdOn = true;
    float spdRunScale = 0.5f;      // the world's speed in the running speedster mode
    float spdStandScale = 0.1f;    // and in the one started while standing
    float spdTapWindow = 0.5f;     // two presses within this many seconds
    bool spdHid = true;            // a PlayStation pad's d-pad is read from the pad itself
    float spdWalkKmh = 6.f, spdJogKmh = 16.f, spdSprintKmh = 30.f;  // the pace in the standing mode, real time
    float spdEase = 0.30f;         // seconds for the world to slow down or speed up again
    bool spdFeltSpeed = true;      // the HUD shows the speed against the slowed world
    // 0.10.0: the real speedster (the world slow, the player in real time)
    bool warpOn = true;            // [timewarp] enabled: the player's animation gets its own time step (build 1.0.2.1 only)
    bool legRate = true;           // [timewarp] leg_rate: the speed mode's arms and legs get faster with the speed
    float legRateMax = 1.8f;       // their pace at level 3's limit
    float legRateFromKmh = 60.f;   // from this speed on it grows
    bool spdOwnTime = true;        // [speedster] own_time: Flash's animation runs in real time while the world is slow
    bool spdSceneOut = true;     // scene_exit_normal: standing up out of a scene, the world runs normally for that moment
    bool spdClock = true;         // own_clock (0.12.0): the player's own clock: he, his doings and his car in real time (pclock.cpp)
    bool spdLevelSpeed = false;   // level_speed: the level's speed (200/350/500) in the slow world too, if he ran when it began
    bool spdFree = true;           // stand_free: in the standing mode the game moves Flash (weapons, fists, doors work)
    bool spdAirFix = true;         // air_fix: jumps and falls in real time in the standing mode
    bool hidSticks = true;         // [steering] hid_sticks: a PlayStation pad's stick, triggers and X straight from the pad
    uint64_t spdCarrierModel = 0x7F6580222551992Eull;  // [speedster] carrier_model: the carrier at a walker's pace (wheelchair: a person's size)
    float spdStopDist = 0.40f;
    bool spdGhostVel = true;    // the ghost carrier is told its speed (the game picks the jog by it)
    bool spdPhase = true;       // held against a thing, he goes through it after a moment (never stuck)
    float spdPhaseAfter = 1.0f;
    bool spdGlass = true;       // the walker's rays see glass (a shop's front, a glass door)     // stop_distance: this far from a wall he stands, at a walker's pace
    bool spdPush = true;           // push_objects: leaning on a door or a thing for a moment pushes it, slowly
    float spdPushKmh = 2.5f;
    bool spdGhost = true;          // ghost_carrier: the things of a room let the carrier through; the mod decides what stops him
    bool spdDoors = true;          // doors: a thin upright thing (a door) he walks through
    bool spdSemi = true;           // semi_auto: pistols, revolvers, shotguns and sniper rifles fire once per pull
    float spdSemiGap = 0.2f;
    bool spdAmmo = true;           // real_ammo: the mod's shots take the weapon's ammunition (the game's own records)
    float spdReload = 1.6f;        // reload_time: an empty magazine is full again after so many real seconds
    bool spdShots = true;          // instant_shots: in the slow motion the mod fires the weapon's bullets itself, at once
    bool spdKeepGun = true;        // keep_gun: a gun the game puts away after the mod's shots goes back into his hand
    float spdShotGap = 0.14f;      // shot_interval, real seconds
    int spdShotDamage = 35;
    int spdBullets = 2;            // bullets: 1 from the muzzle at the world's pace, 2 they hit at once
    bool spdGait = true;           // force_gait: on the carrier in the slowed world the game is told his way of moving at once
    float spdAirGravity = 1.f;     // air_gravity: his gravity there (1 = the world's 9.81 in real time)
    bool spdLook = true;           // world_look: the slow world a little cooler and darker at the edge
    float spdLookStrength = 1.f;
    bool spdAfter = true;          // afterimages: faint images of the body where it just was
    float spdAfterStrength = 1.f;
    // [fist] the lightning fist
    bool fistOn = true, fistTarget = true, fistCars = true, fistMarker = true;
    float fistRadius = 45.f;
    // [gait] his run at speed
    bool gaitOn = true;
    float gaitFrom = 16.f, gaitPace = 1.f, gaitLean = 1.f;
    // [attack] its four attacks. The pad: with R2 held; the keyboard: with the left mouse button held
    bool atkOn = true, atkPunch = true, atkVibe = true, atkCombo = true, atkBolt = true, atkDeadly = true, atkShake = true, atkFx = true;
    bool atkAir = true, atkDust = true, atkGhosts = true, atkPause = true;  // bent air, dust, the ghosts of his arms, the last blow stands still
    float atkBolts = 1.f, atkAirStrength = 1.f;
    bool knifeOn = true;       // the knife attack
    float knifeRange = 18.f;   // how far away somebody may stand, m
    int knifeStabs = 36;       // how often he stabs
    float atkStrength = 1.f;
    float sndAttack = 0.9f;
    // [phase] going through doors
    bool phaseOn = true;
    bool phaseAlways = true;       // in normal time as well
    bool phasePeople = true;       // vibrating in normal time: through people as well, nothing happens to them
    bool phaseCars = true;         // vibrating: through the doors of vehicles, shut or open
    bool phaseGates = true;        // ... and through gates, garage doors and barriers
    bool phaseShred = true;        // vibrating in the slowed world: whoever he runs through falls apart
    bool phaseFx = true;
    float phaseStrength = 1.f, phaseShift = 1.f;  // the picture's strength, and how far its doubles stand off
    float sndPhase = 0.6f;
    bool spdTrail = true;             // the streaks also at a walk in the slowed world
    float spdTrailStrength = 1.f;
    bool spdHeart = true;          // heartbeat: a low pulse while the world is slow
    bool spdWatchdog = true;       // watchdog: the world's speed goes back by itself when the mod stops ticking
    float sndWhoom = 0.9f, sndHeart = 0.55f;  // [sound] whoom, heartbeat
    float camBlur = 0.0f;          // motion blur strength at full effect (0: it made the picture go soft at speed)
    float camEase = 3.f;           // how fast the effect follows the speed            // [research] leg_try: the rate written while trying a slot          // extra animation updates per tick at top speed (0 = off)
    uint64_t carrierModel = 0xF72D33977C9E3BBBull;  // blazer4 (Street Blazer quad): the invisible carrier
    bool setHeading = true;
    bool groundSnap = true;
    float snapMaxHeight = 1.5f;    // metres of air under the feet still pulled back down
    float snapDownSpeed = 8.f;
    bool noRagdoll = true;
    bool noFallDamage = true;
    // [ground]: on the carrier, the run follows the ground's shape (slopes, crests, dips, kerbs, stairs)
    bool groundFollow = true;
    float dropHeight = 2.0f;       // it only leaves the ground where the ground falls away by more than this at once
    // INI [smooth]: what keeps the picture steady at speed
    bool smoothGhost = true;       // at speed the carrier has no physics: no bouncing wheels, no knocks from people and small things
    float smoothSnap = 0.08f;      // seconds the ground's height is eased over (a kerb is a short ramp, not a step); 0 = as measured
    bool smoothThin = true;        // thin things (posts, signs, fence panels) are run through; thick ones and buildings stop him
    float smoothSide = 0.40f;      // metres kept to a wall beside him
    float camTurnTime = 0.04f;     // seconds the camera's turning is eased over (0 = as the game turns it)
    bool smoothEven = true;        // every frame moves him by the same step (the frame times of the game vary by 10 %)
    // The settings menu ([menu])
    bool menuOn = true;
    float menuPadHold = 1.0f, menuScale = 1.f, menuMouseSpeed = 1.f;
    bool menuMouse = true;
    // Phase 3: running on water ([water])
    // [wall] running up walls
    bool wallOn = true, wallDown = true;   // enabled; down: over a roof's edge he runs down the wall
    bool slideOn = true, slideSparks = true;  // [slide]
    float slideMinKmh = 40.f, slideTime = 1.7f;
    float wallMinKmh = 60.f;               // from this speed on
    float wallPace = 1.0f;                 // the share of the level's speed he has on a wall
    float wallBoost = 1.6f;                // R2 / Shift: so many times faster
    float wallCam = 1.f;                   // how much the camera turns with him (0: not at all)
    bool wallSparks = true;                // sparks where his feet hit the wall
    bool waterOn = true, waterSpray = true;
    float waterMinKmh = 100.f, waterSinkTime = 1.f, waterSprayAmount = 1.f, waterLift = 0.30f, waterCalm = 1.f;
    // Phase 4: the navigation ([nav])
    bool navOn = true, navRoad = true, navDistance = true, navClear = true;
    bool navZoom = true;       // the minimap zooms out with the speed, as in a car
    float navZoomK = 1.f;      // how strongly (0.3 .. 1.5)
    float navRadius = 25.f;
    float sndWater = 0.9f, sndArrive = 0.8f;  // [sound] water, arrive
    bool fxSync = true;            // the effects are placed against the camera of the same frame as the body
    float groundGain = 12.f;       // how hard the height is pulled to the ground (1/s)
    // [jump]
    bool jump = true;              // a jump of our own while riding: the speed stays, the landing is clean
    float jumpSpeed = 6.5f;        // m/s up
    float airSteer = 0.35f;        // steering in the air, as a share of the ground's
    // [animation]
    bool forceSprint = true;       // stage A: keep the sprint going while the throttle is held
    int sprintMode = 3;            // 1 = sprint control held, 2 = desired move blend ratio, 3 = both
    bool lean = true;              // stage B: the whole body leans (forward with speed, into curves, back on braking)
    float leanMax = 16.f;          // degrees forward at lean_full_kmh
    float leanMin = 4.f;           // degrees forward as soon as he rides
    float leanFullKmh = 350.f;
    float leanCurve = 14.f;        // degrees into a curve at most
    float leanBrake = 10.f;        // degrees back while braking
    float leanEase = 5.f;          // how fast the lean follows (1/s)
    float leanSign = -1.f;         // which way the game's pitch leans forward (-1 or 1)
    float rollSign = 1.f;
    // [obstacles]
    bool obstacles = true;
    float lookahead = 0.35f;       // seconds of travel probed ahead
    float slideAngle = 50.f;       // hitting a wall at less than this angle slides along it, more brakes
    float stopDistance = 1.2f;
    float sideOffset = 0.35f;
    int probeFlags = -1;
    // 0.12.0
    bool gunFrees = true;          // [speed] gun_frees: aiming or shooting with a gun in his hand, he stops running and the game has him
    bool doorsSolid = true;        // [obstacles] doors_solid: doors, vault doors too, stop him unless he vibrates
    bool solidOn = true;           // [obstacles] solid: the new way: walls and fences hold at any speed (off: as in 0.11)
    bool knockOn = true, knockCars = true, knockPeople = true;  // [obstacles] knock, knock_vehicles, knock_people
    float knockStrength = 1.f;     // [obstacles] knock_strength
    bool unstick = true;           // [obstacles] unstick: stuck in something: back to the last free place
    bool hopHedges = true;         // [obstacles] hop_hedges: over hedges up to 4 m
    float fallGravity = 26.f;      // [ground] fall_gravity: m/s2 where the ground ends (9.81 looks like floating at speed)
    bool preload = true;           // [ground] preload: the game is asked for the ground ahead
    bool underGuard = true;        // [ground] back_if_under_map
    // [keys]
    float padBrakeTrigger = 0.5f;  // LT
    // [log]
    float sampleInterval = 0.25f;
    bool logSamples = false;
    bool debugOverlay = false;
    bool test = false;             // [test] enabled: the command file (test.h)
    bool lab = false;              // the same, but not with [test] as_final = 1: everything runs as it does without tests, only the commands work
};
extern Config cfg;

// util.cpp
void setModule(HMODULE m);
void setIniFile(const std::wstring& path);  // tests: read another file than SpeedForce.ini (empty: that one again)
const std::wstring& dir();
void loadConfig();
// The INI as text: a value as it stands in the file (without its comment), and a value written in place: its line keeps
// its comment, a key or section the file doesn't have yet is added. iniSet returns false when the file can't be written.
std::wstring iniGet(const wchar_t* sec, const wchar_t* key);
bool iniSet(const wchar_t* sec, const wchar_t* key, const wchar_t* value);
std::wstring keyName(int vk);      // as the INI spells a key: "F8", "Shift", "X"
std::wstring padName(WORD button); // "Y", "DpadLeft", "Back"
void log(const char* fmt, ...);
void logFlush();
void logClose();
void notify(const char* fmt, ...);
double now();  // seconds, QPC
uint32_t joaat(const char* s);
bool keyHeld(int vk);  // only while the game window is in front
void testKeys(const int* vks, int n, double seconds);  // tests: these keys and mouse buttons count as held for so long
bool testHeld(int vk);
bool gameInFront();
// The gameplay camera's heading in degrees. This build gives camera rotations in radians (Kerosene found it, and so
// does learnCamUnits here: it compares where the camera looks with where the player is, as Kerosene does).
float camYaw();
// A run up a wall and off it ends with him running another way than the game's own camera looks. The speed camera (and the
// steering with it) then looks so many degrees beside the game's; it is worked off by turning the game's camera (camera.cpp).
float camTurn();
void setCamTurn(float degrees);
void learnCamUnits();
int camUnits();  // 0 not known yet (radians assumed), 1 degrees, 2 radians

bool parseHex(const std::wstring& s, uint32_t& rgb);  // "FF8000", "#ff8000"; false (and RGB as it was) when it is none
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float wrap180(float a) {
    a = std::fmod(a + 180.f, 360.f);
    if (a < 0) a += 360.f;
    return a - 180.f;
}
constexpr float kDeg = 3.14159265f / 180.f;
inline Vector3 vec(float x, float y, float z) {
    Vector3 v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}
// GTA headings: degrees, 0 = north (+Y), counter-clockwise. Unit vector on the ground for a heading.
inline void headingDir(float h, float& x, float& y) {
    x = -std::sin(h * kDeg);
    y = std::cos(h * kDeg);
}
void askPhase();  // main.cpp: a test's press of the phasing button
inline float dirHeading(float x, float y) { return std::atan2(-x, y) / kDeg; }

// game helpers
inline Ped me() { return PLAYER::PLAYER_PED_ID(); }
inline bool same(Entity a, Entity b) { return a.a == b.a && a.b == b.b; }
inline uint64_t modelOf(Entity e) { return vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, e); }  // 64-bit model key
inline Vector3 speedVector(Entity e) { return vh::invoke<Vector3>(0x95BE623A0D24F67Eull, e, FALSE); }  // world space
}  // namespace sf
