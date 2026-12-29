// SpeedForce - phasing: in the slowed world, standing, a press of R1 makes him vibrate; until the next press he
// goes through closed doors, vault doors too. Through doors only: walls, fences, windows, cars and the ground stay solid.
//
// How: the doors around him are looked for with rays, a few a tick. What a door is, its model's name tells (door_models.inc);
// models without a known name have to have a door's size and turn on an edge. Each of them within reach is told not to
// collide with him (and he not with it), for as long as he vibrates; for everybody else it stays what it is. It is held in its
// place meanwhile, so that he does not push it open, and nothing at all meets it for the moment he is in it. A door is only let through when the far side is there: the ground
// loaded, the room ready. The trembling is drawn (vibe.cpp): his place, the steering and the camera are not touched.
//
// Pressed again in the middle of a door he is slid to the nearer free side first.
#include "phase.h"
#include "lang.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "audio.h"
#include "collide.h"
#include "gamemem.h"
#include "gfx.h"
#include "gore.h"
#include "hidpad.h"
#include "movement.h"
#include "police.h"
#include "phasecars.h"

namespace sf::phase {
namespace {
#include "door_models.inc"
template <size_t N>
bool has(const uint64_t (&list)[N], uint64_t key) { return std::binary_search(list, list + N, key); }

struct Door {
    Entity e;
    uint64_t model = 0;
    Vector3 o{}, x{}, y{}, z{}, lo{}, hi{};  // where it is, its axes, its box
    Vector3 mid{}, n{};                      // the middle of the leaf, and the way through it
    float half = 0, wide = 0, high = 0;      // half its thickness, its width and height
    double seen = 0, checked = 0, told = 0, next = 0;
    bool open = false;   // he may go through it
    bool held = false;   // we keep it from swinging
    bool ghost = false;  // nothing meets it while he is in it: with something solid close ahead the game does not let him set off at all
    float side = 0;      // on which side of it he was last
};
Door g_doors[10];
bool g_on = false, g_leaving = false;
double g_leaveT = 0, g_passT = -10, g_offT = -10, g_logT = 0, g_noteT = 0;
float g_amt = 0, g_in = 0;
Vector3 g_leaveFrom{}, g_leaveTo{};
Leaf g_last{};
bool g_haveLast = false;
Vector3 g_safe{};       // where he last stood on firm ground outside of any door
bool g_haveSafe = false;
int g_turn = 0, g_passes = 0;
float g_run = 0;         // how fast he runs: at speed the doors have to be ready further ahead of him

float len2(float x, float y) { return std::sqrt(x * x + y * y); }
Vector3 along(const Vector3& a, const Vector3& u, float k) { return vec(a.x + u.x * k, a.y + u.y * k, a.z + u.z * k); }
float dot(const Vector3& a, const Vector3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

bool box(uint64_t model, Vector3& lo, Vector3& hi) {
    alignas(16) float a[8] = {}, b[8] = {};
    vh::invoke<void>(0x2FAB58182347222Aull, model, reinterpret_cast<Any>(a), reinterpret_cast<Any>(b));  // GET_MODEL_DIMENSIONS
    lo = vec(a[0], a[1], a[2]), hi = vec(b[0], b[1], b[2]);
    return std::isfinite(hi.x) && hi.x - lo.x > 0.001f && hi.x - lo.x < 60.f;
}
float hingeOf(const Vector3& lo, const Vector3& hi) {  // how far its turning point is from the nearer edge, as a part of its width
    const bool wideX = hi.x - lo.x >= hi.y - lo.y;
    const float a = wideX ? lo.x : lo.y, b = wideX ? hi.x : hi.y;
    return std::min(std::fabs(a), std::fabs(b)) / std::max(0.01f, b - a);
}
bool read(Door& d) {
    if (!ENTITY::DOES_ENTITY_EXIST(d.e)) return false;
    d.o = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(d.e, vec(0, 0, 0));
    Vector3* ax[3] = {&d.x, &d.y, &d.z};
    for (int i = 0; i < 3; i++) {
        const Vector3 p = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(d.e, vec(i == 0 ? 1.f : 0.f, i == 1 ? 1.f : 0.f, i == 2 ? 1.f : 0.f));
        *ax[i] = vec(p.x - d.o.x, p.y - d.o.y, p.z - d.o.z);
        const float l = dot(*ax[i], *ax[i]);
        if (!(l > 0.8f && l < 1.25f)) return false;
    }
    const bool wideX = d.hi.x - d.lo.x >= d.hi.y - d.lo.y;
    d.n = wideX ? d.y : d.x;
    d.half = (wideX ? d.hi.y - d.lo.y : d.hi.x - d.lo.x) * 0.5f;
    d.wide = wideX ? d.hi.x - d.lo.x : d.hi.y - d.lo.y;
    d.high = d.hi.z - d.lo.z;
    const Vector3 c = vec((d.lo.x + d.hi.x) * 0.5f, (d.lo.y + d.hi.y) * 0.5f, (d.lo.z + d.hi.z) * 0.5f);
    d.mid = vec(d.o.x + d.x.x * c.x + d.y.x * c.y + d.z.x * c.z, d.o.y + d.x.y * c.x + d.y.y * c.y + d.z.y * c.z, d.o.z + d.x.z * c.x + d.y.z * c.y + d.z.z * c.z);
    return true;
}
// Where AT is, seen from the door: how far before (+) or behind (-) its middle, and how far beside it.
void place(const Door& d, const Vector3& at, float& before, float& beside) {
    const Vector3 r = vec(at.x - d.mid.x, at.y - d.mid.y, 0);
    before = r.x * d.n.x + r.y * d.n.y;
    beside = std::fabs(-r.x * d.n.y + r.y * d.n.x);
}
bool within(const Door& d, const Vector3& at, float room) {
    float a, b;
    place(d, at, a, b);
    return std::fabs(a) < d.half + room && b < d.wide * 0.5f + room * 0.6f && std::fabs(at.z - d.mid.z) < d.high * 0.5f + 0.9f;
}
// Which way he wants to go now, by the stick or the keys (or a test).
bool wants(float& ux, float& uy) {
    float h;
    if (cfg.test && lab::walking()) h = lab::walkHeading() * 0.01745329f;
    else {
        // (the pad itself first, then the game's control even where it is kept from the game: a disabled one reads 0 here)
        float x = 0, y = 0, l2, r2;
        unsigned b;
        if (cfg.hidSticks && hidpad::state(x, y, l2, r2, b) && len2(x, y) >= 0.3f) y = -y;
        else {
            x = PAD::GET_CONTROL_NORMAL(0, joaat("INPUT_MOVE_LR")), y = PAD::GET_CONTROL_NORMAL(0, joaat("INPUT_MOVE_UD"));
            float v = 0;
            if (gamemem::control(joaat("INPUT_MOVE_LR"), v) && std::fabs(v) > std::fabs(x)) x = v;
            if (gamemem::control(joaat("INPUT_MOVE_UD"), v) && std::fabs(v) > std::fabs(y)) y = v;
        }
        if (len2(x, y) < 0.3f) return false;
        h = camYaw() * 0.01745329f - std::atan2(x, -y);
    }
    ux = -std::sin(h), uy = std::cos(h);
    return true;
}
constexpr float kGhost = 1.90f;  // the game slows him before a solid leaf from a metre and a half away: it is gone before that
float g_lead = 0;                // tests: the push of this tick; 88 = slid through, 99 = slid off the frame, 77 = something else in the way
bool g_slide = false;
// A doorway is hardly wider than he is, and whoever walks a little askew hangs on the post: while he walks into one he is led
// gently off the posts, never against the way he goes. Not between the two leaves of a wide door: there is no post there.
// And the game itself may hold him before a shut door: it has him try the handle, and he stands. Whoever walks on into the door and
// gets no nearer for a third of a second is slid through it by hand (he stands anyway: there are no steps to stop).
void lead(const Ped& p, const Door& d, const Vector3& at, float dt) {
    float before, beside, ux, uy;
    place(d, at, before, beside);
    const float room = std::max(0.05f, d.wide * 0.5f - 0.46f);
    if (std::fabs(before) > d.half + 0.75f || beside > d.wide * 0.5f + 0.30f || !wants(ux, uy)) return;
    const float way = ux * d.n.x + uy * d.n.y;                      // + = along its axis
    if (std::fabs(way) < 0.5f) return;                              // past it, not through it
    const float dir = way > 0 ? 1.f : -1.f;
    if (before * dir > d.half + (g_slide || beside > room ? 0.48f : 0.05f)) return;  // he is through (a frame can be deeper than its leaf)
    bool leaves = false;
    for (const Door& o : g_doors) {
        float a, b;
        if (&o == &d || !o.e.valid() || !o.open) continue;
        place(o, at, a, b);
        if (std::fabs(a) < o.half + 0.9f && b < o.wide * 0.5f + 0.35f) leaves = true;
    }
    const float side = -(at.x - d.mid.x) * d.n.y + (at.y - d.mid.y) * d.n.x, back = side > 0 ? -1.f : 1.f;
    const bool post = beside > room && !leaves;
    if (post) {
        // measured: a unit moves him 0.83 m/s in the world's time, so a tenth of that in a world ten times as slow
        const float push = clampf((beside - room) * 6.f, 0.f, 0.9f) / 0.83f / std::max(0.02f, speedster::scale()) * back;
        const float h = ENTITY::GET_ENTITY_HEADING(p), wx = -d.n.y * push, wy = d.n.x * push;
        ENTITY::APPLY_FORCE_TO_ENTITY(p, 1, vec(wx * std::cos(h) + wy * std::sin(h), -wx * std::sin(h) + wy * std::cos(h), 0.f), vec(0, 0, 0), 0, TRUE, TRUE, TRUE, FALSE, TRUE);
        g_lead = push;
    }
    static double since = 0, last = 0;
    static float from = 0;
    const double t = now();
    const float on = before * dir;  // grows as he goes on
    if (t - last > 0.3) since = t, from = on, g_slide = false;
    last = t;
    if (!g_slide && on - from > 0.12f) since = t, from = on;
    if (on < from) from = on;
    if (t - since > 0.33) g_slide = true;
    if (!g_slide) return;
    const float step = 1.2f * std::min(dt, 0.05f);
    Vector3 to = at;
    if (post) {
        const float go = std::min(beside - room, step) * back;
        to.x -= d.n.y * go, to.y += d.n.x * go;
        g_lead = 99.f;
    }
    if (beside < room + 0.12f || leaves) {  // (first off the frame, then on)
        const collide::Face f = collide::solid(vec(to.x, to.y, to.z + 0.1f), vec(d.n.x * dir, d.n.y * dir, 0), 0.40f, p, Entity{});
        if (f.hit && !(f.ent.valid() && isDoor(modelOf(f.ent), 9, 9, 9, 1))) g_lead = 77.f;  // something else stands there
        else to.x += d.n.x * dir * step, to.y += d.n.y * dir * step, g_lead = 88.f;
    }
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, to, FALSE, FALSE, FALSE, 0.f);
}
void collisions(const Ped& p, const Door& d) {
    // for this frame only: said for good, the door let him through long after he had stopped vibrating (2026-12-23)
    ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(p, d.e, TRUE);
    ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(d.e, p, TRUE);
}
void solid(Door& d, bool on) {
    if (d.ghost != on) return;
    d.ghost = !on;
    if (ENTITY::DOES_ENTITY_EXIST(d.e)) ENTITY::SET_ENTITY_COLLISION(d.e, on, on, FALSE);
}
void letGo(Door& d) {
    if (d.ghost) solid(d, true);
    if (d.held && ENTITY::DOES_ENTITY_EXIST(d.e)) ENTITY::FREEZE_ENTITY_POSITION(d.e, FALSE);
    d = Door{};
}
void met(const Entity& e, double t) {
    Door* put = &g_doors[0];
    for (Door& d : g_doors) {
        if (d.e.valid() && same(d.e, e)) return void(d.seen = t);
        if (!d.e.valid()) put = &d;
        else if (put->e.valid() && d.seen < put->seen) put = &d;
    }
    if (!ENTITY::IS_ENTITY_AN_OBJECT(e)) return;
    const uint64_t m = modelOf(e);
    Vector3 lo, hi;
    if (!box(m, lo, hi)) return;
    const float a = hi.x - lo.x, b = hi.y - lo.y;
    if (!isDoor(m, std::min(a, b), std::max(a, b), hi.z - lo.z, hingeOf(lo, hi))) return;
    if (!cfg.phaseGates && (has(kGateKeys, m) || has(kGarageKeys, m))) return;
    if (put->e.valid()) letGo(*put);
    put->e = e, put->model = m, put->lo = lo, put->hi = hi, put->seen = t;
    if (!read(*put)) *put = Door{};
}
void look(const Ped& p, const Vector3& at, double t) {
    // eight ways a tick at three heights (a barrier's arm lies between the other two), turned a little every time; and running,
    // the way ahead of him, half a second reach
    const float turn = 0.3926991f * 0.25f * static_cast<float>(g_turn++ % 8);
    static const float kHigh[3] = {0.35f, -0.45f, -0.06f};
    const float yaw = ENTITY::GET_ENTITY_HEADING(p), fx = -std::sin(yaw), fy = std::cos(yaw);
    // The arm of a barrier is a hand thick: straight ahead every height from the hip to the chest is tried, two a tick.
    const bool runs = g_run > 5.f;
    const int ahead = runs ? 6 : 2;
    for (int i = 0; i < 8 + ahead; i++) {
        const bool on = i >= 8;
        const float a = turn + 0.7853982f * static_cast<float>(i), ux = on ? fx : std::cos(a), uy = on ? fy : std::sin(a);
        const float h = on ? -0.30f + 0.05f * static_cast<float>((g_turn + (i & 1) * 6) % 12) : kHigh[(i + g_turn) % 3];
        const float reach = on ? std::min(70.f, 3.f + g_run * 0.55f) : 2.8f, beside = on && runs ? static_cast<float>((i - 8) / 2 - 1) * 0.40f : 0.f;
        const Vector3 at0 = at;
        const Vector3 at = vec(at0.x + fy * beside, at0.y - fx * beside, at0.z);
        float off = 0;
        for (int k = 0; k < 3 && off < reach - 0.2f; k++) {
            alignas(16) uint64_t hit[2] = {}, end[2] = {}, normal[2] = {}, ent[2] = {};
            const Vector3 from = vec(at.x + ux * off, at.y + uy * off, at.z + h);
            const int s = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, vec(at.x + ux * reach, at.y + uy * reach, at.z + h), 0x1 | 0x10, p, 4);
            if (s <= 0 || vh::invoke<uint32_t>(0xAEF704E212175383ull, s, hit, end, normal, ent, FALSE) != 2 || !(hit[0] & 0xFF)) break;
            Vector3 w;
            std::memcpy(&w, end, sizeof w);
            const Entity e{ent[0], ent[1]};
            if (e.valid()) met(e, t);
            off += len2(w.x - from.x, w.y - from.y) + 0.06f;
        }
    }
}
// The far side: is there a floor at his height, is the room behind it ready?
bool farSide(const Ped& p, const Door& d, const Vector3& at, const char*& why) {
    float before, beside;
    place(d, at, before, beside);
    const float s = before > 0 ? -1.f : 1.f;
    const float feet = at.z - 1.0f;
    bool floor = false;
    Vector3 at_ = at;
    if (std::fabs(before) > 2.5f) {  // running at it: the place where his way meets it
        const float yaw = ENTITY::GET_ENTITY_HEADING(p), ux = -std::sin(yaw), uy = std::cos(yaw), way = ux * d.n.x + uy * d.n.y;
        if (std::fabs(way) > 0.2f) at_.x -= ux * before / way, at_.y -= uy * before / way;
        place(d, at_, before, beside);
    }
    const float slack = std::min(1.5f, std::fabs(at_.x - at.x) * 0.03f + std::fabs(at_.y - at.y) * 0.03f);  // the ground may rise or fall till then
    for (const float reach : {0.7f, 1.2f}) {
        const Vector3 at = at_;
        const Vector3 b = vec(at.x + d.n.x * (s * (d.half + reach) - before), at.y + d.n.y * (s * (d.half + reach) - before), at.z);
        const int room = INTERIOR::GET_INTERIOR_AT_COORDS(b);
        if (INTERIOR::IS_VALID_INTERIOR(room) && !INTERIOR::IS_INTERIOR_READY(room)) return why = "the room behind it is not loaded", false;
        float g = 0;
        if (collide::ground(b.x, b.y, feet + 1.1f + slack, feet - 1.6f - slack, feet, 0.6f + slack, p, g)) floor = true;
        else STREAMING::REQUEST_COLLISION_AT_COORD(b);
    }
    why = "no floor behind it";
    return floor;
}
// Out of the door, to the nearer side with room to stand.
bool wayOut(const Ped& p, const Door& d, const Vector3& at, Vector3& to) {
    float before, beside;
    place(d, at, before, beside);
    const float feet = at.z - 1.0f;
    for (int k = 0; k < 2; k++) {
        const float s = (before >= 0) == (k == 0) ? 1.f : -1.f;
        for (const float room : {0.46f, 0.62f}) {
            const float go = s * (d.half + room) - before;
            const Vector3 c = vec(at.x + d.n.x * go, at.y + d.n.y * go, at.z);
            float g = 0;
            if (!collide::ground(c.x, c.y, feet + 0.6f, feet - 0.9f, feet, 0.45f, p, g)) continue;
            // nothing solid but doors on the way there, and none right beside it
            const Vector3 u = vec(d.n.x * (go > 0 ? 1.f : -1.f), d.n.y * (go > 0 ? 1.f : -1.f), 0);
            const collide::Face f = collide::solid(vec(at.x, at.y, at.z + 0.1f), u, std::fabs(go) + 0.25f, p, Entity{});
            if (f.hit && !(f.ent.valid() && isDoor(modelOf(f.ent), 9, 9, 9, 1))) continue;
            to = vec(c.x, c.y, g + 1.0f);
            return true;
        }
    }
    return false;
}
void end(const char* why, double t) {
    if (!g_on) return;
    g_on = g_leaving = false;
    g_offT = t;
    for (Door& d : g_doors) letGo(d);
    if (cars::inside()) {  // (never left standing in a vehicle, however it ended)
        const Ped p = me();
        Vector3 to;
        if (cars::wayOut(p, move::bodyAt(p), to)) ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, to, FALSE, FALSE, FALSE, 0.f);
    }
    cars::stop();
    log("phase: off (%s), %d doors passed", why, g_passes);
}
}  // namespace

