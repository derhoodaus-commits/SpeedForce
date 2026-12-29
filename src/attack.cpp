// SpeedForce - the four attacks of the lightning fist.
//
// For as long as an attack runs he is ours: off the carrier, frozen for the game, moved step by step along the ground (never
// through a wall: then it is called off), his skeleton posed by pose.cpp. All of it counts real seconds, so it is the same in
// the slowed world. Whoever is struck by the fist is held the same way while he is hit; in the slowed world he flies off by our
// hand at first, in real time, and is braked within a moment to the world's pace: from there on he is the game's, with all his
// speed, so that he flies on when the world runs again.
//
// The throw is a real thing on its way: it leaves the hand, needs its time, and goes off where it arrives, with the force of a
// grenade (the game's own explosion, unseen and unheard, and our own push) and the looks of lightning (storm.cpp).
#include "tone.h"
#include "attack.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <vector>

#include "audio.h"
#include "collide.h"
#include "fist.h"
#include "wall.h"
#include "knife.h"
#include "gamesound.h"
#include "movement.h"
#include "moves.h"
#include "police.h"
#include "pose.h"

namespace sf::attack {
namespace {
using moves::Key;
using pose::Pose;
constexpr uint32_t kUnarmed = 0x5595784Fu;
enum Phase { None, Run, Strike, Out };
struct Attack {
    Phase ph = None;
    Kind k = Punch;
    double t0 = 0, born = 0;
    bool have = false, car = false, hit = false, held = false, frozen = false, released = false, hatless = false;
    fist::Target tg;
    Vector3 pos{};            // his feet
    float hag = 1.f, head = 0, v = 0, gait = 0, way = 0, stop = 0.9f, in = 0;
    Vector3 vpos{};           // the other one's feet
    float vhag = 1.f, vhead = 0, vin = 0;
    int blow = -1, wounds = 0;
    float from = 0;           // where in the punch's keys the blow begins: he wound up while he still ran
    float charge = 0, swingL = 0, swingR = 0;
    double throwAt = 0;
    Vector3 tv{};             // the throw: how fast the target moves
    float pause = 0, paused = 0;  // the last blow stands still for so much longer, and has for so long
    float turn = 0;           // which way he goes round the one he strikes, 0: he stays
    float wt = 0;             // how much of the pose he has
    float ball = 0, back = 0; // the air about his fists; how far he has drawn back again
    Pose last;                // what he looked like when this phase began
    Pose now;
} A;
double g_next = 0;
float g_holdAt[8] = {};  // tests: the picture stands still this far into the blow (below 0: after so many metres of the run-up)
bool g_loose = false, g_askLoose = false, g_mineToo = false;
bool g_still = false;  // tests: a picture is being taken, whoever was hit hangs in the air as well
int g_holdN = 0, g_holdI = 0, g_holdShown = -1;
double g_holdFor = 0, g_holdT = 0;
// whoever flies off by our hand in the slowed world
struct Flight {
    bool on = false, car = false, back = false;
    Entity e;
    Vector3 pos{}, v{};
    float ramp = 0.45f, hag = 1.f, head = 0, rate = 0;
    double t0 = 0;
    int dmg = 0;
} F;
// (F.ramp: how long it takes from real time to the world's)
// the lightning on its way
struct Missile {
    bool on = false;
    Vector3 a{}, b{}, u{};
    float dist = 0, k = 1;
    double t0 = 0;
} M;
constexpr float kFly = 90.f;  // metres a (real) second
// lights that flare up and die away
struct Flare { Vector3 at{}; float range = 0, power = 0, life = 1; double t0 = -100; } g_flare[6];
int g_flareN = 0;
void flare(const Vector3& at, float range, float power, float life) { g_flare[g_flareN++ % 6] = {at, range, power, life, now()}; }

float rnd() { return (std::rand() & 0x7FFF) / 32767.f * 2.f - 1.f; }
bool slowWorld() { return move::worldScale() < 0.97f; }
float turnTo(float from, float to, float by) { return from + clampf(wrap180(to - from), -by, by); }
void place(const Entity& e, const Vector3& feet, float hag, float head) {
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, vec(feet.x, feet.y, feet.z + hag), FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_HEADING(e, head * kDeg);
}
// tests: does the picture really jolt? How far the camera turns from one tick to the next, 0.4 s before the jolt and 0.4 s after it
struct Jolt { double at = -1; float a = 0, was = 0, before = 0, after = 0, lp = 0, lr = 0, ly = 0; bool have = false; } g_jolt;
void joltTick(double t) {
    const Vector3 r = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
    const float d = std::hypot(std::hypot(r.x - g_jolt.lp, r.y - g_jolt.lr), std::remainder(r.z - g_jolt.ly, 6.2831853f)) * 57.2958f;
    g_jolt.lp = r.x, g_jolt.lr = r.y, g_jolt.ly = r.z;
    if (!g_jolt.have) { g_jolt.have = true; return; }
    if (g_jolt.at < 0) { g_jolt.before = std::max(g_jolt.before * 0.93f, d); return; }
    g_jolt.after = std::max(g_jolt.after, d);
    if (t - g_jolt.at > 0.4) {
        log("attack: camera jolt %.2f: turned at most %.2f degrees a picture before it, %.2f after it", g_jolt.a, g_jolt.was, g_jolt.after);
        g_jolt.at = -1, g_jolt.before = g_jolt.after = 0;
    }
}
void shake(float a) {
    if (cfg.test && cfg.atkShake && g_jolt.at < 0) g_jolt.at = now(), g_jolt.a = a, g_jolt.was = g_jolt.before, g_jolt.after = 0;
    if (cfg.atkShake) CAM::SHAKE_GAMEPLAY_CAM(static_cast<int>(joaat("JOLT_SHAKE")), a);
}
float feetOf(const Entity& e, const Vector3& at, Vector3& feet) {
    float gz = 0;
    const bool g = collide::ground(at.x, at.y, at.z + 0.3f, at.z - 2.2f, 1e9f, 0, me(), gz);
    const float hag = g ? clampf(at.z - gz, 0.80f, 1.15f) : 1.f;
    (void)e;
    feet = vec(at.x, at.y, at.z - hag);
    return hag;
}

// ---- hurting
// (The game lets a person off with his last ten points after a deadly blow: he lies there hurt, and lives. So it is asked again.)
struct Finish { Ped e{}; double next = 0; int left = 0; uint32_t with = 0; } g_fin[8];
constexpr uint32_t kHuntingKnife = 0x6B992EEEu;
void harm(const Entity& e, int dmg) {
    if (dmg <= 0 || PED::IS_PED_DEAD_OR_DYING(e, TRUE)) return;
    // (with fists the game only knocks him out at first; a knife kills)
    const uint32_t with = kUnarmed;
    // (dying at once he would stagger about on his feet for a while: after the knife he goes limp first and dies on the ground)
    if (with == kUnarmed) PED::APPLY_DAMAGE_TO_PED(e, dmg, 0, me(), FALSE, with);
    police::crime(e, dmg >= 1000 ? 3 : 1);
    if (dmg < 1000) return;
    Finish* f = &g_fin[0];
    for (Finish& g : g_fin) {
        if (g.left > 0 && g.e == e) return;
        if (g.left <= 0) f = &g;
    }
    f->e = Ped(e), f->with = with, f->next = now() + (with == kUnarmed ? 0.2 : 1.1), f->left = with == kUnarmed ? 5 : 2;
}
void finishTick(double t) {
    for (Finish& f : g_fin) {
        if (f.left <= 0 || t < f.next) continue;
        if (!f.e.valid() || !ENTITY::DOES_ENTITY_EXIST(f.e) || PED::IS_PED_DEAD_OR_DYING(f.e, TRUE)) { f.left = 0; continue; }
        f.next = t + 0.2;
        if (--f.left > 0) PED::APPLY_DAMAGE_TO_PED(f.e, 1000, 0, me(), FALSE, f.with);
        else ENTITY::SET_ENTITY_HEALTH(f.e, 0, Entity{}, FALSE, FALSE), log("attack: the blows did not end him, his health is 0 now");
    }
}
// Whom he has hold of or has just hit: for that long they do not bump into each other. Then a person who lives is himself again.
struct Apart { Ped e{}; double until = 0; } g_apart[8];
void apart(const Entity& e) {
    Apart* f = &g_apart[0];
    for (Apart& g : g_apart) {
        if (g.until > 0 && g.e == e) { f = &g; break; }
        if (g.until < f->until) f = &g;
    }
    f->e = Ped(e), f->until = now() + 1.5;
    // lasting, from the first moment: for one frame at a time the one who is thrown knocked him over as well (2026-12-23)
    ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(e, me(), FALSE);
}
int damage(float share) {  // SHARE 1: deadly, whatever he has left
    if (cfg.atkDeadly && share >= 1.f) return 1000;
    return static_cast<int>(60.f * share * cfg.atkStrength);
}
// thrown by the game's own physics
// While he has hold of somebody the game leaves that body alone: its own stumbling at the blood of the hand threw him 30 cm aside and
// 35 degrees round for one picture each time (measured tick by tick, 2026-12-23 21:21).
// (Nor does the game set his feet on the ground: put lower than he stands, its figure was lifted up again by as much, and hair and hats
// with it, 17 cm over the head that had sunk: "something flies up into the air", 2026-12-26.)
int g_ik = 0;  // tests
void ownStumble(const Entity& e, bool on) {
    if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) PED::SET_PED_CAN_RAGDOLL(e, on ? TRUE : FALSE), PED::SET_PED_LEG_IK_MODE(e, on ? 2 : g_ik);
}
void ragdoll(const Entity& e, const Vector3& v, int dmg) {
    ownStumble(e, true);
    ENTITY::FREEZE_ENTITY_POSITION(e, FALSE);
    collide::fling(e, false, v, dmg <= 0 || dmg < ENTITY::GET_ENTITY_HEALTH(e));
    harm(e, dmg);
}
void apartTick(double t) {
    for (Apart& g : g_apart) {
        if (g.until <= 0) continue;
        if (!g.e.valid() || !ENTITY::DOES_ENTITY_EXIST(g.e)) { g.until = 0; continue; }
        if ((A.held && !A.released && A.tg.e == g.e) || (F.on && F.e == g.e)) g.until = std::max(g.until, t + 1.0);
        if (t < g.until) continue;
        g.until = 0;
        ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(g.e, me(), TRUE);  // (for this frame only: that ends the lasting one)
        if (!PED::IS_PED_DEAD_OR_DYING(g.e, TRUE)) PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(g.e, FALSE), log("attack: he lives and is let go again%s", PED::WAS_PED_KNOCKED_OUT(g.e) ? " (knocked out)" : "");
    }
}
void letFly(const char* how) {  // over to the game's physics, with the speed he has
    if (!F.on) return;
    F.on = false;
    if (F.e.valid() && ENTITY::DOES_ENTITY_EXIST(F.e)) {
        if (F.car) {
            ENTITY::FREEZE_ENTITY_POSITION(F.e, FALSE);
            collide::fling(F.e, true, F.v, false);
            ENTITY::SET_ENTITY_ANGULAR_VELOCITY(F.e, vec(rnd() * 1.5f, rnd() * 1.5f, F.rate * kDeg));
        } else {
            pose::settle();
            ragdoll(F.e, F.v, F.dmg);
        }
    }
    log("attack: %s flies by himself (%s) after %.2f s, %.1f %.1f %.1f m/s", F.car ? "the vehicle" : "he", how, now() - F.t0, F.v.x, F.v.y, F.v.z);
}
void fly(const Entity& e, bool car, const Vector3& feet, float hag, float head, const Vector3& v, int dmg) {
    letFly("another one flies");
    F = Flight();
    F.on = true, F.car = car, F.e = e, F.pos = feet, F.v = v, F.hag = hag, F.head = head, F.dmg = dmg, F.t0 = now();
    float dx, dy;
    headingDir(head, dx, dy);
    F.back = dx * v.x + dy * v.y < 0;  // he faces where the blow came from
    F.rate = car ? 30.f * rnd() : (rnd() < 0 ? -1.f : 1.f) * (110.f + 90.f * std::fabs(rnd()));  // (a person turns in the air, never twice the same)
    ENTITY::FREEZE_ENTITY_POSITION(e, TRUE);
}
Pose flying(float t, bool back) {  // folded round the blow first, then stretched out, arms and legs trailing
    Pose p = pose::stand();
    const float open = 0.55f * moves::smooth((t - 0.10f) / 0.50f), wob = std::sin(t * 9.f);  // (he stays bent round it, arms and legs trail behind)
    const float s = back ? 1.f : -1.f;
    p.chestPitch = s * (36.f - 44.f * open), p.headPitch = s * (30.f - 40.f * open), p.hipPitch = s * 4;
    for (int i = 0; i < 2; i++) {
        const float sd = i ? 1.f : -1.f;
        p.arm[i].hand = {sd * (0.12f + 0.20f * open + 0.05f * wob * sd), s * (0.55f - 0.20f * open), 0.10f + 0.26f * open + 0.09f * wob * sd};
        p.arm[i].elbow = {sd, -0.4f, -0.6f}, p.arm[i].curl = 0.3f;
        p.leg[i].foot = {sd * (0.05f + 0.10f * open), s * (0.56f - 0.24f * open) + 0.12f * wob * sd + 0.07f * sd, 0.21f - 0.10f * open + 0.09f * sd * wob};  // (nearly straight: bent at the knee he flew off sitting)
        p.leg[i].pitch = 25;
    }
    return p;
}
void flightTick(double t, float dt) {
    if (!F.on) return;
    if (!F.e.valid() || !ENTITY::DOES_ENTITY_EXIST(F.e)) {
        F.on = false;
        pose::other(Ped{});
        return;
    }
    if (g_still) F.t0 += dt, dt = 0;
    const float age = static_cast<float>(t - F.t0);
    const float h = dt * (1.f + (move::worldScale() - 1.f) * moves::smooth(age / F.ramp));  // from real time into the world's
    F.v.z -= 9.8f * h;
    const float hs = std::sqrt(F.v.x * F.v.x + F.v.y * F.v.y);
    if (hs > 0.5f) {
        const Vector3 u = vec(F.v.x / hs, F.v.y / hs, 0);
        const collide::Face f = collide::solid(vec(F.pos.x, F.pos.y, F.pos.z + 0.8f), u, hs * h + (F.car ? 2.2f : 0.45f), F.car ? me() : Ped(F.e), F.e);
        if (f.hit) {
            F.v = vec(-u.x * 2.f, -u.y * 2.f, 0.5f);
            shake(0.25f);
            audio::impact(0.6f);
            return letFly("a wall");
        }
    }
    F.pos = vec(F.pos.x + F.v.x * h, F.pos.y + F.v.y * h, F.pos.z + F.v.z * h);
    float gz = 0;
    if (F.v.z < 0 && collide::ground(F.pos.x, F.pos.y, F.pos.z + 1.2f, F.pos.z - 1.5f, 1e9f, 0, me(), gz) && F.pos.z < gz + 0.05f) {
        F.pos.z = gz;
        return letFly("the ground");
    }
    if (age >= F.ramp) return letFly("the world's pace");
    F.head += F.rate * h;
    place(F.e, F.pos, F.hag, F.head);
    if (!F.car) {
        Pose p = flying(age, F.back);
// Laid out flat on the air, his back ahead. The game's own figure is turned and not the pose alone: when the physics take
        // him over he goes on lying and does not stand up again in the air (N7).
        ENTITY::SET_ENTITY_ROTATION(F.e, vec(74.f * moves::smooth(age / (0.6f * F.ramp)) * (F.back ? 1.f : -1.f) * kDeg, 0, F.head * kDeg), 2, TRUE);
        pose::set(p, {1, 1, 1, 1}, pose::Other);
    }
}
// The wind of whoever flies off tears up the ground beneath him: five gusts, in real time, whoever moves him.
struct Trail {
    Entity e;
    double t0 = 0;
    int n = 9;
    float dx = 0, dy = 0;
} D;
void trailTick(double t) {
    if (D.n > 4) return;
    if (g_still) return;
    const float age = static_cast<float>(t - D.t0);
    if (age > 1.f || !D.e.valid() || !ENTITY::DOES_ENTITY_EXIST(D.e)) return void(D.n = 9);
    if (age < 0.03f + 0.055f * D.n) return;
    const int n = D.n++;
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(D.e, FALSE);
    float gz = 0;
    if (!collide::ground(at.x, at.y, at.z + 0.3f, at.z - 3.2f, 1e9f, 0, me(), gz)) return;
    const float p[3] = {at.x, at.y, gz + 0.05f}, d[3] = {D.dx, D.dy, 0};
    gfx::hit(3, p, d, 1.8f - 0.2f * n, gz, 0.f);
}
bool g_lean = true, g_leant = false;  // (off for a test: "lean 0")
Pose g_heldPose;
pose::P3 g_shift;     // the knife: how far the game's own figure is moved to have its head where his is (right, ahead, up)
Vector3 g_stood{};    // and where it would stand
bool g_stayLow = true;  // (tests: "labtief 0")
struct Drawn { Vector3 feet{};
 float hag = 0, head = 0, back = 0, turn = 0; bool on = false; } g_him;  // how his figure is placed now: see joint()
float g_heldW = 0;
void upright();
// How far whoever was struck flew: said once he lies still.
struct Flown { Entity e; Vector3 from{}, was{}; double t0 = 0, t = 0; float high = 0, fast = 0, still = 0; bool car = false; } g_flown;
void flownTick(double t) {
    Flown& f = g_flown;
    if (f.t0 == 0 || g_still) return;
    if (!f.e.valid() || !ENTITY::DOES_ENTITY_EXIST(f.e) || t - f.t0 > 60) return void(f.t0 = 0);
    if (t - f.t < 0.05) return;
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(f.e, FALSE);
    const float dt = static_cast<float>(t - f.t), v = std::hypot(at.x - f.was.x, at.y - f.was.y, at.z - f.was.z) / dt;
    f.t = t, f.was = at, f.high = std::max(f.high, at.z - f.from.z), f.fast = std::max(f.fast, v);
    f.still = v < 0.25f * std::max(0.05f, move::worldScale()) ? f.still + dt : 0.f;
    if (f.still < 0.6f) return;
    log("attack: %s lies still: %.1f m away from where it struck, %.1f m up at the highest, %.0f m/s at the fastest, after %.1f s", f.car ? "the vehicle" : "he", std::hypot(at.x - f.from.x, at.y - f.from.y), f.high, f.fast, t - f.t0);
    f.t0 = 0;
}
// away with whatever was hit: V in real metres a second
void throwIt(const Vector3& v, int dmg) {
    if (!A.have || A.released) return;
    A.released = true;
    const Entity e = A.tg.e;
    if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) return;
    const float pace = std::hypot(v.x, v.y);
    g_flown = Flown(), g_flown.e = e, g_flown.from = g_flown.was = ENTITY::GET_ENTITY_COORDS(e, FALSE), g_flown.t0 = g_flown.t = now(), g_flown.car = A.car;
    if (cfg.atkDust && pace > 15.f) D.e = e, D.t0 = now(), D.n = 0, D.dx = v.x / pace, D.dy = v.y / pace;
    if (A.car) {
        ENTITY::SET_ENTITY_DYNAMIC(e, TRUE);
        PHYSICS::ACTIVATE_PHYSICS(e);
        if (slowWorld()) {
            const Vector3 at = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            Vector3 feet;
            float gz = at.z - 0.6f;
            collide::ground(at.x, at.y, at.z + 0.5f, at.z - 2.5f, 1e9f, 0, me(), gz);
            feet = vec(at.x, at.y, gz);
            fly(e, true, feet, at.z - gz, ENTITY::GET_ENTITY_HEADING(e) / kDeg, v, dmg);
        } else {
            collide::fling(e, true, v, false);
            ENTITY::SET_ENTITY_ANGULAR_VELOCITY(e, vec(rnd() * 1.2f, rnd() * 1.2f, rnd() * 2.6f));
        }
        return;
    }
    upright();
    fly(e, false, A.vpos, A.vhag, A.vhead, v, dmg);
    if (!slowWorld()) F.ramp = 0.24f;  // (so he is off his feet at once in normal time too: the game alone let him stand upright through the air)
}
void wreck(const Entity& e, float share) {  // a car's engine and lights
    if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) return;
    VEHICLE::SET_VEHICLE_ENGINE_HEALTH(e, 1000.f - 780.f * clampf(share, 0.f, 1.f));
    if (share > 0.8f) VEHICLE::SET_VEHICLE_ENGINE_ON(e, FALSE, TRUE, FALSE);
    VEHICLE::SET_VEHICLE_ALARM(e, TRUE);
}

