// SpeedForce - the lightning fist.
//
// The game has no slot to add to its weapon wheel, so this is a second state of the bare hands: with the wheel held open
// on them, d-pad right (or the right mouse button) switches it on and off. While it is on and his hands are empty, the
// nearest good target ahead is locked: people and cars, those he looks at first, and only with a free, straight way to
// them (rays at knee and chest height against the map, things and leaves). A flick of the right stick takes the next one.
#include "fist.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "audio.h"
#include "collide.h"
#include "gamemem.h"
#include "movement.h"
#include "swap.h"

namespace sf::fist {
namespace {
constexpr uint32_t kUnarmed = 0x5595784Fu;
bool g_on = false, g_wheel = false, g_wheelFist = false, g_hold = false, g_active = false;
double g_glowAt = -10, g_nextLook = 0, g_manualUntil = 0, g_wheelT = 0, g_lastFree = -10, g_unarmedT = 0;
bool g_have = false, g_flicked = false, g_unarmed = false;
Target g_t;
float g_dirX = 1, g_dirY = 0;    // where the wheel points, as far as the stick tells
bool g_dirSeen = false;
uint32_t g_wheelCtl = 0;

struct Cand { Target t; float side = 0, score = 0; };
std::vector<Cand> g_c;

uint32_t inHand(Ped p) {
    alignas(16) uint32_t w[4] = {};
    WEAPON::GET_CURRENT_PED_WEAPON(p, reinterpret_cast<Any>(w), 0, FALSE);
    return w[0];
}
// Somebody who is down: on the ground, stumbling, or still in the air from a blow (in the slow world he hangs there for long). An
// attack that takes hold of him would put him upright at a stroke (seen 2026-12-23 21:13), so they look for people on their feet.
bool isDown(const Entity& e) { return ENTITY::GET_ENTITY_HEALTH(e) <= 0 || PED::IS_PED_RAGDOLL(e) || PED::WAS_PED_KNOCKED_OUT(e) || PED::IS_PED_DEAD_OR_DYING(e, TRUE); }
bool fits(const Entity& e, bool car, const Ped& p) {
    if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e) || sf::same(e, p)) return false;
    if (!ENTITY::IS_ENTITY_VISIBLE(e)) return false;  // the parked own figure, the carrier
    if (car) return true;
    return PED::IS_PED_HUMAN(e) && !isDown(e) && !PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE) && !PED::IS_PED_A_PLAYER(e);
}
Vector3 middle(const Entity& e, bool car) {
    const Vector3 a = ENTITY::GET_ENTITY_COORDS(e, FALSE);
    return vec(a.x, a.y, a.z + (car ? 0.15f : 0.25f));
}
// The way there: at his chest and at his knees, up to a little short of it (its own body is not in the way).
bool freeWay(const Vector3& from, const Target& t) {
    const float dx = t.at.x - from.x, dy = t.at.y - from.y, d = std::sqrt(dx * dx + dy * dy);
    const float shortBy = t.car ? 2.4f : 0.7f;
    if (d < shortBy + 0.5f) return std::fabs(t.at.z - from.z) < 2.5f;
    const float k = (d - shortBy) / d;
    for (float h : {0.35f, -0.45f}) {
        const float z1 = t.at.z - (t.car ? 0.15f : 0.25f) + h;
        const Vector3 a = vec(from.x, from.y, from.z + h), b = vec(from.x + dx * k, from.y + dy * k, from.z + h + (z1 - from.z - h) * k);
        if (!collide::freeLine(a, b, t.e)) return false;
    }
    return true;
}
void gather(const Ped& p, const Vector3& me0, float camH, float radius) {
    g_c.clear();
    float fx, fy;
    headingDir(camH, fx, fy);
    std::vector<Entity> list;
    for (int what = 0; what < (cfg.fistCars ? 2 : 1); what++) {
        list.clear();
        collide::nearby(what == 1, list);
        for (const Entity& e : list) {
            if (!fits(e, what == 1, p)) continue;
            Cand c;
            c.t.e = e, c.t.car = what == 1, c.t.at = middle(e, c.t.car);
            const float dx = c.t.at.x - me0.x, dy = c.t.at.y - me0.y;
            c.t.dist = std::sqrt(dx * dx + dy * dy);
            if (c.t.dist > radius || c.t.dist < 0.4f || std::fabs(c.t.at.z - me0.z) > 4.f + c.t.dist * 0.35f) continue;
            const float ahead = (dx * fx + dy * fy) / c.t.dist, side = (dx * fy - dy * fx) / c.t.dist;  // side > 0: to the right
            c.side = std::atan2(side, ahead) / kDeg;
            const float off = std::fabs(c.side);
            if (off > 70.f && c.t.dist > 6.f) continue;
            if (off > 110.f) continue;
            if (what == 0 && PED::IS_PED_GROUP_MEMBER(e, PED::GET_PED_GROUP_INDEX(p), FALSE)) continue;
            c.score = off / 45.f + c.t.dist / std::max(12.f, radius) * 1.1f + (c.t.car ? 0.30f : 0.f);
            if (what == 0 && PED::IS_PED_IN_COMBAT(e, p)) c.score -= 0.45f;
            if (g_have && sf::same(e, g_t.e)) c.score -= 0.30f;  // no jumping to and fro
            g_c.push_back(c);
        }
    }
    std::sort(g_c.begin(), g_c.end(), [](const Cand& a, const Cand& b) { return a.score < b.score; });
}
void take(const Target& t, const char* why) {
    const bool other = !g_have || !sf::same(t.e, g_t.e);
    g_t = t, g_have = true;
    if (other) log("fist: target %s, %.0f m (%s)", t.car ? "a vehicle" : "a person", t.dist, why);
}
}  // namespace

