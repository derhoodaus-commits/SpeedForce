// SpeedForce - what stands in the way.
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "collide.h"
#include "wall.h"
#include "common.h"
#include "movement.h"
#include "police.h"
#include "nav.h"
#include "phase.h"
#include "phasecars.h"
#include "prof.h"

namespace sf::collide {
namespace {
struct Raw { int st = 0; bool hit = false; Vector3 at{}, n{}; Entity e; float d = 0; };
Raw result(int handle, const Vector3& from) {
    Raw r;
    if (handle <= 0) return r.st = -1, r;
    alignas(16) uint64_t hit[2] = {}, end[2] = {}, normal[2] = {}, ent[2] = {};
    r.st = static_cast<int>(vh::invoke<uint32_t>(0xAEF704E212175383ull, handle, hit, end, normal, ent, FALSE));
    if (r.st != 2 || !(hit[0] & 0xFF)) return r;
    r.hit = true;
    std::memcpy(&r.at, end, sizeof(Vector3));
    std::memcpy(&r.n, normal, sizeof(Vector3));
    r.e = Entity{ent[0], ent[1]};
    const float x = r.at.x - from.x, y = r.at.y - from.y, z = r.at.z - from.z;
    r.d = std::sqrt(x * x + y * y + z * z);
    return r;
}
Raw ray(const Vector3& a, const Vector3& b, int flags, const Ped& skip, int opt = 7) {
    return result(SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(a, b, flags, skip, opt), a);
}
bool dims(const Entity& e, Vector3& lo, Vector3& hi, uint64_t* model) {
    if (!e.valid()) return false;
    const uint64_t m = modelOf(e);  // the 64-bit key: with the 32-bit hash the game answers nothing
    if (model) *model = m;
    alignas(16) float a[8] = {}, b[8] = {};
    vh::invoke<void>(0x2FAB58182347222Aull, m, reinterpret_cast<Any>(a), reinterpret_cast<Any>(b));  // GET_MODEL_DIMENSIONS
    lo = vec(a[0], a[1], a[2]), hi = vec(b[0], b[1], b[2]);
    return std::isfinite(hi.x) && hi.x - lo.x > 0.001f && hi.x - lo.x < 500.f;
}
struct Pending { int h[3]; Vector3 from; int ticks; double t0; } g_pend{};

// ---- what a thing is (0.12.0). The game marks what a ray meets: 0x1 the map (ground, buildings, walls), 0x2 vehicles,
// 0x4 and 0x8 people, 0x10 things, 0x100 leaves (measured with "around" at eight places, 2026-12-22). What a thing is
// good for is told by its model's size, once per model: a bin, a chair, a parasol flies away; a door leaf is passed; a
// fence panel, a barrier, a container is a wall. A trunk is marked as a thing like any other: it is a plant's when the
// same thing has leaves further up. In doubt: a wall.
constexpr int kMap = 0x1, kCars = 0x2, kPeople = 0x4 | 0x8, kThings = 0x10, kLeaves = 0x100;
struct Model {
    Kind kind = Wall;
    float w = 0, l = 0, h = 0;
    int plantTries = 0;
    int seen = 0;
};
std::unordered_map<uint64_t, Model> g_models;
bool hasLeaves(const Entity& e, const Vector3& at) {
    const Ped p = me();
    for (float h : {1.0f, 2.5f, 4.5f, 7.0f, 10.f})
        for (int d = 0; d < 4; d++) {
            const float ux = d == 0 ? 1.f : d == 1 ? -1.f : 0.f, uy = d == 2 ? 1.f : d == 3 ? -1.f : 0.f;
            const Raw r = ray(vec(at.x + ux * 5.f, at.y + uy * 5.f, at.z + h), vec(at.x - ux, at.y - uy, at.z + h), kLeaves, p);
            if (r.hit && r.e.valid() && same(r.e, e)) return true;
        }
    const Raw up = ray(vec(at.x, at.y, at.z + 20.f), vec(at.x, at.y, at.z + 0.2f), kLeaves, p);
    return up.hit && up.e.valid() && same(up.e, e);
}
// A railing is a few thin bars to a ray: one at 0.95 m saw its handrail, and a hand higher or lower everything went between
// the bars (beach town, 2026-12-22 09:35, twice through it). So fences and railings that have been met once are remembered
// and stand as a whole, by their model's size. Only slim, low, straight ones: what is higher can have a gate in it.
struct Fence {
    Entity e;
    Vector3 o, x, y, z, lo, hi;
    double read = 0, met = 0;
};
Fence g_fences[12];
bool readFence(Fence& f) {
    if (!dims(f.e, f.lo, f.hi, nullptr)) return false;
    f.o = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(f.e, vec(0, 0, 0));
    Vector3* ax[3] = {&f.x, &f.y, &f.z};
    for (int i = 0; i < 3; i++) {
        const Vector3 p = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(f.e, vec(i == 0 ? 1.f : 0.f, i == 1 ? 1.f : 0.f, i == 2 ? 1.f : 0.f));
        *ax[i] = vec(p.x - f.o.x, p.y - f.o.y, p.z - f.o.z);
        const float l = ax[i]->x * ax[i]->x + ax[i]->y * ax[i]->y + ax[i]->z * ax[i]->z;
        if (!(l > 0.9f && l < 1.1f)) return false;
    }
    f.read = now();
    return true;
}
void metFence(const Entity& e) {
    const double t = now();
    Fence* put = &g_fences[0];
    for (Fence& f : g_fences) {
        if (f.met > 0 && same(f.e, e)) {
            f.met = t;
            return;
        }
        if (f.met < put->met) put = &f;
    }
    put->e = e, put->met = t;
    if (!readFence(*put)) put->met = 0;
}
// The nearest of them on the ray, from outside it.
bool fenceOn(const Vector3& a, const Vector3& u, float len, Face& out) {
    const double t = now();
    bool any = false;
    for (Fence& f : g_fences) {
        if (f.met <= 0) continue;
        const float ax = a.x - f.o.x, ay = a.y - f.o.y, az = a.z - f.o.z;
        const float d2 = ax * ax + ay * ay + az * az;
        if (d2 > 90.f * 90.f || t - f.met > 30.0) {
            if (d2 > 200.f * 200.f || t - f.met > 30.0) f.met = 0;
            continue;
        }
        if (t - f.read > 0.4 && (!ENTITY::DOES_ENTITY_EXIST(f.e) || !readFence(f))) {  // (a car can carry it away)
            f.met = 0;
            continue;
        }
        const float o[3] = {ax * f.x.x + ay * f.x.y + az * f.x.z, ax * f.y.x + ay * f.y.y + az * f.y.z, ax * f.z.x + ay * f.z.y + az * f.z.z};
        const float r[3] = {u.x * f.x.x + u.y * f.x.y + u.z * f.x.z, u.x * f.y.x + u.y * f.y.y + u.z * f.y.z, u.x * f.z.x + u.y * f.z.y + u.z * f.z.z};
        const float lo[3] = {f.lo.x, f.lo.y, f.lo.z}, hi[3] = {f.hi.x, f.hi.y, f.hi.z};
        float in = -1e9f, away = 1e9f, sg = 0;
        int axis = -1;
        bool miss = false;
        for (int i = 0; i < 3 && !miss; i++) {
            if (std::fabs(r[i]) < 1e-5f) {
                miss = o[i] < lo[i] || o[i] > hi[i];
                continue;
            }
            float t0 = (lo[i] - o[i]) / r[i], t1 = (hi[i] - o[i]) / r[i];
            if (t0 > t1) std::swap(t0, t1);
            if (t0 > in) in = t0, axis = i, sg = r[i] > 0 ? -1.f : 1.f;
            away = std::min(away, t1);
            miss = in > away;
        }
        if (miss || axis < 0 || axis == 2 || in < 0 || in > len || (any && in >= out.dist)) continue;
        const Vector3& n = axis == 0 ? f.x : f.y;
        any = true;
        out.hit = out.haveN = out.fence = true;
        out.dist = in, out.at = vec(a.x + u.x * in, a.y + u.y * in, a.z + u.z * in), out.n = vec(n.x * sg, n.y * sg, n.z * sg), out.ent = f.e;
    }
    return any;
}
}  // namespace

const char* kindName(Kind k) {
    static const char* n[] = {"nothing", "wall", "door", "thing", "post", "plant", "vehicle", "person"};
    return n[k];
}
bool sizeOf(const Entity& e, float& l, float& w, float& h) {
    if (!e.valid() || !ENTITY::IS_ENTITY_AN_OBJECT(e)) return false;
    const auto it = g_models.find(modelOf(e));
    if (it == g_models.end() || it->second.h <= 0.f) return false;
    l = it->second.l, w = it->second.w, h = it->second.h;
    return true;
}
Kind kindOf(const Entity& e, const Vector3& at) {
    if (!e.valid()) return Wall;
    if (ENTITY::IS_ENTITY_A_VEHICLE(e)) return Car;
    if (ENTITY::IS_ENTITY_A_PED(e)) return Person;
    if (!ENTITY::IS_ENTITY_AN_OBJECT(e)) return Wall;
    const uint64_t key = modelOf(e);
    Model& m = g_models[key];
    if (m.seen++ == 0) {
        Vector3 lo{}, hi{};
        const bool have = dims(e, lo, hi, nullptr);
        const float x = hi.x - lo.x, y = hi.y - lo.y;
        m.w = std::min(x, y), m.l = std::max(x, y), m.h = hi.z - lo.z;
        const bool frozen = ENTITY::_IS_ENTITY_FROZEN(e) != FALSE;
        if (!have) m.kind = Wall;
        else if (phase::isDoor(key, m.w, m.l, m.h, 1.f)) m.kind = Door;  // by its name, whatever its size: vault doors, gates of a hall
        else if (m.w <= 0.6f && m.l >= 0.6f && m.l <= 1.75f && m.h >= 1.8f && m.h <= 3.3f) m.kind = Door;
        else if (m.l <= 1.0f && m.h <= 3.6f) m.kind = Thing;
        else if (m.l <= 1.2f) m.kind = Post;
        else if (frozen) m.kind = Wall;
        else if (m.w <= 0.6f && m.h >= 0.6f) m.kind = Wall;  // a fence panel, a barrier
        else if (m.l <= 2.9f && m.h <= 3.6f) m.kind = Thing;
        else m.kind = Wall;
        if (cfg.test) log("kind: model %016llx %.1f x %.1f x %.1f m high%s: %s (at %.1f %.1f %.1f)", static_cast<unsigned long long>(key), m.l, m.w, m.h, frozen ? ", frozen" : "", kindName(m.kind), at.x, at.y, at.z);
    }
    if (m.kind == Wall && m.plantTries < 3) {
        m.plantTries++;
        if (hasLeaves(e, at)) {
            m.kind = Plant;
            if (cfg.test) log("kind: model %016llx is a plant (it has leaves)", static_cast<unsigned long long>(key));
        } else if (m.h > 3.6f && m.w <= 4.5f) {  // (0.13.0: not a leaf of a drawbridge, 31 x 28 x 7 m with its railings)
            // a lamp post, a sign on a pole: big as a whole, but nothing a hand's width beside where he meets it
            const Vector3 a = vec(at.x, at.y, at.z);
            bool slim = true;
            for (int d = 0; d < 4 && slim; d++) {
                const float ux = d == 0 ? 1.f : d == 1 ? -1.f : 0.f, uy = d == 2 ? 1.f : d == 3 ? -1.f : 0.f;
                const Raw r = ray(vec(a.x + ux * 0.9f, a.y + uy * 0.9f, a.z), vec(a.x + ux * 0.7f, a.y + uy * 0.7f, a.z), kThings, me(), 4);
                const Raw s = ray(vec(a.x + ux * 0.9f - uy * 0.9f, a.y + uy * 0.9f + ux * 0.9f, a.z), vec(a.x + ux * 0.9f + uy * 0.9f, a.y + uy * 0.9f - ux * 0.9f, a.z), kThings, me(), 4);
                if ((r.hit && same(r.e, e)) || (s.hit && same(s.e, e))) slim = false;
            }
            if (slim) {
                m.kind = Post;
                if (cfg.test) log("kind: model %016llx is a post", static_cast<unsigned long long>(key));
            }
        }
    }
    if (m.kind == Wall && m.w <= 0.6f && m.l >= 1.2f && m.l <= 9.f && m.h >= 0.6f && m.h <= 1.6f) metFence(e);
    return m.kind;
}

// Is the first thing (not his own guns, nor small stuff) on the way a door?
bool doorAhead(const Vector3& a, const Vector3& u, float len, const Ped& p, const Entity& carrier) {
    prof::Scope timed(prof::pProbes);
    const Vector3 to = vec(a.x + u.x * len, a.y + u.y * len, a.z + u.z * len);
    float off = 0;
    for (int i = 0; i < 6 && off < len - 0.02f; i++) {
        const Raw r = ray(vec(a.x + u.x * off, a.y + u.y * off, a.z + u.z * off), to, kMap | kThings, p, 4);
        if (!r.hit || !r.e.valid()) return false;
        const bool ours = same(r.e, carrier) || same(r.e, p) || ENTITY::IS_ENTITY_ATTACHED_TO_ENTITY(r.e, p);
        if (!ours) {
            const Kind k = kindOf(r.e, r.at);
            if (k == Door) return !phase::isVault(modelOf(r.e));  // (a vault's door: only vibrating, even if the game left it unlocked)
            if (k == Wall) return false;
        }
        off += r.d + (ours ? 0.2f : 0.1f);
    }
    return false;
}
// The first solid thing on the way from A along U (a unit vector) for LEN metres. What is not solid is passed; loose
// things on the way are put into TOUCHED.
Face solid(const Vector3& a, const Vector3& u, float len, const Ped& p, const Entity& carrier, std::vector<Touch>* touched) {
    prof::Scope timed(prof::pProbes);
    Face f;
    float off = 0;
    Entity last{};
    Face fence;
    if (std::fabs(u.z) < 0.7f && fenceOn(a, u, len, fence)) len = fence.dist;
    const Vector3 to = vec(a.x + u.x * len, a.y + u.y * len, a.z + u.z * len);
    for (int i = 0; i < 18 && off < len - 0.02f; i++) {
        const Raw r = ray(vec(a.x + u.x * off, a.y + u.y * off, a.z + u.z * off), to, kMap | kThings, p, 4);
        if (!r.hit) break;
        const float d = off + r.d;
        Kind k = Wall;
        if (r.e.valid()) {
            if (same(r.e, carrier) || same(r.e, p) || ENTITY::IS_ENTITY_ATTACHED_TO_ENTITY(r.e, p)) {
                off = d + 0.2f;
                continue;
            }
            k = kindOf(r.e, r.at);
            // (0.14.0) A door is as solid as a wall, a vault's too, unless he vibrates (user, 2026-12-23: he ran through a closed one)
            if (k == Door && cfg.doorsSolid && !(phase::active() && (move::handsOff() || phase::lets(r.e, a, u.x, u.y)))) k = Wall;
            if (k == Thing && u.z < -0.7f && g_models[modelOf(r.e)].h < 0.35f) k = Wall;
        }
        if (k != Wall) {
            if (touched && (k == Thing || k == Car || k == Person)) touched->push_back({r.e, k, d, r.at});
            // (Only just into it: a ray that starts inside a thing no longer sees that thing. A quarter of a metre further on
            // it started inside the fence whose post this was, and the fence was not there: endurance run 2026-12-22 09:22.)
            off = d + (k == Plant ? 0.4f : last.valid() && same(last, r.e) ? 0.12f : 0.03f);
            last = r.e;
            continue;
        }
        f.hit = true, f.dist = d, f.at = r.at, f.n = r.n, f.ent = r.e;
        const float nl = std::sqrt(r.n.x * r.n.x + r.n.y * r.n.y + r.n.z * r.n.z);
        f.haveN = nl > 0.5f;
        return f;
    }
    return fence.hit ? fence : f;
}
// A ray that begins inside a thing does not see it. So each way is looked along twice, from outside to him and back: a thing met
// on the way in, but not on the way out, is all round him; one met less than a body's width from him touches him.
void inside(const Vector3& feet, const Ped& p, const Entity& carrier, std::vector<Touch>& out) {
    prof::Scope timed(prof::pProbes);
    constexpr float kFar = 1.6f, kBody = 0.42f;
    for (int i = 0; i < 12; i++) {
        const float a = static_cast<float>(i) * 0.5235988f, ux = std::cos(a), uy = std::sin(a);
        for (float z : {0.25f, 0.7f, 1.2f, 1.7f}) {
            const Vector3 c = vec(feet.x, feet.y, feet.z + z), outer = vec(c.x + ux * kFar, c.y + uy * kFar, c.z);
            float off = 0;
            Entity seen[4];
            float at[4] = {};
            int n = 0;
            for (int k = 0; k < 6 && n < 4 && off < kFar - 0.05f; k++) {
                const Raw r = ray(vec(outer.x - ux * off, outer.y - uy * off, outer.z), c, kThings, p, 4);
                if (!r.hit) break;
                off += r.d + 0.05f;
                if (!r.e.valid() || same(r.e, carrier) || same(r.e, p)) continue;
                bool had = false;
                for (int j = 0; j < n; j++) had = had || same(seen[j], r.e);
                if (!had) seen[n] = r.e, at[n++] = kFar - (off - 0.05f);
            }
            for (int j = 0; j < n; j++) {
                bool have = false;
                for (const Touch& t : out) have = have || same(t.e, seen[j]);
                if (have) continue;
                bool touches = at[j] < kBody;
                if (!touches) {
                    float o = 0;
                    bool met = false;
                    for (int k = 0; k < 6 && !met && o < kFar; k++) {
                        const Raw r = ray(vec(c.x + ux * o, c.y + uy * o, c.z), outer, kThings, p, 4);
                        if (!r.hit) break;
                        met = r.e.valid() && same(r.e, seen[j]);
                        o += r.d + 0.05f;
                    }
                    touches = !met;
                }
                if (!touches) continue;
                const Kind kind = kindOf(seen[j], c);
                if (kind != Wall) out.push_back({seen[j], kind, at[j], c});
            }
        }
    }
}
// Vehicles and people on the way.
void loose(const Vector3& a, const Vector3& u, float len, const Ped& p, const Entity& carrier, std::vector<Touch>& touched) {
    prof::Scope timed(prof::pProbes);
    float off = 0;
    const Vector3 to = vec(a.x + u.x * len, a.y + u.y * len, a.z + u.z * len);
    for (int i = 0; i < 5 && off < len - 0.02f; i++) {
        const Raw r = ray(vec(a.x + u.x * off, a.y + u.y * off, a.z + u.z * off), to, kCars | kPeople, p, 4);
        if (!r.hit || !r.e.valid()) return;
        off += r.d + 0.5f;
        if (same(r.e, carrier) || same(r.e, p)) continue;
        touched.push_back({r.e, ENTITY::IS_ENTITY_A_VEHICLE(r.e) ? Car : Person, off - 0.5f, r.at});
    }
}
// The ground under a point: the map and what is built on it; no people, no vehicles, no leaves, nothing loose, and no thing
// that rises over LEVEL by more than RISE.
bool ground(float x, float y, float top, float bottom, float level, float rise, const Ped& p, float& gz, float* nz) {
    prof::Scope timed(prof::pProbes);
    // The map first, by itself. (Looked for together, a flat thing or low leaves on the ground hid it: the next ray began a hand
    // below what was met, and so below the ground, and there was "no ground at all" for a moment, tests 2026-12-22.)
    const Raw m = ray(vec(x, y, top), vec(x, y, bottom), kMap, p, 4);
    const bool have = m.hit;
    if (have) {
        gz = m.at.z;
        if (nz) *nz = m.n.z;
        bottom = m.at.z + 0.01f;
    }
    for (int i = 0; i < 8 && top > bottom; i++) {  // and what stands on it and carries him: a container, a ramp, a plank
        const Raw r = ray(vec(x, y, top), vec(x, y, bottom), kThings, p, 4);
        if (!r.hit) break;
        if (r.e.valid()) {
            const Kind k = ENTITY::IS_ENTITY_AN_OBJECT(r.e) ? kindOf(r.e, r.at) : Car;
            const bool flat = k == Thing && g_models[modelOf(r.e)].h < 0.35f;  // a plank, a manhole cover: he stands on it
            if ((k != Wall && !flat) || r.at.z > level + rise) {
                top = r.at.z - (k == Plant ? 0.4f : 0.12f);
                continue;
            }
        }
        gz = r.at.z;
        if (nz) *nz = r.n.z;
        return true;
    }
    return have;
}
bool hedge(const Vector3& feet, float dx, float dy, float slope, float len, const Ped& p, Hedge& out) {
    prof::Scope timed(prof::pProbes);
    float off = 0.4f;
    for (int i = 0; i < 4 && off < len; i++) {
        const Raw r = ray(vec(feet.x + dx * off, feet.y + dy * off, feet.z + slope * off + 0.5f), vec(feet.x + dx * len, feet.y + dy * len, feet.z + slope * len + 0.5f), kLeaves, p);
        if (!r.hit) return false;
        const float d = off + r.d;
        off = d + 1.5f;
        const float gz = feet.z + slope * d;
        auto topAt = [&](float ahead, float side) {
            const float x = r.at.x + dx * ahead + dy * side, y = r.at.y + dy * ahead - dx * side;
            const Raw t = ray(vec(x, y, gz + 7.f), vec(x, y, gz + 0.3f), kLeaves, p);
            return t.hit ? t.at.z - gz : 0.f;
        };
        const float h = topAt(0.45f, 0.f);
        if (h < 0.5f || h > 4.2f) continue;  // a tree's crown over it reaches higher: passed, not hopped over
        const float l = topAt(0.45f, -0.9f), q = topAt(0.45f, 0.9f);
        if (std::fabs(l - h) > 0.45f || std::fabs(q - h) > 0.45f) continue;  // a round bush
        float thick = 0.45f, top = std::max(h, std::max(l, q));
        while (thick < 4.5f) {
            const float n = topAt(thick + 0.5f, 0.f);
            if (n < 0.5f) break;
            top = std::max(top, n);
            thick += 0.5f;
        }
        if (thick > 4.f || top > 4.2f) continue;  // a thicket
        // (0.13.0) A wall or a crash barrier before it, in it or right behind it: that stays in the way, no leap carries him over it.
        // (Beside the coast road he went over the barrier that way at 700 km/h, test 2026-12-22.)
        const float ul = std::sqrt(1.f + slope * slope);
        for (float h2 : {0.40f, 0.52f, 0.64f, 0.95f}) {
            const Face w = solid(vec(feet.x, feet.y, feet.z + h2), vec(dx / ul, dy / ul, slope / ul), d + thick + 1.5f, p, Entity{});
            if (!w.hit || (w.haveN && std::fabs(w.n.z) > 0.5f)) continue;
            float g = 0;  // (higher over the ground before it than any kerb)
            if (!ground(w.at.x - dx * 0.35f, w.at.y - dy * 0.35f, w.at.z + 0.3f, w.at.z - 1.6f, 1e9f, 0, p, g) || w.at.z - g > 0.34f) return false;
        }
        out = {d, top, thick};
        return true;
    }
    return false;
}
// The lowest surface of the map over a place under it, where he belongs.
bool surfaceOver(const Vector3& at, const Ped& p, float& z) {
    bool have = false;
    float top = at.z + 400.f;
    for (int i = 0; i < 12; i++) {
        const Raw r = ray(vec(at.x, at.y, top), vec(at.x, at.y, at.z + 0.3f), kMap, p, 4);
        if (!r.hit) break;
        have = true, z = r.at.z, top = r.at.z - 0.3f;
    }
    return have;
}
// Under the map: nothing at all below him, no water over him, and the map's own ground or building above.
bool underMap(const Vector3& at, const Ped& p) {
    if (ray(vec(at.x, at.y, at.z + 0.5f), vec(at.x, at.y, at.z - 500.f), kMap | kThings, p, 4).hit) return false;
    const Raw up = ray(vec(at.x, at.y, at.z + 400.f), vec(at.x, at.y, at.z + 0.8f), kMap, p, 4);
    if (!up.hit) return false;
    float w = 0;
    return !(nav::waterAt(at.x, at.y, at.z, w, false) && w > at.z - 1.f && w > up.at.z);
}

// ---- what he runs into flies away (3e): thrown along his way, a little to the side it stood on, and up
namespace {
struct Thrown {
    Entity e;
    Kind kind;
    Vector3 v;
    double t0;
    int hp;      // a person's health before the knock-out (it drops it to 10): given back
    bool down;
    double fall = 0;  // how long it has flown, how long he has been down, in the world's time
};
std::vector<Thrown> g_thrown;
int g_knocks[8];
}  // namespace
int knocks(Kind k) { return g_knocks[k]; }
// Somebody of the street, not a mission's or a scene's person (as Kerosene tells them apart): only those are knocked down.
bool g_anyone = false;  // tests: the tests' own people count as well
static bool street(const Entity& e) {
    if (g_anyone && cfg.test) return true;
    const uint32_t pop = static_cast<uint32_t>(ENTITY::GET_ENTITY_POPULATION_TYPE(e));
    return pop >= 1 && pop <= 6;  // (6: the people walking the streets here, seen 2026-12-22)
}
void knock(const Touch& c, const Vector3& me0, float dx, float dy, float speed, double t) {
    if (!cfg.knockOn || !c.e.valid() || !ENTITY::DOES_ENTITY_EXIST(c.e)) return;
    if ((c.kind == Car && !cfg.knockCars) || (c.kind == Person && !cfg.knockPeople)) return;
    if (c.kind == Car && phase::active() && cfg.phaseCars && phase::cars::lets(c.e, me0, dx, dy)) return;  // (through its doors)
    if (c.kind == Person && phase::active() && cfg.phasePeople) return;  // vibrating he goes through them
    for (const Thrown& o : g_thrown)
        if (same(o.e, c.e)) return;
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(c.e, FALSE);
    const float side = clampf((at.x - me0.x) * dy - (at.y - me0.y) * dx, -1.f, 1.f);  // > 0: to his right
    const float cap = (c.kind == Car ? 13.f : c.kind == Person ? 15.f : 28.f) * cfg.knockStrength;
    const float s = std::min(speed * (c.kind == Person ? 0.9f : 1.1f) + 2.f, cap);
    const float up = c.kind == Car ? 1.0f + s * 0.16f : 1.5f + s * 0.28f, sd = side * s * (c.kind == Car ? 0.45f : 0.30f);
    Thrown o{c.e, c.kind, vec(dx * s + dy * sd, dy * s - dx * sd, up), t, 0, false};
    if (c.kind == Person) {
        if (PED::IS_PED_IN_ANY_VEHICLE(c.e, FALSE, FALSE, FALSE) || PED::IS_PED_A_PLAYER(c.e) || !street(c.e)) return;
        if (!PED::IS_PED_DEAD_OR_DYING(c.e, TRUE) && !PED::IS_PED_RAGDOLL(c.e)) {
            o.hp = ENTITY::GET_ENTITY_HEALTH(c.e);
            PED::SET_PED_CAN_RAGDOLL(c.e, TRUE);
            if (o.hp > 10) {
                TASK::TASK_KNOCKED_OUT(c.e, 0, FALSE);  // a ragdoll at once (Kerosene's Super Punch does it this way)
                ENTITY::SET_ENTITY_HEALTH(c.e, o.hp, Entity{}, FALSE, FALSE);
                o.down = true;
            }
        }
    } else {
        if (c.kind == Thing) ENTITY::FREEZE_ENTITY_POSITION(c.e, FALSE);
        ENTITY::SET_ENTITY_DYNAMIC(c.e, TRUE);
        PHYSICS::ACTIVATE_PHYSICS(c.e);
    }
    ENTITY::SET_ENTITY_VELOCITY(c.e, o.v);
    if (c.kind == Thing) ENTITY::SET_ENTITY_ANGULAR_VELOCITY(c.e, vec(-dy * 6.f, dx * 6.f, side * 5.f));
    g_knocks[c.kind]++;
    if (g_thrown.size() < 64) g_thrown.push_back(o);
    if (c.kind == Person) police::crime(c.e, 1);
    if (cfg.test) log("knock: a %s (%016llx) %.1f m ahead at %.0f km/h: thrown at %.0f m/s", kindName(c.kind), static_cast<unsigned long long>(modelOf(c.e)), c.dist, speed * 3.6f, s);
}
void fling(const Entity& e, bool car, const Vector3& v, bool spare) {
    if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) return;
    for (size_t i = 0; i < g_thrown.size(); i++)
        if (same(g_thrown[i].e, e)) {
            g_thrown[i] = g_thrown.back(), g_thrown.pop_back();
            break;
        }
    Thrown o{e, car ? Car : Person, v, now(), 0, false};
    if (car) {
        ENTITY::SET_ENTITY_DYNAMIC(e, TRUE);
        PHYSICS::ACTIVATE_PHYSICS(e);
    } else if (!PED::IS_PED_DEAD_OR_DYING(e, TRUE)) {
        const int hp = ENTITY::GET_ENTITY_HEALTH(e);
        PED::SET_PED_CAN_RAGDOLL(e, TRUE);
        if (hp > 10) {
            TASK::TASK_KNOCKED_OUT(e, 0, FALSE);
            ENTITY::SET_ENTITY_HEALTH(e, hp, Entity{}, FALSE, FALSE);
            if (spare) o.hp = hp, o.down = true;
        }
    }
    ENTITY::SET_ENTITY_VELOCITY(e, v);
    g_knocks[o.kind]++;
    if (g_thrown.size() < 64) g_thrown.push_back(o);
}
void tick(double t) {
    // (0.13.0) In the slow world a person needs ten times as long to fall. With 2.5 seconds of real time he was called back to
    // his feet a quarter of a second into his fall, and stood upright in the air (user 2026-12-22).
    static double last = 0;
    const double passed = clampf(static_cast<float>(t - last), 0.f, 0.2f) * move::worldScale();
    last = t;
    for (size_t i = 0; i < g_thrown.size();) {
        Thrown& o = g_thrown[i];
        const bool there = o.e.valid() && ENTITY::DOES_ENTITY_EXIST(o.e);
        const double age = t - o.t0;
        o.fall += passed;
        if (there && age < 0.15 && age > 0.001) ENTITY::SET_ENTITY_VELOCITY(o.e, vec(o.v.x, o.v.y, o.v.z - 9.81f * static_cast<float>(o.fall)));
        if (there && o.down) {
            const bool alive = !PED::IS_PED_DEAD_OR_DYING(o.e, TRUE);
            if (alive && ENTITY::GET_ENTITY_HEALTH(o.e) <= 10 && o.hp > 10) ENTITY::SET_ENTITY_HEALTH(o.e, o.hp, Entity{}, FALSE, FALSE);
            if (o.fall > 2.5) {
                if (alive) TASK::CLEAR_PED_TASKS(o.e, FALSE, FALSE);
                o.down = false;
            }
        }
        if (!there || (age > (o.kind == Person ? 3.0 : 1.2) && !o.down)) {
            g_thrown[i] = g_thrown.back();
            g_thrown.pop_back();
        } else ++i;
    }
}
void unload() {
    for (const Thrown& o : g_thrown)
        if (o.down && o.e.valid() && ENTITY::DOES_ENTITY_EXIST(o.e) && !PED::IS_PED_DEAD_OR_DYING(o.e, TRUE)) {
            if (o.hp > 10) ENTITY::SET_ENTITY_HEALTH(o.e, o.hp, Entity{}, FALSE, FALSE);
            TASK::CLEAR_PED_TASKS(o.e, FALSE, FALSE);
        }
    g_thrown.clear();
}