// ---- taking hold of him
struct Keep { int hp = 0; double next = 0; int times = 0; } g_keep;
Entity g_shielded{};
void unshield() {
    if (g_shielded.valid() && ENTITY::DOES_ENTITY_EXIST(g_shielded)) ENTITY::SET_ENTITY_INVINCIBLE(g_shielded, FALSE);
    g_shielded = Entity{};
}
void grab() {
    if (!A.have || A.car || A.held) return;
    const Entity e = A.tg.e;
    A.vhag = feetOf(e, ENTITY::GET_ENTITY_COORDS(e, FALSE), A.vpos);
    A.vhead = ENTITY::GET_ENTITY_HEADING(e) / kDeg;
    PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(e, TRUE);
    TASK::CLEAR_PED_TASKS(e, TRUE, FALSE);
    ENTITY::SET_ENTITY_VELOCITY(e, vec(0, 0, 0));
    ENTITY::FREEZE_ENTITY_POSITION(e, TRUE);
    ownStumble(e, false);
    apart(e);
    pose::other(e);
    A.held = true, A.vin = 0, g_shift = {}, A.hatless = false;
    g_keep = {ENTITY::GET_ENTITY_HEALTH(e)};
    // (The shots that soak the shirt took the hat of one in five off, and it hung in the air. On somebody who cannot be hurt they leave
    //  the same blood and never touch the hat: 0 of 28 instead of 6 of 35, measured 2026-12-26)
    if (A.k == Knife) ENTITY::SET_ENTITY_INVINCIBLE(e, TRUE), g_shielded = e;
}
// A hat stays where the game thinks the head is, so it hung in the air over a head thrown back (N1): the blow takes it off, and glasses too.
void hatOff() {
    if (!A.held || A.hatless) return;
    A.hatless = true;
    PED::KNOCK_OFF_PED_PROP(A.tg.e, TRUE, TRUE, TRUE, TRUE);
}
void letLoose() {  // unhurt: called off
    unshield();
    if (!A.held || A.released) return;
    A.released = true;
    const Entity e = A.tg.e;
    if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) {
        ENTITY::FREEZE_ENTITY_POSITION(e, FALSE);
        PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(e, FALSE);
        ownStumble(e, true);
        upright();
    }
    pose::settle();
}
// The wound makes the game lay him down hurt, unseen under my pose: let go, he was on the ground from one picture to the next (seen
// 2026-12-23 23:50). While he is held he stays unhurt and on his feet for the game as well; what he gets he gets when he is let go.
void keepUp(double t) {
    const Entity& e = A.tg.e;
    if (g_keep.hp <= 10 || PED::IS_PED_DEAD_OR_DYING(e, TRUE)) return;
    const bool hurt = ENTITY::GET_ENTITY_HEALTH(e) < g_keep.hp;
    if (hurt) ENTITY::SET_ENTITY_HEALTH(e, g_keep.hp, Entity{}, FALSE, FALSE);
    if (!hurt && (pose::gameHead() > 0.42f || t < g_keep.next)) return;
    g_keep.next = t + 0.10, g_keep.times++;
    TASK::CLEAR_PED_TASKS_IMMEDIATELY(e, FALSE, FALSE);
}
float g_underLean = 1;    // (tests: "labunder 0.5")
bool g_underOn = true;    // (tests: "labunder -1")
bool g_waist = true;      // (tests: "waist 0 1")
float g_grip[6] = {0.075f, 0.f, 0.052f, 75, 30, 0.55f};  // his left hand on the shoulder: before it, beside it, above it (metres), roll, bend, fingers
const char* const kKnifeBlood = "blood_entry_shotgun_enemy";
float g_drop = 1.6f;  // measured: with 0.9 m/s he tipped forward through me (-1.5 m), with 2.2 he reeled 3.6 m back, with 1.6 he sinks where he stands (0.1 to 0.3 m)
float g_leanBy = 0.f;   // how much of the lean the game's figure takes: all of it for hair and shirts, none for wide trousers
void hold(const Pose& p, float dt, float inTime) {
    A.vin = std::min(1.f, A.vin + dt / inTime);
    const float w = moves::smooth(A.vin);
    // The game works out what hangs loose on him (shirt tails, chains, straps) from its own upright pose: that one is put where
    // his trunk is, and his legs reach back to his feet
    Pose q = p;
    // (not all of the way: wide shorts hang from it as well, and they are to stay about his legs)
    q.hips.x = clampf(q.hips.x, -0.10f, 0.10f), q.hips.y = clampf(q.hips.y, -0.15f, 0.15f);
    // Wide shorts and trousers hang from his hips with the game's own legs in them: hips tipped with the trunk swung them out behind his
    // legs. He folds at the waist instead, and sinks less (2026-12-23)
    if (g_waist) {
        const float take = 0.75f * q.hipPitch;
        q.hipPitch -= take, q.chestPitch += 0.85f * take, q.hips.z *= 0.6f;
    }
    const float ox = 0.6f * q.hips.x, oy = 0.6f * (q.hips.y + (A.k == Knife ? 0.30f : 0.17f) * std::sin(p.chestPitch * 0.01745f));
    float dx, dy;
    headingDir(A.vhead, dx, dy);
    q.hips.x -= ox, q.hips.y -= oy;
    for (auto& l : q.leg) l.foot.x -= ox, l.foot.y -= oy;
    const Vector3 at = vec(A.vpos.x + (dy * ox + dx * oy) * w, A.vpos.y + (-dx * ox + dy * oy) * w, A.vpos.z);
    // Hair and shirt hang from the head and the trunk as the GAME has them, upright: with his head thrown back they stayed where they
    // were. So the game's figure is leaned half of the way with him, and the pose takes exactly that out again.
    const bool kn = A.k == Knife;  // (he folds further there: the whole of him goes along)
    const float most = 0.5f;
    const float back = clampf(-most * q.headPitch - most * (q.hipPitch + q.chestPitch), kn ? -19.f : -27.f, kn ? 10.f : 20.f) * (kn ? 1.f : g_leanBy) * w, turn = clampf(0.5f * q.headYaw + 0.5f * (q.hipYaw + q.chestYaw), -24.f, 24.f) * w;
    g_heldPose = q;
    keepUp(now());
    Vector3 to = at;
    if (kn && g_lean) {
        // Bent over and on his knees, his head is far from where the game has it, and loose hair, glasses and the collar stay THERE. So
        // the game's figure is moved, too, until its head is about where his is, and the pose takes that out. (Worked out from the pose:
        // measured from picture to picture it swung to and fro, because the game lets him duck by himself, 2026-12-26.)
        constexpr float kNeck = 0.62f, kBack = 0.34f, kTop = 0.20f;  // from the hips to the head: the back, that bends bit by bit, and neck and head
        const float ct = std::cos(turn * kDeg), st = std::sin(turn * kDeg), cb = std::cos(back * kDeg), sb = std::sin(back * kDeg);
        const float bend = (q.hipPitch + q.chestPitch) * w * kDeg, half = (q.hipPitch + 0.5f * q.chestPitch) * w * kDeg;
        g_shift.x = q.hips.x * w;
        g_shift.y = q.hips.y * w + kBack * std::sin(half) + kTop * std::sin(bend) + kNeck * sb;
        g_shift.z = std::min(0.f, q.hips.z * w + kBack * std::cos(half) + kTop * std::cos(bend) - kNeck * cb);
        const float hx = q.hips.x - g_shift.x, hy = q.hips.y - g_shift.y, hz = q.hips.z - g_shift.z;
        const float ix = hx * ct + hy * st, iy = -hx * st + hy * ct;
        const pose::P3 h = {ix, iy * cb + hz * sb, -iy * sb + hz * cb};
        const float ex = h.x - q.hips.x, ey = h.y - q.hips.y, ez = h.z - q.hips.z;
        q.hips = h;
        for (auto& l : q.leg) l.foot.x += ex, l.foot.y += ey, l.foot.z += ez;
        to = vec(at.x + dy * g_shift.x + dx * g_shift.y, at.y - dx * g_shift.x + dy * g_shift.y, at.z + g_shift.z);
        g_stood = at;
    }
    place(A.tg.e, to, A.vhag, A.vhead);
    g_him = {to, A.vhag, A.vhead, g_lean ? back : 0.f, g_lean ? turn : 0.f, true};
    if (g_lean) {
        ENTITY::SET_ENTITY_ROTATION(A.tg.e, vec(back * kDeg, 0, (A.vhead + turn) * kDeg), 2, TRUE);
        q.flipPitch += back, q.flipYaw -= turn;
        g_leant = true;
    }
    pose::set(q, {w, w, w, w}, pose::Other);
    g_heldW = w;
}
void upright() {
    g_him.on = false;
    if (!g_leant) return;
    g_leant = false;
    // (In the slow world he falls from where he is: moved back up under the pose, his hat stayed behind for seconds, folded over)
    if (A.k == Knife && g_stayLow && move::worldScale() < 0.6f) return;
    if (!A.tg.e.valid() || !ENTITY::DOES_ENTITY_EXIST(A.tg.e)) return;
    if (g_shift.x != 0 || g_shift.y != 0 || g_shift.z != 0) place(A.tg.e, g_stood, A.vhag, A.vhead), g_shift = {};
    ENTITY::SET_ENTITY_ROTATION(A.tg.e, vec(0, 0, A.vhead * kDeg), 2, TRUE);
    pose::set(g_heldPose, {g_heldW, g_heldW, g_heldW, g_heldW}, pose::Other);
}

// ---- the poses
Pose P(void (*f)(Pose&), Pose from) { return f(from), from; }
Pose punchWind() {  // coiled up: the weight on the back leg, the fist behind the ribs, the other hand measures the distance
    return P([](Pose& p) {
        p.hips = {0.03f, -0.09f, -0.15f}, p.hipYaw = -46, p.chestYaw = -36, p.chestPitch = 5, p.chestRoll = 7, p.hipPitch = 2, p.headPitch = 6;
        p.leg[0].foot = {-0.02f, 0.40f, 0.09f}, p.leg[0].pitch = -10, p.leg[1].foot = {0.08f, -0.32f, 0.01f}, p.leg[1].pitch = 10, p.leg[1].knee = {0.45f, 1, 0};
        p.arm[0].hand = {0.10f, 0.42f, 0.05f}, p.arm[0].elbow = {-0.8f, 0, -0.8f}, p.arm[0].curl = 0.6f;
        p.arm[1].hand = {0.13f, -0.09f, 0.03f}, p.arm[1].elbow = {0.7f, -1, -0.12f}, p.arm[1].curl = 1;  // like a drawn bow
    }, moves::guard());
}
const std::vector<Key>& punchKeys() {
    static const std::vector<Key> k = [] {
        const Pose g = moves::guard(), wind = punchWind();
        const Pose drive = P([](Pose& p) {  // the hips lead, the fist is still behind
            p.hips = {0.f, 0.09f, -0.16f}, p.hipYaw = 6, p.chestYaw = -30, p.chestPitch = 9, p.hipPitch = 6, p.chestRoll = 3;
            p.leg[0].foot = {-0.03f, 0.50f, 0}, p.leg[0].pitch = 0, p.leg[1].foot = {0.07f, -0.36f, 0.05f}, p.leg[1].pitch = 32, p.leg[1].toe = 12;
            p.arm[1].hand = {0.15f, -0.05f, 0.02f}, p.arm[1].elbow = {0.8f, -0.9f, -0.1f};
            p.arm[0].hand = {0.02f, 0.30f, -0.04f};
        }, wind);
        const Pose hit = P([](Pose& p) {
            p.hips = {-0.02f, 0.25f, -0.15f}, p.hipYaw = 32, p.chestYaw = 38, p.chestPitch = 13, p.chestRoll = -5, p.hipPitch = 9, p.headPitch = 2;
            p.leg[0].foot = {-0.03f, 0.52f, 0}, p.leg[1].foot = {0.06f, -0.42f, 0.10f}, p.leg[1].pitch = 48, p.leg[1].toe = 28;
            p.arm[0].hand = {-0.12f, 0.00f, -0.20f}, p.arm[0].elbow = {-0.5f, -1, -0.2f}, p.arm[0].curl = 1;
            p.arm[1].hand = {-0.12f, 0.50f, 0.06f}, p.arm[1].elbow = {0.8f, 0, -0.5f}, p.arm[1].bend = 0;
        }, drive);
        const Pose over = P([](Pose& p) {
            p.hips = {-0.04f, 0.29f, -0.19f}, p.hipYaw = 44, p.chestYaw = 50, p.chestPitch = 22, p.chestRoll = -7, p.hipPitch = 11, p.headPitch = 2;
            p.arm[1].hand = {-0.34f, 0.36f, -0.10f}, p.arm[1].elbow = {0.9f, 0.2f, -0.2f};
            p.arm[0].hand = {-0.18f, -0.12f, -0.26f};
        }, hit);
        return std::vector<Key>{{0.f, g, 's'}, {0.17f, wind, 'o'}, {0.20f, wind, 'l'}, {0.245f, drive, 's'}, {0.29f, hit, 'i'}, {0.345f, hit, 'l'}, {0.50f, over, 'o'}, {0.86f, g, 's'}};
    }();
    return k;
}
constexpr float kPunchWound = 0.222f, kPunchAt = 0.284f, kPunchEnd = 0.74f;
// The vibrating hand: he has him by the shoulder, the hand comes up between them and blurs, it is drawn back
// beside the head, goes into the chest in a straight line and stays there; then it is torn out.
constexpr float kVibeShow = 0.14f, kVibeDraw = 0.34f, kVibeIn = 0.51f, kVibeOut = 1.42f, kVibeEnd = 1.95f;
const std::vector<Key>& vibeKeys() {
    static const std::vector<Key> k = [] {
        const Pose g = moves::guard();
        const Pose show_ = P([](Pose& p) {  // the flat hand upright before his shoulder: look at it
            p.hips = {0, 0.03f, -0.07f}, p.hipYaw = -16, p.chestYaw = -10, p.chestPitch = 3, p.headPitch = 5;
            p.arm[1].hand = {0.12f, 0.31f, 0.10f}, p.arm[1].elbow = {0.30f, 0, -1}, p.arm[1].curl = 0.05f, p.arm[1].roll = 0;
        }, g);
        const Pose wind = P([](Pose& p) {  // drawn back, level with the ear, the fingers point at him
            p.hips = {0.02f, -0.05f, -0.11f}, p.hipYaw = -36, p.chestYaw = -28, p.chestPitch = 5, p.headPitch = 6;
            p.arm[1].hand = {0.12f, 0.07f, -0.05f}, p.arm[1].elbow = {0.30f, -1, -0.30f};
            p.arm[0].hand = {0.02f, 0.36f, -0.06f}, p.arm[0].elbow = {-0.7f, 0, -0.8f}, p.arm[0].curl = 0.25f;  // (it points the way)
        }, show_);
        const Pose in = P([](Pose& p) {  // the whole body goes behind it
            p.hips = {0, 0.14f, -0.12f}, p.hipYaw = 10, p.chestYaw = 14, p.chestPitch = 9, p.hipPitch = 4, p.headPitch = 8;
            p.leg[0].foot = {-0.04f, 0.44f, 0}, p.leg[1].pitch = 34, p.leg[1].foot = {0.06f, -0.36f, 0.07f}, p.leg[1].toe = 14;
            p.arm[1].hand = {-0.06f, 0.40f, -0.12f}, p.arm[1].elbow = {0.8f, -0.3f, -0.6f};
            p.arm[0].hand = {-0.13f, -0.08f, -0.30f}, p.arm[0].elbow = {-0.55f, -1, 0.1f}, p.arm[0].curl = 1, p.chestYaw = 20;
        }, wind);
        Pose out = wind;
        out.hips = {0.01f, -0.06f, -0.08f}, out.hipYaw = -30, out.chestYaw = -24, out.headPitch = 12;
        out.arm[1].hand = {0.18f, 0.06f, -0.22f}, out.arm[1].elbow = {0.5f, -1, 0}, out.arm[1].curl = 0.25f;
        return std::vector<Key>{{0.f, g, 's'}, {kVibeShow, show_, 'o'}, {kVibeDraw, show_, 'l'}, {0.44f, wind, 's'}, {kVibeIn, in, 'i'}, {kVibeOut - 0.03f, in, 'l'}, {kVibeOut + 0.06f, out, 'o'}, {1.70f, out, 'l'}, {2.05f, g, 's'}};
    }();
    return k;
}
Pose throwCharge() {  // side on, low, the hand out to the side where the charge gathers, the other one points the way
    return P([](Pose& p) {
        p.hips = {0.04f, -0.08f, -0.14f}, p.hipYaw = -44, p.chestYaw = -26, p.chestPitch = 7, p.chestRoll = 5, p.headPitch = 5;
        p.leg[0].foot = {-0.04f, 0.32f, 0}, p.leg[0].pitch = -2, p.leg[1].foot = {0.10f, -0.32f, 0}, p.leg[1].pitch = 4, p.leg[1].knee = {0.55f, 1, 0};
        p.arm[0].hand = {0.02f, 0.44f, -0.02f}, p.arm[0].elbow = {-0.8f, 0, -0.8f}, p.arm[0].curl = 0.2f;
        p.arm[1].hand = {0.33f, -0.12f, -0.04f}, p.arm[1].elbow = {0.6f, -0.7f, -0.7f}, p.arm[1].curl = 0.38f, p.arm[1].roll = -50, p.arm[1].bend = -12;
    }, moves::guard());
}
const std::vector<Key>& throwKeys() {
    static const std::vector<Key> k = [] {
        const Pose g = moves::guard(), charge = throwCharge();
        const Pose coil = P([](Pose& p) {  // wound up as far as it goes, the front foot off the ground
            p.hips = {0.05f, -0.16f, -0.13f}, p.hipYaw = -58, p.chestYaw = -44, p.chestPitch = -9, p.chestRoll = 11, p.headPitch = 1;
            p.leg[0].foot = {-0.02f, 0.28f, 0.17f}, p.leg[0].pitch = 8, p.leg[1].foot = {0.10f, -0.28f, 0};
            p.arm[0].hand = {0.06f, 0.46f, 0.12f}, p.arm[0].curl = 0.15f;
            p.arm[1].hand = {0.20f, -0.40f, 0.12f}, p.arm[1].elbow = {0.9f, -0.5f, 0.1f}, p.arm[1].curl = 0.42f, p.arm[1].bend = -26, p.arm[1].roll = 0;
        }, charge);
        const Pose drive = P([](Pose& p) {  // the step, the hips come round, the arm lies back
            p.hips = {0.01f, 0.08f, -0.17f}, p.hipYaw = 0, p.chestYaw = -34, p.chestPitch = -8, p.chestRoll = 8, p.hipPitch = 4;
            p.leg[0].foot = {-0.03f, 0.54f, 0}, p.leg[0].pitch = 0, p.leg[1].foot = {0.08f, -0.36f, 0.05f}, p.leg[1].pitch = 30, p.leg[1].toe = 12;
            p.arm[0].hand = {-0.06f, 0.20f, -0.10f}, p.arm[0].elbow = {-0.7f, -0.8f, -0.2f}, p.arm[0].curl = 0.6f;
            p.arm[1].hand = {0.26f, -0.26f, 0.26f}, p.arm[1].elbow = {1, 0.2f, 0.2f}, p.arm[1].bend = -34;
        }, coil);
        const Pose go = P([](Pose& p) {
            p.hips = {-0.02f, 0.24f, -0.15f}, p.hipYaw = 28, p.chestYaw = 36, p.chestPitch = 15, p.chestRoll = -6, p.hipPitch = 8;
            p.leg[1].foot = {0.06f, -0.44f, 0.10f}, p.leg[1].pitch = 46, p.leg[1].toe = 26;
            p.arm[0].hand = {-0.16f, -0.04f, -0.24f}, p.arm[0].elbow = {-0.6f, -1, 0}, p.arm[0].curl = 0.8f;
            p.arm[1].hand = {-0.08f, 0.49f, 0.13f}, p.arm[1].elbow = {0.9f, 0, -0.3f}, p.arm[1].curl = 0.03f, p.arm[1].bend = 8;
        }, drive);
        const Pose over = P([](Pose& p) {
            p.hips = {-0.04f, 0.28f, -0.22f}, p.hipYaw = 42, p.chestYaw = 48, p.chestPitch = 30, p.hipPitch = 10;
            p.leg[1].foot = {0.06f, -0.36f, 0.20f}, p.leg[1].pitch = 62;
            p.arm[1].hand = {-0.32f, 0.32f, -0.26f}, p.arm[1].elbow = {0.9f, 0.3f, 0}, p.arm[1].curl = 0.2f;
        }, go);
        return std::vector<Key>{{0.f, g, 's'}, {0.26f, charge, 'o'}, {0.45f, charge, 'l'}, {0.60f, coil, 's'}, {0.685f, drive, 'i'}, {0.735f, go, 'i'}, {0.77f, go, 'l'}, {0.93f, over, 'o'}, {1.30f, g, 's'}};
    }();
    return k;
}
constexpr float kThrowHold = 0.44f, kThrowAt = 0.725f, kThrowEnd = 1.12f, kThrowMore = 1.3f;

