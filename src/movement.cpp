// The speed mode.
//
// What the game allows (Kerosene's notes, measured in game on 1.0.2.1, and VicePeds' movement.cpp):
//   - a ped on foot moves by its animation (root motion): SET_ENTITY_VELOCITY on the ground is overwritten the next
//     frame, and the move rate override is dropped above 1.15;
//   - a relative force of type 1 every frame does move it: about 0.8 m/s more per unit, and it does not build up on
//     the ground because the animation resets the velocity every frame. That also means there is no momentum to slide
//     on: turning the ped and the push turns the run at once, which is what makes sharp corners possible;
//   - in the air the animation stops resetting the velocity: a push there adds up (Kerosene once flung the player 230
//     m), so there is no push in the air, and SET_ENTITY_VELOCITY works there instead.
//
// Steering (the player's design, 2026-12-20): the camera is "straight ahead". W runs where the camera looks; A/D and the
// left stick turn the run gradually (a tap is a few degrees, about a second held is a corner), never a jump. Turning
// the camera turns the run with it, except while the camera only catches up with a run that A/D already turned (then
// it is just looking where you go).
//
// Everything this build is unsure of is written to SpeedForce.log, so the first test drives tell what to change.
#include "steer.h"
#include "attack.h"
#include "slide.h"
#include "movement.h"
#include "make.h"
#include "gamemem.h"
#include "wall.h"
#include "collide.h"
#include "phase.h"
#include "nav.h"
#include "prof.h"
#include <algorithm>
#include <cstring>

namespace sf::move {
namespace {
uint32_t gunInHand(Ped p);  // the gun he holds (0: none, a blade, something to throw)
constexpr int kCollisionProof = 8;               // the flag VicePeds uses for soft landings (falls and knocks)
constexpr int kRagdollBlock = 0x3FFFF & ~(1 << 12);  // Kerosene's No Ragdoll: every cause but "dead ped"

uint32_t hMoveLR, hMoveUD, hDuck, hAim, hJump, hSprint, hAttack, hMelee;

struct State {
    bool on = false;
    Ped ped;
    bool init = false;
    float want = 0, run = 0, camPrev = 0;  // headings: wanted, actual run direction, last camera
    float vcmd = 0, integ = 0;
    int oldProofs = 0;
    bool proofsSet = false;
    Vector3 lastPos;
    bool havePos = false;
    float lastHs = 0;
    float hag0 = 1.0f;     // height above ground while standing (the coords are at the hips)
    bool haveHag0 = false;
    float groundSpeed = 0; // last speed on the ground, held in the air
    double lastJump = -10, lastGround = 0;
    bool wasAir = false;
    float airPeakZ = 0, airStartSpeed = 0;
    double airStart = 0, highLandAt = 0;
    // braking, for the log
    int brakeKind = 0;  // 1 let go, 2 brake key, 3 obstacle
    float brakeV0 = 0;
    Vector3 brakeFrom;
    double brakeT0 = 0;
    // frame coverage and fps
    int lastFrame = -1;
    double secStart = 0;
    int secTicks = 0, secFrames = 0;
    float secDtSum = 0;
    // log
    double nextSample = 0, nextSummary = 0;
    float topKmh = 0, minFps = 999;
    int impacts = 0, stops = 0, slides = 0, snaps = 0, fpsDrops = 0, uprights = 0;
    // running on water: the phantom carrier takes the water's surface for ground
    bool waterOk = false;   // fast enough (or still sinking): water counts as ground in this tick's probes
    bool onWater = false;   // the ground under the carrier is the water's surface
    float sink = 0;         // 0 on the surface .. 1 sunk in (too slow): then he is let go and swims
    bool swimSink = false;  // the game has him swim already (he let go of the throttle over deep water): he sinks in
    float waterZ = 0;       // the surface under him
    double waterSince = 0;
    float waterDist = 0;
    // (0.12.0) the calm way over the waves: how high above the still water he runs, and how much of the waves he still follows
    float calm = 0;         // 0 follows every wave .. 1 level over them
    float calmMean = 0, calmAmp = 0, calmOff = 0, calmRate = 0, calmT = 0;
    bool calmHave = false;
    int swimFlags = 0;
    bool refHave = false;  // the phantom: the eased ground height
    float refS = 0, flyVz = 0, slopeS = 0;
    float overZ = -1e9f, overV = 0;  // over the railing on a wall's top: straight up till his feet are this high, then on at this speed
    bool wallHop = false;  // this flight is a short, quick one (over a low wall before a house, over the railing on its top)
    double edgeT = -10;          // when he last went over an edge (a quay, a terrace)
    // even steps, and what the effects need to know: where the carrier was read this tick and where the last tick left it
    bool evenHave = false, leftHave = false, movedHave = false;
    bool stepHave = false;
    float stepDt = 0;
    float evenDt = 0, evenVx = 0, evenVy = 0;
    // The game holds vehicles at 5 m/s in some places at some times: west of x = -2330 at the harbour he ran at 18 km/h
    // whatever we asked for (2026-12-22 11:12; no volume, no top speed set, not the water under it: not found out why).
    // It takes the speed we give and cuts it to 5.00 in its next step. Seen three times running, we go the rest ourselves.
    Vector3 askV{};             // what the carrier was last told (the game's units)
    bool askHave = false, capped = false;
    int cappedN = 0;
    double cappedT = 0;
    Vector3 cNow{}, cLeft{}, cLeftNext{};
    int movedFrame = 0, leftFrame = 0;
    Vector3 setFrom{}, setTo{};  // where this tick put the carrier by hand, and from where
    int setFrame = 0;
    int passed = 0, guards = 0, evens = 0;
    double guardLog = 0;
    float pivot = 1.f;  // 1: the lean turns about the feet, 0: about the hips
    float airTotal = 0;
    // the carrier: an invisible object the ped rides at speed (see the note at carrierTick)
    Object carrier;
    bool attached = false;
    float carrierVz = 0;
    int attaches = 0;
    float lift = 0, liftSet = 0;  // the ped's height over the carrier's origin: wanted, and last attached at
    double attachT = 0;
    double groundSince = 0;       // on the ground (not air, not riding) since
    double lastLookT = -10;       // the player last turned the camera
    bool wasDuck = false, wasFp = false;
    double lastTipLog = -10;
    float groundHs = 0;        // horizontal speed: the carrier's while riding (an attached ped reads ~0)
    double noAttachUntil = 0;  // after leaving the carrier at a drop
    int footL = -1, footR = -1;  // bone indices of the feet (-2: not found)
    int head = -1;               // the head bone, to measure the lean
    float leanSeen = 0;          // degrees the head is ahead of the hips, measured
    float footSide = 0;          // which foot was ahead at the last tick
    double stepT0 = 0;           // start of the step count
    int stepCount = 0;
    float steps = 0;             // footsteps per second, measured

