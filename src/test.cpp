// The test interface: see test.h.
#include "gamesound.h"
#include "police.h"
#include "bind.h"
#include "hidpad.h"
#include "attack.h"
#include "fist.h"
#include "gait.h"
#include "collide.h"
#include "phase.h"
#include "phasecars.h"
#include "menu.h"
#include "test.h"
#include "make.h"
#include "gamemem.h"
#include "wall.h"
#include "pclock.h"
#include "pose.h"
#include "gore.h"
#include "swap.h"
#include "fx.h"
#include "gfx.h"
#include "hurt.h"
#include "rec.h"
#include "nav.h"
#include <cstring>
#include <cstdio>
#include <deque>
#include <set>
#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace sf::clothlab { void write(const Ped& p, int index); }
namespace sf {
void feedKey(int vk);  // main.cpp
}
namespace sf::test {
void stickReport();
namespace { double g_ctlUntil = 0; }
namespace {
float g_rsX = 0, g_rsY = 0;
double g_rsUntil = 0;
std::deque<std::string> g_queue;
double g_freezeUntil = 0;
double g_nextPoll = 0, g_busyUntil = 0, g_lastCmd = -1e9;
float g_trL = 0, g_trR = 0;
double g_trUntil = 0;
WORD g_padMask = 0;  // "pad": what is held, and how
int g_padTimes = 0;
double g_padOn = 0, g_padGap = 0, g_padFrom = 0;
// "ds": a DualShock 4's own USB report
double g_kbWalk = 0;
unsigned char g_ds[64] = {1, 128, 128, 128, 128, 8};
double g_dsUntil = 0;
float g_dsTo = 999.f;  // ds SECONDS TO=270: the left stick held that way over the ground, wherever the camera looks
void dsHold(const char* s) {
    memset(g_ds, 0, sizeof(g_ds));
    g_dsTo = 999.f;
    g_ds[0] = 1, g_ds[1] = g_ds[2] = g_ds[3] = g_ds[4] = 128;
    bool up = false, down = false, left = false, right = false;
    std::string w;
    const auto one = [&] {
        const size_t eq = w.find('=');
        const std::string k = w.substr(0, eq);
        const float v = eq == std::string::npos ? 1.f : static_cast<float>(atof(w.c_str() + eq + 1));
        const auto ax = [&](float f) { return static_cast<unsigned char>(std::min(255.f, std::max(0.f, 128.f + f * 127.f))); };
        if (k == "UP") up = true;
        else if (k == "DOWN") down = true;
        else if (k == "LEFT") left = true;
        else if (k == "RIGHT") right = true;
        else if (k == "SQ") g_ds[5] |= 0x10;
        else if (k == "X") g_ds[5] |= 0x20;
        else if (k == "O") g_ds[5] |= 0x40;
        else if (k == "TRI") g_ds[5] |= 0x80;
        else if (k == "L1") g_ds[6] |= 0x01;
        else if (k == "R1") g_ds[6] |= 0x02;
        else if (k == "L3") g_ds[6] |= 0x40;
        else if (k == "R3") g_ds[6] |= 0x80;
        else if (k == "L2") g_ds[6] |= 0x04, g_ds[8] = static_cast<unsigned char>(v * 255);
        else if (k == "R2") g_ds[6] |= 0x08, g_ds[9] = static_cast<unsigned char>(v * 255);
        else if (k == "LX") g_ds[1] = ax(v);
        else if (k == "LY") g_ds[2] = ax(-v);
        else if (k == "TO") g_dsTo = v;
        else if (k == "RX") g_ds[3] = ax(v);
        else if (k == "RY") g_ds[4] = ax(-v);
        else if (!k.empty() && k != "-") log("ds: %s?", k.c_str());
        w.clear();
    };
    for (; *s; s++)
        if (*s == '+') one();
        else w += *s;
    one();
    g_ds[5] |= up ? (right ? 1 : left ? 7 : 0) : down ? (right ? 3 : left ? 5 : 4) : right ? 2 : left ? 6 : 8;
}
// simulated input
double g_runUntil = 0;
double g_stickUntil = 0;
float g_stickX = 0, g_stickY = 0, g_stickSecs = 0, g_stickNoise = 0, g_stickRun = 0, g_stickSum = 0, g_stickAbs = 0;
int g_stickN = 0;
double g_roamUntil = 0, g_roamNext = 0, g_roamStill = 0;
Vector3 g_roamHome{}, g_roamAt{};
int g_roamLevel = 0;
uint32_t g_roamSeed = 1;
float rnd() { return (g_roamSeed = g_roamSeed * 1664525u + 1013904223u) / 4294967296.f; }
double g_fpsUntil = 0, g_fpsT0 = 0;
int g_fpsFrame0 = 0, g_fpsTicks = 0;
float g_throttle = 0, g_steer = 0;
double g_tpSettle = 0, g_tpSafeUntil = 0;
float g_tpSettleZ = 0;
double g_worldAt = 0;
bool g_tpSafe = false;
bool g_mortal = false;
int g_lowest = 100000, g_hitsWere = 0;  // "healthlog"
bool g_barrLog = false;
double g_barrNext = 0, g_barrGo = 0;
float g_barrV = 0, g_barrH = 0, g_barrMin = 99, g_barrEnd = 0, g_barrPace = 0;
int g_barrOn = -1;
std::vector<collide::Barrier> g_barrs;  // crash barriers met on the way (tests)
// A person who is shot at, and how his body moves from then on (user, 2026-12-22: he stands upright again with every hit)
struct Victim {
    Entity e;
    int shots = 0, bHead = -1, bHip = -1, fired = 0, resets = 0;
    double gap = 0.5, until = 0, t0 = 0, nextShot = 0, nextLog = 0;
    bool head = true, have = false;
    float low = 99, lastHead = 0, lastHip = 0;
    int lastFlags = -1;
    bool his = false;            // the mod's shot, but fired on his clock
    bool own = false;            // his own gun, aimed and fired like a player does it
    double fireTill = 0;
    float sx = -1, sy = -1, ex = 0, ey = 0, ox = 0, oy = 0;  // which way the look controls turn the camera (found by trying)
    int tries = 0;
    double pullT = 0;
    int hp = 0;
    float downFor = 0, world = 0;  // tripped: how long he still lies, in the world's time
    double lastT = 0;
} V;
// Turns the camera to a point with the game's look controls, the aim button held; true: it points there.
bool aimAt(const Vector3& at) {
    static const uint32_t lr = joaat("INPUT_LOOK_LR"), ud = joaat("INPUT_LOOK_UD"), aim = joaat("INPUT_AIM");
    const Vector3 c = CAM::GET_FINAL_RENDERED_CAM_COORD();
    Vector3 r = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
    if (std::fabs(r.x) > 3.2f || std::fabs(r.z) > 6.4f) r.x *= 0.01745329f, r.z *= 0.01745329f;
    const float dx = at.x - c.x, dy = at.y - c.y, dz = at.z - c.z, h = std::max(0.05f, std::sqrt(dx * dx + dy * dy));
    float ex = std::atan2(-dx, dy) - r.z, ey = std::atan2(dz, h) - r.x;
    while (ex > 3.14159f) ex -= 6.28319f;
    while (ex < -3.14159f) ex += 6.28319f;
    ex *= 57.29578f, ey *= 57.29578f;
    if (false) {  // (it is -1 and -1 on this build; looking for it lost the target now and then)
        if (std::fabs(V.ox) > 0.05f && std::fabs(ex) > std::fabs(V.ex) + 0.15f) V.sx = -V.sx;
        if (std::fabs(V.oy) > 0.05f && std::fabs(ey) > std::fabs(V.ey) + 0.15f) V.sy = -V.sy;
    }
    V.ex = ex, V.ey = ey;
    auto out = [](float e, float a, float k) { return std::fabs(e) < 0.25f ? 0.f : (e > 0 ? 1.f : -1.f) * std::min(1.f, a + std::fabs(e) * k); };
    V.ox = V.sx * out(ex, 0.12f, 0.045f), V.oy = V.sy * out(ey, 0.35f, 0.12f);
    PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, aim, 1.0f);
    if (V.ox != 0.f) PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, lr, V.ox);
    if (V.oy != 0.f) PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, ud, V.oy);
    const float dist = std::sqrt(h * h + dz * dz), tol = std::max(0.35f, 0.07f / std::max(0.5f, dist) * 57.3f);
    return std::fabs(ex) < tol && std::fabs(ey) < tol;
}
// lookto HEADING: turns the game's camera there with its look control, as the player's mouse would
float g_blick = 0;
double g_blickUntil = 0;
void blickTick(double t) {
    static const uint32_t lr = joaat("INPUT_LOOK_LR");
    float z = CAM::GET_FINAL_RENDERED_CAM_ROT(2).z;
    if (camUnits() == 1 || std::fabs(z) > 6.4f) z *= 0.01745329f;
    float e = g_blick * 0.01745329f - z;
    while (e > 3.14159f) e -= 6.28319f;
    while (e < -3.14159f) e += 6.28319f;
    e *= 57.29578f;
    if (std::fabs(e) < 0.8f || t > g_blickUntil) {
        log("test: the camera looks %.1f degrees beside %.0f", -e, g_blick);
        g_blickUntil = 0, g_busyUntil = t;
        return;
    }
    PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, lr, (e > 0 ? -1.f : 1.f) * std::min(1.f, 0.10f + std::fabs(e) * 0.03f));
}
void victimTick(double t) {
    if (t > V.until || !ENTITY::DOES_ENTITY_EXIST(V.e)) {
        log("victim: end, %d shots, %d times upright again", V.fired, V.resets);
        V.until = 0;
        return;
    }
    const Vector3 h = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(V.e, V.bHead), b = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(V.e, V.bHip), at = ENTITY::GET_ENTITY_COORDS(V.e, FALSE);
    float g = at.z - 1.f;
    collide::ground(at.x, at.y, at.z + 0.5f, at.z - 3.f, 1e9f, 0, V.e, g);
    const float hh = h.z - g, bh = b.z - g;
    const int flags = (PED::IS_PED_RAGDOLL(V.e) ? 1 : 0) | (PED::IS_PED_DEAD_OR_DYING(V.e, TRUE) ? 2 : 0) | (ENTITY::IS_ENTITY_DEAD(V.e) ? 4 : 0) | (TASK::IS_PED_GETTING_UP(V.e) ? 8 : 0);
    static double was = 0;
    if (V.downFor > 0) {
        if (ENTITY::GET_ENTITY_HEALTH(V.e) <= 10 && V.hp > 10) ENTITY::SET_ENTITY_HEALTH(V.e, V.hp, Entity{}, FALSE, FALSE);
        V.downFor -= static_cast<float>(std::min(0.2, t - was)) * move::worldScale();
        if (V.downFor <= 0) TASK::CLEAR_PED_TASKS(V.e, FALSE, FALSE), log("victim: %.2f s told to get up", t - V.t0);
    }
    V.world += static_cast<float>(std::min(0.2, t - was)) * move::worldScale();
    was = t;
    if (V.have && std::fabs(hh - V.lastHead) > 0.03f + 5.f * static_cast<float>(std::min(0.2, t - V.lastT)) * move::worldScale())
        log("victim: JUMP: head %.2f to %.2f, hip %.2f to %.2f in one tick, flags %d, %.2f s (world %.3f)", V.lastHead, hh, V.lastHip, bh, flags, t - V.t0, V.world);
    V.lastT = t;
    V.low = std::min(V.low, hh);
    if (V.have && hh > V.low + 0.30f) V.resets++, log("victim: UP AGAIN: head %.2f after a low of %.2f (last tick %.2f), hip %.2f, flags %d, %.2f s", hh, V.low, V.lastHead, bh, flags, t - V.t0), V.low = hh;
    if (t >= V.nextLog || flags != V.lastFlags) {
        V.nextLog = t + 0.40;
        log("victim: %.2f s head %.2f hip %.2f lean %.2f flags %d health %d shots %d", t - V.t0, hh, bh, std::hypot(h.x - b.x, h.y - b.y), flags, ENTITY::GET_ENTITY_HEALTH(V.e), V.fired);
    }
    V.lastHead = hh, V.lastHip = bh, V.lastFlags = flags, V.have = true;
    if (V.own) {
        const bool on = aimAt(V.head ? h : vec(b.x, b.y, b.z + 0.25f));
        if (V.fired < V.shots && t >= V.nextShot && on) {
            V.nextShot = t + V.gap, V.fireTill = t + 0.12, V.fired++;
            lab::command("labpress", nullptr, 0, "labpress INPUT_ATTACK 0.08");  // (the way that fired last night)
            log("victim: trigger pulled, %.2f and %.2f degrees off", V.ex, V.ey);
        } else if (t >= V.pullT) {
            V.pullT = t + 1.0;
            log("victim: aiming, %.1f and %.1f degrees off, looking %.2f %.2f", V.ex, V.ey, V.ox, V.oy);
        }
        return;
    }
    if (!V.own && V.fired < V.shots && t >= V.nextShot) {
        V.nextShot = t + V.gap, V.fired++;
        if (V.his) pclock::asHim(true);
        move::testShotAt(V.head ? h : vec(b.x, b.y, b.z + 0.25f), t);
        if (V.his) pclock::asHim(false);
    }
}
Ped g_made[8]{};  // the people "dummy" made
// "watch SECS": all of them at once: who goes down, who stands upright again all of a sudden (a reset)
int g_watchFine = -1;  // tests: this one is written down tick by tick ("fine N")
struct Watched { int bHead = -1, bHip = -1, flags = -1, resets = 0, hp = 0, hits = 0; float low = 99, last = 0, first = 0, g0 = 0; double downT = 0, upT = 0, nextLog = 0; bool have = false; Vector3 at; } g_w[8];
double g_watchUntil = 0, g_watchT0 = 0;
struct Volley { int who = -1, left = 0, part = 0; double next = 0, gap = 0.2; } g_vol[8];
int flagsOf(const Ped& e) {
    return (PED::IS_PED_RAGDOLL(e) ? 1 : 0) | (PED::IS_PED_DEAD_OR_DYING(e, TRUE) ? 2 : 0) | (ENTITY::IS_ENTITY_DEAD(e) ? 4 : 0) | (TASK::IS_PED_GETTING_UP(e) ? 8 : 0);
}
// draw HEX METHOD [TIMEOUT]: from an empty hand, how long until that weapon is in it. METHOD 0: chosen (as from the wheel),
// 1: the aim button alone, 2: the fire button alone
struct Draw { int at = 0, how = 0; uint32_t w = 0; double t = 0, until = 0; } D;
uint32_t inHand() {
    alignas(16) uint64_t out[2] = {};
    vh::invoke<uint64_t>(0x465FE2ABC5781BB4ull, me(), out, 0, FALSE);
    return static_cast<uint32_t>(out[0]);
}
bool drawTick(double t) {  // true: still at it
    if (!D.at) return false;
    if (D.at == 1) {
        WEAPON::SET_CURRENT_PED_WEAPON(me(), 0x5595784Fu, TRUE, 0, FALSE, FALSE, 0);
        D.at = 2, D.t = t + 0.7;
    } else if (D.at == 2 && t >= D.t) {
        if (inHand() != 0x5595784Fu) log("draw: the hand is not empty (%08x)", inHand());
        if (D.how == 0) WEAPON::SET_CURRENT_PED_WEAPON(me(), D.w, FALSE, 0, FALSE, FALSE, 0);
        else if (D.how == 1) lab::command("labpress", nullptr, 0, "labpress INPUT_AIM 2.5");
        else lab::command("labpress", nullptr, 0, "labpress INPUT_ATTACK 0.2");
        D.at = 3, D.t = t;
    } else if (D.at == 3) {
        const uint32_t h = inHand();
        if (h != 0x5595784Fu && (D.how || h == D.w)) log("draw: %08x in his hand after %.2f s (way %d, %.0f km/h)", h, t - D.t, D.how, move::speed() * 3.6f), D.at = 0;
        else if (t >= D.until) log("draw: NOT in his hand after %.1f s (way %d, held %08x, %.0f km/h)", t - D.t, D.how, h, move::speed() * 3.6f), D.at = 0;
    }
    return D.at != 0;
}
// "tear WHO key=value ...": what takes a limb off? w weapon, dmg, from (m), n shots a part and round, parts (0/1 forearm, 2/3 calf, 4/5 upper arm, 6/7 thigh, 8 head, 9/a hand, b/c foot),
// f where along the part (0..1), all=1 all n in one tick, up=1 from above, side=1 across, gap seconds, own=0 nobody's shot, kill=1 dead first (no shot), boom=TYPE,SIZE an explosion instead
struct Tear { int who = -1; uint32_t w = 0xF238661C; float dmg = 400, from = 0.8f, f = 0.5f, gap = 0, boom = -1, size = 1, v = 2000; int n = 3, all = 0, up = 0, side = 0, own = 1, kill = 0, head = 0, step = 0; char parts[40] = "80123"; double next = 0; } g_tear[8];
Vector3 boneOf(const Ped& e, const char* b) {
    const int i = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(e, static_cast<int>(joaat(b)));
    return i < 0 ? ENTITY::GET_ENTITY_COORDS(e, FALSE) : ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(e, i);
}
const char* const kPartOf[13][2] = {{"SKEL_L_Forearm", "SKEL_L_Hand"}, {"SKEL_R_Forearm", "SKEL_R_Hand"}, {"SKEL_L_Calf", "SKEL_L_Foot"}, {"SKEL_R_Calf", "SKEL_R_Foot"},
                                    {"SKEL_L_UpperArm", "SKEL_L_Forearm"}, {"SKEL_R_UpperArm", "SKEL_R_Forearm"}, {"SKEL_L_Thigh", "SKEL_L_Calf"}, {"SKEL_R_Thigh", "SKEL_R_Calf"},
                                    {"SKEL_Neck1", "SKEL_Head"}, {"SKEL_L_Hand", "SKEL_L_Finger21"}, {"SKEL_R_Hand", "SKEL_R_Finger21"}, {"SKEL_L_Foot", "SKEL_L_Toe0"}, {"SKEL_R_Foot", "SKEL_R_Toe0"}};
