// SpeedForce - vibrating through the doors of a vehicle: shut or open, of any kind that has doors.
//
// Where its doors are the vehicle itself tells: the turning point of each is a joint of it ("door_dside_f" and so on), and that
// one stays where it is whether the door is shut, open or gone. Between it and the next one behind it lies the doorway. While
// he goes for a doorway (or for an open leaf that stands in his way) the vehicle and he do not meet at all; what is left of the
// body, bonnet, wings, boot, is then kept solid by hand. Inside he may go from one doorway to any other, never into the bonnet.
#include "phasecars.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "audio.h"
#include "collide.h"
#include "gfx.h"
#include "movement.h"
#include "pose.h"

namespace sf::phase::cars {
namespace {
constexpr float kR = 0.30f;  // half of him
struct Gap { int side = 0; float a = 0, b = 0; };  // -1 left, 1 right: from A to B along it; 0: its back, from A to B across
struct Way {
    Entity e;
    uint64_t model = 0;
    bool soft = false;      // nothing meets it just now, and it is held where it stands
    Entity part[24];        // and what hangs in it: an ambulance's locker is full of things of their own
    int parts = 0, sweep = 0;
    double stuckT = 0, stuckSince = 0;
    float stuckFrom = 0;
    bool slide = false;
    Vector3 lo{}, hi{};
    float hw = 0, front = 0, back = 0;  // half its width at the doors; how way_ one can go inside
    Gap gap[7];
    int n = 0;
    double seen = 0, told = 0;
    bool in = false, ghost = false;
    float side = 1;
    Vector3 was{};
    bool haveWas = false;
    Vector3 place{};  // where it stood a tick ago, and how fast it drives
    double placeT = 0;
    float drives = 0;
};
std::vector<Way> g_ways;
double g_lookT = 0;
int g_passes = 0;
bool g_in = false;
Leaf g_leaf{};
float g_deep = 0;

float len2(float x, float y) { return std::sqrt(x * x + y * y); }
bool dims(uint64_t m, Vector3& lo, Vector3& hi) {
    alignas(16) float a[4] = {}, b[4] = {};
    vh::invoke<void>(0x2FAB58182347222Aull, m, reinterpret_cast<Any>(a), reinterpret_cast<Any>(b));  // GET_MODEL_DIMENSIONS
    lo = vec(a[0], a[1], a[2]), hi = vec(b[0], b[1], b[2]);
    return std::isfinite(hi.x) && hi.x - lo.x > 0.3f && hi.y - lo.y > 0.8f && hi.y - lo.y < 90.f;
}
Vector3 inIt(const Way& w, const Vector3& p) { return ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(w.e, p); }
Vector3 outOf(const Way& w, const Vector3& l) { return ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(w.e, l); }
bool bone(const Entity& e, const char* name, Vector3& l) {
    const int i = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(e, static_cast<int>(joaat(name)));
    if (i < 0) return false;
    l = ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(e, ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(e, i));
    return std::isfinite(l.x) && std::fabs(l.x) < 8.f && std::fabs(l.y) < 45.f;
}
bool read(Way& w) {
    static const char* const kSide[2][3] = {{"door_dside_f", "door_dside_m", "door_dside_r"}, {"door_pside_f", "door_pside_m", "door_pside_r"}};
    w.model = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, w.e);  // GET_ENTITY_MODEL (the SDK reads only half of the key)
    if (!dims(w.model, w.lo, w.hi)) return false;
    float back = 1e9f, front = -1e9f, rear[2] = {0, 0};
    for (int s = 0; s < 2; s++) {
        float y[3], grip[3];
        int k = 0;
        for (int i = 0; i < 3; i++) {
            Vector3 l;
            if (!bone(w.e, kSide[s][i], l) || (s == 0) != (l.x < 0)) continue;
            if (l.y < w.lo.y + 0.95f) { rear[s] = l.x; continue; }  // it hangs at the very back: a van's rear doors
            Vector3 h;  // its handle, if it is shut: the door reaches a hand further back
            std::string grab = kSide[s][i];
            grab.replace(0, 4, "handle");
            grip[k] = bone(w.e, grab.c_str(), h) && std::fabs(h.x) < std::fabs(l.x) + 0.15f && h.y < l.y - 0.4f && h.y > l.y - 1.6f ? h.y - 0.17f : l.y - 1.12f;
            y[k++] = l.y, w.hw = std::max(w.hw, std::fabs(l.x) + 0.06f), front = std::max(front, l.y);
        }
        for (int i = 0; i + 1 < k; i++)
            for (int j = i + 1; j < k; j++)
                if (y[j] > y[i]) std::swap(y[i], y[j]), std::swap(grip[i], grip[j]);
        for (int i = 0; i < k; i++) {
            const float a = std::max(w.lo.y + 0.4f, i + 1 < k ? std::max(y[i + 1], y[i] - 1.60f) : std::min(grip[i], y[i] - 1.00f));
            if (y[i] - a < 0.45f) continue;
            w.gap[w.n++] = {s ? 1 : -1, a, y[i]}, back = std::min(back, a);
        }
    }
    if (rear[0] < -0.35f && rear[1] > 0.35f) {
        w.gap[w.n++] = {0, rear[0], rear[1]}, back = w.lo.y, w.hw = std::max(w.hw, rear[1] + 0.12f);
        if (front < -1e8f) front = w.hi.y - 1.6f;
    }
    w.front = front, w.back = back;
    return w.n > 0;
}
const Gap* through(const Way& w, int side, float at, float room) {
    for (int i = 0; i < w.n; i++)
        if (w.gap[i].side == side && at > w.gap[i].a - room && at < w.gap[i].b + room) return &w.gap[i];
    return nullptr;
}
// Does whoever comes from L along (UX, UY), both in its own measure, meet a doorway first? How far on?
bool meets(const Way& w, const Vector3& l, float ux, float uy, float& way_) {
    if (std::fabs(l.x) < w.hw && l.y < w.front && l.y > w.back) return way_ = 0, true;
    float best = 1e9f;
    bool door = false;
    const auto plane = [&](float d, bool ok) { if (d > -0.3f && d < best) best = d, door = ok; };
    if (std::fabs(ux) > 0.05f && std::fabs(l.x) >= w.hw - 0.05f) {
        const float s = l.x > 0 ? 1.f : -1.f, d = (s * w.hw - l.x) / ux, y = l.y + uy * d;
        if (y > w.lo.y - 0.2f && y < w.hi.y + 0.2f) plane(d, through(w, l.x > 0 ? 1 : -1, y, 0.25f) != nullptr);
    }
    if (std::fabs(uy) > 0.05f) {
        const bool behind = l.y < w.lo.y, before = l.y > w.hi.y;
        if (behind || before) {
            const float d = ((behind ? w.lo.y : w.hi.y) - l.y) / uy, x = l.x + ux * d;
            if (std::fabs(x) < w.hw + 0.2f) plane(d, behind && through(w, 0, x, 0.15f) != nullptr);
        }
    }
    return way_ = best, door && best < 1e8f;
}
bool upright(const Way& w) {
    const Vector3 o = outOf(w, vec(0, 0, 0)), z = outOf(w, vec(0, 0, 1));
    return z.z - o.z > 0.8f;
}
// An open leaf beside him: from its turning point to its handle and a hand further.
bool atLeaf(const Way& w, const Vector3& l) {
    static const char* const kHinge[] = {"door_dside_f", "door_pside_f", "door_dside_r", "door_pside_r"};
    static const char* const kGrip[] = {"handle_dside_f", "handle_pside_f", "handle_dside_r", "handle_pside_r"};
    for (int i = 0; i < 4; i++) {
        Vector3 h, g;
        if (!bone(w.e, kHinge[i], h) || !bone(w.e, kGrip[i], g)) continue;
        if (std::fabs(g.x) < std::fabs(h.x) + 0.22f && g.y > w.lo.y + 0.2f) continue;  // shut
        const float dx = g.x - h.x, dy = g.y - h.y, q = std::max(0.01f, dx * dx + dy * dy), k = clampf(((l.x - h.x) * dx + (l.y - h.y) * dy) / q, 0.f, 1.25f);
        if (len2(l.x - h.x - dx * k, l.y - h.y - dy * k) < 0.95f) return true;
    }
    return false;
}
void apart(const Ped& p, const Entity& e) {
    const Entity c = move::carrier();
    ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(p, e, TRUE), ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(e, p, TRUE);
    if (c.valid()) ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(c, e, TRUE), ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(e, c, TRUE);
}
// Walking, the game itself stops him before a vehicle although the two of them do not meet (test 2026-12-23 18:54: 1 to 4 km/h at the
// door): so for the moment nothing at all meets one that stands, as with the doors of houses, and it is held so that it cannot fall.
void soften(Way& w, bool on) {
    if (on == w.soft) return;
    if (!ENTITY::DOES_ENTITY_EXIST(w.e)) { w.soft = false; return; }
    if (on && ENTITY::GET_ENTITY_SPEED(w.e) > 0.4f) return;
    w.soft = on;
    if (!on) w.parts = 0;
    if (on) ENTITY::FREEZE_ENTITY_POSITION(w.e, TRUE), ENTITY::SET_ENTITY_COLLISION(w.e, FALSE, FALSE, FALSE);
    else ENTITY::SET_ENTITY_COLLISION(w.e, TRUE, TRUE, FALSE), ENTITY::FREEZE_ENTITY_POSITION(w.e, FALSE);
}
// Things that hang in the vehicle, right before him: they and he do not meet either (their own collision stays as it is: switched off and
// on again it threw the ambulance a metre forward, test 2026-12-23 19:03). A few rays a tick, from the feet to the head.
void clearParts(Way& w, const Ped& p, const Vector3& at, float hx, float hy) {
    for (int i = 0; i < 9 && w.parts < 24; i++) {
        const int k = w.sweep = (w.sweep + 1) % 48;
        const float h = -0.95f + 0.12f * (k / 3), side = 0.27f * (k % 3 - 1);
        alignas(16) uint64_t hit[2] = {}, end_[2] = {}, normal[2] = {}, ent[2] = {};
        const Vector3 from = vec(at.x + hy * side - hx * 0.35f, at.y - hx * side - hy * 0.35f, at.z + h);
        const int s = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, vec(from.x + hx * 1.5f, from.y + hy * 1.5f, from.z), -1, p, 4);
        if (s <= 0 || vh::invoke<uint32_t>(0xAEF704E212175383ull, s, hit, end_, normal, ent, FALSE) != 2 || !(hit[0] & 0xFF)) continue;
        const Entity e{ent[0], ent[1]};
        if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e) || ENTITY::GET_ENTITY_TYPE(e) != 3) continue;
        Entity on = e;
        for (int up = 0; up < 3 && on.valid() && !same(on, w.e); up++) on = ENTITY::IS_ENTITY_ATTACHED(on) ? ENTITY::GET_ENTITY_ATTACHED_TO(on) : Entity{};
        if (!on.valid() || !same(on, w.e)) continue;
        w.part[w.parts++] = e;
    }
}
// Something solid right before him that is not of the vehicle: there he stops.
bool otherThing(const Way& w, const Ped& p, const Vector3& at, float ux, float uy) {
    const collide::Face f = collide::solid(vec(at.x, at.y, at.z + 0.1f), vec(ux, uy, 0), 0.40f, p, w.e);
    if (!f.hit) return false;
    for (int i = 0; i < w.parts; i++) if (f.ent.valid() && same(f.ent, w.part[i])) return false;
    Entity on = f.ent;
    for (int up = 0; up < 3 && on.valid() && !same(on, w.e); up++) on = ENTITY::IS_ENTITY_ATTACHED(on) ? ENTITY::GET_ENTITY_ATTACHED_TO(on) : Entity{};
    if (on.valid() && same(on, w.e)) return false;
    static double told = 0;
    if (const double t = now(); cfg.test && t - told > 1.0) told = t, log("phase: something else in the way: %.2f m, %016llx type %d, attached %d, normal %.2f %.2f %.2f", f.dist, f.ent.valid() ? static_cast<unsigned long long>(modelOf(f.ent)) : 0ull, f.ent.valid() ? ENTITY::GET_ENTITY_TYPE(f.ent) : -1, f.ent.valid() ? ENTITY::IS_ENTITY_ATTACHED(f.ent) : 0, f.n.x, f.n.y, f.n.z);
    return true;
}
void light(const Way& w, const Vector3& l, const Gap& g) {
    const Vector3 o = outOf(w, vec(0, 0, 0)), x = outOf(w, g.side ? vec(1, 0, 0) : vec(0, 1, 0));
    const float s = g.side ? static_cast<float>(g.side) * w.hw : 0;
    const float low = w.lo.z + 0.25f, high = std::min(w.hi.z, w.lo.z + 2.3f) - 0.05f, z = (low + high) * 0.5f, m = (g.a + g.b) * 0.5f;
    g_leaf.n = vec(x.x - o.x, x.y - o.y, x.z - o.z);
    g_leaf.at = g.side ? outOf(w, vec(s, m, z)) : outOf(w, vec(m, w.lo.y, z));
    g_leaf.x = g.side ? outOf(w, vec(s, l.y, l.z)) : outOf(w, vec(l.x, w.lo.y, l.z));
    g_leaf.w = g.b - g.a, g_leaf.h = high - low, g_leaf.half = 0.10f;
}
void passed(const Way& w, const Vector3& l, const Gap& g, const char* what, float kmh) {
    light(w, l, g);
    g_passes++;
    log("phase: %s a vehicle's door (%016llx, %s, %.2f along it), %.0f km/h", what, static_cast<unsigned long long>(w.model), g.side < 0 ? "left" : g.side ? "right" : "back", g.side ? l.y : l.x, kmh);
    audio::phaseThrough();
    gfx::pulse(0.35f);
    crossed();
}
void put(const Ped& p, const Way& w, const Vector3& l) { ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, outOf(w, l), FALSE, FALSE, FALSE, 0.f); }
// Seats, lockers and what lies in them push him back out as fast as he is moved, whatever is said about the two of them. So while he is
// moved by hand he is held by hand as well: nothing meets him, and he stands at the height of the ground.
Ped g_byHand{};
void byHand(const Ped& p, bool on) {
    if (on == g_byHand.valid()) return;
    const Ped who = on ? p : g_byHand;
    g_byHand = on ? p : Ped{};
    if (!ENTITY::DOES_ENTITY_EXIST(who)) return;
    ENTITY::SET_ENTITY_COLLISION(who, on ? FALSE : TRUE, on ? FALSE : TRUE, FALSE);
    ENTITY::FREEZE_ENTITY_POSITION(who, on ? TRUE : FALSE);
    if (cfg.test) log("phase: %s", on ? "moved by hand" : "on his own feet again");
}
}  // namespace