// ---- the many blows: each one another one. Given for the right arm; the left one mirrors it.
struct Blow {
    pose::P3 load, hit, elbow;     // the fist before it and in it, where the elbow points
    float yaw, pitch, roll, hip;   // the trunk in it
    float low;                     // how deep he stands
    int part;                      // where it lands: 0 the head, 1 the body, 2 from below, 3 from the side
};
const Blow kStraight{{0.03f, 0.06f, -0.12f}, {-0.14f, 0.50f, 0.09f}, {0.5f, -0.4f, -1}, 32, 10, -3, 14, 0.11f, 0},
    kBelly{{0.05f, 0.04f, -0.22f}, {-0.13f, 0.48f, -0.20f}, {0.6f, -0.5f, -0.8f}, 30, 22, -4, 14, 0.23f, 1},
    kHook{{0.27f, 0.12f, 0.02f}, {-0.29f, 0.36f, 0.10f}, {1, 0.1f, 0.15f}, 48, 7, 5, 26, 0.12f, 3},
    kUpper{{0.07f, 0.10f, -0.34f}, {-0.14f, 0.36f, 0.21f}, {0.2f, -0.3f, -1}, 28, -8, -8, 22, 0.03f, 2},
    kLiver{{0.23f, 0.02f, -0.26f}, {-0.25f, 0.37f, -0.18f}, {1, 0, -0.2f}, 42, 18, 9, 24, 0.22f, 1},
    kOver{{0.14f, -0.08f, 0.25f}, {-0.13f, 0.47f, 0.05f}, {0.9f, 0.1f, 0.6f}, 40, 20, 8, 18, 0.13f, 0},
    kBack{{-0.27f, 0.24f, 0.03f}, {0.09f, 0.49f, 0.09f}, {0.9f, 0, -0.2f}, -16, 6, 0, -8, 0.10f, 3};
// (the hips throw each one, the knees give: "legs and hips work along")
const Blow* const kBlow[] = {&kStraight, &kStraight, &kHook, &kUpper, &kStraight, &kLiver, &kBelly, &kOver, &kUpper, &kHook, &kStraight, &kBelly, &kLiver, &kStraight, &kBack, &kUpper, &kOver};
constexpr int kBlows = sizeof(kBlow) / sizeof(kBlow[0]);  // the punch after them is the eighteenth
constexpr float kBeat = 0.074f;
pose::P3 along(const pose::P3& a, const pose::P3& b, float u) { return {a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * u, a.z + (b.z - a.z) * u}; }
Pose flurry(float b) {  // B: counted in blows, number I lands at I + 0.5; the left hand has the even ones
    Pose p = moves::guard();
    const auto at = [&](int i) -> const Blow& { return *kBlow[std::min(std::max(i, 0), kBlows - 1)]; };
    // the trunk swings from one to the next
    const int i = static_cast<int>(std::floor(b - 0.5f));
    const float u = moves::smooth(b - 0.5f - i);
    const auto trunk = [&](int n, float w) {
        const Blow& k = at(n);
        const float s = n & 1 ? 1.f : -1.f;
        p.chestYaw += (4 + s * k.yaw) * w, p.chestPitch += k.pitch * w, p.chestRoll -= s * k.roll * w, p.hipYaw += (-4 + s * k.hip * 1.35f) * w, p.hips.z -= k.low * w;
        p.hips.x += s * (0.030f + 0.0012f * k.hip) * w, p.hips.y += (k.part == 2 ? 0.02f : 0.05f) * w, p.hipRoll += s * 4.f * w;
    };
    p.hips = {0, 0.11f, -0.04f}, p.hipYaw = 0, p.chestYaw = 0, p.chestPitch = 0, p.hipPitch = 7, p.headPitch = 4;
    trunk(i, 1 - u), trunk(i + 1, u);
    // the weight goes from one leg to the other: the heel on the side he strikes with comes up and turns out
    const float over = std::sin((b - 0.5f) * 3.14159265f);  // -1 on the left ones .. 1 on the right ones
    p.leg[0].foot = {-0.05f, 0.34f, 0.f}, p.leg[1].foot = {0.08f, -0.34f, 0.f};
    p.leg[0].pitch = 6.f + 12.f * std::max(0.f, -over), p.leg[1].pitch = 22.f + 20.f * std::max(0.f, over), p.leg[1].toe = 14.f;
    p.leg[0].knee = {0.10f + 0.20f * over, 1, 0}, p.leg[1].knee = {0.35f - 0.25f * over, 1, 0};
    for (int a = 0; a < 2; a++) {
        const float s = a ? 1.f : -1.f;
        int last = static_cast<int>(std::floor(b - 0.5f));  // the last one this hand struck
        if ((last & 1) != a) last--;
        const Blow &was = at(last), &next = at(last + 2);
        const float x = b - 0.5f - last;  // 0 at it .. 2 at the next one
        pose::P3 h;
        if (last < 0) h = x < 1 ? was.load : along(next.load, next.hit, std::pow(std::max(0.f, x - 1), 1.5f));
        else if (x < 1) h = along(was.hit, next.load, moves::smooth(x));
        else h = along(next.load, next.hit, std::pow(x - 1, 1.5f));
        const pose::P3 e = along(was.elbow, next.elbow, moves::smooth(clampf(x - 0.4f, 0, 1)));
        p.arm[a].hand = {s * h.x, h.y, h.z}, p.arm[a].elbow = {s * e.x, e.y, e.z}, p.arm[a].curl = 1, p.arm[a].roll = 0, p.arm[a].bend = 0;
    }
    return p;
}
// Hit again and again: every blow throws him the way it came, on top of what the ones before it did, so that he is never
// twice the same. AGE: since number I landed; TIRED 0..1: his knees give more and more.
Pose shaken(float age, int i, float tired) {
    Pose p = pose::stand();
    p.hips = {0, -0.05f, -0.06f - 0.07f * tired}, p.hipPitch = 3, p.chestPitch = 1 + 8 * tired, p.headPitch = 6 * tired;
    float up = 0, side = 0, fold = 0;
    for (int j = 0; j < 4 && i - j >= 0; j++) {
        const int n = i - j;
        const float a = age + j * kBeat, k = (1.05f + 0.20f * ((n * 5) % 3)) * std::min(1.f, 0.45f + a / 0.025f) * std::exp(-std::max(0.f, a - 0.030f) * 15.f), s = (n & 1) ? -1.f : 1.f;
        const int part = n < kBlows ? kBlow[n]->part : 0;
        p.hips.x += (part == 3 ? 0.075f : 0.045f) * s * k, p.hips.y -= (part == 1 ? 0.11f : 0.05f) * k, p.hips.z += (part == 2 ? 0.06f : part == 1 ? -0.03f : 0.f) * k;
        p.hipPitch -= (part == 1 ? -9.f : 7.f) * k, p.hipYaw += s * (part == 3 ? 16.f : 7.f) * k;
        p.chestPitch += (part == 1 ? 31.f : part == 2 ? -26.f : -17.f) * k, p.chestYaw += s * (part == 3 ? 38.f : part == 2 ? 8.f : 22.f) * k, p.chestRoll += s * (part == 3 ? 15.f : 7.f) * k;
        p.headYaw += s * (part == 3 ? 52.f : part == 1 ? 8.f : 26.f) * k, p.headPitch += (part == 1 ? 18.f : part == 2 ? -42.f : -30.f) * k;
        up += (part == 1 ? 0.10f : 0.24f) * k, side += s * (part == 3 ? 0.18f : 0.08f) * k, fold += (part == 1 ? 1.f : 0.f) * k;
    }
    p.headYaw = clampf(p.headYaw, -68.f, 68.f), p.headPitch = clampf(p.headPitch, -52.f, 34.f), p.chestPitch = clampf(p.chestPitch, -23.f, 34.f), p.hipPitch = clampf(p.hipPitch, -9.f, 16.f);
    for (int a = 0; a < 2; a++) {
        const float sd = a ? 1.f : -1.f;
        // the arms fly after the trunk, the one on the far side higher
        p.arm[a].hand = {sd * (0.17f + 0.10f * up) + side, 0.14f + 0.42f * up - 0.10f * fold, -0.33f + 0.75f * up * (1.f + 0.5f * sd * side * 4.f) + 0.10f * fold}, p.arm[a].elbow = {sd, -0.6f, -0.4f}, p.arm[a].curl = 0.30f;
        p.leg[a].foot = {sd * 0.07f, a ? -0.16f : 0.13f, 0}, p.leg[a].knee = {sd * 0.3f, 1, 0}, p.leg[a].pitch = a ? 14.f : 0.f;
    }
    return p;
}
Pose dazed(float age) {  // the blows have stopped, the last one is being wound up: he hangs there
    Pose p = shaken(kBeat + age, kBlows - 1, 1.f);
    const float u = moves::smooth(age / 0.16f);
    p.chestPitch += 10 * u, p.headPitch += 16 * u, p.headYaw += 8 * u, p.hips.z -= 0.03f * u, p.hips.y += 0.03f * u;
    return p;
}
// ---- the feet: they stay where they stand on the ground, and one after the other steps when he has moved on from it
struct Feet {
    bool on = false;
    Vector3 at[2]{}, from[2]{}, to[2]{};
    float u[2] = {1, 1};
} g_mine, g_his;
void plant(Feet& f, const Vector3& pos, float head, Pose& p, float dt, float reach, float inTime) {
    float dx, dy;
    headingDir(head, dx, dy);
    for (int i = 0; i < 2; i++) {
        const float sd = (i ? 1.f : -1.f) * 0.09f, lx = p.leg[i].foot.x + sd, ly = p.leg[i].foot.y;
        const Vector3 want = vec(pos.x + dy * lx + dx * ly, pos.y - dx * lx + dy * ly, pos.z);
        if (!f.on) f.at[i] = f.from[i] = f.to[i] = want, f.u[i] = 1;
        const float ox = want.x - f.at[i].x, oy = want.y - f.at[i].y, off = std::hypot(ox, oy);
        float lift = 0;
        if (f.u[i] >= 1.f && off > reach && (f.u[1 - i] >= 0.75f || off > reach * 2.2f)) f.from[i] = f.at[i], f.to[i] = vec(want.x + ox * 0.45f, want.y + oy * 0.45f, pos.z), f.u[i] = 0;
        if (f.u[i] < 1.f) {
            f.u[i] = std::min(1.f, f.u[i] + dt / inTime);
            const float w = moves::smooth(f.u[i]);
            f.at[i] = vec(f.from[i].x + (f.to[i].x - f.from[i].x) * w, f.from[i].y + (f.to[i].y - f.from[i].y) * w, pos.z);
            lift = std::sin(f.u[i] * 3.14159265f);
        }
        const float wx = f.at[i].x - pos.x, wy = f.at[i].y - pos.y;
        p.leg[i].foot.x = clampf(wx * dy - wy * dx - sd, -0.45f, 0.45f), p.leg[i].foot.y = clampf(wx * dx + wy * dy, -0.62f, 0.62f);
        p.leg[i].foot.z += 0.10f * lift, p.leg[i].pitch += 24.f * lift;
    }
    f.on = true;
}
// Bones as they stood in the last picture, and the way from a shoulder to a place, as a pose wants it
struct Under { float x = 0, y = 0, z = 0, back = 0, turn = 0; bool on = false; } g_under;  // his own figure under the pose: see under()
// Between two pictures the game has his leaning figure upright again, at times: a joint read from the game then lay as far off as he
// leans (the hand on the shoulder measured 62 cm beside it, his victim took hold of his face; 2026-12-26). The pose knows where it put
// the joints in the figure's own space, and here is known where the figure is drawn. (The same for the one he has hold of. And with
// some figures the game answers with its own arms, hanging down, all through the attack: his hand went for the elbow.)