Vector3 along(const Ped& e, int part, float f) {
    const Vector3 a = boneOf(e, kPartOf[part][0]), b = boneOf(e, kPartOf[part][1]);
    return vec(a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f, a.z + (b.z - a.z) * f);
}
// chase SECONDS [STICK]: he walks at one test person after the other until he is in the middle of each
double g_chaseUntil = 0;
float g_chaseStick = 1;
int g_chase = 0;
uint64_t g_kind[8] = {};  // kind I KEY: which character the I-th test person is (0: as always)
double g_huntUntil = 0;  // hunt SECONDS: the same with whoever is nearest in the street
int g_hunted = 0;
void huntTick(double t) {
    if (t >= g_huntUntil) return;
    static std::vector<Entity> all;
    collide::lookAround(t, true);
    collide::nearby(false, all);
    const Vector3 o = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
    float best = 40, bx = 0, by = 0;
    for (const Entity& e : all) {
        if (same(e, me()) || !ENTITY::DOES_ENTITY_EXIST(e) || ENTITY::IS_ENTITY_DEAD(e) || !PED::IS_PED_HUMAN(e) || PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE)) continue;
        const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
        const float x = q.x - o.x, y = q.y - o.y, d = std::hypot(x, y);
        if (std::fabs(q.z - o.z) < 2.5f && d < best) best = d, bx = x, by = y;
    }
    if (best < 40) lab::walkTo(t + 0.4, -std::atan2(bx, by) * 57.29578f, 1);
}
void chaseTick(double t) {
    huntTick(t);
    if (t >= g_chaseUntil) return;
    while (g_chase < 8 && (!g_made[g_chase].valid() || !ENTITY::DOES_ENTITY_EXIST(g_made[g_chase]))) g_chase++;
    if (g_chase >= 8) return;
    const Vector3 q = ENTITY::GET_ENTITY_COORDS(g_made[g_chase], FALSE), o = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
    const float x = q.x - o.x, y = q.y - o.y, d = std::hypot(x, y);
    if (d < 0.3f) {
        log("test: he is in person %d (%.2f m)", g_chase, d), g_chase++;
        return;
    }
    lab::walkTo(t + 0.4, -std::atan2(x, y) * 57.29578f, g_chaseStick);
}
struct Fire { int who = -1, part = 6, left = 0, tog = 1, slot = 0, near_ = 0; float f = 0.5f, x = 1, y = 1; double gap = 0.6, next = 0; } g_fire;
int g_keep = 0;
void fireTick(double t) {
    if (g_fire.left <= 0 || t < g_fire.next) return;
    const Ped e = g_made[g_fire.who];
    if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) { g_fire.left = 0; return; }
    const Vector3 q = along(e, g_fire.part, g_fire.f);
    if (g_fire.near_) {  // he stands right beside that limb, on the side away from the body: nothing else is in the way
        const Vector3 c = ENTITY::GET_ENTITY_COORDS(e, FALSE), h = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        float x = q.x - c.x, y = q.y - c.y;
        const float n = std::hypot(x, y);
        if (n < 0.05f) x = 1, y = 0; else x /= n, y /= n;
        const Vector3 at = vec(q.x + x * 1.1f, q.y + y * 1.1f, h.z);
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me(), at, FALSE, FALSE, FALSE, 0.f);
        ENTITY::SET_ENTITY_HEADING(me(), std::atan2(x, -y) * 57.29578f);
        if (g_fire.near_ == 1) { g_fire.near_ = 2, g_fire.next = t + 0.35; return; }  // (first he gets there, then he shoots)
        g_fire.near_ = 1;
    }
    const Entity b = PED::_SHOOT_TRIGGER_AT_COORDS(me(), q, g_fire.tog ? TRUE : FALSE, g_fire.x, g_fire.slot, g_fire.y);
    int bone = 0;
    PED::GET_PED_LAST_DAMAGE_BONE(e, reinterpret_cast<uintptr_t>(&bone));
    log("fire: bone %d, at %d part %d, bullet %d, his health %d, shooting %d, ready %d, in hand %08x", bone, g_fire.who, g_fire.part, b.valid(), ENTITY::GET_ENTITY_HEALTH(e), PED::IS_PED_SHOOTING(me()), WEAPON::IS_PED_WEAPON_READY_TO_SHOOT(me()), inHand());
    if (g_keep >> g_fire.who & 1) ENTITY::SET_ENTITY_HEALTH(e, 9999, Entity{}, FALSE, FALSE);
    g_fire.left--, g_fire.next = t + g_fire.gap;
}
bool pmPeek(uintptr_t at, void* out, size_t n) {
    __try {
        memcpy(out, reinterpret_cast<const void*>(at), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Everything within two steps of the game's object of a person: blocks of (address, size, parent block, offset in it), then the bytes.
void pmem(int who, const char* name, uint32_t from = 0) {  // FROM: only what hangs on the pointer at that place in it, but more of it
    const Ped e = who < 0 ? me() : g_made[who & 7];
    const uintptr_t ped = e.valid() ? warp::pedPointer(e) : 0;
    if (!ped) return log("pmem: no person %d", who);
    struct B { uint64_t at; uint32_t size; int32_t parent; uint32_t off; uint32_t depth; };
    const uint64_t root = from ? *reinterpret_cast<const uint64_t*>(ped + from) : ped;
    std::vector<B> todo{{root, from ? 0x2000u : 0x4000u, -1, 0, 0}};
    std::vector<uint8_t> out;
    std::set<uint64_t> seen{root, ped};
    std::vector<uint8_t> buf(0x4000);
    const uintptr_t g = reinterpret_cast<uintptr_t>(getGameBase());
    for (size_t i = 0; i < todo.size() && todo.size() < 14000; i++) {
        B b = todo[i];
        uint32_t got = 0;
        while (got < b.size && pmPeek(b.at + got, buf.data() + got, 0x100)) got += 0x100;
        b.size = todo[i].size = got;
        const uint8_t* h = reinterpret_cast<const uint8_t*>(&b);
        out.insert(out.end(), h, h + sizeof b);
        out.insert(out.end(), buf.begin(), buf.begin() + got);
        if (b.depth >= 2) continue;
        for (uint32_t o = 0; o + 8 <= got; o += 8) {
            const uint64_t v = *reinterpret_cast<const uint64_t*>(buf.data() + o);
            if (v < 0x10000 || v > 0x7FFFFFFFFFFFull || (v & 7) || (v >= g && v < g + 0x9000000) || !seen.insert(v).second) continue;
            if ((v >> 32) >= 0xE0 && (v >> 32) <= 0xFF) continue;  // (a thread's stack)
            todo.push_back({v, (b.depth ? 0x200u : 0x800u) * (from ? 2 : 1), static_cast<int32_t>(i), o, b.depth + 1});
        }
    }
    std::wstring nm;
    for (const char* q = name; *q; q++) nm += static_cast<wchar_t>(*q);
    FILE* w = nullptr;
    if (!_wfopen_s(&w, (dir() + L"SpeedForce\\" + nm + L".pm").c_str(), L"wb") && w) fwrite(out.data(), 1, out.size(), w), fclose(w);
    log("pmem: base %llx, person %d (%llx), %zu blocks, %zu bytes, health %d", static_cast<unsigned long long>(g), who, static_cast<unsigned long long>(ped), todo.size(), out.size(), ENTITY::GET_ENTITY_HEALTH(e));
}
// The game has 450 places for weapons; once they are all taken no bullet of anybody hurts any more (seen 2026-12-23 20:51 after 14 hours
// of tests: 403 fists nobody held, made fifteen at a stroke). Which of our tests does that?
void placesTick() {
    static int was = -1;
    const uintptr_t pool = *reinterpret_cast<const uintptr_t*>(reinterpret_cast<uintptr_t>(getGameBase()) + 0xABBE940);
    if (!pool) return;
    const int used = *reinterpret_cast<const int*>(pool + 0x10);
    if (was >= 0 && (used - was >= 6 || (used >= 400 && was < 400))) log("wpool: %d places taken at a stroke, %d of 450 now", used - was, used);
    was = used;
}
void tearTick(double t) {
    fireTick(t);
    placesTick();
    int fired = 0;
    for (int z = 0; z < 8 && fired < 1; z++) {  // (a volley at all eight in one tick was too much for the game: crash 2026-12-23 06:52)
        Tear& v = g_tear[z];  // one after the other, each gets his shots tick by tick
        if (v.who < 0 || t < v.next) continue;
        fired++;
        const Ped e = g_made[v.who];
        if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) { v.who = -1; continue; }
        if (v.kill) {
            PED::APPLY_DAMAGE_TO_PED(e, 1000, 0, me(), FALSE, 0x5595784Fu);
            v.next = t + (v.kill > 1 ? v.kill * 0.1 : 0.1), v.kill = 0;
            continue;
        }
        if (v.head) { PED::EXPLODE_PED_HEAD(e, v.w), v.head = 0; continue; }
        if (v.boom >= 0) {
            FIRE::ADD_OWNED_EXPLOSION(me(), boneOf(e, "SKEL_Pelvis"), static_cast<int>(v.boom), v.size, FALSE, TRUE, 0.f);
            v.who = -1;
            continue;
        }
        const int n = std::max(1, v.n);
        for (int k = 0; k < (v.all ? n : 1) && v.who >= 0; k++) {
            const char c = v.parts[v.step / n];
            if (!c) { v.who = -1; break; }
            const int part = c >= 'a' ? c - 'a' + 10 : c - '0';
            if (part < 0 || part > 12) { v.who = -1; break; }
            const Vector3 q = along(e, part, part == 8 ? 1.4f : v.f), m = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
            float dx = q.x - m.x, dy = q.y - m.y;
            const float l = std::max(0.1f, std::sqrt(dx * dx + dy * dy)), sx = v.all ? 0.02f * std::cos(k * 2.4f) : 0, sy = v.all ? 0.02f * std::sin(k * 2.4f) : 0;
            dx /= l, dy /= l;
            if (v.side) { const float o = dx; dx = -dy, dy = o; }
            const Vector3 a = v.up ? vec(q.x + sx + 0.02f, q.y + sy, q.z + v.from) : vec(q.x - dx * v.from, q.y - dy * v.from, q.z + 0.1f * v.from + sy);
            const Vector3 b = v.up ? vec(q.x + sx, q.y + sy, q.z - 0.3f) : vec(q.x + dx * 0.4f + sx, q.y + dy * 0.4f + sy, q.z - 0.04f);
            MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(a, b, static_cast<int>(v.dmg), TRUE, v.w, v.own ? static_cast<Entity>(me()) : Entity{}, TRUE, v.v, FALSE);
            v.step++;
        }
        v.next = t + v.gap;
    }
}
void ENTITY_SCALE(const Ped& e, int id, const Vector3& s) { PED::_SET_PED_RAGDOLL_BONE_SCALE(e, id, s); }
void limbsOf(int i) {
    const Ped e = g_made[i];
    if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) return;
    log("limbs %d: dead %d health %d", i, ENTITY::IS_ENTITY_DEAD(e), static_cast<int>(ENTITY::GET_ENTITY_HEALTH(e)));
}
void watchTick(double t) {
    for (Volley& v : g_vol) {
        if (v.who < 0 || v.left <= 0 || t < v.next) continue;
        const Ped e = g_made[v.who];
        if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) { v.who = -1; continue; }
        const char* bone = v.part == 1 ? "SKEL_Head" : v.part == 2 ? "SKEL_L_Calf" : v.part == 3 ? "SKEL_R_Forearm" : "SKEL_Spine2";
        const Vector3 q = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(e, ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(e, static_cast<int>(joaat(bone))));
        v.next = t + v.gap, v.left--;
        g_w[v.who].hits++;
        move::testShotAt(q, t);
    }
    if (g_watchUntil <= 0) return;
    const bool end = t > g_watchUntil;
    for (int i = 0; i < 8; i++) {
        const Ped e = g_made[i];
        Watched& w = g_w[i];
        if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) continue;
        if (w.bHead < 0) {
            w.bHead = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(e, static_cast<int>(joaat("SKEL_Head")));
            w.bHip = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(e, static_cast<int>(joaat("SKEL_Pelvis")));
        }
        const Vector3 h = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(e, w.bHead), b = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(e, w.bHip);
        if (!w.have) w.g0 = b.z - 1.f, collide::ground(b.x, b.y, b.z + 0.6f, b.z - 3.f, 1e9f, 0, e, w.g0);  // (once: later others lie in the ray's way)
        const float g = w.g0;
        const float hh = h.z - g, bh = b.z - g, lean = std::hypot(h.x - b.x, h.y - b.y);
        const int f = flagsOf(e), hp = ENTITY::GET_ENTITY_HEALTH(e);
        const float up = hh - bh;  // the head over the hip: one who flies rises with both
        if (!w.have) w.have = true, w.first = hh, w.last = up, w.low = up;
        const float scale = move::worldScale();
        if (g_watchFine == i) {
            const Vector3 r = ENTITY::GET_ENTITY_ROTATION(e, 2), c = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            log("fine %d: hip %.2f up %.2f lean %.2f at %.2f %.2f %.2f rot %.0f %.0f %.0f flags %d hp %d own head %.2f", i, bh, up, lean, c.x, c.y, c.z - g, r.x * 57.3f, r.y * 57.3f, r.z * 57.3f, f, hp, pose::gameHead());
        }
        // upright again faster than a person can get up: a jump of the head in a tick, or upright after a low without getting up
        if (up - w.last > 0.05f + 4.f * static_cast<float>(std::min(0.2, t - w.upT)) * std::max(scale, 0.02f) && up > w.low + 0.25f && up > 0.45f)
            w.resets++, log("watch %d: RESET: head over hip %.2f -> %.2f in one tick (low was %.2f), hip %.2f lean %.2f flags %d>%d hp %d, world %.3f", i, w.last, up, w.low, bh, lean, w.flags, f, hp, scale), w.low = up;
        w.upT = t;
        w.low = std::min(w.low, up);
        if (f != w.flags || t >= w.nextLog || end) {
            w.nextLog = t + 1.5;
            if (end) {  // the ground under where he lies now: thrown 50 m he lies higher or lower than where he stood (M8)
                float gl = 0;
                if (collide::ground(b.x, b.y, b.z + 0.3f, b.z - 6.f, 1e9f, 0, e, gl)) log("watch %d: lies %.0f cm (hip) and %.0f cm (head) over the ground there, which is %.1f m %s where he stood", i, (b.z - gl) * 100, (h.z - gl) * 100, std::fabs(gl - g), gl > g ? "above" : "below");
            }
            log("watch %d: %.1f s head %.2f hip %.2f lean %.2f flags %d hp %d hits %d%s", i, t - g_watchT0, hh, bh, lean, f, hp, w.hits, end ? w.resets ? " END: RESET SEEN" : up < 0.35f ? " END: down" : " END: upright" : "");
        }
        w.last = up, w.flags = f, w.hp = hp;
    }
    if (end) g_watchUntil = 0;
}
bool g_follow = false;  // a test run that keeps to the road
float g_followDir = 0;
bool g_soft = false, g_hard = false, g_jump = false;
// a teleport onto the ground: hold the ped up high until the map under it has loaded
int g_tp = 0;
Vector3 g_tpAt;
float g_tpHeading = 0, g_tpZ = 0;
double g_tpStep = 0;
bool g_tpHaveHeading = false;
double g_tpStart = 0;