double g_triggerAt = -9, g_wheelBtnAt = -9;
int g_backs = 0;
void trigger(double t) { g_triggerAt = t; }
bool selected() { return g_on; }
bool active() { return g_active; }
bool wheelOpen() { return g_wheel; }
bool wheelOnFist() { return g_wheelFist; }
float glow() { return clampf(1.f - static_cast<float>(now() - g_glowAt) / 0.7f, 0.f, 1.f); }
void hold(bool on) { g_hold = on; }
bool target(Target& out) {
    if (!g_active || !g_have) return false;
    out = g_t;
    return true;
}
bool same(const Target& t) { return t.e.valid() && ENTITY::DOES_ENTITY_EXIST(t.e); }
void select(bool on, const char* why) {
    if (on == g_on) return;
    g_on = on, g_glowAt = now(), g_have = false;
    log("fist: the lightning fist is %s (%s)", on ? "on" : "off", why);
    audio::zap(on ? 1.f : 0.4f);
    if (on) {
        const Ped p = me();
        if (p.valid() && inHand(p) != kUnarmed) WEAPON::SET_CURRENT_PED_WEAPON(p, kUnarmed, TRUE, 0, FALSE, FALSE, 0);
    }
}
bool down(const Entity& e) { return isDown(e); }
bool downAhead(const Vector3& from, float heading, float len, Target& out) {
    float fx, fy;
    headingDir(heading, fx, fy);
    std::vector<Entity> list;
    collide::nearby(false, list);
    bool have = false;
    for (const Entity& e : list) {
        if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e) || sf::same(e, me()) || !ENTITY::IS_ENTITY_VISIBLE(e) || !PED::IS_PED_HUMAN(e) || PED::IS_PED_A_PLAYER(e) || PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE) || !isDown(e)) continue;
        const Vector3 at = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(e, ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(e, static_cast<int>(joaat("SKEL_Spine2"))));
        const float dx = at.x - from.x, dy = at.y - from.y, f = dx * fx + dy * fy, s = std::fabs(dx * fy - dy * fx);
        if (f < 0.f || f > len || s > 1.0f || at.z < from.z - 1.4f || at.z > from.z + 1.5f) continue;
        const float d = std::sqrt(dx * dx + dy * dy);
        if (have && d >= out.dist) continue;
        out.e = e, out.car = false, out.at = at, out.dist = d, have = true;
    }
    return have;
}
bool ahead(const Vector3& from, float heading, float len, Target& out) {
    float fx, fy;
    headingDir(heading, fx, fy);
    std::vector<Entity> list;
    const Ped p = me();
    bool have = false;
    for (int what = 0; what < 2; what++) {
        list.clear();
        collide::nearby(what == 1, list);
        for (const Entity& e : list) {
            if (!fits(e, what == 1, p)) continue;
            const Vector3 at = middle(e, what == 1);
            const float dx = at.x - from.x, dy = at.y - from.y, f = dx * fx + dy * fy, s = std::fabs(dx * fy - dy * fx);
            if (f < 0.f || f > len || s > (what ? 1.9f : 0.9f) || std::fabs(at.z - from.z) > 2.2f) continue;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (have && d >= out.dist) continue;
            out.e = e, out.car = what == 1, out.at = at, out.dist = d, have = true;
        }
    }
    return have;
}