bool drawnAt(int who, const char* name, const Drawn& d, Vector3& at) {
    pose::P3 v;
    if (!pose::jointOf(who, name, v)) return false;
    const float cb = std::cos(d.back * kDeg), sb = std::sin(d.back * kDeg), y = v.y * cb - v.z * sb, z = v.y * sb + v.z * cb;
    float tx, ty;
    headingDir(d.head + d.turn, tx, ty);
    at = vec(d.feet.x + ty * v.x + tx * y, d.feet.y - tx * v.x + ty * y, d.feet.z + d.hag + z);
    return true;
}
bool seenAt(const char* name, Vector3& at) {
    if (A.ph == None) return false;
    float dx, dy;
    headingDir(A.head, dx, dy);
    const Under& u = g_under;
    return drawnAt(pose::Me, name, {vec(A.pos.x + dy * u.x + dx * u.y, A.pos.y - dx * u.x + dy * u.y, A.pos.z + u.z), A.hag, A.head, u.back, u.turn, true}, at);
}
Vector3 joint(const Entity& e, const char* name) {
    Vector3 at;
    if (same(e, me()) ? seenAt(name, at) : g_him.on && same(e, A.tg.e) && drawnAt(pose::Other, name, g_him, at)) return at;
    const int i = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(e, static_cast<int>(joaat(name)));
    return i < 0 ? ENTITY::GET_ENTITY_COORDS(e, FALSE) : ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(e, i);
}
pose::P3 reach(const Vector3& from, const Vector3& to, float head) {
    float dx, dy;
    headingDir(head, dx, dy);
    const float ex = to.x - from.x, ey = to.y - from.y, ez = to.z - from.z, l = std::sqrt(ex * ex + ey * ey + ez * ez), k = l > 0.505f ? 0.505f / l : 1.f;
    return {(ex * dy - ey * dx) * k, (ex * dx + ey * dy) * k, ez * k};
}
pose::P3 between(const pose::P3& a, const pose::P3& b, float k) { return {a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k, a.z + (b.z - a.z) * k}; }
// Whoever it is that is held: afraid of the hand, then doubled up round it, then arched with the head thrown back, both hands
// at the arm that is in him; cramps run through him, each weaker, until he hangs on it
Pose pinned(float s, float deep) {
    Pose p = pose::stand();
    const float age = s - kVibeIn, in = age >= 0 ? 1.f : 0.f;
    const float scared = moves::smooth(s / 0.12f) * (1.f - moves::smooth(age / 0.03f));
    const float jolt = in * std::exp(-age / 0.09f), weak = moves::smooth((age - 0.52f) / 0.38f);
    const float arch = moves::smooth((age - 0.05f) / 0.09f) * (1.f - 0.8f * moves::smooth((age - 0.60f) / 0.26f));
    const float wave = std::max(0.f, std::sin(age * 6.2832f / 0.20f)), cramp = in * std::exp(-age / 0.55f) * wave * wave * wave;
    const float j = 0.35f * scared + in * (1.f - 0.7f * weak);
    p.hips = {0.006f * rnd() * j, -0.05f * scared - 0.06f * jolt + 0.03f * arch - 0.03f * weak, -0.04f * scared + 0.015f * arch - 0.10f * weak};
    p.chestPitch = -5 * scared + 10 * jolt - 6 * arch - 3 * cramp + 5 * weak + 1.8f * rnd() * j, p.chestYaw = 2.f * rnd() * j, p.chestRoll = 5 * weak;
    p.headPitch = -5 * scared + 18 * jolt - 28 * arch - 7 * cramp + 26 * moves::smooth((age - 0.66f) / 0.2f) + 2.5f * rnd() * j;
    p.headYaw = 16 * scared + 4 * rnd() * j;
    for (int a = 0; a < 2; a++) {
        const float sd = a ? 1.f : -1.f;
        const pose::P3 guard_ = {sd * 0.03f, 0.24f, -0.06f + 0.02f * sd}, wide = {sd * 0.34f, 0.02f, -0.12f}, down = {sd * 0.07f, 0.07f, -0.47f};
        const pose::P3 up = between(down, guard_, scared);
        p.arm[a].hand = between(between(up, wide, moves::smooth(age / 0.05f)), down, moves::smooth((age - 0.55f) / 0.25f));
        p.arm[a].elbow = {sd * 0.8f, -0.5f, -0.7f}, p.arm[a].curl = 0.12f + 0.5f * cramp;
        p.leg[a].foot = {sd * 0.03f, a ? -0.09f : 0.05f, 0.02f * arch}, p.leg[a].pitch = 16 * arch, p.leg[a].knee = {sd * 0.35f, 1, 0};
    }
    // both hands at the arm that is in him
    const float grip = moves::smooth((age - 0.12f) / 0.10f) * (1.f - moves::smooth((age - 0.62f) / 0.16f)) * deep;
    if (grip > 0.01f) {
        const Vector3 el = joint(me(), "SKEL_R_Forearm"), wr = joint(me(), "SKEL_R_Hand");
        float dx, dy;
        headingDir(A.vhead, dx, dy);
        for (int a = 0; a < 2; a++) {
            const float sd = a ? 0.07f : -0.07f, k = a ? 0.12f : 0.36f;
            const Vector3 at = vec(el.x + (wr.x - el.x) * k + dy * sd - dx * 0.02f, el.y + (wr.y - el.y) * k - dx * sd - dy * 0.02f, el.z + (wr.z - el.z) * k - 0.03f);
            p.arm[a].hand = between(p.arm[a].hand, reach(joint(A.tg.e, a ? "SKEL_R_UpperArm" : "SKEL_L_UpperArm"), at, A.vhead), grip);
            p.arm[a].elbow = between(p.arm[a].elbow, {sd * 22.f, 0.15f, -0.55f}, grip);  // out to the sides: a belly is no place for a forearm
            p.arm[a].curl += (0.75f - p.arm[a].curl) * grip;
        }
    }
    return p;
}
// ---- blood: the game's own effects. AWAY and TILT say where it goes (compass degrees; degrees below the horizon).
void spray(const char* fx, const Vector3& at, float away, float tilt, float size) {
    constexpr int kCore = static_cast<int>(0xC27BFEA1u);  // joaat("core")
    if (cfg.fxBlood <= 0.01f || !STREAMING::HAS_NAMED_PTFX_ASSET_LOADED(static_cast<Hash>(kCore))) return;
    size *= std::sqrt(cfg.fxBlood);
    GRAPHICS::USE_PARTICLE_FX_ASSET(kCore);
    vh::invoke<int>(0xAEF262DAD70A4BA1ull, static_cast<int>(joaat(fx)), at, vec((90.f + tilt) * kDeg, 0, (away + 180.f) * kDeg), size, FALSE, FALSE, FALSE, FALSE, 0);
}
// A wound: one shot of the game's own that nobody sees or hears, so that the cloth is torn and red where the hand went in
float g_wound[8] = {0, 0, 1, 0.45f, 0.4f, 0, 300, 0};  // tests: "labwound KIND WHO DAMAGE FROM TO UP SPEED"
void wound(const Vector3& c, float dx, float dy) {
    if (cfg.fxBlood <= 0.01f) return;
    const int w = static_cast<int>(g_wound[0]), who = static_cast<int>(g_wound[1]), dmg = static_cast<int>(g_wound[2]);
    const uint32_t kinds[] = {0x362C337Eu, joaat("weapon_melee_knife"), joaat("weapon_revolver_cattleman"), joaat("weapon_repeater_carbine"), joaat("weapon_pistol_volcanic"), joaat("weapon_bow"), joaat("weapon_shotgun_pump"), joaat("weapon_unarmed"), joaat("weapon_pistol")};
    const float from = g_wound[3], to = g_wound[4], up = g_wound[5];
    MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(vec(c.x - dx * from, c.y - dy * from, c.z + up), vec(c.x + dx * to, c.y + dy * to, c.z), dmg, TRUE, kinds[w % 9], who == 0 ? me() : who == 1 ? A.tg.e : Entity{}, FALSE, g_wound[6], TRUE);
}
struct Bleed { Ped e{}; double next = 0, until = 0; } g_bleed;  // he lies: a pool grows under his chest
void pool(const Vector3& at) {
    float gz = 0;
    if (cfg.fxBlood > 0.2f && collide::ground(at.x, at.y, at.z, at.z - 2.2f, 1e9f, 0, me(), gz)) GRAPHICS::_ADD_BLOOD_POOL(vec(at.x, at.y, gz), TRUE);
}
// The game's strong bursts leave thin red threads standing in the air for seconds: they are cleared away once the drops have fallen.
// (By the world's own clock: in the slow world the blood hangs in the air as long as it should.)
struct Wipe { Vector3 at{}; int next = 0, left = 0; } g_wipe;
void wipeTick() {
    const int now = g_wipe.left ? MISC::GET_GAME_TIMER() : 0;
    if (!g_wipe.left || now < g_wipe.next) return;
    g_wipe.next = now + 500, g_wipe.left--;
    GRAPHICS::REMOVE_PARTICLE_FX_IN_RANGE(g_wipe.at, 1.6f);
}
void bleedTick(double t) {
    if (cfg.test) joltTick(t);
    wipeTick();
    if (g_bleed.until <= 0 || t < g_bleed.next) return;
    g_bleed.next = t + 0.2;
    if (t > g_bleed.until || !g_bleed.e.valid() || !ENTITY::DOES_ENTITY_EXIST(g_bleed.e)) { g_bleed.until = 0; return; }
    const Vector3 c = joint(g_bleed.e, "SKEL_Spine3");
    float gz = 0;
    if (!collide::ground(c.x, c.y, c.z + 0.2f, c.z - 2.f, 1e9f, 0, me(), gz) || c.z - gz > 0.45f) return;
    g_bleed.until = 0;
    pool(vec(c.x, c.y, c.z + 0.2f));
    log("attack: he lies, the blood runs");
}

// ---- him
void show(const Pose& p, float dt, float inTime) {
    A.in = std::min(1.f, A.in + dt / inTime);
    const float w = moves::smooth(A.in);
    A.now = p, A.wt = w;
    pose::set(p, {w, w, w, w});
}
// Jason and Lucia wear the game's clothes, and what hangs loose of them (a shirt below the ribs, shorts) the game works out about ITS
// figure: that one stood upright where he was while the pose struck out half a metre in front of it, and the shirt stayed behind in the
// air (2026-12-26). So the figure itself goes where the pose has his hips, leans and turns with him, and the pose takes exactly that out
// again. (Eased: the camera hangs on the figure. With the knife it leans half of the way: its legs hang from it, and shorts on them.)