    // Phase 2: in the air on the carrier (a jump, a drop)
    bool hop = false;       // ... a leap over a hedge
    bool ballistic = false, jumped = false, jumpHeld = false;
    double flyT = 0, landT = -10;
    float flyZ = 0, flyPeak = 0;
    int jumps = 0;
    // Phase 3: the lean
    float leanP = 0, leanR = 0;      // degrees: forward, into the curve (eased)
    float relPSet = 0, relRSet = 0;  // what the attach was last set to
    float turnRate = 0, runPrev = 0; // degrees per second the run turns (smoothed)
    int animS = 0, animR = 0, animW = 0, animN = 0;  // ticks of each animation while riding, for the log
    double carryUntil = 0; // Phase 4: right after a change at speed: onto the carrier at once
    // 0.9.0: leaving the carrier (see detach)
    double slowSince = 0;        // the carrier has been told to stand since
    double pinUntil = 0;         // after leaving it: Flash is held where he stood until then
    Vector3 pinAt;
    float pinWorst = 0, pinTop = 0;
    int pinFixes = 0;
    double lastT = 0;      // our last tick, for the real speed between ticks
    Vector3 tickPos;
    bool haveTickPos = false;
    Debug dbg;
    // 0.12.0
    Vector3 prevAt{};            // the carrier at the last tick (for the way really gone)
    bool havePrev = false;
    float refPrev = 0;           // the ground under it then
    double noGroundT = 0;        // nothing at all under him since
    double stuckT = 0;           // he holds the throttle and does not move since
    double safeT = 0, underT = 0;
    double jumpedT = -100;       // somebody else put him somewhere far away (a teleport)
    Vector3 wasAt{};
    bool haveWas = false;
    Vector3 safe[24]{};          // places where he stood or ran freely, the last ones
    int safeN = 0;
    int held = 0, freed = 0, unders = 0, crossed = 0, hops = 0, thin = 0, thins = 0;
    double preT = 0, lastSteerT = -10, roadT = 0;
    bool roadOk = false;
    float roadTo = 0;  // for the log
    double slideLog = 0;
    float faceRun = 0;           // the way he faces along a wall
    double parkT = 0;            // the carrier is to go out of the way at
    int wallSets = 0;            // how often he had to be set on the wall instead of led
    bool tip = false;            // his body is still on the way back from a wall
    bool guardAnew = false;      // the look back for walls starts anew (he came from one)
    bool guardHave = false;      // ... from here
    Vector3 guardFrom{};
    double guardT = 0;
};
bool g_carrierMode = true;
bool g_comeDown = false;  // he is to come down from the wall and stay off it: the speed mode goes off then
State S;
double g_ourShotT = -10;         // the mod's own last shot (the game may report it as the ped shooting)
bool g_phantom = false;           // at speed: the carrier has no collision and is moved by its speed alone ([smooth] ghost_carrier)
bool g_ghostCarrier = false;      // the carrier has no collision and stands frozen (a walker's pace in the slowed world)
uint64_t g_carrierModel = 0, g_carrierRefused = 0;  // the model the carrier is made of now; one the game would not make
float g_sunkZ = 0, g_sunkBack = 0;  // in a slide: how far the figure itself went down (m, below 0) and leans back (degrees)
void unhook(const Ped& p);
float g_carHeight = 0.30f;  // the carrier's origin above the ground on its wheels (see attach)
// the level outlives State (which is reset at every start, stop and character change)
int g_level = 1;
float g_vmax = 0.f, g_fx = 0.f;  // eased: speed limit (m/s) and effect strength
float g_ts = 1.f;                // the world's time scale (the speedster): game velocity = ours / g_ts
bool g_human = false;            // the speedster started while standing: a walker's pace
bool g_hands = false;            // ... or the game has him wholly, on his own clock (0.12.0)
bool g_free = false;             // ... and with the player's own time: the game moves him (0.10.0)
// the free mode's watch over jumps and falls
struct FreeState {
    bool air = false, fixing = false;
    int airTicks = 0;
    float vz = 0;                // real metres a second, ours from the second tick in the air on
    double t0 = 0, nextLog = 0;
    float z0 = 0, zTop = 0;
    float distSum = 0;           // metres over the ground since the last log line
    double sumT0 = 0;
    double actUntil = 0;         // he is aiming, hitting, shooting or jumping: off the carrier until then
    bool acting = false;
    char gait = 0;               // the way of moving last asked of the game on the carrier (I W R S)
    double gaitT = 0;
    char gaitWant = 0;           // ... and the one wanted now, since when (a wish must hold for a moment: no flipping)
    double gaitWantT = 0;
    bool walk = false;           // the stick is pushed lightly: a walk, not a jog (with a margin both ways)
    double leanT0 = 0, leanSeen = 0;  // he leans on a thing in his way (a door): since when, and last
    Vector3 safe{};              // where he was a tick ago (kept while a drop right after a detach is looked at)
    double safeT = 0, detachT = -10;
    double thingLog = 0, doorLog = 0, slideLog = 0, ghostLog = 0;
    double gunUntil = 0;         // he aims or shoots with a gun in his hand: the game has him until then
    bool gun = false;
    double doorUntil = 0, doorLook = 0;  // he pushes slowly against a door: the game has him, and he opens it as anybody does
    bool atDoor = false;
    double doorT = 0;            // a door was made out ahead (see the walker's rays), and where
    Vector3 doorAt{};
    bool blocked = false;        // he stands in front of a thing, head-on
    double pushT = 0, throughUntil = 0;  // ... held against it since; going through things until
    float pace = 1.f;            // the part of his pace that is left along a thing in his way (the ghost step)
} F;
int g_boost = 0;
bool g_handsClock = false;
// (1.0.0) The boost has no pace of its own: held, he runs at his level's.
float kmhOf(int l) { return !cfg.levels ? cfg.maxSpeedKmh : l < 1 ? cfg.everyKmh : cfg.levelKmh[std::min(l, 3) - 1]; }
float targetVmax() { return kmhOf(g_level) / 3.6f; }
// The world's room (see gamemem.h): the faster he runs, the more of the world is loaded before the old is put away. Close
// to the end of it he runs slower until there is room again; the game would stop itself (user's crash, 2026-12-28).
float g_room = 1.f;      // the part of his top speed that is left
float g_roomFull = 0.f, g_roomTop = 0.f;  // how full it is now, and the most since the last line in the log
void roomWatch(double t) {
    static double next = 0, nextLog = 0;
    static bool told = false;
    if (t < next) return;
    next = t + 0.1;
    int used = 0, all = 0;
    if (!gamemem::worldRoom(used, all)) { g_room = 1.f; return; }
    g_roomFull = static_cast<float>(used) / static_cast<float>(all);
    g_roomTop = std::max(g_roomTop, g_roomFull);
    g_room = !cfg.roomGuard ? 1.f : clampf(1.f - (g_roomFull - cfg.roomFrom) / std::max(0.01f, cfg.roomTo - cfg.roomFrom), 0.25f, 1.f);
    if (g_room < 0.99f && !told) told = true, log("world room: %.1f %% full (%d of %d): slower until there is room again", g_roomFull * 100, used, all);
    if (g_room >= 1.f && told && g_roomFull < cfg.roomFrom - 0.03f) told = false, log("world room: %.1f %% full: his full speed again", g_roomFull * 100);
    if (t >= nextLog) {
        nextLog = t + (cfg.test ? 2.0 : 10.0);
        log("world room: %.1f %% full (%d of %d), at most %.1f %%", g_roomFull * 100, used, all, g_roomTop * 100);
        g_roomTop = 0;
    }
}
float targetFx() { return !cfg.levels ? 1.f : g_level < 1 ? cfg.everyFx : cfg.levelFx[g_level - 1]; }
bool calm() { return cfg.levels && g_level < 1; }  // eased starts, help along the road

void holdUp(Ped p) {
    PED::SET_PED_CAN_RAGDOLL(p, FALSE);
    PED::SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(p, FALSE);
    PED::SET_RAGDOLL_BLOCKING_FLAGS(p, kRagdollBlock);
}
void letGo(Ped p) {
    PED::SET_PED_CAN_RAGDOLL(p, TRUE);
    PED::SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(p, TRUE);
    PED::CLEAR_RAGDOLL_BLOCKING_FLAGS(p, static_cast<Hash>(kRagdollBlock));
}
// Undo everything set on ped P (it may be gone or no longer the player's).
// At a reload of the plugin he keeps his feet: under fire he fell in the two seconds until the next copy was there (2026-12-27).
void release(Ped p, bool reload = false) {
    if (!p.valid() || !ENTITY::DOES_ENTITY_EXIST(p)) return;
    if (cfg.noRagdoll && !reload) letGo(p);
    if (S.proofsSet) ENTITY::SET_ENTITY_PROOFS(p, S.oldProofs, FALSE);
    PED::SET_PED_MOVE_RATE_OVERRIDE(p, 1.0f);
    S.proofsSet = false;
}

struct Hit {
    bool hit = false;
    float dist = 0;
    Vector3 at, normal;
    Entity ent;
    bool person = false;  // stopped by a ped (ourselves or someone else): reported as no hit
};
Hit probe(const Vector3& from, const Vector3& to, Ped ignore, bool people = false, int options = 7) {
    prof::Scope timed(prof::pProbes);
    Hit h;
    // While riding, the probe ignores the carrier (it hit it at 0.6 m and braked Flash to a stop, 2026-12-20); the
    // attached ped has no collision of its own then.
    // (On the ghost carrier it is the other way round: the carrier is far under the floor, and the rays hit the ped
    // himself: he walked through a shop's wall unseen, test 2026-12-21.)
    const Entity skip = S.attached && S.carrier.valid() && !g_ghostCarrier && !g_phantom ? S.carrier : ignore;
    const int handle = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, to, cfg.probeFlags, skip, options);
    if (handle <= 0) return h;
    // four 16-byte cells, 16-byte aligned (Kerosene: 8-byte aligned buffers faulted)
    alignas(16) uint64_t hit[2] = {}, end[2] = {}, normal[2] = {}, ent[2] = {};
    const uint32_t st = vh::invoke<uint32_t>(0xAEF704E212175383ull, handle, hit, end, normal, ent, FALSE);  // GET_SHAPE_TEST_RESULT
    if (st != 2 || !(hit[0] & 0xFF)) return h;
    std::memcpy(&h.at, end, sizeof(Vector3));
    std::memcpy(&h.normal, normal, sizeof(Vector3));
    h.ent = Entity{ent[0], ent[1]};
    if (h.ent.valid() && (same(h.ent, S.carrier) || same(h.ent, S.ped) || (!people && ENTITY::IS_ENTITY_A_PED(h.ent)))) {
        Hit none;  // people are not walls, nor are we
        none.person = true;
        return none;
    }
    h.hit = true;
    const float dx = h.at.x - from.x, dy = h.at.y - from.y, dz = h.at.z - from.z;
    h.dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    return h;
}

// A walker's ray (0.10.3): it sees glass too (the options 7 of all other rays pass through it: he walked through a shop's
// glass front unseen), and it passes what he carries himself (the pistol in his hand stopped him in every direction).
// Both from the test in the shop, 2026-12-21.
double g_ownLog = 0;
bool groundAt(float x, float y, float top, float bottom, float& gz);
// floorZ: where his feet are. With it (and [speedster] doors) the ray also passes thin upright things with floor behind
// them: door leaves. Thin is measured, not guessed: from 0.4 m behind the hit a ray comes back and meets the same thing
// within 0.2 m of its front. (From 1.0 m behind, as first tried, a shop's shelves counted as doors: that ray started on
// their far side. User's round 2026-12-21: "a door" between the shelves, and no way through the real one.)
Hit walkRay(const Vector3& from, const Vector3& to, Ped p, float floorZ = -1e9f, bool* door = nullptr, bool allThings = false) {
    float ux = to.x - from.x, uy = to.y - from.y, uz = to.z - from.z;
    const float len = std::sqrt(ux * ux + uy * uy + uz * uz);
    if (len < 0.01f) return Hit();
    ux /= len, uy /= len, uz /= len;
    const int opt = cfg.spdGlass ? 4 : 7;
    float off = 0;
    for (int i = 0; i < 7 && off < len - 0.05f; ++i) {
        Hit h = probe(vec(from.x + ux * off, from.y + uy * off, from.z + uz * off), to, p, false, opt);
        if (!h.hit) return h;
        if (h.ent.valid() && ENTITY::IS_ENTITY_ATTACHED_TO_ENTITY(h.ent, p)) {
            if (now() >= g_ownLog) log("obstacle: a ray met something he carries himself %.1f m out: passed", off + h.dist), g_ownLog = now() + 5.0;
            off += h.dist + 0.12f;
            continue;
        }
        if (allThings && h.ent.valid() && ENTITY::IS_ENTITY_AN_OBJECT(h.ent) && !(cfg.doorsSolid && !phase::active() && phase::isDoor(modelOf(h.ent), 9, 9, 9, 1))) {  // he is going through a thing (see the push)
            off += h.dist + 0.25f;
            continue;
        }
        if (door && cfg.spdDoors && (!cfg.doorsSolid || phase::active()) && floorZ > -1e8f && h.normal.z < 0.5f && h.ent.valid() && ENTITY::IS_ENTITY_AN_OBJECT(h.ent)) {
            const Hit back = probe(vec(h.at.x + ux * 0.4f, h.at.y + uy * 0.4f, h.at.z + uz * 0.4f), vec(h.at.x - ux * 0.05f, h.at.y - uy * 0.05f, h.at.z - uz * 0.05f), p,
                                   false, opt);
            float g = 0;
            if (back.hit && back.ent.valid() && same(back.ent, h.ent) && back.dist > 0.2f &&
                groundAt(h.at.x + ux * 0.7f, h.at.y + uy * 0.7f, floorZ + 0.7f, floorZ - 0.6f, g) && std::fabs(g - floorZ) < 0.35f) {
                *door = true;
                off += h.dist + (0.4f - back.dist) + 0.04f;
                continue;
            }
        }
        h.dist += off;
        return h;
    }
    return Hit();
}

void brakeLog(int kind, float hs, const Vector3& pos, double t) {
    if (S.brakeKind == 0 && kind != 0 && hs > 5.f) {
        S.brakeKind = kind;
        S.brakeV0 = hs;
        S.brakeFrom = pos;
        S.brakeT0 = t;
    }
}
void brakeEnd(float hs, const Vector3& pos, double t, bool throttle) {
    if (S.brakeKind == 0) return;
    if (throttle && S.brakeKind == 1) {  // let go, then on again: no stop
        S.brakeKind = 0;
        return;
    }
    if (hs > 0.7f) return;
    const float dx = pos.x - S.brakeFrom.x, dy = pos.y - S.brakeFrom.y;
    static const char* kNames[] = {"", "let go", "brake key", "obstacle"};
    log("stop (%s): %.0f km/h -> 0 in %.2f s over %.1f m", kNames[S.brakeKind], S.brakeV0 * 3.6f, t - S.brakeT0,
        std::sqrt(dx * dx + dy * dy));
    S.brakeKind = 0;
    S.stops++;
}
// Every push of the carrier goes through here: the camera wants to know how far he is about to go (camera.cpp, nextPlace).
Vector3 g_pushed{};
void pushCarrier(const Vector3& v) { ENTITY::SET_ENTITY_VELOCITY(S.carrier, v), g_pushed = v; }
// ---- the carrier
// Plugin scripts don't run on every game frame (ViceHook: about a third to all of them, it varies: 15 to 40 of 40 in
// the tests on 2026-12-20). A push on the ground only lasts the frame it's given in, because the run animation resets
// the ped's velocity every frame: on the frames between our ticks Flash fell back to sprint speed, 150 then 25 then
// 150 km/h, and that was the stutter. An object's velocity, though, is kept by the physics engine from frame to frame,
// and the game's own attach is perfectly smooth (Kerosene's Spooner, 2026-12-11). So at speed Flash rides an invisible
// object: every tick sets its velocity (direction, speed, and up or down to the ground ahead), and on the frames
// between the engine moves it on by itself. Below the attach speed Flash runs on his own, as the game does it.
// A car: vehicles always have physics. ViceMenu's walk-on-water block was tried first (2026-12-20): Flash hung on it
// and kept his run animation, but the block is static and never moved by its velocity.
// The banshee (2 m wide) got caught in bushes and fences; the default is the Street Blazer quad (blazer4), narrower.
// INI [physics] carrier_model.
// Low thresholds: off the carrier the game steers the ped itself on the frames our script doesn't run (about half of
// them), which jerked the run toward the keys pressed (user, 2026-12-20). On the carrier it can't.
constexpr float kAttachSpeed = 4.0f, kDetachSpeed = 2.5f;

// At speed the carrier can be a phantom: no collision, moved by its speed alone, kept at its height
// over the ground by us. Nothing knocks it (people, posts: 24 impacts in 5 s on the promenade at 400 km/h, each a jolt
// of the whole picture), and it has no wheels to bounce on. What it must not go through is looked for with rays.
// (g_phantom, declared with g_ghostCarrier.)
// Is he held by our carrier? Not by anything of the game's own: a ladder, a seat, a scene hold him as well (0.12.0; every
// "is he attached" here used to take a ladder for the carrier, and pulled him off it).
bool onCarrier(const Ped& p) { return S.carrier.valid() && ENTITY::DOES_ENTITY_EXIST(S.carrier) && ENTITY::IS_ENTITY_ATTACHED_TO_ENTITY(p, S.carrier); }
bool heldByGame(const Ped& p) { return PED::_IS_PED_CLIMBING_LADDER(p) || PED::IS_PED_CLIMBING(p) || PED::IS_PED_VAULTING(p) || (ENTITY::IS_ENTITY_ATTACHED(p) && !onCarrier(p)); }
// Where the carrier waits while nobody rides it: over his head, not under his feet, where the harbour has the sea. (That was
// the first guess for the 18 km/h there, 2026-12-22, and not the cause: see "capped". Dry and out of reach is right anyway.)
float g_parkDz = 60.f;
bool g_parkWanted = false;  // the carrier is to go out of the way once the game has really let him off it
void parkCarrier() {
    if (!S.carrier.valid() || !ENTITY::DOES_ENTITY_EXIST(S.carrier)) return;
    pushCarrier(vec(0, 0, 0));
    // (0.10.3) Not with him still on it: opening a till in a shop, the game kept him attached past our detach, and he
    // went 60 m under the map with the carrier (user, 2026-12-21 18:27:57: z 23.3 -> -36.0 within 31 ms).
    if (ENTITY::DOES_ENTITY_EXIST(S.ped) && onCarrier(S.ped)) {
        if (!g_parkWanted) log("carrier: he is still attached after the detach: it stays where it is until he is off");
        g_parkWanted = true;
        return;
    }
    // (0.12.0) And not while he climbs: he had taken hold of the carrier itself (it is a car to the game), and it took him
    // 58 m down with it (user, 2026-12-21 23:23:48, "ped busy: climbing", then "58 m below"; the ladder at the base).
    // So it first stays where it is, frozen and without collision, and goes out of the way a second later, once he is free.
    ENTITY::SET_ENTITY_COLLISION(S.carrier, FALSE, FALSE, FALSE);
    ENTITY::FREEZE_ENTITY_POSITION(S.carrier, TRUE);
    const bool busy = ENTITY::DOES_ENTITY_EXIST(S.ped) && (PED::IS_PED_CLIMBING(S.ped) || PED::IS_PED_VAULTING(S.ped) || PED::_IS_PED_CLIMBING_LADDER(S.ped) ||
                                                           PED::IS_PED_JUMPING(S.ped) || ENTITY::IS_ENTITY_IN_AIR(S.ped) || PED::IS_PED_RAGDOLL(S.ped));
    if (S.parkT == 0 || busy) {
        S.parkT = now() + 1.0;
        g_parkWanted = true;
        return;
    }
    if (now() < S.parkT) return;
    S.parkT = 0;
    g_parkWanted = false;
    const Vector3 at = move::bodyAt(S.ped);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.carrier, vec(at.x, at.y, at.z + g_parkDz), FALSE, FALSE, FALSE, 0.f);
    ENTITY::FREEZE_ENTITY_POSITION(S.carrier, TRUE);  // nothing holds it up there
}
// Leaving the carrier threw Flash about: in the player's runs he had 50 to 110 km/h of his own a moment after it, often
// backwards, and stood 2 to 4 m behind where he had stopped ("5 m back on every stop", 2026-12-20; the samples in the
// log show it). The velocity set here did not hold: the game gives a detached ped a velocity of its own afterwards,
// whatever speed the carrier still had. So now (0.9.0): the carrier is stopped first and left only once it stands (see
// the tick), and for a moment after, Flash is held where he stood (the pin, in the tick). The log line "stop check"
// says how far he moved all the same. Not seen in the game yet: the cause is read from the log, not proven.
// Room to stand in, before the game's own body takes over: on the carrier he comes nearer to a wall than that body has
// room, and stands up to 0.2 m lower. Let go there, the game threw him off at 15 to 19 m/s, twice into the wall itself
// (test 2026-12-22 12:52, stick held against a house wall, then let go).
Vector3 roomToStand(const Vector3& at) {
    constexpr float kRoom = 0.60f;
    Vector3 o = at;
    const float h = clampf(S.hag0, 0.92f, 1.12f);
    float g = 0;
    if (collide::ground(at.x, at.y, at.z + 0.3f, at.z - 1.6f, at.z - h, 0.3f, S.ped, g) && at.z - g < h && at.z - g > 0.4f) o.z = g + h;
    float nearest = 9.f;
    int hits = 0;
    for (int pass = 0; pass < 3; pass++) {
        float px = 0, py = 0;
        for (int i = 0; i < 16; i++) {
            const float a = static_cast<float>(i) * 0.3926991f, ux = std::cos(a), uy = std::sin(a);
            for (float z : {0.35f, 0.95f, 1.55f}) {
                const collide::Face f = collide::solid(vec(o.x, o.y, o.z - h + z), vec(ux, uy, 0.f), kRoom + 0.3f, S.ped, S.carrier);
                if (!f.hit) continue;
                float nx = -ux, ny = -uy;
                if (f.haveN && std::fabs(f.n.z) < 0.7f) {
                    const float l = std::hypot(f.n.x, f.n.y);
                    nx = f.n.x / l, ny = f.n.y / l;
                    if (nx * ux + ny * uy > 0.f) nx = -nx, ny = -ny;
                }
                const float d = f.dist * std::fabs(nx * ux + ny * uy);
                if (pass == 0) nearest = std::min(nearest, d);
                const float need = kRoom - d;
                if (need <= 0.f) continue;
                hits++;
                const float have = px * nx + py * ny;  // what this pass moves him that way already
                if (need > have) px += nx * (need - have), py += ny * (need - have);
            }
        }
        const float l = std::hypot(px, py);
        if (l < 0.01f) break;
        const float k = l > 0.35f ? 0.35f / l : 1.f;
        const collide::Face f = collide::solid(vec(o.x, o.y, o.z - h + 0.95f), vec(px / l, py / l, 0.f), l * k + 0.30f, S.ped, S.carrier);
        const float go = f.hit ? std::max(0.f, f.dist - 0.30f) : l * k;
        o.x += px / l * go, o.y += py / l * go;
    }
    if (cfg.test) log("pin: nearest solid %.2f m, %d of the rays too near; moved %.2f m aside, %.2f m up", nearest, hits, std::hypot(o.x - at.x, o.y - at.y), o.z - at.z);
    return o;
}
void detach(const char* why, float dx, float dy) {
    if (!S.attached) return;
    S.attached = false;
    S.onWater = false;
    F.detachT = now();
    S.ballistic = false;
    S.leanP = S.leanR = 0;
    S.slowSince = 0;
    float real = 0;
    if (ENTITY::DOES_ENTITY_EXIST(S.ped)) {
        Vector3 at = move::bodyAt(S.ped);
        if (S.carrier.valid() && ENTITY::DOES_ENTITY_EXIST(S.carrier)) {
            const Vector3 cv = speedVector(S.carrier);
            real = std::sqrt(cv.x * cv.x + cv.y * cv.y) * g_ts;
            pushCarrier(vec(0, 0, 0));
            ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(S.carrier, S.ped, FALSE);  // again: it must not push him as he comes off
        }
        const bool ours = onCarrier(S.ped) || !ENTITY::IS_ENTITY_ATTACHED(S.ped);
        if (ours && !PED::_IS_PED_CLIMBING_LADDER(S.ped)) {
        unhook(S.ped);
        ENTITY::SET_ENTITY_HEADING(S.ped, S.run * kDeg);
        // a step's worth forward when the world runs at its own speed; in the slowed world he stands
        const float v = g_ts > 0.98f ? std::min(std::min(S.vcmd, real + 1.f), 3.f) : 0.f;
        if (cfg.solidOn && std::strcmp(why, "slow") == 0) {
            at = roomToStand(at);
            // He may have stopped in the middle of what he runs through: a palm, a hedge, a post, a thing he has thrown. The game
            // would push him out of it as soon as his own body is solid again (0.7 m aside in one frame, five times out of five).
            std::vector<collide::Touch> in;
            collide::inside(vec(at.x, at.y, at.z - clampf(S.hag0, 0.92f, 1.12f)), S.ped, S.carrier, in);
            for (const collide::Touch& c : in) {
                ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(S.ped, c.e, FALSE);
                ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(c.e, S.ped, FALSE);
                log("stop: he stands in a %s: it lets him through until he is out of it", collide::kindName(c.kind));
            }
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.ped, at, FALSE, FALSE, FALSE, 0.f);
        }
        ENTITY::SET_ENTITY_VELOCITY(S.ped, vec(dx * v, dy * v, 0.f));
        S.pinAt = at;
        if (cfg.test) {
            const Vector3 c = ENTITY::GET_ENTITY_COORDS(S.carrier, FALSE);
            log("pin: he is at %.2f %.2f %.2f, the carrier at %.2f %.2f %.2f, way %.2f %.2f, runs %.0f, looks %.0f", at.x, at.y, at.z, c.x, c.y, c.z, dx, dy, S.run, ENTITY::GET_ENTITY_HEADING(S.ped) / kDeg);
        }
        S.pinUntil = now() + 0.50;
        S.pinWorst = S.pinTop = 0;
        S.pinFixes = 0;
        } else S.pinUntil = 0;  // the game holds him (a ladder): not touched
    }
    parkCarrier();
    log("carrier: off (%s) at %.0f km/h, the carrier itself at %.0f km/h", why, S.vcmd * 3.6f, real * 3.6f);
}
void deleteCarrier() {
    if (S.attached && ENTITY::DOES_ENTITY_EXIST(S.ped) && onCarrier(S.ped)) unhook(S.ped);
    S.attached = false;
    if (S.carrier.valid() && ENTITY::DOES_ENTITY_EXIST(S.carrier)) {
        Object c = S.carrier;
        ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&c));
    }
    S.carrier = Object{};
}
bool makeCarrier() {
    // At a walker's pace in the slowed world (0.10.2): a carrier of a person's size. The quad is 2 m long and went at
    // ten times his pace in the game's own time: it broke shop doors and counters he only stood next to (user,
    // 2026-12-21).
    uint64_t model = g_human && cfg.spdCarrierModel ? cfg.spdCarrierModel : cfg.carrierModel;
    if (model == g_carrierRefused) model = cfg.carrierModel;
    if (S.carrier.valid() && ENTITY::DOES_ENTITY_EXIST(S.carrier)) {
        if (g_carrierModel == model) return true;
        deleteCarrier();
    }
    const Vector3 at = move::bodyAt(S.ped);
    Vehicle o{};
    if (!make::vehicle(model, vec(at.x, at.y, at.z + g_parkDz), 0.f, &o) || !o.valid()) {
        if (model != cfg.carrierModel) {
            g_carrierRefused = model;
            log("carrier: the game refused the small carrier %016llx: the usual one instead", static_cast<unsigned long long>(model));
            return makeCarrier();
        }
        log("carrier: the game refused the object (ViceHook.log says why); speed mode pushes the ped instead");
        return false;
    }
    if (model != g_carrierModel) {
        g_carHeight = 0.30f;  // learned anew for this one
        log("carrier: model %016llx%s", static_cast<unsigned long long>(model), model == cfg.carrierModel ? "" : " (the small one, for a walker's pace)");
    }
    g_carrierModel = model;
    S.carrier = o;
    g_ghostCarrier = false;
    g_phantom = false;
    ENTITY::SET_ENTITY_VISIBLE(o, FALSE);
    // With its collision off the game doesn't move it at all (block and car, 2026-12-20). So it is solid and has its
    // gravity: an invisible car under Flash, whose wheels follow the ground (kerbs, ramps, slopes) and which walls stop.
    ENTITY::FREEZE_ENTITY_POSITION(o, FALSE);
    ENTITY::SET_ENTITY_DYNAMIC(o, TRUE);
    ENTITY::SET_ENTITY_INVINCIBLE(o, TRUE);
    ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(o, S.ped, FALSE);
    log("carrier: vehicle ready");
    return true;
}
// The carrier's origin above the ground once its wheels have settled. The banshee guess (0.55 m) left Flash 28 cm too
// low on the blazer4 (feet -0.28 in the player's test, 2026-12-20: he ran kneeling), so it is measured every tick while
// riding and the ped is re-attached at the right height; this keeps what was measured last for the next attach.
// The game sets the feet of a figure on the ground by itself, after our pose: down in a slide it had him kneel (2026-12-27).
void ownFeet(bool on) {
    static bool now_ = true;
    if (on == now_) return;
    now_ = on;
    if (S.ped.valid() && ENTITY::DOES_ENTITY_EXIST(S.ped)) PED::SET_PED_LEG_IK_MODE(S.ped, on ? 2 : 0);
}
// Off the carrier. In a slide the figure itself may be down on the ground (setLift): back to where it stands, and upright.
void unhook(const Ped& p) {
    ENTITY::DETACH_ENTITY(p, TRUE, TRUE);
    ownFeet(true);
    if (g_sunkZ == 0 && g_sunkBack == 0) return;
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    const float h = ENTITY::GET_ENTITY_HEADING(p);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(at.x, at.y, at.z - g_sunkZ), FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(p, vec(0, 0, h), 2, TRUE);
    g_sunkZ = g_sunkBack = 0;
}
// The ped on the carrier: LIFT over its origin, leaning by RELP (pitch) and RELR (roll), radians, turned about the feet
// (the ped's origin is at the hips: leaning there would swing the feet back and up, so the origin moves instead).
// His body turned any way (on a wall, and on the way back from one): about his hips, against the upright carrier.
void attachBody(float lift, const Vector3& front, const Vector3& up, float yaw) {
    Vector3 rot;
    wall::euler(front, up, yaw, rot);
    static Vector3 was{};
    static float liftWas = 0;
    static double at = 0;
    const double t = now();
    if (t - at < 0.5 && std::fabs(lift - liftWas) < 0.005f && std::fabs(rot.x - was.x) + std::fabs(rot.y - was.y) + std::fabs(rot.z - was.z) < 0.3f * kDeg) return;
    was = rot, liftWas = lift, at = t;
    ENTITY::ATTACH_ENTITY_TO_ENTITY(S.ped, S.carrier, 0, vec(0, 0, lift), rot, FALSE, FALSE, FALSE, FALSE, 2);
    g_sunkZ = g_sunkBack = 0;
    S.liftSet = 99.f;  // the next lean on the ground sets everything anew
}
void setLift(float lift, float relP = 0.f, float relR = 0.f) {
    const float h = S.hag0, fw = std::fabs(relP), sd = std::fabs(relR);
    const float lp = relP * cfg.leanSign, lr = relR * cfg.rollSign;  // > 0: forward, to the right
    // About the feet, the hips move: 25 cm at 15 degrees. With sparse ticks that came in steps, and the game's camera
    // follows the hips. Then the lean turns about the hips instead (S.pivot eases between the two).
    const float pv = S.pivot;
    const Vector3 off = vec(pv * h * std::sin(lr), pv * h * std::sin(lp), lift - pv * (h * (1.f - std::cos(fw)) + h * (1.f - std::cos(sd))));
    // (Sliding he sits on the ground: Jason's and Lucia's clothes hang on the game's own figure, so that one goes down and leans
    // back with him; gait.cpp takes it out of the pose again.)
    slide::under(g_sunkZ, g_sunkBack);
    ownFeet(g_sunkZ == 0);
    ENTITY::ATTACH_ENTITY_TO_ENTITY(S.ped, S.carrier, 0, vec(off.x, off.y, off.z + g_sunkZ), vec(relP - g_sunkBack * kDeg * cfg.leanSign, relR, 0), FALSE, FALSE, FALSE, FALSE, 2);
    S.liftSet = lift;
    S.relPSet = relP;
    S.relRSet = relR;
}
bool attach(const Vector3& pos) {
    if (!makeCarrier()) return false;
    // As a ghost (a walker's pace in the slowed world) the carrier is 2.5 m under his feet: out of the way of every ray
    // that looks for the ground or for things around him. (Right under him the ground ray hit the carrier itself, and
    // he sank through the floor at 7 m/s: test 2026-12-21.)
    const bool ghostWanted = g_human && cfg.spdGhost && g_ts < 0.98f;
    const float lift = ghostWanted ? clampf(S.hag0, 0.92f, 1.12f) + 2.5f : clampf(S.hag0 - g_carHeight, 0.3f, 1.2f);  // the hips over the car's origin
    ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(S.carrier, S.ped, FALSE);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.carrier, vec(pos.x, pos.y, pos.z - lift), FALSE, FALSE, FALSE, 0.f);
    S.pinUntil = 0;
    S.slowSince = 0;
    ENTITY::SET_ENTITY_ROTATION(S.carrier, vec(0, 0, S.run * kDeg), 2, TRUE);
    const bool ghost = ghostWanted;
    const bool phantom = !ghost && cfg.smoothGhost && !g_human;
    S.parkT = 0;
    g_parkWanted = false;
    {   // (parked, it has no collision: given back to the physical one)
        const bool solid = !ghost && !phantom;
        ENTITY::SET_ENTITY_COLLISION(S.carrier, solid ? TRUE : FALSE, solid ? TRUE : FALSE, FALSE);
    }
    S.havePrev = false;
    S.noGroundT = S.stuckT = 0;
    if (ghost != g_ghostCarrier || phantom != g_phantom) {
        g_ghostCarrier = ghost;
        g_phantom = phantom;
        log("carrier: %s", ghost ? "a ghost now (no collision, set step by step)" : phantom ? "a phantom now (no collision, moved by its speed)" : "physical again");
    }
    ENTITY::FREEZE_ENTITY_POSITION(S.carrier, ghost && !cfg.spdGhostVel ? TRUE : FALSE);
    if (!ghost && !phantom) PHYSICS::ACTIVATE_PHYSICS(S.carrier);
    S.refHave = false;
    S.flyVz = 0;
    S.waterOk = S.onWater = S.swimSink = false;
    S.sink = 0;
    S.evenHave = S.leftHave = S.movedHave = false;
    S.askHave = S.capped = false, S.cappedN = 0;
    setLift(lift);
    S.lift = lift;
    S.attachT = now();
    S.attached = true;
    S.carrierVz = 0;
    S.attaches++;
    log("carrier: on at %.0f km/h (ped attached %d), standing height %.2f m%s, carrier height %.2f m, lift %.2f m", S.vcmd * 3.6f,
        ENTITY::IS_ENTITY_ATTACHED(S.ped), S.hag0, S.haveHag0 ? "" : " (not measured yet)", g_carHeight, lift);
    return true;
}
// The ground under a point: a probe straight down from TOP to BOTTOM. Returns false when nothing is there.
bool groundAt(float x, float y, float top, float bottom, float& gz) {
    const Hit h = probe(vec(x, y, top), vec(x, y, bottom), S.ped);
    if (!h.hit) {
        // A ped in the way (Flash himself at low speed, or someone ahead) is not a drop: it dropped Flash off the
        // carrier at a porch step (2026-12-20)
        if (h.person) {
            gz = top - 1.0f - g_carHeight;
            return true;
        }
        return false;
    }
    gz = h.at.z;
    return true;
}
// The ground for the phantom carrier: a vehicle is never ground, and a thing only where it does not rise over LEVEL by more
// than RISE (a jetty, a ramp from the ground up: yes; a bench, a planter, a parked car's bonnet: no, the ground under it).
// With the physical carrier the game stopped it at those; the phantom ran up them (test 2026-12-21: 7 m up in a second).
bool g_solidGuess = false;  // groundSolid's answer is a guess (someone stood in the ray), not a ground found
bool groundSolid(float x, float y, float top, float bottom, float level, float rise, float& gz) {
    g_solidGuess = false;
    if (cfg.solidOn) return collide::ground(x, y, top, bottom, level, rise, S.ped, gz);
    for (int i = 0; i < 3 && top > bottom; i++) {
        const Hit h = probe(vec(x, y, top), vec(x, y, bottom), S.ped);
        if (!h.hit) {
            if (h.person) {
                g_solidGuess = true;
                gz = level;
                return true;
            }
            return false;
        }
        if (h.ent.valid() && (ENTITY::IS_ENTITY_A_VEHICLE(h.ent) || h.at.z > level + rise)) {
            top = h.at.z - 0.1f;
            continue;
        }
        gz = h.at.z;
        return true;
    }
    return false;
}
// ... and the water's surface, while he is fast enough: where it lies over the solid ground (or there
// is none), it is the ground. Not a surface far over his level: a tunnel under the sea is not the sea.
constexpr float kSinkDepth = 1.25f;  // how deep the carrier is let down while he sinks in
bool g_hitWater = false;             // the last answer was the water's surface
bool groundPhantom(float x, float y, float top, float bottom, float level, float rise, float& gz) {
    float g = 0;
    const bool have = groundSolid(x, y, top, bottom, level, rise, g);
    g_hitWater = false;
    if (S.waterOk) {
        float w = 0;
        if (nav::waterAt(x, y, level, w, true)) {
            float still = 0;
            if (S.calmHave && S.calm > 0.f && nav::waterAt(x, y, level, still, false)) w = std::max(w - 0.2f * S.calm * std::min(1.f, S.calmT / 1.5f), w + (still + S.calmOff - w) * S.calm);  // never lower than the wave: it would brake him
            w += cfg.waterLift - S.sink * kSinkDepth;
            if (w <= level + 1.2f && w > bottom && (!have || g_solidGuess || w > g)) {
                gz = w;
                g_hitWater = true;
                return true;
            }
        }
    }
    if (have) gz = g;
    return have;
}
// Water he can stand in: solid ground no more than 1.1 m under its surface. In a puddle or at the water's edge the carrier
// was "in the water" and was taken from him at once: he could not start to run there (test 2026-12-22 08:24).
bool shallow(const Vector3& at) {
    float w = 0, g = 0;
    if (!nav::waterAt(at.x, at.y, at.z, w, false)) return true;
    return collide::ground(at.x, at.y, std::max(at.z, w) + 0.6f, w - 4.f, w, 0.3f, S.ped, g) && w - g < 1.1f;
}
// (0.12.0) At 350 km/h every wave threw him up and down by as much as 1.2 m, three to six times a second (measured). Fast, he
// runs level instead, at the height of the crests before him and of those he has met lately; slow, he goes up and down with
// them. (Lower than the crests, every higher wave stopped him: 482 -> 104 km/h in two frames, 26 times in 60 s.)
FILE* g_waveLog = nullptr;  // tests: the waves under and before him (command "waves 1 / 0")
void calmWater(const Vector3& at, float level, float dx, float dy, float v, float dt) {
    float wave = 0, still = 0;
    if (cfg.waterCalm <= 0.f || !S.waterOk || !nav::waterAt(at.x, at.y, level, wave, true) || !nav::waterAt(at.x, at.y, level, still, false)) {
        S.calmHave = false;
        return;
    }
    const float d = wave - still, u = clampf((v - 14.f) / 22.f, 0.f, 1.f);
    if (!S.calmHave) S.calmMean = d, S.calmAmp = 0.f, S.calmOff = d, S.calmRate = 0.f, S.calmT = 0.f, S.calmHave = true;
    S.calmT += dt;
    S.calm = cfg.waterCalm * u * u * (3.f - 2.f * u);
    S.calmMean += (d - S.calmMean) * (1.f - std::exp(-dt / 0.7f));
    float over = std::max(0.f, d - S.calmMean);
    float ahead[4] = {}, waveNow = d;
    int na = 0;
    for (float s : {0.12f, 0.25f, 0.40f, 0.60f}) {  // the waves he comes to in the next moment
        float wa = 0, st = 0;
        if (nav::waterAt(at.x + dx * v * s, at.y + dy * v * s, level, wa, true) && nav::waterAt(at.x + dx * v * s, at.y + dy * v * s, level, st, false)) over = std::max(over, wa - st - S.calmMean), ahead[na] = wa - st;
        na++;
    }
    if (cfg.test && g_waveLog) fprintf(g_waveLog, "%.4f,%.1f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\n", now(), v, waveNow, ahead[0], ahead[1], ahead[2], ahead[3], S.calmMean, S.calmAmp, S.calmOff);
    // What he runs higher than the waves around him need goes quickly: after a high wave out at sea he was over 1.6 m above
    // the water for 1.3 s (endurance run, 2026-12-22; replayed from the recording: 1.16 s then, 0.46 s now).
    S.calmAmp = over > S.calmAmp ? S.calmAmp + (over - S.calmAmp) * (1.f - std::exp(-dt / 0.08f)) : S.calmAmp * std::exp(-dt / (S.calmAmp - over > 0.5f ? 0.35f : 1.0f));
    // a critically damped spring: no step in his height and none in its rate
    const float want = S.calmMean + std::min(S.calmAmp, 2.5f), k = want > S.calmOff ? 7.5f : S.calmOff - want > 0.5f ? 4.0f : 2.0f;  // up in time for the crest, down slowly
    const float h = std::min(dt, 0.1f);
    S.calmRate += (k * k * (want - S.calmOff) - 2.f * k * S.calmRate) * h;
    S.calmOff += S.calmRate * h;
}
// Between the last tick's ground and this one lies a slope, not a wall's top: no steeper than 40 degrees, and even on the way
// (a car's roof and a low wall were taken for a hill at first, and he was lifted onto them).
bool hillBetween(float gone, float gu) {
    const float rise = gu - S.refPrev;
    if (rise > gone * 0.85f + 0.1f) return false;
    if (rise < 0.35f) return true;
    const Vector3 cp = ENTITY::GET_ENTITY_COORDS(S.carrier, FALSE);
    for (float k : {0.25f, 0.5f, 0.75f}) {
        float g = 0;
        const float want = S.refPrev + rise * k;
        if (!collide::ground(S.prevAt.x + (cp.x - S.prevAt.x) * k, S.prevAt.y + (cp.y - S.prevAt.y) * k, want + 0.5f + rise * 0.3f, want - 1.f - rise, want, 0.4f + rise * 0.2f, S.ped, g)) return false;
        if (std::fabs(g - want) > rise * 0.2f + 0.12f) return false;
    }
    return true;
}
// ---- (0.12.0) the last places where he was free, and back to one of them
void safePlace(const Vector3& at, double t) {
    if (t - S.safeT < 0.4) return;
    if (S.safeN > 0) {
        const Vector3& l = S.safe[(S.safeN - 1) % 24];
        const float dd = (l.x - at.x) * (l.x - at.x) + (l.y - at.y) * (l.y - at.y);
        if (dd < 4.f) return;
        if (dd > 150.f * 150.f) S.safeN = 0;  // after a teleport the places before it are none any more
    }
    S.safeT = t;
    S.safe[S.safeN++ % 24] = at;
}
bool backToSafe(const char* why) {
    if (S.safeN == 0) {  // brought here by a teleport, and the map came too late: up onto it, here
        const Vector3 at = move::bodyAt(S.ped);
        float z = 0;
        if (!collide::surfaceOver(at, S.ped, z)) return false;
        collide::rescued(), log("rescue: %s: up from %.1f to the ground at %.1f (%.0f %.0f)", why, at.z, z, at.x, at.y);
        if (S.attached) detach("rescue", 0.f, 0.f);
        if (ENTITY::IS_ENTITY_ATTACHED(S.ped)) unhook(S.ped);
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.ped, vec(at.x, at.y, z + 1.05f), FALSE, FALSE, FALSE, 0.f);
        ENTITY::SET_ENTITY_VELOCITY(S.ped, vec(0, 0, 0));
        S.vcmd = 0, S.pinUntil = 0, S.noGroundT = 0, S.stuckT = 0, S.havePrev = false; F.safeT = 0;
        S.noAttachUntil = now() + 0.4;
        return true;
    }
    // the newest that is a good ten metres off, else the newest at all
    const Vector3 at = move::bodyAt(S.ped);
    int pick = S.safeN - 1;
    for (int i = S.safeN - 1; i >= 0 && i > S.safeN - 24; i--) {
        const Vector3& c = S.safe[i % 24];
        if ((c.x - at.x) * (c.x - at.x) + (c.y - at.y) * (c.y - at.y) > 9.f) {
            pick = i;
            break;
        }
    }
    const Vector3 to = S.safe[pick % 24];
    collide::rescued(), log("rescue: %s: from %.0f %.0f %.1f back to %.0f %.0f %.1f", why, at.x, at.y, at.z, to.x, to.y, to.z);
    if (S.attached) detach("rescue", 0.f, 0.f);
    if (ENTITY::IS_ENTITY_ATTACHED(S.ped)) unhook(S.ped);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.ped, vec(to.x, to.y, to.z + 0.1f), FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_VELOCITY(S.ped, vec(0, 0, 0));
    S.vcmd = 0, S.pinUntil = 0, S.noGroundT = 0, S.stuckT = 0, S.havePrev = false; F.safeT = 0;
    S.noAttachUntil = now() + 0.4;
    S.safeN = pick;  // should this one be no good, the one before it is next
    return true;
}
// ---- (0.12.0) his way through the solid world. Nine rays at a person's size (three heights, three abreast) look for walls,
// fences and buildings as far as he goes in the next moments; loose things on the way are thrown aside; what stands is
// run along, or he stops in front of it. Afterwards the way really gone since the last tick is checked as well: with
// too few ticks a wall can be in between, and then he is set back in front of it.
struct Way {
    bool hit = false;
    collide::Face f;
    float into = 1;  // 1 head-on .. 0 along it
    float nx = 0, ny = 0;
};
bool isStep(const collide::Face& f, const Vector3& u, Ped p) {
    // stairs, a kerb: the top of what was met is no more than half a metre over the ground before it
    float top = 0, before = 0;
    if (!collide::ground(f.at.x + u.x * 0.08f, f.at.y + u.y * 0.08f, f.at.z + 0.9f, f.at.z - 0.6f, 1e9f, 0, p, top)) return false;
    if (!collide::ground(f.at.x - u.x * 0.35f, f.at.y - u.y * 0.35f, f.at.z + 0.4f, f.at.z - 1.6f, 1e9f, 0, p, before)) return false;
    if (top - before >= 0.55f) return false;
    // (0.13.0) A step has its tread right behind its edge, no lower than where it was met. A beam without any thickness has the
    // ground there: the barrier of the motorway's middle strip, 0.70 m high (489.9 109.0).
    if (f.at.z - before > 0.36f && top < f.at.z - 0.08f) return false;
    // (0.13.0) The beam of a crash barrier is thinner than those 8 cm: the ground behind it was taken for its top, and it for a
    // kerb (user 2026-12-22, a barrier of the map, 0.8 m high). So a look over the step: what still stands there is no step.
    const float hl = std::max(0.2f, std::sqrt(u.x * u.x + u.y * u.y));
    // (0.13.0) A low wall is no step either: half a metre high, and right behind its top it goes down again (the wall along the
    // canal, 1549 1873, he ran over it into the water). Stairs and a terrace go on behind their edge.
    if (top - before > 0.36f) {
        float beyond = 0;
        const float d = 1.4f / hl;  // (it is up to a metre thick)
        if (!collide::ground(f.at.x + u.x * d, f.at.y + u.y * d, top + 0.5f, top - 0.25f, 1e9f, 0, p, beyond)) return false;
    }
    const collide::Face over = collide::solid(vec(f.at.x - u.x * 0.35f, f.at.y - u.y * 0.35f, before + 0.62f), vec(u.x / hl, u.y / hl, 0), 0.60f, p, S.carrier);
    const bool step = !over.hit || (over.haveN && over.n.z > 0.55f);
    if (step && cfg.test && top - before > 0.2f) {
        static double last = 0;
        if (now() - last > 0.1) last = now(), log("step: met at %.1f %.1f %.2f, before it %.2f, top %.2f, normal %.2f %.2f %.2f", f.at.x, f.at.y, f.at.z, before, top, f.n.x, f.n.y, f.n.z);
    }
    return step;
}
// (0.12.0) What was met a moment ago is looked at again, exactly there: a post of a hand's width stood between two rays as soon as
// he had moved a little aside, and he ran through it (a hall at the harbour, test 2026-12-22 13:26:44, posts of the map itself).
struct Seen {
    Vector3 at{};
    double t = -10;
};
Seen g_seenWall[8];
int g_seenAgain = 0;  // tests: how often only this look saw it
int g_seenN = 0;
void rememberWall(const collide::Face& f) {
    if (f.fence) return;  // (these are kept as a whole already)
    const Vector3 at = f.haveN ? vec(f.at.x - f.n.x * 0.05f, f.at.y - f.n.y * 0.05f, f.at.z) : f.at;
    for (Seen& s : g_seenWall)
        if (now() - s.t < 1.0 && std::fabs(s.at.x - at.x) < 0.12f && std::fabs(s.at.y - at.y) < 0.12f) {
            s.t = now();
            return;
        }
    g_seenWall[g_seenN++ % 8] = Seen{at, now()};
}
// (0.13.0) The end of a crash barrier often runs into the ground as a ramp. Met there it looked like a hill, and he ran on inside
// the barrier. A ramp with a thin wall's two sides behind it is such an end: he is led past it, to the side he is nearer to.
bool barrierEnd(collide::Face& f, const Vector3& u, Ped p) {
    const float hl = std::max(0.2f, std::sqrt(u.x * u.x + u.y * u.y)), ux = u.x / hl, uy = u.y / hl;
    float in[2] = {};
    for (int s = 0; s < 2; s++) {
        const float sx = s ? uy : -uy, sy = s ? -ux : ux;  // to his left, to his right
        const collide::Face w = collide::solid(vec(f.at.x + ux * 0.7f + sx * 1.0f, f.at.y + uy * 0.7f + sy * 1.0f, f.at.z), vec(-sx, -sy, 0), 1.6f, p, S.carrier);
        if (!w.hit || !w.haveN || std::fabs(w.n.z) > 0.5f) return false;
        in[s] = 1.0f - w.dist;  // how far that side lies to the left (right) of his line
    }
    if (in[0] + in[1] > 1.1f || in[0] + in[1] < 0.02f) return false;
    const float s = in[0] <= in[1] ? 1.f : -1.f;  // less of it on his left: past it on the left
    f.n = vec(-ux * 0.6f - uy * s * 0.8f, -uy * 0.6f + ux * s * 0.8f, 0), f.haveN = true;
    return true;
}
Way wayAhead(const Vector3& feet, float dx, float dy, float slope, float len, float nearLen, Ped p, std::vector<collide::Touch>* touched) {
    // (Every ray at a height of its own: with three heights he ran between the rails of a fence, 3.1 x 0.2 x 1.7 m, endurance
    // run 2026-12-22 08:20.)
    // (0.13.0: a row of its own at the height of a crash barrier, far ahead too: 0.8 m high, only one of these rays met it.)
    static const float hts[4][5] = {{0.95f, 1.06f, 0.84f, 1.17f, 0.74f}, {0.42f, 0.53f, 0.32f, 0.64f, 0.47f}, {0.70f, 0.61f, 0.67f, 0.77f, 0.57f}, {1.50f, 1.62f, 1.39f, 1.28f, 0.f}};
    // (Three columns: five heights in the middle, for a crash barrier has its beam between 0.5 and 0.85 m, and close to it the
    // rays beside him start behind it, endurance run 2026-12-22 09:26.)
    static const float abreast[5] = {0.f, -0.30f, 0.30f, 0.f, 0.f};
    // (a ray that starts inside a wall beside him sees nothing: in a corner the pillar right in front of him was missed.
    // So the outer rays start no further out than there is room.)
    float roomL = 0.30f, roomR = 0.30f;
    {
        for (float h : {0.95f, 0.66f}) {
            const Vector3 c = vec(feet.x, feet.y, feet.z + h);
            const collide::Face r = collide::solid(c, vec(dy, -dx, 0), 0.36f, p, S.carrier), l = collide::solid(c, vec(-dy, dx, 0), 0.36f, p, S.carrier);
            if (r.hit) roomR = std::min(roomR, std::max(0.f, r.dist - 0.06f));
            if (l.hit) roomL = std::min(roomL, std::max(0.f, l.dist - 0.06f));
        }
    }
    Way w;
    const float ul = std::sqrt(1.f + slope * slope);
    const Vector3 u = vec(dx / ul, dy / ul, slope / ul);
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 5; j++) {
            if (j > 3 && i == 3) break;
            const float L = (i == 0 && j < 3) || (i == 1 && j == 0) || (i == 2 && j < 3) ? len : std::min(len, nearLen);
            const float side = clampf(abreast[j], -roomL, roomR);
            const Vector3 a = vec(feet.x + dy * side, feet.y - dx * side, feet.z + hts[i][j]);
            collide::Face f = collide::solid(a, u, w.hit ? std::min(L, w.f.dist) : L, p, S.carrier, touched);
            if (!f.hit) continue;
            if (f.haveN && f.n.z > 0.55f && !((i == 1 || i == 2) && j < 3 && barrierEnd(f, u, p))) continue;  // a ramp, a hill
            if (!f.haveN) {  // no direction given: a ray a hand higher ends further away on a ramp
                const collide::Face g = collide::solid(vec(a.x, a.y, a.z + 0.25f), u, f.dist + 0.3f, p, S.carrier);
                if (!g.hit) continue;
            }
            if ((i == 1 || i == 2) && !f.fence && isStep(f, u, p)) continue;
            if (w.hit && f.dist >= w.f.dist) continue;
            w.hit = true, w.f = f;
        }
    for (const Seen& s : g_seenWall) {
        if (now() - s.t > 0.8) continue;
        const float rx = s.at.x - feet.x, ry = s.at.y - feet.y, on = rx * dx + ry * dy, side = rx * dy - ry * dx;
        if (on < 0.05f || on > nearLen || std::fabs(side) > 0.40f || side > roomR + 0.12f || side < -roomL - 0.12f) continue;
        if (w.hit && on >= w.f.dist) continue;
        if (s.at.z - slope * on < feet.z + 0.22f) continue;  // (he is in the air: it lies below his feet)
        const Vector3 a = vec(feet.x + dy * side, feet.y - dx * side, s.at.z - slope * on);
        const collide::Face f = collide::solid(a, u, on + 0.25f, p, S.carrier);
        if (!f.hit || (w.hit && f.dist >= w.f.dist) || (f.haveN && f.n.z > 0.55f) || isStep(f, u, p)) continue;
        w.hit = true, w.f = f;
        g_seenAgain++;
    }
    if (w.hit) {
        rememberWall(w.f);
        float nx = w.f.n.x, ny = w.f.n.y, nl = std::sqrt(nx * nx + ny * ny);
        if (!w.f.haveN || nl < 0.3f) {  // measured from two rays beside it
            const Vector3 b = vec(feet.x + dy * 0.25f, feet.y - dx * 0.25f, feet.z + 0.95f), c = vec(feet.x - dy * 0.25f, feet.y + dx * 0.25f, feet.z + 0.95f);
            const collide::Face r = collide::solid(b, u, w.f.dist + 1.f, p, S.carrier), l = collide::solid(c, u, w.f.dist + 1.f, p, S.carrier);
            nx = -dx, ny = -dy, nl = 1;
            if (r.hit && l.hit) {
                const float tx = r.at.x - l.at.x, ty = r.at.y - l.at.y, tl = std::sqrt(tx * tx + ty * ty);
                if (tl > 0.05f) nx = ty / tl, ny = -tx / tl;
            }
        } else nx /= nl, ny /= nl;
        if (nx * dx + ny * dy > 0) nx = -nx, ny = -ny;
        w.nx = nx, w.ny = ny;
        w.into = clampf(-(nx * dx + ny * dy), 0.f, 1.f);
    }
    return w;
}
float g_hitchAt = 0;
int g_hitchMs = 0;
void wallBegins(float dx, float dy) {  // his body as it leans now is where the turn starts
    const float l = clampf(S.leanP, -20.f, 25.f) * kDeg;
    if (!S.tip) wall::setBody(vec(dx * std::cos(l), dy * std::cos(l), -std::sin(l)), vec(dx * std::sin(l), dy * std::sin(l), std::cos(l)));
    S.tip = false;
    S.ballistic = S.hop = false;
}
void solidWay(Ped p, const Vector3& cpos, float feetZ, float slope, float dt, double t, float hs, const Vector3& pos, float vmax, bool throttle, float& dx, float& dy, float v,
              float& vRun, float& sideX, float& sideY) {
    Debug& D = S.dbg;
    constexpr float R = 0.55f;  // from his middle to a wall
    const Vector3 feet = vec(cpos.x, cpos.y, feetZ);
    static Vector3 before{};
    static bool haveBefore = false;
    static double beforeT = 0;
    // (0.13.0) The wall he was running towards. A frame that takes 180 ms at 500 km/h is 17 m: he was through a low wall by the
    // sea, and the look back below took it for a kerb (endurance run 2026-12-22 19:41:58).
    static struct { Vector3 at{}; float nx = 0, ny = 0, into = 0; double t = -10; } kept;
    if (S.guardAnew) S.guardAnew = false, haveBefore = S.guardHave, before = S.guardFrom, beforeT = S.guardT, kept.t = -10, S.guardHave = false;
    // ---- the way gone since the last tick
    if (haveBefore && t - beforeT < 0.5 && S.attached && t - S.attachT > 0.05) {
        const float ex = feet.x - before.x, ey = feet.y - before.y, ez = feet.z - before.z, el = std::sqrt(ex * ex + ey * ey + ez * ez);
        if (el > 0.05f && el < 60.f) {
            collide::Face f = collide::solid(vec(before.x, before.y, before.z + 0.95f), vec(ex / el, ey / el, ez / el), el + 0.1f, p, S.carrier);
            for (float h : {0.80f, 0.68f, 1.08f, 0.60f})  // (between two rails)
                if (!f.hit) f = collide::solid(vec(before.x, before.y, before.z + h), vec(ex / el, ey / el, ez / el), el + 0.1f, p, S.carrier);
            bool known = false;
            if (t - kept.t < 0.5) {
                // (0.16.0: head-on he never comes nearer than half a metre by himself. A frame of a quarter of a second left him 5 cm in front
                // of a parapet's face, that counted as "not through", and the next step was: harbour town, 21:53:17)
                const float near_ = kept.into > 0.6f ? 0.22f : 0.f;
                const float sb = (before.x - kept.at.x) * kept.nx + (before.y - kept.at.y) * kept.ny - near_, sa = (feet.x - kept.at.x) * kept.nx + (feet.y - kept.at.y) * kept.ny - near_;
                if (sb > 0.05f && sa < -0.05f) {
                    const float k = sb / (sb - sa), cx = before.x + ex * k, cy = before.y + ey * k, cz = before.z + ez * k;
                    if (std::hypot(cx - kept.at.x, cy - kept.at.y) < 1.2f && cz < kept.at.z - 0.3f) {  // through it, not over it
                        const float gx = cx - before.x, gy = cy - before.y, gl = std::max(0.05f, std::hypot(gx, gy));
                        const collide::Face w = collide::solid(vec(before.x, before.y, kept.at.z), vec(gx / gl, gy / gl, 0), gl + 0.6f, p, S.carrier);
                        if (w.hit && !(w.haveN && w.n.z > 0.5f)) known = true, f = w;
                    }
                }
            }
            kept.t = -10;
            if (!known && f.hit && f.haveN && f.n.z > 0.5f && ex * f.n.x + ey * f.n.y + ez * f.n.z < 0) {
                // (0.13.0) into the ground: the same long frames, on the way down from a crest (1753 -384: 1.6 m deep for one tick)
                const float plane = f.at.z - ((feet.x - f.at.x) * f.n.x + (feet.y - f.at.y) * f.n.y) / f.n.z;
                float top = 0;
                if (plane > feet.z && collide::ground(feet.x, feet.y, plane + 1.0f, feet.z - 0.2f, 1e9f, 0, p, top) && top > feet.z + 0.4f) {
                    log("guard: he was %.1f m in the ground at %.0f km/h (at %.1f %.1f %.1f): back on it", top - feet.z, v * 3.6f, feet.x, feet.y, feet.z);
                    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.carrier, vec(cpos.x, cpos.y, top + 0.05f + cpos.z - feet.z), FALSE, FALSE, FALSE, 0.f);
                    S.evenHave = S.leftHave = false;
                    S.havePrev = false;
                    before = vec(feet.x, feet.y, top + 0.05f), haveBefore = true, beforeT = t;
                    // (this frame has no look ahead below: at 476 km/h he went on through the next wall, 2.7 m away, 2026-12-25 23:49:44)
                    for (float h : {0.5f, 1.2f}) {
                        const collide::Face a = collide::solid(vec(feet.x, feet.y, top + h), vec(dx, dy, 0), v * dt * 1.8f + 1.f, p, S.carrier);
                        if (a.hit && !(a.haveN && a.n.z > 0.6f)) vRun = std::min(vRun, std::max(0.f, a.dist - R) / std::max(dt * 1.5f, 0.004f));
                    }
                    return;
                }
            }
            // Off a parapet and down behind it, or up and over one: the straight line between two places 6 m apart cuts its corner. If the
            // way along the higher of the two is free, he went over it, not through it (level 3, 2026-12-25 23:21:47).
            if (f.hit && !known && std::fabs(ez) > 0.25f) {
                const float z = std::max(before.z, feet.z), hl = std::hypot(ex, ey);
                bool free = hl > 0.05f;
                for (float h : {0.3f, 0.80f, 1.3f})
                    if (free) free = !collide::solid(vec(before.x, before.y, z + h), vec(ex / hl, ey / hl, 0), hl + 0.3f, p, S.carrier).hit;
                const Vector3 low = ez < 0 ? feet : before;
                float g = 0;
                if (free && collide::ground(low.x, low.y, z + 0.3f, low.z + 0.35f, 1e9f, 0, p, g)) free = false;  // (a roof between the two)
                if (free) {
                    if (cfg.test) log("guard: over it, not through it (%.1f m into a step of %.1f m, %.1f m %s)", f.dist, el, std::fabs(ez), ez < 0 ? "down" : "up");
                    f.hit = false;
                }
            }
            if (f.hit && (known || (!(f.haveN && f.n.z > 0.5f) && (f.fence || !isStep(f, vec(ex / el, ey / el, 0), p))))) {
                const float back = std::max(0.f, f.dist - R);
                S.crossed++;
                log("guard: he was through a wall %.1f m into a step of %.1f m at %.0f km/h (at %.1f %.1f %.1f): set back in front of it", f.dist, el, v * 3.6f, f.at.x, f.at.y, f.at.z);
                const float zOver = cpos.z - feet.z;
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.carrier, vec(before.x + ex / el * back, before.y + ey / el * back, before.z + ez / el * back + zOver), FALSE, FALSE, FALSE, 0.f);
                S.vcmd = std::min(S.vcmd, 3.f), vRun = 0;
                S.evenHave = S.leftHave = false;
                S.havePrev = false;
                before = vec(before.x + ex / el * back, before.y + ey / el * back, before.z + ez / el * back);
                beforeT = t;
                return;
            }
        }
    }
    before = feet, haveBefore = true, beforeT = t;

    // A tick can take twice as long as the one before it, and the figure is up to 15 ms ahead of the carrier: in the endurance
    // run (2026-12-22 08:16:53) a tick of 84 ms after ones of 46 took him 1 m through a wall he should have stopped at. So
    // the way up to a wall is shared out by the slowest tick of the last second, with those 15 ms on top.
    static float slowTick = 0.03f;
    slowTick = dt > slowTick ? std::min(dt, 0.12f) : slowTick + (dt - slowTick) * (1.f - std::exp(-dt / 1.0f));
    static std::vector<collide::Touch> touched;
    touched.clear();
    const float nearLen = v * dt * 1.8f + 1.6f;
    const float look = std::max(nearLen, v * cfg.lookahead + 2.f);
    const float ul = std::sqrt(1.f + slope * slope);
    // people and vehicles close ahead
    for (float h : {0.5f, 1.2f})
        for (float s : {-0.45f, 0.f, 0.45f})
            collide::loose(vec(feet.x + dy * s - dx * 0.3f, feet.y - dx * s - dy * 0.3f, feet.z + h), vec(dx / ul, dy / ul, slope / ul), nearLen + 0.3f, p, S.carrier, touched);
    // (0.13.0) On a leap over a hedge what stands on the ground counts as well: it carried him over the crash barrier behind the
    // hedge (the motorway's middle strip, 3 of 16 runs). A jump of the player's own may go over it.
    Vector3 low = feet;
    float lowSlope = 0;
    bool leap = S.hop && S.ballistic;
    if (leap) {
        float g = 0, g2 = 0;
        leap = collide::ground(feet.x, feet.y, feet.z + 0.4f, feet.z - 7.f, 1e9f, 0, p, g) && feet.z - g > 0.12f;
        low.z = g;
        if (leap && collide::ground(feet.x + dx * 4.f, feet.y + dy * 4.f, g + 1.5f, g - 1.5f, 1e9f, 0, p, g2)) lowSlope = clampf((g2 - g) * 0.25f, -0.25f, 0.25f);
    }
    auto ahead = [&](float x, float y, float sl, float len, std::vector<collide::Touch>* out) {
        Way a = wayAhead(feet, x, y, sl, len, nearLen, p, out);
        if (leap) {
            const Way b = wayAhead(low, x, y, lowSlope, len, nearLen, p, nullptr);
            if (b.hit && (!a.hit || b.f.dist < a.f.dist)) a = b;
        }
        return a;
    };
    Way w = ahead(dx, dy, slope, look, &touched);
    // on a leap over a low wall: what he will be above by the time he gets there is no wall to him
    if (w.hit && S.wallHop && S.ballistic && v > 6.f && S.overZ < -1e8f) {
        const float tt = std::max(0.f, w.f.dist - R) / v, z = S.flyVz * tt - 0.5f * cfg.fallGravity * tt * tt;
        if (z > 0.05f) {
            const Way b = wayAhead(vec(feet.x, feet.y, feet.z + z), dx, dy, 0.f, look, nearLen, p, nullptr);
            if (!b.hit || b.f.dist > w.f.dist + 0.6f) w = b;
        }
    }
    // ---- a house: up its wall (wall.cpp). No braking for it; anything else that stands there stops him as ever.
    if (w.hit && cfg.wallOn && throttle && !g_human && !g_handsClock && g_phantom && !S.onWater) {
        float vz = 0;
        const int up = g_comeDown ? 0 : wall::ahead(feet, dx, dy, v, w.f, p, S.carrier, dt, t, S.ballistic, vz);
        if (up == 3) {  // over a low wall that stands before the house
            S.ballistic = S.jumped = S.wallHop = true, S.hop = false;
            S.flyT = t, S.flyZ = S.flyPeak = ENTITY::GET_ENTITY_COORDS(S.carrier, FALSE).z;
            S.flyVz = vz;
            if (wall::hopZ() > -1e8f) S.overZ = wall::hopZ(), S.overV = std::max(v, 7.f), S.vcmd = 0.6f;
            S.jumps++;
        }
        if (up) {
            if (up == 2) wallBegins(dx, dy);
            vRun = v;
            // (straight up first: no nearer than right in front of it. This frame went on at 370 km/h, into the parapet he was to hop
            // over, and the guard above stopped him dead on the roof: free run on level 3, 2026-12-25 23:22:04)
            if (up == 3 && wall::hopZ() > -1e8f) vRun = std::min(v, std::max(0.f, w.f.dist - R) / std::max(dt * 1.35f, 0.004f));
            D.obstDist = -1, D.obstKind = '-';
            return;
        }
    }
    const float dx0 = dx, dy0 = dy;
    float ux = dx, uy = dy, go = v;
    char kind = '-';
    if (w.hit) D.obstDist = w.f.dist, kept.at = w.f.at, kept.nx = w.nx, kept.ny = w.ny, kept.into = w.into, kept.t = t;
    if (g_hitchMs > 0 && cfg.test && v > 20.f && (g_hitchAt <= 0 ? !w.hit : w.hit && w.f.dist < g_hitchAt)) {  // test: one long frame right before the wall
        log("hitch: %d ms, %.1f m before the wall at %.0f km/h", g_hitchMs, w.hit ? w.f.dist : 0.f, v * 3.6f);
        Sleep(static_cast<DWORD>(g_hitchMs));
        g_hitchMs = 0;
    }
    // just off a wall run and too close to what stands on the roof: back to where his body has room
    if (w.hit && w.f.haveN && w.into > 0.6f && t - S.landT < 1.2 && !S.ballistic) {
        const float near_ = R - w.f.dist * w.into;
        if (near_ > 0.08f) {
            const float push = std::min(5.f, near_ * 0.5f / std::max(dt, 0.02f));
            if (!collide::solid(vec(feet.x, feet.y, feet.z + 0.8f), vec(w.nx, w.ny, 0), 0.9f, p, S.carrier).hit) sideX += w.nx * push, sideY += w.ny * push;
        }
    }
    for (int pass = 0; pass < 5 && w.hit; pass++) {
        const float perp = w.f.dist * w.into;  // his middle to the wall
        const float angle = std::asin(w.into) / kDeg, along = std::sqrt(std::max(0.f, 1.f - w.into * w.into));
        if (w.into < 0.03f) {
            // (0.13.0: nearly along it, but at 500 km/h that is still 4 m/s towards it, more than the push beside him takes back)
            if (perp < R + go * w.into * 0.12f) {
                const float tx = ux + w.nx * w.into, ty = uy + w.ny * w.into, tl = std::max(0.01f, std::sqrt(tx * tx + ty * ty));
                ux = tx / tl, uy = ty / tl;
            }
            break;
        }
        const float a = vmax / cfg.brakeStopTime, room = std::max(0.f, w.f.dist - R / std::max(w.into, 0.25f));
        const float step = go * dt * 1.5f;
        if (angle >= cfg.slideAngle) {
            const float vlim = std::sqrt(2.f * std::min(a, 400.f) * room);
            const float edge = along * go;  // what is left of his pace along it
            if (go > vlim) {
                kind = 'W';
                if (room <= step + 0.4f && along > 0.25f && throttle) {
                    // at it, and not quite head-on: on along it at the pace that is left
                    const float tx = ux + w.nx * w.into, ty = uy + w.ny * w.into, tl = std::max(0.01f, std::sqrt(tx * tx + ty * ty));
                    ux = tx / tl, uy = ty / tl;
                    go = std::min(edge, std::max(vlim, 9.f));
                    kind = 'S';
                } else {
                    if (S.brakeKind == 0 && hs > 5.f)
                        log("solid: %s %.1f m ahead at %.0f km/h, %.0f deg into it (at %.1f %.1f %.1f): braking to %.0f km/h", w.f.ent.valid() ? "a fixed thing" : "a wall", w.f.dist, go * 3.6f, angle, w.f.at.x, w.f.at.y,
                            w.f.at.z, vlim * 3.6f);
                    brakeLog(3, hs, pos, t);
                    go = vlim;
                    if (room < 0.05f) go = 0;
                    break;
                }
            } else break;
        } else {
            // glancing: turned along it over the last quarter second before it
            const float nearD = go * w.into * 0.25f + 0.35f;
            const float k = clampf(1.f - (perp - R) / nearD, 0.f, 1.f);
            if (k <= 0.f) break;
            const float tx = ux + w.nx * w.into * k, ty = uy + w.ny * w.into * k, tl = std::max(0.01f, std::sqrt(tx * tx + ty * ty));
            ux = tx / tl, uy = ty / tl;
            go *= std::max(0.6f, 1.f - (1.f - along) * k * std::min(1.f, dt * 4.f));
            kind = 'S';
            if (D.obstKind != 'S') S.slides++;
        }
        w = ahead(ux, uy, 0.f, std::min(look, go * dt * 1.8f + 1.2f), nullptr);
    }
    if (w.hit) {  // never further than up to it
        // (A rail's posts and joints beside him in a bend are no reason to stop: what he only grazes takes a little pace
        // away and pushes him off; braked in full he fell from 496 to 19 km/h at a crash barrier, test 2026-12-22.)
        const bool graze = std::asin(w.into) / kDeg < cfg.slideAngle && w.f.dist * w.into > 0.12f;
        const float room = std::max(0.f, graze ? (w.f.dist * w.into - 0.12f) / std::max(w.into, 0.02f) : w.f.dist - R * 0.9f);
        float lim = room / std::max(slowTick * 1.5f + 0.02f, 0.012f);
        if (graze) lim = std::max(lim, go * std::max(0.3f, 1.f - 4.f * dt)), sideX += w.nx * 3.f, sideY += w.ny * 3.f;
        if (go > lim) {
            go = lim;
            if (kind == '-') kind = 'W';
            S.held++;
        }
    }
    if (kind != '-') D.obstKind = kind;
    if (go < v) {
        if (S.vcmd > go + 1.f) S.vcmd = std::max(go, kind == 'S' ? 6.f : 0.f);
    }
    if (cfg.test)
        collide::trail("t %.3f dt %.3f feet %.2f %.2f %.2f run %.2f %.2f v %.1f | %s %.2f into %.2f n %.2f %.2f z %.2f | %c go %.1f way %.2f %.2f bal %d real %.2f %.2f", std::fmod(t, 100.0), dt, feet.x, feet.y, feet.z, dx0, dy0, v, w.hit ? "hit" : "free", w.f.dist, w.into, w.nx, w.ny, w.f.at.z, kind, go, ux, uy, S.ballistic ? 1 : 0, cpos.x, cpos.y);
    dx = ux, dy = uy, vRun = go;
    if (kind == 'S') S.faceRun = wrap180(S.run + clampf(wrap180(dirHeading(ux, uy) - S.run), -80.f, 80.f));
    // ---- room to a wall beside him
    int close = 0;
    static unsigned turn = 0;  // (the slanted looks at the height of a wall and of a barrier in turns)
    turn ^= 1;
    for (int d = 0; d < 8; d++) {
        const float a2 = d * 45.f * kDeg, lx = std::sin(a2), ly = std::cos(a2);
        const collide::Face f = collide::solid(vec(feet.x, feet.y, (leap ? low.z : feet.z) + (d & 1 ? turn ? 0.95f : 0.55f : 0.60f)), vec(lx, ly, 0), 0.5f, p, S.carrier);  // (a barrier is lower than a wall)
        if (!f.hit || (f.haveN && f.n.z > 0.5f)) continue;
        close++;
        const float push = clampf((0.45f - f.dist) * 9.f, 0.f, 3.5f);
        sideX -= lx * push, sideY -= ly * push;
    }
    // ---- free places, and out of one that holds him
    const bool moving = hs > 1.2f;
    if (close == 0 && !S.ballistic && S.noGroundT == 0 && moving) safePlace(vec(feet.x, feet.y, feet.z + S.hag0), t);
    if (!throttle || moving || close < 5) S.stuckT = 0;
    else if (S.stuckT == 0) S.stuckT = t;
    else if (cfg.unstick && t - S.stuckT > 0.7) {
        S.freed++;
        haveBefore = false;
        backToSafe("held on all sides");
        return;
    }
    // ---- what he runs into flies away
    if (v > 3.f)
        for (const collide::Touch& c : touched)
            if (c.dist < v * dt * 1.6f + (c.kind == collide::Car ? 1.2f : 0.9f)) collide::knock(c, feet, dx0, dy0, v, t);
}
}  // namespace