bool groundBelow(float x, float y, float& gz, float from = 900.f) {
    const int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(vec(x, y, from), vec(x, y, from - 60.f), cfg.probeFlags, me(), 7);
    if (h <= 0) return false;
    alignas(16) uint64_t hit[2] = {}, end[2] = {}, normal[2] = {}, ent[2] = {};
    const uint32_t st = vh::invoke<uint32_t>(0xAEF704E212175383ull, h, hit, end, normal, ent, FALSE);
    if (st != 2 || !(hit[0] & 0xFF)) return false;
    Vector3 at;
    memcpy(&at, end, sizeof(Vector3));
    gz = at.z;
    return true;
}
// a line of sight between two points (true: something is in the way)
bool blockedLine(const Vector3& a, const Vector3& b) {
    const int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(a, b, cfg.probeFlags, me(), 7);
    if (h <= 0) return false;
    alignas(16) uint64_t hit[2] = {}, end[2] = {}, normal[2] = {}, ent[2] = {};
    const uint32_t st = vh::invoke<uint32_t>(0xAEF704E212175383ull, h, hit, end, normal, ent, FALSE);
    return st == 2 && (hit[0] & 0xFF);
}

void logPos(const char* what) {
    const Ped p = me();
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    float gz = 0;
    const bool g = groundBelow(at.x, at.y, gz, at.z + 0.5f);
    log("test %s: pos %.1f %.1f %.1f, heading %.0f, camera %.0f, ground %s%.1f, speed mode %d level %d", what, at.x, at.y, at.z,
        ENTITY::GET_ENTITY_HEADING(p) / kDeg, camYaw(), g ? "" : "none ", gz, move::active(), move::level());
}

// Which way is free: for every 10 degrees, how far the ground goes on without a wall or a drop (to 400 m), and how
// much it rises or falls on the way.
float g_hd = 0.f;  // the test command "hd"
int g_focus = 0;     // "focusmode"
float g_focusAhead = 0.f;
float g_driveMs = 0, g_driveH = 0;
double g_driveUntil = 0;
void driveTick(double t) {
    if (t >= g_driveUntil) return;
    const Vehicle v = PED::GET_VEHICLE_PED_IS_USING(me(), FALSE);
    if (!v.valid() || !ENTITY::DOES_ENTITY_EXIST(v)) return;
    ENTITY::SET_ENTITY_HEADING(v, g_driveH);
    VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, g_driveMs, FALSE);
}
bool viewCommand(const std::string& c, const float* a, int n) {
    if (c == "camset" && n >= 2) {  // camset FOV BACK: the speed camera's extra degrees and metres, until the next "ini"
        cfg.camFovExtra = static_cast<float>(a[0]), cfg.camPullBack = static_cast<float>(a[1]);
        log("camset: +%.0f deg, +%.1f m", cfg.camFovExtra, cfg.camPullBack);
        return true;
    }
    if (c == "cammode") return cam::trial(n >= 1 ? static_cast<int>(a[0]) : 0), true;  // how the camera is handed to the game (camera.cpp, hand)
    if (c == "drivecar" && n >= 6) {  // drivecar KMH SECS HEADING X Y Z: the car he sits in, from there straight on at that speed (to compare its picture with his run)
        const Vehicle v = PED::GET_VEHICLE_PED_IS_USING(me(), FALSE);
        if (!v.valid() || !ENTITY::DOES_ENTITY_EXIST(v)) return log("drivecar: he sits in no car"), true;
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(v, vec(a[3], a[4], a[5]), FALSE, FALSE, FALSE, 0.f);
        g_driveMs = static_cast<float>(a[0]) / 3.6f, g_driveH = static_cast<float>(a[2]) * 0.01745329f, g_driveUntil = now() + a[1];
        return true;
    }
    if (c == "hd") {  // hd R: the game's own area of high detail round him (metres, 0: none)
        g_hd = n >= 1 ? static_cast<float>(a[0]) : 0.f;
        if (g_hd <= 0.f) STREAMING::CLEAR_HD_AREA();
        log("hd: %.0f m", g_hd);
        return true;
    }
    if (c == "focusmode") {  // focusmode MODE [SECS]: 0 the game's own, 1 the loading looks from SECS ahead of him, with his velocity
        g_focus = n >= 1 ? static_cast<int>(a[0]) : 0, g_focusAhead = n >= 2 ? static_cast<float>(a[1]) : 0.f;
        if (!g_focus) STREAMING::CLEAR_FOCUS();
        log("focusmode: %d, %.1f s ahead", g_focus, g_focusAhead);
        return true;
    }
    return false;
}
void focusTick(double t) {
    static Vector3 was{};
    static double wasT = 0;
    static float vx = 0, vy = 0;
    if (!g_focus || !me().valid()) { wasT = 0; return; }
    const Vector3 p = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
    const float dt = static_cast<float>(t - wasT);
    if (wasT > 0 && dt > 0.001f && dt < 0.5f) {
        const float x = (p.x - was.x) / dt, y = (p.y - was.y) / dt;
        if (x * x + y * y < 250.f * 250.f) vx += (x - vx) * 0.3f, vy += (y - vy) * 0.3f;
    } else vx = vy = 0;
    was = p, wasT = t;
    STREAMING::SET_FOCUS_POS_AND_VEL(vec(p.x + vx * g_focusAhead, p.y + vy * g_focusAhead, p.z), vec(vx, vy, 0));
}
void scan() {
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
    float g0 = 0;
    if (!groundBelow(at.x, at.y, g0, at.z + 0.5f)) return log("test scan: no ground here");
    for (int a = 0; a < 360; a += 10) {
        float dx, dy;
        headingDir(static_cast<float>(a), dx, dy);
        float prev = g0, lo = g0, hi = g0, d = 0;
        const char* end = "400 m free";
        for (d = 8.f; d <= 400.f; d += 8.f) {
            float gz = 0;
            const float x = at.x + dx * d, y = at.y + dy * d;
            if (!groundBelow(x, y, gz, prev + 3.f)) { end = "no ground"; break; }
            if (std::fabs(gz - prev) > 2.5f) { end = gz > prev ? "step up" : "drop"; break; }
            if (blockedLine(vec(x - dx * 8.f, y - dy * 8.f, prev + 1.0f), vec(x, y, gz + 1.0f))) { end = "wall"; break; }
            prev = gz;
            lo = std::min(lo, gz);
            hi = std::max(hi, gz);
        }
        log("test scan: heading %3d: %3.0f m (%s), ground %.1f .. %.1f (here %.1f)", a, d, end, lo, hi, g0);
    }
}