void under(float dt) {
    if (!pose::clothed() || !g_underOn) return;
    const Pose& p = A.now;
    const float w = A.wt, e = g_under.on ? 1.f - std::exp(-dt / 0.045f) : 1.f;
    const auto to = [&](float& v, float want) { v += (want - v) * e; };
    to(g_under.x, p.hips.x * w), to(g_under.y, p.hips.y * w), to(g_under.z, clampf(p.hips.z, -0.45f, 0.05f) * w);
    to(g_under.back, clampf(-p.hipPitch - 0.55f * p.chestPitch, -40.f, 25.f) * w * g_underLean * (A.k == Knife ? 0.5f : 1.f)), to(g_under.turn, clampf(p.hipYaw + 0.45f * p.chestYaw, -75.f, 75.f) * w);
    g_under.on = true;
    const Under& u = g_under;
    float dx, dy;
    headingDir(A.head, dx, dy);
    constexpr float kHips = 0.055f;  // over the middle of the figure
    const float ct = std::cos(u.turn * kDeg), st = std::sin(u.turn * kDeg), cb = std::cos(u.back * kDeg), sb = std::sin(u.back * kDeg);
    const float hx = p.hips.x - u.x, hy = p.hips.y - u.y, hz = kHips + p.hips.z - u.z;
    const float ix = hx * ct + hy * st, iy = -hx * st + hy * ct;
    Pose q = p;
    q.hips = {ix, iy * cb + hz * sb, -iy * sb + hz * cb - kHips};
    const float ex = q.hips.x - p.hips.x, ey = q.hips.y - p.hips.y, ez = q.hips.z - p.hips.z;
    for (auto& l : q.leg) l.foot.x += ex, l.foot.y += ey, l.foot.z += ez;
    q.flipPitch += u.back, q.flipYaw -= u.turn;
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me(), vec(A.pos.x + dy * u.x + dx * u.y, A.pos.y - dx * u.x + dy * u.y, A.pos.z + A.hag + u.z), FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(me(), vec(u.back * kDeg, 0, (A.head + u.turn) * kDeg), 2, TRUE);
    pose::set(q, {w, w, w, w});
}
void fromUnder() {
    if (!g_under.on) return;
    g_under = Under();
    place(me(), A.pos, A.hag, A.head);
    ENTITY::SET_ENTITY_ROTATION(me(), vec(0, 0, A.head * kDeg), 2, TRUE);
}
void freeze(bool on) {
    if (on == A.frozen) return;
    A.frozen = on;
    ENTITY::FREEZE_ENTITY_POSITION(me(), on);
    if (!on) ENTITY::SET_ENTITY_VELOCITY(me(), vec(0, 0, 0));
}
// A long gun he carried in his left hand is not to be swung about with the blows: out of sight until the attack is over.
Entity g_gun[16];
void guns(bool away) {
    if (!away) {
        for (Entity& e : g_gun)
            if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) ENTITY::SET_ENTITY_VISIBLE(e, TRUE);
        for (Entity& e : g_gun) e = Entity{};
        return;
    }
    for (int i = 0; i < 16; i++) {
        const Entity e = WEAPON::GET_CURRENT_PED_WEAPON_ENTITY_INDEX(me(), i);
        if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e) || e == knife::object() || !ENTITY::IS_ENTITY_VISIBLE(e)) continue;
        if (cfg.test) log("attack: weapon %d %016llx out of sight", i, static_cast<unsigned long long>(ENTITY::GET_ENTITY_MODEL(e)));
        ENTITY::SET_ENTITY_VISIBLE(e, FALSE);
        g_gun[i] = e;
    }
}
void next(Phase p, double t) { A.ph = p, A.t0 = t, A.last = A.now; }
void end(const char* why) {
    if (A.ph == None) return;
    letLoose();
    knife::show(false);
    fromUnder();
    freeze(false);
    guns(false);
    pose::off();
    fist::hold(false);
    audio::hand(0.f);
    move::haltForTeleport();
    log("attack: %s over (%s) after %.2f s, %s", name(A.k), why, now() - A.born, A.hit ? "hit" : "nothing hit");
    A = Attack();
    g_next = now() + 0.12;
}
// One step along the run-up. False: something stands in the way, or there is no ground.
bool step(float len, const char** why) {
    float dx, dy;
    headingDir(A.head, dx, dy);
    const Ped p = me();
    for (float h : {0.45f, 1.05f, 1.6f}) {
        const collide::Face f = collide::solid(vec(A.pos.x, A.pos.y, A.pos.z + h), vec(dx, dy, 0), len + 0.42f, p, Entity{});
        if (f.hit && !(f.ent.valid() && A.have && same(f.ent, A.tg.e)) && !(f.haveN && std::fabs(f.n.z) > 0.6f)) return *why = "the way is blocked", false;
    }
    float gz = 0;
    const float nx = A.pos.x + dx * len, ny = A.pos.y + dy * len;
    if (!collide::ground(nx, ny, A.pos.z + 0.85f + len * 0.5f, A.pos.z - 3.2f - len, 1e9f, 0, p, gz)) return *why = "no ground there", false;
    const float dz = gz - A.pos.z;
    A.pos = vec(nx, ny, A.pos.z + clampf(dz, -0.10f - len * 0.8f, 0.12f + len * 0.9f));
    A.way += len;
    return true;
}
// He draws back from whom he lets go: otherwise the falling man came down over his legs.
void retreat(float len) {
    float dx, dy, gz = 0;
    headingDir(A.head, dx, dy);
    const float nx = A.pos.x - dx * len, ny = A.pos.y - dy * len;
    for (float h : {0.45f, 1.05f})
        if (collide::solid(vec(A.pos.x, A.pos.y, A.pos.z + h), vec(-dx, -dy, 0), len + 0.42f, me(), Entity{}).hit) return;
    if (!collide::ground(nx, ny, A.pos.z + 0.5f, A.pos.z - 0.6f, 1e9f, 0, me(), gz)) return;
    A.pos = vec(nx, ny, A.pos.z + clampf(gz - A.pos.z, -0.06f, 0.06f));
    place(me(), A.pos, A.hag, A.head);
}
float gapToCar(float dx, float dy) {  // from him to its side
    Vector3 at;
    if (collide::hits(vec(A.pos.x, A.pos.y, A.pos.z + 0.75f), vec(A.pos.x + dx * 60.f, A.pos.y + dy * 60.f, A.pos.z + 0.6f), A.tg.e, at))
        return std::hypot(at.x - A.pos.x, at.y - A.pos.y);
    return std::max(0.f, std::hypot(A.tg.at.x - A.pos.x, A.tg.at.y - A.pos.y) - 1.3f);
}
// Round the one he strikes, a little with every blow, and after him when he staggers back.
void orbit(float dt, float degPerSec) {
    if (!A.held) return;
    const float ex = A.pos.x - A.vpos.x, ey = A.pos.y - A.vpos.y, r = std::max(0.3f, std::hypot(ex, ey));
    if (A.turn == 0) A.turn = (std::rand() & 1) ? 1.f : -1.f;
    const float a = std::atan2(ey, ex) + A.turn * degPerSec * kDeg * dt, nr = r + (A.stop - r) * (1.f - std::exp(-dt * 14.f));
    const float nx = A.vpos.x + std::cos(a) * nr, ny = A.vpos.y + std::sin(a) * nr, mx = nx - A.pos.x, my = ny - A.pos.y, l = std::hypot(mx, my);
    float gz = A.pos.z;
    if (l > 0.0005f) {
        const collide::Face f = collide::solid(vec(A.pos.x, A.pos.y, A.pos.z + 0.9f), vec(mx / l, my / l, 0), l + 0.45f, me(), A.tg.e);
        if ((f.hit && !(f.ent.valid() && same(f.ent, A.tg.e))) || !collide::ground(nx, ny, A.pos.z + 0.4f, A.pos.z - 0.45f, 1e9f, 0, me(), gz)) A.turn = -A.turn;  // no way there: back round the other side
        else A.pos = vec(nx, ny, A.pos.z + clampf(gz - A.pos.z, -0.04f, 0.04f));
    }
    A.head = turnTo(A.head, dirHeading(A.vpos.x - A.pos.x, A.vpos.y - A.pos.y), 900.f * dt);
    place(me(), A.pos, A.hag, A.head);
}
// The one who is struck gives way: back by LEN, but not into a wall.
void drive(float dx, float dy, float len) {
    if (!A.held) return;
    const collide::Face f = collide::solid(vec(A.vpos.x, A.vpos.y, A.vpos.z + 0.8f), vec(dx, dy, 0), len + 0.35f, Ped(A.tg.e), me());
    float gz = 0;
    if (f.hit || !collide::ground(A.vpos.x + dx * len, A.vpos.y + dy * len, A.vpos.z + 0.4f, A.vpos.z - 0.45f, 1e9f, 0, me(), gz)) return;
    A.vpos = vec(A.vpos.x + dx * len, A.vpos.y + dy * len, A.vpos.z + clampf(gz - A.vpos.z, -0.04f, 0.04f));
    A.tg.at.x += dx * len, A.tg.at.y += dy * len;
}
void dustAt(const Vector3& feet, float dx, float dy, float k) {  // he pushes off or comes to a stand
    const float at[3] = {feet.x, feet.y, feet.z + 0.05f}, d[3] = {dx, dy, 0};
    gfx::hit(3, at, d, k, feet.z, 0.f);
}
void impactAt(float strength, float bolts = 1.f) {  // the blow that lands: where the fist is, not in the other's middle
    float dx, dy;
    headingDir(A.head, dx, dy);
    Vector3 at = A.tg.at;
    const float d = std::hypot(at.x - A.pos.x, at.y - A.pos.y), back = std::min(d - 0.4f, A.car ? 0.f : 0.18f);
    if (A.car) at = vec(A.pos.x + dx * 0.95f, A.pos.y + dy * 0.95f, A.pos.z + 1.05f);
    else if (back > 0) at = vec(at.x - dx * back, at.y - dy * back, at.z);
    const float dir3[3] = {dx, dy, 0.1f};
    gfx::hit(1, &at.x, dir3, strength, A.pos.z, bolts);
    flare(at, 9.f, 900.f * strength * (0.25f + 0.75f * bolts), 0.22f);
    if (strength > 0.6f) audio::boom(0.55f + 0.5f * strength);
    else if (A.k != Vibe) audio::impact(strength);
    shake(strength > 0.6f ? 0.55f + 1.05f * strength : 0.35f + 0.65f * strength);
}
constexpr float kKnifeShow = 0.20f;  // the knife is seen before he goes
Pose knifeReady();
void runUp(double t, float dt) {
    if (A.have) {
        if (!fist::same(A.tg) || (!A.car && fist::down(A.tg.e))) A.have = false;
        else {
            const Vector3 at = ENTITY::GET_ENTITY_COORDS(A.tg.e, FALSE);
            A.tg.at = vec(at.x, at.y, at.z + (A.car ? 0.15f : 0.25f));
        }
    }
    if (A.k == Knife && static_cast<float>(t - A.born) < kKnifeShow) {  // first the knife, then he goes
        if (!knife::shown()) knife::show(true), gamesound::knifeDraw(A.pos);
        if (A.have) A.head = turnTo(A.head, dirHeading(A.tg.at.x - A.pos.x, A.tg.at.y - A.pos.y), 900.f * dt);
        const float u = static_cast<float>(t - A.born) / kKnifeShow;
        place(me(), A.pos, A.hag, A.head);
        return show(pose::mix(A.last, knifeReady(), moves::smooth(u / 0.7f)), dt, 0.06f);
    }
    float dx, dy, rem, straight = 1.f;  // how far he faces the one he runs at: he turns first, then he runs, never at a wall beside it
    if (A.have) {
        const float ex = A.tg.at.x - A.pos.x, ey = A.tg.at.y - A.pos.y, d = std::sqrt(ex * ex + ey * ey);
        if (d > 0.3f) {
            A.head = turnTo(A.head, dirHeading(ex, ey), (A.v < 3.f ? 2400.f : 1500.f) * dt);
            straight = clampf(1.f - (std::fabs(wrap180(dirHeading(ex, ey) - A.head)) - 6.f) / 34.f, 0.f, 1.f);
        }
        headingDir(A.head, dx, dy);
        rem = A.car ? gapToCar(ex / std::max(0.01f, d), ey / std::max(0.01f, d)) - 0.62f : d - A.stop;
    } else {
        headingDir(A.head, dx, dy);
        fist::Target g;
        if (fist::ahead(vec(A.pos.x, A.pos.y, A.pos.z + 1.f), A.head, 4.f + A.v * 0.3f, g)) {
            A.tg = g, A.have = true, A.car = g.car;
            log("attack: %s in the way, %.1f m ahead: that is the target", g.car ? "a vehicle" : "somebody", g.dist);
            return;
        }
        rem = 9.f - A.way;
        if (A.k == Punch && fist::downAhead(vec(A.pos.x, A.pos.y, A.pos.z + 1.f), A.head, rem + 1.f, g)) rem = std::min(rem, std::max(0.f, g.dist - 0.95f));
    }
    // as fast as the distance asks for, and down again in time
    // (in the reference he is simply there, after two to four pictures. So about 0.15 s, however far it is)
    const float top = clampf((A.way + rem) / 0.12f, 14.f, 150.f);
    if (A.way == 0.f && rem > 1.5f) dustAt(A.pos, -dx, -dy, clampf(rem / 7.f, 0.6f, 1.6f));
    // (the punch takes the speed along into the blow)
    A.v = std::min({A.v + 900.f * dt, top, std::sqrt(2.f * 900.f * std::max(0.f, rem)) + (A.k == Punch ? 16.f : 6.f)});
    if (straight < 1.f && A.way < 1.f) A.v *= straight;
    const float len = std::min(A.v * dt * straight, std::max(0.f, rem));
    const char* why = "";
    if (len > 0.001f && !step(len, &why)) {  // no way on: the blow comes where he stands, and hits only what is within his reach
        log("attack: %s, %.1f m on: he strikes where he stands", why, A.way);
        A.have = false, rem = 0;
    }
    A.gait += moves::cadence(A.v) * dt;
    place(me(), A.pos, A.hag, A.head);
    Pose p = moves::run(A.gait, clampf(A.v / 26.f, 0.25f, 1.f), 1.25f);
    const float near_ = 1.f - clampf(rem / std::max(1.2f, A.v * (A.k == Punch ? 0.17f : 0.09f)), 0.f, 1.f);
    if (A.k == Knife) p.arm[1] = knifeReady().arm[1];  // (it stays where it is seen)
    if (near_ > 0.f) p = pose::mix(p, A.k == Punch ? punchWind() : A.k == Knife ? knifeReady() : moves::guard(), moves::smooth(near_) * (A.k == Punch ? 0.95f : 0.8f));
    A.charge = std::max(A.charge, 0.25f + 0.55f * near_);
    show(p, dt, 0.10f);
    A.ball = near_;
    if (rem <= 0.06f) {
        next(Strike, t);
        if (A.way > 1.5f) dustAt(A.pos, dx, dy, clampf(A.way / 8.f, 0.5f, 1.4f));
        A.v = 0;
        A.from = A.k == Punch && A.way > 2.5f ? kPunchWound : 0.f;
        g_mine.on = g_his.on = false;
        if (A.k == Knife) {
            if (!A.have) return end("he got away");
        }
        grab();
        audio::swing(0.9f);
    } else if (t - A.born > 4.5) end("too long on the way");
}
void face(float dt) {  // whoever is hit is turned to him by it
    float ex = A.pos.x - A.vpos.x, ey = A.pos.y - A.vpos.y;
    if (ex * ex + ey * ey > 0.01f) A.vhead = turnTo(A.vhead, dirHeading(ex, ey), 900.f * dt);
}
void strikePunch(float s, float dt, double t, float from, bool last) {
    // FROM: where in the keys the blow begins (he wound up in the run already). LAST: it is the last one of the many
    const float k = s + from;
    const Pose p0 = moves::sample(punchKeys().data(), static_cast<int>(punchKeys().size()), k);
    show(s < 0.045f ? pose::mix(A.last, p0, moves::smooth(s / 0.045f)) : p0, dt, 0.06f);
    A.ball = k < kPunchAt + 0.02f ? 1.f : std::max(0.f, 1.f - (k - kPunchAt) / 0.16f);
    A.charge = k < kPunchAt ? 1.f : std::max(0.f, 1.f - (k - kPunchAt) / 0.35f);
    A.swingR = clampf((k - 0.21f) / 0.04f, 0.f, 1.f) * (1.f - clampf((k - 0.36f) / 0.12f, 0.f, 1.f));
    if (k >= kPunchAt && !A.hit && A.have) {
        A.hit = true;
        float dx, dy;
        headingDir(A.head, dx, dy);
        impactAt(last ? 1.25f : 1.35f, last ? 0.18f : 1.25f);
        gfx::flash(last ? 0.20f : 0.35f, 1);
        if (A.car) wreck(A.tg.e, 0.75f);
        A.pause = !cfg.atkPause ? 0.f : last ? 0.17f : 0.13f, A.paused = 0;
        log("attack: %s hits %s", name(A.k), A.car ? "the vehicle" : "him");
        if (A.held) hatOff(), drive(dx, dy, 0.05f);
    }
    if (k >= kPunchAt && !A.hit && !A.have && s < 1.f) {  // nobody on his feet: whoever lies or hangs in the air there flies on, from the very posture he is in
        fist::Target g;
        if (fist::downAhead(vec(A.pos.x, A.pos.y, A.pos.z + 1.f), A.head, 2.2f, g)) {
            A.hit = true, A.tg = g;
            float dx, dy;
            headingDir(A.head, dx, dy);
            impactAt(1.15f);
            gfx::flash(0.35f, 1);
            log("attack: %s hits somebody who is down (%.1f m, health %d)", name(A.k), g.dist, ENTITY::GET_ENTITY_HEALTH(g.e));
            const float f = cfg.atkStrength;
            if (F.on && sf::same(F.e, g.e)) letFly("struck again");
            ragdoll(g.e, vec(dx * 34.f * f, dy * 34.f * f, 6.5f), damage(1.f));
        }
    }
    if (A.hit && A.have && !A.released && A.pause <= 0) {  // it has stood still long enough: away with him
        float dx, dy;
        headingDir(A.head, dx, dy);
        const float f = cfg.atkStrength;
        if (A.car) throwIt(vec(dx * 27.f * f, dy * 27.f * f, 7.6f), 0);
        else throwIt(vec(dx * 31.f * f, dy * 31.f * f, 9.2f), damage(1.f));
        dustAt(A.pos, dx, dy, 1.1f);
    }
    if (A.held && !A.released) {
        Pose p = pose::stand();
        p.hips = {0, -0.05f, -0.04f}, p.headPitch = -6, p.chestPitch = -5;
        if (last) p = dazed(s);
        p = pose::mix(p, flying(0.f, true), moves::smooth(clampf((k - kPunchAt + 0.022f) / 0.036f + (A.hit ? A.paused / 0.03f : 0.f), 0.f, 1.f)));  // folded round the fist
        plant(g_his, A.vpos, A.vhead, p, dt, 0.18f, 0.10f);
        hold(p, dt, last ? 0.02f : 0.10f);
    }
    if (k > kPunchEnd) next(Out, t);
}
void strikeVibe(float s, float dt, double t) {
    Pose p = moves::sample(vibeKeys().data(), static_cast<int>(vibeKeys().size()), s);
    const float deep = clampf((s - kVibeIn + 0.03f) / 0.03f, 0.f, 1.f) * (1.f - clampf((s - kVibeOut + 0.03f) / 0.03f, 0.f, 1.f));
    const float hum = clampf(s / 0.10f, 0.f, 1.f) * (1.f - clampf((s - kVibeOut - 0.12f) / 0.25f, 0.f, 1.f));
    const bool person = A.held && !A.released;
    float dx, dy;
    headingDir(A.head, dx, dy);
    if (person) {
        const Vector3 chest = joint(A.tg.e, "SKEL_Spine4");
        // the wrist is behind his breastbone, so that the whole hand is in him; a little to the heart's side
        const Vector3 in = vec(chest.x - dx * 0.07f + dy * 0.035f, chest.y - dy * 0.07f - dx * 0.035f, chest.z + 0.04f);
        if (deep > 0) p.arm[1].hand = between(p.arm[1].hand, reach(joint(me(), "SKEL_R_UpperArm"), in, A.head), deep);
        // The other arm is drawn back, the fist at the hip: with both hands at him nobody saw which one is in him (N3).
    } else if (A.car && deep > 0) p.arm[1].hand = between(p.arm[1].hand, {-0.06f, 0.48f, -0.16f}, deep);
    if (s < 0.07f) p = pose::mix(A.last, p, moves::smooth(s / 0.07f));
    const float shiver = hum * (deep > 0.5f ? 0.35f : 1.f);
    p.arm[1].hand.x += 0.010f * rnd() * shiver, p.arm[1].hand.y += 0.004f * rnd() * shiver, p.arm[1].hand.z += 0.008f * rnd() * shiver;
    p.arm[1].roll += 8.f * rnd() * shiver;
    A.charge = hum;
    A.ball = hum * (1.f - 0.8f * deep);
    audio::hand(hum);
    show(p, dt, 0.06f);
    if (person) {
        face(dt);
        hold(pinned(s, deep), dt, 0.08f);
    }
    if (s >= kVibeIn && !A.hit && A.have) {
        A.hit = true, A.blow = 0;
        impactAt(A.car ? 0.5f : 0.3f, A.car ? 0.5f : 0.f);
        A.pause = cfg.atkPause ? 0.05f : 0.f, A.paused = 0;
        if (A.car) wreck(A.tg.e, 1.f);
        if (person) {
            const Vector3 c = joint(A.tg.e, "SKEL_Spine4");
            spray("blood_entry_shotgun_enemy", vec(c.x + dx * 0.16f, c.y + dy * 0.16f, c.z), A.head, -8, 2.2f);   // out at the back
            spray("blood_entry_shotgun_enemy", vec(c.x + dx * 0.15f, c.y + dy * 0.15f, c.z - 0.04f), A.head + 25.f, 30, 1.5f);
            spray("blood_compound_fracture", vec(c.x + dx * 0.15f, c.y + dy * 0.15f, c.z), A.head, 0, 0.8f);
            spray("blood_entry_shotgun_enemy", vec(c.x - dx * 0.17f, c.y - dy * 0.17f, c.z), A.head + 180.f, 25, 1.6f);
            wound(vec(c.x, c.y, c.z + 0.04f), dx, dy), A.wounds = 0;
        }
        audio::stab(true);
        hatOff();
        log("attack: the hand goes in, %.2f s after the key", t - A.born);
    }
    else if (A.released && A.have && !A.car && A.wounds > 0 && fist::same(A.tg)) {  // the other wounds once he is let go, one a picture: at the back, then beside the first. (While he was held each of them threw him 30 cm aside for a picture.)
        const Vector3 c = joint(A.tg.e, "SKEL_Spine4");
        // (from the front only: one from behind threw him over on his face, at the feet of the one who had struck him)
        static const float at[4][3] = {{0.05f, 0.f, 1}, {-0.035f, 0.05f, 1}, {0.f, -0.05f, 1}, {0.f, 0.f, 1}};
        const float* o = at[--A.wounds & 3];
        wound(vec(c.x + dy * o[0], c.y - dx * o[0], c.z + o[1]), dx * o[2], dy * o[2]);
    }
    if (A.hit && !A.released && deep > 0.5f && static_cast<int>((s - kVibeIn) / 0.20f) > A.blow) {  // with every cramp
        A.blow = static_cast<int>((s - kVibeIn) / 0.20f);
        const Vector3 c = person ? joint(A.tg.e, "SKEL_Spine4") : vec(A.pos.x + dx * 0.95f, A.pos.y + dy * 0.95f, A.pos.z + 1.05f);
        if (person) {
            spray("blood_entry_shotgun_enemy", vec(c.x - dx * 0.17f, c.y - dy * 0.17f, c.z - 0.02f), A.head + 180.f + 50.f * rnd(), 45, 1.2f);
            spray("blood_entry_shotgun_enemy", vec(c.x + dx * 0.15f, c.y + dy * 0.15f, c.z), A.head - 30.f * rnd(), 35, 1.3f);
            spray("blood_compound_fracture", vec(c.x - dx * 0.17f, c.y - dy * 0.17f, c.z - 0.03f), A.head + 180.f, 40, 0.45f);
            if (A.blow == 1) {  // the proof: how his arm lies and how far the hand is in him
                const Vector3 u = joint(me(), "SKEL_R_UpperArm"), f = joint(me(), "SKEL_R_Forearm"), w = joint(me(), "SKEL_R_Hand");
                const float a1 = u.x - f.x, a2 = u.y - f.y, a3 = u.z - f.z, b1 = w.x - f.x, b2 = w.y - f.y, b3 = w.z - f.z;
                const float el = std::acos(clampf((a1 * b1 + a2 * b2 + a3 * b3) / std::max(0.001f, std::sqrt((a1 * a1 + a2 * a2 + a3 * a3) * (b1 * b1 + b2 * b2 + b3 * b3))), -1.f, 1.f)) / kDeg;
                const float before = (c.x - w.x) * dx + (c.y - w.y) * dy, side = std::fabs((c.x - w.x) * dy - (c.y - w.y) * dx);
                log("attack: in him: the wrist %.0f cm before his spine, %.0f cm beside it, %.0f cm %s it, the elbow at %.0f degrees", before * 100, side * 100, std::fabs(w.z - c.z) * 100, w.z > c.z ? "over" : "under", el);
            }
            if (A.blow == 1) pool(vec(c.x + dx * 0.10f, c.y + dy * 0.10f, c.z));
        } else {
            const float d[3] = {dx, dy, 0};
            gfx::hit(0, &c.x, d, 0.9f, A.pos.z);
        }
        flare(c, 3.f, 60.f, 0.10f);
    }
    if (s >= kVibeOut && A.have && !A.released) {
        const Vector3 c = person ? joint(A.tg.e, "SKEL_Spine4") : A.pos;
        A.released = true;
        log("attack: the hand is out again, %.2f s after the key%s", t - A.born, person && g_keep.times ? " (he was kept on his feet)" : "");
        if (person) audio::stab(false);
        else audio::swing(0.8f);
        if (person) {
            spray("blood_entry_shotgun_enemy", vec(c.x - dx * 0.15f, c.y - dy * 0.15f, c.z), A.head + 180.f, 20, 2.0f);
            spray("blood_compound_fracture", vec(c.x - dx * 0.15f, c.y - dy * 0.15f, c.z), A.head + 180.f, 10, 0.8f);
            g_wipe = {c, MISC::GET_GAME_TIMER() + 600, 4};
            upright();
            pose::settle();
            ragdoll(A.tg.e, vec(dx * g_drop, dy * g_drop, -0.5f), damage(1.f));  // he falls where he stands, away from me (left to himself he tipped forward and through me)
            g_bleed = {Ped(A.tg.e), t + 0.6, t + 25.0};
        } else if (A.car) impactAt(0.7f), audio::blast(0.5f);
    }
    if (A.released && A.held && !A.car && s > kVibeOut + 0.04f) {
        const float way = 1.05f * moves::smooth((s - kVibeOut - 0.04f) / 0.15f);
        if (A.back == 0.f) dustAt(A.pos, -dx, -dy, 0.8f), audio::whip(0.5f);
        if (way > A.back + 0.001f) retreat(way - A.back), A.back = way;
    }
    if (s > kVibeEnd) next(Out, t);
}
const char* const kPart[4] = {"head", "body", "from below", "hook"};
struct Thrown_ { Vector3 at{}; float far_ = 0, x = 0, y = 0, z = 0; } g_thrown;  // his head since the last blow: how far, which way (his own right, ahead, up)
void headGoes() {
    if (!A.held || g_thrown.at.x == 0.f) return;
    const Vector3 h = joint(A.tg.e, "SKEL_Head");
    const float ex = h.x - g_thrown.at.x, ey = h.y - g_thrown.at.y, ez = h.z - g_thrown.at.z, l = std::sqrt(ex * ex + ey * ey + ez * ez);
    if (l <= g_thrown.far_) return;
    float dx, dy;
    headingDir(A.vhead, dx, dy);
    g_thrown.far_ = l, g_thrown.x = (ex * dy - ey * dx) / l, g_thrown.y = (ex * dx + ey * dy) / l, g_thrown.z = ez / l;
}
float g_near[2] = {9, 9};  // how close each fist has come to where it was meant to go, from the middle of the fist to the middle of the head or chest
void nearLog(float b) {
    if (!A.held) return;
    for (int a = 0; a < 2; a++) {
        int i = static_cast<int>(std::floor(b - 0.2f));
        if ((i & 1) != a) i--;
        if (i < 0 || i >= kBlows) continue;
        const Vector3 w = joint(me(), a ? "SKEL_R_Hand" : "SKEL_L_Hand"), f = joint(me(), a ? "SKEL_R_Forearm" : "SKEL_L_Forearm"), to = joint(A.tg.e, kBlow[i]->part == 1 ? "SKEL_Spine2" : "SKEL_Head");
        const float x = w.x - f.x, y = w.y - f.y, z = w.z - f.z, k = 0.08f / std::max(0.05f, std::sqrt(x * x + y * y + z * z));
        const float ex = w.x + x * k - to.x, ey = w.y + y * k - to.y, ez = w.z + z * k - to.z - (kBlow[i]->part == 1 ? 0.f : 0.06f);
        g_near[a] = std::min(g_near[a], std::sqrt(ex * ex + ey * ey + ez * ez));
    }
}
void blowLog(int i, float s) {  // the proof: each blow with its time, how far round him he is, how far the other's head is thrown
    const Vector3 h = A.held ? joint(A.tg.e, "SKEL_Head") : A.vpos, n = A.held ? joint(A.tg.e, "SKEL_Spine3") : A.vpos;
    const float dx = h.x - n.x, dy = h.y - n.y, out = A.held ? std::hypot(dx, dy) : 0.f;
    const float round_ = std::atan2(A.pos.y - A.vpos.y, A.pos.x - A.vpos.x) / kDeg;
    static float r0 = 0;
    if (!i) r0 = round_;
    float r = std::remainder(round_ - r0, 360.f);
    const float was = g_near[(i + 1) & 1];  // of the blow before this one
    g_near[(i + 1) & 1] = 9;
    log("attack: blow %d, %s %s, at %.3f s, %.0f deg round him, the one before: fist %.0f cm from the middle of his %s, threw his head %.0f cm (%s%s)", i + 1, i & 1 ? "right" : "left", kPart[kBlow[i]->part], s,
        A.held ? r : 0.f, i ? 100.f * was : 0.f, i && kBlow[i - 1]->part == 1 ? "chest" : "head", g_thrown.far_ * 100.f,
        std::fabs(g_thrown.x) < 0.3f ? "" : g_thrown.x > 0 ? "right " : "left ", g_thrown.y > 0.3f ? "ahead" : g_thrown.y < -0.3f ? "back" : g_thrown.z > 0.3f ? "up" : g_thrown.z < -0.3f ? "down" : "");
    (void)out;
    g_thrown = Thrown_(), g_thrown.at = h;
}
// Each fist goes where it is meant to: to his head, his ribs, under his chin, as he stands just now. It stays there for the
// length of a picture (0.035 s), or no picture would ever show it on him.
float g_lunge = 0;  // how far his hips are pushed after a head that is thrown back out of his reach
void aim(Pose& p, float b) {
    if (b < 0.5f) g_lunge = 0;
    float most = 0, by = 0;
    const Vector3 head = joint(A.tg.e, "SKEL_Head"), chest = joint(A.tg.e, "SKEL_Spine2");
    float dx, dy;
    headingDir(A.head, dx, dy);
    for (int a = 0; a < 2; a++) {
        int last = static_cast<int>(std::floor(b - 0.5f));
        if ((last & 1) != a) last--;
        const float x = b - 0.5f - last;
        const int n = x < 1 ? last : last + 2;
        const float w = x < 1 ? 1.f - moves::smooth((x - 0.22f) / 0.40f) : moves::smooth((x - 1.36f) / 0.36f), sd = a ? 1.f : -1.f;
        if (n < 0 || n >= kBlows || w <= 0) continue;
        const int part = kBlow[n]->part;
        Vector3 to = part == 1 ? chest : head;  // (the wrist: the fist is a hand's breadth on)
        to = vec(to.x - dx * (part == 3 ? 0.06f : 0.17f), to.y - dy * (part == 3 ? 0.06f : 0.17f), to.z + (part == 1 ? -0.02f : part == 2 ? -0.13f : 0.05f));
        if (part == 3) to = vec(to.x + dy * 0.15f * sd, to.y - dx * 0.15f * sd, to.z);
        const Vector3 from = joint(me(), a ? "SKEL_R_UpperArm" : "SKEL_L_UpperArm");
        const float l = std::sqrt((to.x - from.x) * (to.x - from.x) + (to.y - from.y) * (to.y - from.y) + (to.z - from.z) * (to.z - from.z));
        if (w > most) most = w, by = l - 0.49f;
        const pose::P3 r = reach(from, to, A.head);
        p.arm[a].hand = between(p.arm[a].hand, r, w);
    }
    g_lunge = clampf(g_lunge + by * 0.7f * most, 0.f, 0.20f);
    p.hips.y += g_lunge, p.hips.z -= g_lunge * 0.15f;
}
void strikeCombo(float s, float dt, double t) {
    const float all = kBlows * kBeat;
    if (s < all) {
        const float b = s / kBeat;
        orbit(dt, 58.f);
        Pose p = flurry(b);
        if (A.held) aim(p, b), nearLog(b);
        plant(g_mine, A.pos, A.head, p, dt, 0.13f, 0.09f);
        if (s < 0.05f) p = pose::mix(A.last, p, s / 0.05f);
        show(p, dt, 0.05f);
        A.charge = 0.8f, A.swingL = A.swingR = 0.75f, A.ball = std::min(1.f, s / 0.08f);
        headGoes();
        const int i = static_cast<int>(std::floor(b - 0.42f));  // number I has landed
        if (i >= 0 && i != A.blow) {
            A.blow = i;
            const bool strong = kBlow[i]->part == 2 || kBlow[i]->part == 3;
            if (A.have) {
                A.hit = true;
                audio::fist(kBlow[i]->part, strong ? 1.15f : 0.85f), audio::whip(0.6f);
                float dx, dy;
                headingDir(A.head, dx, dy);
                static const float up[4] = {0.36f, 0.02f, 0.26f, 0.32f};
                const float sd = i & 1 ? 1.f : -1.f;
                Vector3 at = vec(A.tg.at.x - dx * 0.16f + dy * 0.10f * sd, A.tg.at.y - dy * 0.16f - dx * 0.10f * sd, A.tg.at.z + up[kBlow[i]->part]);
                if (A.held) {  // where the knuckles are, not where he stood a moment ago
                    const Vector3 w = joint(me(), i & 1 ? "SKEL_R_Hand" : "SKEL_L_Hand"), f = joint(me(), i & 1 ? "SKEL_R_Forearm" : "SKEL_L_Forearm");
                    const float x = w.x - f.x, y = w.y - f.y, z = w.z - f.z, q = 0.11f / std::max(0.05f, std::sqrt(x * x + y * y + z * z));
                    at = vec(w.x + x * q, w.y + y * q, w.z + z * q);
                }
                if (A.car) at = vec(A.pos.x + dx * 0.95f + dy * 0.14f * sd, A.pos.y + dy * 0.95f - dx * 0.14f * sd, A.pos.z + 0.85f + up[kBlow[i]->part]);
                // the ring lies across the way of the fist: straight ahead, from the side, from below
                const int part = kBlow[i]->part;
                const float sx = part == 3 ? -sd * 0.9f : part == 0 ? -sd * 0.15f : 0.f, d[3] = {dx * (part == 3 ? 0.4f : 1.f) + dy * sx, dy * (part == 3 ? 0.4f : 1.f) - dx * sx, part == 2 ? 1.6f : part == 1 ? -0.25f : 0.1f};
                gfx::hit(0, &at.x, d, strong ? 1.25f : 0.95f, A.pos.z);
                flare(at, 3.0f, 40.f, 0.06f);
                if (A.held) drive(dx, dy, strong ? 0.050f : 0.032f);
                else if (A.car && !slowWorld()) ENTITY::SET_ENTITY_VELOCITY(A.tg.e, vec(dx * 1.1f, dy * 1.1f, 0.25f));
            } else audio::whip(0.9f);
            hatOff();
            blowLog(i, s);
        }
        if (A.held) {
            face(dt);
            Pose v = shaken(std::max(0.f, (b - 0.42f - A.blow) * kBeat), A.blow, clampf(s / all, 0.f, 1.f));
            plant(g_his, A.vpos, A.vhead, v, dt, 0.16f, 0.12f);
            hold(v, dt, 0.05f);
        }
        return;
    }
    // the last one: he draws back for it
    if (A.blow < 1000) A.blow = 1000, A.hit = false, A.last = A.now, audio::swing(1.f), A.swingL = 0;
    if (s - all < kPunchAt && A.held) face(dt);
    strikePunch(s - all, dt, t, 0.02f, true);
}