bool isDoor(uint64_t m, float w, float l, float h, float hinge) {
    if (has(kDoorKeys, m)) return true;
    if (has(kOtherKeys, m)) return false;
    return w <= 0.35f && l >= 0.70f && l <= 1.6f && h >= 1.9f && h <= 2.9f && hinge < 0.10f;
}
bool isVault(uint64_t m) { return has(kVaultKeys, m); }
bool active() { return g_on; }
bool nearDoor() {
    if (!g_on || g_run > 6.f) return false;
    if (cars::busy()) return true;
    const Ped p = me();
    if (!p.valid()) return false;
    const Vector3 at = move::bodyAt(p);
    for (const Door& d : g_doors)
        if (d.e.valid() && within(d, at, 1.6f)) return true;
    return false;
}
// People, while he vibrates. They do not meet him and he does not meet them, whatever his pace and in either
// time. Whoever he goes through falls apart, by the game's own cuts (gore.cpp), in the slowed world and (1.0.0) in normal time.
namespace {
struct Torn { Entity e; double t = 0, next = 0; int step = 0; bool head = false; };
struct Met { Entity e; double t = 0; bool in = false; };
std::vector<Torn> g_torn;
std::vector<Met> g_met;
// Whoever stands in his way steps aside for him, so that he never went through anybody at a walk (test 2026-12-23 16:20). For the
// moment he needs, such a person is held where he is; the game goes on moving arms and head.
struct Held { Entity e; double since = 0, seen = 0; };
std::vector<Held> g_held;
void hold(const Entity& e, double t) {
    for (Held& h : g_held) if (same(h.e, e)) { h.seen = t; return; }
    if (g_held.size() >= 24 || ENTITY::IS_ENTITY_DEAD(e) || ENTITY::_IS_ENTITY_FROZEN(e)) return;
    if (PED::IS_PED_RAGDOLL(e) || PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE) || PED::IS_PED_SWIMMING(e) || PED::IS_PED_FALLING(e)) return;
    ENTITY::FREEZE_ENTITY_POSITION(e, TRUE);
    g_held.push_back({e, t, t});
}
void release(double t, bool all) {
    for (size_t i = 0; i < g_held.size();) {
        Held& h = g_held[i];
        if (!all && t - h.seen < 0.12 && t - h.since < 6.0) { ++i; continue; }
        if (ENTITY::DOES_ENTITY_EXIST(h.e)) ENTITY::FREEZE_ENTITY_POSITION(h.e, FALSE);
        h = g_held.back(), g_held.pop_back();
    }
}
void letLoose(const Entity& e) {
    for (size_t i = 0; i < g_held.size(); i++) {
        if (!same(g_held[i].e, e)) continue;
        if (ENTITY::DOES_ENTITY_EXIST(e)) ENTITY::FREEZE_ENTITY_POSITION(e, FALSE);
        g_held[i] = g_held.back(), g_held.pop_back();
        return;
    }
}
int g_walked = 0;
constexpr uint64_t kHead = 0x1;