// Who reels how much at a bullet that does no harm: every test person and he himself get one in the chest from ahead, every 1.5 s, each at their own moment
struct Reel { double shot = 0, next = 0; float base = 0, most = 0, sum = 0; int n = 0; Vector3 at{}; } g_reel[9];
double g_reelUntil = 0;
std::string g_reelLine;
uint32_t g_reelW = 0x298D4E30u;
int g_reelDmg = 1, g_reelOwn = 0;
float g_reelGap = 1.5f;
void reelTick(double t) {
    if (g_reelUntil <= 0) return;
    for (int i = 0; i < 9; i++) {
        const Ped e = i < 8 ? g_made[i] : me();
        Reel& R = g_reel[i];
        if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e) || ENTITY::IS_ENTITY_DEAD(e)) continue;
        const Vector3 h = boneOf(e, "SKEL_Head"), b = boneOf(e, "SKEL_Spine2"), hip = boneOf(e, "SKEL_Pelvis"), f = ENTITY::GET_ENTITY_FORWARD_VECTOR(e);
        const float up = h.z - hip.z;
        if (R.shot > 0 && t - R.shot < 1.2) {  // how far the chest goes from where it was, and how far the head sinks over the hip
            R.most = std::max(R.most, std::hypot(b.x - R.at.x, b.y - R.at.y) + std::max(0.f, R.base - up));
        } else if (R.shot > 0) R.sum += R.most, R.n++, R.shot = 0;
        if (R.next == 0) R.next = t + 0.17 * i;
        if (t < R.next || t > g_reelUntil - 1.5) continue;
        R.next = t + g_reelGap, R.shot = t, R.base = up, R.most = 0, R.at = b;
        if (i < 8) ENTITY::SET_ENTITY_HEALTH(e, 9999, Entity{}, FALSE, FALSE);
        MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(vec(b.x + f.x * 1.2f, b.y + f.y * 1.2f, b.z + 0.05f), vec(b.x - f.x * 0.5f, b.y - f.y * 0.5f, b.z), g_reelDmg, TRUE, g_reelW,
            !g_reelOwn ? Entity{} : i == 8 ? Entity(g_made[0]) : i == 0 ? Entity(g_made[1]) : Entity(g_made[0]), TRUE, g_reelOwn == 2 ? -1.f : 300.f, FALSE);
    }
    if (t < g_reelUntil) return;
    g_reelUntil = 0;
    for (int i = 0; i < 9; i++)
        if (g_reel[i].n) log("reel: %s %d: %.3f m at a hit (%d hits)", i < 8 ? "person" : "himself", i, g_reel[i].sum / g_reel[i].n, g_reel[i].n);
}
bool knockMe(const std::string& c, const float* a, int n) {
    if (c != "knockdown" || n < 1) return false;  // knockdown 0: he is allowed to fall and knocked out; 1: only knocked out; 2 [D]: an explosion D m beside him
    const int k = static_cast<int>(a[0]);
    if (k == 2) {
        const Vector3 q = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        FIRE::ADD_EXPLOSION(vec(q.x + (n >= 2 ? a[1] : 4.f), q.y, q.z), 0, 1.f, TRUE, FALSE, 0.2f);
    } else if (k == 3) {  // 3 [KMH] [DIST]: the nearest car drives into him from his right
        std::vector<Entity> l;
        collide::nearby(true, l);
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE), f = ENTITY::GET_ENTITY_FORWARD_VECTOR(me());
        Entity best;
        float bd = 1e9f;
        for (const Entity& e : l) {
            const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            const float d = std::hypot(q.x - at.x, q.y - at.y);
            if (d > 3.f && d < bd) bd = d, best = e;
        }
        if (!best.valid()) return log("knockdown 3: no car about"), true;
        const float v = (n >= 2 ? a[1] : 50.f) / 3.6f, d = n >= 3 ? a[2] : 9.f;
        const float rx = f.y, ry = -f.x;
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(best, vec(at.x + rx * d, at.y + ry * d, at.z + 0.1f), FALSE, FALSE, FALSE, 0.f);
        ENTITY::SET_ENTITY_HEADING(best, std::atan2(rx, -ry) / kDeg);
        PHYSICS::ACTIVATE_PHYSICS(best);
        ENTITY::SET_ENTITY_VELOCITY(best, vec(-rx * v, -ry * v, 0));
        log("knockdown 3: car %016llx from %.0f m away", static_cast<unsigned long long>(ENTITY::GET_ENTITY_MODEL(best)), bd);
    } else if (k == 5) {  // 5 BITS: what he is proof against
        ENTITY::SET_ENTITY_PROOFS(me(), n >= 2 ? static_cast<int>(a[1]) : 0, FALSE);
    } else if (k == 6 && n >= 2) {  // 6 FLAG [0|1]: one of the game's flags on him: read, set
        const int f = static_cast<int>(a[1]);
        const BOOL was = PED::GET_PED_CONFIG_FLAG(me(), f);
        if (n >= 3) PED::SET_PED_CONFIG_FLAG(me(), f, a[2] > 0);
        log("knockdown 6: flag %d was %d, is %d", f, was, PED::GET_PED_CONFIG_FLAG(me(), f));
        return true;
    } else if (k == 8 && n >= 2) {  // 8 SECONDS [DAMAGE] [GAP]: the test of who reels how much
        for (Reel& R : g_reel) R = Reel{};
        g_reelUntil = now() + a[1], g_reelDmg = n >= 3 ? static_cast<int>(a[2]) : 1, g_reelGap = n >= 4 ? a[3] : 1.5f, g_reelOwn = n >= 5 ? static_cast<int>(a[4]) : 0;
        unsigned w = 0;
        if (n >= 6 && sscanf_s(g_reelLine.c_str(), "%*s %*s %*s %*s %*s %*s %x", &w) == 1 && w) g_reelW = w;
        return true;
    } else if (k == 9 && n >= 4) {  // 9 WHO FROM TO [0|1]: all these flags on one of the people (8: himself)
        const Ped e = a[1] < 8 ? g_made[static_cast<int>(a[1])] : me();
        if (e.valid())
            for (int f = static_cast<int>(a[2]); f <= static_cast<int>(a[3]); f++) {
                static std::map<int, BOOL> was;  // (2: as it was before)
                if (n >= 5 && a[4] == 2) { if (was.count(f)) PED::SET_PED_CONFIG_FLAG(e, f, was[f]); continue; }
                was[f] = PED::GET_PED_CONFIG_FLAG(e, f);
                PED::SET_PED_CONFIG_FLAG(e, f, n < 5 || a[4] > 0);
            }
        return true;
    } else if (k == 7 && n >= 2) {  // 7 MODE: his legs set by the game
        PED::SET_PED_LEG_IK_MODE(me(), static_cast<int>(a[1]));
    } else if (k == 4) {  // 4 0|1: the guard off or on
        cfg.noRagdoll = n >= 2 && a[1] > 0;
    } else {
        const int hp = ENTITY::GET_ENTITY_HEALTH(me());
        if (k == 0) move::stayUp(me(), false);
        TASK::TASK_KNOCKED_OUT(me(), 0, FALSE);
        ENTITY::SET_ENTITY_HEALTH(me(), hp, Entity{}, FALSE, FALSE);
    }
    log("knockdown %d: limp %d", k, PED::IS_PED_RAGDOLL(me()));
    return true;
}
void run(const std::string& line, double t) {
    char cmd[32] = "";
    float a[9] = {};
    char word[64] = "";
    const int n = sscanf_s(line.c_str(), "%31s %f %f %f %f %f %f %f %f %f", cmd, 32, &a[0], &a[1], &a[2], &a[3], &a[4], &a[5], &a[6], &a[7], &a[8]) - 1;
    sscanf_s(line.c_str(), "%*s %63s", word, 64);
    const std::string c = cmd;
    log("test: %s", line.c_str());
    g_lastCmd = t;
    if (c == "person") {  // person MODEL: who the next test person is (nothing: as always)
        char who[96] = "";
        sscanf_s(line.c_str(), "%*s %95s", who, 96);
        g_kind[0] = who[0] ? police::keyOf(who) : 0;
        return;
    }
    if (viewCommand(c, a, n)) return;
    if (c == "padlog") return bind::testLog(n < 1 || a[0] > 0);  // padlog 1|0: every change of the pad's buttons
    if (c == "made") {  // made: where the test people are
        const Vector3 o = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        for (int i = 0; i < 8; i++) {
            if (!g_made[i].valid() || !ENTITY::DOES_ENTITY_EXIST(g_made[i])) continue;
            const Vector3 q = ENTITY::GET_ENTITY_COORDS(g_made[i], FALSE);
            log("made: %d is %.1f m from him at %.0f deg, %.2f m up, seen %d, dying %d, model %016llx", i, std::hypot(q.x - o.x, q.y - o.y), std::atan2(-(q.x - o.x), q.y - o.y) / kDeg, q.z - o.z, ENTITY::IS_ENTITY_VISIBLE(g_made[i]),
                PED::IS_PED_DEAD_OR_DYING(g_made[i], TRUE), static_cast<unsigned long long>(ENTITY::GET_ENTITY_MODEL(g_made[i])));
            const auto high = [&](const char* b) { return ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(g_made[i], ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(g_made[i], static_cast<int>(joaat(b)))).z; };
            log("made: %d his head is %.2f m over his hip, flags %d, health %d", i, high("SKEL_Head") - high("SKEL_Pelvis"), flagsOf(g_made[i]), ENTITY::GET_ENTITY_HEALTH(g_made[i]));
            if (n >= 1) continue;
            collide::sight(g_made[i]);
        }
        return;
    }
    g_reelLine = line;
    if (knockMe(c, a, n)) return;
    if (c == "become") {  // become lucia | jason | MODEL
        char who[96] = "";
        sscanf_s(line.c_str(), "%*s %95s", who, 96);
        swap::testBecome(who);
        return;
    }
    if (c == "labini") {  // labini: do the defaults in the code and those of the shipped INI (SpeedForce\\defaults.ini) agree?
        static Config a1, b1;
        static bind::Binding ba[bind::kActs];
        setIniFile(dir() + L"SpeedForce\\none.ini"), loadConfig(), a1 = cfg;
        for (int i = 0; i < bind::kActs; i++) ba[i] = bind::of(static_cast<bind::Act>(i));
        char file[64] = "defaults.ini";  // labini FILE: another one of the folder (a broken one: every senseless value has to come out as the default)
        sscanf_s(line.c_str(), "%*s %63s", file, 64);
        setIniFile(dir() + L"SpeedForce\\" + std::wstring(file, file + strlen(file))), loadConfig(), b1 = cfg;
        int off = 0;
        const auto* pa = reinterpret_cast<const uint32_t*>(&a1);
        const auto* pb = reinterpret_cast<const uint32_t*>(&b1);
        for (size_t i = 0; i < sizeof(Config) / 4; i++) {
            float fa, fb;
            memcpy(&fa, pa + i, 4), memcpy(&fb, pb + i, 4);
            if (pa[i] != pb[i] && !(std::fabs(fa - fb) < 1e-5f && std::fabs(fa) > 1e-4f)) off++, log("labini: at %zu: code %08x (%g), INI %08x (%g)", i * 4, pa[i], fa, pb[i], fb);
        }
        for (int i = 0; i < bind::kActs; i++) {
            const bind::Binding& bb = bind::of(static_cast<bind::Act>(i));
            if (ba[i].pad != bb.pad || ba[i].keys.key != bb.keys.key || ba[i].keys.hold != bb.keys.hold) off++, log("labini: %ls differs: code %ls / %ls, INI %ls / %ls", bind::iniName(static_cast<bind::Act>(i)),
                bind::padText(ba[i].pad).c_str(), bind::keysText(ba[i].keys).c_str(), bind::padText(bb.pad).c_str(), bind::keysText(bb.keys).c_str());
        }
        setIniFile(L""), loadConfig();
        log("labini: %d differences", off);
        return;
    }
    if (c == "labctl" && n >= 1) return void(g_ctlUntil = now() + a[0]);  // which of the game's controls answers which button (1.0.0)
    if (c == "daytime" && n >= 1) {  // daytime HOUR [MINUTE]: the time of day, for pictures
        CLOCK::SET_CLOCK_TIME(static_cast<int>(a[0]), n >= 2 ? static_cast<int>(a[1]) : 0, 0, FALSE);
        log("test: the clock says %d:%02d", CLOCK::GET_CLOCK_HOURS(), CLOCK::GET_CLOCK_MINUTES());
        return;
    }
    if (c == "lookto" && n >= 1) {  // lookto HEADING: the camera there
        g_blick = a[0], g_blickUntil = t + 4.0, g_busyUntil = t + 4.2;
        return;
    }
    if (c == "healthlog") {  // healthlog: his health, the lowest since the last time asked, the bullets that hit him since then, and whether he can be hurt
        const Ped p = me();
        log("healthlog: %d of %d, lowest %d, %d bullets hit him, can be hurt %d, dead %d, god mode %d", ENTITY::GET_ENTITY_HEALTH(p), ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE), g_lowest,
            hurt::count() - g_hitsWere, ENTITY::GET_ENTITY_CAN_BE_DAMAGED(p) != FALSE, ENTITY::IS_ENTITY_DEAD(p) != FALSE, cfg.godMode);
        g_lowest = ENTITY::GET_ENTITY_HEALTH(p), g_hitsWere = hurt::count();
        return;
    }
    if (c == "explosion" && n >= 1) {  // explosion DISTANCE [KIND]: an explosion that far ahead of him
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE), f = ENTITY::GET_ENTITY_FORWARD_VECTOR(me());
        FIRE::ADD_EXPLOSION(vec(at.x + f.x * static_cast<float>(a[0]), at.y + f.y * static_cast<float>(a[0]), at.z), n >= 2 ? static_cast<int>(a[1]) : 2, 1.f, TRUE, FALSE, 0.3f);
        return;
    }
    if (c == "dropfrom" && n >= 1) {  // dropfrom METRES: he drops from that high above where he is, without a teleport's protection
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me(), vec(at.x, at.y, at.z + static_cast<float>(a[0])), FALSE, FALSE, FALSE, 0.f);
        return;
    }
    if (c == "tp" && n >= 3) {
        collide::expectJump();
        move::haltForTeleport();
        g_tpAt = vec(a[0], a[1], a[2]);
        g_tpHaveHeading = n >= 4;
        g_tpHeading = a[3];
        const Ped p = me();
        if (a[2] == 0.f) {
            g_tpZ = 500.f;
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(a[0], a[1], g_tpZ), FALSE, FALSE, FALSE, 0.f);
            ENTITY::FREEZE_ENTITY_POSITION(p, TRUE);
            g_tp = 1;
            g_tpStart = t;
            g_busyUntil = t + 30;  // until the ground is found
        } else {
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, g_tpAt, FALSE, FALSE, FALSE, 0.f);
            if (g_tpHaveHeading) ENTITY::SET_ENTITY_HEADING(p, g_tpHeading * kDeg);
            g_busyUntil = t + 1.0;
            g_tpSafeUntil = t + 6.0;
        }
    } else if (c == "on") {
        if (!move::active()) app::toggleSpeedForce();
        g_busyUntil = t + 1.0;
    } else if (c == "off") {
        if (move::active()) app::toggleSpeedForce(true);
        g_busyUntil = t + 1.0;
    } else if (c == "toggle") {
        app::toggleSpeedForce();
        g_busyUntil = t + 1.0;
    } else if (c.rfind("lab", 0) == 0) {  // the animation lab (animlab.cpp)
        lab::command(cmd, a, n, line.c_str());
    } else if (c == "slow") {  // slow F: the mod's own slow motion on, the world F times slower; slow 0: off
        float f = 0;
        sscanf_s(line.c_str(), "%*s %f", &f);
        const bool on = speedster::mode() != speedster::Off;
        if (f > 0) cfg.spdStandScale = std::max(0.02f, std::min(1.f, 1.f / f));
        if ((f > 0) != on) speedster::tap(t), speedster::tap(t + 0.1);
    } else if (c == "clock" || c == "stamps" || c == "listen" || c == "realknife" || c == "gamesound") {
        if (c == "clock" || c == "stamps") pclock::lab(line.c_str());
        else gamesound::lab(cmd, a, n, line.c_str());
    } else if (c == "args") {
        pclock::argWatch(n >= 1 && a[0] > 0);
    } else if (c == "bodystep") {
        pclock::bodyInfo();
    } else if (c == "dbg") {
        pclock::debugCalls(n ? static_cast<int>(a[0]) : 20);
    } else if (c == "hw") {
        hwwatch::command(line.c_str());
    } else if (c == "spy") {
        pclock::spyStart(line.c_str());
    } else if (c == "world") {
        g_worldAt = t;
        g_busyUntil = t + 2.0;
        pclock::worldStart();
    } else if (c == "clockprobe") {
        pclock::probeStart(line.c_str());
    } else if (c == "trace" || c == "spin" || c == "dtscan" || c == "trfind" || c == "trdump") {  // the tracer (tracer.cpp)
        tracer::command(cmd, line.c_str());
        if (c == "trace") g_busyUntil = t + a[1] + 0.3;
    } else if (c == "speedster") {  // two presses of its button
        speedster::tap(t);
        speedster::tap(t + 0.1);
    } else if (c == "level" && n >= 1) {
        app::setLevel(static_cast<int>(a[0]));
    } else if ((c == "run" || c == "go") && n >= 1) {
        g_throttle = n >= 2 ? a[1] : 1.f;
        g_steer = n >= 3 ? a[2] : 0.f;
        g_soft = g_hard = false;
        move::setTestHeading(n >= 4 && g_steer == 0.f, a[3]);
        move::setTestSim(g_throttle > 0);
        g_runUntil = g_busyUntil = t + a[0];
        if (c == "go") g_busyUntil = t;  // "go": the run goes on while the next commands are taken (then "wait")
    } else if (c == "timeofday" && n >= 1) {  // timeofday HOUR [MINUTE]: the time of day, for pictures
        CLOCK::SET_CLOCK_TIME(static_cast<int>(a[0]), n >= 2 ? static_cast<int>(a[1]) : 0, 0, FALSE);
    } else if (c == "draw") {
        unsigned h = 0;
        int how = 0;
        float wait = 6;
        if (sscanf_s(line.c_str(), "%*s %x %d %f", &h, &how, &wait) >= 1) D = Draw{1, how, h, 0, t + 0.7 + wait};
    } else if (c == "launch" && n >= 1) {  // launch KMH: at that pace at once (while a "go" runs)
        move::testLaunch(static_cast<float>(a[0]) / 3.6f);
    } else if (c == "brake" && n >= 1) {
        g_throttle = g_steer = 0;
        g_hard = std::string(word) == "hard" || n >= 2;
        g_soft = !g_hard;
        g_runUntil = g_busyUntil = t + a[0];
    } else if (c == "jump") {
        g_jump = true;
    } else if (c == "wait" && n >= 1) {
        g_busyUntil = t + a[0];
    } else if (c == "dump") {  // the overlay's next frame as a PNG in mods\SpeedForce
        std::wstring w(word, word + strlen(word));
        gfx::dump((dir() + L"SpeedForce\\" + w + L".png").c_str());
        g_busyUntil = t + 0.4;
    } else if (c == "rec" && n >= 1) {  // every frame of the next seconds as a CSV in mods\\SpeedForce
        char nm[64] = "rec";
        sscanf_s(line.c_str(), "%*s %*f %63s", nm, 64);
        rec::start(a[0], nm);
    } else if (c == "nav" || c == "navto" || c == "navclear" || c == "node" || c == "roadtp" || c == "water" || c == "mmap" || c == "navpts" || c == "follow") {
        nav::testCommand(cmd, a, n);
    } else if (c == "road" && n >= 1) {  // a run that keeps to the road (the nodes ahead give the heading)
        g_throttle = n >= 2 ? a[1] : 1.f;
        g_steer = 0.f;
        g_soft = g_hard = false;
        g_follow = true;
        g_roamAt = ENTITY::GET_ENTITY_COORDS(me(), FALSE), g_roamStill = t;
        g_followDir = ENTITY::GET_ENTITY_HEADING(me()) / kDeg;
        move::setTestHeading(true, g_followDir);
        move::setTestSim(true);
        g_runUntil = t + a[0];
        g_busyUntil = t;
    } else if (c == "fps") {
        g_fpsT0 = t;
        g_fpsFrame0 = MISC::GET_FRAME_COUNT();
        g_fpsTicks = 0;
        g_fpsUntil = g_busyUntil = t + (n >= 1 ? a[0] : 10.f);
    } else if (c == "fxcheck") {
        fx::check();
    } else if (c == "pos") {
        logPos("pos");
        {
            Vector3 np{};
            float nh = 0;
            const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
            if (nav::roadPlace(at, np, nh)) {  // sideways from the road's line, as its node lies
                float rx, ry;
                headingDir(nh, rx, ry);
                log("test pos: road %.1f m beside its line, the road runs %.0f, he %.0f", std::fabs((at.x - np.x) * ry - (at.y - np.y) * rx), nh, move::runHeading());
            }
        }
        { const Vector3 q = ENTITY::GET_ENTITY_COORDS(me(), FALSE); log("test pos: the height map says %.1f to %.1f here", PATHFIND::GET_APPROX_FLOOR_FOR_POINT(q.x, q.y), PATHFIND::GET_APPROX_HEIGHT_FOR_POINT(q.x, q.y)); }
        log("test pos: health %d", static_cast<int>(ENTITY::GET_ENTITY_HEALTH(me())));
        log("test pos: climbing %d, ladder %d, vaulting %d, attached %d, in air %d, in a vehicle %d", PED::IS_PED_CLIMBING(me()), PED::_IS_PED_CLIMBING_LADDER(me()), PED::IS_PED_VAULTING(me()), ENTITY::IS_ENTITY_ATTACHED(me()), ENTITY::IS_ENTITY_IN_AIR(me()), PED::IS_PED_IN_ANY_VEHICLE(me(), FALSE, FALSE, FALSE));
    } else if (c == "pad" && n >= 2) {  // pad MASK SECONDS [TIMES] [GAP]: controller buttons (XInput's bits), pressed so often
        g_padMask = static_cast<WORD>(a[0]), g_padOn = a[1] > 0.02 ? static_cast<double>(a[1]) : 0.02, g_padTimes = n >= 3 ? static_cast<int>(a[2]) : 1, g_padGap = n >= 4 ? a[3] : 0.12;
        g_padFrom = t;
        g_busyUntil = t + g_padTimes * (g_padOn + g_padGap);
    } else if (c == "ds" && n >= 1) {  // ds SECONDS [L1+UP+R2+LX=0.5+RX=-1 ...]: a DualShock 4 held like this, by the way of the real one
        char what[128] = "";
        sscanf_s(line.c_str(), "%*s %*f %127s", what, 128);
        dsHold(what);
        g_dsUntil = t + a[0], g_busyUntil = t + a[0];
        if (strstr(what, "LY") || strstr(what, "TO=")) move::setTestSim(true);  // (the game itself gets nothing of it: its first step is done for it)
    } else if (c == "kb" && n >= 1) {  // kb SECONDS LMB+1 | SHIFT+X ...: keys and mouse buttons, by the way of the real ones; the last one goes down last
        char what[128] = "";
        sscanf_s(line.c_str(), "%*s %*f %127s", what, 128);
        static const struct { const char* n; int vk; } names[] = {{"LMB", VK_LBUTTON}, {"RMB", VK_RBUTTON}, {"SHIFT", VK_SHIFT}, {"CTRL", VK_CONTROL}, {"LCTRL", VK_LCONTROL}, {"ALT", VK_MENU}, {"TAB", VK_TAB}, {"PGUP", VK_PRIOR}, {"PGDN", VK_NEXT}, {"MMB", VK_MBUTTON}, {"M4", VK_XBUTTON1}, {"ESC", VK_ESCAPE}, {"ENTER", VK_RETURN}, {"UP", VK_UP}, {"DOWN", VK_DOWN}, {"LEFT", VK_LEFT}, {"RIGHT", VK_RIGHT}, {"ENTER", VK_RETURN}, {"SPACE", VK_SPACE}};
        int vk[8] = {}, k = 0;
        std::string w;
        for (const char* s = what;; s++) {
            if (*s && *s != '+') { w += *s; continue; }
            int v = w.size() == 1 ? toupper(static_cast<unsigned char>(w[0])) : 0;
            for (const auto& q : names) if (w == q.n) v = q.vk;
            if (v && k < 8) vk[k++] = v;
            w.clear();
            if (!*s) break;
        }
        bool walks = false;
        for (int i = 0; i < k; i++) walks = walks || vk[i] == 'W' || vk[i] == 'A' || vk[i] == 'S' || vk[i] == 'D';
        if (walks) move::setTestSim(true), g_kbWalk = t + a[0] + 0.15;  // (as with the pad: the game itself gets nothing of it)
        if (k) {
            testKeys(vk, k, a[0] + 0.06), g_busyUntil = t + a[0];
            for (int i = menu::isOpen() ? 0 : k - 1; i < k; i++) feedKey(vk[i]);  // (the menu, asking for a key, wants to see the held one go down as well)
        }
    } else if (c == "tear") {
        Tear v;
        const auto num = [&](const char* k, float d) {
            const size_t p = line.find(std::string(" ") + k + "=");
            return p == std::string::npos ? d : static_cast<float>(atof(line.c_str() + p + std::strlen(k) + 2));
        };
        v.who = atoi(line.c_str() + 5);
        size_t p = line.find(" w=");
        if (p != std::string::npos) v.w = strtoul(line.c_str() + p + 3, nullptr, 16);
        p = line.find(" parts=");
        if (p != std::string::npos) sscanf_s(line.c_str() + p + 7, "%39s", v.parts, static_cast<unsigned>(sizeof v.parts));
        v.dmg = num("dmg", v.dmg), v.from = num("from", v.from), v.f = num("f", v.f), v.gap = num("gap", v.gap), v.boom = num("boom", v.boom), v.size = num("size", v.size), v.v = num("v", v.v);
        v.n = static_cast<int>(num("n", 3)), v.all = num("all", 0) > 0, v.up = num("up", 0) > 0, v.side = num("side", 0) > 0, v.own = num("own", 1) > 0, v.kill = static_cast<int>(num("kill", 0)), v.head = num("head", 0) > 0;
        if (v.who >= 0 && v.who < 8) g_tear[v.who] = v;
    } else if (c == "rscale" && n >= 4) {  // rscale WHO FROM TO SIZE [tag]: the game's own bone size for a ragdoll; numbers, or with "tag" the bones by name
        const Ped e = g_made[static_cast<int>(a[0]) & 7];
        if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) {
            static const char* const kB[] = {"SKEL_L_Forearm", "SKEL_L_UpperArm", "SKEL_L_Hand", "SKEL_L_Calf", "SKEL_L_Foot", "SKEL_L_Thigh"};
            const Vector3 s = vec(a[3], a[3], a[3]);
            if (line.find("tag") != std::string::npos)
                for (int i = 0; i < 6; i++) ENTITY_SCALE(e, static_cast<int>(joaat(kB[i])), s);
            else if (line.find("index") != std::string::npos)
                for (int i = 0; i < 6; i++) ENTITY_SCALE(e, ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(e, static_cast<int>(joaat(kB[i]))), s);
            else
                for (int i = static_cast<int>(a[1]); i <= static_cast<int>(a[2]); i++) ENTITY_SCALE(e, i, s);
        }
    } else if (c == "tree" && n >= 1) {  // tree WHO: the bones of an arm, a leg and the neck
        const Ped e = g_made[static_cast<int>(a[0]) & 7];
        if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e))
            for (const char* r : {"skel_l_clavicle", "skel_l_thigh", "skel_neck0", "skel_spine5"}) log("tree: ---- %s", r), pose::tree(e, r);
    } else if (c == "trial" && n >= 1) {
        pose::attempt(static_cast<int>(a[0]));
    } else if (c == "strays" && n >= 1) {
        const Ped e = g_made[static_cast<int>(a[0]) & 7];
        if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) pose::strays(e, "skel_l_thigh", "skel_l_calf"), log("strays: ---- arm"), pose::strays(e, "skel_l_upperarm", "skel_l_forearm");
    } else if (c == "kind") {
        int i = 0;
        unsigned long long k = 0;
        if (sscanf_s(line.c_str() + 4, "%d %llx", &i, &k) == 2 && i >= 0 && i < 8) {
            g_kind[i] = k;
        } else for (uint64_t& q : g_kind) q = 0;
    } else if (c == "hunt" && n >= 1) {
        g_huntUntil = t + a[0];
    } else if (c == "chase" && n >= 1) {
        g_chaseUntil = t + a[0], g_chaseStick = n >= 2 ? a[1] : 1.f, g_chase = 0;
    } else if (c == "posewatch" && n >= 1) {
        const Ped e = g_made[static_cast<int>(a[0]) & 7];
        if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) pose::watch(e);
    } else if (c == "posecalls") {
        log("watch: ----"), pose::watched();
    } else if (c == "gaze" && n >= 1) {  // gaze WHO [DISTANCE] [HEIGHT]: down on one of the test people
        const Ped e = g_made[static_cast<int>(a[0]) & 7];
        if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) {
            const Vector3 q = boneOf(e, "SKEL_Spine2");
            cam::photoAt(q.x, q.y, q.z - 0.7f, n >= 4 ? a[3] : 149.f, n >= 2 ? a[1] : 1.2f, n >= 3 ? a[2] : 2.2f, 50.f);
        }
    } else if (c == "clean") {  // everybody but him within 40 m is deleted, the dead too
        std::vector<Entity> all;
        collide::lookAround(t, true);
        collide::nearby(false, all);
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        int gone = 0;
        for (Entity e : all) {
            const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            if (same(e, me()) || !PED::IS_PED_HUMAN(e) || std::hypot(q.x - at.x, q.y - at.y) > 40.f) continue;
            ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
            PED::DELETE_PED(reinterpret_cast<Any>(&e));
            gone++;
        }
        log("clean: %d people deleted", gone);
    } else if (c == "hp" && n >= 2) {  // hp WHO HEALTH
        const Ped e = g_made[static_cast<int>(a[0]) & 7];
        if (e.valid()) {
            ENTITY::SET_ENTITY_MAX_HEALTH(e, static_cast<int>(a[1]));
            ENTITY::SET_ENTITY_HEALTH(e, static_cast<int>(a[1]), Entity{}, FALSE, FALSE);
            if (n >= 3) PED::SET_PED_CAN_RAGDOLL(e, FALSE), g_keep |= 1 << (static_cast<int>(a[0]) & 7);  // (he stays on his feet and gets his health back after each shot)
            else g_keep &= ~(1 << (static_cast<int>(a[0]) & 7));
            log("hp: person %d has %d now", static_cast<int>(a[0]), ENTITY::GET_ENTITY_HEALTH(e));
        }
    } else if (c == "fire" && n >= 2) {  // fire WHO PART [SHOTS] [GAP] [F]: the weapon in his own hand goes off, by the game's own trigger, at that part (as "tear")
        g_fire.who = static_cast<int>(a[0]) & 7, g_fire.part = static_cast<int>(a[1]), g_fire.left = n >= 3 ? static_cast<int>(a[2]) : 1, g_fire.gap = n >= 4 ? a[3] : 0.6, g_fire.f = n >= 5 ? static_cast<float>(a[4]) : 0.5f, g_fire.next = t;
        if (n >= 9) g_fire.x = a[5], g_fire.slot = static_cast<int>(a[6]), g_fire.y = a[7], g_fire.tog = a[8] > 0;
        g_fire.near_ = line.find("near") != std::string::npos;
    } else if (c == "pmem" && n >= 1) {  // pmem WHO NAME: everything the game holds about that person, into SpeedForce\\NAME.pm
        char name[40] = "p";
        unsigned from = 0;
        sscanf_s(line.c_str(), "%*s %*s %39s %x", name, 40, &from);
        pmem(static_cast<int>(a[0]), name, from);
    } else if (c == "comehere") {  // comehere SPEED [1]: the test people come to him; with 1: they walk about
        for (Ped& e : g_made)
            if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) {
                TASK::CLEAR_PED_TASKS(e, TRUE, FALSE);
                if (n >= 2) TASK::TASK_WANDER_STANDARD(e, 10.f, 10);
                else TASK::TASK_GO_TO_ENTITY(e, me(), 20000, 0.3f, n >= 1 ? a[0] : 1.f);
            }
    } else if (c == "flag") {  // flag N 0|1: that switch of the game on the test people
        if (n >= 1)
            for (Ped& e : g_made)
                if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) {
                    if (a[0] < 0) { attack::testBlood(e, "wound", 1, 0); continue; }  // flag -1: a wound for each
                    const int f = static_cast<int>(a[0]), was = PED::GET_PED_CONFIG_FLAG(e, f) != 0;
                    if (n >= 2) PED::SET_PED_CONFIG_FLAG(e, f, a[1] > 0.f); 
                    for (int k = f + 1; n >= 3 && k <= static_cast<int>(a[2]); k++) PED::SET_PED_CONFIG_FLAG(e, k, a[1] > 0.f);  // (flag N 0|1 TO: all of them up to that one)
                    log("flag %d: was %d, is %d", f, was, PED::GET_PED_CONFIG_FLAG(e, f) != 0);
                }
    } else if (c == "calm") {  // calm 0|1: the test people do not react to what happens around them
        for (Ped& e : g_made)
            if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) {
                const int was = PED::_GET_BLOCKING_OF_NON_TEMPORARY_EVENTS(e) != 0;
                PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(e, n >= 1 && a[0] > 0.f);
                log("calm: was %d, is %d", was, PED::_GET_BLOCKING_OF_NON_TEMPORARY_EVENTS(e) != 0);
            }
    } else if (c == "stand") {  // stand [1]: how the test people are; with 1: from here on
        static Vector3 was[8];
        for (int i = 0; i < 8; i++) {
            const Ped e = g_made[i];
            if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) continue;
            const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            if (n >= 1) was[i] = q;
            const Entity hat = PED::_GET_PED_LAST_DROPPED_HAT(e);
            if (n >= 1) continue;
            log("stand: person %d hat %s", i, hat.valid() && ENTITY::DOES_ENTITY_EXIST(hat) ? "LOST" : "-");
            log("stand: person %d moved %.2f m, health %d, dead %d, limp %d, at %.1f %.1f %.1f", i, std::hypot(q.x - was[i].x, q.y - was[i].y), ENTITY::GET_ENTITY_HEALTH(e), ENTITY::IS_ENTITY_DEAD(e) != 0, PED::IS_PED_RAGDOLL(e) != 0, q.x, q.y, q.z);
        }
        if (n < 1) log("stand: gone through so far: %d", phase::walkedThrough());
    } else if (c == "wfree" && n >= 2) {  // wfree FROM TO: the fists nobody holds with these serial numbers go back to the game, by its own clean-up and as its own code does it (game+0x9994F0)
        const uintptr_t g = reinterpret_cast<uintptr_t>(getGameBase()), pool = *reinterpret_cast<const uintptr_t*>(g + 0xABBE940);
        if (!pool) return;
        const uintptr_t from = *reinterpret_cast<const uintptr_t*>(pool);
        uint32_t* const tags = *reinterpret_cast<uint32_t* const*>(pool + 0x28);
        const int size = *reinterpret_cast<const int*>(pool + 8), all = *reinterpret_cast<const int*>(pool + 0xC);
        int gone = 0;
        for (int i = 0; i < all; i++) {
            const uintptr_t w = from + static_cast<uintptr_t>(i) * size;
            const uint32_t ser = *reinterpret_cast<const uint32_t*>(w + 0x744) & 0xFFFFFF;
            if (*reinterpret_cast<const uint32_t*>(w + 0x10) != 0x5595784Fu || *reinterpret_cast<const uintptr_t*>(w + 0x340) || *reinterpret_cast<const uintptr_t*>(w + 0x18) || ser < a[0] || ser > a[1]) continue;
            if ((tags[i] & 0x1FFFF) != 0x1FFFFu) continue;  // (a free place)
            reinterpret_cast<void (*)(uintptr_t)>(g + 0xE0CDC0)(w);
            const uint32_t t0 = (tags[i] & 0xFFFE0000u) | static_cast<uint32_t>(i), tag = (t0 < 0xFFFE0000u ? t0 + 0x20000u : static_cast<uint32_t>(i) | 0x20000u) & 0xFFFE0000u;
            InterlockedDecrement(reinterpret_cast<volatile LONG*>(pool + 0x10));
            volatile LONG64* const head = reinterpret_cast<volatile LONG64*>(pool + 0x20);
            for (;;) {
                const uint64_t h = static_cast<uint64_t>(*head);
                tags[i] = static_cast<uint32_t>(h & 0x1FFFF) | tag;
                if (InterlockedCompareExchange64(head, static_cast<LONG64>(((h & 0xFFFFFFFF00000000ull) | static_cast<uint32_t>(i)) + 0x100000000ull), static_cast<LONG64>(h)) == static_cast<LONG64>(h)) break;
            }
            if (*reinterpret_cast<const uintptr_t*>(pool + 0x18)) reinterpret_cast<void (*)(uintptr_t, uintptr_t)>(g + 0x189080)(pool, w);
            gone++;
        }
        log("wfree: %d gone, %d taken now", gone, *reinterpret_cast<const int*>(pool + 0x10));
    } else if (c == "fine") {  // fine N: person N of the watched, every tick (without a number: no more)
        g_watchFine = n >= 1 ? static_cast<int>(a[0]) : -1;
    } else if (c == "wpool") {  // wpool: the game's own places for weapons (450; when all are taken no bullet of anybody hurts any more): how many, of which kind, how many without a thing in the world
        const uintptr_t pool = *reinterpret_cast<const uintptr_t*>(reinterpret_cast<uintptr_t>(getGameBase()) + 0xABBE940);
        if (!pool) return;
        const uintptr_t from = *reinterpret_cast<const uintptr_t*>(pool), tags = *reinterpret_cast<const uintptr_t*>(pool + 0x28);
        const int size = *reinterpret_cast<const int*>(pool + 8), all = *reinterpret_cast<const int*>(pool + 0xC), used = *reinterpret_cast<const int*>(pool + 0x10);
        std::map<uint32_t, std::pair<int, int>> kinds;
        int bare = 0, seen = 0;
        for (int i = 0; i < all; i++) {
            const uintptr_t w = from + static_cast<uintptr_t>(i) * size;
            if ((reinterpret_cast<const uint32_t*>(tags)[i] & 0x1FFFF) != 0x1FFFFu) continue;  // free
            const uint32_t h = *reinterpret_cast<const uint32_t*>(w + 0x10);
            const bool thing = *reinterpret_cast<const uintptr_t*>(w + 0x340) != 0;
            auto& k = kinds[h];
            k.first++, seen++;
            if (!thing) k.second++, bare++;
        }
        std::vector<std::pair<int, uint32_t>> v;
        for (const auto& k : kinds) v.push_back({k.second.first, k.first});
        std::sort(v.rbegin(), v.rend());
        std::string o;
        char b[64];
        for (size_t i = 0; i < v.size() && i < 9; i++) sprintf_s(b, " %08x %d (%d bare)", v[i].second, v[i].first, kinds[v[i].second].second), o += b;
        if (n >= 1) {  // wpool 1: the serial numbers of the fists nobody holds, in order
            std::vector<uint32_t> ser;
            for (int i = 0; i < all; i++) {
                const uintptr_t w = from + static_cast<uintptr_t>(i) * size;
                if ((reinterpret_cast<const uint32_t*>(tags)[i] & 0x1FFFF) == 0x1FFFFu && *reinterpret_cast<const uint32_t*>(w + 0x10) == 0x5595784Fu && !*reinterpret_cast<const uintptr_t*>(w + 0x340)) ser.push_back(*reinterpret_cast<const uint32_t*>(w + 0x744) & 0xFFFFFF);
            }
            std::sort(ser.begin(), ser.end());
            std::string q;
            for (size_t i = 0; i < ser.size(); i++) {
                sprintf_s(b, " %u", ser[i]), q += b;
                if (i % 40 == 39 || i + 1 == ser.size()) log("wpool serials:%s", q.c_str()), q.clear();
            }
        }
        log("wpool: %d of %d taken, %d without a thing;%s; tag0 %x", used, all, bare, o.c_str(), *reinterpret_cast<const uint32_t*>(tags));
    } else if (c == "goredump") {
        gore::dump();
    } else if (c == "lean") {  // lean 0|1
        attack::testLean(n < 1 || a[0] > 0);
    } else if (c == "gore") {  // gore WHO MASKHEX [HASHHEX] [MODE]: the game's own cuts; without a mask only which ones there are
        unsigned long long m = 0; unsigned h = 0xE4DF46D5; int who = 0, mode = 0;
        const int got = sscanf_s(line.c_str(), "%*s %d %llx %x %d", &who, &m, &h, &mode);
        const Ped& e = g_made[who & 7];
        if (got < 2) log("gore: person %d (dead %d) can be cut at %06x with %08x", who, e.valid() ? ENTITY::IS_ENTITY_DEAD(e) : -1, gore::can(e, h), h);  // (which ones it takes: only by cutting)
        if (got >= 2 && m) gore::cut(e, m, h, mode);
    } else if (c == "bloodtest" && n >= 2) {  // bloodtest WHO KIND [A B C D] [name=...]: the game's own blood, one way after the other
        const Ped& e = g_made[static_cast<int>(a[0]) & 7];
        if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) {
            const Vector3 q = boneOf(e, "SKEL_Spine3");
            float dx, dy, gz = q.z - 1.3f;
            headingDir(ENTITY::GET_ENTITY_HEADING(e) / 0.0174532925f, dx, dy);
            collide::ground(q.x, q.y, q.z, q.z - 2.5f, 1e9f, 0, me(), gz);
            char name[48] = "";
            const size_t at = line.find("name=");
            if (at != std::string::npos) sscanf_s(line.c_str() + at + 5, "%47s", name, 48);
            const float A = n >= 3 ? a[2] : 1, B = n >= 4 ? a[3] : 1, C = n >= 5 ? a[4] : 1, D = n >= 6 ? a[5] : 1;
            int got = -1;
            switch (static_cast<int>(a[1])) {
                case 1: MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(vec(q.x + dx * 0.5f + dy * B * 0.01f, q.y + dy * 0.5f - dx * B * 0.01f, q.z + C * 0.01f), vec(q.x - dx * 0.5f + dy * B * 0.01f, q.y - dy * 0.5f - dx * B * 0.01f, q.z + C * 0.01f), static_cast<int>(A), TRUE, name[0] ? strtoul(name, nullptr, 16) : 0x362C337Eu, me(), FALSE, 300.f, TRUE); break;
                case 2: GRAPHICS::USE_PARTICLE_FX_ASSET(static_cast<int>(0xC27BFEA1u)); got = vh::invoke<int>(0xAEF262DAD70A4BA1ull, static_cast<int>(joaat(name)), vec(q.x + dx * 0.15f, q.y + dy * 0.15f, q.z), vec(B * 0.0174533f, C * 0.0174533f, D * 0.0174533f), A, FALSE, FALSE, FALSE, FALSE, 0); break;
                case 3: PED::_SET_PED_ACTIVATE_WOUND_EFFECT(e, static_cast<int>(A), static_cast<int>(B), vec(0, 0.1f, 0), vec(C, D, 0), 1.f); break;
                case 4: GRAPHICS::_ADD_BLOOD_POOL(vec(q.x, q.y, gz), A > 0); break;
                case 5: GRAPHICS::_ADD_BLOOD_POOLS_FOR_PED_WITH_PARAMS(e, A, B, C, static_cast<int>(D)); break;
                case 6: GRAPHICS::_ADD_BLOOD_POOL_2(vec(q.x, q.y, gz), A, B, C, TRUE, D, TRUE); break;
                case 7: PED::APPLY_PED_DAMAGE_PACK(e, joaat(name), A, B); break;
                case 8: vh::invoke<void>(0x4D5D9DF525455468ull, e, static_cast<int>(A), static_cast<float>(B), static_cast<float>(C), name[0] ? joaat(name) : 0u); break;
                case 9: vh::invoke<void>(0x4D5D9DF525455468ull, e, static_cast<int>(A), static_cast<float>(B), static_cast<float>(C), name); break;
            }
            log("bloodtest: way %d (%.2f %.2f %.2f %.2f %s) at %.2f %.2f %.2f, ground %.2f -> %d, health %d", static_cast<int>(a[1]), A, B, C, D, name, q.x, q.y, q.z, gz, got, ENTITY::GET_ENTITY_HEALTH(e));
        }
    } else if (c == "onlyone" && n >= 1) {  // onlyone I [DIST]: of the eight only person I stays, straight ahead of him
        const int who = static_cast<int>(a[0]) & 7;
        for (int i = 0; i < 8; i++) {
            if (i == who || !g_made[i].valid() || !ENTITY::DOES_ENTITY_EXIST(g_made[i])) continue;
            Entity ref = g_made[i];
            ENTITY::SET_ENTITY_AS_MISSION_ENTITY(ref, TRUE, TRUE);
            PED::DELETE_PED(reinterpret_cast<Any>(&ref));
            g_made[i] = Ped{};
        }
        std::swap(g_made[0], g_made[who]);
        if (g_made[0].valid() && ENTITY::DOES_ENTITY_EXIST(g_made[0])) {
            const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
            const float w = camYaw() * 0.01745329f, dist = n >= 2 ? a[1] : 5.f;
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(g_made[0], vec(at.x - std::sin(w) * dist, at.y + std::cos(w) * dist, at.z + 0.1f), FALSE, FALSE, FALSE, 0.f);
            ENTITY::SET_ENTITY_HEADING(g_made[0], w + 3.14159f);
        }
    } else if (c == "twin") {  // twin 1|0
        if (n >= 1 && a[0] > 0) pose::watch(g_made[0]);
        pose::twins(g_made[0], n >= 1 && a[0] > 0);
    } else if (c == "sack" && n >= 1) {  // how fast he is pushed off when the hand comes out
        attack::drop(a[0]);
    } else if (c == "waist" && n >= 1) {
        attack::waist(a[0] > 0, n >= 2 ? a[1] : 0.35f);
    } else if (c == "objects") {  // which objects of the game belong to each test person (a file each)
        for (int i = 0; i < 8; i++) if (n >= 1) clothlab::write(g_made[i], i); else pose::garb(g_made[i], i);
    } else if (c == "limbs") {
        for (int i = 0; i < 8; i++) limbsOf(i);
    } else if (c == "phase") {  // as a press of R1
        askPhase();
    } else if (c == "findgates") {  // findgates [RADIUS] [1]: gates, garage doors, barriers the game has loaded about him; 1: every door as well
        phase::search(n >= 1 ? a[0] : 150.f, n >= 2 && a[1] > 0);
    } else if (c == "cardoors") {  // cardoors [RADIUS]: the doors of the vehicles about him
        phase::cars::list(n >= 1 ? a[0] : 12.f);
    } else if (c == "cardoor" && n >= 1) {  // cardoor N [0]: every vehicle within 12 m opens (or shuts) its door N; -1 all of them
        std::vector<Entity> l;
        collide::nearby(true, l);
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        for (const Entity& e : l) {
            const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            if (std::hypot(q.x - at.x, q.y - at.y) > 12.f) continue;
            for (int i = 0; i < 6; i++)
                if (a[0] < 0 || static_cast<int>(a[0]) == i) n >= 2 && a[1] == 0 ? VEHICLE::SET_VEHICLE_DOOR_SHUT(e, i, FALSE) : VEHICLE::SET_VEHICLE_DOOR_OPEN(e, i, FALSE, FALSE);
        }
    } else if (c == "clearcars") {  // clearcars [RADIUS]: the empty vehicles a test left standing about him (a reload forgets which ones were made)
        std::vector<Entity> l;
        collide::nearby(true, l);
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        int gone = 0;
        for (Entity e : l) {
            const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            if (std::hypot(q.x - at.x, q.y - at.y) > (n >= 1 ? a[0] : 20.f) || !ENTITY::IS_ENTITY_A_MISSION_ENTITY(e) || !VEHICLE::IS_VEHICLE_SEAT_FREE(e, -1)) continue;
            ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
            ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&e));
            gone++;
        }
        log("test: %d vehicles taken away", gone);
    } else if (c == "shut") {
        phase::shut();
    } else if (c == "ahead") {  // ahead [reach]: what is right before him, from the feet to the head
        phase::ahead(n >= 1 ? static_cast<float>(a[0]) : 1.2f);
    } else if (c == "doors") {  // doors [radius]: what stands around him, and what of it is a door
        phase::info(n >= 1 ? static_cast<float>(a[0]) : 8.f);
    } else if ((c == "dummy" || c == "row") && n >= 1) {  // row N GAP [FIRST]: N people one behind the other, straight ahead of him  // dummy N [DISTANCE] [TURN]: N people stand in an arc in front of him; dummy 0: gone again
        Ped (&made)[8] = g_made;
        for (int i = 0; i < 8; i++) g_w[i] = Watched{}, g_vol[i] = Volley{};
        const uint64_t key = 0x4e3afe31326ef34full;  // a_m_y_aa_touristglam_casual_heavy_mid_00
        for (Ped& p : made)
            if (p.valid() && ENTITY::DOES_ENTITY_EXIST(p)) {
                ENTITY::SET_ENTITY_AS_MISSION_ENTITY(p, TRUE, TRUE);
                Entity ref = p;
                PED::DELETE_PED(reinterpret_cast<Any>(&ref));
            }
        const int want = std::min(8, static_cast<int>(a[0]));
        const float dist = n >= 2 ? a[1] : 6.f, h = (n >= 4 ? camYaw() * 0.01745329f : ENTITY::GET_ENTITY_HEADING(me())) + (n >= 3 ? a[2] * 0.01745329f : 0.f);  // (the fourth: ahead of the camera)
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        int got = 0;
        for (int i = 0; i < want; i++) {
            const float w = h + (i - (want - 1) * 0.5f) * 0.32f;
            Ped p{};
            made[i] = Ped{};
            const bool row = c == "row";
            const float w0 = ENTITY::GET_ENTITY_HEADING(me()), far_ = (n >= 3 ? a[2] : 3.f) + i * (n >= 2 ? a[1] : 1.4f);
            const float px = row ? at.x - std::sin(w0) * far_ : at.x - std::sin(w) * dist, py = row ? at.y + std::cos(w0) * far_ : at.y + std::cos(w) * dist;
            float gz = at.z - 1.f;
            if (!collide::ground(px, py, at.z + 1.5f, at.z - 6.f, 1e9f, 0, me(), gz)) gz = at.z - 1.f;
            if (!make::ped(g_kind[i] ? g_kind[i] : key, vec(px, py, gz + 0.02f), (row ? w0 + (i & 1 ? 1.2f : -1.2f) : w) + 3.14159f, &p) || !p.valid()) continue;
            ENTITY::SET_ENTITY_VISIBLE(p, TRUE);
            PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(p, TRUE);  // they stay where they are
            TASK::TASK_STAND_STILL(p, -1);
            made[i] = p, got++;
        }
        log("test: %d of %d people made", got, want);
    } else if (c == "watch") {  // watch SECS: all of "dummy"'s people, while the next commands run
        g_watchT0 = t, g_watchUntil = t + (n >= 1 ? a[0] : 10.0);
    } else if (c == "shoot" && n >= 1) {  // shoot I [SHOTS] [GAP] [PART]: the mod's shot at the I-th of them; part 0 chest, 1 head, 2 leg, 3 arm
        Volley& v = g_vol[static_cast<int>(a[0]) & 7];
        v.who = static_cast<int>(a[0]) & 7, v.left = n >= 2 ? static_cast<int>(a[1]) : 1, v.gap = n >= 3 ? a[2] : 0.2, v.part = n >= 4 ? static_cast<int>(a[3]) : 0, v.next = t;
    } else if (c == "fight" && n >= 1) {  // fight WHO: he goes for this one with what he has in his hand, by the game's own task; fight -1: enough
        const Ped e = a[0] >= 0 ? g_made[static_cast<int>(a[0]) & 7] : Ped{};
        uint32_t w = 0;
        if (n >= 2 && sscanf_s(line.c_str(), "%*s %*s %*s %x", &w) == 1) {  // fight A B HEX: number A goes for number B with that weapon alone
            const Ped v = g_made[static_cast<int>(a[1]) & 7];
            if (e.valid() && v.valid()) {
                make::weapon(e, w);
                WEAPON::SET_CURRENT_PED_WEAPON(e, w, TRUE, 0, FALSE, FALSE, 0);
                PED::SET_PED_COMBAT_ATTRIBUTES(e, 46, TRUE), PED::SET_PED_COMBAT_ATTRIBUTES(e, 5, TRUE);
                TASK::TASK_COMBAT_PED(e, v, 0, 16, 0, 0);
            }
        } else if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) TASK::TASK_COMBAT_PED(me(), e, 0, 16, 0, 0);
        else TASK::CLEAR_PED_TASKS(me(), TRUE, FALSE);
    } else if (c == "people") {
        collide::people(n >= 1 ? a[0] : 40.f);
    } else if (c == "count") {
        collide::count(n >= 1);
    } else if (c == "trig" && n >= 3) {  // trig L R SECONDS: the triggers held
        g_trL = a[0], g_trR = a[1], g_trUntil = t + a[2];
    } else if (c == "stride") {  // stride PHASE KMH [BRAKE] [AIR]: he stands still in this moment of the run; alone: off
        gait::testStride(n >= 1 ? a[0] : -1.f, n >= 2 ? a[1] : 200.f, n >= 3 ? a[2] : 0.f, n >= 4 ? a[3] : 0.f);
    } else if (c == "boost") {  // boost 0|1: the menu's R2 boost
        cfg.boostOn = n >= 1 && a[0] > 0;
    } else if (c == "atkhold" && n >= 2) {  // atkhold SECS AT AT ...: the next attack stands still at these moments, for a picture each
        attack::testHold(a + 1, n - 1, a[0]);
    } else if (c == "loose") {  // loose 1: at a held moment of an attack, the bones that lie away from the other one
        attack::testLoose(n < 1 || a[0] > 0, n >= 1 && a[0] > 1);
    } else if (c == "attack" && n >= 1) {  // attack 0..3: punch, vibrating hand, combo, throw
        if (a[0] >= 0 && a[0] < attack::kKinds) attack::start(static_cast<attack::Kind>(static_cast<int>(a[0])), t);
    } else if (c == "rstick" && n >= 3) {  // the right stick held that way for S seconds
        g_rsX = a[0], g_rsY = a[1], g_rsUntil = t + a[2];
    } else if (c == "street" && n >= 1) {  // street KIND [RADIUS] [1]: goes for the nearest real person of the street with that attack (1: only an armed one)
        fist::Target g;
        if (fist::nearest(n >= 2 ? a[1] : 25.f, n >= 3 && a[2] > 0, g)) {
            log("test: street: %.1f m away, holds %08x", g.dist, fist::armOf(g.e));
            attack::start(static_cast<attack::Kind>(static_cast<int>(a[0])), t);
        } else log("test: street: nobody within reach");
    } else if (c == "cands") {
        fist::candidates();
    } else if (c == "fist") {  // fist [0|1]: the lightning fist off / on; alone: what it is locked on
        if (n >= 1) fist::select(a[0] > 0, "a test");
        fist::Target g;
        const bool have = fist::target(g);
        log("fist: selected %d, active %d, wheel %d on the fist %d, target %d%s %.1f m at %.1f %.1f %.1f", fist::selected(), fist::active(), fist::wheelOpen(), fist::wheelOnFist(), have,
            have ? (g.car ? " a vehicle" : " a person") : "", g.dist, g.at.x, g.at.y, g.at.z);
    } else if (c == "stick" && n >= 3) {
        stickReport();
        move::setTestHeading(false, 0);
        move::setTestSim(true);
        g_stickX = a[0], g_stickY = a[1], g_stickSecs = a[2], g_stickNoise = n >= 4 ? a[3] : 0.f;
        g_stickN = 0, g_stickUntil = t + a[2], g_busyUntil = t + a[2];
    } else if (c == "photo") {  // photo ANGLE DISTANCE [HEIGHT] [FOV] [AHEAD] [UP]: a camera round him (0 in front, 90 his left, 180 behind); alone: off
        cam::photo(a[0], n >= 2 ? a[1] : 0.f, a[2], n >= 4 ? a[3] : 50.f, n >= 5 ? a[4] : 0.f, n >= 6 ? a[5] : 0.f);
    } else if (c == "photowho" && n >= 3) {  // photowho I ANGLE DISTANCE [HEIGHT] [FOV]: the same round the chest of person I, wherever he has got to
        const Ped& e = g_made[static_cast<int>(a[0]) & 7];
        if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) {
            const Vector3 q = boneOf(e, "SKEL_Spine3");
            cam::photoAt(q.x, q.y, q.z, static_cast<float>(a[1]), static_cast<float>(a[2]), n >= 4 ? static_cast<float>(a[3]) : 0.3f, n >= 5 ? static_cast<float>(a[4]) : 50.f);
        }
    } else if (c == "photoat" && n >= 5) {  // photoat X Y Z ANGLE DISTANCE [HEIGHT] [FOV]: the same round a place, the angle by the compass
        cam::photoAt(static_cast<float>(a[0]), static_cast<float>(a[1]), static_cast<float>(a[2]), static_cast<float>(a[3]), static_cast<float>(a[4]), static_cast<float>(a[5]), n >= 7 ? static_cast<float>(a[6]) : 50.f);
    } else if (c == "freeze" && n >= 1) {  // the whole game (almost) stands still for so many seconds, for a picture
        g_freezeUntil = t + a[0];
        MISC::SET_TIME_SCALE(0.003f);
    } else if (c == "hour") {
        log("test hour: %02d:%02d in the game", CLOCK::GET_CLOCK_HOURS(), CLOCK::GET_CLOCK_MINUTES());
    } else if (c == "god" && n >= 1) {  // god 1/0: the guards of the military base shoot him within seconds (tests only)
        g_mortal = a[0] < 0;  // god -1: he can be hurt whatever another mod says
        ENTITY::SET_ENTITY_INVINCIBLE(me(), a[0] > 0 ? TRUE : FALSE);
    } else if (c == "roam" && n >= 1) {  // roam SECONDS [LEVEL]: runs about by itself: new headings, jumps, levels, into walls too
        g_roamUntil = g_runUntil = g_busyUntil = t + a[0];
        g_roamLevel = n >= 2 ? static_cast<int>(a[1]) : 0;
        g_roamNext = 0;
        g_roamHome = g_roamAt = ENTITY::GET_ENTITY_COORDS(me(), FALSE), g_roamStill = t;
        g_throttle = 1, g_steer = 0, g_soft = g_hard = false;
        move::setTestSim(true);
    } else if (c == "barradd" && n >= 5) {  // barradd X Y Z NX NY
        collide::Barrier b;
        b.on = vec(a[0], a[1], a[2]), b.n = vec(a[3], a[4], 0), b.kind = "given";
        g_barrs.push_back(b);
    } else if (c == "vanish" && n >= 1) {  // vanish N: the N people nearest to him are deleted
        int gone = 0;
        V.until = 0, V.shots = 0;
        for (int i = 0; i < static_cast<int>(a[0]); i++) {
            Entity e{};
            if (!collide::nearestPerson(80.f, e)) break;
            ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
            PED::DELETE_PED(reinterpret_cast<Any>(&e));
            gone++;
        }
        log("vanish: %d people deleted", gone);
    } else if (c == "vanish") {  // the last victim is deleted, as the game does it with people far away
        if (!V.e.valid() || !ENTITY::DOES_ENTITY_EXIST(V.e)) return log("vanish: he is gone already");
        Entity ref = V.e;
        V.until = 0, V.shots = 0;
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(ref, TRUE, TRUE);
        PED::DELETE_PED(reinterpret_cast<Any>(&ref));
        log("vanish: deleted, still there: %d", ENTITY::DOES_ENTITY_EXIST(V.e) ? 1 : 0);
    } else if (c == "victim") {  // victim SHOTS GAP [HEAD] [WATCH]: shoots at the nearest person like the mod's own shots, and watches his body
        V = Victim{};
        if (!collide::nearestPerson(60.f, V.e)) return log("victim: nobody near");
        V.shots = n >= 1 ? static_cast<int>(a[0]) : 1, V.gap = n >= 2 ? a[1] : 0.5, V.head = n < 3 || a[2] > 0;
        V.until = t + (n >= 4 ? a[3] : 6.0), V.t0 = t, V.nextShot = t + 0.3;
        V.own = n >= 5 && a[4] == 1, V.his = n >= 5 && a[4] == 2;  // the fifth: 1 = with his own gun, 2 = the mod's shot on his clock
        log("victim: his clock is %.1f s ahead of the world's", pclock::ahead() / 1000.0);
        if (n >= 5 && a[4] == 3) {  // 3: he is tripped up instead, lies for GAP seconds of the world's time and gets up again
            V.hp = ENTITY::GET_ENTITY_HEALTH(V.e), V.downFor = static_cast<float>(V.gap);
            PED::SET_PED_CAN_RAGDOLL(V.e, TRUE);
            TASK::TASK_KNOCKED_OUT(V.e, 0, FALSE);
            ENTITY::SET_ENTITY_HEALTH(V.e, V.hp, Entity{}, FALSE, FALSE);
            V.shots = 0;
        }
        V.bHead = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(V.e, static_cast<int>(joaat("SKEL_Head")));
        V.bHip = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(V.e, static_cast<int>(joaat("SKEL_Pelvis")));
        g_busyUntil = n >= 6 && a[5] > 0 ? t : V.until;  // the sixth: 1 = the next commands run meanwhile (pictures)
        const Vector3 q = ENTITY::GET_ENTITY_COORDS(V.e, FALSE);
        log("victim: a person at %.1f %.1f %.1f, health %d, bones %d %d", q.x, q.y, q.z, ENTITY::GET_ENTITY_HEALTH(V.e), V.bHead, V.bHip);
    } else if (c == "barrlog") {  // barrlog 1: note every new crash barrier he comes by; barrlog 0: list them
        g_barrLog = n >= 1 && a[0] > 0;
        if (!g_barrLog)
            for (size_t i = 0; i < g_barrs.size(); i++) {
                const collide::Barrier& b = g_barrs[i];
                log("barrier %d: %s %016llx, top %.2f m, at %.1f %.1f %.1f, normal %.2f %.2f", static_cast<int>(i), b.kind, b.model, b.top, b.on.x, b.on.y, b.on.z, b.n.x, b.n.y);
            }
    } else if (c == "barr" && n >= 3) {  // barr I KMH ANGLE [SIDE]: a flying start at the I-th of them, at that angle to it
        if (static_cast<size_t>(a[0]) >= g_barrs.size()) return;
        const collide::Barrier& b = g_barrs[static_cast<size_t>(a[0])];
        const float v = static_cast<float>(a[1]) / 3.6f, ang = static_cast<float>(a[2]) * kDeg, s = n >= 4 && a[3] < 0 ? -1.f : 1.f;
        const float tx = -b.n.y * s, ty = b.n.x * s, dx = tx * std::cos(ang) - b.n.x * std::sin(ang), dy = ty * std::cos(ang) - b.n.y * std::sin(ang);
        float way = clampf(v * 0.30f, 5.f, 45.f);
        way = std::min(way, 9.f / std::max(0.05f, std::sin(ang)));
        Vector3 from{};
        for (int i = 0; i < 9; i++, way *= 0.8f) {
            from = vec(b.on.x - dx * way, b.on.y - dy * way, b.on.z);
            float g = 0;
            const Vector3 near1 = vec(b.on.x - dx * 1.2f / std::max(0.2f, std::sin(ang)), b.on.y - dy * 1.2f / std::max(0.2f, std::sin(ang)), b.on.z + 0.9f);
            if (!collide::ground(from.x, from.y, b.on.z + 3.f, b.on.z - 3.f, 1e9f, 0, me(), g)) continue;
            from.z = g;
            if (collide::clearWay(vec(from.x, from.y, g + 0.9f), near1)) break;
        }
        const float h = std::atan2(-dx, dy) / kDeg;
        move::haltForTeleport();
        collide::expectJump();
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me(), vec(from.x, from.y, from.z + 1.0f), FALSE, FALSE, FALSE, 0.f);
        ENTITY::SET_ENTITY_HEADING(me(), h * kDeg);
        g_barrGo = t + (n >= 5 ? a[4] : 0.45), g_barrV = v, g_barrH = h, g_barrOn = static_cast<int>(a[0]), g_barrMin = 99, g_barrPace = 0;
        g_busyUntil = t + 1.45;
        log("barr %d: %.0f km/h, %.0f deg, from %.1f %.1f %.1f, %.0f m before it", static_cast<int>(a[0]), a[1], a[2], from.x, from.y, from.z, way);
    } else if (c == "rails") {
        collide::rails(n >= 1 ? a[0] : 15.f);
    } else if (c == "around") {
        collide::around(n >= 1 ? a[0] : 12.f);
    } else if (c == "profile") {  // profile X1 Y1 Z1 X2 Y2 Z2 [STEP]: the ground along that line
        float v[7] = {0, 0, 0, 0, 0, 0, 1};
        if (sscanf_s(line.c_str(), "%*s %f %f %f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]) >= 6)
            collide::profile(vec(v[0], v[1], v[2]), vec(v[3], v[4], v[5]), std::max(0.1f, v[6]));
    } else if (c == "scan") {
        scan();
    } else if (c == "ini") {
        loadConfig();
        fx::applyConfig();
    } else if (c == "reload") {
        requestPluginReload();
    } else if (c == "perf") {  // ViceHook's own timings of all plugins, in ViceHook.log every 10 s
        setPerfLog(n >= 1 && a[0] > 0 ? TRUE : FALSE);
    } else if (c == "hitch" && n >= 2) {
        move::testHitch(a[0], static_cast<int>(a[1]));
    } else if (c == "hold") {  // keeps the game script we run in busy: ViceHook then picks the script to run us in anew
        const int ms = n >= 1 ? static_cast<int>(a[0] * 1000) : 3500;
        const int f0 = MISC::GET_FRAME_COUNT();
        log("test hold: holding our tick for %d ms (frame %d)", ms, f0);
        Sleep(static_cast<DWORD>(ms));
        log("test hold: done, the game went on by %d frames meanwhile", MISC::GET_FRAME_COUNT() - f0);
    } else if (c == "park") {
        int v = 0;
        sscanf_s(line.c_str(), "%*s %*s %d", &v);
        swap::testPark(word, v > 0);
    } else if (c == "waves") {
        move::testWaves(n < 1 || a[0] != 0);
    } else if (c.rfind("wall", 0) == 0) {
        wall::command(c.c_str(), a, n, line.c_str());
    } else if (c == "car") {
        move::testCarrier(word);
    } else if (c == "carrier") {
        move::setCarrierMode(n >= 1 && a[0] > 0);
        log("test carrier mode: %d", move::carrierMode());
    } else if (c == "state") {
        app::logGameState("asked");
    } else if (c == "autosave") {
        // The game's own free-roam autosave, called as its script calls it (ViceHook does the same for a held one).
        if (swap::isFlash()) log("test autosave: not as Flash");
        else {
            vh::invoke<int>(0xC558FB942845F764ull);
            log("test autosave: asked the game for its autosave; running %d", autosaveRunning());
        }
    } else if (c.rfind("menu", 0) == 0) {  // the settings menu, worked from here
        if (!menu::testCommand(c, word, a, n)) log("test: menu: unknown, or the menu is closed");
        g_busyUntil = t + 0.12;
    } else if (c == "note") {
    } else {
        log("test: unknown command");
    }
}
}  // namespace