bool onWater() { return S.on && S.attached && S.onWater; }
float waterSink() { return S.sink; }
float waterZ() { return S.waterZ; }
bool active() { return S.on; }
void comeDown(bool on) { g_comeDown = on; }
bool highUp() {
    if (!S.on) return false;
    if (wall::on()) return true;
    if (!S.ballistic || !S.ped.valid()) return false;
    const Vector3 at = move::bodyAt(S.ped);
    float gz = 0;
    return !collide::ground(at.x, at.y, at.z + 0.5f, at.z - 4.f, 1e9f, 0, S.ped, gz);
}
int level() { return g_level; }
void setLevel(int l) {
    g_level = l < 0 ? 0 : l > 3 ? 3 : l;
    log("level %d: limit %.0f km/h, effects %.0f %%", g_level, targetVmax() * 3.6f, targetFx() * 100.f);
}
Object g_spare;  // a carrier made ahead of the start (Phase 4)
void prepare() {
    if (!g_carrierMode || S.on || (g_spare.valid() && ENTITY::DOES_ENTITY_EXIST(g_spare))) return;
    S.ped = me();
    S.carrier = Object{};
    if (makeCarrier()) {  // (it waits over his head, perhaps inside a tall house: nothing it could touch; attach() gives it back what it needs)
        g_spare = S.carrier;
        ENTITY::SET_ENTITY_COLLISION(g_spare, FALSE, FALSE, FALSE);
        ENTITY::FREEZE_ENTITY_POSITION(g_spare, TRUE);
    }
    S.carrier = Object{};
}
void dropPrepared() {
    if (g_spare.valid() && ENTITY::DOES_ENTITY_EXIST(g_spare)) {
        Object c = g_spare;
        ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&c));
    }
    g_spare = Object{};
}
bool prepared() { return g_spare.valid() && ENTITY::DOES_ENTITY_EXIST(g_spare); }
void keepPrepared() {
    if (!prepared()) return;
    const Vector3 at = move::bodyAt(me());
    ENTITY::SET_ENTITY_VELOCITY(g_spare, vec(0, 0, 0));
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(g_spare, vec(at.x, at.y, at.z + g_parkDz), FALSE, FALSE, FALSE, 0.f);
}
float heading() { return S.run; }
void carry(float heading, float speed) {
    if (!S.on) return;
    S.init = true;
    S.want = S.run = S.runPrev = heading;
    S.camPrev = camYaw();
    S.vcmd = std::max(speed, kAttachSpeed + 2.f);
    S.carryUntil = now() + 1.2;
    float dx, dy;
    headingDir(heading, dx, dy);
    ENTITY::SET_ENTITY_HEADING(S.ped, heading * kDeg);
    const float v = std::min(speed, 7.f) / g_ts;
    ENTITY::SET_ENTITY_VELOCITY(S.ped, vec(dx * v, dy * v, 0.f));
    log("speed mode: carrying on at %.0f km/h, heading %.0f", speed * 3.6f, heading);
}
bool g_testHave = false, g_testSim = false;
void setTestSim(bool on) { g_testSim = on; }
void testLaunch(float v) { S.vcmd = v, S.carryUntil = now() + 0.4; }
float g_testHeading = 0;
void setTestHeading(bool have, float heading) {
    g_testHave = have;
    g_testHeading = heading;
}
// (0.12.0) Killed while he ran, he stayed on the carrier; the game brought him back to life 349 m away, and the mod fetched him
// back to the carrier, which had sunk 142 m under the map by then (test 2026-12-22 13:27:43). The same for a fade, loading or
// a scene: from then on he is the game's, and wherever it puts him is right.
void letGo(const char* why) {
    if (S.attached) {
        log("carrier: hands off, he is the game's now (%s)", why);
        detach(why, 0.f, 0.f);
    }
    if (g_parkWanted) {
        if (S.ped.valid() && ENTITY::DOES_ENTITY_EXIST(S.ped) && onCarrier(S.ped)) unhook(S.ped);
        else parkCarrier();
    }
    S.pinUntil = 0, S.vcmd = 0, S.safeN = 0, S.safeT = 0, S.noGroundT = 0, S.stuckT = 0;
    S.havePrev = S.haveWas = S.havePos = S.haveTickPos = S.init = false;
    F.safeT = 0;
    S.noAttachUntil = now() + 1.5;
}
void haltForTeleport() {
    if (S.attached) detach("teleport", 0.f, 0.f);
    S.pinUntil = 0;
    S.vcmd = 0;
    S.init = false;
    S.havePos = S.haveTickPos = false;
}
float limit() { return g_vmax > 0.f ? g_vmax : targetVmax(); }
float intensity() { return g_fx; }
bool carrierMode() { return g_carrierMode; }
// For tests: what the carrier is doing, and taking it away piece by piece.
void testWaves(bool on) {
    if (g_waveLog) fclose(g_waveLog), g_waveLog = nullptr;
    if (on) g_waveLog = _wfopen((dir() + L"SpeedForce\\waves.csv").c_str(), L"w");
}
double g_tiltUntil = 0;
void testCarrier(const char* what) {
    const std::string w = what;
    const bool have = S.carrier.valid() && ENTITY::DOES_ENTITY_EXIST(S.carrier);
    const bool spare = g_spare.valid() && ENTITY::DOES_ENTITY_EXIST(g_spare);
    if (w == "del") {
        if (S.attached && ENTITY::DOES_ENTITY_EXIST(S.ped) && onCarrier(S.ped)) unhook(S.ped);
        S.attached = false;
        if (have) {
            Object c = S.carrier;
            ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&c));
        }
        S.carrier = Object{};
        dropPrepared();
    } else if (w.rfind("tilt", 0) == 0) {  // tiltP,R,Y: stands on the carrier, turned that way (degrees), until "del"
        float tp = 0, tr = 0, ty = 0;
        sscanf_s(w.c_str(), "tilt%f,%f,%f", &tp, &tr, &ty);
        const Vector3 at = move::bodyAt(me());
        if (S.attached || attach(vec(at.x, at.y, at.z + 1.5f))) {
            ENTITY::FREEZE_ENTITY_POSITION(S.carrier, TRUE);
            ENTITY::SET_ENTITY_ROTATION(S.carrier, vec(tp * kDeg, tr * kDeg, ty * kDeg), 2, TRUE);
            S.pinUntil = 0;
            g_tiltUntil = now() + 12;
            const Vector3 r = ENTITY::GET_ENTITY_ROTATION(S.carrier, 2), q = ENTITY::GET_ENTITY_ROTATION(me(), 2), f = ENTITY::GET_ENTITY_FORWARD_VECTOR(me());
            log("test tilt: carrier %.0f %.0f %.0f, he %.0f %.0f %.0f, his front %.2f %.2f %.2f", r.x / kDeg, r.y / kDeg, r.z / kDeg, q.x / kDeg, q.y / kDeg, q.z / kDeg, f.x, f.y, f.z);
        }
    } else if (w == "freeze" && have) {
        ENTITY::FREEZE_ENTITY_POSITION(S.carrier, TRUE);
    } else if (w == "down" || w == "up") {  // where it waits: under the map (as before 0.12.0) or over his head
        g_parkDz = w == "up" ? 60.f : -60.f;
    } else if (w == "fixed" && have) {
        VEHICLE::SET_VEHICLE_FIXED(S.carrier);
    } else if (w == "far" && have) {
        const Vector3 at = move::bodyAt(me());
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.carrier, vec(at.x + 300.f, at.y, at.z - 60.f), FALSE, FALSE, FALSE, 0.f);
    }
    const Ped p = me();
    float dist = -1;
    if (S.carrier.valid() && ENTITY::DOES_ENTITY_EXIST(S.carrier)) {
        const Vector3 c = ENTITY::GET_ENTITY_COORDS(S.carrier, FALSE), m = move::bodyAt(p);
        dist = std::sqrt((c.x - m.x) * (c.x - m.x) + (c.y - m.y) * (c.y - m.y) + (c.z - m.z) * (c.z - m.z));
        log("test car: at %.1f %.1f %.1f, in water %d, under water %.2f, engine %.0f, can be driven %d", c.x, c.y, c.z, ENTITY::IS_ENTITY_IN_WATER(S.carrier),
            ENTITY::GET_ENTITY_SUBMERGED_LEVEL(S.carrier), VEHICLE::GET_VEHICLE_ENGINE_HEALTH(S.carrier), VEHICLE::IS_VEHICLE_DRIVEABLE(S.carrier, FALSE, FALSE));
    }
    log("test car %s: carrier there %d (was %d), %.0f m away, spare there %d (was %d), ped attached %d (we say %d), on foot %d, in a vehicle %d, using a vehicle %d",
        what, S.carrier.valid() && ENTITY::DOES_ENTITY_EXIST(S.carrier), have, dist, g_spare.valid() && ENTITY::DOES_ENTITY_EXIST(g_spare), spare,
        ENTITY::IS_ENTITY_ATTACHED(p), S.attached, PED::IS_PED_ON_FOOT(p), PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE),
        PED::GET_VEHICLE_PED_IS_USING(p, FALSE).valid());
}
bool riding() { return S.attached; }
void setCarrierMode(bool on) {
    if (!on && S.attached) {
        float dx, dy;
        headingDir(S.run, dx, dy);
        detach("mode switched", dx, dy);
    }
    g_carrierMode = on;
    log("mode: %s", on ? "carrier" : "push");
}
const Debug& debug() { return S.dbg; }
float speed() { return S.on ? S.groundHs : 0.f; }
float runHeading() { return S.run; }
bool carrierMoved(Vector3& now, Vector3& before) {
    if (!S.attached || !S.movedHave || MISC::GET_FRAME_COUNT() != S.movedFrame) return false;
    now = S.cNow, before = S.cLeft;
    return true;
}
bool carrierSet(Vector3& now, Vector3& before) {
    if (!S.attached || MISC::GET_FRAME_COUNT() != S.setFrame) return false;
    now = S.setTo, before = S.setFrom;
    return true;
}
// Where he stands: in a slide the game's own figure is lower than that (setLift).
Vector3 bodyAt(const Entity& e) {
    Vector3 at = ENTITY::GET_ENTITY_COORDS(e, FALSE);
    if (g_sunkZ != 0 && same(e, S.ped)) at.z -= g_sunkZ;
    return at;
}
void sunk(float& z, float& back) { z = g_sunkZ, back = g_sunkBack; }
Entity carrier() { return S.carrier.valid() && ENTITY::DOES_ENTITY_EXIST(S.carrier) ? Entity(S.carrier) : Entity{}; }
Vector3 carrierPush() { return g_pushed; }
bool carrierPos(Vector3& out) {
    if (!S.on || !S.attached || !S.carrier.valid()) return false;
    out = ENTITY::GET_ENTITY_COORDS(S.carrier, FALSE);
    return true;
}
void setWorld(float timeScale, bool human, bool free) {
    g_ts = clampf(timeScale, 0.02f, 1.f);
    g_human = human;
    if (free != g_free) {
        log("speed mode: %s", free ? "free (the game moves Flash, in his own time)" : "ours again");
        F = FreeState{};
    }
    g_free = free;
}
bool freeMode() { return g_free; }
static void hands() {
    const bool on = (g_handsClock && g_boost != 2) || g_boost == 1;  // (1.0.0: in the slowed world the boost takes him back)
    if (on == g_hands) return;
    g_hands = on;
    log("speed mode: %s", !on ? "ours again" : g_handsClock ? "hands off (the game has him, on his own clock)" : "hands off (he walks until the boost)");
}
void setHandsOff(bool on) { g_handsClock = on, hands(); }
void stayUp(const Ped& p, bool on) { on ? holdUp(p) : letGo(p); }
void setBoost(int mode) {
    if (mode == g_boost) return;
    g_boost = mode;
    hands();
}
int boost() { return g_boost; }
float limitOf(int l) { return kmhOf(l); }
void roomTick(double t) { roomWatch(t); }
float roomFull() { return g_roomFull; }
bool armed() { const Ped p = me(); return p.valid() && gunInHand(p) != 0; }
bool handsOff() { return g_hands; }
float worldScale() { return g_ts; }
void setCamDebug(float k, float fov) { S.dbg.camK = k; S.dbg.camFov = fov; }