void tick(const Input& in, double t, float dt) {
    (void)dt;
    const Ped p = me();
    if (!cfg.fistOn || !p.valid()) {
        g_active = g_wheel = g_wheelFist = g_have = false;
        return;
    }
    if (!g_wheelCtl) g_wheelCtl = joaat("INPUT_OPEN_WHEEL_MENU");
    float w = 0;
    if (!gamemem::control(g_wheelCtl, w)) w = PAD::IS_CONTROL_PRESSED(0, g_wheelCtl) ? 1.f : 0.f;
    if (lab::pressed(g_wheelCtl)) w = 1.f;
    // (0.14.1) the game's control stays 0 while the player really holds it (his log, 2026-12-23): the button itself counts as well
    const bool byControl = w > 0.5f;
    if (in.wheelHeld) w = 1.f;
    const bool flash = move::active();
    if (in.wheelHeld || w > 0.5f) g_wheelBtnAt = t;
    if (t > g_unarmedT) {
        g_unarmedT = t + 0.1;
        const bool was = g_unarmed;
        const uint32_t h = inHand(p);
        g_unarmed = h == kUnarmed;
        if (g_unarmed) g_backs = 0;
        // (0.14.4) with the lightning fist a trigger is for the attacks: a gun the game draws at that gets put away again. One
        // taken in the wheel, or given by a menu, stays.
        else if (was && g_on && flash && t - g_wheelBtnAt > 1.2 && t - g_triggerAt < 0.8 && g_backs < 12) {
            if (!g_backs++) log("fist: a trigger drew the weapon %08x: bare hands again", h);
            WEAPON::SET_CURRENT_PED_WEAPON(p, kUnarmed, TRUE, 0, FALSE, FALSE, 0);
            g_unarmed = true;
        } else if (was && g_on && flash) log("fist: a weapon in his hand now: %08x (wheel button %.1f s ago, trigger %.1f s ago)", h, t - g_wheelBtnAt, t - g_triggerAt);
    }
    // ---- the wheel
    const bool held = w > 0.5f && flash;
    if (held && g_wheelT == 0) g_wheelT = t, g_dirSeen = false;
    if (!held) g_wheelT = 0;
    const bool wasOpen = g_wheel;
    g_wheel = held && t - g_wheelT > 0.18;
    if (g_wheel && !wasOpen) log("fist: the weapon wheel is open (the game's control %d, the button itself %d)", byControl, in.wheelHeld);
    // a mouse shows no direction here: chosen by a right click, he gets his bare hands when the wheel closes, whatever it pointed at
    // (a stick does: if it went on to a gun afterwards, that gun is his)
    static double bareAt = 0;
    static bool byPad = false;
    static double pendAt = 0;
    if (wasOpen && !g_wheel && pendAt < 0) pendAt = t + 0.45;
    if (pendAt > 0 && t >= pendAt) {
        pendAt = 0;
        const uint32_t h = inHand(p);
        if (h == kUnarmed && !g_on) select(true, "d-pad right, bare hands after the wheel");
        else log("fist: the wheel closed with %08x in his hand, the lightning fist stays %s", h, g_on ? "on" : "off");
    }
    if (wasOpen && !g_wheel && bareAt < 0) bareAt = byPad && g_dirSeen && std::fabs(std::atan2(g_dirY, g_dirX)) >= 0.42f ? 0 : t + 1.5;
    if (bareAt > 0) {  // (the game hands him the gun up to half a second after the wheel is gone)
        if (t >= bareAt || g_wheel || !g_on) bareAt = 0;
        else if (inHand(p) != kUnarmed) {
            WEAPON::SET_CURRENT_PED_WEAPON(p, kUnarmed, TRUE, 0, FALSE, FALSE, 0);
            log("fist: the wheel took a weapon: bare hands again"), bareAt = std::min(bareAt, t + 0.4);
        }
    }
    if (g_wheel && in.pad && in.rx * in.rx + in.ry * in.ry > 0.25f) g_dirX = in.rx, g_dirY = in.ry, g_dirSeen = true;
    // the bare hands lie to the right: what the stick pointed at last counts, before that what he has in his hands
    g_wheelFist = g_wheel && (g_dirSeen ? std::fabs(std::atan2(g_dirY, g_dirX)) < 0.42f : g_unarmed);
    if (g_wheel && (in.dpadRight || in.mouseRight)) {
        if (in.mouseRight) select(!g_on, "right mouse button"), bareAt = g_on ? -1 : 0, byPad = false;
        else if (g_wheelFist) select(!g_on, "d-pad right"), bareAt = g_on ? -1 : 0, byPad = true;
        else {  // where the wheel points is only guessed: what he holds once it is closed decides
            pendAt = -1;
            log("fist: pressed in the wheel (stick %.2f %.2f, unarmed %d): decided when it closes", g_dirX, g_dirY, g_unarmed);
        }
    }
    // ---- in use
    const bool was = g_active;
    g_active = g_on && flash && (g_unarmed || g_hold) && !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) && !ENTITY::IS_ENTITY_DEAD(p);
    if (g_active != was) log("fist: %s", g_active ? "ready" : "not in use");
    if (!g_active || !cfg.fistTarget) {
        g_have = false;
        return;
    }
    if (move::worldScale() < 0.6f) collide::lookAround(t);
    const Vector3 o = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    const float radius = clampf(cfg.fistRadius, 5.f, 100.f);
    if (g_have) {
        if (!same(g_t) || (!g_hold && !fits(g_t.e, g_t.car, p))) g_have = false;
        else {
            g_t.at = middle(g_t.e, g_t.car);
            g_t.dist = std::hypot(g_t.at.x - o.x, g_t.at.y - o.y);
        }
    }
    if (g_hold) return;
    // a flick of the right stick: the next one to that side
    const bool out = std::fabs(in.rx) > 0.75f && std::fabs(in.rx) > std::fabs(in.ry) * 1.3f, back = std::fabs(in.rx) < 0.35f;
    if (back) g_flicked = false, g_lastFree = t;
    if (in.pad && out && !g_flicked && !g_wheel && g_have && t - g_lastFree < 0.22) {
        g_flicked = true;
        gather(p, o, camYaw(), radius);
        float cur = 0;
        for (const Cand& c : g_c)
            if (sf::same(c.t.e, g_t.e)) cur = c.side;
        const float dir = in.rx > 0 ? 1.f : -1.f;
        std::sort(g_c.begin(), g_c.end(), [&](const Cand& a, const Cand& b) { return (a.side - cur) * dir < (b.side - cur) * dir; });
        int tried = 0;
        for (const Cand& c : g_c) {
            if ((c.side - cur) * dir < 0.8f || sf::same(c.t.e, g_t.e)) continue;
            if (++tried > 8) break;
            if (!freeWay(o, c.t)) continue;
            take(c.t, dir > 0 ? "next to the right" : "next to the left");
            g_manualUntil = t + 5.0;
            audio::zap(0.25f);
            break;
        }
    }
    if (t < g_nextLook) return;
    g_nextLook = t + 0.14;
    // one chosen by hand stays for a while, as long as it is in reach
    if (g_have && t < g_manualUntil && g_t.dist < radius && freeWay(o, g_t)) return;
    gather(p, o, camYaw(), radius);
    int tried = 0;
    for (const Cand& c : g_c) {
        if (++tried > 6) break;
        if (!freeWay(o, c.t)) continue;
        take(c.t, "best ahead");
        return;
    }
    if (g_have) log("fist: no target any more (%d around)", static_cast<int>(g_c.size()));
    g_have = false;
}
bool nearest(float radius, bool armed, Target& out) {  // tests: the nearest person of the street he could go for, whichever way he looks
    const Ped p = me();
    const Vector3 o = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    std::vector<Entity> l;
    collide::nearby(false, l);
    bool have = false;
    for (const Entity& e : l) {
        if (!fits(e, false, p)) continue;
        Target t;
        t.e = e, t.car = false, t.at = middle(e, false);
        t.dist = std::hypot(t.at.x - o.x, t.at.y - o.y);
        if (t.dist > radius || t.dist < 1.5f || std::fabs(t.at.z - o.z) > 3.f || (have && t.dist >= out.dist)) continue;
        if (armed && inHand(Ped(e)) == kUnarmed) continue;
        if (!freeWay(o, t)) continue;
        out = t, have = true;
    }
    if (have) take(out, "a test"), g_manualUntil = now() + 5.0;
    return have;
}
uint32_t armOf(const Entity& e) { return inHand(Ped(e)); }
void candidates() {  // tests: whom he sees about him, best first, and why not
    const Ped p = me();
    const Vector3 o = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    gather(p, o, camYaw(), clampf(cfg.fistRadius, 5.f, 100.f));
    log("cands: %d, the camera looks to %.0f", static_cast<int>(g_c.size()), camYaw());
    for (size_t i = 0; i < g_c.size() && i < 8; i++) log("cands: %s %.1f m, %.0f degrees off, score %.2f, way %s", g_c[i].t.car ? "a vehicle" : "a person", g_c[i].t.dist, g_c[i].side, g_c[i].score, freeWay(o, g_c[i].t) ? "free" : "barred");
    std::vector<Entity> l;
    collide::nearby(false, l);
    int down_ = 0;
    for (const Entity& e : l) down_ += e.valid() && ENTITY::DOES_ENTITY_EXIST(e) && isDown(e);
    log("cands: %d people about him, %d of them down", static_cast<int>(l.size()), down_);
}
void onUnload() { g_on = g_active = g_have = false; }
}  // namespace sf::fist