#include "ctlnames.inc"
void ctlTick(double t) {
    constexpr int N = static_cast<int>(sizeof(kCtlNames) / sizeof(kCtlNames[0]));
    static float was[N];
    static int state = 0;
    if (t > g_ctlUntil) return void(state = 0);
    std::string line, have;
    for (int i = 0; i < N; i++) {
        float v = 0;
        const bool ok = gamemem::control(joaat(kCtlNames[i]), v);
        if (!state) {
            was[i] = v;
            if (ok) have += std::string(" ") + (kCtlNames[i] + 6);
            continue;
        }
        if (ok && std::fabs(v - was[i]) > 0.45f) {
            char b[96];
            snprintf(b, sizeof(b), " %s=%.1f", kCtlNames[i] + 6, v);
            line += b, was[i] = v;
        }
    }
    if (!state) {
        state = 1;
        for (size_t k = 0; k < have.size(); k += 900) log("ctl have:%s", have.substr(k, 900).c_str());
    } else for (size_t k = 0; k < line.size(); k += 900) log("ctl:%s", line.substr(k, 900).c_str());
}
void dsTick(double t) {  // before the pad is read
    ctlTick(t);
    tearTick(t);
    chaseTick(t);
    if (g_kbWalk > 0 && t > g_kbWalk) g_kbWalk = 0, move::setTestSim(false);
    if (g_dsUntil <= 0) return;
    if (g_dsTo < 900.f) {
        const float off = (g_dsTo - camYaw()) * 0.01745329f;
        g_ds[1] = static_cast<unsigned char>(clampf(128.f - std::sin(off) * 127.f, 0.f, 255.f)), g_ds[2] = static_cast<unsigned char>(clampf(128.f - std::cos(off) * 127.f, 0.f, 255.f));
    }
    if (t >= g_dsUntil + 0.05) {  // (the next step may follow at once)
        g_dsUntil = 0;
        dsHold("");
        move::setTestSim(false);
    }
    hidpad::feed(g_ds, 64);
}
void padInto(VhPad& pad) {
    if (g_dsUntil <= 0) return;
    pad = VhPad{};
    const auto ax = [](unsigned char c) { return static_cast<SHORT>(clampf((c - 128) / 127.f, -1.f, 1.f) * 32767.f); };
    pad.thumbLX = ax(g_ds[1]), pad.thumbLY = static_cast<SHORT>(-ax(g_ds[2])), pad.thumbRX = ax(g_ds[3]), pad.thumbRY = static_cast<SHORT>(-ax(g_ds[4]));
    pad.leftTrigger = g_ds[8], pad.rightTrigger = g_ds[9];
    static const WORD hats[9] = {1, 1 | 8, 8, 2 | 8, 2, 2 | 4, 4, 1 | 4, 0};
    WORD b = hats[std::min(8, g_ds[5] & 15)];
    if (g_ds[5] & 0x10) b |= 0x4000;
    if (g_ds[5] & 0x20) b |= 0x1000;
    if (g_ds[5] & 0x40) b |= 0x2000;
    if (g_ds[5] & 0x80) b |= 0x8000;
    if (g_ds[6] & 0x01) b |= 0x0100;
    if (g_ds[6] & 0x02) b |= 0x0200;
    if (g_ds[6] & 0x40) b |= 0x0040;
    if (g_ds[6] & 0x80) b |= 0x0080;
    pad.buttons = b;
}
WORD padHeld() {
    if (!g_padTimes) return 0;
    const double in = now() - g_padFrom, one = g_padOn + g_padGap;
    const int i = static_cast<int>(in / one);
    if (i >= g_padTimes) return g_padTimes = 0, WORD(0);
    return in - i * one < g_padOn ? g_padMask : WORD(0);
}
bool recent() { return cfg.test && now() - g_lastCmd < 120.0; }