void start() {
    hMoveLR = joaat("INPUT_MOVE_LR");
    hMoveUD = joaat("INPUT_MOVE_UD");
    hDuck = joaat("INPUT_DUCK");
    hAim = joaat("INPUT_AIM");
    hJump = joaat("INPUT_JUMP");
    hAttack = joaat("INPUT_ATTACK");
    hMelee = joaat("INPUT_MELEE_ATTACK");
    hSprint = joaat("INPUT_SPRINT");
    S = State{};
    S.on = true;
    S.ped = me();
    if (g_spare.valid() && ENTITY::DOES_ENTITY_EXIST(g_spare)) {
        S.carrier = g_spare;
        ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(S.carrier, S.ped, FALSE);
    }
    g_spare = Object{};
    S.nextSummary = now() + 10.0;
    g_level = cfg.startLevel;
    g_vmax = targetVmax();
    g_fx = targetFx();
    log("speed mode on: ped model %016llx, level %d, max %.0f km/h, mode %s", static_cast<unsigned long long>(modelOf(S.ped)), g_level, g_vmax * 3.6f,
        g_carrierMode ? "carrier" : "push");
    if (g_carrierMode) makeCarrier();
}

void stop(const char* why) {
    if (!S.on) return;
    deleteCarrier();
    release(S.ped);
    log("speed mode off (%s): top %.0f km/h, %d stops, %d impacts, %d slides, %d snaps, %.1f s in the air, %d fps drops",
        why, S.topKmh, S.stops, S.impacts, S.slides, S.snaps, S.airTotal, S.fpsDrops);
    if (S.passed || S.guards || S.evens)
        log("phantom carrier: %d thin things run through, %d stops in front of things unseen, %d steps evened, %d looks at a wall seen before", S.passed, S.guards, S.evens, g_seenAgain);
    g_seenAgain = 0;
    S = State{};
    logFlush();
}

void onUnload() {
    dropPrepared();
    collide::unload();
    deleteCarrier();
    if (S.on) release(S.ped, true);
    S = State{};
}

// On a wall. wall.cpp says where his hips belong now and in the next frame; the carrier is led there by its speed, as on
// the ground, and his body is turned on it. False: he is off it, the ground's own code goes on with this tick.
bool wallTick(Ped p, const Input& in, double t, float dt) {
    if (wall::held()) dt = 0.0001f;  // (a picture is being taken)
    S.overZ = -1e9f;
    Debug& D = S.dbg;
    const bool have = S.attached && S.carrier.valid() && ENTITY::DOES_ENTITY_EXIST(S.carrier) && onCarrier(p);
    if (!have || g_hands || g_handsClock || g_free || g_human || !g_phantom || PED::IS_PED_RAGDOLL(p) || ENTITY::IS_ENTITY_DEAD(p) || PED::_IS_PED_CLIMBING_LADDER(p)) {
        wall::leave(!have ? "not on the carrier any more" : g_hands || g_handsClock || g_free || g_human ? "the slow world takes him" : "the game has him");
        wall::block(t + 1.0);
        S.tip = have;
        S.guardAnew = true, S.havePrev = S.refHave = false;
        if (have) S.ballistic = true, S.jumped = true, S.flyT = t, S.flyVz = 0.f, S.flyZ = S.flyPeak = ENTITY::GET_ENTITY_COORDS(S.carrier, FALSE).z;
        return false;
    }
    {
        const float k = 1.f - std::exp(-dt * 3.f / cfg.levelEase);
        if (g_vmax <= 0.f) g_vmax = targetVmax();
        g_vmax += (targetVmax() * g_room - g_vmax) * (g_room < 1.f ? std::max(k, 1.f - std::exp(-dt * 6.f)) : k);
        g_fx += (targetFx() - g_fx) * k;
    }
    const float ts = g_ts, inv = 1.f / ts;
    Vector3 cpos = ENTITY::GET_ENTITY_COORDS(S.carrier, FALSE);
    const int fr = MISC::GET_FRAME_COUNT();
    S.movedHave = S.leftHave && fr == S.leftFrame + 1;
    S.cNow = cpos, S.cLeft = S.cLeftNext, S.movedFrame = fr;
    wall::Stick st;
    st.x = in.lx, st.y = in.ly, st.boost = in.wallBoost, st.jump = in.wallJump;
    if (g_comeDown) st = wall::Stick{};
    wall::Out o;
    const float hag = clampf(S.hag0, 0.92f, 1.12f);
    wall::tick(st, g_vmax, hag, dt, t, o);
    const float lift = S.lift;
    Vector3 want = vec(o.hip.x, o.hip.y, o.hip.z - lift), next = vec(o.next.x, o.next.y, o.next.z - lift);
    const float ex = want.x - cpos.x, ey = want.y - cpos.y, ez = want.z - cpos.z, err = std::sqrt(ex * ex + ey * ey + ez * ez);
    if (err > 0.35f + o.v * dt * 0.35f) {
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.carrier, want, FALSE, FALSE, FALSE, 0.f);
        cpos = want;
        S.wallSets++;
    }
    S.cLeftNext = cpos, S.leftHave = true, S.leftFrame = fr;
    float dx = 0, dy = 0;
    headingDir(S.run, dx, dy);
    Vector3 vel;
    const float dtn = std::max(o.dtNext, 0.005f);
    if (o.end == wall::End::None) vel = vec((next.x - cpos.x) / dtn, (next.y - cpos.y) / dtn, (next.z - cpos.z) / dtn);
    else {
        const float nl = std::max(0.05f, std::hypot(o.n.x, o.n.y)), nx = o.n.x / nl, ny = o.n.y / nl;
        float hx = o.d.x, hy = o.d.y, up = 0;
        S.vcmd = o.v;
        S.refHave = S.havePrev = false;
        S.ballistic = false;
        if (o.end == wall::End::Roof || o.end == wall::End::Floor) {
            S.refS = o.foot.z, S.refHave = true;
            S.landT = t;
            wall::grounded();
        } else {
            S.ballistic = S.jumped = true, S.hop = false;
            S.wallHop = o.end == wall::End::Over;
            S.flyT = t, S.flyZ = S.flyPeak = cpos.z;
            if (o.end == wall::End::Over) {  // over the open top of a wall, onto what is behind it
                hx = o.d.x * 0.5f - nx, hy = o.d.y * 0.5f - ny;
                S.vcmd = std::max(7.f, o.v * 0.45f), up = std::sqrt(2.f * cfg.fallGravity * (o.hop + g_carHeight + 0.3f));
                S.overZ = o.foot.z + o.hop, S.overV = S.vcmd, S.vcmd = 0.6f;
            } else if (o.end == wall::End::Jump) {
                hx = nx + o.d.x * 0.7f, hy = ny + o.d.y * 0.7f;
                S.vcmd = std::max(15.f, o.v * 0.6f), up = 7.f + std::max(0.f, o.d.z) * std::min(8.f, o.v * 0.15f);
                float hd = 0, sp = 0, vz = 0;
                if (wall::leapTo(o.foot, o.n, o.d, o.v, hd, sp, vz)) headingDir(hd, hx, hy), S.vcmd = sp, up = vz;
                S.jumps++;
                wall::block(t + 0.30);
            } else {
                hx = nx, hy = ny;
                S.vcmd = 4.5f, up = std::max(0.f, o.d.z) * std::min(4.f, o.v * 0.1f);
                wall::needRelease();
                wall::block(t + 0.8);
            }
            S.flyVz = up;
        }
        const float hl = std::sqrt(hx * hx + hy * hy);
        if (hl > 0.05f) dx = hx / hl, dy = hy / hl;
        S.run = S.want = S.faceRun = dirHeading(dx, dy);
        S.tip = true, S.guardAnew = true, S.guardHave = true, S.guardFrom = vec(cpos.x, cpos.y, cpos.z + lift - 0.95f), S.guardT = t;
        // where he runs now is ahead: the camera looks there (and W goes on the same way)
        if (cfg.wallCam > 0.01f && cfg.camEnabled) setCamTurn(camTurn() + S.run + cam::wallTurn() - camYaw());
        S.leanP = S.leanR = 0;
        ENTITY::SET_ENTITY_ROTATION(S.carrier, vec(0, 0, S.run * kDeg), 2, TRUE);
        // The frame that follows is gone at this pace before anyone looks again: at 550 km/h over a roof's edge that was 5 m, and the
        // next storey's wall stood 3.7 m away (Heath Tower, 2026-12-25 21:38: he ran up inside of it).
        float go = S.vcmd;
        if (go > 3.f) {
            const float reach = go * dtn * 1.7f + 0.9f;
            float room = reach;
            for (float h : {-0.55f, 0.1f, 0.75f}) {
                const collide::Face f = collide::solid(vec(cpos.x, cpos.y, cpos.z + lift + h), vec(dx, dy, 0), room, p, S.carrier);
                if (f.hit && !(f.haveN && f.n.z > 0.6f)) room = std::min(room, f.dist);
            }
            // and at the height of the roof he comes down on: from up here he looked over the air conditioner (round tower, 23:48:59)
            if (o.end == wall::End::Roof || o.end == wall::End::Floor)
                for (float h : {0.45f, 1.0f, 1.6f}) {
                    const collide::Face f = collide::solid(vec(cpos.x, cpos.y, o.foot.z + h), vec(dx, dy, 0), room, p, S.carrier);
                    if (f.hit && !(f.haveN && f.n.z > 0.6f)) room = std::min(room, f.dist);
                }
            // (a frame twice as long as the last one left him 0.2 m before an air conditioner, and then in it: 2026-12-25 23:42:23)
            if (room < reach) go = std::min(go, std::max(0.f, room - 0.95f) / (std::max(dtn, 0.034f) * 2.0f));
        }
        vel = vec(dx * go, dy * go, up);
        collide::expectJump();
    }
    pushCarrier(vec(vel.x * inv, vel.y * inv, vel.z * inv));
    ENTITY::SET_ENTITY_ANGULAR_VELOCITY(S.carrier, vec(0, 0, 0));
    attachBody(lift, o.front, o.up, S.run);
    // ---- what the rest of the mod reads
    const Vector3 pos = move::bodyAt(p);
    S.askHave = S.capped = false, S.cappedN = 0, S.evenHave = false;
    if (o.end == wall::End::None) S.vcmd = o.v;
    S.groundHs = S.lastHs = S.groundSpeed = o.v;
    S.tickPos = pos, S.haveTickPos = true, S.lastT = t;
    S.lastPos = pos, S.havePos = true;
    S.wasAt = pos, S.haveWas = true;
    S.lastGround = S.groundSince = t;
    S.slowSince = S.stuckT = S.noGroundT = 0;
    S.pinUntil = 0;
    S.onWater = S.waterOk = false;
    S.jumpHeld = true;
    F.safe = pos, F.safeT = t;
    D.kmh = D.realKmh = D.cmdKmh = o.v * 3.6f;
    D.air = D.ballistic = D.dropAhead = false;
    D.obstDist = -1, D.obstKind = '-';
    D.slope = 0, D.feet = 0, D.pushing = true;
    D.runHeading = D.wantHeading = S.run;
    S.topKmh = std::max(S.topKmh, D.kmh);
    // ---- the game's own moves stay out of it, and his legs run
    for (uint32_t h : {hJump, hAim, hDuck, hMoveLR, hMoveUD, hAttack}) PAD::DISABLE_CONTROL_ACTION(0, h, TRUE);
    if (cfg.forceSprint) {
        PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, hSprint, 1.0f);
        if (g_testSim) PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, hMoveUD, -1.0f);
        TASK::SET_PED_DESIRED_MOVE_BLEND_RATIO(p, 3.0f);
    }
    PED::SET_PED_MOVE_RATE_OVERRIDE(p, cfg.animRateMax);
    if (t >= S.nextSample) {
        S.nextSample = t + 0.5;
        log("wall run: %.0f km/h at %.1f %.1f %.1f, off it %.2f %.2f %.2f, way %.2f %.2f %.2f, stick %.2f %.2f boost %d, set %d", o.v * 3.6f, o.foot.x, o.foot.y, o.foot.z, o.n.x, o.n.y, o.n.z, o.d.x, o.d.y, o.d.z, st.x, st.y,
            st.boost, S.wallSets);
        S.wallSets = 0;
    }
    return true;
}

