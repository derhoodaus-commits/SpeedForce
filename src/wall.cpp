// SpeedForce - running up walls. See wall.h.
//
// The way over a surface is found step by step (at most 0.8 m): a ray down onto the surface under the next step, a ray
// ahead along it. What stands out of the wall is run over (balconies, ledges, frames, air conditioners), an inner corner,
// an outer corner, the roof's edge and the ground are turned onto along a short arc. His body follows by its hips.
#include "wall.h"
#include "movement.h"
#include "gfx.h"
#include "slide.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace sf::wall {
namespace {
using V = Vector3;
V operator+(const V& a, const V& b) { return vec(a.x + b.x, a.y + b.y, a.z + b.z); }
V operator-(const V& a, const V& b) { return vec(a.x - b.x, a.y - b.y, a.z - b.z); }
V operator*(const V& a, float k) { return vec(a.x * k, a.y * k, a.z * k); }
float dot(const V& a, const V& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V cross(const V& a, const V& b) { return vec(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
float len(const V& a) { return std::sqrt(dot(a, a)); }
V norm(const V& a, const V& other = vec(0, 0, 1)) {
    const float l = len(a);
    return l > 1e-5f ? a * (1.f / l) : other;
}
V rotate(const V& v, const V& axis, float ang) {  // Rodrigues
    const float c = std::cos(ang), s = std::sin(ang);
    return v * c + cross(axis, v) * s + axis * (dot(axis, v) * (1.f - c));
}
// the smallest turn that takes A to B, applied to X by the share K
V turned(const V& a, const V& b, const V& x, float k = 1.f) {
    const float c = clampf(dot(a, b), -1.f, 1.f), ang = std::acos(c);
    if (ang < 1e-4f) return x;
    V ax = cross(a, b);
    if (len(ax) < 1e-4f) ax = std::fabs(a.z) < 0.9f ? cross(a, vec(0, 0, 1)) : cross(a, vec(1, 0, 0));
    return rotate(x, norm(ax), ang * k);
}
V inPlane(const V& d, const V& n, const V& other) { return norm(d - n * dot(d, n), other); }

constexpr float kStep = 0.8f;
constexpr float kHop = 3.0f;      // what stands out further than this is not run over
constexpr float kGapMax = 5.0f;   // a gap in the wall this long is run across

struct Mark {
    V p{}, n{}, d{};  // feet, off the surface, the way he runs
};
struct Runner {
    Mark m;
    bool arc = false;
    Mark a, b;
    float arcLen = 0, arcS = 0;
    End arcEnd = End::None;
    float free = 0;       // metres ahead known to be free
    float moved = 0;      // so far off the line that was looked along
    float obD = 0, obH = 0;  // something stands out: so far ahead, so high (0: nothing)
    float gap = 0;        // metres of nothing still to cross
    float sinceTurn = 0;  // seconds since the last corner
    int turns = 0;
    bool force = false;   // the first wall ahead is the one he starts on
    End end = End::None;
    const char* why = "";
    V ta{}, tb{};  // the arc's tangents at its ends
    float forceS = 0, forceMax = 9.f;
    int vaults = 0;
};

struct Run {
    bool on = false, flip = false;
    Runner r;
    float v = 0;
    double t0 = 0, neutralT = 0;
    float z0 = 0, top = 0, dist = 0, vTop = 0;
    int corners = 0, hops = 0, gaps = 0;
    float dtNext = 0.033f;
    bool jumpHeld = true;
    Ped ped;
    Entity carrier;
    V stuckAt{};           // he runs and does not get on: let go
    double stuckT = 0;
    // the test's own look at him
    float floatMax = 0, sinkMax = 0;
    int clips = 0, n = 0, floatN = 0;
} R;
V g_front = vec(0, 1, 0), g_up = vec(0, 0, 1);  // his body
double g_lastT = -100, g_blockT = -100, g_sayT = -100, g_topT = -100, g_lidT = -100, g_overT = -100, g_roofT = -100;
float g_topV = 0;     // how fast he was then: the next storey, one frame on, does not cost him his pace
// (g_topT: when he last came over a roof's edge)
bool g_release = false;
float g_streetZ = 0;       // where the first run of this climb began
V g_topAt{};
float g_hopZ = -1e9f;      // ahead()'s hop: straight up till his feet are this high
FILE* g_csv = nullptr;

// ---- the surfaces
struct Hit {
    bool hit = false, haveN = false;
    float d = 0;
    V at{}, n{};
    Entity e;
};
int g_rays = 0;
Hit ray(const V& a, const V& u, float l) {
    Hit h;
    float off = 0;
    for (int i = 0; i < 5 && off < l - 0.02f; i++) {
        const V from = a + u * off, to = a + u * l;
        g_rays++;
        // 0x1 the map, 0x10 things; 4: glass counts
        const int handle = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, to, 0x1 | 0x10, R.ped, 4);
        if (handle <= 0) return h;
        alignas(16) uint64_t hit[2] = {}, end[2] = {}, normal[2] = {}, ent[2] = {};
        const uint32_t st = vh::invoke<uint32_t>(0xAEF704E212175383ull, handle, hit, end, normal, ent, FALSE);
        if (st != 2 || !(hit[0] & 0xFF)) return h;
        V at, n;
        std::memcpy(&at, end, sizeof(V));
        std::memcpy(&n, normal, sizeof(V));
        const Entity e{ent[0], ent[1]};
        const float d = off + len(at - from);
        if (e.valid()) {
            bool skip = same(e, R.ped) || same(e, R.carrier) || ENTITY::IS_ENTITY_A_PED(e) || ENTITY::IS_ENTITY_A_VEHICLE(e) || ENTITY::IS_ENTITY_ATTACHED_TO_ENTITY(e, R.ped);
            if (!skip) {
                const collide::Kind k = collide::kindOf(e, at);
                skip = k == collide::Post || k == collide::Plant || k == collide::Car || k == collide::Person;
            }
            if (skip) {
                off = d + 0.15f;
                continue;
            }
        }
        h.hit = true, h.d = d, h.at = at, h.e = e;
        const float nl = len(n);
        h.haveN = nl > 0.5f;
        if (h.haveN) h.n = n * (1.f / nl);
        // (a face seen from behind gives the way it looks, not the way to us)
        if (h.haveN && dot(h.n, u) > 0.f) h.n = h.n * -1.f;
        return h;
    }
    return h;
}
// the surface under the feet P: G metres below them (negative: he stands in it)
bool under(const V& p, const V& n, float up, float down, Hit& h, float& g) {
    h = ray(p + n * up, n * -1.f, up + down);
    if (!h.hit) return false;
    g = h.d - up;
    return true;
}
// How high does stand out what is DF ahead along the surface? -1: too high to run over.
float standsOut(const Mark& m, float df) {
    // On the way down there has to be room to run on below it as well: a plinth at the foot of the wall with the ground half a metre under
    // its top is no ledge to hop over (Kings Crown, level 3, 2026-12-25 23:50:29: through the ground behind it).
    const float past = m.d.z < -0.3f ? 3.0f : 0.45f;
    for (float D : {0.9f, 1.7f, 2.5f, kHop + 0.3f}) {
        // (a wall right opposite: no room to lift off, and the look along it from inside that wall sees nothing)
        if (m.d.z < -0.3f && ray(m.p + m.n * 0.15f, m.n, D).hit) break;
        if (ray(m.p + m.n * D, m.d, df + past).hit) continue;
        const Hit h = ray(m.p + m.n * D + m.d * (df + 0.35f), m.n * -1.f, D);
        const float top = h.hit ? D - h.d : D - 0.75f;
        return std::min(kHop, std::max(0.05f, top) + 0.04f);
    }
    return -1.f;
}

V slerpDir(const V& a, const V& b, float k) { return norm(turned(a, b, a, k), b); }
void startArc(Runner& r, const Mark& b, End after, float hag) {
    r.arc = true;
    r.a = r.m, r.b = b;
    r.arcS = 0;
    const float ang = std::acos(clampf(dot(r.a.n, b.n), -1.f, 1.f));
    const bool outer = dot(b.p - r.a.p, r.a.n) < 0.02f || dot(b.n, r.a.d) > 0.f;
    r.arcLen = std::max(0.3f, len(b.p - r.a.p) + (outer ? hag * ang : 0.f));  // his hips go the long way round an outer corner
    const float L = len(b.p - r.a.p) * 1.1f;
    r.ta = r.a.d * L, r.tb = b.d * L;
    r.arcEnd = after;
    r.obH = r.obD = r.free = r.gap = 0;
    r.turns++;
    r.sinceTurn = 0;
}
void evalArc(Runner& r) {
    const float k = clampf(r.arcS / r.arcLen, 0.f, 1.f), k2 = k * k, k3 = k2 * k;
    r.m.p = r.a.p * (2 * k3 - 3 * k2 + 1) + r.ta * (k3 - 2 * k2 + k) + r.b.p * (3 * k2 - 2 * k3) + r.tb * (k3 - k2);
    r.m.n = slerpDir(r.a.n, r.b.n, k);
    r.m.d = inPlane(turned(r.a.n, r.b.n, r.a.d, k), r.m.n, r.b.d);
}
float g_hag = 0.97f;

std::vector<V> g_trail;  // see trail()
bool g_trailOn = false;
// is the arc free, for his feet and his hips?
bool arcFree(Runner q) {
    V fo{}, hi{};
    for (int i = 0; i <= 8; i++) {
        q.arcS = q.arcLen * i / 8.f;
        evalArc(q);
        const V f1 = q.m.p + q.m.n * 0.25f, h1 = q.m.p + q.m.n * 1.25f;
        if (i) {
            for (int k = 0; k < 2; k++) {
                const V& a = k ? hi : fo;
                const V way = (k ? h1 : f1) - a;
                const float l = len(way);
                if (l > 0.02f && ray(a, way * (1.f / l), l).hit) return false;
            }
        }
        fo = f1, hi = h1;
    }
    return true;
}
// The wall ahead at FN, DF metres on: onto it along an arc. False: there is nothing to run on up there.
bool turnInto(Runner& r, const Hit& f, float df, float v) {
    const V fn = f.haveN ? f.n : r.m.d * -1.f;
    const bool floor = fn.z > 0.7f;
    Mark b;
    b.n = fn;
    b.d = inPlane(turned(r.m.n, fn, r.m.d), fn, r.m.n);
    const float R0 = clampf(v * 0.045f, 0.8f, 2.0f);
    // where the two surfaces meet, then so far on along the new one
    const V c = r.m.p + r.m.d * df;
    const V slant = b.d, straight = inPlane(floor ? b.d : vec(0, 0, r.m.d.z < -0.3f ? -1.f : 1.f), fn, b.d);
    // (near the corner of a house: straight up it, where a slant would lead round it; an open window or a gallery right there: past it)
    // First a way his body has room for, else the first one there is.
    Runner any;
    bool haveAny = false;
    char seen[160] = "";
    const Runner was = r;
    for (int i = 0; i < 6; i++) {
        const float k = i > 3 ? (i == 4 ? 1.7f : 2.4f) : i & 1 ? 0.6f : 1.f;
        b.n = fn, b.d = i < 2 ? slant : straight;
        b.p = c + b.d * (R0 * k);
        Hit h;
        float g = 0;
        if (!under(b.p, fn, 0.9f, 1.2f, h, g)) {
            snprintf(seen + std::strlen(seen), sizeof seen - std::strlen(seen), " %.1f:-", R0 * k);
            continue;
        }
        b.p = b.p - fn * g;
        if (h.haveN && dot(h.n, fn) > 0.8f) b.n = h.n, b.d = inPlane(b.d, b.n, b.d);
        r = was;
        startArc(r, b, floor ? End::Floor : End::None, g_hag);
        if (arcFree(r)) return true;
        snprintf(seen + std::strlen(seen), sizeof seen - std::strlen(seen), " %.1f:tight", R0 * k);
        if (i < 4 && !haveAny) any = r, haveAny = true;
        r = was;
    }
    if (haveAny) {
        r = any;
        return true;
    }
    if (cfg.test && g_trailOn) log("wall: no way onto what is %.2f m ahead (normal %.2f %.2f %.2f, at %.1f %.1f %.1f, he goes %.2f %.2f %.2f):%s", df, fn.x, fn.y, fn.z, c.x, c.y, c.z, r.m.d.x, r.m.d.y, r.m.d.z, seen);
    return false;
}
void finish(Runner& r, End e, const char* why) { r.end = e, r.why = why; }

void trueLen(Runner& r) {  // the arc's length as his hips go it
    float l = 0;
    V was = r.a.p + r.a.n * g_hag;
    for (int i = 1; i <= 10; i++) {
        Runner e = r;
        e.arcS = e.arcLen * i / 10.f;
        evalArc(e);
        const V at = e.m.p + e.m.n * g_hag;
        l += len(at - was), was = at;
    }
    r.arcLen = std::max(0.5f, l);
}
// How high stands what is behind the edge at M (a railing, a parapet), above his feet?
float behindEdge(const Mark& m) {
    float need = 0.3f;
    const V in = norm(vec(-m.n.x, -m.n.y, 0), vec(1, 0, 0)), along = vec(-in.y, in.x, 0);
    for (float h : {0.25f, 0.7f, 1.05f, 1.5f, 2.2f, 3.0f})  // (a railing's bars leave gaps: seen at four places)
        for (float q : {-0.37f, -0.12f, 0.12f, 0.37f})
            if (ray(m.p + m.n * 0.5f + along * q + vec(0, 0, h), in, 3.0f).hit) {
                need = h + 0.45f;
                break;
            }
    return need;
}
// Over the top of the wall and down onto the roof behind it in one swing. False: no roof there, or no free way.
bool vault(Runner& r) {
    if (r.m.d.z < 0.35f || std::fabs(r.m.n.z) > 0.5f) return false;
    const V in = norm(vec(-r.m.n.x, -r.m.n.y, 0), vec(1, 0, 0));
    const float H = behindEdge(r.m);
    for (int strict = 1; strict >= 0; strict--)  // (first where he has room to run on: the round tower's air conditioner, 2026-12-25 23:42:23)
    for (float q : {1.6f, 2.4f, 3.4f, 4.6f, 6.0f}) {
        const V top = r.m.p + in * q + vec(0, 0, H + 1.2f);
        const Hit f = ray(top, vec(0, 0, -1), H + 1.2f + 4.5f);
        if (!f.hit || (f.haveN && f.n.z < 0.7f) || f.d < 1.2f) continue;
        Mark b;
        b.p = f.at, b.n = vec(0, 0, 1), b.d = norm(vec(r.m.d.x, r.m.d.y, 0) * 0.5f + in, in);
        if (strict && (ray(b.p + vec(0, 0, 0.45f), b.d, 3.5f).hit || ray(b.p + vec(0, 0, 1.1f), b.d, 3.5f).hit)) continue;
        for (float k : {3.2f, 5.0f, 7.0f}) {
            Runner q2 = r;
            startArc(q2, b, End::Roof, g_hag);
            const float rise = std::max(0.5f, H + 0.25f);
            q2.ta = (vec(0, 0, 1) + r.m.n * 0.12f) * (rise * k);
            q2.tb = (b.d * 1.f - vec(0, 0, 0.6f)) * std::max(1.5f, q);
            trueLen(q2);
            if (!arcFree(q2)) continue;
            r = q2;
            r.vaults++;
            return true;
        }
    }
    return false;
}

// Which way does the surface end at E? (the way across its edge, in the surface)
V edgeOut(const V& e, const V& n, const V& d) {
    const V w = cross(n, d);
    V sum{};
    for (int i = 0; i < 12; i++) {
        const float a = i * 0.5235988f;
        const V u = d * std::cos(a) + w * std::sin(a);
        Hit h;
        float g;
        if (!under(e + u * 0.55f, n, 0.5f, 0.9f, h, g) || (h.haveN && dot(h.n, n) < 0.5f)) sum = sum + u;
    }
    if (len(sum) < 0.6f) return d;
    sum = norm(sum, d);
    return dot(sum, d) < 0.1f ? d : sum;
}

// The surface ends within this step: P0 was over it, P1 is not. What is round the corner?
void edge(Runner& r, const V& p0, const V& p1, float g0) {
    const V n = r.m.n, d = r.m.d;
    // the same wall further on: a window without glass, a gallery, the gap between two houses
    for (float q : {0.6f, 1.2f, 1.8f, 2.4f, 3.0f, 3.6f, 4.2f, kGapMax}) {
        Hit h;
        float g;
        if (under(p1 + d * q, n, 0.9f, q > 1.f ? 3.0f : 1.3f, h, g) && (!h.haveN || dot(h.n, n) > 0.7f)) {
            r.gap = q + 0.2f;
            r.m.p = p1;
            return;
        }
    }
    V lo = p0, hi = p1;
    float gl = g0;
    for (int i = 0; i < 4; i++) {
        const V mid = (lo + hi) * 0.5f;
        Hit h;
        float g;
        if (under(mid, n, 0.9f, 1.3f, h, g)) lo = mid, gl = g;
        else hi = mid;
    }
    const V e = lo - n * std::max(0.f, gl);  // the last of the surface
    const V out = edgeOut(e, n, d);
    const float across = dot(out, d);
    auto slide = [&]() {  // along the edge instead of over it
        r.m.p = lo - n * std::max(0.f, gl) - out * 0.12f;
        r.m.d = norm(d - out * (across + 0.04f), d);
        r.free = 0;
    };
    if (across < 0.5f) return slide();
    Hit f;
    for (float depth : {0.12f, 0.45f, 1.0f, 1.8f}) {
        f = ray(e + out * 0.7f - n * depth, out * -1.f, 1.5f);
        if (f.hit && (!f.haveN || dot(f.n, out) > 0.35f)) break;
        f.hit = false;
    }
    // down past the lower edge of what stands out: the wall goes on further in
    if (d.z < -0.35f && std::fabs(n.z) < 0.5f && (!f.hit || (f.haveN && f.n.z < -0.6f))) {
        for (float down : {1.2f, 2.0f, 3.2f}) {
            const Hit w = ray(e + n * 0.3f + d * down, n * -1.f, 6.f);
            if (!w.hit || !w.haveN || dot(w.n, n) < 0.6f || w.d < 0.3f) continue;
            Mark b;
            b.n = w.n, b.d = inPlane(d, w.n, d), b.p = w.at + b.d * std::min(2.5f, w.d * 0.5f);
            Hit h;
            float g = 0;
            if (!under(b.p, b.n, 0.9f, 1.0f, h, g)) continue;
            b.p = b.p - b.n * g;
            const Mark was = r.m;
            r.m.p = lo - n * std::max(0.f, gl);
            startArc(r, b, End::None, g_hag);
            if (arcFree(r)) return;
            r.arc = false, r.m = was;
        }
    }
    if (!f.hit) {
        if (across < 0.88f) return slide();
        r.m.p = lo;
        if (vault(r)) return;
        return finish(r, d.z > 0.35f ? End::Over : End::Off, "the wall ends");
    }
    const V fn = f.haveN ? f.n : out;
    if (fn.z < -0.6f) {
        if (across < 0.88f) return slide();
        r.m.p = lo;
        return finish(r, End::Off, "nothing under the edge");
    }
    const bool roof = fn.z > 0.7f;
    Mark b;
    b.n = roof ? vec(0, 0, 1) : fn;
    b.d = inPlane(turned(n, b.n, d), b.n, n * -1.f);
    const float on = std::max(0.12f, std::min(0.5f, dot(f.at - e, b.d) + 0.25f));
    b.p = f.at + b.d * (on - dot(f.at - e, b.d) * 0.f);
    if (roof) {
        // room to stand there? (the floor of a gallery is no roof)
        const Hit up = ray(b.p + vec(0, 0, 0.35f), vec(0, 0, 1), 1.6f);
        if (up.hit) {
            r.m.p = lo;
            return finish(r, End::Off, "no room over the edge");
        }
        Hit h;
        float g;
        if (under(b.p, b.n, 0.6f, 0.5f, h, g)) b.p = b.p - b.n * g;
    } else {
        Hit h;
        float g;
        if (under(b.p, b.n, 0.7f, 1.0f, h, g)) {
            b.p = b.p - b.n * g;
            if (h.haveN && dot(h.n, b.n) > 0.8f) b.n = h.n, b.d = inPlane(b.d, b.n, b.d);
        }
    }
    r.m.p = lo - n * std::max(0.f, gl);
    startArc(r, b, roof ? End::Roof : End::None, g_hag);
    if (!arcFree(r)) {  // something stands on the edge (a railing, a ceiling right over it)
        r.arc = false;
        if (roof && vault(r)) return;
        if (roof) return finish(r, End::Over, "something stands on the edge");
        if (across < 0.88f) return slide();
        return finish(r, End::Off, "no way round the corner");
    }
}

// DIST metres on over whatever comes, in DT seconds
// (tests: the way his hips really go within a tick, corners and all; the straight line from picture to picture cuts them)
void trail(const Runner& r) {
    if (g_trailOn && g_trail.size() < 200) g_trail.push_back(r.m.p + r.m.n * g_hag);
}
void advance(Runner& r, float dist, float v, float dt) {
    const float total = std::max(dist, 0.001f);
    r.sinceTurn += dt;
    if (r.sinceTurn > 0.8f) r.turns = 0;
    for (int guard = 0; dist > 0.001f && r.end == End::None && guard < 60; guard++) {
        trail(r);
        if (r.arc) {
            const float st = std::min({dist, r.arcLen - r.arcS, 0.6f});
            r.arcS += st, dist -= st;
            evalArc(r);
            if (r.arcS >= r.arcLen - 0.001f) {
                r.m = r.b;
                r.arc = false;
                if (r.arcEnd != End::None) finish(r, r.arcEnd, r.arcEnd == End::Roof ? "on the roof" : "on the ground");
                else if (r.turns > 6) finish(r, End::Off, "too many corners at once");
            }
            continue;
        }
        float st = std::min(dist, kStep);
        if (r.obH > 0.f) st = std::min(st, std::max(0.25f, r.obD + 0.35f));  // no further past a ledge than that without a look ahead
        const float tau = dt * st / total;
        // ---- what comes along the surface
        if (r.obH <= 0.f && r.gap <= 0.f && r.free < st + 0.4f) {
            const float look = clampf(v * 0.28f, 1.6f, 9.f);
            Hit f = ray(r.m.p + r.m.n * 0.30f, r.m.d, look);
            for (float at : {0.85f, 1.35f, 1.8f}) {
                const Hit f2 = ray(r.m.p + r.m.n * at, r.m.d, at > 1.5f ? std::min(look, f.hit ? f.d : look) : look);
                // (on the way to the house: an awning is no ground that rises before him, the wall right behind it counts. He went through
                // both at the Arcadia tower's door, test 2026-12-26 06:58)
                const auto flat = [&](const Hit& a) { return a.haveN && dot(a.n, r.m.n) > 0.6f; };
                if (f2.hit && (!f.hit || f2.d < f.d - 0.3f || (r.force && flat(f) && !flat(f2) && f2.d < f.d + 1.6f))) f = f2;
            }
            // Still on the way to the house and nothing at his feet: an open entrance. The wall over it is what he runs up (the Arcadia tower,
            // level 3, 2026-12-25 23:53:32: he went in under it, through its floor and under the map).
            if (r.force && !f.hit) {
                for (float up : {2.4f, 3.2f, 4.2f}) {
                    const Hit w = ray(r.m.p + r.m.n * up, r.m.d, look);
                    if (!w.hit || !w.haveN || std::fabs(w.n.z) > 0.4f || dot(w.n, r.m.d) > -0.3f) continue;
                    const Hit w2 = ray(r.m.p + r.m.n * (up + 0.9f), r.m.d, w.d + 0.6f);  // (a wall, and not the lip of an awning)
                    if (!w2.hit || std::fabs(w2.d - w.d) > 0.6f) continue;
                    f = w;
                    break;
                }
            }
            r.free = look, r.moved = 0;
            if (f.hit) {
                const V fn = f.haveN ? f.n : r.m.d * -1.f;
                if (dot(fn, r.m.n) > 0.6f) r.free = std::max(f.d, 0.5f);  // the same surface bending towards him: the ray down has it
                else {
                    const float h = r.force ? -1.f : standsOut(r.m, f.d);
                    if (h > 0.f) r.obH = h, r.obD = std::max(0.f, f.d - 0.25f), r.free = f.d;
                    else {
                        const float R0 = clampf(v * 0.045f, 0.8f, 2.0f);
                        const bool over = fn.z < -0.45f && r.m.d.z > 0.3f;  // an overhang
                        const float stop = over ? 1.1f : R0;
                        if (f.d > stop + 0.02f) {
                            st = std::min(st, f.d - stop);
                            r.free = f.d - stop;
                        } else if (over) {
                            finish(r, End::Off, "an overhang");
                            break;
                        } else {
                            r.force = false;
                            bool onto = turnInto(r, f, f.d, v);
                            // from the ground, at a foot that leans towards him or stands open: onto what is above it
                            for (float up : {1.4f, 2.2f, 3.1f, 4.2f}) {
                                if (onto || r.m.n.z < 0.75f) break;
                                const Hit w = ray(r.m.p + r.m.n * up, r.m.d, f.d + 3.5f);
                                if (w.hit && w.haveN && std::fabs(w.n.z) < 0.4f && dot(w.n, r.m.d) < -0.3f) onto = turnInto(r, w, w.d, v);
                            }
                            if (!onto) finish(r, r.m.d.z > 0.3f ? End::Over : End::Off, "nothing to run on ahead");
                            continue;
                        }
                    }
                }
            }
        }
        if (r.force) r.free = std::min(r.free, 0.9f);  // (his height changes on the way there: look again)
        // ---- a step along it
        const V p0 = r.m.p;
        V p1 = p0 + r.m.d * st;
        if (r.obH > 0.f) {  // up in time for what stands out
            const float before = std::max(r.obH * 1.4f, v * 0.075f);  // so long before it he begins to lift off
            const float k = r.obD > before + st ? 0.f : r.obD > st ? st / r.obD : 1.f;
            const float up = r.obH * k;
            p1 = p1 + r.m.n * up;
            r.obH -= up, r.obD -= st;
            if (r.obD <= 0.f || r.obH < 0.01f) r.obH = r.obD = 0.f, r.free = 0.6f;
        }
        r.free -= st;
        dist -= st;
        Hit h;
        float g = 0;
        if (r.force && r.m.n.z > 0.75f) {  // not on it yet: straight on to the wall ahead, over the ground or through the air
            if (under(p1, r.m.n, 0.9f, 0.6f, h, g)) p1 = p1 - r.m.n * (g < 0.f ? g : std::min(g, 0.25f * st));
            r.m.p = p1;
            if ((r.forceS += st) > r.forceMax) finish(r, End::Floor, "the wall was not there");
            continue;
        }
        if (under(p1, r.m.n, 0.9f, 3.3f, h, g)) {
            r.gap = 0;
            const bool sameWay = !h.haveN || dot(h.n, r.m.n) > 0.45f;
            if (g < 0.f) p1 = p1 - r.m.n * g;
            else if (r.obH <= 0.f && sameWay) {
                const bool bends = h.haveN && dot(h.n, r.m.d) > 0.04f;  // it falls away in front of him: a round wall
                const float close = 1.f - std::exp(-tau / (bends && g < 0.6f ? 0.02f : g < 0.12f ? 0.05f : 0.075f));
                p1 = p1 - r.m.n * std::min(g * close, std::max(7.f, v * 0.7f) * tau + (bends ? g : 0.02f));
            }
            if (h.haveN && sameWay) {
                r.m.n = norm(r.m.n + (h.n - r.m.n) * (1.f - std::exp(-st / 0.8f)), r.m.n);
                r.m.d = inPlane(r.m.d, r.m.n, r.m.d);
            }
            if ((r.moved += std::fabs(dot(p1 - p0 - r.m.d * st, r.m.n))) > 0.25f) r.free = std::min(r.free, 0.3f), r.moved = 0;
            r.m.p = p1;
            if (r.m.n.z > 0.75f) finish(r, r.m.d.z < 0.f ? End::Floor : End::Roof, "the wall lies flat here");
            else if (r.m.n.z < -0.5f) finish(r, End::Off, "the wall leans over");
        } else if (r.gap > 0.f) {
            r.gap -= st;
            r.m.p = p1;
            if (r.gap <= 0.f && !vault(r)) finish(r, r.m.d.z > 0.35f ? End::Over : End::Off, "the gap was too long");
        } else {
            Hit h0;
            float g0 = 0;
            if (!under(p0, r.m.n, 0.9f, 3.3f, h0, g0)) g0 = 0;
            r.free = 0;
            edge(r, p0, p1, g0);
        }
    }
    trail(r);
}

// ---- is that a house? High, wide, steep, and no fence.
// A whole tick along it. His hips must not go through anything on the way: what the looks ahead missed (a thin ledge, something
// that begins where he was in the air) is found here, and the tick is done again with that in the way.
void onward(Runner& r, float dist, float v, float dt) {
    const Runner was = r;
    g_trail.clear();
    advance(r, dist, v, dt);
    // Still on the way to the wall and a slope in between, a rock's foot: he went into the mountain behind it and had to be fetched
    // back (test 2026-12-26 06:46:41). Then it is no wall for him: on along the ground from where he was.
    if (was.force && !was.arc && !r.arc) {
        const V a = was.m.p + was.m.n * g_hag, way = r.m.p + r.m.n * g_hag - a;
        const float l = len(way);
        const Hit h = l < 0.05f ? Hit{} : ray(a, way * (1.f / l), l);
        const bool slope = h.hit && h.haveN && h.n.z > 0.2f;
        if (slope || (h.hit && (r.force || r.end != End::None))) {  // (or a wall the looks ahead missed)
            r = was;
            g_trail.clear();
            block(now() + 0.7);
            return finish(r, End::Floor, slope ? "a slope before it" : "something before it");
        }
    }
    for (int again = 0; again < 3; again++) {
        if (was.arc || r.arc || was.force || r.force || r.turns != was.turns || r.end != End::None) return;
        const V a = was.m.p + was.m.n * g_hag, b = r.m.p + r.m.n * g_hag, way = b - a;
        const float l = len(way);
        if (l < 0.05f) return;
        const Hit h = ray(a, way * (1.f / l), l);
        if (!h.hit) return;
        r = was;
        g_trail.clear();
        r.gap = 0;
        const float up = standsOut(r.m, h.d);
        static double said = 0;
        if (now() - said > 0.5) said = now(), log("wall: something right before him, %.2f m ahead, %s", h.d, up > 0.f ? "over it" : "no way over it");
        if (up <= 0.f) {
            r.free = 0, r.obH = 0;
            r.m.p = r.m.p + r.m.d * std::max(0.f, h.d - 0.9f);
            if (h.haveN && h.n.z > 0.7f && turnInto(r, h, std::max(0.3f, std::min(h.d, 0.9f)), v)) return;
            return finish(r, End::Off, "something in his way");
        }
        r.obH = std::max(r.obH, up + 0.3f * again), r.obD = std::min(r.obD > 0.f ? r.obD : 1e9f, std::max(0.f, h.d - 0.3f)), r.free = h.d;
        advance(r, dist, v, dt);
    }
}

// Less than five and a half metres high and nothing behind it. A low house has a roof behind its wall; a garden wall has not, nor have
// the four metres of mesh and canvas round a tennis court (2026-12-25 23:29: he ran up that).
bool standsFree(const Vector3& at, float z, const V& n) {
    for (float h : {5.6f, 7.0f}) if (ray(vec(at.x, at.y, z + h) + n * 1.3f, n * -1.f, 6.3f).hit) return false;  // (an upper floor set back: the villa)
    for (float q : {0.8f, 1.5f, 3.0f, 4.5f}) if (ray(vec(at.x, at.y, z + 7.0f) - n * q, vec(0, 0, -1), 4.7f).hit) return false;
    return true;
}
bool building(const V& feet, const collide::Face& f, bool air, float& top, const char*& why) {
    top = 0;
    if (f.fence) return why = "a fence", false;
    if (!f.haveN) return why = "no direction", false;
    if (std::fabs(f.n.z) > 0.55f) return why = "not steep", false;
    const V n = norm(vec(f.n.x, f.n.y, 0), vec(1, 0, 0)), side = vec(-n.y, n.x, 0);
    const float slant = std::fabs(f.n.z) / std::max(0.3f, std::sqrt(1.f - f.n.z * f.n.z));
    auto wallAt = [&](float h, float s) {
        const Hit w = ray(vec(f.at.x, f.at.y, feet.z + h) + n * 1.3f + side * s, n * -1.f, 1.3f + 1.4f + std::max(0.f, h) * slant);
        return w.hit && (!w.haveN || (std::fabs(w.n.z) < 0.75f && dot(w.n, n) > 0.35f));
    };
    int miss = 0;
    for (float h : {0.9f, 1.9f, 2.7f, 3.6f, 4.6f}) {
        if (wallAt(h, 0.f)) top = h;
        else if (++miss > 1) break;
    }
    if (top < 4.6f) {  // a front in bands with openings between them (a parking deck, galleries): he runs over the openings
        float last = 0, high = 0, gap = 0;
        int hits = 0, all = 0, wideAt = 0;
        for (float h = 0.5f; h < 9.8f; h += 0.75f, all++) {
            const Hit w = ray(vec(f.at.x, f.at.y, feet.z + h) + n * 1.6f, n * -1.f, 2.7f);
            if (!w.hit || (w.haveN && dot(w.n, n) < 0.2f)) {
                if (h - last > 3.4f) break;
                continue;
            }
            gap = std::max(gap, h - last), last = high = h, hits++;
            if (h > 1.5f && wideAt < 2) wideAt += ray(vec(f.at.x, f.at.y, feet.z + h) + n * 1.6f + side * 1.1f, n * -1.f, 2.7f).hit && ray(vec(f.at.x, f.at.y, feet.z + h) + n * 1.6f - side * 1.1f, n * -1.f, 2.7f).hit;
        }
        if (high > 5.5f && hits >= 5 && gap < 3.4f && wideAt >= 2) return top = high, true;
    }
    if (air ? top < 1.9f : top < 2.6f) return why = "too low", false;
    if (!air && (top < 4.5f || !wallAt(5.6f, 0.f)) && standsFree(f.at, feet.z, n)) return why = "a low wall", false;
    int wide = 0;
    for (float s : {-1.1f, -0.6f, 0.6f, 1.1f}) wide += wallAt(1.9f, s) || wallAt(2.7f, s);
    if (wide < 2) return why = "too narrow", false;
    if (f.ent.valid()) {
        const collide::Kind k = collide::kindOf(f.ent, f.at);
        if (k != collide::Wall && k != collide::Door) return why = collide::kindName(k), false;
        float l = 0, w = 0, h = 0;
        if (k == collide::Wall && collide::sizeOf(f.ent, l, w, h) && (h < 4.2f || l < 2.5f)) return why = "only a thing", false;  // a booth, a shelter, a sign
    }
    return true;
}
// ---- something low in front of the house (a garden wall, a terrace, a porch, a fence): he leaps over it onto the front.
struct Leap {
    bool ok = false;
    V at{}, n{};       // the front, at the height he comes to it
    float hc = 0, b = 0, a = 0;  // clear from this height on; how deep what stands before it is; where he takes off (before the front)
    float dh = 0, th = 0, mix = 0;
    double t = -10;
};
Leap g_leap;
bool leapArc(const Mark& m, const Leap& L, float dh, float th, float mix, Runner& r) {
    r.m = m;
    Mark b;
    b.n = L.n;
    b.d = inPlane(turned(m.n, L.n, m.d), L.n, vec(0, 0, 1));
    if (b.d.z < 0.3f) b.d = norm(b.d + vec(0, 0, 0.5f));
    b.d = inPlane(b.d, b.n, vec(0, 0, 1));
    b.p = L.at + b.d * (dh / std::max(0.4f, b.d.z));
    Hit h;
    float g = 0;
    if (!under(b.p, b.n, 1.2f, 1.2f, h, g)) return false;
    b.p = b.p - b.n * g;
    if (h.haveN && dot(h.n, b.n) > 0.8f) b.n = h.n, b.d = inPlane(b.d, b.n, b.d);
    startArc(r, b, End::None, g_hag);
    const float ch = len(b.p - m.p);
    r.ta = (m.d * std::cos(th) + vec(0, 0, 1) * std::sin(th)) * (ch * 1.3f);
    r.tb = (b.d * std::cos(mix) - b.n * std::sin(mix)) * ch;  // MIX: how much he comes onto the wall head on
    float l = 0;
    V was = r.a.p;
    for (int i = 1; i <= 8; i++) {
        r.arcS = r.arcLen * i / 8.f;
        evalArc(r);
        l += len(r.m.p - was);
        was = r.m.p;
    }
    r.arcS = 0, r.arcLen = std::max(0.5f, l);
    r.m = r.a;
    return true;
}
// the front as a profile: how far away it is at each height
constexpr int kProf = 12;
const float kProfH[kProf] = {0.5f, 1.1f, 1.8f, 2.6f, 3.5f, 4.6f, 6.0f, 7.5f, 9.0f, 10.5f, 12.0f, 13.5f};
void profile(const V& feet, const V& d, float reach, const Ped& p, const Entity& carrier, collide::Face* f) {
    for (int i = 0; i < kProf; i++) f[i] = collide::solid(vec(feet.x, feet.y, feet.z + kProfH[i]), d, reach, p, carrier);
}
// Something of the upper house stands so far out over its ground floor that he can't run round it from below
bool overhung(const collide::Face* f) {
    float low = 1e9f;
    for (int i = 0; i < kProf; i++) {
        if (!f[i].hit) continue;
        if (i > 3 && low < 1e8f && f[i].dist < low - 2.4f) return true;
        low = std::min(low, f[i].dist);
    }
    return false;
}
bool fitLeap(const V& feet, const V& d, float v, Leap& L, const char*& why) {
    L.a = L.b + clampf(L.hc * 1.3f, 1.8f, 9.f) + v * 0.03f;
    // an arc that is free, seen from where he will take off
    Mark m;
    m.p = vec(L.at.x - d.x * L.a, L.at.y - d.y * L.a, feet.z), m.n = vec(0, 0, 1), m.d = d;
    const bool deep = L.b > 1.6f;
    for (float th : {0.3f, 0.55f, 0.8f, 1.05f})
        for (float mix : {deep ? 1.25f : 0.f, deep ? 0.6f : 0.9f})
            for (float dh : {deep ? 2.2f : 0.7f, deep ? 3.4f : 1.7f, 3.0f}) {
                Runner r;
                if (!leapArc(m, L, dh, th, mix, r) || !arcFree(r)) continue;
                L.dh = dh, L.th = th, L.mix = mix, L.ok = true;
                return true;
            }
    return why = "no free way over it", false;
}
// A roof over the entrance, a balcony: thin, but too deep to run round from below. He takes off before it and comes onto the wall above it.
// 0: nothing there he could not run round; 1: planned; -1: no way
int canopy(const V& feet, const V& d, float v, const collide::Face& f, float from, float before, const Ped& p, const Entity& carrier, Leap& L, const char*& why) {
    const V n = norm(vec(f.n.x, f.n.y, 0), vec(1, 0, 0));
    const V w = vec(f.at.x, f.at.y, feet.z + from);  // FROM: over what stands low before the house (BEFORE metres deep)
    const Hit u = ray(w + n * 0.8f, vec(0, 0, 1), 9.f);
    if (!u.hit) return 0;
    const float hu = from + u.d;
    float deep = 0.8f;
    for (float q : {1.9f, 2.8f, 3.8f, 5.0f, 6.4f, 7.8f}) {
        if (!ray(w + n * q, vec(0, 0, 1), u.d + 1.5f).hit) break;
        deep = q;
    }
    if (deep < 2.f) return 0;
    const Hit o = ray(vec(w.x, w.y, feet.z + hu + 5.f) + n * 0.8f, vec(0, 0, -1), 5.f);
    if (!o.hit || o.d < 0.05f) return why = "the house itself stands out", -1;
    const float ht = hu + 5.f - o.d;
    if (ht > 11.f) return why = "too high up", -1;
    const collide::Face g = collide::solid(vec(feet.x, feet.y, feet.z + ht + 0.7f), d, f.dist + 3.f, p, carrier);
    if (!g.hit || !g.haveN || std::fabs(g.n.z) > 0.55f) return why = "no wall above it", -1;
    L = Leap{};
    L.at = g.at, L.n = norm(g.n);
    L.hc = ht + 0.4f, L.b = std::max(before, deep + 0.7f);
    return fitLeap(feet, d, v, L, why) ? 1 : -1;
}
// A garden wall some way before the house: he jumps over it and the run at the house goes on.
struct LowWall {
    V at{};  // its near side, on the ground
    float h = 0, thick = 0;
    double t = -10;
} g_low;
bool lowWall(const V& feet, const V& d, const collide::Face* f, const Ped& p, const Entity& carrier, const char*& why) {
    float first = 1e9f;
    int top = -1;
    for (int i = 0; i < 5; i++) if (f[i].hit) first = std::min(first, f[i].dist);
    if (first > 1e8f) return why = "nothing low there", false;
    for (int i = 0; i < 6; i++) if (f[i].hit && f[i].dist < first + 1.5f) top = i;
    if (top < 0 || top > 4) return why = "too high to jump over", false;
    const Hit lid = ray(vec(feet.x + d.x * (first + 0.5f), feet.y + d.y * (first + 0.5f), feet.z + kProfH[top + 1] + 0.1f), vec(0, 0, 1), 4.2f - kProfH[top + 1]);
    const float hi = lid.hit ? kProfH[top + 1] + 0.1f + lid.d - 0.1f : 4.2f;  // (from well above it: a ray that begins in the wall sees nothing)
    LowWall w;
    for (float q : {0.25f, 0.9f, 1.8f, 2.8f, 3.8f}) {
        const Hit g = ray(vec(feet.x + d.x * (first + q), feet.y + d.y * (first + q), feet.z + hi), vec(0, 0, -1), hi + 0.5f);
        const float z = g.hit ? hi - g.d : -0.5f;
        if (z > std::max(0.35f, w.h - 0.6f)) w.h = std::max(w.h, z), w.thick = q;
        else if (q > 0.5f) break;
    }
    // (thin things, a railing on it: seen from the side)
    float side = kProfH[top];
    for (int i = 0; i < 14 && side < 3.f && ray(vec(feet.x, feet.y, feet.z + side), d, first + 1.6f).hit; i++) side += 0.2f;
    w.h = std::max(w.h, side);
    if (w.thick > 3.f) return why = "too deep to jump over", false;
    if (w.h > 2.7f) return why = "too high to jump over", false;
    // The house behind it. An entrance, a gallery or a window may be open at one height or two (Arcadia, 2026-12-25 23:33): three of five
    // heights have to show the same front, and what stands nearer than that front must not be in the way of a run at it.
    float was = 0;
    int shows = 0, seen = 0;
    const char* no = "no house behind it";
    for (float h : {1.3f, 2.8f, 4.4f, 6.5f, 9.0f}) {
        const collide::Face g = collide::solid(vec(feet.x, feet.y, feet.z + w.h + h), d, first + 34.f, p, carrier);
        if (!g.hit || !g.haveN) continue;
        if (g.fence || std::fabs(g.n.z) > 0.55f) { if (++seen > 2) break; continue; }
        const V n = norm(vec(g.n.x, g.n.y, 0), vec(1, 0, 0));
        if (-dot(n, d) < 0.42f || (was > 0 && std::fabs(g.dist - was) > 9.f)) { no = "no house front behind it"; if (++seen > 2) break; continue; }
        if (g.ent.valid()) {
            const collide::Kind k = collide::kindOf(g.ent, g.at);
            if (k != collide::Wall && k != collide::Door) return why = collide::kindName(k), false;
        }
        was = g.dist, shows++;
    }
    if (shows < 3) return why = no, false;
    w.at = vec(feet.x + d.x * first, feet.y + d.y * first, feet.z);
    g_low = w;
    return true;
}
bool planLeap(const V& feet, const V& d, float v, const collide::Face* f, Leap& L, const char*& why) {
    constexpr int N = kProf;
    const float* H = kProfH;
    int at = -1;
    for (int i = 0; i < N - 2 && at < 0; i++) {
        if (!f[i].hit || !f[i].haveN || f[i].fence || std::fabs(f[i].n.z) > 0.55f) continue;
        const V n = norm(vec(f[i].n.x, f[i].n.y, 0), vec(1, 0, 0));
        if (-dot(n, d) < 0.42f) continue;
        bool wall = true;
        for (int j = i + 1; j < N && H[j] <= H[i] + 2.9f && wall; j++) wall = f[j].hit && f[j].dist > f[i].dist - 0.6f && f[j].dist < f[i].dist + 1.6f;
        for (int j = i + 1; j < N && wall; j++) wall = !f[j].hit || f[j].dist > f[i].dist - 2.4f;  // (more than that he can't run round)
        if (wall && i) at = i;
    }
    if (at < 0) return why = "no house behind it", false;
    float nearest = f[at].dist;
    for (int i = 0; i < at; i++) if (f[i].hit) nearest = std::min(nearest, f[i].dist);
    L = Leap{};
    L.hc = H[at], L.b = f[at].dist - nearest;
    if (L.b > 7.5f) return why = "too far behind it", false;
    if (f[at].ent.valid()) {
        const collide::Kind k = collide::kindOf(f[at].ent, f[at].at);
        if (k != collide::Wall && k != collide::Door) return why = collide::kindName(k), false;
    }
    L.at = f[at].at, L.n = norm(f[at].n);
    if (standsFree(L.at, feet.z, norm(vec(L.n.x, L.n.y, 0), vec(1, 0, 0)))) return why = "a low wall behind it", false;
    return fitLeap(feet, d, v, L, why);
}

// Up there still? For a while after the last wall, and as long as he stays on the roof he came up to (a railing on a bridge is no
// parapet to be leapt over, so it has to be a roof he climbed).
bool onRoof(const V& at, double t) {
    if (at.z < g_streetZ + 3.f) return false;
    if (t - std::max(g_topT, g_lastT) < 45.0) return true;
    return g_topT > 0 && std::fabs(at.z - g_topAt.z) < 5.f && std::hypot(at.x - g_topAt.x, at.y - g_topAt.y) < 120.f;
}
void begin(const Mark& m, float v, bool flip, const Ped& p, const Entity& carrier, double t, bool force) {
    if (!onRoof(m.p, t)) g_streetZ = m.p.z;
    const float dtn = R.dtNext;
    R = Run{};
    R.on = true, R.flip = flip;
    R.dtNext = dtn;
    R.r.m = m;
    R.r.force = force;
    R.v = t - g_topT < 0.3 ? std::max(v, 0.92f * g_topV) : v;
    R.t0 = t;
    R.z0 = R.top = m.p.z;
    R.ped = p, R.carrier = carrier;
}
// On a roof: its parapet or railing ahead. What is behind: more roof (he jumps over it) or the way down (over it and down the wall)?
// 0: nothing to do with it; 1: it is coming, do not brake; 2: he swings over it; 3: he jumps, UP so fast.
int parapet(const V& feet, const V& d, float v, float dist, const Ped& p, const Entity& carrier, float dt, double t, float& up, const char*& why) {
    float H = 0;
    for (float h : {0.35f, 0.7f, 1.1f, 1.6f, 2.1f}) if (ray(feet + vec(0, 0, h), d, dist + 1.2f).hit) H = h;
    if (H <= 0.f) return why = "nothing there", 0;
    if (ray(feet + vec(0, 0, 2.6f), d, dist + 1.2f).hit) return why = "too high", 0;
    const float probe = 3.2f;
    float q = 0, behind = -100;
    bool past = false;
    for (float x = 0.15f; x < 2.6f; x += 0.3f) {
        const Hit g = ray(feet + d * (dist + x) + vec(0, 0, probe), vec(0, 0, -1), probe + 3.5f);
        const float z = g.hit ? probe - g.d : -100.f;
        if (z > 0.3f) H = std::max(H, std::min(z, 2.5f)), past = false;
        else if (!past) past = true, q = x, behind = z;
        else {
            behind = std::max(behind, z);
            break;
        }
    }
    if (!past) return why = "too deep", 0;
    H += 0.12f;
    if (behind < -3.f) {  // the way down
        if (dist > v * dt * 1.2f + std::max(1.0f, v * 0.03f)) return 1;
        const float x = dist + q;
        V n{};
        int have = 0;
        Hit at;
        for (float h : {0.8f, 1.6f, 2.8f}) {
            const Hit w = ray(feet + d * (x + 1.6f) - vec(0, 0, h), d * -1.f, 4.0f);
            if (!w.hit || !w.haveN || std::fabs(w.n.z) > 0.5f || dot(w.n, d) < 0.4f) continue;
            have++, n = n + w.n;
            if (h < 2.f) at = w;
        }
        if (have >= 2 && at.hit) {
            Mark m, b;
            m.p = feet, m.n = vec(0, 0, 1), m.d = d;
            b.n = norm(n), b.d = inPlane(vec(0, 0, -1), b.n, vec(0, 0, -1)), b.p = at.at;
            for (float k : {1.6f, 2.4f, 3.4f, 4.6f})
                for (float a : {0.35f, 0.9f}) {
                    Runner w;
                    w.m = m;
                    startArc(w, b, End::None, g_hag);
                    w.ta = (d * a + vec(0, 0, 1)) * ((H + 0.3f) * k), w.tb = b.d * ((H + 1.4f) * 1.5f) - b.n * 1.2f;
                    trueLen(w);
                    if (!arcFree(w)) continue;
                    begin(m, v, true, p, carrier, t, false);
                    R.r = w;
                    log("wall: over the parapet (%.1f m high) and down at %.0f km/h, %.1f m ahead (at %.1f %.1f %.1f)", H, v * 3.6f, dist, at.at.x, at.at.y, at.at.z);
                    return 2;
                }
        }
    }
    const float v0 = std::sqrt(2.f * cfg.fallGravity * (H + 0.45f)), reach = v * (v0 / cfg.fallGravity);
    if (dist + q * 0.5f > reach + v * dt * 0.5f) return 1;
    up = v0;
    if (dist < std::max(0.7f, reach * 0.45f)) g_hopZ = feet.z + H;  // too near for a leap at speed
    log("wall: over what stands on the roof: %.1f m high, %.1f m deep, %.1f m ahead at %.0f km/h, behind it %.1f", H, q, dist, v * 3.6f, behind);
    return 3;
}
const char* endName(End e) { return e == End::Roof ? "roof" : e == End::Floor ? "ground" : e == End::Over ? "over the top" : e == End::Off ? "let go" : e == End::Jump ? "jump" : "none"; }
void report(End e, const char* why, double t) {
    log("wall: %s (%s) after %.2f s and %.0f m, %.1f m up from its foot, now %.1f; %.0f km/h, top %.0f; corners %d, over things %d, gaps %d, vaults %d; feet off it %.2f at most (%d of %d), in it %.2f, through it %d", endName(e), why,
        t - R.t0, R.dist, R.top - R.z0, R.r.m.p.z - R.z0, R.v * 3.6f, R.vTop * 3.6f, R.corners, R.hops, R.gaps, R.r.vaults, R.floatMax, R.floatN, R.n, R.sinkMax, R.clips);
}
}  // namespace

void view(View& v) {
    v.n = R.r.m.n, v.d = R.r.m.d, v.flip = R.flip, v.p = R.r.m.p, v.v = R.v;
    if (v.n.z > 0.5f && R.r.arc) v.n = R.flip || R.r.arcEnd == End::None ? R.r.b.n : R.r.a.n, v.d = R.r.arcEnd == End::None ? R.r.b.d : R.r.a.d;
    const V right = norm(cross(v.n * -1.f, vec(0, 0, 1)), vec(0, 0, 0));
    v.side = clampf(dot(v.d, right), -1.f, 1.f);
}
bool on() { return R.on; }
double lastT() { return g_lastT; }
bool flipped() { return R.flip; }
void block(double until) { g_blockT = std::max(g_blockT, until); }
bool leapTo(const Vector3& foot, const Vector3& n0, const Vector3& d, float v, float& heading, float& speed, float& rise) {
    const V n = norm(vec(n0.x, n0.y, 0), vec(1, 0, 0)), from = foot + n0 * 1.0f + vec(0, 0, 0.4f);
    const V go = norm(n + vec(d.x, d.y, 0) * 0.7f, n);
    float best = 1e9f, dist = 0;
    V u{}, at{};
    for (int i = 0; i < 15; i++) {
        const float a = (i + 1) / 2 * 8.f * (i & 1 ? 1.f : -1.f) * kDeg;  // 0, 8, -8 ... 56 degrees to either side
        const V w = rotate(go, vec(0, 0, 1), a);
        if (dot(w, n) < 0.3f) continue;
        const Hit h = ray(from, w, 130.f);
        if (!h.hit || !h.haveN || h.d < 4.f || std::fabs(h.n.z) > 0.35f || h.e.valid() && (ENTITY::IS_ENTITY_A_VEHICLE(h.e) || ENTITY::IS_ENTITY_A_PED(h.e))) continue;
        const V nh = norm(vec(h.n.x, h.n.y, 0)), side = vec(-nh.y, nh.x, 0);
        if (-dot(nh, w) < 0.5f) continue;
        // a house: goes on above and to both sides
        bool wide = true;
        for (float z : {1.5f, 6.f}) for (float q : {-1.3f, 1.3f}) if (wide) wide = ray(h.at + nh * 1.5f + side * q + vec(0, 0, z), nh * -1.f, 3.2f).hit;
        if (!wide) continue;
        const float cost = h.d + std::fabs(a) / kDeg * 0.45f;
        if (cost < best) best = cost, dist = h.d, u = w, at = h.at;
    }
    if (best > 1e8f) return false;
    speed = clampf(std::max(v * 0.75f, dist / 1.4f), 16.f, 62.f);
    const float T = dist / speed;
    rise = clampf(9.81f * T, 4.5f, 13.f);  // he is there at the top of the leap
    // is the way over free (a tree, a bridge, a cable car)?
    const V half = from + u * (dist * 0.5f) + vec(0, 0, rise * T * 0.5f - 9.81f * T * T * 0.125f);
    const float l = len(half - from);
    if (ray(from, (half - from) * (1.f / l), l).hit) return false;
    heading = dirHeading(u.x, u.y);
    log("wall: a house across from this one: %.0f m to it at %.1f %.1f %.1f, there in %.2f s", dist, at.x, at.y, at.z, T);
    return true;
}
void needRelease() { g_release = true; }
void grounded() { g_release = false; }
float hopZ() { return g_hopZ; }
bool street(float& z) {
    z = g_streetZ;
    return now() - std::max(g_lastT, g_roofT) < 45.0;
}
void stands(const Vector3& feet, double t) {
    if (onRoof(feet, t)) g_roofT = t;
}
void body(Vector3& f, Vector3& u) { f = g_front, u = g_up; }
void setBody(const Vector3& f, const Vector3& u) { g_up = norm(u), g_front = inPlane(f, g_up, vec(0, 1, 0)); }
void euler(const Vector3& f0, const Vector3& u0, float yaw0, Vector3& rot) {
    const float c = std::cos(-yaw0 * kDeg), s = std::sin(-yaw0 * kDeg);
    auto turn = [&](const V& a) { return vec(a.x * c - a.y * s, a.x * s + a.y * c, a.z); };
    const V f = turn(f0), u = turn(u0), r = cross(f, u);
    const float pitch = std::asin(clampf(f.z, -1.f, 1.f));
    float roll = 0, yaw = 0;
    if (std::fabs(f.z) > 0.9995f) yaw = std::atan2(r.y, r.x);
    else yaw = std::atan2(-f.x, f.y), roll = std::atan2(-r.z, u.z);
    rot = vec(pitch, roll, yaw);
}
bool settle(const Vector3& f, const Vector3& u, float dt) {
    const float k = 1.f - std::exp(-dt / 0.075f);
    const V up = norm(u), front = inPlane(f, up, vec(0, 1, 0));
    // the whole turn at once: first the way his head points, then round that
    const V f1 = turned(g_up, up, g_front);
    g_front = turned(g_up, up, g_front, k);
    g_up = slerpDir(g_up, up, k);
    float ang = std::atan2(dot(cross(f1, front), up), dot(f1, front));
    g_front = inPlane(rotate(g_front, g_up, ang * k), g_up, front);
    return !(dot(g_up, up) > 0.9990f && dot(g_front, front) > 0.9990f);
}

// A tunnel, a hall, a parking deck: a ceiling over him and all along the metres he came. Its walls are not run up: he went up
// a road tunnel's wall, through it and onto the tube, inside the mountain (test 2026-12-26 05:54:57, 344 km/h).
bool covered(const V& feet, const V& d) {
    for (float back : {0.f, 5.f, 10.f})
        if (!ray(feet - d * back + vec(0, 0, 1.2f), vec(0, 0, 1), 14.f).hit) return false;
    return true;
}
int ahead(const Vector3& feet, float dx, float dy, float v, const collide::Face& f, const Ped& p, const Entity& carrier, float dt, double t, bool air, float& up) {
    g_hopZ = -1e9f;
    if (!cfg.wallOn || R.on || t < g_blockT || g_release) return 0;
    // (out of the air, off a wall or over the garden wall before the house, he may be slow for a moment)
    if (v * 3.6f < (air && t - std::max({g_topT, g_lastT, g_overT}) < 3.0 ? 14.f : cfg.wallMinKmh)) return 0;
    if (!f.hit || !f.haveN) return 0;
    const V n = norm(vec(f.n.x, f.n.y, 0), vec(1, 0, 0));
    const float into = -(dx * n.x + dy * n.y);
    if (into < 0.42f) return 0;  // flatter than 25 degrees: along it
    R.ped = p, R.carrier = carrier;
    if (!(air && t - std::max(g_topT, g_lastT) < 3.0) && covered(feet, vec(dx, dy, 0))) {
        static double said = -10;
        if (t - said > 2.0) log("wall: not up in here (a ceiling over him and behind him: a tunnel or a hall), %.0f km/h, at %.1f %.1f %.1f", v * 3.6f, feet.x, feet.y, feet.z);
        said = t;
        return 0;
    }
    float top = 0;
    const char* why = "";
    Mark m;
    m.p = feet, m.n = vec(0, 0, 1), m.d = norm(vec(dx, dy, 0));
    // something low in front of the house: planned once, then the same leap till he is there
    if (g_low.t > 0 && t - g_low.t < 0.35 && !air) {
        g_low.t = t;
        const float dist = dot(vec(g_low.at.x - feet.x, g_low.at.y - feet.y, 0), m.d), v0 = std::sqrt(2.f * cfg.fallGravity * (g_low.h + 0.65f));
        if (dist < 0.3f) return g_low.t = -10, 0;
        if (dist + g_low.thick * 0.5f > v * (v0 / cfg.fallGravity) + v * dt * 0.5f) return 1;
        g_low.t = -10;
        up = v0;
        g_overT = t;
        log("wall: over a low wall before the house: %.1f m high, %.1f m thick, %.1f m ahead at %.0f km/h", g_low.h, g_low.thick, dist, v * 3.6f);
        return 3;
    }
    if (g_leap.ok && t - g_leap.t < 0.35) {
        g_leap.t = t;
        const float dist = dot(vec(g_leap.at.x - feet.x, g_leap.at.y - feet.y, 0), m.d);
        if (dist < 0.3f) return g_leap.ok = false, 0;
        if (dist > g_leap.a + v * dt * 0.8f) return 1;
        Runner r;
        bool ok = false;
        const float th0 = g_leap.th, dh0 = g_leap.dh;
        for (float th : {th0, th0 + 0.2f, th0 + 0.4f}) if (!ok) ok = leapArc(m, g_leap, dh0, th, g_leap.mix, r) && arcFree(r);
        g_leap.ok = false;
        if (!ok) log("wall: the way over what stands before the house is not free from here (%.1f m before it)", dist);
        begin(m, v, false, p, carrier, t, true);
        if (ok) R.r = r;
        else R.r.forceMax = dist + g_leap.b + 4.f;
        log("wall: a leap at %.0f km/h over what stands %.1f m deep and %.1f m high before the house, %.1f m before it, onto it %.1f m up", v * 3.6f, g_leap.b, g_leap.hc, dist, ok ? r.b.p.z - feet.z : 0.f);
        return 2;
    }
    if (!building(feet, f, air, top, why)) {
        const bool other = f.ent.valid() && (ENTITY::IS_ENTITY_A_VEHICLE(f.ent) || ENTITY::IS_ENTITY_A_PED(f.ent));
        const char* why0 = "";
        if (!other && !air && onRoof(feet, t) && f.dist < std::max(6.f, v * 0.25f)) {
            const int k = parapet(feet, m.d, v, f.dist, p, carrier, dt, t, up, why0);
            if (k) return k;
        }
        static double tried = -10;
        if (!other && v * 3.6f >= cfg.wallMinKmh && f.dist < clampf(v * 0.45f, 8.f, 32.f) && t - tried > 0.12) {
            tried = t;
            const char* why2 = "";
            collide::Face pr[kProf];
            profile(feet, m.d, f.dist + 9.f, p, carrier, pr);
            if (planLeap(feet, m.d, v, pr, g_leap, why2)) {
                // and a roof over the entrance behind that?
                collide::Face on;
                on.at = g_leap.at, on.n = g_leap.n, on.dist = dot(vec(g_leap.at.x - feet.x, g_leap.at.y - feet.y, 0), m.d);
                Leap L2;
                const char* w2 = "";
                if (canopy(feet, m.d, v, on, g_leap.hc + 0.2f, g_leap.b, p, carrier, L2, w2) > 0) g_leap = L2;
                g_leap.t = t;
                return 1;
            }
            const char* why3 = "";
            if (!air && v > 14.f && lowWall(feet, m.d, pr, p, carrier, why3)) {
                g_low.t = t;
                return 1;
            }
            static double said = -10;
            if (t - said > (cfg.test ? 0.05 : 0.4)) said = g_sayT = t, log("wall: not up this one (%s, seen %.1f m high; %s; %s; %s) %.1f m ahead at %.0f km/h, at %.1f %.1f %.1f", why, top, why2, why3, why0, f.dist, v * 3.6f, f.at.x, f.at.y, feet.z);
            return 0;
        }
        if (t - g_sayT > 1.0) g_sayT = t, log("wall: not up this one (%s, seen %.1f m high) %.1f m ahead at %.0f km/h, at %.1f %.1f %.1f", why, top, f.dist, v * 3.6f, f.at.x, f.at.y, feet.z);
        return 0;
    }
    // the house stands out over its ground floor: onto the front above that
    static double looked = -10;
    if (v * 3.6f >= cfg.wallMinKmh && f.dist < clampf(v * 0.45f, 8.f, 32.f) && t - looked > 0.2) {
        looked = t;
        const char* why2 = "";
        int c = canopy(feet, m.d, v, f, 0.7f, 0.f, p, carrier, g_leap, why2);
        if (c <= 0) {
            collide::Face pr[kProf];
            profile(feet, m.d, f.dist + 2.f, p, carrier, pr);
            if (overhung(pr)) c = planLeap(feet, m.d, v, pr, g_leap, why2) ? 1 : -1;
        }
        if (c > 0) {
            g_leap.t = t;
            return 1;
        }
        if (c < 0) {
            // a low roof right over his head there: he would run two steps up and fall
            const Hit lid = ray(vec(f.at.x, f.at.y, feet.z + 0.6f) + n * 0.7f, vec(0, 0, 1), 4.0f);
            g_lidT = lid.hit ? t : -10.0;
            if (t - g_sayT > 1.0) g_sayT = t, log("wall: this one stands out over its ground floor, and there is no way onto it (%s), %.1f m ahead at %.1f %.1f %.1f", why2, f.dist, f.at.x, f.at.y, feet.z);
        }
    }
    if (t - g_lidT < 0.25) return 0;
    {   // a low roof over his head that reaches too far out to be run over: two steps up, and he would fall
        Mark w;
        w.n = n, w.d = vec(0, 0, 1), w.p = vec(f.at.x, f.at.y, feet.z + 0.8f);
        const Hit lid = ray(w.p + n * 0.85f, w.d, 3.0f);
        if (lid.hit && (!lid.haveN || lid.n.z < -0.45f) && standsOut(w, lid.d) <= 0.f) {
            g_lidT = t;
            if (t - g_sayT > 1.0) g_sayT = t, log("wall: not up this one (a roof %.1f m over the ground there), %.1f m ahead at %.1f %.1f %.1f", lid.d + 0.8f, f.dist, f.at.x, f.at.y, feet.z);
            return 0;
        }
    }
    // it is his middle that goes up it, not a shoulder that would brush its corner
    bool mid = false;
    for (float h : {1.25f, 0.5f}) if (!mid) mid = ray(m.p + vec(0, 0, h), m.d, f.dist + 1.6f).hit;
    if (!mid) return 0;
    if (f.dist > clampf(v * 0.045f, 0.8f, 2.0f) + v * dt * 2.2f + 0.3f) return 1;
    begin(m, v, false, p, carrier, t, true);
    R.r.forceMax = f.dist + 4.f;
    if (cfg.test && f.ent.valid()) {
        float l = 0, w = 0, h = 0;
        if (collide::sizeOf(f.ent, l, w, h)) log("wall: (what he runs up is a thing of %.1f x %.1f x %.1f m)", l, w, h);
    }
    log("wall: up at %.0f km/h, %.0f deg into it, %.1f m ahead (%s, at %.1f %.1f %.1f)", v * 3.6f, std::asin(clampf(into, 0.f, 1.f)) / kDeg, f.dist, air ? "from the air" : "from the ground", f.at.x, f.at.y, feet.z);
    return 2;
}

// Two houses wall to wall with a slot between them, bridged or not: no way down for him. He ran 12 m down such a slot between two
// roofs and through its floor (test 2026-12-26 05:56:15). He jumps over it instead.
bool slot(const V& at, const V& n) {
    const V out = norm(vec(n.x, n.y, 0), n);
    int near_ = 0;
    for (float deep : {1.5f, 4.f, 7.f})
        if (ray(at + out * 0.25f - vec(0, 0, deep), out, 3.4f).hit) near_++;
    return near_ >= 2;
}

bool over(const Vector3& feet, float dx, float dy, float v, const Ped& p, const Entity& carrier, float dt, double t) {
    if (!cfg.wallOn || !cfg.wallDown || R.on || t < g_blockT || g_release || v * 3.6f < cfg.wallMinKmh * 0.6f) return false;
    if (t - g_topT < 0.6 && std::hypot(feet.x - g_topAt.x, feet.y - g_topAt.y) < 5.f) return false;  // just come up: what he stands on is the wall's own top, he jumps off it over to the roof
    R.ped = p, R.carrier = carrier;
    const V d = norm(vec(dx, dy, 0));
    // where the roof ends
    const float look = v * dt * 1.5f + 1.2f;
    float ok = 0, bad = 0, z = feet.z;
    for (float s = 0.4f; s <= look + 0.4f; s += 0.6f) {
        const Hit h = ray(vec(feet.x + d.x * s, feet.y + d.y * s, z + 0.9f), vec(0, 0, -1), 0.9f + 5.0f);
        if (h.hit) {
            if (h.at.z > z - 1.4f) z = std::min(z + 0.4f, h.at.z), ok = s;
            else return false;  // only a step down
        } else {
            bad = s;
            break;
        }
    }
    if (bad <= 0) return false;
    static double said = -10;
    auto no = [&](const char* w) {
        if (t - said > 0.5) said = t, log("wall: not down over this edge (%s), %.0f km/h, at %.1f %.1f %.1f", w, v * 3.6f, feet.x, feet.y, z);
        return false;
    };
    for (int i = 0; i < 4; i++) {
        const float s = (ok + bad) * 0.5f;
        if (ray(vec(feet.x + d.x * s, feet.y + d.y * s, z + 0.9f), vec(0, 0, -1), 0.9f + 1.4f).hit) ok = s;
        else bad = s;
    }
    // the wall under the edge
    const V e = vec(feet.x + d.x * ok, feet.y + d.y * ok, z);
    int have = 0;
    V n{};
    for (float h : {0.8f, 2.2f, 3.8f}) {
        const Hit w = ray(e + d * 1.6f - vec(0, 0, h), d * -1.f, 4.5f);
        if (w.hit && w.haveN && std::fabs(w.n.z) < 0.5f && dot(w.n, d) > 0.4f) have++, n = n + w.n;
    }
    if (have < 2) return no("no wall under it");
    n = norm(n);
    if (slot(e, n)) return no("a slot between two houses");
    // Round the edge along one arc. It begins at the edge and not where he is: from 3 m before it, it would lead through the corner.
    // The way there is less than he goes in this tick.
    Runner best;
    bool have1 = false, freeOne = false;
    for (float depth : {0.9f, 1.6f, 2.5f}) {
        const Hit w = ray(e + d * 1.6f - vec(0, 0, depth), d * -1.f, 4.5f);
        if (!w.hit || (w.haveN && (std::fabs(w.n.z) > 0.6f || dot(w.n, n) < 0.6f))) continue;
        Runner q;
        q.m.p = vec(feet.x + d.x * std::max(0.f, ok - 0.6f), feet.y + d.y * std::max(0.f, ok - 0.6f), z), q.m.n = vec(0, 0, 1), q.m.d = d;
        Mark b;
        b.n = w.haveN ? w.n : n;
        b.d = inPlane(vec(0, 0, -1), b.n, vec(0, 0, -1));
        b.p = w.at;
        startArc(q, b, End::None, 0.97f);
        freeOne = arcFree(q);
        if (freeOne || !have1) best = q, have1 = true;
        if (freeOne) break;
    }
    if (!have1) return no("nothing to set foot on under it");
    if (!freeOne) return no("no room round it");
    Mark m;
    m.p = feet, m.n = vec(0, 0, 1), m.d = d;
    begin(m, v, true, p, carrier, t, false);
    R.r = best;
    log("wall: over the edge and down at %.0f km/h, %.1f m ahead (at %.1f %.1f %.1f)", v * 3.6f, ok, e.x, e.y, e.z);
    return true;
}

// The same out of the air: he leapt over a parapet too high to run over, or ran off an edge with no room round it. The front is
// behind and under him then.
bool overAir(const Vector3& feet, float dx, float dy, float v, const Ped& p, const Entity& carrier, float dt, double t) {
    if (!cfg.wallOn || !cfg.wallDown || R.on || t < g_blockT || g_release || v * 3.6f < cfg.wallMinKmh * 0.6f) return false;
    R.ped = p, R.carrier = carrier;
    const V d = norm(vec(dx, dy, 0)), down = vec(0, 0, -1);
    const float next = v * dt * 1.3f + 0.5f;
    if (ray(feet + d * next + vec(0, 0, 0.5f), down, 12.f).hit) return false;  // there is a roof or a street
    const float deep = clampf(v * 0.05f, 1.6f, 5.f);
    for (float more : {0.f, 1.5f, 3.f, 5.f}) {
        const float depth = deep + more;
        const V from = feet + d * (next + 1.2f) + down * depth;
        const Hit w = ray(from, d * -1.f, next + 5.0f);
        if (!w.hit || !w.haveN || std::fabs(w.n.z) > 0.5f || dot(w.n, d) < 0.4f) continue;
        const Hit w2 = ray(from + down * 2.5f, d * -1.f, next + 5.5f);
        if (!w2.hit || !w2.haveN || std::fabs(w2.n.z) > 0.5f) continue;
        if (slot(w.at, w.n)) return false;
        Mark m, b;
        m.p = feet, m.n = vec(0, 0, 1), m.d = d;
        b.p = w.at, b.n = w.n, b.d = inPlane(down, w.n, down);
        Runner q;
        q.m = m;
        startArc(q, b, End::None, g_hag);
        trueLen(q);
        if (!arcFree(q)) continue;
        begin(m, v, true, p, carrier, t, false);
        R.r = q;
        log("wall: from the air over the edge and down at %.0f km/h, onto it %.1f m lower (at %.1f %.1f %.1f)", v * 3.6f, feet.z - w.at.z, w.at.x, w.at.y, w.at.z);
        return true;
    }
    return false;
}
void leave(const char* why) {
    if (!R.on) return;
    report(End::Off, why, now());
    R.on = false;
}

void tick(const Stick& s0, float vmax, float hag, float dt, double t, Out& o) {
    Stick s = s0;
    testStick(s);
    g_lastT = t;
    g_hag = hag;
    g_rays = 0;
    Runner& r = R.r;
    const bool wasArc = r.arc;
    const float wasOb = r.obH, wasGap = r.gap;
    // ---- the way gone since the last tick
    g_trailOn = cfg.test;
    onward(r, R.v * dt, R.v, dt);
    g_trailOn = false;
    R.dist += R.v * dt;
    if (!wasArc && r.arc) R.corners++;
    if (wasOb <= 0.f && r.obH > 0.2f) R.hops++;
    if (wasGap <= 0.f && r.gap > 0.f) R.gaps++;
    R.top = std::max(R.top, r.m.p.z), R.vTop = std::max(R.vTop, R.v);
    // ---- the test's own look: how far are his feet off the wall, and did he go through anything
    if (cfg.test) {
        const V at = ENTITY::GET_ENTITY_COORDS(R.ped, FALSE);
        V fr, up;
        body(fr, up);
        R.n++;
        if (!r.arc && r.end == End::None) {
            const Hit h = ray(at, r.m.n * -1.f, hag + 2.5f);
            const float off = h.hit ? h.d - hag : 9.f;
            if (r.gap <= 0.f && h.hit) {
                if (off > R.floatMax) R.floatMax = off;
                if (off > 0.35f) R.floatN++;
                if (-off > R.sinkMax) R.sinkMax = -off;
            }
        }
        for (size_t i = 1; i < g_trail.size(); i++) {
            const V way = g_trail[i] - g_trail[i - 1];
            const float l = len(way);
            if (l < 0.02f) continue;
            const Hit c = ray(g_trail[i - 1], way * (1.f / l), l);
            if (!c.hit) continue;
            R.clips++;
            log("wall: THROUGH a surface: %.2f m into a tick of %d steps, at %.1f %.1f %.1f (normal %.2f %.2f %.2f), arc %d", c.d + 0.8f * (i - 1), static_cast<int>(g_trail.size()) - 1, c.at.x, c.at.y, c.at.z, c.n.x, c.n.y, c.n.z,
                r.arc || wasArc);
            break;
        }
    }
    // ---- the stick, in the wall's own frame: forward is up (after a roof's edge: down)
    float sx = s.x, sy = s.y;
    const float push = std::min(1.f, std::sqrt(sx * sx + sy * sy));
    if (r.end == End::None && !r.arc) {
        const V upW = inPlane(vec(0, 0, 1), r.m.n, r.m.d), rightW = norm(cross(r.m.n * -1.f, vec(0, 0, 1)), cross(r.m.d, r.m.n));
        const float vWant = std::min(vmax * cfg.wallPace * (s.boost ? cfg.wallBoost : 1.f), 160.f);
        if (push > 0.25f) {
            R.neutralT = 0;
            V w = upW * sy + rightW * sx;
            if (R.flip) w = w * -1.f;
            w = inPlane(w, r.m.n, r.m.d);
            const float c = clampf(dot(w, r.m.d), -1.f, 1.f);
            float ang = std::acos(c);
            const float sign = dot(cross(r.m.d, w), r.m.n) >= 0.f ? 1.f : -1.f;
            float target = vWant * std::max(0.5f, push);
            if (ang > 2.0f) {  // back the way he came: brakes, turns, goes
                R.v += (std::min(R.v, 3.f) - R.v) * (1.f - std::exp(-dt / 0.085f));
                if (R.v < 7.f) {
                    r.m.d = rotate(r.m.d, r.m.n, sign * std::min(ang, 16.f * dt));
                    r.free = 0, r.obH = 0;
                }
            } else {
                const float rate = (4.6f + 7.f * clampf(1.f - R.v / 32.f, 0.f, 1.f)) * dt;
                if (ang > 0.01f) {
                    r.m.d = inPlane(rotate(r.m.d, r.m.n, sign * std::min(ang, rate * std::max(0.35f, std::min(1.f, ang * 1.7f)))), r.m.n, r.m.d);
                    if (ang > 0.05f) r.free = std::min(r.free, 0.5f), r.obH = 0;
                }
                R.v += (target - R.v) * (1.f - std::exp(-dt / (target > R.v ? 0.55f : 0.45f)));
            }
        } else {
            R.v = std::max(0.f, R.v - std::max(18.f, vWant * 1.4f) * dt);
            if (R.neutralT == 0) R.neutralT = t;
            if (R.v < 2.5f && t - R.neutralT > 0.35) finish(r, End::Off, "nobody runs");
        }
    }
    if (r.end == End::None) {
        const float need = std::max(0.5f, R.v * 0.12f);
        if (R.stuckT == 0 || held() || len(r.m.p - R.stuckAt) > need || push <= 0.25f) R.stuckAt = r.m.p, R.stuckT = t;
        else if (t - R.stuckT > 0.7) finish(r, End::Off, "he does not get on");
        if (std::fabs(r.m.p.x) > 20000.f || !(r.m.p.z > -200.f && r.m.p.z < 2500.f)) finish(r, End::Off, "out of the world");
    }
    if (s.jump && !R.jumpHeld && r.end == End::None) finish(r, End::Jump, "his jump");
    R.jumpHeld = s.jump;
    // ---- one frame on
    R.dtNext += (clampf(dt, 0.008f, 0.12f) - R.dtNext) * 0.25f;
    Runner q = r;
    if (r.end == End::None) advance(q, R.v * R.dtNext, R.v, R.dtNext);
    // ---- his body: upright on the surface, leaning a little into the run
    const float lean = clampf(R.v / 45.f, 0.f, 1.f) * 11.f * kDeg;
    const V front = norm(r.m.d * std::cos(lean) - r.m.n * std::sin(lean)), up = norm(r.m.n * std::cos(lean) + r.m.d * std::sin(lean));
    settle(front, up, dt);
    o.end = r.end, o.why = r.why;
    o.foot = r.m.p, o.n = r.m.n, o.d = r.m.d, o.v = R.v;
    o.hip = r.m.p + r.m.n * hag, o.next = q.m.p + q.m.n * hag;
    o.front = g_front, o.up = g_up;
    o.dtNext = R.dtNext;
    if (r.end == End::Over) {  // over the railing behind the edge: how high is it?
        o.hop = behindEdge(r.m);
    }
    if (g_csv)
        fprintf(g_csv, "%.3f,%.4f,%.2f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%.2f,%.2f,%d,%d,%.2f,%.2f\n", t, dt, R.v, r.m.p.x, r.m.p.y, r.m.p.z, r.m.n.x, r.m.n.y, r.m.n.z, r.m.d.x, r.m.d.y, r.m.d.z,
                r.arc, r.obH, r.gap, static_cast<int>(r.end), g_rays, sx, sy);
    if (r.end != End::None) {
        report(r.end, r.why, t);
        if (r.end == End::Roof) g_topT = t, g_topAt = r.m.p, g_topV = R.v;
        R.on = false;
        if (g_csv) fflush(g_csv);
    }
}

// ---- tests
namespace {
float g_holdAt[8];
int g_holdN = 0, g_holdI = 0;
float g_holdSecs = 0, g_holdClock = 0;
double g_holdUntil = 0;
bool g_holdRuns = false;
double g_stickUntil = 0;
Stick g_stick;
}  // namespace
bool testStick(Stick& s) {
    if (now() >= g_stickUntil) return false;
    s = g_stick;
    return true;
}
bool held() { return g_holdUntil > 0; }
void testTick(double t, float dt) {
    if (g_holdUntil > 0) {
        if (t < g_holdUntil) return MISC::SET_TIME_SCALE(0.003f), void();
        MISC::SET_TIME_SCALE(1.f);
        g_holdUntil = 0;
        if (++g_holdI >= g_holdN) g_holdN = 0;
        return;
    }
    if (g_holdN <= 0) return;
    if (R.on) g_holdRuns = true;
    if (!g_holdRuns) return;
    g_holdClock += dt;
    if (g_holdClock >= g_holdAt[g_holdI]) {
        g_holdUntil = t + g_holdSecs;
        MISC::SET_TIME_SCALE(0.003f);
        log("wallhold: %d at %.2f s, %s", g_holdI + 1, g_holdClock, R.on ? "on the wall" : "off it");
    }
}
void command(const char* cmd, const float* a, int n, const char*) {
    const std::string c = cmd;
    if (c == "wallstick") {  // wallstick SECONDS X Y [BOOST] [JUMP]: the stick on the wall
        g_stick.x = n >= 2 ? a[1] : 0.f, g_stick.y = n >= 3 ? a[2] : 1.f;
        g_stick.boost = n >= 4 && a[3] > 0, g_stick.jump = n >= 5 && a[4] > 0;
        g_stickUntil = now() + (n >= 1 ? a[0] : 5.f);
    } else if (c == "wallhold") {  // wallhold SECS T1 T2 ...: the next wall run stands still for so long at these moments (seconds from its start)
        g_holdSecs = n ? a[0] : 3.f;
        g_holdN = std::min(8, std::max(0, n - 1));
        for (int i = 0; i < g_holdN; i++) g_holdAt[i] = a[1 + i];
        g_holdI = 0, g_holdClock = 0, g_holdRuns = false;
    } else if (c == "wallshow") {  // wallshow 0|1: the effect layer over the game's own window though it is not in front (for films)
        gfx::liveAnyFocus(n > 0 && a[0] > 0.5f);
    } else if (c == "wallslide") {  // wallslide WEIGHT | -1: he stands still in the slide (to look at the pose)
        slide::hold(n ? a[0] : -1.f);
    } else if (c == "wallcloth" && n >= 2) {  // wallcloth DOWN BACK: how far the figure itself goes along in a slide
        slide::testUnder(a[0], a[1]);
    } else if (c == "walljoints") {  // where the pose has his joints now: ahead, to the side, over the ground
        const Vector3 at = move::bodyAt(me()), f = ENTITY::GET_ENTITY_FORWARD_VECTOR(me());
        float sz, sb, gz = at.z - 1.f, h = std::max(0.01f, std::sqrt(f.x * f.x + f.y * f.y));
        move::sunk(sz, sb);
        collide::ground(at.x, at.y, at.z + 0.5f, at.z - 4.f, 1e9f, 0, me(), gz);
        std::string s;
        for (const char* nm : {"skel_root", "skel_head", "skel_l_thigh", "skel_l_calf", "skel_l_foot", "skel_r_thigh", "skel_r_calf", "skel_r_foot", "skel_l_hand"}) {
            pose::P3 q;
            if (!pose::jointOf(pose::Me, nm, q)) { s += std::string(nm) + " ?  "; continue; }
            const Vector3 w = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(me(), vec(q.x, q.y, q.z));
            char b2[120];
            sprintf_s(b2, "%s (%.2f %.2f %.2f) %.2f ahead %.2f up  ", nm + 5, q.x, q.y, q.z, ((w.x - at.x) * f.x + (w.y - at.y) * f.y) / h, w.z - gz);
            s += b2;
        }
        pose::Raw raw;
        std::string s2;
        if (pose::raw(me(), raw))
            for (const char* nm : {"skel_root", "skel_r_calf", "skel_r_foot", "skel_l_foot", "skel_l_hand"}) {
                float m[12] = {};
                char b2[80];
                const bool ok = pose::figure(raw, pose::slotOf(raw, pose::boneOf(raw, nm)), m);
                sprintf_s(b2, "%s %d (%.2f %.2f %.2f)  ", nm + 5, ok, m[4], m[5], m[6]);
                s2 += b2;
            }
        log("joints in the end: %s", s2.c_str());
        log("joints: sunk %.2f %.0f, forward %.2f %.2f %.2f, stands %.2f up: %s", sz, sb, f.x, f.y, f.z, at.z - gz, s.c_str());
    } else if (c == "wallpeople") {  // wallpeople 0|1: the tests' own people are knocked over like those of the street
        collide::g_anyone = n && a[0] > 0;
    } else if (c == "walllog") {
        if (g_csv) fclose(g_csv), g_csv = nullptr;
        if (n >= 1 && a[0] > 0) {
            g_csv = _wfopen((dir() + L"SpeedForce\\wall.csv").c_str(), L"w");
            if (g_csv) fprintf(g_csv, "t,dt,v,px,py,pz,nx,ny,nz,dx,dy,dz,arc,ob,gap,end,rays,sx,sy\n");
        }
    } else if (c == "wallprofile") {  // wallprofile [REACH]: the front he looks at, height by height
        const Ped p = me();
        V at = move::bodyAt(p);
        float x, y, gz = at.z - 1.f;
        headingDir(n >= 2 ? a[1] : ENTITY::GET_ENTITY_HEADING(p) / kDeg, x, y);
        at.z = gz;
        std::string s;
        for (float h = 0.5f; h < 16.f; h += h < 5.f ? 0.7f : 1.3f) {
            const collide::Face f = collide::solid(at + vec(0, 0, h), vec(x, y, 0), n ? a[0] : 40.f, p, move::carrier());
            char b[96];
            if (f.hit) snprintf(b, sizeof(b), "%.1f: %.1f%s%s%s (%.1f) | ", h, f.dist, f.haveN ? "" : " ohneN", f.fence ? " fence" : "", f.ent.valid() ? collide::kindName(collide::kindOf(f.ent, f.at)) : "", f.n.z);
            else snprintf(b, sizeof(b), "%.1f: - | ", h);
            s += b;
        }
        log("wallprofile: from %.1f %.1f %.1f: %s", at.x, at.y, at.z, s.c_str());
    } else if (c == "wallsearch") {
        // wallsearch [RANGE]: walls round him he could run up, with a run-up in front of them: a start, a heading, the height
        const Ped p = me();
        R.ped = p;
        const V o = move::bodyAt(p);
        const float range = n >= 1 ? a[0] : 90.f;
        int found = 0;
        for (int i = 0; i < 36; i++) {
            float x, y;
            headingDir(i * 10.f, x, y);
            const V u = vec(x, y, 0);
            const Hit h = ray(o + vec(0, 0, 1.2f), u, range);
            if (!h.hit || !h.haveN || std::fabs(h.n.z) > 0.5f) continue;
            const V nh = norm(vec(h.n.x, h.n.y, 0));
            // how high: a ray at the wall from 2 m in front of it, further and further up
            const V base = h.at + nh * 2.f;
            float top = 0;
            int miss = 0;
            for (float z = 1.5f; z < 260.f; z += z < 20.f ? 1.5f : z < 60.f ? 4.f : 10.f) {
                const Hit w = ray(vec(base.x, base.y, h.at.z + z), nh * -1.f, 5.f);
                if (w.hit) top = z, miss = 0;
                else if (++miss >= 3) break;
            }
            // the run-up square to it
            float room = 0;
            const Hit back = ray(h.at + nh * 0.5f + vec(0, 0, 0.3f), nh, 60.f);
            room = back.hit ? back.d : 60.f;
            float gz = 0;
            const float run = std::min(room - 1.f, 45.f);
            const V s = h.at + nh * std::max(3.f, run);
            const bool gr = collide::ground(s.x, s.y, s.z + 3.f, s.z - 8.f, 1e9f, 0, p, gz);
            if (top < 2.5f || run < 8.f || !gr) continue;
            if (ray(h.at + nh * 2.2f, vec(0, 0, 1), top + 2.f).hit || ray(h.at + nh * 5.f, vec(0, 0, 1), top + 2.f).hit) continue;  // something over it
            found++;
            log("wallsearch: %.0f deg %.0f m: wall at %.1f %.1f %.1f, %.0f m high, %s; start %.1f %.1f %.1f heading %.0f, run-up %.0f m", i * 10.f, h.d, h.at.x, h.at.y, h.at.z, top, h.e.valid() ? "thing" : "map", s.x, s.y, gz + 1.f,
                dirHeading(-nh.x, -nh.y), run);
        }
        log("wallsearch: %d walls round %.0f %.0f %.0f", found, o.x, o.y, o.z);
    }
}
}  // namespace sf::wall