// "stick LX LY SECONDS [NOISE]": the left stick held like this, with a thumb's tremor of NOISE; at the end the log says how far
// the run turned and how much it wavered
void stickReport() {
    if (g_stickN < 2) return;
    log("stick test: %.2f %.2f noise %.2f for %.1f s at %.0f km/h: turned %.1f deg (%.1f deg/s), wandered %.1f deg", g_stickX, g_stickY, g_stickNoise, g_stickSecs, move::speed() * 3.6f, g_stickSum,
        g_stickSum / g_stickSecs, g_stickAbs - std::fabs(g_stickSum));
}
void triggers(float& l2, float& r2) {
    if (now() < g_trUntil) l2 = g_trL, r2 = g_trR;
}
void rightStick(float& x, float& y, bool& have) {
    if (now() < g_rsUntil) x = g_rsX, y = g_rsY, have = true;
    else if (g_rsUntil > 0 && now() < g_rsUntil + 0.3) x = y = 0, have = true;
}
bool stick(float& lx, float& ly) {
    const double t = now();
    if (g_stickUntil == 0) return false;
    const float run = move::runHeading();
    if (g_stickN == 0) g_stickRun = run, g_stickSum = g_stickAbs = 0;
    else {
        const float d = wrap180(run - g_stickRun);
        g_stickSum += d, g_stickAbs += std::fabs(d), g_stickRun = run;
    }
    g_stickN++;
    if (t >= g_stickUntil) {
        stickReport();
        g_stickUntil = 0, g_stickN = 0;
        if (g_queue.empty() || g_queue.front().rfind("stick", 0) != 0) move::setTestSim(false);
        return false;
    }
    lx = g_stickX + (rnd() * 2.f - 1.f) * g_stickNoise, ly = g_stickY + (rnd() * 2.f - 1.f) * g_stickNoise;
    return true;
}
bool input(move::Input& in) {
    const double t = now();
    if (g_barrOn >= 0 && g_barrGo == 0) {  // how near he came to it, how fast he was there, and on which side he ends
        const collide::Barrier& b = g_barrs[g_barrOn];
        const Vector3 q = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        const float off = (q.x - b.on.x) * b.n.x + (q.y - b.on.y) * b.n.y;
        if (std::fabs(off) < g_barrMin) g_barrMin = std::fabs(off), g_barrPace = move::speed();
        const float al = (q.x - b.on.x) * -b.n.y + (q.y - b.on.y) * b.n.x;
        static float offWas = 1, alWas = 0;
        if (offWas > 0 && off <= 0 && std::fabs(al) < 12.f && t > g_runUntil - 0.94) {
            const float k = offWas / std::max(0.01f, offWas - off), ac = alWas + (al - alWas) * k;
            float g = q.z - 1.f;
            collide::ground(q.x, q.y, q.z, q.z - 9.f, 1e9f, 0, me(), g);
            log("barr %d CROSSED its line %.1f m along it, his feet %.2f m over the ground, at %.0f km/h, at %.1f %.1f %.1f", g_barrOn, ac, q.z - 1.f - g, move::speed() * 3.6f, q.x, q.y, q.z);
        }
        offWas = off, alWas = al;
        if (t >= g_runUntil) {
            log("barr %d end: nearest %.2f m to its line at %.0f km/h, now %.1f m on %s side", g_barrOn, g_barrMin, g_barrPace * 3.6f, std::fabs(off), off > 0 ? "his" : "THE OTHER");
            g_barrOn = -1;
        }
    }
    if (V.until > 0) victimTick(t);
    if (g_blickUntil > 0) blickTick(t);
    watchTick(t);
    if (g_barrGo > 0 && t >= g_barrGo) {
        g_barrGo = 0;
        g_throttle = 1, g_steer = 0, g_soft = g_hard = false;
        move::setTestHeading(true, g_barrH);
        move::setTestSim(true);
        collide::watchAgain();
        g_runUntil = t + 0.95;
        move::testLaunch(g_barrV);
    }
    if (g_barrLog && t >= g_barrNext) {
        g_barrNext = t + 0.35;
        collide::Barrier b;
        if (g_barrs.size() < 200 && collide::barrier(ENTITY::GET_ENTITY_COORDS(me(), FALSE), 22.f, b)) {
            bool known = false;
            for (const collide::Barrier& o : g_barrs) {
                const float d = std::hypot(o.on.x - b.on.x, o.on.y - b.on.y);
                if (d < 60.f || (o.model == b.model && std::fabs(o.top - b.top) < 0.04f && d < 400.f)) known = true;
            }
            if (!known) g_barrs.push_back(b), log("barrier %d: %s %016llx, top %.2f m, at %.1f %.1f %.1f", static_cast<int>(g_barrs.size()) - 1, b.kind, b.model, b.top, b.on.x, b.on.y, b.on.z);
        }
    }
    if (t < g_roamUntil && t < g_runUntil) {
        if (g_roamNext == 0) g_roamSeed = static_cast<uint32_t>(t * 1000);
        {   // swimming, or on one spot for eight seconds: back to where it began
            const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
            const float ddx = at.x - g_roamAt.x, ddy = at.y - g_roamAt.y;
            const bool swims = PED::IS_PED_SWIMMING(me()) && !move::onWater();
            if (ddx * ddx + ddy * ddy > 16.f && !swims) g_roamAt = at, g_roamStill = t;
            if (t - g_roamStill > (swims ? 2.5 : 8.0)) {
                log("roam: %s at %.0f %.0f %.1f: back to the start", swims ? "swimming" : "on one spot for 8 s", at.x, at.y, at.z);
                move::haltForTeleport();
                collide::expectJump();
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me(), g_roamHome, FALSE, FALSE, FALSE, 0.f);
                g_roamAt = g_roamHome, g_roamStill = t;
            }
        }
        if (t >= g_roamNext) {
            g_roamNext = t + 1.0 + rnd() * 4.0;
            // mostly where there is room (the longest of six ways looked at), one in four anywhere, straight into things
            const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
            float best = rnd() * 360.f, far0 = 0;
            if (rnd() > 0.25f)
                for (int i = 0; i < 6; i++) {
                    const float h = rnd() * 360.f - 180.f;
                    float dx, dy;
                    headingDir(h, dx, dy);
                    const collide::Face f = collide::solid(vec(at.x, at.y, at.z + 0.3f), vec(dx, dy, 0), 160.f, me(), Entity{});
                    const float d = f.hit ? f.dist : 160.f;
                    if (d > far0) far0 = d, best = h;
                }
            move::setTestHeading(true, wrap180(best));
            if (rnd() < 0.25f) move::setLevel(g_roamLevel ? g_roamLevel : 1 + static_cast<int>(rnd() * 2.99f));
            g_jump = rnd() < 0.25f;
        }
    } else if (g_roamUntil != 0 && t >= g_roamUntil) {
        g_roamUntil = 0;
        move::setTestHeading(false, 0);
    }
    const bool on = t < g_runUntil;
    if (!on && !g_jump) {
        if (g_runUntil != 0) {
            g_runUntil = 0;
            g_follow = false;
            move::setTestHeading(false, 0);
            move::setTestSim(false);
        }
        return false;
    }
    const move::Input real = in;
    in = move::Input{};
    in.slide = real.slide, in.slideStop = real.slideStop, in.slideIsBrake = real.slideIsBrake;  // (the buttons for it are pressed for real)
    if (on && g_follow) {
        float h = 0;
        const Ped p = me();
        {   // stands or swims: on from the road a little further on
            const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
            const float ddx = at.x - g_roamAt.x, ddy = at.y - g_roamAt.y;
            const bool swims = PED::IS_PED_SWIMMING(p) && !move::onWater();
            if (ddx * ddx + ddy * ddy > 400.f && !swims) g_roamAt = at, g_roamStill = t;
            if (t - g_roamStill > 3.0) {
                Vector3 np{};
                float nh = 0;
                for (int i = 1; i < 30; i++) {
                    const float a = rnd() * 6.283f, d = 60.f + i * 40.f;
                    if (!nav::roadPlace(vec(at.x + std::sin(a) * d, at.y + std::cos(a) * d, at.z), np, nh)) continue;
                    if (std::hypot(np.x - at.x, np.y - at.y) > 40.f) break;
                }
                if (np.x != 0) {
                    log("road: held at %.0f %.0f %.1f: on from the road at %.0f %.0f %.1f", at.x, at.y, at.z, np.x, np.y, np.z);
                    move::haltForTeleport();
                    collide::expectJump();
                    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(np.x, np.y, np.z + 1.1f), FALSE, FALSE, FALSE, 0.f);
                    g_followDir = nh;
                    g_roamAt = np;
                }
                g_roamStill = t;
            }
        }
        if (move::active() && move::speed() > 3.f) g_followDir = move::heading();
        if (nav::roadHeading(ENTITY::GET_ENTITY_COORDS(p, FALSE), g_followDir, move::speed(), h)) {
            g_followDir += clampf(wrap180(h - g_followDir), -3.f, 3.f);
            move::setTestHeading(true, g_followDir);
        }
    }
    if (on) {
        in.throttle = g_throttle;
        in.steer = g_steer;
        in.brakeSoft = g_soft;
        in.brakeHard = g_hard || (real.slideIsBrake && real.brakeHard);
        in.lx = g_steer, in.ly = g_soft || g_hard ? -1.f : g_throttle;
    }
    if (g_jump) in.wallJump = true;
    in.jump = g_jump;
    g_jump = false;
    in.look = 0;
    return true;
}