void tick(const Input& given, double t, float dt) {
    if (!S.on || t < g_tiltUntil) return;
    Input in = given;
    const Ped p = me();
    if (!p.valid()) return;
    if (!same(p, S.ped)) {  // a character change since: start over on the new ped
        deleteCarrier();
        release(S.ped);
        const bool on = true;
        S = State{};
        S.on = on;
        S.ped = p;
        S.nextSummary = t + 10.0;
        log("speed mode: now on ped model %016llx", static_cast<unsigned long long>(modelOf(p)));
    }
    Debug& D = S.dbg;
    dt = clampf(dt, 0.001f, 0.1f);

    // frame coverage: ViceHook doesn't promise a tick every frame, and a missed frame is one without our push
    const int frame = MISC::GET_FRAME_COUNT();
    if (S.secStart == 0) S.secStart = t;
    S.secTicks++;
    if (S.lastFrame >= 0 && frame > S.lastFrame) S.secFrames += frame - S.lastFrame;
    S.lastFrame = frame;
    S.secDtSum += dt;
    if (dt > 0.05f) {
        S.fpsDrops++;
        if (S.fpsDrops <= 50 || S.fpsDrops % 50 == 0) log("fps drop: frame took %.0f ms at %.0f km/h", dt * 1000, S.lastHs * 3.6f);
    }
    if (t - S.secStart >= 1.0) {
        D.ticks = S.secTicks;
        D.frames = S.secFrames;
        D.fps = S.secFrames > 0 ? static_cast<float>(S.secFrames / (t - S.secStart)) : S.secTicks / S.secDtSum;
        S.minFps = std::min(S.minFps, D.fps);
        S.secStart = t;
        S.secTicks = S.secFrames = 0;
        S.secDtSum = 0;
    }

    // ---- hold the player up (every frame: the game's scripts set it back)
    if (cfg.noRagdoll) holdUp(p);
    if (cfg.infiniteSprint) PED::_RESTORE_PED_STAMINA(p, 100.f);  // as Kerosene's Unlimited Stamina does it
    if (cfg.noFallDamage && !S.proofsSet) {
        S.oldProofs = static_cast<int>(ENTITY::GET_ENTITY_PROOFS(p));
        ENTITY::SET_ENTITY_PROOFS(p, S.oldProofs | kCollisionProof, FALSE);
        S.proofsSet = true;
    }

    if (wall::on()) {
        if (wallTick(p, in, t, dt)) return;
    } else if (in.throttle < 0.05f) wall::grounded();

    // A gun in his hand and the trigger or the aim held: on the carrier he keeps the sprint, bent forward,
    // whatever his arms do, and the aim was only a brake there. So he brakes, and the game has him, as it has Jason,
    // until a moment after the last shot.
    const bool gunNow = cfg.gunFrees && !g_hands && !g_free && (in.aim || in.fire >= 0.3f) && gunInHand(p) != 0;
    if (gunNow) F.gunUntil = t + (in.aim ? 0.35 : 0.9);
    const bool gun = cfg.gunFrees && !g_hands && !g_free && t < F.gunUntil;
    if (gun != F.gun) {
        F.gun = gun;
        log("gun: %s at %.0f km/h (aim %d, trigger %.2f)", gun ? "he aims or shoots: the game takes him" : "done, the run is his again", S.groundHs * 3.6f, in.aim, in.fire);
    }
    // A closed door stops him now (doors_solid). Standing in front of it with the stick held, the game has him until he is
    // through: he opens it the way Jason does, and a locked one stays shut.
    if (cfg.doorsSolid && !g_hands && !g_free && !gun && in.throttle > 0.1f && t >= F.doorLook && S.groundHs < (F.atDoor ? 5.f : 1.5f)) {
        F.doorLook = t + 0.12;
        const Vector3 o = move::bodyAt(p);
        const float ways[2] = {g_testHave ? g_testHeading : camYaw(), ENTITY::GET_ENTITY_HEADING(p) / kDeg};
        for (const float w : ways) {
            float dx, dy;
            headingDir(w, dx, dy);
            if (collide::doorAhead(vec(o.x, o.y, o.z + 0.15f), vec(dx, dy, 0.f), 1.5f, p, S.carrier)) {
                F.doorUntil = t + 0.8;
                break;
            }
        }
    }
    // (vibrating he glides through it at a walk: the carrier takes every door for a wall)
    const bool atDoor = !g_hands && !g_free && !gun && ((in.throttle > 0.1f && t < F.doorUntil) || phase::nearDoor());
    if (atDoor != F.atDoor) F.atDoor = atDoor, log("door: %s", atDoor ? "he pushes against one: the game takes him" : "done, the run is his again");
    if (g_hands || gun || atDoor) {
        if (!S.attached) {  // the game has him: only the pace is read, for the display
            const Vector3 at = move::bodyAt(p);
            float v = 0;
            if (S.haveTickPos && t - S.lastT > 0.001) {
                const float ddx = at.x - S.tickPos.x, ddy = at.y - S.tickPos.y;
                v = std::min(100.f, static_cast<float>(std::sqrt(ddx * ddx + ddy * ddy) / (t - S.lastT)));
            }
            S.tickPos = at, S.haveTickPos = true, S.lastT = t;
            S.groundHs += (v - S.groundHs) * std::min(1.f, dt * 8.f);
            g_vmax = targetVmax(), g_fx = targetFx();  // (a level chosen while he walks: the next run starts with it)
            S.pinUntil = 0, S.integ = 0, S.vcmd = 0, S.lastHs = 0;
            S.init = S.havePos = false;
            F.gait = 0, F.safeT = 0;
            S.lastGround = t;
            D.pushing = false;
            D.kmh = D.realKmh = S.groundHs * 3.6f;
            return;
        }
        // on the carrier: down to a sprint, then he runs on by himself
        if (gun) PAD::DISABLE_CONTROL_ACTION(0, hAttack, TRUE);  // the shot comes when he stands: still held then, the game sees it as pulled
        in.throttle = 0, in.steer = 0, in.jump = false, in.brakeHard = true;
        if (S.groundHs < 8.f || S.vcmd < 8.f) {
            float dx, dy;
            headingDir(S.run, dx, dy);
            detach(gun ? "aiming" : atDoor ? "a door" : "his own clock", dx, dy);
            S.pinUntil = 0;
            ENTITY::SET_ENTITY_VELOCITY(p, given.throttle > 0.3f && !atDoor ? (gun ? vec(dx * 2.5f, dy * 2.5f, 0.f) : vec(dx * 6.5f, dy * 6.5f, 0.f)) : vec(0, 0, 0));
            return;
        }
    }

    // ---- read the ped
    const Vector3 pos = move::bodyAt(p);
    const bool riding = S.attached && S.carrier.valid() && ENTITY::DOES_ENTITY_EXIST(S.carrier);
    // every speed of ours is real time; the game's own are per second of its slowed clock (the speedster)
    // (1.0.0) The boost in the slowed world, on his own clock: he runs as in normal time, everything here is his time, and the
    // carrier is not given a speed (500 km/h in a world at 0.02 are 7000 m/s to the game) but set on step by step.
    const bool steps = g_handsClock;
    const float ts = steps ? 1.f : g_ts, inv = 1.f / ts;
    const bool slowWorld = ts < 0.98f;
    Vector3 vel = speedVector(riding ? S.carrier : p);
    if (steps) {
        if (riding) vel = S.askHave ? S.askV : vec(0, 0, 0);
        else if (S.haveTickPos && t - S.lastT > 0.001) {
            const float k = 1.f / static_cast<float>(t - S.lastT);
            vel = vec(clampf((pos.x - S.tickPos.x) * k, -40.f, 40.f), clampf((pos.y - S.tickPos.y) * k, -40.f, 40.f), clampf((pos.z - S.tickPos.z) * k, -40.f, 40.f));
        } else vel = vec(0, 0, 0);
    }
    if (!steps && riding && S.askHave && (g_phantom || g_ghostCarrier)) {
        const float as = std::sqrt(S.askV.x * S.askV.x + S.askV.y * S.askV.y), vs = std::sqrt(vel.x * vel.x + vel.y * vel.y);  // (level: up and down it leaves alone)
        if (as > 6.5f) {
            if (vs > 4.85f && vs < 5.15f) {
                if (!S.capped && ++S.cappedN >= 3) {
                    S.capped = true, S.cappedT = t;
                    log("capped: the game keeps the carrier at 5 m/s here (%.1f asked, at %.1f %.1f %.1f): the rest of the way step by step", as, pos.x, pos.y, pos.z);
                }
            } else {
                if (S.capped) log("capped: over after %.1f s (at %.1f %.1f %.1f); asked %.1f, read %.2f (%.2f %.2f %.2f), dt %.4f", t - S.cappedT, pos.x, pos.y, pos.z, as, vs, vel.x, vel.y, vel.z, t - S.lastT);
                S.capped = false, S.cappedN = 0;
            }
        }
        if (S.capped && as > 5.f) vel.x = S.askV.x, vel.y = S.askV.y;
    }
    if (steps) S.capped = false, S.cappedN = 0;
    const bool cappedNow = (S.capped || steps) && S.askHave;
    S.askHave = false;
    vel.x *= ts, vel.y *= ts, vel.z *= ts;
    // the real speed since our last tick (ticks skip frames, so one frame's time would overstate it)
    float realKmh = -1;
    if (S.haveTickPos && t - S.lastT > 0.001) {
        const float ddx = pos.x - S.tickPos.x, ddy = pos.y - S.tickPos.y;
        realKmh = static_cast<float>(std::sqrt(ddx * ddx + ddy * ddy) / (t - S.lastT) * 3.6);
    }
    S.tickPos = pos;
    S.haveTickPos = true;
    S.lastT = t;
    const float hs = std::sqrt(vel.x * vel.x + vel.y * vel.y);
    S.groundHs = hs;
    const float cam = camYaw();
    const float pedH = ENTITY::GET_ENTITY_HEADING(p) / kDeg;  // GTA VI headings are radians (Kerosene; seen in game 2026-12-20)
    const bool air = !riding && ENTITY::IS_ENTITY_IN_AIR(p) != FALSE;
    const float hag = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(p, FALSE) - g_sunkZ;
    const bool blocked = (!riding && !PED::IS_PED_ON_FOOT(p)) || PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) || PED::IS_PED_RAGDOLL(p) ||
                         (PED::IS_PED_SWIMMING(p) && !(riding && S.onWater)) || PED::IS_PED_CLIMBING(p) || PED::IS_PED_VAULTING(p) || PED::IS_PED_DIVING(p) || PED::_IS_PED_CLIMBING_LADDER(p) || (ENTITY::IS_ENTITY_ATTACHED(p) && !onCarrier(p)) ||
                         TASK::IS_PED_GETTING_UP(p) || ENTITY::IS_ENTITY_DEAD(p);
    const char anim = TASK::IS_PED_SPRINTING(p) ? 'S' : TASK::IS_PED_RUNNING(p) ? 'R' : TASK::IS_PED_WALKING(p) ? 'W' : '-';
    {  // the player saw Flash crouch or the view go first-person now and then (2026-12-20): log when that starts and why
        const bool duck = PED::IS_PED_DUCKING(p) != FALSE;
        const bool fp = CAM::IS_FIRST_PERSON_CAMERA_ACTIVE(FALSE, FALSE, FALSE) != FALSE;
        if (duck != S.wasDuck || fp != S.wasFp)
            log("pose: ducking %d, first person %d at %.0f km/h, riding %d, air %d", duck, fp, hs * 3.6f, riding,
                ENTITY::IS_ENTITY_IN_AIR(p) != FALSE);
        S.wasDuck = duck;
        S.wasFp = fp;
    }
    {  // the limit and the effect strength ease to the level's (a level change is never a jolt)
        const float k = 1.f - std::exp(-dt * 3.f / cfg.levelEase);
        if (g_vmax <= 0.f) g_vmax = targetVmax();
        g_vmax += (targetVmax() * g_room - g_vmax) * (g_room < 1.f ? std::max(k, 1.f - std::exp(-dt * 6.f)) : k);
        g_fx += (targetFx() - g_fx) * k;
    }
    const float vmax = g_vmax;
    const float frac = clampf(hs / vmax, 0.f, 1.f);
    if (in.jump) S.lastJump = t;
    if (!air) S.lastGround = t;
    if (air || riding || blocked) S.groundSince = t;
    // The standing (hips) height, to tell how much air is under the feet and how high to ride the carrier. Also taken
    // while running (Flash is often sprinting from the change on), but only after 0.4 s on the ground: right after the
    // change the new ped drops onto the ground.
    if (!air && !riding && !blocked && hs < 9.f && t - S.groundSince > 0.4 && hag > 0.5f && hag < 1.6f) {
        S.hag0 = S.haveHag0 ? lerpf(S.hag0, hag, 0.05f) : hag;
        S.haveHag0 = true;
    }
    const float feet = hag - S.hag0;

    // an impact: speed gone in a frame without a brake asking for it
    if (S.havePos && S.lastHs - hs > 8.f && S.brakeKind == 0 && !blocked && (riding || !g_carrierMode)) {
        S.impacts++;
        log("impact: %.0f -> %.0f km/h in one frame; obstacle seen %s (%.1f m), air %d", S.lastHs * 3.6f, hs * 3.6f,
            D.obstDist >= 0 ? "yes" : "NO", D.obstDist, air);
    }

    // (0.12.0) Taken off the carrier by the game itself: a ladder. At the control tower (-7129 -6286) it put him on the
    // ladder while he rode the carrier; the mod did not notice, the carrier ran on without him, was attached again, and the
    // game's place for him came out 9500 m away, round the whole map as the carrier turned (user, 2026-12-22 03:13:17: "climbed
    // a ladder, teleported somewhere else, in the dark under the ground"). So: off him at once, hands off for a
    // while, and if he is far from where the carrier is, back to it.
    if (S.attached && t - S.attachT > 0.05 && S.carrier.valid() && ENTITY::DOES_ENTITY_EXIST(S.carrier)) {
        const Vector3 c = ENTITY::GET_ENTITY_COORDS(S.carrier, FALSE);
        const float off = std::sqrt((c.x - pos.x) * (c.x - pos.x) + (c.y - pos.y) * (c.y - pos.y) + (c.z - pos.z) * (c.z - pos.z));
        const bool loose = !onCarrier(p);
        if (loose || off > 6.f + hs * 0.12f) {
            log("carrier: the game has him elsewhere (%s, %.0f m from the carrier; climbing %d, ladder %d): hands off", loose ? "not attached any more" : "still attached", off, PED::IS_PED_CLIMBING(p),
                PED::_IS_PED_CLIMBING_LADDER(p));
            detach("taken", 0.f, 0.f);
            S.pinUntil = 0;
            S.vcmd = 0;
            S.noAttachUntil = t + 1.5;
            if (off > 25.f && !heldByGame(p)) {
                if (onCarrier(p)) unhook(p);
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(c.x, c.y, c.z + std::max(0.f, S.hag0 - g_carHeight) + 0.05f), FALSE, FALSE, FALSE, 0.f);
                collide::rescued(), log("rescue: back to the carrier's place %.0f %.0f %.1f", c.x, c.y, c.z);
            }
            return;
        }
    }
    // (0.12.0) Pushed off his place on the carrier and through a wall: a guard's melee move did it at the control tower's
    // door (test 2026-12-22 07:09:56, 0.35 m a tick while the carrier stood). Back to the side he came from.
    if (S.attached && cfg.solidOn && t - S.attachT > 0.15 && hs < 14.f && S.carrier.valid() && ENTITY::DOES_ENTITY_EXIST(S.carrier)) {
        const Vector3 c = ENTITY::GET_ENTITY_COORDS(S.carrier, FALSE);
        const float ox = pos.x - c.x, oy = pos.y - c.y, ol = std::sqrt(ox * ox + oy * oy);
        if (ol > 0.45f && ol < 6.f) {
            const collide::Face f = collide::solid(vec(c.x, c.y, pos.z), vec(ox / ol, oy / ol, 0), ol, p, S.carrier);
            if (f.hit && !(f.haveN && f.n.z > 0.5f)) {
                log("guard: pushed through a wall by the game, %.1f m off the carrier: back in front of it", ol);
                S.crossed++;
                detach("pushed", 0.f, 0.f);
                S.pinUntil = 0;
                S.vcmd = 0;
                S.noAttachUntil = t + 0.4;
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(c.x, c.y, c.z + std::max(0.f, S.hag0 - g_carHeight) + 0.05f), FALSE, FALSE, FALSE, 0.f);
                return;
            }
        }
    }
    // (0.12.0) Under the map? Looked at four times a second, whoever moves him.
    if (S.haveWas) {
        const float jx = pos.x - S.wasAt.x, jy = pos.y - S.wasAt.y;
        if (jx * jx + jy * jy > 60.f * 60.f) S.jumpedT = t, S.safeN = 0, S.safeT = 0;  // the places before a teleport are none any more: he was sent 9 km back
    }
    S.wasAt = pos, S.haveWas = true;
    // (after a teleport the map is not there yet: given three seconds, unless it is there)
    if (cfg.underGuard && t >= S.underT && !heldByGame(p) && (t - S.jumpedT > 3.0 || (t - S.jumpedT > 0.8 && ENTITY::HAS_COLLISION_LOADED_AROUND_ENTITY(p))) && !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) {
        S.underT = t + 0.25;
        static int in3 = 0;
        if (collide::underMap(pos, p)) {
            if (++in3 >= 2) {
                in3 = 0;
                S.unders++;
                if (backToSafe("he is under the map")) return;
            }
        } else in3 = 0;
    }
    if (blocked) {
        if (S.attached) {
            log("ped busy: on foot %d, vehicle %d, ragdoll %d, swimming %d, climbing %d, vaulting %d, diving %d, getting up %d, dead %d; on water %d", PED::IS_PED_ON_FOOT(p),
                PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE), PED::IS_PED_RAGDOLL(p), PED::IS_PED_SWIMMING(p), PED::IS_PED_CLIMBING(p), PED::IS_PED_VAULTING(p),
                PED::IS_PED_DIVING(p), TASK::IS_PED_GETTING_UP(p), ENTITY::IS_ENTITY_DEAD(p), S.onWater);
            detach("ped busy", 0.f, 0.f);
        }
        S.integ = 0;
        S.vcmd = std::min(S.vcmd, hs);
        S.init = false;
        S.lastHs = hs;
        S.lastPos = pos;
        S.havePos = true;
        D.pushing = false;
        return;
    }

    // The real speedster from standing. Measured in the game on 2026-12-21: with his own animation time a jump takes
    // 1.11 s in the world at 0.1 (11.0 s without, 1.12 s in a normal world), so whatever an animation paces is in real
    // time. But the game moves a walker's body in the world's time whatever his animation does (a walk: 0.7 km/h real),
    // writes its own speed over ours every step, and stops walking when he is set somewhere else. So: while he walks
    // the carrier takes him, at a person's pace, and the game is told his way of moving at once (see the gait below);
    // while he stands, aims, hits, shoots or jumps he is off it and the game has him, with nothing kept from him.
    if (g_parkWanted && !S.attached) {
        if (onCarrier(p)) unhook(p);
        else parkCarrier();
    }
    // The last place he was on the ground, and back to it should he ever be far below it within moments (a safety net
    // for the same kind of accident).
    // (Straight down only: somewhere else altogether is a teleport, by a mod's menu or a mission, and no accident. It was
    // undone when it came right after a run, test 2026-12-22 08:26.)
    const float offX = pos.x - F.safe.x, offY = pos.y - F.safe.y;
    if (!(t - F.detachT < 1.5 && F.safeT > 0 && pos.z < F.safe.z - 12.f && offX * offX + offY * offY < 60.f * 60.f)) F.safe = pos, F.safeT = t;
    else {
        collide::rescued(), log("rescue: he is %.0f m below where he was %.2f s ago, right after leaving the carrier: back there", F.safe.z - pos.z, t - F.safeT);
        if (S.attached) detach("rescue", 0.f, 0.f);
        if (onCarrier(p)) unhook(p);
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, F.safe, FALSE, FALSE, FALSE, 0.f);
        ENTITY::SET_ENTITY_VELOCITY(p, vec(0, 0, 0));
        F.safeT = t;
        return;
    }
    bool freeNow = false;
    if (g_free) {
        const bool act = PAD::IS_CONTROL_PRESSED(0, hAim) || PAD::IS_CONTROL_PRESSED(0, hAttack) || PAD::IS_CONTROL_PRESSED(0, hMelee) || in.jump ||
                         PED::IS_PED_IN_MELEE_COMBAT(p) || PED::IS_PED_JUMPING(p) || (PED::IS_PED_SHOOTING(p) && t - g_ourShotT > 0.5) || (air && !S.attached);
        if (act) F.actUntil = t + 0.6;
        const bool acting = t < F.actUntil;
        if (acting != F.acting) log("free: %s", acting ? "acting (aim, hit, shot or jump): the game has him" : "done acting");
        F.acting = acting;
        if (acting) S.pinUntil = 0;  // he may move by himself now
        freeNow = acting || (!S.attached && in.throttle <= 0.05f && S.vcmd < 0.05f && S.pinUntil <= 0);
    }
    if (freeNow) {
        if (S.attached) {
            detach("acting", 0.f, 0.f);
            S.pinUntil = 0;
        }
        F.gait = 0;
        const Vector3 gv = speedVector(p);  // the game's units: metres a game second
        const bool fix = cfg.spdAirFix && slowWorld && air && !blocked && (PED::IS_PED_JUMPING(p) || PED::IS_PED_FALLING(p)) &&
                         !PED::IS_PED_IN_PARACHUTE_FREE_FALL(p) && !ENTITY::IS_ENTITY_IN_WATER(p);
        if (fix) {
            if (!F.air) {
                F.air = true, F.fixing = false, F.airTicks = 0;
                F.t0 = t, F.z0 = F.zTop = pos.z;
            }
            F.airTicks++;
            F.zTop = std::max(F.zTop, pos.z);
            if (!F.fixing && F.airTicks >= 2) {
                // What the game gave him is meant in its own seconds: a jump's few m/s up become real m/s. (More than
                // 12 up can only be the animation's lift-off, already in his own time.)
                F.vz = clampf(gv.z > 12.f ? gv.z * ts : gv.z, -45.f, 7.f);
                F.fixing = true;
            }
            if (F.fixing) {
                F.vz = std::max(F.vz - 9.81f * cfg.spdAirGravity * dt, -45.f);
                ENTITY::SET_ENTITY_VELOCITY(p, vec(gv.x, gv.y, F.vz * inv));
            }
        } else if (F.air) {
            log("free: in the air %.2f s (real), up %.2f m, landed %.2f m below the start, ours %d", t - F.t0, F.zTop - F.z0, F.z0 - pos.z, F.fixing);
            F.air = F.fixing = false;
        }
        if (realKmh >= 0) F.distSum += realKmh / 3.6f * dt;
        if (F.sumT0 == 0) F.sumT0 = t;
        if (t >= F.nextLog && t - F.sumT0 > 0.5) {
            // the pace in real time (metres over the ground per real second), against the game's own figure
            log("free: %.1f km/h real (the game says %.1f in its time, world x%.2f), gait %c, air %d, blocked %d | own time x%.1f, %d trees, %.0f of %.0f updates/s",
                F.distSum / (t - F.sumT0) * 3.6, std::sqrt(gv.x * gv.x + gv.y * gv.y) * 3.6f, ts, anim, air, blocked, warp::factor(), warp::trees(),
                warp::hitsPerSecond(), warp::callsPerSecond());
            F.nextLog = t + 1.0;
            F.distSum = 0, F.sumT0 = t;
        }
        S.integ = 0;
        S.vcmd = std::min(S.vcmd, hs);
        S.init = false;
        S.lastHs = hs;
        S.lastPos = pos;
        S.havePos = true;
        D.pushing = false;
        D.kmh = hs * 3.6f;
        D.realKmh = realKmh;
        D.anim = anim;
        D.air = air;
        return;
    }

    // ---- keep the game from steering by itself and from using our brake keys
    // (not on the carrier when the stick itself comes through this control: disabled, it reads 0 on the next tick)
    if ((hs > 2.f || in.throttle > 0) && !(in.viaGame && S.attached)) PAD::DISABLE_CONTROL_ACTION(0, hMoveLR, TRUE);
    if (in.brakeSoft) PAD::DISABLE_CONTROL_ACTION(0, hMoveUD, TRUE);
    PAD::DISABLE_CONTROL_ACTION(0, hDuck, TRUE);
    // LT is the emergency brake while he runs, and stays it until it is let go (no gun comes up at the end of a stop);
    // pulled while he stands it aims, as in the game (before 0.13.0 aiming broke off after a moment, 2026-12-22)
    // ... but not for ever: held on for a moment after he stands, it aims (or draws his gun) after all.
    static bool braked = false;
    static double stillT = 0;
    if (hs > 1.5f) stillT = t;
    braked = in.brakeHard && (hs > 1.5f || (braked && t - stillT < 0.5));
    if (!g_free && (hs > 3.f || braked)) PAD::DISABLE_CONTROL_ACTION(0, hAim, TRUE);  // the free speedster aims whenever he likes

    // ---- where to run
    if (!S.init) {
        S.want = S.run = pedH;
        S.camPrev = cam;
        S.init = true;
    }
    const float dc = wrap180(cam - S.camPrev);
    S.camPrev = cam;
    if (hs < 1.5f && S.vcmd < 1.5f) {
        // standing: W starts toward the camera
        S.want = cam;
        S.run = in.throttle > 0 ? cam : pedH;
    } else if (cfg.mouseSteers) {
        if (in.look > 0.02f) S.lastLookT = t;
        if (in.look >= 0.f) {
            // the player turns the camera (mouse / right stick): the run turns with it; the camera swinging behind the
            // runner by itself doesn't steer
            if (t - S.lastLookT < 0.25) S.want = wrap180(S.want + dc);
        } else {
            const float o0 = wrap180(S.want - (cam - dc)), o1 = wrap180(S.want - cam);
            if (std::fabs(o0) < 0.5f || std::fabs(o1) > std::fabs(o0)) S.want = wrap180(S.want + dc);  // camera turns away: follow
            else if (o0 * o1 < 0) S.want = cam;  // the camera caught up and passed: follow it from here
            // else: the camera only catches up with where the run already goes
        }
    }
    if (g_testHave) {  // a test's fixed direction
        S.want = g_testHeading;
        if (hs < 1.5f && S.vcmd < 1.5f && in.throttle > 0) S.run = g_testHeading;
    }
    const float steerRate = steer::rate(hs) * slide::steer();  // (0.12.0) by the speed itself, not by the level's share of it
    S.want = wrap180(S.want - in.steer * steerRate * (S.ballistic ? cfg.airSteer : 1.f) * dt);  // right = clockwise = heading down
    if (std::fabs(in.steer) > 0.02f) S.lastSteerT = t;
    // Let go of the stick, the turn ends: the run lags behind the wish by up to 10 degrees and would turn on for a while.
    else if (cfg.straighten && !g_testHave && S.lastSteerT > S.lastLookT && t - S.lastSteerT < 0.6) S.want = wrap180(S.want + wrap180(S.run - S.want) * (1.f - std::exp(-dt * 7.f)));
    // Help along the road, if it is wanted: only while he runs on one, the way it goes, and never against the stick.
    const float roadHelp = calm() ? std::max(cfg.roadHelp, cfg.everyRoad) : cfg.roadHelp;
    if (roadHelp > 0.f && !g_testHave && hs > 15.f && !S.ballistic && !S.onWater && std::fabs(in.steer) < 0.6f && t - S.lastLookT > 0.5) {
        if (t - S.roadT > 0.1) {
            S.roadT = t;
            Vector3 np{};
            float nh = 0, to = 0;
            S.roadOk = nav::roadPlace(pos, np, nh) && std::fabs(np.z - pos.z) < 6.f && (np.x - pos.x) * (np.x - pos.x) + (np.y - pos.y) * (np.y - pos.y) < 40.f * 40.f &&
                       std::min(std::fabs(wrap180(nh - S.run)), 180.f - std::fabs(wrap180(nh - S.run))) < 40.f && nav::roadHeading(pos, S.run, hs, to);
            S.roadTo = to;
        }
        const float d = wrap180(S.roadTo - S.want);  // left = positive, as headings go
        const bool against = in.steer * d > 0.f && std::fabs(in.steer) > 0.02f;  // steer right (+) turns the heading down
        if (S.roadOk && std::fabs(d) < 40.f && !against) S.want = wrap180(S.want + clampf(d * 3.f, -1.f, 1.f) * std::min(1.f, std::fabs(d) / 4.f) * steerRate * 0.55f * roadHelp * dt);
    } else S.roadOk = false;
    const float grip = cfg.gripRate * lerpf(1.f, cfg.gripAtMax, frac) * (slide::on() ? 0.45f : 1.f);
    const float dr = wrap180(S.want - S.run);
    // eased: big turns start fast and settle softly, never a jolt
    const float ease = dr * (1.f - std::exp(-dt * cfg.turnEase));
    S.run = wrap180(S.run + clampf(ease, -grip * dt, grip * dt));
    {  // how fast the run turns, for the lean into a curve (right = positive)
        const float rate = -wrap180(S.run - S.runPrev) / dt;
        S.runPrev = S.run;
        S.turnRate += (clampf(rate, -200.f, 200.f) - S.turnRate) * std::min(1.f, dt * 6.f);
    }
    float dx, dy;
    headingDir(S.run, dx, dy);

    // ---- how fast
    const bool throttle = in.throttle > 0.05f && !in.brakeSoft;
    const float toldBefore = S.vcmd;
    if (g_human) {
        // the speedster started while standing: the world crawls and Flash walks, jogs or sprints at a person's pace
        F.walk = in.throttle < (F.walk ? 0.68f : 0.52f);
        const float pace = (in.sprint ? cfg.spdSprintKmh : F.walk ? cfg.spdWalkKmh : cfg.spdJogKmh) / 3.6f;
        const float target = throttle && !in.brakeHard ? pace : 0.f;
        if (S.vcmd < target) S.vcmd = std::min(target, S.vcmd + std::max(8.f, pace * 3.f) * dt);
        else S.vcmd = std::max(target, S.vcmd - std::max(14.f, pace * 4.f) * dt);
    } else if (in.brakeHard) {
        S.vcmd = std::max(0.f, S.vcmd - vmax / cfg.brakeStopTime * dt);
        brakeLog(2, hs, pos, t);
    } else if (throttle) {
        const float target = vmax * clampf(in.throttle, 0.f, 1.f);
        if (S.vcmd < target) S.vcmd += (target - S.vcmd) * (1.f - std::exp(-3.f * dt / (calm() ? (g_boost ? std::min(1.5f, cfg.everyAccel) : cfg.everyAccel) : cfg.accelTime)));
        else S.vcmd = std::max(target, S.vcmd - vmax / cfg.releaseStopTime * dt);
    } else {
        S.vcmd = std::max(0.f, S.vcmd - vmax / cfg.releaseStopTime * dt);
        brakeLog(1, hs, pos, t);
    }
    {   // ---- the slide: the speed is its own then
        slide::In q;
        q.pressed = in.slide, q.stop = in.slideStop, q.brake = in.brakeHard, q.brakeKey = in.slideIsBrake;
        q.can = riding && S.attached && !S.ballistic && !S.onWater && !g_human && !g_hands;
        q.flies = riding && S.ballistic, q.lost = !riding || S.onWater || wall::on() || attack::busy();
        q.throttle = in.brakeSoft ? 0.f : in.throttle, q.speed = hs, q.command = toldBefore, q.brakeRate = vmax / cfg.brakeStopTime;
        float v = 0;
        if (slide::tick(q, t, dt, v)) {
            S.vcmd = v;
            const float gz = pos.z - clampf(hag, 0.7f, 1.4f);
            slide::place(vec(pos.x, pos.y, gz), dx, dy, hs);
        }
    }
    if (t >= S.carryUntil) S.vcmd = std::min(S.vcmd, hs + 12.f);  // blocked or slow to start: the command doesn't run away from the ped

    // ---- look ahead
    D.obstDist = -1;
    D.obstKind = '-';
    // also from standing with the throttle on: standing at a wall, nothing looked ahead, and the run pushed into it
    // At a walker's pace in the slowed world (0.10.2) everything here is a person's size: he stopped 2.2 m short of any
    // wall, which in a shop was "an invisible wall three metres thick around me" (user, 2026-12-21).
    const bool walker = g_human && slowWorld;
    if (t - F.leanSeen > 0.3) F.leanT0 = 0;
    F.pace = 1.f;
    if (walker && cfg.obstacles && cfg.spdGhost) {
        // (0.10.3) At a walker's pace the carrier is no physical thing any more (see the ghost step in "move"): it jammed
        // between a shop's counters and shelves, climbed them, tipped over and broke them, going at ten times his
        // pace in the game's time. What is in his way is found here, at a person's size, with nine rays (three heights,
        // three abreast). (0.10.4) And he is not stopped in front of it any more ("I can't really walk": he stood
        // half a metre before every shelf, and each stop took him off the carrier): he walks along it, as in any game,
        // at the pace that is left along its face; head-on that is none. Door leaves are passed (see walkRay).
        const float fz = pos.z - clampf(S.hag0, 0.92f, 1.12f);
        const float sx = dy, sy = -dx;
        static const float heights[3] = {0.9f, 1.35f, 0.45f}, abreast[3] = {0.f, -0.24f, 0.24f};
        Hit hits[3][3];
        int ni = -1, nj = -1;
        bool door = false;
        // A door is made out before it is passed: the same thing straight ahead at knee, hip and chest height, flat to
        // 6 cm, and thin at all three (walkRay measures that). A shop's shelves are none of this; with thin things passed
        // everywhere, he took their back panels for doors and jogged on the spot in front of them (test 2026-12-21).
        // Near a door made out (1.5 m), every ray passes thin things: its second leaf, its handle side.
        bool nearDoor = F.doorT > 0 && (pos.x - F.doorAt.x) * (pos.x - F.doorAt.x) + (pos.y - F.doorAt.y) * (pos.y - F.doorAt.y) < 1.5f * 1.5f;
        if (!nearDoor) F.doorT = 0;
        if (throttle && cfg.spdDoors && (!cfg.doorsSolid || phase::active())) {
            Hit c[3];
            bool flat = true;
            for (int i = 0; i < 3 && flat; ++i) {
                const Vector3 a = vec(pos.x, pos.y, fz + heights[i]);
                c[i] = walkRay(a, vec(a.x + dx * 1.5f, a.y + dy * 1.5f, a.z), p);
                flat = c[i].hit && c[i].ent.valid() && ENTITY::IS_ENTITY_AN_OBJECT(c[i].ent) && c[i].normal.z < 0.5f && same(c[i].ent, c[0].ent) &&
                       std::fabs(c[i].dist - c[0].dist) < 0.06f;
            }
            for (int i = 0; i < 3 && flat; ++i) {
                bool thin = false;
                const Vector3 a = vec(pos.x, pos.y, fz + heights[i]);
                // ... and there is room behind it: 1.4 m free at this height, and floor at his level 1.2 m on (a glass
                // fridge has a flat thin door too: he walked into one and stood in it, test 2026-12-21)
                const Hit beyond = walkRay(a, vec(a.x + dx * (c[i].dist + 1.4f), a.y + dy * (c[i].dist + 1.4f), a.z), p, fz, &thin);
                flat = thin && !beyond.hit;
            }
            if (flat) {
                float g = 0;
                flat = groundAt(pos.x + dx * (c[0].dist + 1.2f), pos.y + dy * (c[0].dist + 1.2f), fz + 0.7f, fz - 0.6f, g) && std::fabs(g - fz) < 0.3f;
            }
            if (flat) {
                if (F.doorT <= 0) log("obstacle: a door %.1f m ahead: he walks through it", c[0].dist);
                F.doorT = t, F.doorAt = c[0].at, nearDoor = true;
            }
        }
        // Never stuck: held against a thing for a second (not the building), he goes through it, for a second and a half.
        if (!throttle || !F.blocked) F.pushT = 0;
        const bool through = cfg.spdPhase && t < F.throughUntil;
        if (throttle) {
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) {
                    const Vector3 a = vec(pos.x + sx * abreast[j], pos.y + sy * abreast[j], fz + heights[i]);
                    Hit& h = hits[i][j];
                    h = walkRay(a, vec(a.x + dx * 1.5f, a.y + dy * 1.5f, a.z), p, fz, nearDoor ? &door : nullptr, through);
                    if (h.hit && h.normal.z > 0.5f) h.hit = false;  // a surface facing up is a ramp
                    // knee height: furniture is in his way, the building's own steps are not (the ground step climbs them)
                    if (h.hit && i == 2 && !(h.ent.valid() && ENTITY::IS_ENTITY_AN_OBJECT(h.ent))) h.hit = false;
                    if (h.hit && (ni < 0 || h.dist < hits[ni][nj].dist)) ni = i, nj = j;
                }
        }
        if (ni < 0) F.blocked = false;
        if (ni >= 0) {
            const Hit& n = hits[ni][nj];
            const bool thing = n.ent.valid() && ENTITY::IS_ENTITY_AN_OBJECT(n.ent);
            D.obstDist = n.dist;
            const float contact = cfg.spdStopDist, nearD = contact + 0.45f;
            if (n.dist >= nearD) F.blocked = false;
            if (n.dist < nearD) {
                // the face's direction: from two hits at the same height (the game's normals of things are not always
                // there), else from the hit's normal
                float tx = 0, ty = 0;
                bool have = false;
                for (int j = 0; j < 3 && !have; ++j) {
                    const Hit& o = hits[ni][j];
                    if (j == nj || !o.hit || std::fabs(o.dist - n.dist) > 0.45f) continue;
                    tx = o.at.x - n.at.x, ty = o.at.y - n.at.y;
                    const float tl = std::sqrt(tx * tx + ty * ty);
                    if (tl > 0.15f) tx /= tl, ty /= tl, have = true;
                }
                if (!have) {
                    const float nl = std::sqrt(n.normal.x * n.normal.x + n.normal.y * n.normal.y);
                    if (nl > 0.5f) tx = -n.normal.y / nl, ty = n.normal.x / nl, have = true;
                }
                float along = have ? dx * tx + dy * ty : 0.f;
                if (along < 0) tx = -tx, ty = -ty, along = -along;
                const float k = clampf((nearD - n.dist) / (nearD - contact), 0.f, 1.f);  // 0 far off, 1 at it
                float bx = dx * (1.f - k) + tx * along * k, by = dy * (1.f - k) + ty * along * k;
                float bl = std::sqrt(bx * bx + by * by);
                if (bl > 0.05f && k > 0.3f) {
                    // and the way along it is looked at too (a corner)
                    const Vector3 a = vec(pos.x, pos.y, fz + 0.9f);
                    bool thinC = false;
                    const Hit c = walkRay(a, vec(a.x + bx / bl * 0.9f, a.y + by / bl * 0.9f, a.z), p, fz, nearDoor ? &thinC : nullptr);
                    if (c.hit && c.normal.z < 0.5f && c.dist < contact) bl = 0;
                }
                // standing in front of it, he goes on only when a good part of his pace is free again (at the edge between
                // the two he stood and went by turns, and the gait with him)
                if (bl > (F.blocked ? 0.35f : 0.12f)) {
                    F.blocked = false;
                    // (the way he wants to go stays his: with the run itself turned along the thing, the next tick
                    // looked along it, met the next thing and turned again, until he stood in a corner)
                    dx = bx / bl, dy = by / bl;
                    F.pace = std::min(1.f, bl);
                    D.obstKind = 'S';
                    if (t >= F.slideLog)
                        log("obstacle: %s %.1f m ahead: along it at %.0f %% of his pace (its face from %s)", thing ? "a thing" : "the building", n.dist,
                            F.pace * 100.f, have ? "the hits" : "nothing"),
                            F.slideLog = t + 2.0;
                } else {
                    if (!F.blocked || F.pushT <= 0) F.pushT = t;
                    F.blocked = true;
                    if (cfg.spdPhase && thing && t - F.pushT > cfg.spdPhaseAfter) {
                        log("obstacle: held against a thing for %.1f s: he goes through it", t - F.pushT);
                        F.throughUntil = t + 1.5, F.pushT = 0, F.blocked = false;
                    }
                    F.pace = 0;
                    S.vcmd = 0;
                    if (t >= F.thingLog) log("obstacle: %s %.1f m ahead, head-on: he stands", thing ? "a thing" : "the building", n.dist), F.thingLog = t + 2.0;
                    D.obstKind = thing ? 'O' : 'W';
                }
            }
        }
    } else if (cfg.obstacles && !(cfg.solidOn && cfg.smoothGhost && !g_human) && (hs > 3.f || (throttle && S.vcmd > (walker ? 0.3f : 1.f))) && !air) {
        const float L = walker ? std::max(1.3f, hs * 0.3f + 1.0f) : std::max(2.5f, hs * cfg.lookahead + 2.f);
        const float side = walker ? 0.22f : cfg.sideOffset;
        const float sx = dy * side, sy = -dx * side;  // to the right
        const Vector3 c0 = vec(pos.x, pos.y, pos.z + 0.1f);
        const Hit mid = probe(c0, vec(c0.x + dx * L, c0.y + dy * L, c0.z), p);
        const Hit left = probe(vec(c0.x - sx, c0.y - sy, c0.z), vec(c0.x - sx + dx * L, c0.y - sy + dy * L, c0.z), p);
        const Hit right = probe(vec(c0.x + sx, c0.y + sy, c0.z), vec(c0.x + sx + dx * L, c0.y + sy + dy * L, c0.z), p);
        // knee height: guardrails, low walls and kerbs the carrier crashed into unseen at 180 km/h (2026-12-20); a ramp
        // (a surface facing up) is not one
        const Vector3 c2 = vec(pos.x, pos.y, pos.z - S.hag0 + 0.45f);
        Hit low = probe(c2, vec(c2.x + dx * L, c2.y + dy * L, c2.z), p);
        if (low.hit && low.normal.z > 0.5f) low.hit = false;
        const Hit* n = nullptr;
        for (const Hit* h : {&mid, &left, &right, static_cast<const Hit*>(&low)})
            if (h->hit && (!n || h->dist < n->dist)) n = h;
        if (n) {
            const bool vehicle = n->ent.valid() && ENTITY::IS_ENTITY_A_VEHICLE(n->ent);
            bool wall = vehicle || n == &low;
            if (!wall) {  // tall enough to be a wall, not a step, a kerb or the start of a ramp
                const Vector3 c1 = vec(pos.x, pos.y, pos.z + 1.0f);
                const Hit high = probe(c1, vec(c1.x + dx * L, c1.y + dy * L, c1.z), p);
                wall = high.hit && high.dist < n->dist + 1.0f;
            }
            if (wall) {
                // the wall's direction: its normal when the game gives one, else from the two side probes
                float nx = n->normal.x, ny = n->normal.y;
                float nl = std::sqrt(nx * nx + ny * ny);
                bool known = nl > 0.5f && std::fabs(n->normal.z) < 0.7f;
                if (!known && left.hit && right.hit) {
                    const float tx = right.at.x - left.at.x, ty = right.at.y - left.at.y;
                    nx = ty;
                    ny = -tx;  // perpendicular; turned to face us below
                    nl = std::sqrt(nx * nx + ny * ny);
                    known = nl > 0.05f;
                }
                if (known) {
                    nx /= nl;
                    ny /= nl;
                    if (nx * dx + ny * dy > 0) {
                        nx = -nx;
                        ny = -ny;
                    }
                }
                const float into = known ? -(nx * dx + ny * dy) : 1.f;  // 0 along the wall, 1 head-on
                const float angle = std::asin(clampf(into, 0.f, 1.f)) / kDeg;
                D.obstDist = n->dist;
                // Glancing: run along it instead of into it, but only when it is close (about 0.3 s away). Sliding
                // off everything in the look-ahead (bushes and poles 20 m ahead) and taking that as the new wanted
                // direction yanked the run around (user, 2026-12-20): now the wanted direction stays the player's,
                // and the run eases back to it once past.
                const float nearDist = hs * 0.3f + (walker ? 0.5f : 1.5f);
                if (known && angle < cfg.slideAngle && n->dist < nearDist) {
                    float tx = dx - nx * (dx * nx + dy * ny), ty = dy - ny * (dx * nx + dy * ny);
                    const float tl = std::sqrt(tx * tx + ty * ty);
                    if (tl > 0.01f) {
                        tx /= tl;
                        ty /= tl;
                        if (D.obstKind != 'S') S.slides++;
                        // the closer, the more along it
                        const float k = clampf(1.f - n->dist / nearDist, 0.f, 1.f);
                        float bx = dx + (tx - dx) * k, by = dy + (ty - dy) * k;
                        const float bl = std::sqrt(bx * bx + by * by);
                        if (bl > 0.01f) {
                            bx /= bl;
                            by /= bl;
                            S.run = dirHeading(bx, by);
                            dx = bx;
                            dy = by;
                        }
                    }
                    D.obstKind = 'S';
                } else if (known && angle < cfg.slideAngle) {
                    D.obstKind = '-';  // glancing and still far: nothing to do yet
                } else {
                    // head-on (or a wall we can't place): stop in front of it
                    const float stopD = walker ? cfg.spdStopDist : cfg.stopDistance;
                    const float a = walker ? 25.f : vmax / cfg.brakeStopTime;
                    const float room = std::max(0.f, n->dist - stopD);
                    // Right at the wall and slow already: stand. (Creeping the last metre at 20-30 km/h bounced off the
                    // wall and crept in again, several times a second, for as long as the key was held: test 2026-12-20.)
                    float vlim = n->dist < stopD + (walker ? 0.1f : 1.0f) && hs < 9.f ? 0.f : std::sqrt(2.f * a * room);
                    // A thing in his way, not the building (a door, a chair): leaning on it for a moment pushes it, slowly.
                    if (walker && cfg.spdPush && vlim < 0.5f && throttle && !vehicle && n->ent.valid() && ENTITY::IS_ENTITY_AN_OBJECT(n->ent)) {
                        if (F.leanT0 == 0) {
                            F.leanT0 = t;
                            log("obstacle: a thing %.1f m ahead: leaning on it", n->dist);
                        }
                        F.leanSeen = t;
                        if (t - F.leanT0 > 0.35) vlim = cfg.spdPushKmh / 3.6f;
                    }
                    if (S.vcmd > vlim) {
                        if (S.brakeKind == 0 && hs > 5.f)
                            log("obstacle: %s %.1f m ahead at %.0f km/h, %.0f deg into it%s: braking to %.0f km/h",
                                vehicle ? "vehicle" : "wall", n->dist, hs * 3.6f, angle, known ? "" : " (no normal)", vlim * 3.6f);
                        brakeLog(3, hs, pos, t);
                        S.vcmd = vlim;
                    }
                    D.obstKind = vehicle ? 'V' : 'W';
                }
            }
        }
    }

    // ---- move
    D.pushing = D.snapping = false;
    float force = 0;
    if (g_carrierMode) {
        const bool carrying = t < S.carryUntil;
        // In the slowed world a ped moves at the world's pace by itself: there every step is on the carrier.
        if (!S.attached && (!air || carrying) && (throttle || carrying) && S.vcmd > (slowWorld ? 0.3f : kAttachSpeed) &&
            (hs > 3.f || g_testSim || carrying || slowWorld) && (carrying || slowWorld || g_testSim || anim != '-' || !cfg.solidOn) && t >= S.noAttachUntil)
            attach(pos);
        if (S.attached) {
            Vector3 cpos = ENTITY::GET_ENTITY_COORDS(S.carrier, FALSE);
            {
                const int fr = MISC::GET_FRAME_COUNT();
                S.movedHave = S.leftHave && fr == S.leftFrame + 1;
                S.cNow = cpos, S.cLeft = S.cLeftNext, S.movedFrame = fr;
                S.cLeftNext = cpos, S.leftHave = true, S.leftFrame = fr;
            }
            const Vector3 cv = cappedNow ? S.askV : steps ? vec(0, 0, 0) : speedVector(S.carrier);  // the game's own units (per second of its clock)
            const Vector3 cr = ENTITY::GET_ENTITY_ROTATION(S.carrier, 2);  // radians: pitch, roll, yaw
            S.carrierVz = cv.z;
            if (S.vcmd < (slowWorld ? 0.25f : kDetachSpeed) && !throttle && !S.ballistic) {
                // Stop the carrier, and leave it only once it really stands and has stood for a moment (see detach).
                if (S.slowSince <= 0) S.slowSince = t;
                float vzStand = g_ghostCarrier || g_phantom ? 0.f : std::min(cv.z, 0.f);
                // (0.12.0) On the water he does not stand there and then drop in: he is let down softly to where he swims.
                bool sinking = false;
                if (S.onWater && g_phantom) {
                    float w = 0;
                    if (nav::waterAt(cpos.x, cpos.y, cpos.z, w, true)) {
                        const float left = cpos.z - (w - 0.50f);  // as deep as he floats
                        sinking = left > 0.12f && t - S.slowSince < 2.5;
                        if (sinking) vzStand = clampf(-left * 3.f, -1.9f, -0.35f) * (t - S.slowSince < 0.3 ? static_cast<float>((t - S.slowSince) / 0.3) : 1.f);
                    }
                }
                pushCarrier(vec(0.f, 0.f, steps ? 0.f : vzStand));
                ENTITY::SET_ENTITY_ANGULAR_VELOCITY(S.carrier, vec(0, 0, 0));
                if (steps && sinking) S.cLeftNext = vec(cpos.x, cpos.y, cpos.z + vzStand * std::min(dt, 0.12f)), ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.carrier, S.cLeftNext, FALSE, FALSE, FALSE, 0.f);
                S.vcmd = 0;
                const float real = std::sqrt(cv.x * cv.x + cv.y * cv.y) * ts;
                // 0.10 s was too short (0.9.0, user's log): the carrier stood, and Flash still ran off at 11 to 45 km/h by
                // his own animation and was set back 3 to 7 times a stop. On the standing carrier the animation can
                // come to rest without moving him: 0.45 s.
                if (!sinking && ((real < 1.0f && t - S.slowSince > 0.45) || t - S.slowSince > 0.9)) {
                    if (S.onWater) log("water: he stopped on the water and sank in softly over %.1f s, after %.0f m on it", t - S.slowSince, S.waterDist);
                    detach(S.onWater ? "water" : "slow", dx, dy);
                    if (S.onWater) S.onWater = S.waterOk = S.calmHave = false, S.sink = 0;
                    S.groundSpeed = 0;  // nothing of the run is carried on (the air code below would keep it up)
                }
            } else if ((S.onWater && S.sink >= 1.f) || (!S.waterOk && ENTITY::IS_ENTITY_IN_WATER(walker && g_ghostCarrier ? Entity(p) : Entity(S.carrier)) && !(cfg.solidOn && shallow(cpos)))) {
                if (S.onWater) log("water: too slow (%.0f km/h): sunk in after %.1f s and %.0f m on the water, he swims", S.vcmd * 3.6f, t - S.waterSince, S.waterDist);
                S.onWater = S.waterOk = S.calmHave = false;
                S.sink = 0;
                detach("water", dx, dy);
                S.noAttachUntil = t + 1.0;
            } else if (walker && g_ghostCarrier) {
                // ---- the ghost step (0.10.3): the carrier has no collision and stands frozen; every tick it is set one
                // step on, onto the ground found there. Nothing in a room can jam it, tip it or be broken by it.
                S.slowSince = 0;
                const float hh = clampf(S.hag0, 0.92f, 1.12f);
                const float feetZ = cpos.z + S.lift - hh;
                const float vGhost = S.vcmd * F.pace;
                const float step = std::min(vGhost * dt, 0.6f);
                float nx = cpos.x + dx * step, ny = cpos.y + dy * step;
                // a shoulder's room to the sides
                for (int side = -1; side <= 1; side += 2) {
                    const float lx = -dy * side, ly = dx * side;
                    const Hit sd = walkRay(vec(nx, ny, feetZ + 0.9f), vec(nx + lx * 0.3f, ny + ly * 0.3f, feetZ + 0.9f), p);
                    if (sd.hit && sd.normal.z < 0.5f && !(F.doorT > 0) && !(t < F.throughUntil) && !(sd.ent.valid() && ENTITY::IS_ENTITY_AN_OBJECT(sd.ent) && sd.dist < 0.05f)) nx -= lx * std::min(0.3f - sd.dist, step + 0.01f), ny -= ly * std::min(0.3f - sd.dist, step + 0.01f);
                }
                // the ground at a place: someone standing there is no hole in it
                const auto groundHere = [&](float x, float y, float& gz) {
                    // going through a thing, its top is no ground to climb onto (he got onto a crate that way, and
                    // the counter behind it was "0.6 m up": test 2026-12-21)
                    const Hit h = t < F.throughUntil ? walkRay(vec(x, y, feetZ + 0.7f), vec(x, y, feetZ - 1.3f), p, -1e9f, nullptr, true)
                                                     : probe(vec(x, y, feetZ + 0.7f), vec(x, y, feetZ - 1.3f), p);
                    if (h.hit) gz = h.at.z;
                    else if (h.person) gz = feetZ;
                    return h.hit || h.person;
                };
                float g = 0;
                bool ok = groundHere(nx, ny, g);
                if (ok && g > feetZ + 0.5f) {  // too high to step onto: he stays
                    if (t >= F.ghostLog) log("ghost: the ground a step ahead is %.2f m up: he stays", g - feetZ), F.ghostLog = t + 2.0;
                    nx = cpos.x, ny = cpos.y;
                    S.vcmd = 0;
                    ok = groundHere(nx, ny, g);
                    if (ok && g > feetZ + 0.5f) g = feetZ;
                }
                if (!ok) {
                    // nothing to stand on within 1.3 m: off the carrier, and the game lets him fall
                    detach("drop", dx, dy);
                    S.noAttachUntil = t + 0.6;
                } else {
                    const float wantZ = g + hh - S.lift;
                    // turned first: setting a rotation stops the carrier, so its speed comes after (as on the physical one)
                    const float face = dirHeading(dx, dy);  // along a thing in his way he looks where he goes
                    if (std::fabs(wrap180(cr.z / kDeg - face)) > 2.0f || std::fabs(cr.x) > 0.01f || std::fabs(cr.y) > 0.01f)
                        ENTITY::SET_ENTITY_ROTATION(S.carrier, vec(0.f, 0.f, face * kDeg), 2, TRUE);
                    if (cfg.spdGhostVel) {
                        // (0.10.4) The carrier is moved by its speed, not set from place to place: on a carrier that
                        // stands, the game let the jog fall back to a walk (user's round 2026-12-21: 21 of 38 s in the
                        // walk while jogging; on the physical carrier of 0.10.2 it was 13 of 225). Without collision
                        // the game still moves it by its speed (measured: set along AND told its speed, he was three
                        // times too fast, and it fell). So the speed is all it gets: along the way, and up or down to
                        // the height it belongs at.
                        const float idt = 1.f / std::max(dt, 0.004f);
                        const float vx = clampf((nx - cpos.x) * idt, -12.f, 12.f), vy = clampf((ny - cpos.y) * idt, -12.f, 12.f);
                        const float vz = clampf((wantZ - cpos.z) * 10.f, -5.f, 5.f);
                        pushCarrier(vec(vx * inv, vy * inv, vz * inv));
                        ENTITY::SET_ENTITY_ANGULAR_VELOCITY(S.carrier, vec(0, 0, 0));
                    } else {
                        const float z = cpos.z + (wantZ - cpos.z) * std::min(1.f, dt * 14.f);
                        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.carrier, vec(nx, ny, z), FALSE, FALSE, FALSE, 0.f);
                    }
                    if (std::fabs(S.lift - S.liftSet) > 0.03f || S.relPSet != 0.f || S.relRSet != 0.f) setLift(S.lift);
                    S.leanP = S.leanR = 0;
                    D.slope = 0, D.ballistic = false, D.height = S.lift, D.dropAhead = false;
                    D.leanP = D.leanR = 0;
                    S.groundSpeed = S.vcmd;
                    D.pushing = true;
                }
            } else {
                S.slowSince = 0;
                const float v = S.vcmd;
                // ---- the ground under the carrier and on the next metres of the way (Phase 2). The carrier's velocity
                // is ours to set, also up and down: so it is set along the ground's shape, and the run sticks to
                // slopes, crests and dips instead of flying off them. It leaves the ground only where the ground falls
                // away by more than drop_height at once, or on a jump: then it flies as the physics has it (speed kept).
                float g0 = 0;
                const float deep = cfg.dropHeight + 2.5f;
                const float levelNow = S.refHave ? S.refS : cpos.z - g_carHeight;
                const float topNow = std::max(cpos.z, S.havePrev && std::fabs(S.prevAt.z - cpos.z) < 12.f ? S.prevAt.z : cpos.z) + 1.0f;  // (a fast fall is no way past the ground)
                if (g_phantom) calmWater(cpos, levelNow, dx, dy, v, dt);
                bool h0 = g_phantom ? groundPhantom(cpos.x, cpos.y, topNow, cpos.z - deep - 30.f, levelNow, 0.3f, g0)
                                    : groundAt(cpos.x, cpos.y, cpos.z + 1.0f, cpos.z - deep - 30.f, g0);
                // (0.12.0) At 500 km/h a step is 4 to 5 m: up a hill of 25 % the ground is then over the ray's start already,
                // and he ran on under it, out of the world (test 2026-12-22, "through the ground"). So a ray from higher up as
                // well, as high as a hill can have risen over the way since the last tick; and he is lifted onto it at once.
                // (In the air too: hopping over a hedge at the foot of a slope he flew into the hill, whose faces are no walls to
                // the look ahead, and on inside it, out of the world: endurance run 2026-12-22 08:13:03.)
                if (g_phantom && cfg.solidOn && S.havePrev) {
                    const float gone = std::sqrt((cpos.x - S.prevAt.x) * (cpos.x - S.prevAt.x) + (cpos.y - S.prevAt.y) * (cpos.y - S.prevAt.y));
                    if (gone > 0.8f && gone < 60.f && (!h0 || cpos.z - g0 > g_carHeight + 0.5f || g0 > cpos.z)) {
                        float gu = 0, nz = 1;
                        if (collide::ground(cpos.x, cpos.y, S.prevAt.z + 1.0f + gone * 1.1f, cpos.z - 1.0f, S.refPrev, 0.5f + gone * 0.5f, p, gu, &nz) && std::fabs(nz) > 0.55f && gu > cpos.z - g_carHeight && (!h0 || gu > g0) &&
                            hillBetween(gone, gu))
                            g0 = gu, h0 = true, g_hitWater = false;
                    }
                    if (h0 && g0 + g_carHeight - cpos.z > 0.5f) {
                        cpos.z = g0 + g_carHeight;
                        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.carrier, cpos, FALSE, FALSE, FALSE, 0.f);
                        S.refS = g0, S.refHave = true;
                        if (S.ballistic) S.flyVz = std::min(S.flyVz, 0.f);  // the hill has come up to him: he lands on it
                    }
                }
                {   // ---- on the water (Phase 3): fast enough it carries; too slow he sinks in over sink_time and is let go
                    const bool wasOn = S.onWater;
                    const bool waterNow = g_phantom && h0 && g_hitWater && cpos.z - g0 < g_carHeight + 1.0f;
                    // Let go of the throttle over deep water, the game has him swim in the same frame (no ground under him;
                    // test 2026-12-21, a kilometre out at 310 km/h). He is not dropped for that: the carrier slows as on
                    // land and sinks in meanwhile, and lets him go when it stands or is sunk.
                    // With the throttle back he runs again (the game ends the swim), and the carrier comes back up.
                    // (0.12.0) With the throttle held he is not let down for it: that dipped him in at full speed.
                    const bool swimming = waterNow && PED::IS_PED_SWIMMING(p) != FALSE;
                    if (swimming) S.swimFlags++;
                    const bool swims = swimming && (!throttle || v * 3.6f < cfg.waterMinKmh);
                    if (swims != S.swimSink) {
                        S.swimSink = swims;
                        static double lastSaid = 0;  // it can flip a few times a second at the limit: said once a second
                        if (waterNow && swims && t - lastSaid > 1.0) {
                            lastSaid = t;
                            log("water: the game has him swim at %.0f km/h: sinking in until he runs again", v * 3.6f);
                        }
                    }
                    const bool fast = v * 3.6f >= cfg.waterMinKmh && !S.swimSink;
                    if (waterNow) {
                        S.sink = fast ? std::max(0.f, S.sink - dt / 0.35f) : std::min(1.f, S.sink + dt / cfg.waterSinkTime);
                        S.waterZ = g0 + S.sink * kSinkDepth - cfg.waterLift - (S.calmHave ? S.calm * (S.calmOff - S.calmMean) : 0.f);  // the surface itself
                        S.waterDist += v * dt;
                        if (!wasOn) {
                            S.waterSince = t, S.waterDist = 0, S.swimFlags = 0;
                            log("water: on the water at %.0f km/h (surface %.2f)", v * 3.6f, S.waterZ);
                        }
                    } else {
                        if (wasOn && !S.ballistic) log("water: back on land after %.1f s and %.0f m on the water (the game had him swim in %d ticks)", t - S.waterSince, S.waterDist, S.swimFlags);
                        if (!S.ballistic) S.sink = 0;
                    }
                    if (!S.ballistic || waterNow) S.onWater = waterNow;
                    S.waterOk = cfg.waterOn && g_phantom && (fast || (S.onWater && S.sink < 1.f));
                }
                const float ref = h0 && cpos.z - g0 < deep ? g0 : cpos.z - g_carHeight;  // the ground height the way is measured from
                const float hgt = h0 ? cpos.z - g0 : 99.f;                               // the origin above the ground
                const bool phantom = g_phantom;
                float slope = 0.f;
                bool dropAhead = false;
                if (cfg.groundFollow) {
                    const float d1 = std::max(1.2f, v * 0.05f);
                    float prev = ref, gEnd = ref, sEnd = 0.f;
                    for (int i = 1; i <= 3; i++) {
                        const float sI = d1 * i / 3.f;
                        float g = 0;
                        const float riseMax = cfg.solidOn && g_phantom ? std::max(0.7f, 1.1f * d1 / 3.f) : 0.7f;
                        const bool gi = g_phantom ? groundPhantom(cpos.x + dx * sI, cpos.y + dy * sI, prev + std::max(1.6f, riseMax + 0.9f), prev - deep, prev, std::max(0.3f, 0.5f * d1 / 3.f), g)
                                                  : groundAt(cpos.x + dx * sI, cpos.y + dy * sI, prev + 1.6f, prev - deep, g);
                        if (!gi || prev - g > cfg.dropHeight) {
                            dropAhead = true;  // a real drop: level to its edge, then fly
                            break;
                        }
                        // (0.16.0) steeper than any hill: the edge of a quay or a terrace. The ground is level up to it (counted as a slope, he
                        // sank 35 cm into the quay on the last five metres)
                        if (g_phantom && cfg.solidOn && prev - g > std::max(0.55f, 1.15f * d1 / 3.f)) break;
                        if (g - prev > riseMax) break;  // a wall or a high step: not ground to climb (the look-ahead brakes)
                        gEnd = g;
                        sEnd = sI;
                        prev = g;
                    }
                    if (sEnd > 0.f) slope = clampf((gEnd - ref) / sEnd, -1.2f, 1.0f);
                }
                if (phantom && cfg.smoothSnap > 0.005f) {
                    // the slope too: the height's rate changes over a few frames, not within one
                    if (S.ballistic || !S.refHave) S.slopeS = slope;
                    S.slopeS += (slope - S.slopeS) * (1.f - std::exp(-dt / cfg.smoothSnap));
                    slope = S.slopeS;
                }
                // ---- (0.12.0) is it a hill or an edge? A hill's ground falls no faster than about 35 degrees over the way gone
                // since the last tick (with sparse ticks that is up to 20 m), and lies on a line with the ground between; there
                // he stays on it. Past an edge he falls. With no ground at all under him the map is not there yet: he is held at
                // his height and slowed, the game is asked for it, and after a while he goes back to the last safe place.
                bool glue = false, noGround = false;
                if (phantom && cfg.solidOn) {
                    const float gone = S.havePrev ? std::sqrt((cpos.x - S.prevAt.x) * (cpos.x - S.prevAt.x) + (cpos.y - S.prevAt.y) * (cpos.y - S.prevAt.y)) : 0.f;
                    if (h0 && S.havePrev && gone < 60.f && !S.ballistic) {
                        const float fall = S.refPrev - g0;
                        if (fall < gone * 0.7f + 0.6f) {
                            float gm = 0;
                            glue = fall < cfg.dropHeight || (groundSolid((cpos.x + S.prevAt.x) * 0.5f, (cpos.y + S.prevAt.y) * 0.5f, S.refPrev + 2.f, g0 - 3.f, S.refPrev, 0.5f, gm) &&
                                                             std::fabs(gm - (S.refPrev + g0) * 0.5f) < fall * 0.3f + 0.4f);
                            if (glue && fall > gone * 0.6f + 0.45f && S.refHave) S.edgeT = t;  // (0.16.0) over an edge, not down a hill
                        }
                    }
                    if (!h0) {
                        float deepG = 0;
                        noGround = !groundPhantom(cpos.x, cpos.y, cpos.z + 1.0f, cpos.z - 600.f, levelNow, 0.3f, deepG) && !(S.waterOk && g_hitWater);
                        float w = 0;
                        // off a high roof: the map down there may not be loaded yet. He falls, and only the last metres wait for it.
                        float street = 0;
                        // (0.17.0) Known from the wall he came up, or from the game's coarse height map, which needs nothing loaded: with
                        // its highest point there well below him, no unloaded bridge or roof can be under his feet.
                        bool falls = noGround && wall::street(street) && cpos.z > street + 14.f;
                        if (noGround && !falls) {
                            const float lo = PATHFIND::GET_APPROX_FLOOR_FOR_POINT(cpos.x, cpos.y), hi = PATHFIND::GET_APPROX_HEIGHT_FOR_POINT(cpos.x, cpos.y);
                            if (hi > lo && lo > -50.f && cpos.z > lo + 14.f && cpos.z > hi + 4.f) falls = true, street = lo;
                        }
                        if (falls) {
                            noGround = false;
                            STREAMING::REQUEST_COLLISION_AT_COORD(vec(cpos.x, cpos.y, street));
                        }
                        if (noGround && nav::waterAt(cpos.x, cpos.y, cpos.z, w, false) && w < cpos.z + 1.f) noGround = false;
                    }
                    if (noGround) {
                        if (S.noGroundT == 0) {
                            S.noGroundT = t;
                            log("ground: nothing at all under him at %.0f %.0f %.1f (%.0f km/h): held at this height, braking, the map asked for", cpos.x, cpos.y, cpos.z, v * 3.6f);
                        }
                        S.vcmd = std::max(0.f, S.vcmd - vmax * 1.2f * dt);
                        STREAMING::REQUEST_COLLISION_AT_COORD(vec(cpos.x, cpos.y, cpos.z));
                        if (t - S.noGroundT > 1.5 && backToSafe("no ground came")) return;
                    } else S.noGroundT = 0;
                    // The way ahead: the game is asked for its ground, and with none there yet he slows down before he gets to it
                    if (cfg.preload && v > 25.f && !noGround) {
                        if (t - S.preT > 0.12) {
                            S.preT = t;
                            for (float s1 : {0.5f, 1.1f}) STREAMING::REQUEST_COLLISION_AT_COORD(vec(cpos.x + dx * v * s1, cpos.y + dy * v * s1, cpos.z + slope * v * s1));
                            const float ax = cpos.x + dx * v * 0.45f, ay = cpos.y + dy * v * 0.45f, az = cpos.z + slope * v * 0.45f;
                            float ga = 0, w = 0;
                            const bool keepW = g_hitWater, keepG = g_solidGuess;  // these belong to the place under him
                            const bool there = groundPhantom(ax, ay, az + 40.f, az - 400.f, az, 0.3f, ga) || nav::waterAt(ax, ay, az, w, false);
                            g_hitWater = keepW, g_solidGuess = keepG;
                            S.thin = there ? 0 : S.thin + 1;
                            if (S.thin == 2) {
                                S.thins++;
                                log("ground: none yet %.0f m ahead at %.0f km/h (%.0f %.0f %.1f): slower until the map is there", v * 0.45f, v * 3.6f, ax, ay, az);
                            }
                        }
                        if (S.thin >= 2) S.vcmd = std::max(std::min(S.vcmd, 25.f), S.vcmd - vmax * 0.9f * dt);
                    } else S.thin = 0;
                    if (h0) S.refPrev = g0;
                    if (h0 && !S.ballistic) wall::stands(vec(cpos.x, cpos.y, g0), t);
                    S.prevAt = cpos, S.havePrev = true;
                    S.faceRun = S.run;
                } else S.faceRun = S.run;
                // ---- in the air on the carrier: a jump, or past a drop's edge
                const bool jumpEdge = in.jump && !S.jumpHeld;
                float vzJump = -1.f;
                // ---- (0.12.0) over a hedge: up in time to clear it, at the pull that brings him down again
                if (phantom && cfg.solidOn && cfg.hopHedges && !S.ballistic && !walker && v > 8.f && !S.onWater && !noGround && !jumpEdge && t - S.landT > 0.05) {
                    collide::Hedge H{};
                    const float tMax = std::sqrt(2.f * 4.6f / cfg.fallGravity) / std::max(ts, 0.05f);
                    if (collide::hedge(vec(cpos.x, cpos.y, cpos.z - g_carHeight), dx, dy, slope, v * (tMax + 0.05f) + 3.f, p, H)) {
                        const float half = H.thick * 0.5f, tEdge = (half + 0.4f) / v * ts;
                        const float rise = H.height + 0.25f + 0.5f * cfg.fallGravity * tEdge * tEdge;
                        const float v0 = std::sqrt(2.f * cfg.fallGravity * rise);
                        if (H.dist + half <= v * (v0 / cfg.fallGravity) / std::max(ts, 0.05f) + v * dt * 0.5f) {
                            S.ballistic = S.hop = true;
                            S.jumped = false;
                            S.flyT = t;
                            S.flyZ = S.flyPeak = cpos.z;
                            S.flyVz = std::min(v0, 16.f);
                            S.hops++;
                            log("hop: over a hedge %.1f m high, %.1f m thick, %.1f m ahead at %.0f km/h", H.height, H.thick, H.dist, v * 3.6f);
                        }
                    }
                }
                // ---- the edge of a roof: over it and down the wall
                if (dropAhead && phantom && !S.ballistic && throttle && !walker && !steps && !S.onWater && !noGround && !jumpEdge && cfg.wallOn && cfg.wallDown && !g_comeDown &&
                    wall::over(vec(cpos.x, cpos.y, S.refHave ? S.refS : cpos.z - g_carHeight), dx, dy, v, p, S.carrier, dt, t))
                    wallBegins(dx, dy);
                else if (S.ballistic && (S.wallHop || !S.jumped) && t - S.flyT < 1.2 && phantom && throttle && !walker && !steps && !S.onWater && !g_comeDown &&
                         wall::overAir(vec(cpos.x, cpos.y, cpos.z - g_carHeight), dx, dy, v, p, S.carrier, dt, t))
                    wallBegins(dx, dy);
                if (!S.ballistic && h0 && !dropAhead) wall::grounded();
                const bool hopping = S.ballistic && S.flyT == t;
                if (hopping) {
                } else if (!S.ballistic) {
                    if (cfg.jump && jumpEdge && hgt < g_carHeight + 0.6f && t - S.landT > 0.25) {
                        S.ballistic = true, S.hop = S.wallHop = false;
                        S.jumped = true;
                        S.flyT = t;
                        S.flyZ = S.flyPeak = cpos.z;
                        vzJump = cfg.jumpSpeed + (cfg.solidOn ? clampf(v * inv * slope, 0.f, 3.f) : std::max(0.f, v * inv * slope));  // the game's units: the arc keeps its shape
                        S.jumps++;
                    } else if (hgt > cfg.dropHeight + g_carHeight && !(phantom && cfg.solidOn && (glue || noGround))) {
                        S.ballistic = true, S.hop = false;
                        S.jumped = false;
                        S.flyT = t;
                        S.flyZ = S.flyPeak = cpos.z;
                        S.flyVz = std::min(cv.z, 0.f);
                    }
                    if (vzJump > 0.f) S.flyVz = vzJump;
                } else {
                    S.flyPeak = std::max(S.flyPeak, cpos.z);
                    if (S.overZ > -1e8f) {
                        const bool over = cpos.z - g_carHeight > S.overZ, down = S.flyVz < 0.f;
                        if (!S.wallHop) S.overZ = -1e9f;
                        else if (over || down) S.vcmd = std::max(S.vcmd, S.overV), S.overZ = -1e9f;
                        else S.vcmd = std::min(S.vcmd, 0.6f);
                    }
                    // the phantom falls by our own count (nothing stops it at the ground: it lands a step early instead)
                    // (0.12.0) Falling is faster than in life: at 500 km/h a 2 m drop at 9.81 m/s2 is 90 m of running in the air.
                    if (phantom) S.flyVz = std::max(S.flyVz - (cfg.solidOn && (!S.jumped || S.wallHop || S.flyVz < 0.f) ? cfg.fallGravity : 9.81f) * dt * ts, -70.f);
                    if (phantom && cfg.solidOn && noGround) S.flyVz = 0.f;
                    const float fallStep = phantom ? std::max(0.f, -S.flyVz) * dt * ts * 1.3f : 0.f;
                    if (t - S.flyT > 0.15 && hgt < g_carHeight + 0.35f + fallStep && (phantom ? S.flyVz : cv.z) < 1.0f) {
                        S.ballistic = false;
                        S.landT = t;
                        S.airTotal += static_cast<float>(t - S.flyT);
                        log("air: %s, %.2f s at %.0f km/h, %.1f m up, landed %.1f m %s", S.jumped ? "jump" : "drop", t - S.flyT, v * 3.6f,
                            S.flyPeak - S.flyZ, std::fabs(cpos.z - S.flyZ), cpos.z < S.flyZ ? "lower" : "higher");
                    }
                }
                // ---- upright, facing the run, pitched as the ground is (turn first: setting the rotation of a physical
                // entity stops it, so the velocity comes after). At 150-200 km/h the quad bounced and tipped up to 30
                // degrees between our ticks (test 2026-12-20): no roll, no spin.
                const float wantPitch = S.ballistic || !cfg.groundFollow ? clampf(cr.x, -15.f * kDeg, 15.f * kDeg) : std::atan(clampf(slope, -0.6f, 0.6f));
                // with sparse ticks its wheels have long pitched it to the ground themselves: only a clear tilt is set
                const float pitchTol = (prof::dense() ? 3.f : 7.f) * kDeg, rollTol = (prof::dense() ? 2.f : 4.f) * kDeg;
                const bool tipped = std::fabs(cr.y) > rollTol || std::fabs(cr.x - wantPitch) > pitchTol;
                if (tipped) S.uprights++;
                if (tipped) {
                    ENTITY::SET_ENTITY_ROTATION(S.carrier, vec(wantPitch, 0.f, S.faceRun * kDeg), 2, TRUE);
                    if (std::fabs(cr.y) > 8.f * kDeg && t - S.lastTipLog > 1.0) {
                        S.lastTipLog = t;
                        log("carrier: tipped (pitch %.0f, roll %.0f deg): set upright", cr.x / kDeg, cr.y / kDeg);
                    }
                } else if (std::fabs(wrap180(cr.z / kDeg - S.faceRun)) > 0.5f) {
                    ENTITY::SET_ENTITY_HEADING(S.carrier, S.faceRun * kDeg);
                }
                ENTITY::SET_ENTITY_ANGULAR_VELOCITY(S.carrier, vec(0, 0, 0));
                // ---- the phantom: the ground's height eased (a kerb is a short ramp), room to a wall beside him, and never
                // into what stands in his way (the physical carrier was stopped by the game; this one only by us)
                float refUse = ref, vRun = v, sideX = 0.f, sideY = 0.f;
                if (phantom) {
                    if (!S.ballistic && h0) {
                        // (0.16.0) Off an edge he comes down within a sixth of a second; two metres in one picture was a jump of the picture.
                        const bool down = S.refHave && t - S.edgeT < 0.5 && S.refS - ref > 0.30f && S.refS - ref < 5.f;
                        if (down) S.refS = std::max(ref, S.refS + clampf(v * slope * dt, -1.f, 0.f) - (5.f + 60.f * static_cast<float>(t - S.edgeT)) * dt);
                        else if (!S.refHave || std::fabs(ref - S.refS) > 1.0f || cfg.smoothSnap < 0.005f) S.refS = ref, S.refHave = true;
                        else {
                            S.refS += clampf(v * slope * dt, -1.f, 1.f);  // with the slope ahead: no lag on a hill
                            S.refS += (ref - S.refS) * (1.f - std::exp(-dt / cfg.smoothSnap));
                            S.refS = clampf(S.refS, ref - 0.35f, ref + 0.35f);
                        }
                        refUse = S.refS;
                    } else S.refHave = false;
                    if (cfg.solidOn && cfg.obstacles) solidWay(p, cpos, S.ballistic ? cpos.z - g_carHeight : S.refHave ? S.refS : cpos.z - g_carHeight, slope, dt, t, hs, pos, vmax, throttle, dx, dy, v, vRun, sideX, sideY);
                    else {
                    const float fz = (h0 ? g0 : cpos.z - g_carHeight);
                    const float reach = v * dt * 1.6f + 1.4f;
                    float nearest = 1e9f;
                    char what = '-';
                    static const float hts[2] = {0.6f, 1.3f};
                    for (int i = 0; i < 2; i++) {
                        const Vector3 a = vec(cpos.x, cpos.y, fz + hts[i]);
                        Hit h = probe(a, vec(a.x + dx * reach, a.y + dy * reach, a.z + slope * reach), p);
                        if (!h.hit || h.normal.z > 0.5f) continue;
                        if (h.normal.x * h.normal.x + h.normal.y * h.normal.y < 0.25f) {
                            // no direction given for this face (the game often has none): is it the ground coming up?
                            // A second ray a hand higher: on a wall it ends as far away as this one, on a ramp further
                            // (0.14 m further is a face 60 degrees steep). The floor behind a wall says nothing: inside
                            // a building it is as high as outside.
                            const Vector3 a2 = vec(a.x, a.y, a.z + 0.25f);
                            const Hit h2 = probe(a2, vec(a2.x + dx * reach, a2.y + dy * reach, a2.z + slope * reach), p);
                            if (!h2.hit || h2.dist > h.dist + 0.14f) continue;
                        }
                        const bool veh = h.ent.valid() && ENTITY::IS_ENTITY_A_VEHICLE(h.ent);
                        const bool thing = h.ent.valid() && !veh && ENTITY::IS_ENTITY_AN_OBJECT(h.ent);
                        if (thing && cfg.smoothThin) {
                            // thin is measured: a ray back from 0.6 m behind its front meets it again within 0.5 m of that front
                            const Vector3 b = vec(h.at.x + dx * 0.6f, h.at.y + dy * 0.6f, h.at.z);
                            const Hit back = probe(b, vec(h.at.x - dx * 0.1f, h.at.y - dy * 0.1f, h.at.z), p);
                            if (back.hit && back.ent.valid() && same(back.ent, h.ent) && back.dist > 0.1f) {
                                S.passed++;
                                continue;
                            }
                        }
                        if (h.dist < nearest) nearest = h.dist, what = veh ? 'V' : thing ? 'O' : 'W';
                    }
                    if (nearest < 1e8f) {
                        const float room = std::max(0.f, nearest - 0.8f);
                        if (v * dt > room) {
                            vRun = room / std::max(dt, 0.004f);
                            if (S.vcmd > vRun + 2.f) {
                                if (t >= S.guardLog) log("phantom: %s %.1f m ahead at %.0f km/h, unseen by the look-ahead: stopped in front of it (at %.1f %.1f %.1f)",
                                                         what == 'V' ? "a vehicle" : what == 'O' ? "a thing" : "a wall", nearest, v * 3.6f,
                                                         cpos.x + dx * nearest, cpos.y + dy * nearest, fz),
                                                     S.guardLog = t + 1.0;
                                S.guards++;
                                brakeLog(3, hs, pos, t);
                                S.vcmd = vRun;
                            }
                            if (D.obstDist < 0 || nearest < D.obstDist) D.obstDist = nearest, D.obstKind = what;
                        }
                    }
                    if (cfg.smoothSide > 0.05f && v > 2.f) {  // a wall beside him: eased away from it
                        for (int sgn = -1; sgn <= 1; sgn += 2) {
                            const float lx = dy * sgn, ly = -dx * sgn;
                            const Vector3 a = vec(cpos.x, cpos.y, fz + 1.0f);
                            const Hit h = probe(a, vec(a.x + lx * cfg.smoothSide, a.y + ly * cfg.smoothSide, a.z), p);
                            if (!h.hit || h.normal.z > 0.5f) continue;
                            if (h.ent.valid() && !ENTITY::IS_ENTITY_A_VEHICLE(h.ent) && ENTITY::IS_ENTITY_AN_OBJECT(h.ent) && cfg.smoothThin) continue;
                            const float push = clampf((cfg.smoothSide - h.dist) * 8.f, 0.f, 3.f);
                            sideX -= lx * push, sideY -= ly * push;
                        }
                    }
                    }
                }
                float vz;
                if (S.ballistic) {
                    vz = phantom ? S.flyVz : vzJump > 0.f ? vzJump : cv.z;  // the physics' own fall, or ours
                    if (phantom && cfg.solidOn && h0 && vz < 0.f) vz = std::max(vz, -std::max(0.f, hgt - g_carHeight + 0.05f) / std::max(dt, 0.008f) * inv);  // not past the ground
                    // (0.15.0) nor through a ceiling: in a closed kiosk his jump ended on the roof (mixed run, 2026-12-23)
                    if (phantom && cfg.solidOn && cfg.obstacles && vz > 0.f) {
                        const float from = 1.0f, head = 1.90f, stepUp = vz * dt * ts * 1.4f, feet = cpos.z - g_carHeight;
                        for (int i = 0; i < 2; i++) {
                            const float fw = i ? std::min(0.35f, v * dt) : 0.f;
                            const Vector3 c0 = vec(cpos.x + dx * fw, cpos.y + dy * fw, feet + from);
                            const Hit c = probe(c0, vec(c0.x, c0.y, feet + head + stepUp), p);
                            if (!c.hit || (c.ent.valid() && collide::kindOf(c.ent, c.at) != collide::Wall)) continue;
                            const float room = std::max(0.f, c.dist + from - head);
                            if (S.flyVz > 0.f) log("air: a ceiling %.2f m over his feet: the jump ends there", c.dist + from);
                            vz = std::min(vz, room / std::max(dt * ts, 0.004f)), S.flyVz = std::min(S.flyVz, 0.f);
                        }
                    }
                } else if (cfg.groundFollow) {
                    vz = clampf(v * slope + clampf((refUse + g_carHeight - cpos.z) * cfg.groundGain, phantom && cfg.solidOn ? -25.f - v * 0.6f : -25.f, phantom && cfg.solidOn ? 6.f + v * 0.3f : 6.f), -110.f, 90.f) * inv;
                    // (0.16.0) Down only as far as the ground goes where he will be: on a quay the slope ahead already counts the drop to
                    // the water, and in a frame of 64 ms he was 1.4 m deep in the quay (harbour town, 2026-12-23 21:53:17).
                    float gn = 0;
                    const float ahead = vRun * dt * 1.2f, feet = cpos.z - g_carHeight;
                    if (phantom && cfg.solidOn && vz < -1.f && collide::ground(cpos.x + dx * ahead, cpos.y + dy * ahead, feet + 1.0f, feet - 8.f, 1e9f, 0, p, gn))
                        vz = std::max(vz, -(std::max(0.f, feet - gn) + 0.10f) / std::max(dt, 0.008f) * inv);
                } else if (phantom) {
                    vz = clampf((refUse + g_carHeight - cpos.z) * cfg.groundGain, -25.f, 6.f) * inv;
                } else {
                    vz = std::min(cv.z, 0.5f);
                    if (hgt > g_carHeight + 0.25f && hgt < 3.f) vz = std::min(vz, -4.f);
                }
                // ---- even steps: the game moved it by its speed times this frame's time, and those
                // times vary by a tenth from frame to frame (measured at 490 km/h: steps of 3.8 to 5.7 m). So it is set to
                // where the average frame time would have brought it: every picture then shows the same step.
                if (phantom && !S.capped && !steps && cfg.smoothEven && prof::dense() && !slowWorld && !S.ballistic) {
                    const float ft = MISC::GET_FRAME_TIME();
                    if (ft > 0.002f && ft < 0.2f) {
                        if (!S.evenHave) S.evenDt = ft;
                        else {
                            S.evenDt += (ft - S.evenDt) * 0.1f;
                            const float k = clampf(S.evenDt - ft, -0.35f * S.evenDt, 0.35f * S.evenDt);
                            const float sx2 = S.evenVx * k, sy2 = S.evenVy * k;
                            if (sx2 * sx2 + sy2 * sy2 > 0.0004f) {
                                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.carrier, vec(cpos.x + sx2, cpos.y + sy2, cpos.z), FALSE, FALSE, FALSE, 0.f);
                                S.cLeftNext = vec(cpos.x + sx2, cpos.y + sy2, cpos.z);
                                S.evens++;
                            }
                        }
                        S.evenHave = true;
                    }
                } else S.evenHave = false;
                S.evenVx = (dx * vRun + sideX) * inv, S.evenVy = (dy * vRun + sideY) * inv;
                S.askV = vec((dx * vRun + sideX) * inv, (dy * vRun + sideY) * inv, vz), S.askHave = true;
                if (S.capped) {  // (the step first: setting the place takes its speed away)
                    const float as = std::sqrt(S.askV.x * S.askV.x + S.askV.y * S.askV.y);
                    if (as > 5.f) {
                        const float k = (1.f - 5.f / as) * std::min(dt, 0.12f) * ts;
                        S.cLeftNext = vec(cpos.x + S.askV.x * k, cpos.y + S.askV.y * k, cpos.z);
                        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.carrier, S.cLeftNext, FALSE, FALSE, FALSE, 0.f);
                        S.setFrom = cpos, S.setTo = S.cLeftNext, S.setFrame = MISC::GET_FRAME_COUNT();
                    }
                }
                if (steps) {
                    // even steps, as above; a little speed of its own keeps his legs in the sprint (what it adds is taken off again)
                    const float d0 = std::min(dt, 0.12f);
                    if (!S.stepHave) S.stepDt = d0, S.stepHave = true;
                    S.stepDt += (d0 - S.stepDt) * 0.2f;
                    const float ds = clampf(S.stepDt, d0 * 0.75f, d0 * 1.3f), as = std::sqrt(S.askV.x * S.askV.x + S.askV.y * S.askV.y);
                    const float own = std::min(as, 7.f), k = as > 0.01f ? (as - own * g_ts) / as * ds : 0.f;
                    S.cLeftNext = vec(cpos.x + S.askV.x * k, cpos.y + S.askV.y * k, cpos.z + S.askV.z * ds);
                    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(S.carrier, S.cLeftNext, FALSE, FALSE, FALSE, 0.f);
                    S.setFrom = cpos, S.setTo = S.cLeftNext, S.setFrame = MISC::GET_FRAME_COUNT();
                    pushCarrier(vec(dx * own, dy * own, 0.f));
                } else {
                    S.stepHave = false;
                    pushCarrier(vec((dx * vRun + sideX) * inv, (dy * vRun + sideY) * inv, vz));
                }
                D.slope = slope;
                D.ballistic = S.ballistic;
                D.height = hgt;
                D.dropAhead = dropAhead;
                // ---- the hips at standing height over the ground, wherever the carrier's origin is
                if (!S.ballistic && hgt > 0.f && hgt < 2.f) {
                    // its resting height, learned only while it sits level and still on its wheels
                    const bool level = std::fabs(slope) < 0.05f && std::fabs(cr.y) < 2.f * kDeg && std::fabs(cv.z) < 0.5f;
                    const bool quad = g_carrierModel == cfg.carrierModel;
                    if (t - S.attachT > 0.3 && level && !phantom) g_carHeight = clampf(lerpf(g_carHeight, hgt, 0.05f), quad ? 0.2f : 0.05f, quad ? 0.45f : 0.9f);
                    const float wantLift = clampf(S.hag0 - std::min(hgt, g_carHeight + 0.15f), 0.3f, 1.2f);
                    S.lift += (wantLift - S.lift) * std::min(1.f, dt * 2.f);
                }
                // ---- the lean (Phase 3 B): this build has no way to pose bones, but the attach has a rotation. So the
                // whole body leans, turning about the feet: forward with the speed, into a curve, back on braking.
                float wantP = 0.f, wantR = 0.f;
                if (cfg.lean) {
                    const float k = clampf(v * 3.6f / std::max(30.f, cfg.leanFullKmh), 0.f, 1.f);
                    wantP = cfg.leanMin + (cfg.leanMax - cfg.leanMin) * std::sqrt(k);
                    const bool braking = in.brakeHard || in.brakeSoft || (!throttle && v > 5.f);
                    if (braking) wantP = -cfg.leanBrake * clampf(v / 20.f, 0.3f, 1.f);
                    if (S.ballistic) wantP *= 0.5f;
                    wantR = clampf(S.turnRate * 0.18f, -cfg.leanCurve, cfg.leanCurve);  // degrees per (degree per second)
                }
                const float le = std::min(1.f, dt * cfg.leanEase);
                const float wantPivot = cfg.leanPivotFeet && prof::dense() ? 1.f : 0.f;
                const float pivotWas = S.pivot;
                S.pivot += clampf(wantPivot - S.pivot, -dt * 1.5f, dt * 1.5f);
                S.leanP += (wantP - S.leanP) * le;
                S.leanR += (wantR - S.leanR) * le;
                // half of the ground's own tilt stays in the body (a runner is upright on a slope, not square to it)
                // (sliding he does not lean into the run, that put his foot 10 cm into the ground, and lies along the slope as it is)
                const float upright = 1.f - std::min(1.f, slide::weight());
                const float relP = (S.leanP * cfg.leanSign * kDeg - wantPitch * 0.5f) * upright;
                const float relR = S.leanR * cfg.rollSign * kDeg;
                if (std::fabs(S.lift - S.liftSet) > 0.03f || std::fabs(relP - S.relPSet) > 0.6f * kDeg || std::fabs(relR - S.relRSet) > 0.6f * kDeg ||
                    S.pivot != pivotWas || slide::moved(g_sunkZ, g_sunkBack))
                    setLift(S.lift, relP, relR);
                if (S.tip) {  // back from a wall: upright again within a few frames
                    float fx, fy;
                    headingDir(S.faceRun, fx, fy);
                    const float l = S.leanP * kDeg;
                    S.tip = wall::settle(vec(fx * std::cos(l), fy * std::cos(l), -std::sin(l)), vec(fx * std::sin(l), fy * std::sin(l), std::cos(l)), dt);
                    Vector3 bf, bu;
                    wall::body(bf, bu);
                    if (S.tip) attachBody(S.lift, bf, bu, S.faceRun);
                }
                D.leanP = S.leanP;
                D.leanR = S.leanR;
                // Legs: the game drops move rates over 1.15, so extra animation updates per tick are tried (INI
                // [physics] leg_boost, 0 = off; experimental, 2026-12-21).
                const int extra = static_cast<int>(std::lround(cfg.legBoost * frac));
                for (int i = 0; i < extra; i++) PED::FORCE_PED_AI_AND_ANIMATION_UPDATE(p, FALSE, FALSE);
                D.legBoost = extra;
                PED::SET_PED_MOVE_RATE_OVERRIDE(p, cfg.animRateMax);
                // the ped's own jump would fight the attach: ours is above
                PAD::DISABLE_CONTROL_ACTION(0, hJump, TRUE);
                S.groundSpeed = S.vcmd;
                D.pushing = true;
            }
        }
    }
    S.jumpHeld = in.jump;
    // ---- the pin: for a moment after leaving the carrier Flash stays where he stood (see detach)
    if (S.pinUntil > 0) {
        if (!S.attached && !throttle && std::hypot(pos.x - S.pinAt.x, pos.y - S.pinAt.y) > 25.f) S.pinUntil = t;  // somebody teleported him: that is not ours to undo
        else if (!S.attached && !throttle) {
            const float px = pos.x - S.pinAt.x, py = pos.y - S.pinAt.y;
            const float off = std::sqrt(px * px + py * py);
            if (cfg.test) log("pin: %.0f ms after, %.2f %.2f %.2f off %.2f, %.1f m/s (%.1f %.1f %.1f), attached %d", (t - F.detachT) * 1000, pos.x, pos.y, pos.z, off, hs, vel.x, vel.y, vel.z, ENTITY::IS_ENTITY_ATTACHED(p));
            S.pinWorst = std::max(S.pinWorst, off);
            S.pinTop = std::max(S.pinTop, hs);
            if (hs > 2.5f) {
                ENTITY::SET_ENTITY_VELOCITY(p, vec(0.f, 0.f, std::min(vel.z * inv, 0.f)));
                S.pinFixes++;
            }
            if (off > 0.6f) {
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(S.pinAt.x, S.pinAt.y, pos.z), FALSE, FALSE, FALSE, 0.f);
                S.pinFixes++;
            }
        }
        if (t >= S.pinUntil || S.attached || throttle) {
            if (S.pinWorst > 0.3f || S.pinTop > 2.5f || S.pinFixes > 0)
                log("stop check: after leaving the carrier Flash moved %.2f m at most, %.0f km/h at most; set back %d times", S.pinWorst,
                    S.pinTop * 3.6f, S.pinFixes);
            S.pinUntil = 0;
        }
    }
    // ---- Phase 3 A: the sprint. The game picks the walk, run or sprint animation from its own controls, and on the
    // carrier those say whatever the player happens to hold (W without Shift: a jog; a stick half pushed: a walk at
    // 300 km/h). While the throttle is on, the sprint is held for the game.
    const bool sprintNow = !g_human || in.sprint;  // at a walker's pace only when he asks for it
    if (cfg.forceSprint && throttle && (S.attached || hs > 1.f) && (sprintNow || g_testSim)) {
        if (cfg.sprintMode & 1) {
            if (sprintNow) PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, hSprint, 1.0f);
            // only a test's simulated run pushes the stick too (a real pad's stick is read back from this control)
            if (g_testSim) PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, hMoveUD, -1.0f);
        }
        if ((cfg.sprintMode & 2) && sprintNow) TASK::SET_PED_DESIRED_MOVE_BLEND_RATIO(p, 3.0f);
    }
    // ---- the gait in the slowed world. The game works up to a walk in its own time: 8 real seconds at 0.1 (measured
    // 2026-12-21: limbs 0.9 m/s after a second, 3.5 after eight; a walk is 3.9). Its own "be in this way of moving now"
    // has no run-up: 5.0 in the first second for a walk, 9.2 for a run, 13.0 for a sprint.
    if (g_human && slowWorld && cfg.spdGait && S.attached) {
        // (0.10.2) A wish must hold for a moment, and a gait is not asked for again within a quarter second: asked anew
        // every tick the animation started over each time ("it animates, cuts off, glides, animates": user, 2026-12-21).
        const char want = S.vcmd < 0.3f || !throttle ? 'I' : in.sprint ? 'S' : F.walk ? 'W' : 'R';
        if (want != F.gaitWant) F.gaitWant = want, F.gaitWantT = t;
        const bool held = F.gait == 0 || t - F.gaitWantT >= (want == 'I' ? 0.08 : 0.15);
        if ((want != F.gait && held && (F.gait == 0 || t - F.gaitT > 0.25)) || (want == F.gait && want != 'I' && anim != want && t - F.gaitT > 0.9)) {
            static const uint32_t kIdle = joaat("MotionState_Idle"), kWalk = joaat("MotionState_Walk"), kRun = joaat("MotionState_Run"),
                                  kSprint = joaat("MotionState_Sprint");
            const BOOL ok = PED::FORCE_PED_MOTION_STATE(p, want == 'I' ? kIdle : want == 'W' ? kWalk : want == 'R' ? kRun : kSprint, FALSE, 0, FALSE);
            if (want != F.gait) log("gait: %c asked of the game (%d) at %.0f km/h; it was in %c", want, ok, S.vcmd * 3.6f, anim);
            F.gait = want, F.gaitT = t;
        }
    } else if (!S.attached) {
        F.gait = 0;
        F.gaitWant = 0;
    }
    if (S.attached) {
        // the carrier moves Flash; nothing else to do this tick
    } else if (!air) {
        const float base = anim == 'S' ? 7.0f : anim == 'R' ? 4.5f : anim == 'W' ? 1.6f : 0.f;
        const float along = vel.x * dx + vel.y * dy;
        if (cfg.setHeading && (S.vcmd > 1.f || throttle)) ENTITY::SET_ENTITY_HEADING(p, S.run * kDeg);  // radians
        // Only push a ped that is moving: pushing into a wall or a car does nothing, so it can't squeeze through.
        if (!g_carrierMode && S.vcmd > 0.5f && hs > 2.f) {
            const float ff = std::max(0.f, S.vcmd - base) / cfg.forcePerUnit;
            S.integ = clampf(S.integ + cfg.integralGain * (S.vcmd - along) * dt / cfg.forcePerUnit, -ff, cfg.maxForce);
            force = clampf(ff + S.integ, 0.f, cfg.maxForce);
        } else {
            S.integ = 0;
        }
        if (force > 0) {
            const Vector3 fw = ENTITY::GET_ENTITY_FORWARD_VECTOR(p);
            const float lx = dx * fw.y - dy * fw.x, ly = dx * fw.x + dy * fw.y;  // in the ped's frame: x right, y forward
            ENTITY::APPLY_FORCE_TO_ENTITY(p, 1, vec(lx * force, ly * force, 0.f), vec(0, 0, 0), 0, TRUE, TRUE, TRUE, FALSE, TRUE);
            D.pushing = true;
        }
        S.groundSpeed = std::min(hs, std::max(S.vcmd, 1.f));
        PED::SET_PED_MOVE_RATE_OVERRIDE(p, lerpf(1.f, cfg.animRateMax, frac));
    } else {
        // In the air: no push (it would add up). Back down onto the ground over crests and kerbs, unless it's a jump or a
        // real drop; and never faster along the ground than on it.
        const bool jumped = t - S.lastJump < 1.0;
        const float keep = std::min(hs, std::max(S.groundSpeed, 0.f));
        // vel.z < 2.5: a crest or a kerb lifts a little; a jump (if the jump control isn't read in this build) goes up faster
        if (steps) {  // the game has him, in his own time: nothing of ours
        } else if (cfg.groundSnap && !jumped && feet < cfg.snapMaxHeight && vel.z > -cfg.snapDownSpeed && vel.z < 2.5f && keep > 3.f) {
            ENTITY::SET_ENTITY_VELOCITY(p, vec(dx * keep * inv, dy * keep * inv, -cfg.snapDownSpeed));
            D.snapping = true;
            S.snaps++;
        } else if (hs > S.groundSpeed + 0.5f && hs > 0.1f) {
            const float k = S.groundSpeed / hs * inv;
            ENTITY::SET_ENTITY_VELOCITY(p, vec(vel.x * k, vel.y * k, vel.z * inv));
        }
    }

    // ---- air time, high landings
    if (air && !S.wasAir) {
        S.airStart = t;
        S.airPeakZ = pos.z;
        S.airStartSpeed = hs;
    }
    if (air) S.airPeakZ = std::max(S.airPeakZ, pos.z);
    if (!air && S.wasAir) {
        const float drop = S.airPeakZ - pos.z;
        const float time = static_cast<float>(t - S.airStart);
        S.airTotal += time;
        if (time > 0.25f || drop > 1.5f)
            log("air: %.2f s, left the ground at %.0f km/h, %.1f m drop%s", time, S.airStartSpeed * 3.6f, drop,
                t - S.lastJump < 1.5 ? " (jump)" : "");
        if (drop >= 3.5f && cfg.noRagdoll) S.highLandAt = t;
    }
    // Kerosene's high-fall fix: with ragdoll blocked, a high landing can stay stuck in the falling loop
    if (S.highLandAt > 0 && !air && t - S.highLandAt >= 0.10) {
        if (hs < 2.f) {
            TASK::CLEAR_PED_TASKS_IMMEDIATELY(p, FALSE, FALSE);
            log("air: cleared the fall after a high landing");
        }
        S.highLandAt = 0;
    }
    S.wasAir = air;

    brakeEnd(hs, pos, t, throttle);

    // ---- debug and log
    const float kmh = hs * 3.6f;
    S.topKmh = std::max(S.topKmh, kmh);
    D.kmh = kmh;
    if (realKmh >= 0) D.realKmh = realKmh;
    D.cmdKmh = S.vcmd * 3.6f;
    D.force = force;
    D.integ = S.integ;
    D.runHeading = S.run;
    D.wantHeading = S.want;
    // Arms and legs: footsteps per second, measured from the feet, so the log tells how fast the limbs move (the game's
    // move rate stops at 1.15 and this build has no native to play an animation faster; 2026-12-20).
    {
        if (S.footL == -1) {
            S.footL = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(p, static_cast<int>(joaat("SKEL_L_Foot")));
            S.footR = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(p, static_cast<int>(joaat("SKEL_R_Foot")));
            if (S.footL <= 0 || S.footR <= 0) S.footL = S.footR = -2;
            S.head = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(p, static_cast<int>(joaat("SKEL_Head")));
            log("legs: foot bones %d %d, head %d", S.footL, S.footR, S.head);
        }
        if (S.footL > 0 && (S.attached || hs > 3.f)) {
            const Vector3 fl = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, S.footL);
            const Vector3 fr = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, S.footR);
            const Vector3 fw = ENTITY::GET_ENTITY_FORWARD_VECTOR(p);
            const float side = (fl.x - fr.x) * fw.x + (fl.y - fr.y) * fw.y;  // > 0: left foot ahead
            if (std::fabs(side) > 0.1f) {
                const float sgn = side > 0 ? 1.f : -1.f;
                if (S.footSide != 0 && sgn != S.footSide) S.stepCount++;
                S.footSide = sgn;
            }
            if (S.stepT0 == 0) S.stepT0 = t;
            if (t - S.stepT0 >= 1.0) {
                S.steps = static_cast<float>(S.stepCount / (t - S.stepT0));
                S.stepCount = 0;
                S.stepT0 = t;
            }
        } else {
            S.stepT0 = 0;
            S.stepCount = 0;
            S.footSide = 0;
            if (hs < 1.f) S.steps = 0;
        }
        D.steps = S.steps;
        if (S.head > 0 && S.footL > 0) {
            // The lean as it shows: the line from between the feet to the head against straight up. Bones only: a
            // bone's position is the skeleton's last update, the entity's is this instant's, and at 200 km/h a frame
            // is a metre apart (the first measurement read 80 degrees).
            const Vector3 hd = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, S.head);
            const Vector3 fl = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, S.footL), fr = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, S.footR);
            const float bx = hd.x - (fl.x + fr.x) * 0.5f, by = hd.y - (fl.y + fr.y) * 0.5f, bz = std::max(0.05f, hd.z - (fl.z + fr.z) * 0.5f);
            S.leanSeen += (std::atan2(bx * dx + by * dy, bz) / kDeg - S.leanSeen) * 0.2f;
            D.leanSeen = S.leanSeen;
            D.rollSeen += (std::atan2(bx * dy - by * dx, bz) / kDeg - D.rollSeen) * 0.2f;
        }
        if (S.attached) (anim == 'S' ? S.animS : anim == 'R' ? S.animR : anim == 'W' ? S.animW : S.animN)++;
    }
    D.camHeading = cam;
    D.pedHeading = pedH;
    D.steer = in.steer;
    D.throttle = in.throttle;
    D.grip = grip;
    D.air = air;
    D.feet = feet;
    D.anim = anim;
    if (cfg.logSamples && t >= S.nextSample && (hs > 0.5f || S.vcmd > 0.5f || in.throttle > 0)) {
        S.nextSample = t + cfg.sampleInterval;
        float px = (S.havePos && dt > 0) ? (pos.x - S.lastPos.x) / dt : 0, py = (S.havePos && dt > 0) ? (pos.y - S.lastPos.y) / dt : 0;
        (void)px, (void)py;
        log("s kmh=%.0f real=%.0f ride=%d cmd=%.0f want=%.0f run=%.0f ped=%.0f cam=%.0f th=%.2f st=%.2f br=%d%d "
            "air=%d feet=%.2f anim=%c obst=%c%.1f fps=%.0f cov=%d/%d xyz=%.0f %.0f %.1f lift=%.2f steps=%.1f L%d",
            kmh, realKmh, S.attached, S.vcmd * 3.6f, S.want, S.run, pedH, cam, in.throttle,
            in.steer, in.brakeSoft, in.brakeHard, air, feet, anim, D.obstKind, D.obstDist, D.fps, D.ticks, D.frames, pos.x, pos.y, pos.z,
            S.attached ? S.lift : 0.f, S.steps, g_level);
        if (S.attached)
            log("g slope=%.3f hgt=%.2f fly=%d drop=%d vz=%.1f lean=%.0f seen=%.0f roll=%.0f seen=%.0f turn=%.0f", D.slope, D.height, D.ballistic, D.dropAhead,
                S.carrierVz, S.leanP, D.leanSeen, S.leanR, D.rollSeen, S.turnRate);
    }
    if (t >= S.nextSummary) {
        S.nextSummary = t + 10.0;
        const int an = std::max(1, S.animS + S.animR + S.animW + S.animN);
        log("10 s: top %.0f km/h, fps now %.0f (lowest %.0f), our ticks %d of %d frames, %d stops, %d impacts, %d slides, %d "
            "jumps, %.1f s in the air, carrier set upright %d times; riding animation: sprint %d %%, run %d %%, walk %d %%, none %d %%",
            S.topKmh, D.fps, S.minFps, D.ticks, D.frames, S.stops, S.impacts, S.slides, S.jumps, S.airTotal, S.uprights, S.animS * 100 / an,
            S.animR * 100 / an, S.animW * 100 / an, S.animN * 100 / an);
        S.animS = S.animR = S.animW = S.animN = 0;
        S.uprights = 0;
    }
    S.lastHs = hs;
    S.lastPos = pos;
    S.havePos = true;
}