bool person(const Entity& e, const Ped& p) { return !same(e, p) && ENTITY::DOES_ENTITY_EXIST(e) && PED::IS_PED_HUMAN(e) && ENTITY::IS_ENTITY_VISIBLE(e) && !PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE); }  // (whoever sits in a vehicle is left alone: he goes through its doors)
// On foot the game slows him before people and stops him among them, though nothing touches him any more (a wall of eight, seen
// 2026-12-24 00:16: he stood in the middle of them for good). Whoever walks on and gets no nearer for a seventh of a second is slid
// on by hand, as through a door, until he is out of them.
void onward(const Ped& p, const Vector3& at, bool among, float ahead) {
    // (never a stop first: whatever pace the game leaves him short of a walk is made up at once)
    static double last = 0, told = -9, stuck = 0;
    static Vector3 was{};
    static float pace = 1.4f, own = 0, aside = 0;
    const double t = now();
    float ux = 0, uy = 0;
    if (!wants(ux, uy) || !(among || ahead < 5.5f)) { last = 0; return; }
    if (t - last > 0.3) was = at, pace = 1.4f, own = 0, aside = 0, stuck = t;
    // The way he goes is held while neither the stick nor the camera is moved by him: the game turns him aside before somebody, its
    // camera turns with him, and with it "straight on": he ended 1.6 m beside the row he had walked into (2026-12-24 02:20).
    static float lineH = 0, lineRel = 0;
    static Vector3 lineAt{};
    {
        const float now_ = std::atan2(-ux, uy), rel = std::remainder(now_ - camYaw() * 0.01745329f, 6.2831853f);
        const bool looks = std::fabs(PAD::GET_CONTROL_NORMAL(0, joaat("INPUT_LOOK_LR"))) > 0.02f || std::fabs(std::remainder(now_ - lineH, 6.2831853f)) > 0.2f;  // (a slow turn of the camera too)
        const float offLine = (at.x - lineAt.x) * std::cos(lineH) + (at.y - lineAt.y) * std::sin(lineH);
        if (t - last > 0.3 || looks || std::fabs(std::remainder(rel - lineRel, 6.2831853f)) > 0.12f || std::fabs(offLine) > 0.8f) lineH = now_, lineRel = rel, lineAt = at;
        ux = -std::sin(lineH), uy = std::cos(lineH);
    }
    const float offLine = (at.x - lineAt.x) * uy - (at.y - lineAt.y) * ux;  // to the right of the line
    const float back = clampf(-offLine * 4.f, -0.6f, 0.6f);                // and gently onto it again
    const float dt = static_cast<float>(std::min(0.05, last > 0 ? t - last : 0.02));
    last = t;
    pace += (((at.x - was.x) * ux + (at.y - was.y) * uy - own) / std::max(0.004f, dt) - pace) * std::min(1.f, dt * 14.f);
    aside += (((at.x - was.x) * uy - (at.y - was.y) * ux) / std::max(0.004f, dt) - aside) * std::min(1.f, dt * 14.f);  // the game walks him round people
    was = at, own = 0;
    if (TASK::GET_PED_DESIRED_MOVE_BLEND_RATIO(p) < 0.9f) TASK::SET_PED_DESIRED_MOVE_BLEND_RATIO(p, 1.f);  // his legs walk on
    // right before somebody's middle the game puts his legs to a stand (measured 2026-12-24 02:08: he came through all six, his feet at
    // 0.02 m/s): the walk is asked for again as soon as it lets go of it
    static double asked = -9;
    // (slid by hand he kept standing, and the game went on calling it a walk: after a third of a second of it the push gets another try)
    if (pace > 0.35f) stuck = t;
    const bool again = t - stuck > 0.85;
    if (again) stuck = t;
    if ((again || (!TASK::IS_PED_WALKING(p) && !TASK::IS_PED_RUNNING(p) && !TASK::IS_PED_SPRINTING(p))) && t - asked > 0.45) {
        static const uint32_t kWalk = joaat("MotionState_Walk");
        const BOOL ok = PED::FORCE_PED_MOTION_STATE(p, kWalk, FALSE, 0, FALSE);
        log("phase: his legs stood still among people: the walk asked for again (%d)", ok);
        asked = t;
    }
    const float miss = clampf(1.45f - pace, 0.f, 1.6f);
    {   // straight on, where the stick points: turned a little to go round them, the camera turned with him and he ended beside them
        const float want = std::atan2(-ux, uy);
        float off = want - ENTITY::GET_ENTITY_HEADING(p);
        off = std::remainder(off, 6.2831853f);
        if (std::fabs(off) < 0.6f && std::fabs(off) > 0.01f) ENTITY::SET_ENTITY_HEADING(p, std::fabs(off) < 0.2f ? want : want - off * std::exp(-dt * 25.f));
        PED::SET_PED_DESIRED_HEADING(p, want);
    }
    if ((std::fabs(aside) > 0.06f || std::fabs(offLine) > 0.03f) && miss < 0.2f) { ENTITY::SET_ENTITY_VELOCITY(p, vec(ux * pace + uy * back, uy * pace - ux * back, 0)); return; }
    if (miss < 0.2f) return;
    if (t - told > 3) log("phase: the game holds him among people (%.1f m/s): moved on", pace);
    told = t;
    const collide::Face f = collide::solid(vec(at.x, at.y, at.z + 0.1f), vec(ux, uy, 0), 0.45f, p, Entity{});
    if (f.hit && !(f.ent.valid() && ENTITY::IS_ENTITY_A_PED(f.ent))) return;
    // a push first: his legs walk on with it, and after a few pictures the game walks him by itself again. Put on by hand he stood
    // still and slid (measured 2026-12-24 01:28: 0.01 against 3.3 m/s of the feet), so only if the push does nothing for half a second.
    if (t - stuck < 0.5) { ENTITY::SET_ENTITY_VELOCITY(p, vec(ux * 1.45f + uy * back, uy * 1.45f - ux * back, 0)); return; }
    const float step = miss * dt;
    own = step;
    // with the ground, not level: where it rose he stood in it to the shins, and nothing but this hand moved him any more (2026-12-24)
    float gz = 0, z = at.z;
    if (collide::ground(at.x + ux * step, at.y + uy * step, at.z, at.z - 1.6f, at.z - 1.0f, 0.5f, p, gz) && std::fabs(gz + 1.0f - at.z) < 0.6f) z = gz + 1.0f;
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(at.x + ux * step, at.y + uy * step, z), FALSE, FALSE, FALSE, 0.f);
}
void people(const Ped& p, const Vector3& at, double t, float speed, bool shred, bool holds) {
    static std::vector<Entity> near_;
    near_.clear();
    collide::lookAround(t, true), collide::nearby(false, near_);
    const Entity car = move::carrier();
    bool among = false;
    float next = 9.f;
    float wx = 0, wy = 0;
    const bool walks = (move::handsOff() || !move::active()) && wants(wx, wy);
    // the way he came since the last tick
    static Vector3 was{};
    static double wasT = 0;
    float fx = at.x - was.x, fy = at.y - was.y, back = len2(fx, fy);
    if (t - wasT > 0.5 || back > 60.f || back < 0.02f) {
        const float h = ENTITY::GET_ENTITY_HEADING(p);
        fx = -std::sin(h), fy = std::cos(h), back = std::min(6.f, speed * 0.05f);
    } else fx /= back, fy /= back;
    was = at, wasT = t;
    const float reach = std::max(std::max(walks ? 6.f : 3.f, 3.f + std::min(45.f, speed * 0.40f)), back + 2.f);
    for (const Entity& e : near_) {
        if (!person(e, p)) continue;
        const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
        const float d = len2(q.x - at.x, q.y - at.y);
        if (d > reach || std::fabs(q.z - at.z) > 4.f) continue;
        ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(p, e, TRUE);
        ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(e, p, TRUE);
        if (car.valid()) ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(car, e, TRUE), ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(e, car, TRUE);
        if (std::fabs(q.z - at.z) > 1.4f) continue;
        if (walks) {
            const float on = (q.x - at.x) * wx + (q.y - at.y) * wy, by = std::fabs((q.x - at.x) * wy - (q.y - at.y) * wx);
            if (d < 1.6f && on > -0.9f) among = true;  // (the game already stops him a step before somebody, and beside him)
            if (on > 0 && by < 1.1f) next = std::min(next, on);
        }
        if (holds && speed > 0.4f) {
            const float hd = ENTITY::GET_ENTITY_HEADING(p), ax = -std::sin(hd), ay = std::cos(hd);
            const float ahead = (q.x - at.x) * ax + (q.y - at.y) * ay, aside = std::fabs((q.x - at.x) * ay - (q.y - at.y) * ax);
            if (ahead > -0.9f && ahead < 1.9f + speed * 0.55f && aside < 1.0f + std::max(0.f, ahead) * 0.05f) hold(e, t);
        }
        // how near he passed since the last tick, not only where he is now: at speed he is metres further every time, and
        // when the game takes somebody apart a picture can last long enough for fifteen
        const float along_ = clampf((at.x - q.x) * fx + (at.y - q.y) * fy, 0.f, back), nx = at.x - fx * along_ - q.x, ny = at.y - fy * along_ - q.y;
        if (len2(nx, ny) > 0.5f + std::min(0.3f, speed * 0.01f)) continue;  // (running, his shoulders and arms count)
        bool have = false;
        if (shred) {
            for (const Torn& k : g_torn) have = have || same(k.e, e);
            if (have || g_torn.size() > 60) continue;
            letLoose(e);
            g_torn.push_back({e, t, t, 0});
        } else {
            for (Met& m : g_met) if (same(m.e, e)) have = t - m.t < 1.0, m.t = t;
            if (have) continue;
            if (g_met.size() > 60) g_met.erase(g_met.begin());
            g_met.push_back({e, t, true});
            g_walked++;
            log("phase: he goes through a person (%.2f m, %.0f km/h, dead %d, health %d), world at %.2f, %s", len2(nx, ny), speed * 3.6f, ENTITY::IS_ENTITY_DEAD(e) != 0, ENTITY::GET_ENTITY_HEALTH(e),
                move::worldScale(), move::level() ? move::level() == 1 ? "level 1" : move::level() == 2 ? "level 2" : "level 3" : "everyday");
        }
        audio::phaseThrough();
        gfx::pulse(0.35f);
    }
    if (walks) onward(p, at, among, next);
}
// One step for each of them: first he dies and goes limp, a moment later the game cuts him.
void fallApart(const Ped& p, double t) {
    for (size_t i = 0; i < g_torn.size();) {
        Torn& k = g_torn[i];
        if (!ENTITY::DOES_ENTITY_EXIST(k.e) || t - k.t > 90.0) {  // (remembered for a while, so that nobody is asked for twice)
            k = g_torn.back(), g_torn.pop_back();
            continue;
        }
        ++i;
        if (t < k.next) continue;
        if (k.step >= 9) {
            k.next = t + 0.15;
            if (k.step < 60 && !ENTITY::IS_ENTITY_DEAD(k.e)) k.step++, ENTITY::SET_ENTITY_HEALTH(k.e, 0, p, FALSE, FALSE);
            continue;
        }
        if (k.step == 0) {
            if (!ENTITY::IS_ENTITY_DEAD(k.e)) PED::APPLY_DAMAGE_TO_PED(k.e, 1000, 0, p, FALSE, 0x5595784Fu);
            police::crime(k.e, 3);
            audio::hit(0.9f, 0.7f);
            k.step = cfg.fxBlood > 0.01f ? 1 : 9, k.next = t + 0.03;  // (without blood he only falls)
        } else if (k.step == 1) {  // (asked for together with the limbs, the head stayed on: test 2026-12-23 16:01)
            k.head = gore::cut(k.e, kHead), k.step = 2, k.next = t + 0.12;
        } else {
            const uint64_t off = gore::limbs(k.e);
            const bool ok = gore::cut(k.e, off);
            const auto any = [&](int from) { return (off >> from & 7) != 0; };
            log("phase: he ran through a person: %s: cuts the game took: head %d, arms %d, legs %d%s (%.0f ms, dead %d)", ok ? "fallen apart" : "the game does not cut this one", k.head, any(3) + any(6), ((off & 0xC00) != 0) + ((off & 0x6000) != 0),
                (off & 0x1200) && !(off & 0x4800) ? " (legs only at the hip: a skirt holds them)" : "", (t - k.t) * 1000, ENTITY::IS_ENTITY_DEAD(k.e) != 0);
            k.step = ok || k.step >= 5 ? 9 : k.step + 1, k.next = t + 0.1;
        }
    }
}
}  // namespace
// Running at a door (from collide.cpp): it is as good as not there when the far side is there and nothing meets it any more.
bool lets(const Entity& e, const Vector3& from, float dx, float dy) {
    if (!g_on) return false;
    for (const Door& d : g_doors) {
        if (!d.e.valid() || !same(d.e, e)) continue;
        return d.open;
    }
    (void)from, (void)dx, (void)dy;
    return false;
}
void crossed() { g_passT = now(); }
bool wishes(float& ux, float& uy) { return wants(ux, uy); }
int walkedThrough() { return g_walked; }
float amount() { return g_amt; }
float inside() { return g_in; }
float through() { return clampf(1.f - static_cast<float>(now() - g_passT) / 0.55f, 0.f, 1.f); }
bool door(Leaf& d) {
    if (g_haveLast) d = g_last;
    return g_haveLast;
}
void stop(const char* why) { end(why, now()); }