namespace {
struct Ref {
    bool dead = false;
    bool have = false;
    Vector3 at{}, at2{};
    double t = 0, t0 = 0, airT = 0, skip = 0, nextUnder = 0;
    float airZ = 0, way = 0, airWay = 0, top = 0, winWay = 0;
    double winT = 0;  // the top speed is a mean over half a second: from tick to tick the game's uneven frames say 900 km/h at 500
    int through = 0, air = 0, under = 0, rescued = 0, jumps = 0;
    bool said = false;
} R;
}  // namespace
char g_trail[8][220];
int g_trailN = 0;
void trail(const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vsnprintf(g_trail[g_trailN++ % 8], sizeof g_trail[0], fmt, a);
    va_end(a);
}
static void trailOut() {
    for (int i = std::max(0, g_trailN - 6); i < g_trailN; i++) log("  trail %s", g_trail[i % 8]);
    g_trailN = 0;
}
void expectJump() { R.skip = now() + 2.0, R.have = false; }
void watchAgain() { R.skip = 0, R.have = false; }  // test
void referee(double t) {
    const Ped p = me();
    if (!p.valid()) return;
    // killed: the game puts him somewhere else when he comes back to life; that is no error of ours
    if (ENTITY::IS_ENTITY_DEAD(p) || PED::IS_PED_DEAD_OR_DYING(p, TRUE)) {
        if (!R.dead) log("referee: he is dead: the game will put him somewhere else"), R.dead = true;
        R.skip = t + 6.0;
    } else if (R.dead && t > R.skip - 5.0) R.dead = false, R.skip = t + 1.5;
    const Vector3 at = move::bodyAt(p);
    if (R.t0 == 0) R.t0 = t;
    if (wall::on()) R.skip = std::max(R.skip, t + 0.5);  // (on a wall wall.cpp looks for itself)
    if (t < R.skip || PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) {
        R.have = false;
        return;
    }
    if (!R.have || R.winT == 0) R.winT = t, R.winWay = 0;
    else if (t - R.winT >= 0.5) R.top = std::max(R.top, R.winWay / static_cast<float>(t - R.winT)), R.winT = t, R.winWay = 0;
    if (R.have) {
        const float ex = at.x - R.at.x, ey = at.y - R.at.y, ez = at.z - R.at.z, el = std::sqrt(ex * ex + ey * ey + ez * ez);
        const float dt = std::max(0.004f, static_cast<float>(t - R.t));
        if (el > 12.f && el / dt > 260.f) {
            R.jumps++;
            log("referee: a jump of %.0f m within %.0f ms, from %.1f %.1f %.1f to %.1f %.1f %.1f", el, dt * 1000, R.at.x, R.at.y, R.at.z, at.x, at.y, at.z);
        } else if (el > 0.02f) {
            R.way += el;
            R.winWay += el;
            Face f = solid(R.at, vec(ex / el, ey / el, ez / el), el, p, Entity{});
            // (0.13.0: and at the height of a crash barrier, 0.62 m over his soles: at his middle it was never seen)
            if (!f.hit || (f.haveN && std::fabs(f.n.z) > 0.5f)) f = solid(vec(R.at.x, R.at.y, R.at.z - 0.38f), vec(ex / el, ey / el, ez / el), el, p, Entity{});
            if (!(f.hit && !(f.haveN && std::fabs(f.n.z) > 0.5f)) && cfg.test) {
                // tests: at three heights of a barrier, there and back (a thin one shows only one of its sides)
                int low = 0;
                for (float h : {0.46f, 0.60f, 0.72f}) {
                    const Vector3 a = vec(R.at.x, R.at.y, R.at.z - 1.0f + h), b = vec(at.x, at.y, at.z - 1.0f + h);
                    for (int w = 0; w < 2; w++) {
                        const Raw q = w ? ray(b, a, kMap | kThings, p, 4) : ray(a, b, kMap | kThings, p, 4);
                        if (!q.hit || std::fabs(q.n.z) > 0.5f || kindOf(q.e, q.at) != Wall) continue;
                        low++, f.hit = true, f.at = q.at, f.n = q.n, f.ent = q.e, f.haveN = true;
                        break;
                    }
                }
                if (low < 2) f.hit = false;
            }
            // (0.16.0) Off the edge of a quay into the water, 1.3 m lower a tick later: the straight line cuts the corner of the quay.
            // What was hit then lies lower than the ground he ran on right beside it: it is the side of that ground, no wall.
            if (f.hit && std::fabs(ez) > 0.25f && !f.ent.valid()) {
                const Vector3 up = ez < 0 ? R.at : at;
                const float hx = up.x - f.at.x, hy = up.y - f.at.y, hl = std::max(0.05f, std::hypot(hx, hy));
                float edge = 0;
                if (ground(f.at.x + hx / hl * 0.2f, f.at.y + hy / hl * 0.2f, up.z - 0.4f, f.at.z - 0.3f, 1e9f, 0, p, edge) && edge > f.at.z - 0.03f) {
                    log("referee: over the edge of the ground at %.1f %.1f (its top %.2f, met %.2f): no wall", f.at.x, f.at.y, edge, f.at.z);
                    f.hit = false;
                }
            }
            if (f.hit && !(f.haveN && std::fabs(f.n.z) > 0.5f)) {
                R.through++;
                log("referee: through %s (%016llx) at %.1f %.1f %.1f, at %.0f km/h", f.ent.valid() ? "a thing" : "the map", f.ent.valid() ? static_cast<unsigned long long>(modelOf(f.ent)) : 0ull, f.at.x, f.at.y, f.at.z,
                    el / dt * 3.6f);
                log("  from %.2f %.2f %.2f to %.2f %.2f %.2f, normal %.2f %.2f %.2f", R.at.x, R.at.y, R.at.z, at.x, at.y, at.z, f.n.x, f.n.y, f.n.z);
                trailOut();
            }
        }
        float g = 0, w = 0;
        const bool have = ground(at.x, at.y, at.z + 0.5f, at.z - 200.f, 1e9f, 0, p, g);
        const bool sea = move::onWater();  // there the waves count, not the level they swing about
        const bool water = nav::waterAt(at.x, at.y, at.z, w, sea) && w > at.z - 60.f;
        const float over = std::min(have ? at.z - g : 999.f, water ? at.z - w : 999.f);
        const float vz = (at.z - R.at.z) / dt;
        if (over > (sea ? 2.6f : 2.0f) && !ENTITY::IS_ENTITY_IN_WATER(p) && !PED::IS_PED_CLIMBING(p) && !PED::_IS_PED_CLIMBING_LADDER(p)) {
            if (R.airT == 0) R.airT = t, R.airZ = at.z, R.airWay = 0, R.said = false;
            R.airWay += std::sqrt(ex * ex + ey * ey);
            // in the air for half a second, and not a metre lower: that is running on air (a jump is lower again by then)
            if (!R.said && t - R.airT > 1.3 && vz > -4.f && at.z > R.airZ - 3.f) {
                R.said = true;
                R.air++;
                log("referee: in the air for %.1f s without falling, %.1f m over the ground, %.0f m far (vz %.1f) at %.1f %.1f %.1f", t - R.airT, over, R.airWay, vz, at.x, at.y, at.z);
            }
        } else R.airT = 0;
        if (t >= R.nextUnder) {
            R.nextUnder = t + 0.5;
            if (underMap(at, p)) {
                R.under++;
                log("referee: under the map at %.1f %.1f %.1f", at.x, at.y, at.z);
                R.nextUnder = t + 2.0;
            }
        }
    }
    R.at = at, R.t = t, R.have = true;
}
void rescued() { R.rescued++; }  // (a rescue that comes before the referee has seen anything counts as well, 2026-12-23)
void count(bool reset) {
    log("count: %.0f s, %.1f km, top %.0f km/h: through walls %d, in the air %d, under the map %d, jumps %d, brought back %d times | knocked: %d things, %d vehicles, %d people", now() - R.t0, R.way / 1000, R.top * 3.6f, R.through, R.air,
        R.under, R.jumps, R.rescued, g_knocks[Thing], g_knocks[Car], g_knocks[Person]);
    if (reset) {
        const double skip = R.skip;
        R = Ref{};
        R.t0 = now(), R.skip = skip;
        std::memset(g_knocks, 0, sizeof g_knocks);
    }
}