// ---- the mod's own shots in the slow motion (0.10.2). The game's own shot waits on timers that run in the world's time:
// ten times as long at 0.1 ("you wait eight years": user, 2026-12-21), and no way is known to make them the player's.
// So while the world is slowed and a gun is in his hand, the game's own trigger is kept from it and the mod fires that
// weapon's bullets itself, at once and at a real-time rate, where the crosshair points (the centre of the picture).
// The bullet is the game's own (Kerosene's aim assist fires them the same way). Not the game's: the recoil animation,
// and no ammunition is used.
namespace {
struct ShotStats {
    int n = 0, total = 0, hits = 0;
    double logT = 0, next = 0;
    float lastDist = 0;
    uint32_t keep = 0;           // the gun the mod last fired, kept in his hand ...
    double keepUntil = 0, keepAsk = 0;  // ... until then; asked of the game again at
    int keepAsks = 0;
    bool wasPulled = false, pullWaiting = false;
    uint32_t owedFor = 0, reloadFor = 0;
    int owed = 0;                // shots fired while the records were still looked for
    double reloadT = 0, emptyLog = 0;
    bool blindLogged = false;
} G;

bool fireShot(Ped p, uint32_t w, double t, bool owned = true) {
    const Vector3 c = CAM::GET_FINAL_RENDERED_CAM_COORD();
    Vector3 r = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
    if (camUnits() == 1 || std::fabs(r.x) > 3.2f || std::fabs(r.z) > 6.4f) r.x *= kDeg, r.z *= kDeg;  // degrees after all
    const float cp = std::cos(r.x);
    const float ax = -std::sin(r.z) * cp, ay = std::cos(r.z) * cp, az = std::sin(r.x);
    const Vector3 at = move::bodyAt(p);
    // the ray starts past the player himself (the camera sits behind him)
    const float along = (at.x - c.x) * ax + (at.y - c.y) * ay + (at.z - c.z) * az;
    const float s0 = std::max(0.3f, along + 0.6f), s1 = s0 + 300.f;
    const Vector3 a0 = vec(c.x + ax * s0, c.y + ay * s0, c.z + az * s0), a1 = vec(c.x + ax * s1, c.y + ay * s1, c.z + az * s1);
    const Hit h = probe(a0, a1, p, true);
    const Vector3 aim = h.hit ? h.at : a1;
    Vector3 from, to;
    if (cfg.spdBullets == 1) {
        // from the weapon, at the world's pace: it can be seen flying
        const Entity we = WEAPON::GET_CURRENT_PED_WEAPON_ENTITY_INDEX(p, 0);
        const Vector3 m = we.valid() && ENTITY::DOES_ENTITY_EXIST(we) ? ENTITY::GET_ENTITY_COORDS(we, FALSE) : vec(at.x, at.y, at.z + 0.4f);
        float bx = aim.x - m.x, by = aim.y - m.y, bz = aim.z - m.z;
        const float bl = std::sqrt(bx * bx + by * by + bz * bz);
        if (bl < 0.8f) return false;
        bx /= bl, by /= bl, bz /= bl;
        from = vec(m.x + bx * 0.45f, m.y + by * 0.45f, m.z + bz * 0.45f);
        to = vec(aim.x + bx * 1.0f, aim.y + by * 1.0f, aim.z + bz * 1.0f);
    } else {
        // across the aim point itself: it hits at once
        from = vec(aim.x - ax * 0.6f, aim.y - ay * 0.6f, aim.z - az * 0.6f);
        to = vec(aim.x + ax * 1.2f, aim.y + ay * 1.2f, aim.z + az * 1.2f);
    }
    MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(from, to, cfg.spdShotDamage, TRUE, w, owned ? p : Ped{}, TRUE, 300.f, FALSE);
    g_ourShotT = t;
    G.n++, G.total++;
    if (h.hit) G.hits++, G.lastDist = h.dist + s0 - along;
    G.keep = w, G.keepUntil = t + 8.0;
    return true;
}
uint32_t gunInHand(Ped p) {
    uint32_t w = 0;
    vh::invoke<uint64_t>(0x465FE2ABC5781BB4ull, p, &w, 0, FALSE);  // GET_CURRENT_PED_WEAPON
    static const uint32_t kMelee = joaat("GROUP_MELEE"), kThrown = joaat("GROUP_THROWN"), kNone = joaat("GROUP_UNARMED");
    if (!w || w == 0x5595784Fu) return 0;
    const uint32_t g = WEAPON::GET_WEAPONTYPE_GROUP(w);
    return g == kMelee || g == kThrown || g == kNone ? 0 : w;
}
// One shot of the mod's, if the weapon has a round for it. With real_ammo the round comes out of the game's own record
// of the weapon; an empty magazine is reloaded (the game's reload animation, and after reload_time the magazine is
// full again from the spare rounds). While the records are still being looked for, the shots are owed and taken off
// once they are found. FORCED: a test's shot, whatever the trigger says.
bool tryShot(Ped p, uint32_t w, double t, bool owned = true) {
    if (cfg.spdAmmo) {
        int mag = 0, total = 0, size = 0;
        if (ammo::have(w, mag, total, size)) {
            if (G.owedFor == w && G.owed > 0) {
                ammo::spend(w, std::min(G.owed, mag));
                G.owed = 0;
                ammo::have(w, mag, total, size);
            }
            if (mag <= 0) {
                if (total <= 0) {
                    if (t >= G.emptyLog) log("shots: weapon %08x is out of ammunition", w), G.emptyLog = t + 3.0;
                    return false;
                }
                if (G.reloadFor != w || t - G.reloadT > cfg.spdReload + 2.0) {
                    G.reloadFor = w, G.reloadT = t;
                    WEAPON::MAKE_PED_RELOAD(p);
                    log("shots: magazine empty (%d spare): reloading", total);
                }
                return false;
            }
        } else if (ammo::state() == 1) {
            if (G.owedFor != w) G.owedFor = w, G.owed = 0;
            G.owed++;
        }
    }
    if (!fireShot(p, w, t, owned)) return false;
    if (cfg.spdAmmo) ammo::spend(w, 1);
    return true;
}
bool semiAuto(uint32_t w) {
    static const uint32_t g[] = {joaat("GROUP_PISTOL"), joaat("GROUP_REVOLVER"), joaat("GROUP_REPEATER"), joaat("GROUP_SHOTGUN"), joaat("GROUP_SNIPER")};
    const uint32_t grp = WEAPON::GET_WEAPONTYPE_GROUP(w);
    for (uint32_t x : g)
        if (grp == x) return true;
    return false;
}
}  // namespace