// The nearest person before him: the way he faces, or the way he looks
bool victim(const Vector3& from, float head, fist::Target& out) {
    std::vector<Entity> list;
    // In the slowed world the game's list of who is near is up to ten times older than it should be (seen 2026-12-26: 9 of 12
    // presses found nobody with somebody standing 6 m ahead): so he looks for himself at the press.
    if (move::worldScale() < 0.6f)
        for (int i = 0; i < 24; i++) collide::lookAround(now(), i < 12);  // the way he faces, and the way he looks
    collide::nearby(false, list);
    float best = 1e9f;
    for (const float h : {head, camYaw()}) {
        float fx, fy;
        headingDir(h, fx, fy);
        for (const Entity& e : list) {
            if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e) || same(e, me()) || !ENTITY::IS_ENTITY_VISIBLE(e) || !PED::IS_PED_HUMAN(e) || PED::IS_PED_DEAD_OR_DYING(e, TRUE) || fist::down(e) ||
                PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE)) continue;
            const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            const float ex = q.x - from.x, ey = q.y - from.y, d = std::sqrt(ex * ex + ey * ey);
            if (d > cfg.knifeRange || d < 0.05f || std::fabs(q.z - from.z) > 2.5f) continue;
            const float c = (ex * fx + ey * fy) / d;
            if (c < (d < 2.f ? 0.2f : 0.60f)) continue;
            const float score = d * (1.f + 1.5f * (1.f - c));
            if (score >= best || !ENTITY::HAS_ENTITY_CLEAR_LOS_TO_ENTITY(me(), e, 17, TRUE)) continue;
            best = score, out.e = e, out.car = false, out.at = vec(q.x, q.y, q.z + 0.25f), out.dist = d;
        }
        if (best < 1e9f) return true;
    }
    if (cfg.test)  // tests: why not?
        for (const Entity& e : list) {
            if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e) || same(e, me())) continue;
            const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            const float d = std::hypot(q.x - from.x, q.y - from.y);
            if (d < cfg.knifeRange) log("attack: not him, %.1f m at %.0f deg (he faces %.0f, looks %.0f), %.1f m up: seen %d, human %d, dying %d, down %d, in a car %d, in sight %d", d, std::atan2(-(q.x - from.x), q.y - from.y) / kDeg, head, camYaw(), q.z - from.z, ENTITY::IS_ENTITY_VISIBLE(e), PED::IS_PED_HUMAN(e),
                                        PED::IS_PED_DEAD_OR_DYING(e, TRUE), fist::down(e), PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE), ENTITY::HAS_ENTITY_CLEAR_LOS_TO_ENTITY(me(), e, 17, TRUE));
        }
    return false;
}
// ---- the knife (1.1.0, new from the ground up). The knife is in his hand before he goes; his left hand takes the other one by the
// shoulder and keeps him at arm's length, he leans in over him, and the right arm goes faster than there are pictures: what is seen
// of it is a blur (vibe.cpp, "stab"). Then the knife goes back behind his belt and he stands there upright, no guard, no dash back.
// The other one is pushed about by single blows of it, each eased out before the next one: nothing trembles, nobody goes through anybody.
constexpr float kKnifeGrab = 0.22f, kStab = 0.050f, kKnifeLast = 0.24f, kKnifeOut = 0.10f, kKnifeAway = 0.34f, kKnifeEnd = 0.86f;
float stabsEnd() { return kKnifeGrab + cfg.knifeStabs * kStab; }
float depthOf(float s) {  // 0: drawn back, 1: in him up to the hilt
    if (s < kKnifeGrab) return 0.f;
    const float e = stabsEnd();
    if (s >= e) return 1.f - moves::smooth((s - e - kKnifeLast) / kKnifeOut);  // the last one stays in him for a moment
    if (e - s < kStab * 0.6f) return moves::smooth(1.f - (e - s) / (kStab * 0.6f));
    // the arm itself only goes a part of the way: all of it is what the blur shows (at 20 stabs a second a picture shows any depth at all)
    return 0.45f + 0.13f * std::sin(6.2832f * (s - kKnifeGrab) / kStab);
}
Vector3 bellyOf(const Entity& e) {  // between navel and ribs, on the axis of the trunk
    const Vector3 a = joint(e, "SKEL_Spine1"), b = joint(e, "SKEL_Spine2");
    return vec(0.5f * (a.x + b.x), 0.5f * (a.y + b.y), 0.5f * (a.z + b.z));
}
Pose knifeReady() {  // the blade shows before he goes: the arm half out at his side, low, the weight already forward
    return P([](Pose& q) {
        q.hips = {0, 0.05f, -0.10f}, q.hipYaw = -20, q.chestYaw = -8, q.hipPitch = 6, q.chestPitch = 12, q.headPitch = 6;
        q.leg[0].foot = {-0.05f, 0.26f, 0}, q.leg[1].foot = {0.09f, -0.26f, 0}, q.leg[1].pitch = 14, q.leg[1].toe = 8;
        q.arm[0].hand = {-0.06f, 0.30f, -0.16f}, q.arm[0].elbow = {-0.8f, -0.3f, -0.6f}, q.arm[0].curl = 0.25f;
        q.arm[1].hand = {0.17f, 0.20f, -0.24f}, q.arm[1].elbow = {0.6f, -1, -0.2f}, q.arm[1].curl = 0.95f;
    }, moves::guard());
}
Pose stabbing(float s, float tired, float in) {
    const float up = moves::smooth(s / kKnifeGrab), e = stabsEnd();
    Pose p = P([](Pose& q) {
        q.hips = {0.01f, 0.13f, -0.15f}, q.hipYaw = -10, q.chestYaw = 2, q.hipPitch = 13, q.chestPitch = 20, q.headPitch = 13, q.headYaw = 0;
        q.leg[0].foot = {-0.07f, 0.40f, 0}, q.leg[0].pitch = 0, q.leg[1].foot = {0.09f, -0.38f, 0.02f}, q.leg[1].pitch = 26, q.leg[1].toe = 16;
        q.arm[0].hand = {0.02f, 0.44f, 0.02f}, q.arm[0].elbow = {-0.9f, 0, -0.5f}, q.arm[0].curl = 0.35f;
        q.arm[1].hand = {0.10f, 0.06f, -0.30f}, q.arm[1].elbow = {0.55f, -1, 0.05f}, q.arm[1].curl = 0.95f;
    }, knifeReady());
    // The whole trunk works behind it, at a pace an eye can follow (six and a half times a second, every third stab), and he goes down
    // after the one who sinks
    if (pose::clothed()) {  // (not so deep a lunge in the game's clothes: shorts do not go along with a thigh that is lifted that far)
        p.hips.y -= 0.02f * up, p.hips.z += 0.115f * up, p.leg[0].foot.y -= 0.27f * up, p.leg[1].foot.y += 0.05f * up;
    }
    const float beat = s > kKnifeGrab && s < e ? std::sin(6.2832f * (s - kKnifeGrab) / (3 * kStab)) : 0.f, last = s >= e ? in : 0.f;
    p.hips.y += (0.022f * beat + 0.03f * last) * up, p.hips.z -= 0.06f * tired;
    p.hipYaw += (4 * beat + 8 * last) * up, p.chestYaw += (4 * beat + 9 * last) * up, p.chestPitch += (2.5f * beat + 5 * last) * up + 3 * tired, p.headPitch += 5 * tired;
    return p;
}
Pose sheathing() {  // upright again, the hand with the knife behind the hip, a look down at the one who lies there
    return P([](Pose& q) {
        q.hips = {0, 0, -0.03f}, q.hipYaw = -10, q.chestYaw = -12, q.chestPitch = 4, q.headPitch = 20, q.headYaw = 16;
        q.leg[0].foot = {-0.03f, 0.12f, 0}, q.leg[1].foot = {0.06f, -0.12f, 0}, q.leg[0].pitch = q.leg[1].pitch = 0, q.leg[1].toe = 0;
        q.arm[0].hand = {-0.09f, 0.10f, -0.48f}, q.arm[0].elbow = {-0.5f, -1, 0}, q.arm[0].curl = 0.40f;
        q.arm[1].hand = {-0.02f, -0.20f, -0.39f}, q.arm[1].elbow = {0.9f, -0.8f, 0.1f}, q.arm[1].curl = 0.95f;
    }, pose::stand());
}
float g_his1[5] = {0.68f, 0.045f, 0.19f, 0.10f, 0.06f};  // his hands: how far along my forearm, how far under it; before his belly, beside it, over it
Pose stabbed(float s, float tired) {
    Pose p = pose::stand();
    const float b = s - kKnifeGrab, all = stabsEnd() - kKnifeGrab;
    const float took = moves::smooth(s / 0.10f), fold = b > 0 ? moves::smooth(b / 0.16f) : 0.f;
    // what goes through him: a handful of blows, each one over before the next comes
    static const float kAt[6] = {0.f, 0.17f, 0.36f, 0.54f, 0.74f, 0.97f}, kHow[6] = {1.25f, 0.85f, 1.f, 0.7f, 0.75f, 0.8f}, kSide[6] = {0.4f, 1.f, -1.f, 0.8f, -0.7f, 0.2f};
    float hit = 0, side = 0;
    for (int i = 0; i < 6; i++) {
        const float x = b - kAt[i] * all;
        if (x <= 0) continue;
        const float u = x / 0.075f, v = u * std::exp(1.f - u) * kHow[i];
        hit += v, side += v * kSide[i];
    }
    const float weak = moves::smooth((tired - 0.62f) / 0.33f), kneeA = moves::smooth((tired - 0.15f) / 0.5f), kneeB = moves::smooth((tired - 0.50f) / 0.5f);
    // doubled up round the blade; his head is thrown back by the first ones, later it hangs
    p.chestPitch = 7 * fold + 7 * tired + 6 * hit, p.hipPitch = 3 * fold, p.chestYaw = 9 * side, p.chestRoll = 3 * side + 5 * weak, p.hipYaw = 4 * side;
    p.headPitch = 6 * fold - 13 * hit * (1 - weak) + 17 * weak, p.headYaw = 13 * side + 8 * took * (1 - fold);
    p.hips = {0.015f * side, -0.05f * fold - 0.035f * hit, -0.02f * fold - 0.10f * kneeA - 0.13f * kneeB + 0.01f * hit}, p.hipRoll = 5 * (kneeA - kneeB);
    p.leg[0].foot = {-0.05f, 0.07f, 0}, p.leg[1].foot = {0.07f, -0.15f, 0.015f * kneeB};
    p.leg[0].knee = {-0.25f + 0.45f * kneeA, 1, 0}, p.leg[1].knee = {0.30f - 0.5f * kneeB, 1, 0}, p.leg[1].pitch = 10 + 14 * kneeB, p.leg[1].toe = 10 * kneeB;
    // his right hand takes the arm that holds him, near the wrist, the left one goes before his belly; then both let go and hang.
    // (Close to him, the elbows down: with the arms stretched out to me his sleeves stayed behind and tore open.)
    const Vector3 el = joint(me(), "SKEL_L_Forearm"), wr = joint(me(), "SKEL_L_Hand"), c = bellyOf(A.tg.e);
    float dx, dy;
    headingDir(A.head, dx, dy);
    const Vector3 a1 = vec(el.x + (wr.x - el.x) * g_his1[0], el.y + (wr.y - el.y) * g_his1[0], el.z + (wr.z - el.z) * g_his1[0] - g_his1[1]);
    const Vector3 a0 = vec(c.x - dx * g_his1[2] + dy * g_his1[3], c.y - dy * g_his1[2] - dx * g_his1[3], c.z + g_his1[4]);
    const pose::P3 down[2] = {{-0.09f, 0.10f, -0.47f}, {0.09f, 0.09f, -0.48f}};
    const float g1 = moves::smooth((s - 0.04f) / 0.13f) * (1 - weak), g0 = moves::smooth((b - 0.05f) / 0.18f) * (1 - moves::smooth((tired - 0.50f) / 0.30f));
    static pose::P3 was[2];  // (their place comes from arms that move: eased, or they would shake along)
    const pose::P3 to[2] = {reach(joint(A.tg.e, "SKEL_L_UpperArm"), a0, A.vhead), reach(joint(A.tg.e, "SKEL_R_UpperArm"), a1, A.vhead)};
    for (int i = 0; i < 2; i++) was[i] = s < 0.03f ? to[i] : between(was[i], to[i], 0.22f);
    p.arm[0].hand = between(down[0], was[0], g0), p.arm[1].hand = between(down[1], was[1], g1);
    p.arm[0].elbow = {-0.7f, -0.7f, -0.5f}, p.arm[1].elbow = {0.45f, -0.35f, -1}, p.arm[0].curl = 0.30f + 0.20f * g0, p.arm[1].curl = 0.30f + 0.45f * g1;
    return p;
}
float g_blur = 0, g_blurAx[3] = {};  // the arm with the knife: how much of a blur it is, and the way it goes to and fro (metres)
int g_kOff = 0;                      // tests: 1 no wounds, 2 no sprays, 4 no blur
void strikeKnife(float s, float dt, double t) {
    const bool person = A.held && !A.released;
    if (!person && !A.released) return end("nobody there any more");
    const float e = stabsEnd(), tired = clampf((s - kKnifeGrab) / (e - kKnifeGrab), 0.f, 1.f), in = depthOf(s);
    float dx, dy;
    headingDir(A.head, dx, dy);
    Pose p = stabbing(s, tired, in);
    const int n = s < kKnifeGrab ? -1 : std::min(cfg.knifeStabs - 1, static_cast<int>((s - kKnifeGrab) / kStab));
    g_blur = 0;
    if (person) {
        const float up = moves::smooth(s / 0.13f);
        // the left hand comes down on his shoulder: the palm on it, the fingers over it, the thumb in front
        const Vector3 sh = joint(A.tg.e, "SKEL_R_UpperArm");
        const pose::P3 grip = reach(joint(me(), "SKEL_L_UpperArm"), vec(sh.x - dx * g_grip[0] + dy * g_grip[1], sh.y - dy * g_grip[0] - dx * g_grip[1], sh.z + g_grip[2]), A.head);
        static pose::P3 was;
        was = s < 0.02f ? grip : between(was, grip, dt > 1e-4f ? 1.f - std::exp(-dt / 0.03f) : 0.5f);
        p.arm[0].hand = between(p.arm[0].hand, was, up), p.arm[0].elbow = {-0.9f, 0.1f, -0.6f};
        p.arm[0].curl = 0.05f + (g_grip[5] - 0.05f) * moves::smooth((s - 0.10f) / 0.08f), p.arm[0].roll = g_grip[3] * up, p.arm[0].bend = g_grip[4] * up;
        // the right one: the blade goes in before the wrist
        const Vector3 c = bellyOf(A.tg.e), from = joint(me(), "SKEL_R_UpperArm");
        const float far_ = 0.29f + (1.f - in) * 0.22f;
        p.arm[1].hand = between(p.arm[1].hand, reach(from, vec(c.x - dx * far_, c.y - dy * far_, c.z - 0.02f - 0.05f * (1.f - in)), A.head), moves::smooth((s - 0.08f) / 0.12f));
        g_blur = clampf((s - kKnifeGrab - 0.05f) / 0.05f, 0.f, 1.f) * clampf((e + 0.01f - s) / 0.05f, 0.f, 1.f);
        g_blurAx[0] = dx * 0.20f, g_blurAx[1] = dy * 0.20f, g_blurAx[2] = 0.035f;
    } else {  // let go: he straightens up and the knife goes away
        const float u = s - e - kKnifeLast - kKnifeOut;
        Pose q = pose::mix(p, sheathing(), moves::smooth(u / 0.30f));
        Pose st = pose::stand();
        st.leg[0].foot = {-0.03f, 0.10f, 0}, st.leg[1].foot = {0.05f, -0.10f, 0}, st.headPitch = 12;
        p = pose::mix(q, st, moves::smooth((u - kKnifeAway - 0.05f) / (kKnifeEnd - kKnifeAway - 0.10f)));
    }
    if (s < 0.08f) p = pose::mix(A.last, p, moves::smooth(s / 0.08f));
    place(me(), A.pos, A.hag, A.head);
    show(p, dt, 0.05f);
    if (person) {
        face(dt);
        Pose v = stabbed(s, tired);
        plant(g_his, A.vpos, A.vhead, v, dt, 0.20f, 0.14f);
        hold(v, dt, 0.12f);
    }
    A.swingR = g_blur;
    if (person && n != A.blow) {
        A.blow = n;
        const Vector3 c = bellyOf(A.tg.e);
        const float ox = 0.035f * rnd(), oz = 0.03f * rnd();
        const Vector3 f = vec(c.x - dx * 0.13f + dy * ox, c.y - dy * 0.13f - dx * ox, c.z + oz);
        if (n == 0) {
            A.hit = true;
            log("attack: the first stab, %.2f s after the key, %.2f m between them", t - A.born, std::hypot(A.vpos.x - A.pos.x, A.vpos.y - A.pos.y));
        }
        gamesound::knifeStab(f, n == 0, n == cfg.knifeStabs - 1);
        if (!(g_kOff & 2) && n % 4 == 1) spray(kKnifeBlood, f, A.head + 180.f + 35.f * rnd(), -15 + 12 * rnd(), 0.6f + 0.2f * (n % 3));
        if (!(g_kOff & 1) && (n == 0 || n == 6 || n == 14 || n == 24)) wound(vec(f.x, f.y, f.z - 0.03f * (n > 0)), dx, dy);  // (the shirt soaks)
        if (n % 12 == 6) shake(0.25f);
        if (cfg.test && (n % 6 == 0 || n == cfg.knifeStabs - 1)) {  // the proof: where hand and blade are, and how far they stay apart
            const Vector3 l = joint(me(), "SKEL_L_Hand"), sh = joint(A.tg.e, "SKEL_R_UpperArm"), w = joint(me(), "SKEL_R_Hand"), h1 = joint(me(), "SKEL_Head"), h2 = joint(A.tg.e, "SKEL_Head"),
                          b1 = joint(me(), "SKEL_Spine3"), b2 = joint(A.tg.e, "SKEL_Spine3");
            float turned = 0;
            const pose::P3 gap = pose::mineGap(turned);
            const auto off = [](const Vector3& a, const Vector3& b) { return 100.f * std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); };
            log("knife: stab %d of %d at %.2f s: left hand %.0f cm from his shoulder; right wrist %.0f cm before his spine, %.0f cm above his belly; heads %.0f cm apart, chests %.0f cm; his hips sunk %.0f cm; head against the game's %.0f %.0f %.0f cm, figure moved %.0f %.0f, its head %.0f; my own %.0f %.0f %.0f cm and %.0f degrees", n + 1,
                cfg.knifeStabs, s, off(l, sh), 100 * ((c.x - w.x) * dx + (c.y - w.y) * dy), 100 * (w.z - c.z), off(h1, h2), off(b1, b2), -100 * g_heldPose.hips.z, 100 * pose::headGap().x, 100 * pose::headGap().y, 100 * pose::headGap().z, 100 * g_shift.y, 100 * g_shift.z, 100 * pose::gameHead(), 100 * gap.x, 100 * gap.y, 100 * gap.z, turned);
        }
    }
    if (person && s >= e + kKnifeLast + kKnifeOut) {  // the hand opens: he goes down where he stands
        const Vector3 c = bellyOf(A.tg.e);
        A.released = true;
        gamesound::knifeOut(c);
        if (!(g_kOff & 2)) spray(kKnifeBlood, vec(c.x - dx * 0.13f, c.y - dy * 0.13f, c.z), A.head + 180.f, 40, 1.2f);
        g_wipe = {c, MISC::GET_GAME_TIMER() + 600, 4};
        upright();
        pose::settle(0.05f, 0.30f);
        unshield();
        // (as after the hand: he sinks where he stands. In the slow world nothing but this speed moves him for seconds, and it threw him 3 m)
        const float drop = g_drop * (move::worldScale() < 0.6f ? 0.4f : 1.f);
        ragdoll(A.tg.e, vec(dx * drop, dy * drop, -0.5f), damage(1.f));
        pool(vec(c.x, c.y, c.z));
        g_bleed = {Ped(A.tg.e), t + 0.6, t + 25.0};
        log("attack: %d stabs in %.2f s, he is let go", cfg.knifeStabs, e - kKnifeGrab);
    }
    if (A.released && knife::shown() && s > e + kKnifeLast + kKnifeOut + kKnifeAway) knife::show(false), gamesound::knifeAway(A.pos), log("attack: the knife is put away");
    if (s > e + kKnifeLast + kKnifeOut + kKnifeEnd) next(Out, t);
}
// ---- the lightning
void explode(const Vector3& at, float k) {
    float gz = at.z - 1.f;
    if (!collide::ground(at.x, at.y, at.z + 0.4f, at.z - 4.f, 1e9f, 0, me(), gz)) gz = at.z - 1.2f;
    const float d3[3] = {0, 0, 1};
    gfx::hit(2, &at.x, d3, k, gz);
    const Vector3 mine = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
    const float away = std::sqrt((at.x - mine.x) * (at.x - mine.x) + (at.y - mine.y) * (at.y - mine.y) + (at.z - mine.z) * (at.z - mine.z));
    const float near_ = clampf(1.f - away / 60.f, 0.15f, 1.f);
    audio::blast((0.8f + 0.35f * k) * near_);
    shake(1.1f * k * near_);
    gfx::flash(0.55f * near_, 1);
    flare(vec(at.x, at.y, at.z + 0.4f), 26.f * k, 6000.f * k, 0.55f);
    flare(vec(at.x, at.y, at.z + 0.7f), 13.f * k, 700.f * k, 1.5f);  // and what crackles on afterwards still shines
    // the force of a grenade: the game's own explosion, unseen and unheard. (He himself is out of its reach: with "deadly" off there is only the push.)
    if (cfg.atkDeadly && away > 4.5f) FIRE::ADD_EXPLOSION(at, 0, 1.0f * k, FALSE, TRUE, 0.f);
    std::vector<Entity> l;
    int people = 0, cars = 0;
    const float r = 7.5f * k;
    for (int what = 0; what < 2; what++) {
        l.clear();
        collide::nearby(what == 1, l);
        for (const Entity& e : l) {
            if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e) || same(e, me())) continue;
            if (!what && (PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE) || !PED::IS_PED_HUMAN(e))) continue;
            const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            float dx = q.x - at.x, dy = q.y - at.y;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d > r + (what ? 1.5f : 0.f) || std::fabs(q.z - at.z) > 4.f) continue;
            // whoever it struck himself flies on along its way
            const bool struck = d < (what ? 2.6f : 0.9f);
            if (struck || d < 0.05f) dx = M.u.x, dy = M.u.y;
            else dx /= d, dy /= d;
            const float share = 1.f - 0.65f * std::min(1.f, d / r), sp = (what ? 11.f : 17.f) * share * cfg.atkStrength * k;
            const Vector3 v = vec(dx * sp, dy * sp, (what ? 5.5f : 6.5f) * share + 1.f);
            if (what) {
                wreck(e, struck ? 1.f : 0.75f * share);
                ENTITY::SET_ENTITY_DYNAMIC(e, TRUE);
                PHYSICS::ACTIVATE_PHYSICS(e);
                collide::fling(e, true, v, false);
                ENTITY::SET_ENTITY_ANGULAR_VELOCITY(e, vec(rnd() * 1.6f, rnd() * 1.6f, rnd() * 1.4f));
                cars++;
            } else {
                ragdoll(e, v, d < 4.f * k ? damage(1.f) : damage(0.9f * share));
                people++;
            }
        }
    }
    log("attack: the lightning goes off at %.1f %.1f %.1f (ground %.1f), %.0f m away, strength %.2f: %d people, %d vehicles thrown", at.x, at.y, at.z, gz, away, k, people, cars);
}
void missileTick(double t) {
    if (!M.on || static_cast<float>(t - M.t0) * kFly < M.dist) return;
    M.on = false;
    explode(M.b, M.k);
}
void launch(double t, float full) {
    float dx, dy;
    headingDir(A.head, dx, dy);
    // where his hand is just now
    const Vector3 hand = vec(A.pos.x + dx * 0.78f - dy * -0.12f, A.pos.y + dy * 0.78f - dx * 0.12f, A.pos.z + 1.52f);
    Vector3 to;
    if (A.have) {
        // where he will be when it arrives
        const float s = std::hypot(A.tg.at.x - hand.x, A.tg.at.y - hand.y) / kFly;
        to = vec(A.tg.at.x + A.tv.x * s, A.tg.at.y + A.tv.y * s, A.tg.at.z);
        const float lx = to.x - hand.x, ly = to.y - hand.y, lz = to.z - hand.z, l = std::max(0.1f, std::sqrt(lx * lx + ly * ly + lz * lz));
        const collide::Face f = collide::solid(hand, vec(lx / l, ly / l, lz / l), l, me(), A.tg.e);
        if (f.hit && !(f.ent.valid() && same(f.ent, A.tg.e))) to = collide::firstHit(hand, to, me());  // something came between: it goes off there
    } else {
        // straight ahead, up or down as he looks
        const Vector3 r = CAM::GET_GAMEPLAY_CAM_ROT(2);
        const float pit = clampf(camUnits() == 1 ? r.x : r.x / kDeg, -35.f, 25.f) * kDeg, cp = std::cos(pit), sp = std::sin(pit);
        to = collide::firstHit(hand, vec(hand.x + dx * cp * 45.f, hand.y + dy * cp * 45.f, hand.z + sp * 45.f), me());
        fist::Target g;
        if (fist::ahead(vec(A.pos.x, A.pos.y, A.pos.z + 1.f), A.head, std::hypot(to.x - hand.x, to.y - hand.y), g)) to = g.at;
    }
    // (0.16.0) whoever stands in its way is hit: it went through people between him and the one he meant
    bool other = false;
    {
        const float wx = to.x - hand.x, wy = to.y - hand.y, wz = to.z - hand.z, w = std::sqrt(wx * wx + wy * wy + wz * wz);
        float best = w - 0.8f;
        std::vector<Entity> l;
        if (w > 1.5f) collide::nearby(false, l);
        for (const Entity& e : l) {
            if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e) || same(e, me()) || (A.have && same(e, A.tg.e)) || ENTITY::IS_ENTITY_DEAD(e)) continue;
            const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            const float u = ((q.x - hand.x) * wx + (q.y - hand.y) * wy + (q.z - hand.z) * wz) / w;
            if (u < 0.6f || u > best) continue;
            const float x = hand.x + wx / w * u - q.x, y = hand.y + wy / w * u - q.y, z = hand.z + wz / w * u - q.z;
            if (x * x + y * y > 0.40f * 0.40f || z < -1.0f || z > 0.85f) continue;
            best = u, to = vec(q.x, q.y, q.z + clampf(z, -0.4f, 0.55f)), other = true;
        }
    }
    const float lx = to.x - hand.x, ly = to.y - hand.y, lz = to.z - hand.z, l = std::max(0.1f, std::sqrt(lx * lx + ly * ly + lz * lz));
    const float back = std::min(0.25f, l * 0.3f);  // not in the wall, before it
    to = vec(to.x - lx / l * back, to.y - ly / l * back, to.z - lz / l * back);
    M.on = true, M.a = hand, M.b = to, M.u = vec(lx / l, ly / l, lz / l), M.dist = l - back, M.k = full, M.t0 = t;
    float gb = A.pos.z;
    if (!collide::ground(to.x, to.y, to.z + 0.4f, to.z - 5.f, 1e9f, 0, me(), gb)) gb = to.z - 1.2f;
    gfx::thrown(&hand.x, &to.x, full, kFly, A.pos.z, gb);
    flare(hand, 10.f, 700.f, 0.18f);
    dustAt(A.pos, -dx, -dy, 1.2f);
    audio::thunder(full);
    shake(0.45f);
    A.hit = true;
    log("attack: the lightning goes %.0f m to %s, strength %.2f", M.dist, other ? "somebody in its way" : A.have ? (A.car ? "the vehicle" : "him") : "nobody", full);
}
void strikeBolt(float s, float dt, double t, bool holding) {
    if (A.have && fist::same(A.tg)) {
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(A.tg.e, FALSE);
        if (s > dt) {  // how fast he moves (in real metres a second)
            const float e = std::min(1.f, dt * 12.f), vx = (at.x - A.tg.at.x) / dt, vy = (at.y - A.tg.at.y) / dt;
            if (vx * vx + vy * vy < 80.f * 80.f) A.tv.x += (vx - A.tv.x) * e, A.tv.y += (vy - A.tv.y) * e;
        }
        A.tg.at = vec(at.x, at.y, at.z + (A.car ? 0.15f : 0.25f));
        A.head = turnTo(A.head, dirHeading(A.tg.at.x - A.pos.x, A.tg.at.y - A.pos.y), 700.f * dt);
    } else A.have = false;
    if (A.v > 0.4f) {  // he came running: he slides to a stand while it gathers
        A.v = std::max(0.f, A.v - 75.f * dt);
        const char* why = "";
        if (!step(A.v * dt, &why)) A.v = 0;
    }
    // it gathers for as long as both triggers are held, up to 1.3 s more
    if (A.throwAt == 0 && s >= kThrowHold && (!holding || s > kThrowHold + kThrowMore)) A.throwAt = t;
    const float k = A.throwAt > 0 ? kThrowHold + static_cast<float>(t - A.throwAt) : std::min(s, kThrowHold);
    if (A.throwAt > 0 && k > 0.62f && A.blow < 0) A.blow = 0, audio::swing(1.1f);
    A.charge = k >= kThrowAt ? 0.f : clampf(0.15f + s * 1.9f, 0.f, 1.f);
    A.swingR = clampf((k - 0.64f) / 0.03f, 0.f, 1.f) * (1.f - clampf((k - 0.80f) / 0.15f, 0.f, 1.f));
    audio::hand(A.charge * 0.8f);
    Pose p = moves::sample(throwKeys().data(), static_cast<int>(throwKeys().size()), k);
    if (A.v > 3.f) p = pose::mix(p, moves::brake(), 0.6f * clampf(A.v / 12.f, 0.f, 1.f));
    if (s < 0.10f) p = pose::mix(A.last, p, moves::smooth(s / 0.10f));
    if (k < kThrowAt) p.arm[1].hand.x += 0.006f * rnd() * A.charge, p.arm[1].hand.z += 0.006f * rnd() * A.charge;
    place(me(), A.pos, A.hag, A.head);
    show(p, dt, 0.10f);
    if (k >= kThrowAt && !A.released) {
        A.released = true;
        launch(t, clampf(0.85f + static_cast<float>(A.throwAt - A.t0 - kThrowHold) * 0.42f, 0.85f, 1.4f));
    }
    if (k > kThrowEnd) next(Out, t);
}
}  // namespace