// test: the nearest living person on foot (not the player)
bool nearestPerson(float radius, Entity& out) {
    const Ped p = me();
    const Vector3 c = move::bodyAt(p);
    alignas(16) uint64_t buf[8] = {};
    PED::GET_PED_NEARBY_PEDS(p, reinterpret_cast<Any>(buf), -1);
    const uint64_t arr = buf[0];
    if (arr < 0x10000) return false;
    const uint64_t n = std::min<uint64_t>(reinterpret_cast<const uint64_t*>(arr)[2], 64);
    float best = radius;
    bool have = false;
    for (uint64_t i = 0; i < n; i++) {
        Entity e;
        std::memcpy(&e, reinterpret_cast<const void*>(arr + 40 + i * 16), 16);
        if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e) || !PED::IS_PED_HUMAN(e) || PED::IS_PED_DEAD_OR_DYING(e, TRUE) || PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE) || PED::IS_PED_A_PLAYER(e)) continue;
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(e, FALSE);
        const float d = std::hypot(at.x - c.x, at.y - c.y);
        if (d < best && std::fabs(at.z - c.z) < 6.f) best = d, out = e, have = true;
    }
    return have;
}
// test: "people [R]" (the game's own lists; read the way Kerosene does)
void people(float radius) {
    const Ped p = me();
    const Vector3 c = move::bodyAt(p);
    auto readable = [](uint64_t a, size_t n) {
        MEMORY_BASIC_INFORMATION mi;
        if (a < 0x10000) return false;
        for (uint64_t q = a & ~0xFFFull; q < a + n; q += 0x1000)
            if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof mi) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        return true;
    };
    for (int what = 0; what < 2; what++) {
        alignas(16) uint64_t buf[8] = {};
        if (what == 0) PED::GET_PED_NEARBY_PEDS(p, reinterpret_cast<Any>(buf), -1);
        else PED::GET_PED_NEARBY_VEHICLES(p, reinterpret_cast<Any>(buf));
        const uint64_t arr = buf[0];
        if (!readable(arr, 0x30)) {
            log("people: no list");
            continue;
        }
        const uint64_t n = std::min<uint64_t>(reinterpret_cast<const uint64_t*>(arr)[2], 64);
        if (!readable(arr, 40 + n * 16)) continue;
        for (uint64_t i = 0; i < n; i++) {
            Entity e;
            std::memcpy(&e, reinterpret_cast<const void*>(arr + 40 + i * 16), 16);
            if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) continue;
            const Vector3 at = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            const float sp = ENTITY::GET_ENTITY_SPEED(e);
            const float d = std::hypot(at.x - c.x, at.y - c.y);
            if (d > radius) continue;
            log("people: a %s at %.1f %.1f %.1f, %.1f m away, heading to it %.0f, population %d, speed %.1f, health %d, ragdoll %d", what ? "vehicle" : "person", at.x, at.y, at.z, d,
                dirHeading(at.x - c.x, at.y - c.y), static_cast<int>(ENTITY::GET_ENTITY_POPULATION_TYPE(e)), sp, ENTITY::GET_ENTITY_HEALTH(e), what ? 0 : static_cast<int>(PED::IS_PED_RAGDOLL(e)));
        }
    }
}