bool inside() { return g_in; }
bool busy() {
    for (const Way& w : g_ways) if (w.ghost) return true;
    return false;
}
float deep(Leaf& d) {
    if (g_deep > 0) d = g_leaf;
    return g_deep;
}
void stop() {
    byHand(Ped{}, false);
    for (Way& w : g_ways) soften(w, false);
    g_ways.clear(), g_in = false, g_deep = 0;
}

void tick(const Ped& p, const Vector3& at, double t, float dt, float speed, bool leaving) {
    static std::vector<Entity> near_;
    const float h = ENTITY::GET_ENTITY_HEADING(p), hx = -std::sin(h), hy = std::cos(h);
    if (t - g_lookT > (speed > 8.f ? 0.05 : 0.2)) {
        g_lookT = t;
        near_.clear(), collide::nearby(true, near_);
        for (const Entity& e : near_) {
            if (!ENTITY::DOES_ENTITY_EXIST(e)) continue;
            const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            if (len2(q.x - at.x, q.y - at.y) > 9.f + speed * 0.7f || std::fabs(q.z - at.z) > 5.f) continue;
            bool have = false;
            for (Way& w : g_ways) if (same(w.e, e)) w.seen = t, have = true;
            if (have || g_ways.size() >= 14) continue;
            Way w{};
            w.e = e, w.seen = t;
            read(w);  // (one without doors is remembered too, so that it is not asked again)
            g_ways.push_back(w);
            if (cfg.test && w.n) log("phase: vehicle %016llx: %d doorways, inside from %.2f to %.2f, half width %.2f", static_cast<unsigned long long>(w.model), w.n, w.back, w.front, w.hw);
        }
    }
    g_in = false;
    float deepest = 0;
    bool hand = false;
    for (size_t i = 0; i < g_ways.size();) {
        Way& w = g_ways[i];
        if (!ENTITY::DOES_ENTITY_EXIST(w.e) || (t - w.seen > 2.5 && !w.in)) { soften(w, false); w = g_ways.back(), g_ways.pop_back(); continue; }
        ++i;
        if (!w.n) continue;
        Vector3 l = inIt(w, at);
        const float feet = l.z - 1.0f;
        if (feet > w.hi.z - 0.45f || feet < w.lo.z - 2.2f || !upright(w)) { w.in = w.haveWas = false, soften(w, false); continue; }  // on its roof, or it lies on its side
        const float out = std::max(std::fabs(l.x) - w.hw, std::max(l.y - w.hi.y, w.lo.y - l.y));
        if (out > 3.f + speed * 0.6f) { w.in = w.haveWas = false, soften(w, false); continue; }
        // which way he goes, in its measure
        const Vector3 on = inIt(w, vec(at.x + hx, at.y + hy, at.z));
        const float ux = on.x - l.x, uy = on.y - l.y;
        float way_ = 0;
        const bool towards = meets(w, l, ux, uy, way_) && way_ < 2.0f + speed * 0.45f;
        const int side = l.x > 0 ? 1 : -1;
        const bool before = std::fabs(l.x) < w.hw + 1.3f && through(w, side, l.y, 0.05f), behind = l.y < w.lo.y && l.y > w.lo.y - 1.3f && through(w, 0, l.x, 0.f);
        const bool ghost = w.in || towards || before || behind || atLeaf(w, l);
        if (ghost != w.ghost && cfg.test && t - w.told > 0.3) w.told = t, log("phase: vehicle %016llx: %s (%.2f %.2f, %s)", static_cast<unsigned long long>(w.model), ghost ? "he may go through" : "solid again", l.x, l.y, w.in ? "in it" : towards ? "towards a doorway" : before || behind ? "at a doorway" : "at a leaf");
        w.ghost = ghost;
        const bool slowly = ghost && !leaving && speed <= 6.f && !move::riding();
        if (!slowly || out < 1.6f) soften(w, slowly);
        if (w.soft && out < 1.3f) clearParts(w, p, at, hx, hy);
        for (int k = 0; k < w.parts; k++) if (ENTITY::DOES_ENTITY_EXIST(w.part[k])) apart(p, w.part[k]);
        if (!ghost) { w.haveWas = false; continue; }
        apart(p, w.e);
        const Vector3 c = ENTITY::GET_ENTITY_COORDS(w.e, FALSE);
        if (w.placeT > 0 && t > w.placeT) w.drives += (std::min(60.f, len2(c.x - w.place.x, c.y - w.place.y) / static_cast<float>(t - w.placeT)) - w.drives) * std::min(1.f, dt * 8.f);
        w.place = c, w.placeT = t;
        // At a run the way between two ticks counts, and nothing is put right by hand.
        if (speed > 6.f || w.drives > 4.f || leaving || move::riding()) {
            if (w.haveWas && !leaving) {
                for (int s = -1; s <= 1; s += 2) {
                    const float a = w.was.x - s * w.hw, b = l.x - s * w.hw;
                    if (a * b >= 0 || std::fabs(b - a) < 0.001f) continue;
                    const float y = w.was.y + (l.y - w.was.y) * a / (a - b);
                    if (const Gap* g = through(w, s, y, 0.4f)) passed(w, vec(s * w.hw, y, l.z), *g, a * s > 0 ? "into" : "out of", speed * 3.6f);
                }
            }
            w.in = std::fabs(l.x) < w.hw && l.y > w.back && l.y < w.front;
            w.was = l, w.haveWas = true, w.side = l.x > 0 ? 1.f : -1.f;
            if (w.in) deepest = 1.f;
            continue;
        }
        // Before a body the game itself often holds him, although nothing is there: whoever walks on and gets no nearer for a third of a
        // second is slid on by hand, as in the doors of houses (he stands anyway: there are no steps to stop).
        const Vector3 l0 = l;
        float wx = 0, wy = 0;
        if (out < 0.9f && !leaving && wishes(wx, wy)) {
            const Vector3 g = inIt(w, vec(at.x + wx, at.y + wy, at.z));
            const float vx = g.x - l.x, vy = g.y - l.y, gone = at.x * wx + at.y * wy;
            float far_ = 0;
            const bool goes = w.in || out < kR + 0.12f || (meets(w, l, vx, vy, far_) && far_ < 0.9f);
            if (!goes || t - w.stuckT > 0.3) w.stuckSince = t, w.stuckFrom = gone, w.slide = false;
            w.stuckT = t;
            if (!w.slide && gone - w.stuckFrom > 0.12f) w.stuckSince = t, w.stuckFrom = gone;
            w.stuckFrom = std::min(w.stuckFrom, gone);
            if (goes && t - w.stuckSince > 0.18) {
                if (!w.slide && cfg.test) log("phase: the game holds him at a vehicle: slid on by hand (%.2f %.2f)", l.x, l.y);
                w.slide = true;
            }
            if (w.slide && !otherThing(w, p, at, wx, wy)) l.x += vx * 1.4f * std::min(dt, 0.05f), l.y += vy * 1.4f * std::min(dt, 0.05f);
        } else if (out < kR + 0.12f && w.slide && !leaving) {
            w.stuckT = t;  // he stands in it
        } else {
            w.slide = false;
        }
        if (w.slide) hand = true, byHand(p, true);
        Vector3 to = l;
        const float room = 1.1f * dt;
        if (!w.in) {
            const bool over = std::fabs(l.x) < w.hw + kR && l.y > w.lo.y - kR && l.y < w.hi.y + kR;
            if (over) {
                const Gap* g = through(w, side, l.y, 0.02f);
                const Gap* b = l.y < w.lo.y + 0.4f ? through(w, 0, l.x, 0.f) : nullptr;
                if (b || g) {
                    if (b ? l.y > w.lo.y + 0.05f : std::fabs(l.x) < w.hw - 0.05f) w.in = true, passed(w, l, b ? *b : *g, "into", speed * 3.6f);
                } else {
                    // the solid rest of it: back out the nearest way, and along to the doorway if that is close by
                    const float px = w.hw + kR - std::fabs(l.x), pf = w.hi.y + kR - l.y, pb = l.y - w.lo.y + kR;
                    if (px <= pf && px <= pb) to.x = side * (w.hw + kR);
                    else if (pf < pb) to.y = w.hi.y + kR;
                    else to.y = w.lo.y - kR;
                    for (int k = 0; k < w.n && px <= pf && px <= pb; k++) {
                        if (w.gap[k].side != side) continue;
                        if (l.y > w.gap[k].b && l.y < w.gap[k].b + 0.45f && ux * side < -0.4f) to.y -= room;
                        if (l.y < w.gap[k].a && l.y > w.gap[k].a - 0.45f && ux * side < -0.4f) to.y += room;
                    }
                }
            }
        } else {
            const bool back = l.y < w.lo.y - 0.02f;
            if (back) {
                if (const Gap* b = through(w, 0, l.x, 0.05f)) w.in = false, passed(w, l, *b, "out of", speed * 3.6f);
                else to.y = w.back + 0.12f;
            } else if (std::fabs(l.x) > w.hw + 0.02f) {
                if (const Gap* g = through(w, side, l.y, 0.12f)) w.in = false, passed(w, l, *g, "out of", speed * 3.6f);
                else to.x = side * (w.hw - 0.02f);
            } else if (std::fabs(l.x) > w.hw - 0.40f && !through(w, side, l.y, 0.12f)) {
                // a wall without a doorway: he stops before it, so that nothing of him shows outside
                to.x = side * std::max(w.hw - 0.40f, std::fabs(l.x) - 2.5f * dt);
            }
            if (w.in) {
                const float lo_ = w.back > w.lo.y + 0.1f ? w.back + 0.10f : -1e9f;
                if (l.y > w.front - 0.12f) to.y = w.front - 0.12f;
                else if (l.y < lo_) to.y = lo_;
                // by the wall between two doorways he is led to the nearer one
                if (std::fabs(l.x) > w.hw - 0.35f && ux * side > 0.4f && !through(w, side, l.y, 0.f)) {
                    float best = 9.f, mid = l.y;
                    for (int k = 0; k < w.n; k++)
                        if (w.gap[k].side == side) {
                            const float m = clampf(l.y, w.gap[k].a + 0.1f, w.gap[k].b - 0.1f);
                            if (std::fabs(m - l.y) < best) best = std::fabs(m - l.y), mid = m;
                        }
                    if (best < 1.5f) to.y += clampf(mid - l.y, -room, room);
                }
            }
        }
        if (w.slide) {
            Vector3 q = outOf(w, to);
            float g = 0;
            q.z = collide::ground(q.x, q.y, at.z + 0.2f, at.z - 2.2f, at.z - 1.0f, 0.6f, p, g) ? at.z + clampf(g + 1.0f - at.z, -2.f * dt, 2.f * dt) : at.z;
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, q, FALSE, FALSE, FALSE, 0.f);
        } else if (std::fabs(to.x - l0.x) + std::fabs(to.y - l0.y) > 0.004f) put(p, w, to);
        w.was = to, w.haveWas = true, w.side = static_cast<float>(side);
        // the light in the doorway he stands in
        const float skin = std::fabs(std::fabs(to.x) - w.hw), tail = std::fabs(to.y - w.lo.y);
        if (const Gap* g = through(w, side, to.y, 0.1f); g && skin < 0.40f) deepest = std::max(deepest, 1.f - skin / 0.40f), light(w, to, *g);
        else if (const Gap* b = through(w, 0, to.x, 0.f); b && tail < 0.40f) deepest = std::max(deepest, 1.f - tail / 0.40f), light(w, to, *b);
        else if (w.in) deepest = std::max(deepest, 0.35f);
        if (w.in) g_in = true;
    }
    if (!hand) byHand(p, false);
    g_deep = deepest;
}