void tick(const Ped& p, double t, float dt, bool press, bool button) {
    static const uint32_t kCtl[] = {joaat("INPUT_COVER"), joaat("INPUT_MELEE_BLOCK"), joaat("INPUT_CONTEXT_SECONDARY"), joaat("INPUT_WEAPON_SPECIAL_TWO")};
    const bool slow = speedster::mode() != speedster::Off, normal = !slow && cfg.phaseAlways;
    const bool world = cfg.phaseOn && (slow || normal) && move::active() && p.valid();
    const bool well = world && !ENTITY::IS_ENTITY_DEAD(p) && !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) && !PED::IS_PED_RAGDOLL(p) && !PED::IS_PED_SWIMMING(p);
    const Vector3 at = p.valid() ? move::bodyAt(p) : vec(0, 0, 0);
    static Vector3 lastAt{};
    static float pace = 0;
    pace += (std::min(20.f, len2(at.x - lastAt.x, at.y - lastAt.y) / std::max(0.004f, dt)) - pace) * std::min(1.f, dt * 12.f);
    lastAt = at;
    const bool stands = pace < 0.7f || cfg.phaseAlways;  // (whatever his pace)
    // Its button is ours while it could turn this on or off; anywhere else it does what it always does.
    const bool ours = well && (g_on || cfg.phaseAlways || speedster::mode() == speedster::Stand) && (g_on || stands || t - g_offT < 0.5);
    static double coverUntil = 0;
    if (ours) {
        for (const uint32_t c : kCtl) PAD::DISABLE_CONTROL_ACTION(0, c, TRUE);
        if (button || press) coverUntil = t + 0.8;
        if (t < coverUntil && PED::IS_PED_GOING_INTO_COVER(p)) {
            TASK::CLEAR_PED_TASKS(p, TRUE, FALSE);
            log("phase: he was on his way into cover: called off");
        }
    }
    if (press && cfg.phaseOn) {
        if (g_on && !g_leaving) {
            // in the middle of a door: first out of it
            Vector3 to{};
            bool in = false, way = false;
            for (const Door& d : g_doors)
                if (d.e.valid() && d.open && within(d, at, 0.36f)) {
                    in = true;
                    if (wayOut(p, d, at, to)) { way = true; break; }
                }
            if (!in && cars::wayOut(p, at, to)) in = way = true;
            if (in && !way && g_haveSafe) to = g_safe, way = true;
            if (in && way) {
                g_leaving = true, g_leaveT = t, g_leaveFrom = at, g_leaveTo = to;
                log("phase: off in the middle of a door: he slides %.2f m to the free side", len2(to.x - at.x, to.y - at.y));
            } else if (in) log("phase: he is in a door and there is no free side: it stays on"), notify("%s", TRA("msg.phase_no_room", "phasing: no room here, step out of the door first"));
            else end("pressed", t), audio::phase(false), gfx::pulse(0.25f);
        } else if (!g_on && ours && stands) {
            g_on = true, g_leaving = false, g_haveSafe = false, g_passes = 0;
            for (Door& d : g_doors) d = Door{};
            audio::phase(true);
            gfx::pulse(0.5f);
            log("phase: on");
        } else if (!g_on && world) log("phase: pressed, but not now (well %d, mode %d, pace %.1f m/s)", well, speedster::mode(), pace);
    }
    // (1.0.0) In normal time too: whoever he goes through falls apart as in the slowed world. Until he is there they are held.
    const bool shred = g_on && cfg.phaseShred && (!slow || move::worldScale() < 0.6f);
    if (g_on && well && (cfg.phaseShred || cfg.phasePeople)) people(p, at, t, std::max(pace, move::speed()), shred, !slow);
    if (!g_held.empty()) release(t, !g_on || slow);
    if (!g_torn.empty()) fallApart(p, t);
    g_run = move::speed();
    if (g_on && well && cfg.phaseCars) cars::tick(p, at, t, dt, g_run, g_leaving);
    else cars::stop();
    if (g_on && !well) end(world ? "he can't now" : "the slow world is over", t), audio::phase(false);

    // ---- the picture
    const float to = g_on ? 1.f : 0.f;
    g_amt += (to - g_amt) * (1.f - std::exp(-dt * (g_on ? 9.f : 6.f)));
    if (std::fabs(g_amt - to) < 0.01f) g_amt = to;
    float in = 0;

    if (g_on) {
        look(p, at, t);
        float g = 0;
        bool inAny = false;
        for (Door& d : g_doors) {
            if (!d.e.valid()) continue;
            float before, beside;
            if (!read(d) || (place(d, at, before, beside), len2(before, beside) > 6.f + d.wide * 0.5f + g_run * 0.6f) || (t - d.seen > 4.0 && !within(d, at, 2.3f))) {
                letGo(d);
                continue;
            }
            const float early = g_run > 5.f ? g_run * 0.50f : 0.f;
            const bool near_ = within(d, at, 2.2f + early), touching = within(d, at, 0.36f);
            if (near_ && (!touching || !d.open) && t - d.checked > 0.2) {  // (touching: he stood against it when he began to vibrate)
                d.checked = t;
                const char* why = "";
                const bool ok = farSide(p, d, at, why);
                if (ok != d.open || d.told == 0) log("phase: door %016llx %.1f x %.1f x %.1f m, %.2f m before it: %s", static_cast<unsigned long long>(d.model), d.wide, d.half * 2, d.high, before, ok ? "he may go through" : why);
                if (!ok && within(d, at, 0.7f) && t - g_noteT > 4) g_noteT = t, notify("%s", TRA("msg.phase_not_loaded", "phasing: nothing is loaded behind this door yet"));
                d.open = ok, d.told = t;
            }
            if (d.open && near_) {
                collisions(p, d);
                if (const Entity c = move::carrier(); c.valid()) ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(c, d.e, TRUE), ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(d.e, c, TRUE);
                if (!d.held && !ENTITY::_IS_ENTITY_FROZEN(d.e)) ENTITY::FREEZE_ENTITY_POSITION(d.e, TRUE), d.held = true;
                if (within(d, at, kGhost + early * 0.8f)) d.seen = t, solid(d, false);
                else if (!within(d, at, kGhost + 0.15f + early)) solid(d, true);
                if (!g_leaving && g_run < 6.f) g_lead = 0, lead(p, d, at, dt);
            } else if (d.held && !near_) solid(d, true), ENTITY::FREEZE_ENTITY_POSITION(d.e, FALSE), d.held = false;
            if (d.open && touching) {
                inAny = true;
                in = std::max(in, clampf(1.f - (std::fabs(before) - d.half) / 0.36f, 0.f, 1.f));
                g_last.at = d.mid, g_last.n = d.n, g_last.w = d.wide, g_last.h = d.high, g_last.half = d.half;
                g_last.x = vec(at.x - d.n.x * before, at.y - d.n.y * before, at.z);
                g_haveLast = true;
            }
            const float side = before > 0.f ? 1.f : -1.f;
            if (d.side != 0 && side != d.side && within(d, at, 0.5f + g_run * 0.05f) && d.open) {
                g_passT = now(), g_passes++;
                log("phase: through a door (%016llx), at %.2f %.2f %.2f", static_cast<unsigned long long>(d.model), at.x, at.y, at.z);
                audio::phaseThrough();
                gfx::pulse(0.35f);
            }
            d.side = side;
            if (cfg.test && t > d.next && near_ && lab::walking() && beside < d.wide * 0.5f + 0.6f) {
                d.next = t + 0.2;
                log("phase: %.2f before it, %.2f beside, pace %.2f m/s, at %.2f %.2f, leaf turned %.0f, push %.2f, stick %.2f %.2f, ghost %d, frozen %d, open %d", before, beside, pace, at.x, at.y,
                    std::atan2(d.n.y, d.n.x) * 57.29578f, g_lead, PAD::GET_CONTROL_NORMAL(0, joaat("INPUT_MOVE_LR")), PAD::GET_CONTROL_NORMAL(0, joaat("INPUT_MOVE_UD")), d.ghost, ENTITY::_IS_ENTITY_FROZEN(d.e) ? 1 : 0, d.open);
            }
        }
        Leaf leaf;
        if (const float deep = cars::deep(leaf); deep > 0) in = std::max(in, deep), inAny = true, g_last = leaf, g_haveLast = true;
        // never through the floor: firm ground outside of a door is remembered, and he comes back to it
        if (!inAny && collide::ground(at.x, at.y, at.z, at.z - 1.5f, at.z - 1.0f, 0.4f, p, g)) g_safe = at, g_haveSafe = true;
        else if (g_haveSafe && at.z < g_safe.z - 3.5f && collide::underMap(at, p)) {
            log("phase: under the map at %.1f %.1f %.1f: back to %.1f %.1f %.1f", at.x, at.y, at.z, g_safe.x, g_safe.y, g_safe.z);
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, g_safe, FALSE, FALSE, FALSE, 0.f);
            ENTITY::SET_ENTITY_VELOCITY(p, vec(0, 0, 0));
        }
    }
    if (g_leaving && g_on) {
        const float x = clampf(static_cast<float>(t - g_leaveT) / 0.22f, 0.f, 1.f), s = x * x * (3 - 2 * x);
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(g_leaveFrom.x + (g_leaveTo.x - g_leaveFrom.x) * s, g_leaveFrom.y + (g_leaveTo.y - g_leaveFrom.y) * s, g_leaveFrom.z + (g_leaveTo.z - g_leaveFrom.z) * s),
                                            FALSE, FALSE, FALSE, 0.f);
        if (x >= 1.f) end("out of the door", t), audio::phase(false);
    }
    g_in += (in - g_in) * std::min(1.f, dt * 14.f);
    // (He is never made see-through by the game any more: it draws a half solid ped as a grid of dots, the "pixels" of
    // What is soft about him is the doubles' work, see vibe.cpp.)
    audio::phaseAmount(g_amt, g_in);
}