Ped firstDummy() { return g_made[0].valid() && ENTITY::DOES_ENTITY_EXIST(g_made[0]) ? g_made[0] : Ped{}; }
void tick(double t) {
    if (g_made[0].valid()) pose::twinsTick(g_made[0]);
    focusTick(t);
    driveTick(t);
    if (g_hd > 0.f && me().valid()) STREAMING::SET_HD_AREA(ENTITY::GET_ENTITY_COORDS(me(), FALSE), g_hd);
    {
        static double was = 0;
        wall::testTick(t, static_cast<float>(clampf(static_cast<float>(t - was), 0.f, 0.1f)));
        was = t;
    }
    if (g_freezeUntil > 0) {
        MISC::SET_TIME_SCALE(t < g_freezeUntil ? 0.003f : 1.f);
        if (t >= g_freezeUntil) g_freezeUntil = 0;
    }
    if (!cfg.test) return;
    reelTick(t);
    tracer::tick(t);
    pclock::probeTick(t);
    if (g_worldAt > 0 && t > g_worldAt + 1.8) pclock::worldEnd(t - g_worldAt), g_worldAt = 0;
    if (tracer::busy() || pclock::probing()) return;
    if (g_fpsUntil > 0) g_fpsTicks++;
    if (g_fpsUntil > 0 && t >= g_fpsUntil) {  // the game's own frame count over the time asked
        const int frames = MISC::GET_FRAME_COUNT() - g_fpsFrame0;
        log("test fps: %.1f frames a second over %.1f s; our ticks on %d of %d frames (%.0f %%)", frames / (t - g_fpsT0), t - g_fpsT0, g_fpsTicks,
            frames, frames > 0 ? 100.0 * g_fpsTicks / frames : 0.0);
        g_fpsUntil = 0;
    }
    if (me().valid()) g_lowest = std::min(g_lowest, ENTITY::GET_ENTITY_HEALTH(me()));
    if (g_mortal && me().valid() && !(g_tp != 0 || t < g_tpSafeUntil)) {  // against another mod's god mode, which comes back twice a second
        ENTITY::SET_ENTITY_INVINCIBLE(me(), FALSE);
        ENTITY::SET_ENTITY_CAN_BE_DAMAGED(me(), TRUE);
    }
    {   // a test's teleport can't hurt him: no damage while it runs and for a moment after
        const bool safe = g_tp != 0 || t < g_tpSafeUntil;
        if (safe != g_tpSafe && me().valid()) {
            g_tpSafe = safe;
            ENTITY::SET_ENTITY_INVINCIBLE(me(), safe ? TRUE : FALSE);
        }
    }
    if (g_tp) {
        float gz = 0;
        const Ped p = me();
        // the map's collision is only there near the player: come down in steps until a probe finds the ground
        const bool found = t - g_tpStart > 1.0 && groundBelow(g_tpAt.x, g_tpAt.y, gz, g_tpZ + 2.f) ;
        if (!found && t - g_tpStep > 0.7 && g_tpZ > -60.f && t - g_tpStart > 1.0) {
            g_tpStep = t;
            g_tpZ -= 25.f;
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(g_tpAt.x, g_tpAt.y, g_tpZ), FALSE, FALSE, FALSE, 0.f);
        }
        if (found) {
            // The first hit can be a far-away stand-in for what is really there (2026-12-21: "ground" at 414 m over the
            // beach, and he fell to his death). So he is held on it, and only a second look a second later that finds
            // the same ground lets him go; if the ground is then lower, he goes down to it and looks again.
            const bool same = g_tpSettle > 0 && std::fabs(gz - g_tpSettleZ) < 1.5f;
            if (same && t - g_tpSettle >= 1.0) {
                ENTITY::FREEZE_ENTITY_POSITION(p, FALSE);
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(g_tpAt.x, g_tpAt.y, gz + 1.0f), FALSE, FALSE, FALSE, 0.f);
                if (g_tpHaveHeading) ENTITY::SET_ENTITY_HEADING(p, g_tpHeading * kDeg);
                log("test tp: on the ground at %.1f %.1f %.1f after %.1f s", g_tpAt.x, g_tpAt.y, gz, t - g_tpStart);
                g_tp = 0;
                g_tpSettle = 0;
                g_tpSafeUntil = t + 6.0;
                g_busyUntil = t + 1.5;
            } else {
                if (!same) {
                    g_tpSettle = t, g_tpSettleZ = gz;
                    g_tpZ = gz + 1.0f;
                    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(g_tpAt.x, g_tpAt.y, g_tpZ), FALSE, FALSE, FALSE, 0.f);
                    // and whatever is below it: the next look starts under this one's floor
                    float below = 0;
                    if (groundBelow(g_tpAt.x, g_tpAt.y, below, gz - 3.f) && below < gz - 6.f) {
                        g_tpSettleZ = below, g_tpZ = below + 1.0f;
                        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(g_tpAt.x, g_tpAt.y, g_tpZ), FALSE, FALSE, FALSE, 0.f);
                    }
                }
                return;
            }
        } else if (t - g_tpStart > 28) {
            ENTITY::FREEZE_ENTITY_POSITION(p, FALSE);
            log("test tp: no ground found, dropped");
            g_tp = 0;
            g_busyUntil = t + 1.0;
        } else {
            return;
        }
    }
    if (t >= g_nextPoll) {
        g_nextPoll = t + 0.25;
        const std::wstring path = dir() + L"SpeedForce\\cmd.txt";
        FILE* f = _wfsopen(path.c_str(), L"r", _SH_DENYNO);
        if (f) {
            char line[256];
            while (fgets(line, sizeof(line), f)) {
                std::string s = line;
                while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
                if (s == "!stop") g_queue.clear(), g_busyUntil = 0, g_tp = 0, log("test: the list is dropped");  // at once, whatever is waiting
                else if (!s.empty() && s[0] != ';') g_queue.push_back(s);
            }
            fclose(f);
            DeleteFileW(path.c_str());
            log("test: %d commands queued", static_cast<int>(g_queue.size()));
        }
    }
    if (drawTick(t)) return;
    while (!g_queue.empty() && t >= g_busyUntil && !g_tp) {
        const std::string line = g_queue.front();
        g_queue.pop_front();
        run(line, t);
        if (g_queue.empty()) log("test: done");
    }
}
}  // namespace sf::test