// test: "around [LEN]": what the rays see in every direction from here, and by which of the flags
void profile(const Vector3& a, const Vector3& b, float step) {
    const Ped p = me();
    const float len = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
    for (float d = 0; d <= len + 0.01f && d < 400 * step; d += step) {
        const float k = len > 0 ? d / len : 0, x = a.x + (b.x - a.x) * k, y = a.y + (b.y - a.y) * k, z = a.z + (b.z - a.z) * k;
        char out[300] = "";
        int n = 0;
        float top = z + 25.f;
        for (int i = 0; i < 6; i++) {
            const Raw m = ray(vec(x, y, top), vec(x, y, z - 25.f), kMap, p, 4), o = ray(vec(x, y, top), vec(x, y, z - 25.f), kThings, p, 4);
            if (!m.hit && !o.hit) break;
            const bool map = m.hit && (!o.hit || m.at.z >= o.at.z);
            const Raw& r = map ? m : o;
            n += sprintf_s(out + n, sizeof(out) - n, " %s%.2f(n %.2f)", map ? "" : r.e.valid() ? kindName(kindOf(r.e, r.at)) : "thing ", r.at.z, r.n.z);
            top = r.at.z - 0.05f;
        }
        log("profile %.1f m (%.1f %.1f, line %.1f):%s", d, x, y, z, n ? out : " nothing");
    }
}
// Test: the nearest crash barrier or low wall beside a road: it stands in the way at 0.45 and 0.55 m, not any more at 1.35,
// and goes on for 1.5 m to both sides. ON: where it was met (on the ground), N: its direction, away from it to where he is.
bool barrier(const Vector3& at, float len, Barrier& out) {
    const Ped p = me();
    float gz = 0;
    if (!ground(at.x, at.y, at.z + 0.6f, at.z - 4.f, 1e9f, 0, p, gz)) return false;
    bool have = false;
    for (int i = 0; i < 72; i++) {
        const float a = i * 5 * kDeg, ux = -std::sin(a), uy = std::cos(a), max = have ? out.d : len;
        const Raw r = ray(vec(at.x, at.y, gz + 0.55f), vec(at.x + ux * max, at.y + uy * max, gz + 0.55f), kMap | kThings, p, 4);
        if (!r.hit || r.d < 1.0f || std::fabs(r.n.z) > 0.45f) continue;
        const Kind k = kindOf(r.e, r.at);
        if (k == Plant || k == Thing || k == Person || k == Car || k == Door) continue;
        float nx = r.n.x, ny = r.n.y;
        const float nl = std::sqrt(nx * nx + ny * ny);
        nx /= nl, ny /= nl;
        if (nx * ux + ny * uy > 0) nx = -nx, ny = -ny;
        float g1 = 0;
        if (!ground(r.at.x + nx * 0.5f, r.at.y + ny * 0.5f, r.at.z + 0.5f, r.at.z - 2.f, 1e9f, 0, p, g1)) continue;
        auto met = [&](float side, float h) {
            const float x = r.at.x + nx * 0.6f - ny * side, y = r.at.y + ny * 0.6f + nx * side;
            return ray(vec(x, y, g1 + h), vec(x - nx * 1.3f, y - ny * 1.3f, g1 + h), kMap | kThings, p, 4).hit;
        };
        if (!met(0, 0.45f) && !met(0, 0.6f)) continue;
        if (met(0, 1.35f) || met(0, 1.6f) || met(1.5f, 1.35f) || met(-1.5f, 1.35f)) continue;
        if (!(met(1.5f, 0.45f) || met(1.5f, 0.6f)) || !(met(-1.5f, 0.45f) || met(-1.5f, 0.6f))) continue;
        out.top = 0.45f;
        for (float h = 0.5f; h < 1.35f; h += 0.05f)
            if (met(0, h)) out.top = h;
        have = true;
        out.on = vec(r.at.x, r.at.y, g1), out.n = vec(nx, ny, 0), out.d = r.d, out.model = r.e.valid() ? modelOf(r.e) : 0, out.kind = kindName(k);
    }
    return have;
}
// The game's own list of who (or which cars) is around him, up to 64
// In the slowed world the game renews its list of who is near in the world's time: at 0.02 once a minute, and whoever he ran
// up to since was not in it (tests 2026-12-23). There rays look for them as well, a few a tick, and who was seen is kept.
namespace {
struct Seen { Entity e; bool car; double t; };
std::vector<Seen> g_seen;
unsigned g_look = 0;
}  // namespace
void lookAround(double t, bool ahead) {
    prof::Scope timed(prof::pProbes);
    const Ped p = me();
    const Vector3 at = move::bodyAt(p);
    const float yaw = ahead ? ENTITY::GET_ENTITY_HEADING(p) / kDeg : camYaw();
    for (int i = 0; i < 9; i++) {
        const float u = std::fmod(++g_look * 0.6180340f, 1.f) * 2.f - 1.f;
        const float pitch = ((g_look % 5) - 2.f) * 0.022f, reach = std::min(60.f, cfg.fistRadius + 5.f);
        float dx, dy;
        headingDir(yaw + u * 62.f, dx, dy);
        const Raw r = ray(vec(at.x + dx * 0.5f, at.y + dy * 0.5f, at.z + 0.35f), vec(at.x + dx * reach, at.y + dy * reach, at.z + 0.35f + pitch * reach), kMap | kCars | kPeople | kThings, p, 4);
        if (!r.hit || !r.e.valid()) continue;
        const bool ped = ENTITY::IS_ENTITY_A_PED(r.e), car = !ped && ENTITY::IS_ENTITY_A_VEHICLE(r.e);
        if (!ped && !car) continue;
        bool have = false;
        for (Seen& s : g_seen)
            if (same(s.e, r.e)) s.t = t, have = true;
        if (!have && g_seen.size() < 48) g_seen.push_back({r.e, car, t});
    }
    for (size_t i = 0; i < g_seen.size();) {
        if (t - g_seen[i].t > 12.0 || !ENTITY::DOES_ENTITY_EXIST(g_seen[i].e)) g_seen[i] = g_seen.back(), g_seen.pop_back();
        else ++i;
    }
}
static void nearbyList(bool cars, std::vector<Entity>& out);
void nearby(bool cars, std::vector<Entity>& out) {
    nearbyList(cars, out);
    if (move::worldScale() > 0.6f) return;
    for (const Seen& s : g_seen) {
        if (s.car != cars || !ENTITY::DOES_ENTITY_EXIST(s.e)) continue;
        bool have = false;
        for (const Entity& e : out) have = have || same(e, s.e);
        if (!have) out.push_back(s.e);
    }
}
static void nearbyList(bool cars, std::vector<Entity>& out) {
    alignas(16) uint64_t buf[8] = {};
    if (cars) PED::GET_PED_NEARBY_VEHICLES(me(), reinterpret_cast<Any>(buf));
    else PED::GET_PED_NEARBY_PEDS(me(), reinterpret_cast<Any>(buf), -1);
    const uint64_t arr = buf[0];
    if (arr < 0x10000) return;
    const uint64_t n = std::min<uint64_t>(reinterpret_cast<const uint64_t*>(arr)[2], 64);
    for (uint64_t i = 0; i < n; i++) {
        Entity e;
        std::memcpy(&e, reinterpret_cast<const void*>(arr + 40 + i * 16), 16);
        if (e.valid()) out.push_back(e);
    }
}
// tests: what lies on the straight line to him
void sight(const Entity& e) {
    const Vector3 a = move::bodyAt(me()), b = ENTITY::GET_ENTITY_COORDS(e, FALSE);
    const float d = std::hypot(b.x - a.x, b.y - a.y), ux = (b.x - a.x) / d, uy = (b.y - a.y) / d;
    char line[200] = "";
    int at = 0;
    for (const float h : {-0.6f, -0.2f, 0.f, 0.35f, 0.6f}) {
        const Raw r = ray(vec(a.x + ux * 0.5f, a.y + uy * 0.5f, a.z + h), vec(b.x + ux, b.y + uy, b.z + h), kMap | kCars | kPeople | kThings, me(), 4);
        at += sprintf_s(line + at, sizeof(line) - at, " %.2f: %s %.1f m;", h, !r.hit ? "nothing" : !r.e.valid() ? "map" : same(r.e, e) ? "HIM" : ENTITY::IS_ENTITY_A_PED(r.e) ? "somebody" : "a thing", r.d);
    }
    int people = 0;
    for (const Seen& s : g_seen) people += !s.car;
    log("sight: %.1f m:%s; %d seen lately, %d of them people", d, line, static_cast<int>(g_seen.size()), people);
}
// Nothing between A and B but, at most, IGNORE: map, things, leaves.
bool feels(const Vector3& a, const Vector3& b, const Entity& e, Vector3& at) {  // the same for a person's body
    const Raw r = ray(a, b, kPeople, me(), 4);
    return r.hit && r.e.valid() && same(r.e, e) ? (at = r.at, true) : false;
}
bool hits(const Vector3& a, const Vector3& b, const Entity& e, Vector3& at) {
    const Vector3 d = vec(b.x - a.x, b.y - a.y, b.z - a.z);
    const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (len < 0.01f) return false;
    float off = 0;
    for (int i = 0; i < 6 && off < len; i++) {
        const float k = off / len;
        const Raw r = ray(vec(a.x + d.x * k, a.y + d.y * k, a.z + d.z * k), b, kThings, me(), 4);
        if (!r.hit) return false;
        if (r.e.valid() && same(r.e, e)) return at = r.at, true;
        off += r.d + 0.15f;
    }
    return false;
}
Vector3 firstHit(const Vector3& a, const Vector3& b, const Ped& skip) {
    const Raw r = ray(a, b, kMap | kThings, skip, 4);
    return r.hit ? r.at : b;
}
bool freeLine(const Vector3& a, const Vector3& b, const Entity& ignore) {
    const Raw r = ray(a, b, kMap | kCars | kThings | kLeaves, me(), 4);  // (nobody behind a car either)
    return !r.hit || (r.e.valid() && ignore.valid() && same(r.e, ignore));
}
bool clearWay(const Vector3& a, const Vector3& b) { return !ray(a, b, kMap | kThings, me(), 4).hit; }
// Test: what of knee to chest height stands within LEN metres, by the ray: each thing (or piece of the map) once, with the
// heights over the ground it was met at. For crash barriers.
void rails(float len) {
    const Ped p = me();
    const Vector3 at = move::bodyAt(p);
    float gz = at.z - 1.f;
    ground(at.x, at.y, at.z + 0.3f, at.z - 3.f, at.z - 1.f, 0.5f, p, gz, nullptr);
    static const float hs[] = {0.12f, 0.25f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f, 1.2f, 1.6f};
    struct Hit { uint64_t model; Vector3 at, n; float d, dMax; unsigned mask; int bits; Kind k; };
    std::vector<Hit> all;
    for (int i = 0; i < 120; i++) {
        const float a = i * 3 * kDeg, ux = -std::sin(a), uy = std::cos(a);
        for (int j = 0; j < 11; j++) {
            float off = 0;
            for (int k = 0; k < 4 && off < len; k++) {
                const Vector3 f = vec(at.x + ux * off, at.y + uy * off, gz + hs[j]);
                const Raw r = ray(f, vec(at.x + ux * len, at.y + uy * len, gz + hs[j]), kMap | kThings, p, 4);
                if (!r.hit) break;
                off += r.d;
                const uint64_t model = r.e.valid() ? modelOf(r.e) : 0;
                if (std::fabs(r.n.z) < 0.6f) {
                    Hit* h = nullptr;
                    for (Hit& o : all)
                        if (o.model == model && (model || (std::fabs(o.n.x * r.n.x + o.n.y * r.n.y) > 0.97f && std::fabs((r.at.x - o.at.x) * o.n.x + (r.at.y - o.at.y) * o.n.y) < 0.5f))) h = &o;
                    if (!h) {
                        int bits = 0;
                        for (int b = 0; b < 24; b++) {
                            const Raw q = ray(f, vec(at.x + ux * len, at.y + uy * len, gz + hs[j]), 1 << b, p);
                            if (q.hit && std::fabs(q.d - r.d) < 0.05f) bits |= 1 << b;
                        }
                        all.push_back({model, r.at, r.n, off, off, 0, bits, kindOf(r.e, r.at)});
                        h = &all.back();
                    }
                    h->mask |= 1u << j, h->d = std::min(h->d, off), h->dMax = std::max(h->dMax, off);
                }
                off += 0.15f;
            }
        }
    }
    for (const Hit& h : all) {
        char hh[80] = "";
        for (int j = 0; j < 11; j++)
            if (h.mask >> j & 1) sprintf_s(hh + strlen(hh), sizeof hh - strlen(hh), " %.2f", hs[j]);
        const Model& m = g_models[h.model];
        log("rails: %s %016llx %.1f x %.2f x %.1f at %.1f %.1f %.1f, %.1f to %.1f m away, normal %.2f %.2f %.2f, flags %x, met at%s", kindName(h.k), static_cast<unsigned long long>(h.model), m.l, m.w, m.h,
            h.at.x, h.at.y, h.at.z, h.d, h.dMax, h.n.x, h.n.y, h.n.z, h.bits, hh);
    }
    log("rails: %d things", static_cast<int>(all.size()));
}
void around(float len) {
    const Ped p = me();
    const Vector3 at = move::bodyAt(p);
    char line[600];
    for (float h : {-0.55f, 0.0f, 0.6f}) {
        int n = sprintf_s(line, "around z%+.2f, hits of 36 by flag bit:", h);
        for (int bit = -1; bit < 24; bit++) {
            int c = 0;
            float sum = 0;
            for (int i = 0; i < 36; i++) {
                const float a = i * 10 * kDeg;
                const Vector3 f = vec(at.x, at.y, at.z + h);
                const Raw r = ray(f, vec(f.x - std::sin(a) * len, f.y + std::cos(a) * len, f.z), bit < 0 ? -1 : 1 << bit, p);
                if (r.hit) c++, sum += r.d;
            }
            if (c) n += sprintf_s(line + n, sizeof line - n, bit < 0 ? " all %d/%.1fm" : " b%d:", bit < 0 ? c : bit, sum / c);
            if (c && bit >= 0) n += sprintf_s(line + n, sizeof line - n, "%d/%.1fm", c, sum / c);
        }
        log("%s", line);
    }
    for (int i = 0; i < 36; i++) {
        const float a = i * 10 * kDeg;
        const Vector3 f = vec(at.x, at.y, at.z);
        const Raw r = ray(f, vec(f.x - std::sin(a) * len, f.y + std::cos(a) * len, f.z), -1, p);
        if (!r.hit) continue;
        int bits = 0;
        for (int b = 0; b < 24; b++) {
            const Raw q = ray(f, vec(f.x - std::sin(a) * len, f.y + std::cos(a) * len, f.z), 1 << b, p);
            if (q.hit && std::fabs(q.d - r.d) < 0.05f) bits |= 1 << b;
        }
        Vector3 lo{}, hi{};
        uint64_t model = 0;
        const bool have = r.e.valid();
        dims(r.e, lo, hi, &model);
        log("around %3d: %.1f m, normal %.2f %.2f %.2f, flags %x, %s model %016llx size %.1f %.1f %.1f, static %d frozen %d physics %d type %d", i * 10, r.d, r.n.x, r.n.y, r.n.z, bits,
            !r.e.valid() ? "no entity" : ENTITY::IS_ENTITY_A_VEHICLE(r.e) ? "vehicle" : ENTITY::IS_ENTITY_A_PED(r.e) ? "ped" : ENTITY::IS_ENTITY_AN_OBJECT(r.e) ? "object" : "other",
            static_cast<unsigned long long>(model), hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, have ? ENTITY::IS_ENTITY_STATIC(r.e) : -1, have ? ENTITY::_IS_ENTITY_FROZEN(r.e) : -1,
            have ? ENTITY::DOES_ENTITY_HAVE_PHYSICS(r.e) : -1, have ? static_cast<int>(vh::invoke<int>(0x5B994B1F68096953ull, r.e)) : -1);
        if (r.e.valid()) log("around      kind %s", kindName(kindOf(r.e, r.at)));
    }
    // what a ray costs, and whether the wide tests answer at once
    LARGE_INTEGER q0, q1, fr;
    QueryPerformanceFrequency(&fr);
    QueryPerformanceCounter(&q0);
    for (int i = 0; i < 200; i++) ray(at, vec(at.x + std::sin(i * 0.1f) * 8, at.y + std::cos(i * 0.1f) * 8, at.z), -1, p);
    QueryPerformanceCounter(&q1);
    log("around: a ray takes %.1f us", (q1.QuadPart - q0.QuadPart) * 1e6 / fr.QuadPart / 200);
    const float h = ENTITY::GET_ENTITY_HEADING(p);
    const Vector3 to = vec(at.x - std::sin(h) * len, at.y + std::cos(h) * len, at.z);
    g_pend.h[0] = SHAPETEST::START_SHAPE_TEST_CAPSULE(at, to, 0.35f, -1, p, 7);
    g_pend.h[1] = SHAPETEST::START_SHAPE_TEST_SWEPT_SPHERE(at, to, 0.35f, -1, p, 7);
    g_pend.h[2] = SHAPETEST::START_SHAPE_TEST_LOS_PROBE(at, to, -1, p, 7);
    g_pend.from = at, g_pend.ticks = 0, g_pend.t0 = now();
    const Raw r = ray(at, to, -1, p);
    log("around: ahead by the ray: %d %.2f m (normal %.2f %.2f %.2f); wide tests asked: %d %d %d", r.hit, r.d, r.n.x, r.n.y, r.n.z, g_pend.h[0], g_pend.h[1], g_pend.h[2]);
    pending();
}
void pending() {
    if (!g_pend.from.x && !g_pend.from.y) return;
    static const char* names[] = {"capsule", "swept sphere", "async ray"};
    bool open = false;
    for (int i = 0; i < 3; i++) {
        if (g_pend.h[i] <= 0) continue;
        const Raw r = result(g_pend.h[i], g_pend.from);
        if (r.st == 1) { open = true; continue; }
        log("around: %s answers after %d ticks (%.0f ms): status %d, hit %d, %.2f m, normal %.2f %.2f %.2f, entity %d", names[i], g_pend.ticks, (now() - g_pend.t0) * 1000, r.st, r.hit, r.d, r.n.x, r.n.y, r.n.z, r.e.valid());
        g_pend.h[i] = 0;
    }
    if (++g_pend.ticks > 10 || !open) g_pend.from = Vector3{};
}
}  // namespace sf::collide