// (tests: every door close by is shut again, to the nearest quarter turn)
void shut() {
    for (Door& d : g_doors) letGo(d);
    const Ped p = me();
    const Vector3 at = move::bodyAt(p);
    for (int i = 0; i < 8; i++) look(p, at, now());
    for (Door& d : g_doors)
        if (d.e.valid()) {
            const float h = ENTITY::GET_ENTITY_HEADING(d.e), q = std::round(h / 1.5707963f) * 1.5707963f;
            ENTITY::SET_ENTITY_HEADING(d.e, q);
            log("phase: door %016llx turned from %.1f to %.1f", static_cast<unsigned long long>(d.model), h * 57.29578f, q * 57.29578f);
            d = Door{};
        }
}

void info(float radius) {
    const Ped p = me();
    const Vector3 at = move::bodyAt(p);
    std::vector<Entity> seen;
    for (int i = 0; i < 72; i++) {
        const float a = 0.0872665f * static_cast<float>(i), ux = std::cos(a), uy = std::sin(a);
        float off = 0;
        for (int k = 0; k < 8 && off < radius; k++) {
            alignas(16) uint64_t hit[2] = {}, end_[2] = {}, normal[2] = {}, ent[2] = {};
            const Vector3 from = vec(at.x + ux * off, at.y + uy * off, at.z);
            const int s = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, vec(at.x + ux * radius, at.y + uy * radius, at.z), 0x1 | 0x10, p, 4);
            if (s <= 0 || vh::invoke<uint32_t>(0xAEF704E212175383ull, s, hit, end_, normal, ent, FALSE) != 2 || !(hit[0] & 0xFF)) break;
            Vector3 w;
            std::memcpy(&w, end_, sizeof w);
            const Entity e{ent[0], ent[1]};
            off += len2(w.x - from.x, w.y - from.y) + 0.06f;
            if (!e.valid() || std::any_of(seen.begin(), seen.end(), [&](const Entity& o) { return same(o, e); })) continue;
            seen.push_back(e);
            const uint64_t m = modelOf(e);
            Vector3 lo, hi;
            if (!box(m, lo, hi)) continue;
            const float x = hi.x - lo.x, y = hi.y - lo.y;
            const bool is = isDoor(m, std::min(x, y), std::max(x, y), hi.z - lo.z, hingeOf(lo, hi));
            if (!is && std::max(x, y) < 0.6f) continue;
            log("doors: %s %016llx%s %.1f x %.1f x %.1f m, hinge %.2f, %.1f m away at %.1f %.1f %.1f, heading to it %.0f, frozen %d", is ? "DOOR" : "    ", static_cast<unsigned long long>(m),
                has(kVaultKeys, m) ? " (vault)" : has(kDoorKeys, m) ? " (by name)" : "", std::max(x, y), std::min(x, y), hi.z - lo.z, hingeOf(lo, hi), len2(w.x - at.x, w.y - at.y), w.x, w.y, w.z,
                dirHeading(ux, uy), static_cast<int>(ENTITY::_IS_ENTITY_FROZEN(e)));
            Door d{};
            d.e = e, d.model = m, d.lo = lo, d.hi = hi;
            if (is && read(d)) log("doors: middle %.2f %.2f %.2f, the way through %.0f, he stands at %.2f", d.mid.x, d.mid.y, d.mid.z, dirHeading(d.n.x, d.n.y), at.z);
        }
    }
    log("doors: %d things within %.0f m, interior %d", static_cast<int>(seen.size()), radius, INTERIOR::GET_INTERIOR_AT_COORDS(at));
}