const char* name(Kind k) {
    static const char* const n[kKinds] = {"speed punch", "vibrating hand", "lightning combo", "lightning throw", "knife"};
    return n[k];
}
bool busy() { return A.ph != None; }
Vector3 seen(const char* name, const Vector3& game) {
    Vector3 at;
    return seenAt(name, at) ? at : game;
}
float speed() { return A.v; }
bool start(Kind k, double t) {
    static const bool Config::*const on[kKinds] = {&Config::atkPunch, &Config::atkVibe, &Config::atkCombo, &Config::atkBolt, &Config::knifeOn};
    if (busy() || t < g_next || !cfg.atkOn || !(cfg.*on[k])) return false;
    const Ped p = me();
    const char* no = !p.valid() || ENTITY::IS_ENTITY_DEAD(p) ? "dead" : PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) ? "in a vehicle" : PED::IS_PED_RAGDOLL(p) ? "he lies" :
                     PED::_IS_PED_CLIMBING_LADDER(p) || PED::IS_PED_CLIMBING(p) || PED::IS_PED_VAULTING(p) ? "he climbs" : PED::IS_PED_SWIMMING(p) || move::onWater() ? "in the water" : nullptr;
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    float gz = 0;
    if (!no && wall::on()) no = "on a wall";
    if (!no && !collide::ground(at.x, at.y, at.z + 0.4f, at.z - 2.4f, 1e9f, 0, p, gz)) no = "in the air";
    if (no) return log("attack: %s not now (%s)", name(k), no), g_next = t + 0.3, false;
    const float v = move::speed();
    float head = ENTITY::GET_ENTITY_HEADING(p) / kDeg;
    fist::Target g;
    const bool have = k == Knife ? victim(at, head, g) : fist::target(g);
    if (k == Knife && !have) return log("attack: knife: nobody within reach"), g_next = t + 0.2, false;  // (nothing happens then)
    if (!have) head = camYaw();
    move::haltForTeleport();
    unshield();
    A = Attack(), g_him.on = false;

    A.k = k, A.born
 = A.t0 = t, A.ph = k == Bolt ? Strike : Run;
    A.have = have, A.tg = g, A.car = have && g.car;
    A.hag = clampf(at.z - gz, 0.92f, 1.12f), A.pos = vec(at.x, at.y, at.z - A.hag), A.head = head;
    A.v = k == Bolt ? clampf(v, 0.f, 26.f) : clampf(v, 4.f, 60.f);
    static const float stop[kKinds] = {0.98f, 0.74f, 0.76f, 0.f, 0.90f};
    A.stop = stop[k] - (k == Knife && pose::clothed() ? 0.05f : 0.f);
    A.last = A.now = v > 4.f ? moves::run(0, 1, 1) : k == Knife ? pose::stand() : moves::guard();
    fist::hold(true);
    freeze(true);
    guns(true);
    if (k != Bolt) audio::dash(have ? clampf(0.55f + g.dist / 14.f, 0.6f, 1.2f) : 0.8f);
    log("attack: %s, %s, %.1f m, from %.0f km/h, the world at %.2f", name(A.k), have ? (g.car ? "a vehicle" : "a person") : "nobody", have ? g.dist : 0.f, v * 3.6f, move::worldScale());
    return true;
}
void stop(const char* why) {
    if (busy()) end(why);
}
void tick(double t, float dt, bool holding) {
    dt = clampf(dt, 0.001f, 0.06f);
    flightTick(t, dt);
    finishTick(t);
    apartTick(t);
    bleedTick(t);
    missileTick(t);
    trailTick(t);
    flownTick(t);
    if (!busy()) return void(g_still = false);
    const Ped p = me();
    if (!p.valid() || ENTITY::IS_ENTITY_DEAD(p)) return end("he is dead");
    if (PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) return end("a vehicle");
    if (!move::active()) return end("the speed mode went off");
    static const uint32_t off[] = {joaat("INPUT_JUMP"), joaat("INPUT_ENTER"), joaat("INPUT_COVER"), joaat("INPUT_ATTACK"), joaat("INPUT_ATTACK2"), joaat("INPUT_AIM"),
                                   joaat("INPUT_MELEE_ATTACK"), joaat("INPUT_MELEE_GRAPPLE"), joaat("INPUT_MELEE_BLOCK"), joaat("INPUT_PHONE"), joaat("INPUT_DUCK"),
                                   joaat("INPUT_MOVE_LR"), joaat("INPUT_MOVE_UD"), joaat("INPUT_SPRINT"), joaat("INPUT_OPEN_WHEEL_MENU")};
    for (uint32_t h : off) PAD::DISABLE_CONTROL_ACTION(0, h, TRUE);
    if (g_holdFor > 0 && g_holdI < g_holdN) {  // tests: stands still for a picture, one after the other
        const float at = g_holdAt[g_holdI];
        if (at < 0 ? A.ph == Run && A.way >= -at : A.ph == Strike && t - A.t0 >= at) {
            if (g_holdT == 0) g_holdT = t, log("attack: held for a picture %d at %.2f", g_holdI, at);
            if (g_holdT > 0 && t - g_holdT > g_holdFor * 0.4 && g_holdShown != g_holdI) {
                g_holdShown = g_holdI;
                gfx::dump((dir() + L"SpeedForce\\ov_h" + std::to_wstring(g_holdI) + L".png").c_str());
            }
            g_still = t - g_holdT < g_holdFor;
            if (g_still)
                for (Flare& q : g_flare) q.t0 += dt;
            if (g_still) return A.t0 += dt, A.born += dt, A.throwAt += A.throwAt > 0 ? dt : 0, M.t0 += dt, gfx::later(dt), void();
            g_holdT = 0, g_holdI++;
        }
    }
    static double stood = 0;  // (measured: how long the moment took, and how far it went in it)
    static float went = 0;
    if (A.pause > 0) {  // the last blow: the moment hardly moves on
        if (stood == 0) stood = t - dt, went = static_cast<float>(t - dt - A.t0);
        A.t0 += dt * 0.90, A.pause -= dt, A.paused += dt;
        if (A.pause <= 0) {
            const float real = static_cast<float>(t - stood), own = static_cast<float>(t - A.t0) - went;
            log("attack: the moment of the blow: %.3f s long, %.3f s of the movement in it: %.0f %% of its pace", real, own, 100.f * own / std::max(0.001f, real));
            stood = 0;
        }
    } else stood = 0;
    const float s = static_cast<float>(t - A.t0);
    if (A.ph == Run) runUp(t, dt);
    else if (A.ph == Strike) {
        if (A.have && !A.released && !fist::same(A.tg)) A.have = false, A.held = false;
        switch (A.k) {
            case Punch: strikePunch(s, dt, t, A.from, false); break;
            case Vibe: strikeVibe(s, dt, t); break;
            case Combo: strikeCombo(s, dt, t); break;
            case Knife: strikeKnife(s, dt, t); break;
            default: strikeBolt(s, dt, t, holding); break;
        }
    } else if (A.ph == Out) {  // back into the game's hands
        A.charge = A.swingL = A.swingR = A.ball = 0;
        audio::hand(0.f);
        const float u = clampf(s / 0.22f, 0.f, 1.f), w = 1.f - moves::smooth(u);
        A.now = A.last, A.wt = w;
        pose::set(A.last, {w, w, w, w});
        if (u >= 1.f) end("done");
    }
    if (busy()) under(dt);
}
bool holding() { return busy() && g_holdT > 0; }
void testLean(bool on) { g_lean = on, log("lean %d", on); }
void testLoose(bool on, bool mine) { g_askLoose = g_loose = on, g_mineToo = mine; }
void testHold(const float* at, int n, float secs) {
    g_holdN = std::min(n, 8), g_holdI = 0, g_holdShown = -1, g_holdFor = secs, g_holdT = 0;
    for (int i = 0; i < g_holdN; i++) g_holdAt[i] = at[i];
}
float g_dash = 0;
float g_dashAge = 0;  // s since the run-up ended
void frame(gfx::Frame& f) {
    if (!busy()) return;
    f.attack = true;
    const bool bolt = A.k == Bolt;
    const bool flurry_ = A.k == Combo && A.ph == Strike && A.blow < 1000;  // many blows: less light, so that the fists are seen
    // the vibrating hand is to be seen: only a few bolts on it until it is in
    // (speed and not magic. In the many blows there is next to no lightning on the fists, the air bends instead)
    const float few = std::min(1.5f, cfg.atkBolts);
    f.handR = (bolt ? 0.4f : flurry_ ? 0.06f : A.k == Combo ? 0.35f : A.k == Vibe ? (A.hit && !A.released ? 0.f : 0.10f) : 0.8f) * A.charge * few;
    f.handL = (flurry_ ? 0.06f : A.ph == Run ? 0.25f : 0.f) * A.charge * few;
    f.gather = bolt ? A.charge : 0.f;
    f.swingL = A.swingL * (flurry_ ? 0.05f : 1.f) * few, f.swingR = A.swingR * (flurry_ ? 0.05f : A.k == Combo ? 0.6f : 1.f) * few;
    f.handVibe = A.k == Vibe ? A.charge : 0.f;
    f.ghosts = bolt ? 0.f : A.ph == Run ? 0.02f : A.ph == Strike ? (A.k == Vibe ? 0.02f : 1.f) : 0.f;  // (0.02: the pictures are being taken already)
    if (!bolt) {
        f.ball[1] = A.ball, f.ball[0] = A.k == Combo && (A.ph == Run || flurry_) ? A.ball : 0.f;
        const float grown = A.ph == Strike ? clampf(static_cast<float>(now() - A.t0) / (kBlows * kBeat), 0.f, 1.f) : 0.f;
        f.ballSize = A.k == Combo ? (flurry_ || A.ph == Run ? 0.17f + 0.19f * grown : 0.27f) : A.k == Vibe ? 0.16f : 0.24f;
        f.dust = flurry_ ? 1.f : 0.f;
    }
    static double seen = 0;
    if (!holding()) g_dashAge += std::min(0.1f, static_cast<float>(now() - seen));  // (a held picture keeps its streaks)
    seen = now();
    if (A.ph == Run) g_dash = std::max(A.way < 0.5f ? 0.f : g_dash, A.v), g_dashAge = 0;
    if (A.way > 1.5f && !bolt) {
        f.dash = g_dashAge < 0.72f ? g_dash * 3.6f : 0.f;  // (how it goes: streaks.cpp)
        f.dashAge = g_dashAge;
        f.dashLen = A.way;
    }
    f.ground = A.pos.z, f.pause = A.pause > 0 ? 1.f : 0.f;
    f.calm = flurry_ ? 0.80f : A.k == Combo && !A.hit ? 0.65f : A.k == Combo ? 0.30f : A.k == Vibe && A.ph == Strike ? 0.6f : 0.f;
    if (A.k == Knife) {  // hands, blade and blood are to be seen: no lightning over them, only the arm is a blur
        f.swingR = f.swingL = f.handR = f.handL = f.ball[0] = f.ball[1] = f.dust = 0.f, f.ghosts = A.ph == Run ? 0.02f : A.ph == Strike && !A.released ? 0.02f : 0.f;
        f.calm = A.ph == Strike ? 0.45f : 0.f;  // (his own lightning stays, as with the others: 1.0.0 had put it out)
        f.stab = A.ph == Strike && !(g_kOff & 4) ? g_blur : 0.f;
        for (int i = 0; i < 3; i++) f.stabAx[i] = g_blurAx[i];
    }
    f.held = holding();
    float dx, dy;
    headingDir(A.head, dx, dy);
    f.face[0] = dx, f.face[1] = dy;
}
// how fast his fists go: they are drawn out along their way (asked for once the bones of this tick are known)
void arms(gfx::Frame& f) {
    if (!busy()) return;
    static float was[2][3], v[2][3];
    static double at = 0;
    const double t = now();
    if (!g_still && t - at > 0.004 && f.haveBones) {
        const float secs = static_cast<float>(t - at);
        for (int h = 0; h < 2; h++)
            for (int i = 0; i < 3; i++) {
                const float b = f.bone[h ? gfx::bRHand : gfx::bLHand][i];
                v[h][i] = secs < 0.12f && A.ph == Strike ? clampf((b - was[h][i]) / secs, -22.f, 22.f) : 0.f, was[h][i] = b;
            }
        at = t;
    } else if (g_still) at = t;
    if (A.k == Vibe && A.ph == Strike) {  // the hand is a blur: it goes to and fro far more often than there are pictures
        float dx, dy;
        headingDir(A.head, dx, dy);
        const float w = A.charge * (A.hit && !A.released ? 5.f : 11.f), a = 0.9f * rnd();
        v[1][0] = dy * std::cos(a) * w, v[1][1] = -dx * std::cos(a) * w, v[1][2] = std::sin(a) * w;
    }
    if (A.k == Knife && A.ph == Strike) {  // to and fro along the stab, more often than there are pictures
        float dx, dy;
        headingDir(A.head, dx, dy);
        const float w = A.swingR * 6.f;
        v[1][0] = dx * w, v[1][1] = dy * w, v[1][2] = 0.f;
        v[0][0] = v[0][1] = v[0][2] = 0;
    }
    memcpy(f.armV, v, sizeof v);
    static int told = -1;
    if (g_still && told != g_holdI) told = g_holdI, log("attack: fists at %.1f %.1f %.1f and %.1f %.1f %.1f m/s, bones %d, air %.2f %.2f", v[0][0], v[0][1], v[0][2], v[1][0], v[1][1], v[1][2], f.haveBones, f.ball[0], f.ball[1]);
    if (g_still && told == g_holdI && g_loose) g_loose = false, pose::loose(g_mineToo ? me() : A.tg.e);
    static int toldHead = -1;
    if (!g_still) toldHead = -1;
    else if (toldHead != g_holdI && t - g_holdT > 0.5) toldHead = g_holdI, pose::heads(A.tg.e);
    if (!g_still) told = -1, g_loose = g_askLoose;
}
void lights(const gfx::Frame& f, double t) {  // a light a script draws lasts one frame
    const auto light = [](float x, float y, float z, float range, float power) {
        power *= 1.f - tone::dark(tone::kBolts);  // (dark lightning throws no light)
        if (power <= 1.f) return;
        int r = 255, g = 158, b = 62;
        tone::light(r, g, b);
        GRAPHICS::DRAW_LIGHT_WITH_RANGE(vec(x, y, z), r, g, b, range, power * cfg.fxLightStrength);
    };
    const float fl = 0.85f + 0.15f * std::sin(static_cast<float>(std::fmod(t, 100.0)) * 90.f);
    const float* h = f.bone[gfx::bRHand];
    const float k = busy() ? std::max(f.gather, 0.45f * f.handR) : 0.f;
    if (k > 0.02f && f.haveBones) light(h[0], h[1], h[2], 3.f + 3.5f * k, 150.f * k * fl);
    if (M.on) {
        const float g = std::min(M.dist, static_cast<float>(t - M.t0) * kFly);
        light(M.a.x + M.u.x * g, M.a.y + M.u.y * g, M.a.z + M.u.z * g, 15.f, 1400.f * fl);
        if (g > 5.f) light(M.a.x + M.u.x * (g - 5.f), M.a.y + M.u.y * (g - 5.f), M.a.z + M.u.z * (g - 5.f), 10.f, 420.f);
    }
    for (const Flare& q : g_flare) {
        const float a = static_cast<float>(t - q.t0) / q.life;
        if (a >= 0 && a < 1) light(q.at.x, q.at.y, q.at.z, q.range, q.power * (1 - a) * (1 - a) * (a > 0.15f ? fl : 1.f));
    }
}
void onUnload() {
    letFly("the plugin goes");
    M.on = false;
    if (busy()) end("the plugin goes");
}
void waist(bool on, float lean) { g_waist = on, g_leanBy = lean; }
void drop(float v) { g_drop = v; }
void testWound(const float* a, int n) { for (int i = 0; i < n && i < 8; i++) g_wound[i] = a[i]; }
void testLow(bool on) { g_stayLow = on; }
void testUnder(float lean) {
 g_underOn = lean >= 0, g_underLean = lean; }