// Running at E from ME along (DX, DY): is it a doorway he meets? Then nothing is thrown out of his way.
bool lets(const Entity& e, const Vector3& me0, float dx, float dy) {
    for (const Way& w : g_ways) {
        if (!same(w.e, e) || !w.n) continue;
        const Vector3 a = inIt(w, me0), b = inIt(w, vec(me0.x + dx, me0.y + dy, me0.z));
        float way_ = 0;
        return w.in || meets(w, a, b.x - a.x, b.y - a.y, way_);
    }
    return false;
}

// Out of the vehicle he stands in, to the nearest side with room: by a doorway if it can be, else by any side.
bool wayOut(const Ped& p, const Vector3& at, Vector3& to) {
    for (const Way& w : g_ways) {
        if (!w.n || !ENTITY::DOES_ENTITY_EXIST(w.e)) continue;
        const Vector3 l = inIt(w, at);
        if (std::fabs(l.x) > w.hw + kR || l.y < w.lo.y - kR || l.y > w.hi.y + kR) continue;
        const float s = l.x >= 0 ? 1.f : -1.f;
        const Vector3 c[4] = {vec(s * (w.hw + 0.55f), l.y, l.z), vec(-s * (w.hw + 0.55f), l.y, l.z), vec(l.x, w.lo.y - 0.6f, l.z), vec(l.x, w.hi.y + 0.6f, l.z)};
        for (const Vector3& k : c) {
            const Vector3 q = outOf(w, k);
            float g = 0;
            if (!collide::ground(q.x, q.y, at.z + 0.3f, at.z - 2.2f, at.z - 1.0f, 0.5f, p, g)) continue;
            const float d = len2(q.x - at.x, q.y - at.y);
            if (d < 0.05f) continue;
            const collide::Face f = collide::solid(vec(at.x, at.y, at.z + 0.1f), vec((q.x - at.x) / d, (q.y - at.y) / d, 0), d + 0.25f, p, w.e);
            if (f.hit) continue;
            to = vec(q.x, q.y, g + 1.0f);
            return true;
        }
    }
    return false;
}
int passes() { return g_passes; }
void list(float radius) {
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
    std::vector<Entity> all;
    collide::nearby(true, all);
    for (const Entity& e : all) {
        const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
        if (len2(q.x - at.x, q.y - at.y) > radius) continue;
        Way w{};
        w.e = e;
        const bool ok = read(w);
        const Vector3 o = outOf(w, vec(0, 0, 0)), x = outOf(w, vec(1, 0, 0));
        // "right" as a heading: whoever looks that way looks out of its right side
        log("car: %016llx at %.2f %.2f %.2f, %.1f m away, heading %.0f, right %.0f, box %.2f %.2f %.2f to %.2f %.2f %.2f, half width %.2f, inside %.2f to %.2f, doors %d", static_cast<unsigned long long>(w.model), q.x, q.y, q.z,
            len2(q.x - at.x, q.y - at.y), ENTITY::GET_ENTITY_HEADING(e) * 57.29578f, std::atan2(-(x.x - o.x), x.y - o.y) * 57.29578f, w.lo.x, w.lo.y, w.lo.z, w.hi.x, w.hi.y, w.hi.z, w.hw, ok ? w.back : 0.f, ok ? w.front : 0.f, w.n);
        for (int i = 0; i < w.n; i++) {
            const Gap& g = w.gap[i];
            const Vector3 m = g.side ? outOf(w, vec(g.side * w.hw, (g.a + g.b) * 0.5f, 0)) : outOf(w, vec((g.a + g.b) * 0.5f, w.lo.y, 0));
            log("car:   doorway %s from %.2f to %.2f, middle %.2f %.2f", g.side < 0 ? "left" : g.side ? "right" : "back", g.a, g.b, m.x, m.y);
        }
    }
}
}  // namespace sf::phase::cars