// (tests: every gate, garage door and barrier about him, behind walls as well; ALL: every door too)
void search(float radius, bool all) {
    const Ped p = me();
    const Vector3 at = move::bodyAt(p);
    std::vector<Entity> seen;
    int n = 0;
    for (int i = 0; i < 480; i++) {
        const float a = 0.0130900f * static_cast<float>(i), ux = std::cos(a), uy = std::sin(a), up = i % 2 ? 0.55f : -0.05f;
        float off = 0;
        for (int k = 0; k < 7 && off < radius; k++) {
            alignas(16) uint64_t hit[2] = {}, end_[2] = {}, normal[2] = {}, ent[2] = {};
            const Vector3 from = vec(at.x + ux * off, at.y + uy * off, at.z + up);
            const int s = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, vec(at.x + ux * radius, at.y + uy * radius, at.z + up), 0x10, p, 4);
            if (s <= 0 || vh::invoke<uint32_t>(0xAEF704E212175383ull, s, hit, end_, normal, ent, FALSE) != 2 || !(hit[0] & 0xFF)) break;
            Vector3 w;
            std::memcpy(&w, end_, sizeof w);
            const Entity e{ent[0], ent[1]};
            off += len2(w.x - from.x, w.y - from.y) + 0.06f;
            if (!e.valid() || std::any_of(seen.begin(), seen.end(), [&](const Entity& o) { return same(o, e); })) continue;
            seen.push_back(e);
            const uint64_t m = modelOf(e);
            const char* what = has(kVaultKeys, m) ? "vault" : has(kBarrierKeys, m) ? "barrier" : has(kGateKeys, m) ? "gate" : has(kGarageKeys, m) ? "garage" : has(kDoorKeys, m) && all ? "door" : nullptr;
            Vector3 lo, hi;
            if (!what || !box(m, lo, hi)) continue;
            Door d{};
            d.e = e, d.model = m, d.lo = lo, d.hi = hi;
            const bool ok = read(d);
            const Vector3 q = ok ? d.mid : ENTITY::GET_ENTITY_COORDS(e, FALSE);
            log("search: %s %016llx %.1f x %.1f x %.1f m, middle %.1f %.1f %.1f, the way through %.0f, frozen %d, %.0f m away", what, static_cast<unsigned long long>(m), std::max(hi.x - lo.x, hi.y - lo.y),
                std::min(hi.x - lo.x, hi.y - lo.y), hi.z - lo.z, q.x, q.y, q.z, ok ? dirHeading(d.n.x, d.n.y) : 999.f, ENTITY::_IS_ENTITY_FROZEN(e) ? 1 : 0, len2(q.x - at.x, q.y - at.y));
            n++;
        }
    }
    log("search: %d of %zu things about %.1f %.1f %.1f", n, seen.size(), at.x, at.y, at.z);
}
// (tests: what is right before him, from the feet to the head, for every kind of thing)
void ahead(float reach) {
    const Ped p = me();
    const Vector3 at = move::bodyAt(p), f = ENTITY::GET_ENTITY_FORWARD_VECTOR(p);
    for (float h = -0.98f; h < 0.95f; h += 0.12f)
        for (const float side : {-0.25f, 0.f, 0.25f}) {
            alignas(16) uint64_t hit[2] = {}, end_[2] = {}, normal[2] = {}, ent[2] = {};
            const Vector3 from = vec(at.x + f.y * side, at.y - f.x * side, at.z + h);
            const int s = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, vec(from.x + f.x * reach, from.y + f.y * reach, from.z), -1, p, 4);
            if (s <= 0 || vh::invoke<uint32_t>(0xAEF704E212175383ull, s, hit, end_, normal, ent, FALSE) != 2 || !(hit[0] & 0xFF)) continue;
            Vector3 w, n;
            std::memcpy(&w, end_, sizeof w), std::memcpy(&n, normal, sizeof n);
            const Entity e{ent[0], ent[1]};
            log("ahead: height %+.2f side %+.2f: %.2f m, normal %.2f %.2f %.2f, %016llx type %d", h, side, len2(w.x - from.x, w.y - from.y), n.x, n.y, n.z, e.valid() ? static_cast<unsigned long long>(modelOf(e)) : 0ull,
                e.valid() ? ENTITY::GET_ENTITY_TYPE(e) : -1);
        }
    log("ahead: done, at %.2f %.2f %.2f", at.x, at.y, at.z);
}

void onUnload() {
    if (g_on) end("unloaded", now());
    release(now(), true);
    g_amt = 0;
}
}  // namespace sf::phase