void shots(const Input& in, double t, bool slowWorld) {
    if (G.n && t >= G.logT) {
        int mag = -1, total = -1, size = -1;
        if (G.keep) ammo::have(G.keep, mag, total, size);
        log("shots: %d by the mod this second (%d in all, bullets %d); %d found something, the last %.0f m away; magazine %d of %d, %d in all (records %d)",
            G.n, G.total, cfg.spdBullets, G.hits, G.lastDist, mag, size, total, ammo::state());
        G.n = G.hits = 0;
    }
    if (t >= G.logT) G.logT = t + 1.0;
    const bool pulled = in.fire >= 0.3f;
    const bool edge = pulled && !G.wasPulled;
    G.wasPulled = pulled;
    const Ped p = me();
    if (!slowWorld || !cfg.spdShots || !p.valid() || ENTITY::IS_ENTITY_DEAD(p) || PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) {
        G.pullWaiting = false;
        return;
    }
    const uint32_t w = gunInHand(p);
    ammo::tick(cfg.spdAmmo && w != 0, w);
    // Measured in the game on 2026-12-21, three times of three: a gun fired by the mod within 4.5 s of being drawn (the
    // game's own draw, 0.45 s of its time) is put away by the game when that time is up, whoever owns the bullets. So
    // (keep_gun) it is put back into his hand at once, unless he himself asked for it to go.
    static const uint32_t hHolster = joaat("INPUT_TOGGLE_HOLSTER"), hWheel = joaat("INPUT_SELECT_WEAPON");
    if (PAD::IS_CONTROL_PRESSED(0, hHolster) || PAD::IS_CONTROL_PRESSED(0, hWheel)) G.keepUntil = 0;
    if (!w) {
        uint32_t cur = 0;
        vh::invoke<uint64_t>(0x465FE2ABC5781BB4ull, p, &cur, 0, FALSE);
        if (cfg.spdKeepGun && G.keep && t < G.keepUntil && cur == 0x5595784Fu && t >= G.keepAsk && G.keepAsks < 12) {
            WEAPON::SET_CURRENT_PED_WEAPON(p, G.keep, TRUE, 0, FALSE, FALSE, 0);
            if (G.keepAsks++ == 0) log("shots: the game put the gun %08x away after our shots: back into his hand", G.keep);
            G.keepAsk = t + 0.25;
        }
        G.pullWaiting = false;
        return;
    }
    G.keepAsks = 0;
    if (!in.fireSeen) {  // the mod can't see the trigger: better the game's late shot than none
        if (!G.blindLogged) log("shots: the trigger cannot be read, the game's own shots stay on"), G.blindLogged = true;
        G.pullWaiting = false;
        return;
    }
    if (edge) log("shots: trigger pulled (%.2f), weapon %08x", in.fire, w);
    PAD::DISABLE_CONTROL_ACTION(0, hAttack, TRUE);  // the game's own shot would come seconds late
    // the reload the mod asked for: the magazine is full again when its time is up (the game's own end of a reload
    // waits on the world's time)
    if (G.reloadFor == w && G.reloadT > 0 && t - G.reloadT >= cfg.spdReload) {
        int mag = 0, total = 0, size = 0;
        if (ammo::have(w, mag, total, size) && mag == 0 && total > 0) {
            ammo::fillMag(w);
            log("shots: reloaded after %.1f s: magazine %d of %d", t - G.reloadT, std::min(size, total), size);
        }
        G.reloadFor = 0, G.reloadT = 0;
    }
    if (G.reloadFor == w && G.reloadT > 0) return;  // reloading
    // (0.10.3) A pistol fires once per pull, as in the game ("it just keeps firing automatically": user, 2026-12-21);
    // a pull during the pause after a shot is not lost.
    const bool semi = cfg.spdSemi && semiAuto(w);
    if (semi) {
        if (edge) G.pullWaiting = true;
        if (!G.pullWaiting || t < G.next) return;
        G.pullWaiting = false;
        if (tryShot(p, w, t)) G.next = t + std::max(0.05f, cfg.spdSemiGap);
    } else {
        if (!pulled || t < G.next) return;
        if (tryShot(p, w, t)) G.next = t + std::max(0.03f, cfg.spdShotGap);
    }
}
// a test's shot, whatever the trigger says; returns the weapon it was asked of (0: no gun in his hand)
void testShotAt(const Vector3& aim, double t) {  // the mod's own shot (fireShot), at a given point
    const Ped p = me();
    const Vector3 c = move::bodyAt(p);
    float ax = aim.x - c.x, ay = aim.y - c.y, az = aim.z - c.z - 0.6f;
    const float l = std::max(0.1f, std::sqrt(ax * ax + ay * ay + az * az));
    ax /= l, ay /= l, az /= l;
    uint32_t w = gunInHand(p);
    if (!w) w = 0x362C337Eu;  // his pistol
    MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(vec(aim.x - ax * 0.6f, aim.y - ay * 0.6f, aim.z - az * 0.6f), vec(aim.x + ax * 1.2f, aim.y + ay * 1.2f, aim.z + az * 1.2f), cfg.spdShotDamage, TRUE, w, p, TRUE, 300.f, FALSE);
    g_ourShotT = t;
    log("victim: shot, weapon %08x", w);
}
uint32_t testShot(double t, bool owned) {
    const Ped p = me();
    const uint32_t w = p.valid() ? gunInHand(p) : 0;
    ammo::tick(cfg.spdAmmo && w != 0, w);
    if (w && !(G.reloadFor == w && G.reloadT > 0)) tryShot(p, w, t, owned);
    return w;
}
void testHitch(float at, int ms) { g_hitchAt = at, g_hitchMs = ms; }
}  // namespace sf::move