void testKnife(int off) { g_kOff = off & 15, g_ik = off >> 4, log("knife: off %d", off); }
void testGrip(const float* a, int n) {
    for (int i = 0; i < n && i < 6; i++) g_grip[i] = a[i];
    log("knife: grip %.3f %.3f %.3f roll %.0f bend %.0f curl %.2f", g_grip[0], g_grip[1], g_grip[2], g_grip[3], g_grip[4], g_grip[5]);
}
void testBlood(const Entity& e, const char* fx, float size, float tilt) {
    if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) return;
    const Vector3 c = bellyOf(e), m = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
    float x = c.x - m.x, y = c.y - m.y;
    const float l = std::max(0.1f, std::hypot(x, y));
    x /= l, y /= l;
    if (!strcmp(fx, "wound") && g_wound[7] == 1) ENTITY::SET_ENTITY_INVINCIBLE(e, TRUE);
    if (!strcmp(fx, "wound") && g_wound[7] == 2) ENTITY::SET_ENTITY_CAN_BE_DAMAGED(e, FALSE);
    if (!strcmp(fx, "wound") && g_wound[7] == 3) ENTITY::SET_ENTITY_PROOFS(e, 1, FALSE);
    if (!strcmp(fx, "wound")) return wound(vec(c.x - x * 0.13f, c.y - y * 0.13f, c.z), x, y);
    if (!strcmp(fx, "hat")) return PED::KNOCK_OFF_PED_PROP(e, TRUE, TRUE, TRUE, TRUE);
    spray(fx, vec(c.x - x * 0.13f, c.y - y * 0.13f, c.z), dirHeading(-x, -y), tilt, size);
}
}  // namespace sf::attack
