// SpeedForce - the lightning of the attacks.
//
// The player, 2026-12-23: "The lightning on my Flash's body is good. ALL lightning of weapon and attacks uses the same
// technique ... no new flat lines or shapes." So nothing is drawn here: this makes the ways of the bolts that are not
// on his skin (midpoint displacement, new kinks about 25 times a second, twigs, a strike that dies away and may strike again)
// and hands them to bolts.cpp, which draws them with the ones on his body, in one picture, with one core and one glow.
//
//   hands    a knot of short arcs in the palm, a trail behind a fist that strikes
//   gather   bolts run from all over his body along the arm into the hand (the throw charges)
//   thrown   a living channel with side branches and strikes into the ground, its head a knot of light
//   struck   0 one of many blows, 1 a punch, 2 the thrown lightning goes off: branches, a ring over the ground, glowing bits,
//            a crackle afterwards
//   mark     a fine ring round the target
#include "storm.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "bolts.h"

namespace sf::gfx::storm {
namespace {
constexpr float kPi = 3.14159265f;
struct V { float x = 0, y = 0, z = 0; };
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float len(V a) { return std::sqrt(dot(a, a)); }
V norm(V a, V other = {0, 0, 1}) {
    const float l = len(a);
    return l > 1e-5f ? a * (1.f / l) : other;
}
V mix(V a, V b, float u) { return a + (b - a) * u; }
V at(const float* p) { return {p[0], p[1], p[2]}; }
float rnd(float a = 0, float b = 1) { return a + (b - a) * bolts::random(); }
V anyway() { return norm({rnd(-1, 1), rnd(-1, 1), rnd(-1, 1)}, {0, 0, 1}); }
float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
float sstep(float v) { return v = clamp01(v), v * v * (3 - 2 * v); }

enum { kWorld = -1, kPalmL, kPalmR, kElbowR, kChest, kHead, kAnchors };
V g_anchor[kAnchors];
V from(int anchor, V off) { return anchor < 0 ? off : g_anchor[anchor] + off; }

constexpr int kMax = 65;
struct Twig {
    int at = 0;  // the main way's point it leaves
    V d;
    float jit[17][3] = {}, amp = 0.02f, len = 0.2f, w = 0.5f, in = 0.8f;
};
struct Arc {
    int fromA = kWorld, toA = kWorld;  // what its ends hang on
    V a, b, bow;
    int n = 33;
    bool open = true;  // its far end is free: a fine point
    float jit[kMax][3] = {}, tip[3] = {};
    float amp = 0.05f, width = 1, bright = 1, maxPx = 3.4f, floor = -1e9f;
    double born = 0, jagAt = 0;
    float life = 0.12f, again = 0, seed = 0, grow = 0;
    bool blue = false;
    std::vector<Twig> twig;
};
struct Bit { V p, v; double born = 0; float life = 0.5f, w = 0.7f, floor = 0; V c{0, 0, 0}; float with = 0; };  // c: it goes along with him so fast (a runner's sparks); with: or with this share of his own way from picture to picture
std::vector<Arc> g_arc;
std::vector<Bit> g_bit;
struct Channel { double at = -100, jagAt = 0; float jit[5][kMax][3] = {}; float branched = 0, grounded = 0; } g_chan[kThrown];
double g_struckSeen[kStruck];
float g_acc[8] = {};
float g_mark = 0, g_lock = 0;
V g_markAt;
struct Was { double t; V p; };
std::vector<Was> g_was[2];
struct Ring { double at = -100, jagAt = 0; V p, n; float r = 1, k = 1, life = 0.4f, jit[3][kMax][3] = {}; bool flat = true; };
Ring g_ring[8];
int g_ringN = 0;

void jag(Arc& a) {
    for (int k = 0; k < 3; k++) bolts::kink(a.jit, a.n, k, a.amp), a.tip[k] = a.open ? rnd(-1, 1) * a.amp : 0.f;
    for (Twig& w : a.twig)
        for (int k = 0; k < 3; k++) bolts::kink(w.jit, 17, k, w.amp);
}
V point(const Arc& a, float s) {
    const V A = from(a.fromA, a.a), B = from(a.toA, a.b);
    const float x = s * (a.n - 1);
    const int i = std::min(a.n - 2, static_cast<int>(x));
    const float u = x - i;
    V j;
    j.x = a.jit[i][0] + (a.jit[i + 1][0] - a.jit[i][0]) * u + a.tip[0] * s;
    j.y = a.jit[i][1] + (a.jit[i + 1][1] - a.jit[i][1]) * u + a.tip[1] * s;
    j.z = a.jit[i][2] + (a.jit[i + 1][2] - a.jit[i][2]) * u + a.tip[2] * s;
    V p = mix(A, B, s) + a.bow * std::sin(kPi * s) + j;
    p.z = std::max(p.z, a.floor);
    return p;
}
void twigs(Arc& a, int n, float share) {
    const V A = from(a.fromA, a.a), B = from(a.toA, a.b);
    const V d = norm(B - A);
    const float L = len(B - A);
    for (int i = 0; i < n; i++) {
        Twig w;
        w.at = static_cast<int>(rnd(0.12f, 0.85f) * (a.n - 1));
        w.len = L * share * rnd(0.55f, 1.35f);
        w.d = norm(d * rnd(0.5f, 1.1f) + anyway() * 0.85f);
        w.amp = w.len * 0.13f;
        w.w = rnd(0.42f, 0.62f), w.in = rnd(0.65f, 0.92f);
        a.twig.push_back(w);
    }
}
Arc& add(Arc a, double t) {
    a.born = t, a.jagAt = t + rnd(0.030f, 0.055f), a.seed = rnd(0, 100);
    if (a.again == 0.f && rnd() < 0.38f) a.again = rnd(0.42f, 0.62f);
    jag(a);
    if (g_arc.size() < 420) g_arc.push_back(std::move(a));
    return g_arc.back();
}
void show(Arc& a, double t) {
    const float age = static_cast<float>(t - a.born), x = age / a.life;
    if (t >= a.jagAt) a.jagAt = t + rnd(0.032f, 0.055f), jag(a);
    // on at once, then it dies away; some strike again on the same way (as on his body)
    float e = std::min(1.f, age / 0.010f) * (1.f - sstep(x * 1.05f - 0.05f));
    if (a.again > 0.f && x > a.again) e = std::max(e, 0.9f * (1.f - sstep((x - a.again) / (1.f - a.again))));
    const float alpha = 1.12f * e * (0.88f + 0.12f * std::sin(a.seed + age * 170.f)) * a.bright;
    if (alpha < 0.01f) return;
    const float far_ = a.grow > 0 ? 1.f - (1.f - clamp01(age / a.grow)) * (1.f - clamp01(age / a.grow)) : 1.f;
    bolts::Pt p[kMax];
    int m = 0;
    for (int i = 0; i < a.n; i++) {
        float s = static_cast<float>(i) / (a.n - 1);
        const bool last = s >= far_;
        s = std::min(s, far_);
        const V q = point(a, s);
        const float u = s / std::max(0.05f, far_);
        const float taper = a.open ? 1.f - 0.80f * u : 0.45f + 0.55f * std::min(1.f, 5.f * std::min(s, 1.f - s));
        p[m++] = {q.x, q.y, q.z, a.width * taper, alpha * (a.open ? 1.f - 0.45f * u : 1.f)};
        if (last) break;
    }
    bolts::strand(p, m, a.blue, a.maxPx, a.width);
    for (const Twig& w : a.twig) {
        const float s0 = static_cast<float>(w.at) / (a.n - 1);
        if (s0 >= far_) continue;
        const V r = point(a, s0);
        const float out = a.grow > 0 ? clamp01((age - a.grow * s0) / (a.grow * 0.6f)) : 1.f;
        const float w0 = a.width * (a.open ? 1.f - 0.5f * s0 : 1.f) * w.w;
        for (int i = 0; i < 17; i++) {
            const float s = i / 16.f;
            V q = r + w.d * (w.len * s * out) + V{w.jit[i][0], w.jit[i][1], w.jit[i][2]} * out;
            q.z = std::max(q.z, a.floor);
            p[i] = {q.x, q.y, q.z, w0 * (1.f - 0.80f * s), alpha * w.in * (1.f - 0.45f * s)};
        }
        bolts::strand(p, 17, a.blue, a.maxPx, a.width * w.w);
    }
}
// how many of a kind are to be made in this picture, when WANT of them are alive on average over LIFE
int due(int slot, float want, float life, float dt) {
    g_acc[slot] = std::min(10.f, g_acc[slot] + dt * want / life);
    const int n = static_cast<int>(g_acc[slot]);
    g_acc[slot] -= n;
    return n;
}
// ---- a knot of light: arcs across a ball, a white middle, some that leap out of it
void knot(int slot, int anchor, float r, float k, double t, float dt) {
    for (int i = due(slot, 3.f + 9.f * k, 0.085f, dt); i-- > 0;) {
        Arc a;
        a.fromA = a.toA = anchor;
        const V d = anyway();
        a.a = d * (r * rnd(0.5f, 1.f)), a.b = norm(anyway() - d * 0.7f) * (r * rnd(0.6f, 1.1f));
        a.bow = norm(a.a + a.b, anyway()) * (r * 0.5f);
        a.open = false, a.n = 17, a.amp = r * 0.34f, a.width = rnd(0.7f, 1.25f), a.life = rnd(0.05f, 0.12f);
        add(std::move(a), t);
    }
    for (int i = due(slot + 1, 0.6f + 3.2f * k, 0.10f, dt); i-- > 0;) {
        Arc a;
        a.fromA = a.toA = anchor;
        const V d = anyway();
        const float L = r * rnd(1.5f, 3.6f);
        a.a = d * (r * 0.4f), a.b = d * L;
        a.n = 33, a.amp = L * 0.15f, a.width = rnd(0.7f, 1.2f), a.life = rnd(0.07f, 0.14f), a.grow = 0.02f;
        twigs(a, 1 + static_cast<int>(rnd() * 2.4f), 0.42f);
        add(std::move(a), t);
    }
}
// ---- a ring that opens
void ring(V p, V n, float r, float k, float life, bool flat, double t) {
    Ring& g = g_ring[g_ringN++ % 8];
    g = Ring();
    g.at = t, g.p = p, g.n = n, g.r = r, g.k = k, g.life = life, g.flat = flat;
}
void rings(double t) {
    for (Ring& g : g_ring) {
        const float age = static_cast<float>(t - g.at) / g.life;
        if (age < 0 || age >= 1) continue;
        const float r = g.r * (1.f - (1.f - age) * (1.f - age) * (1.f - age)), a = g.k * (1.f - age) * (1.f - age * 0.6f);
        if (t >= g.jagAt) {
            g.jagAt = t + rnd(0.030f, 0.050f);
            for (auto& j : g.jit)
                for (int k = 0; k < 3; k++) bolts::kink(j, kMax, k, 0.085f);
        }
        const V u = norm(cross(g.n, std::fabs(g.n.z) > 0.9f ? V{1, 0, 0} : V{0, 0, 1})), v = cross(g.n, u);
        for (int part = 0; part < 3; part++) {
            bolts::Pt p[kMax];
            for (int i = 0; i < kMax; i++) {
                const float s = i / 64.f, an = (part + s * 1.04f) * 2.0944f + part * 0.13f, rr = r * (1.f + g.jit[part][i][0] * 0.9f);
                const V q = g.p + u * (rr * std::cos(an)) + v * (rr * std::sin(an)) + g.n * (g.flat ? std::fabs(g.jit[part][i][2]) * r * 0.8f : g.jit[part][i][2] * r * 0.5f);
                const float end = std::min(1.f, 9.f * std::min(s, 1.f - s) + 0.35f);
                p[i] = {q.x, q.y, q.z, (0.7f + 0.5f * r) * (0.6f + 0.4f * std::sin(part * 2.f + i * 0.37f)) * end, a * (0.75f + 0.25f * std::sin(part + i * 0.9f + static_cast<float>(g.jagAt) * 40.f))};
            }
            bolts::strand(p, kMax, false, 4.2f, 1.f + r * 0.5f);
        }
    }
}
void bits(V p, V d, int n, float speed, float k, float floor, double t) {  // glowing bits thrown out
    for (int i = 0; i < n && g_bit.size() < 260; i++) {
        Bit b;
        V w = norm(anyway() + d * 1.1f);
        w.z = std::fabs(w.z) * 0.9f + 0.08f;
        b.p = p + w * 0.1f, b.v = w * (speed * rnd(0.35f, 1.f));
        b.born = t, b.life = rnd(0.35f, 1.15f), b.w = rnd(0.9f, 2.2f) * k, b.floor = floor + 0.02f;
        g_bit.push_back(b);
    }
}

// ---- something is struck
float g_share = 1;  // of the lightning, from the menu
void strike(const Struck& e, double t) {
    if (e.kind == 3) return;  // dust alone (air.cpp)
    const float share = e.bolts * g_share;
    const V p = at(e.p), d = norm(at(e.d), {0, 0, 1});
    const float k = e.k, floor = e.ground;
    if (e.kind == 0) {  // one of many blows
        static float due_ = 0;  // (speed and not magic. One short bolt at every other blow; the ring is air)
        for (due_ = std::min(3.f, due_ + 0.40f * share); due_ >= 1.f; due_ -= 1.f) {
            Arc a;
            const V w = norm(anyway() - d * 0.35f);
            const float L = rnd(0.22f, 0.60f) * (0.7f + 0.5f * k);
            a.a = p, a.b = p + w * L, a.amp = L * 0.16f, a.width = rnd(0.9f, 1.4f), a.life = rnd(0.07f, 0.14f), a.grow = 0.018f, a.floor = floor + 0.03f;
            twigs(a, 1 + static_cast<int>(rnd() * 2.f), 0.42f);
            add(std::move(a), t);
        }
        return;
    }
    if (e.kind == 1) {  // a punch: out of the fist to all sides and back along the arm, a ring across the blow
        const V u = norm(cross(d, {0, 0, 1}), {1, 0, 0}), v = cross(u, d);
        const int n = std::max(0, static_cast<int>(17 * share + 0.5f));
        for (int i = 0; i < n; i++) {
            Arc a;
            const float an = (i + rnd(-0.4f, 0.4f)) * 2 * kPi / n;
            const V w = norm(u * std::cos(an) + v * std::sin(an) + d * rnd(-0.5f, 0.75f));
            const float L = rnd(0.55f, 1.65f) * k;
            a.a = p, a.b = p + w * L, a.amp = L * 0.12f, a.width = rnd(1.2f, 2.2f), a.maxPx = 5.f, a.life = rnd(0.10f, 0.26f), a.grow = 0.035f, a.floor = floor + 0.03f;
            twigs(a, 2 + static_cast<int>(rnd() * 2.5f), 0.36f);
            add(std::move(a), t);
        }
        if (share > 0.7f) ring(p, d, 1.5f * k, 0.85f * std::min(1.f, share), 0.24f, false, t);
        bits(p, d, static_cast<int>(18 * k * share), 11.f, 1.f, floor, t);
        return;
    }
    // the thrown lightning goes off
    const int n = static_cast<int>(13 + 4 * k);
    for (int i = 0; i < n; i++) {
        Arc a;
        // spread evenly over the upper half and flat along the ground, then shaken
        const float h = i % 3 == 0 ? rnd(-0.05f, 0.10f) : (i + 0.5f) / n, an = i * 2.39996f + rnd(-0.25f, 0.25f), c = std::sqrt(std::max(0.f, 1.f - h * h));
        const V w = norm(V{c * std::cos(an), c * std::sin(an), h} + anyway() * 0.18f);
        const float L = (i % 3 == 0 ? rnd(3.0f, 5.6f) : rnd(1.8f, 4.6f)) * k;
        a.a = p, a.b = p + w * L, a.bow = V{0, 0, -0.07f * L};
        a.n = kMax, a.amp = L * 0.10f, a.width = rnd(2.0f, 4.0f), a.maxPx = 6.5f, a.life = rnd(0.18f, 0.48f), a.grow = 0.035f + 0.012f * L, a.floor = floor + 0.04f;
        a.again = rnd() < 0.55f ? rnd(0.40f, 0.65f) : 0.f;
        twigs(a, 4 + static_cast<int>(rnd() * 3.5f), 0.30f);
        add(std::move(a), t);
    }
    const V g = {p.x, p.y, floor + 0.10f};
    ring(g, {0, 0, 1}, 5.0f * k, 0.38f, 0.22f, true, t);  // (the wave is air and dust, see air.cpp; of lightning only a trace of it)
    bits(p, {0, 0, 0.5f}, static_cast<int>(48 * k), 17.f, 1.0f, floor, t);
}
void aftermath(const Struck& e, double t, float dt) {  // the light of it, and the crackle that stays behind for a while
    const float age = static_cast<float>(t - e.at);
    if (age < 0) return;
    const V p = at(e.p);
    if (e.kind == 3) return;
    const float share = std::min(1.f, e.bolts * g_share);
    if (e.kind == 0) {
        if (age < 0.06f) bolts::blob(p.x, p.y, p.z, 0.22f, 0.35f * share * (1 - age / 0.06f), 0.28f * share * std::exp(-age / 0.012f));
        return;
    }
    if (e.kind == 1) {
        if (age < 0.4f) {
            bolts::blob(p.x, p.y, p.z, 2.1f * e.k * (0.5f + 0.5f * share), 1.15f * share * std::exp(-age / 0.07f));
            bolts::blob(p.x, p.y, p.z, 0.55f * e.k, 1.2f * share * std::exp(-age / 0.05f), 1.3f * share * std::exp(-age / 0.030f));
        }
        for (int i = age < 0.5f ? due(6, 5.f * share * (1 - age / 0.5f), 0.08f, dt) : 0; i-- > 0;) {
            Arc a;
            const float L = rnd(0.2f, 0.6f);
            a.a = p + anyway() * 0.25f, a.b = a.a + anyway() * L, a.amp = L * 0.16f, a.width = rnd(0.7f, 1.1f), a.life = rnd(0.05f, 0.10f), a.floor = e.ground + 0.03f;
            twigs(a, 1, 0.4f);
            add(std::move(a), t);
        }
        return;
    }
    if (age < 0.9f) {
        const float fl = 0.90f + 0.10f * std::sin(age * 150.f);
        bolts::blob(p.x, p.y, p.z, 7.5f * e.k, 1.35f * std::exp(-age / 0.085f) * fl);
        bolts::blob(p.x, p.y, p.z, 3.4f * e.k, 1.30f * std::exp(-age / 0.15f) * fl, 0);
        bolts::blob(p.x, p.y, p.z, (0.8f + 5.f * age) * e.k, 1.4f * std::exp(-age / 0.06f), 1.6f * std::exp(-age / 0.045f));
    }
    if (age > 0.10f && age < 0.75f)  // it strikes on from the middle while the first branches die
        for (int i = due(5, 5.f * (1 - age / 0.75f), 0.16f, dt); i-- > 0;) {
            Arc a;
            V w = anyway();
            w.z = std::fabs(w.z) * 0.7f;
            const float L = rnd(1.0f, 3.6f) * e.k;
            a.a = p + anyway() * 0.3f, a.b = a.a + norm(w) * L, a.n = kMax, a.amp = L * 0.11f, a.width = rnd(1.4f, 2.6f), a.maxPx = 5.f, a.life = rnd(0.10f, 0.22f), a.grow = 0.04f, a.floor = e.ground + 0.04f;
            twigs(a, 3, 0.32f);
            add(std::move(a), t);
        }
    if (age > 0.12f && age < 2.2f) {
        const float left = 1 - (age - 0.12f) / 2.08f;
        for (int i = due(7, 13.f * left * left, 0.10f, dt); i-- > 0;) {  // low over the ground, here and there
            Arc a;
            const float r = std::sqrt(rnd()) * 3.4f * e.k, an = rnd(0, 2 * kPi), L = rnd(0.3f, 1.3f), way = rnd(0, 2 * kPi);
            a.a = {p.x + r * std::cos(an), p.y + r * std::sin(an), e.ground + 0.05f};
            a.b = a.a + V{L * std::cos(way), L * std::sin(way), rnd(0.f, 0.25f) * L};
            a.bow = {0, 0, L * rnd(0.05f, 0.3f)};
            a.open = rnd() < 0.5f, a.amp = L * 0.15f, a.width = rnd(1.1f, 2.1f), a.maxPx = 4.2f, a.life = rnd(0.06f, 0.14f), a.floor = e.ground + 0.03f;
            twigs(a, 1 + static_cast<int>(rnd() * 2.f), 0.4f);
            add(std::move(a), t);
        }
    }
}

// ---- the thrown lightning on its way
void flight(const Thrown& e, Channel& c, double t, float dt) {
    if (c.at != e.at) c = Channel(), c.at = e.at;
    const float age = static_cast<float>(t - e.at);
    const V A = at(e.a), B = at(e.b);
    const float D = len(B - A), go = age * e.speed, late = std::max(0.f, (go - D) / e.speed);
    if (age < 0 || D < 0.05f || late > 0.16f) return;
    const V d = norm(B - A), side = norm(cross(d, {0, 0, 1}), {1, 0, 0}), up = cross(side, d);
    const float head = std::min(go, D), tail = std::max(0.f, head - 17.f), L = head - tail;
    const float fade = late > 0 ? 1 - late / 0.16f : 1.f;
    if (t >= c.jagAt) {
        c.jagAt = t + rnd(0.028f, 0.045f);
        for (auto& j : c.jit)
            for (int k = 0; k < 3; k++) bolts::kink(j, kMax, k, 1.f);
    }
    // (0.16.0) it stays in his hand as long as it reaches back to it: the hand goes on, and the bolt began in the air beside his head
    V hold = g_anchor[kPalmR] - A;
    if (age > 0.25f || len(hold) > 2.2f) hold = {0, 0, 0};
    if (L > 0.05f)
        for (int s = 0; s < 5; s++) {  // a taut bundle: one strong, four fine, all straight at him (a thing thrown fast, no tree of light)
            bolts::Pt p[kMax];
            const float amp = std::min(0.24f, 0.07f + L * 0.012f) * (s ? 1.35f : 0.6f);
            for (int i = 0; i < kMax; i++) {
                const float u = i / 64.f, x = tail + L * u, back = head - x;  // metres behind its head
                const float thin = tail > 0 ? 1.f : std::min(1.f, x / 0.6f);
                const V q = A + d * x + hold * std::exp(-x / 2.2f) + side * (c.jit[s][i][0] * amp * thin) + up * (c.jit[s][i][1] * amp * thin);
                const float w = (s ? 1.8f : 5.6f) * (0.22f + 0.78f * std::exp(-back / 6.f)) * (0.5f + 0.5f * std::min(1.f, (head - x) / 0.5f + 0.3f));
                p[i] = {q.x, q.y, q.z, w * e.k, fade * (s ? 0.85f : 1.25f) * std::exp(-back / 8.f) * (tail > 0 ? std::min(1.f, 0.15f + u * 6.f) : 1.f)};
            }
            bolts::strand(p, kMax, false, s ? 4.f : 8.f, s ? 1.6f : 4.f);
        }
    const V H = A + d * head;
    g_anchor[kHead] = H;
    if (late == 0.f) {
        const float fl = 0.88f + 0.12f * std::sin(age * 210.f);
        bolts::blob(H.x, H.y, H.z, 2.6f * e.k, 0.85f * fl);
        bolts::blob(H.x, H.y, H.z, 0.75f * e.k, 1.2f * fl, 1.15f * fl);
        knot(3, kHead, 0.30f * e.k, 1.f, t, dt);
        for (; c.branched < head; c.branched += rnd(3.2f, 6.5f)) {  // branches it throws out and leaves behind
            Arc a;
            const float way = rnd(0, 2 * kPi), l = rnd(0.5f, 1.3f) * e.k;
            const V o = A + d * c.branched;
            a.a = o, a.b = o + norm(side * std::cos(way) + up * std::sin(way) + d * rnd(0.6f, 2.0f)) * l;
            a.amp = l * 0.14f, a.width = rnd(1.1f, 2.0f), a.maxPx = 5.f, a.life = rnd(0.10f, 0.24f), a.grow = 0.025f;
            a.floor = e.groundA + (e.groundB - e.groundA) * c.branched / D + 0.04f;
            twigs(a, 1, 0.38f);
            add(std::move(a), t);
        }
        for (; c.grounded + 2.5f < head; c.grounded += rnd(8.f, 15.f)) {  // and into the ground under it
            const float x = c.grounded + 2.5f, z = e.groundA + (e.groundB - e.groundA) * x / D;
            const V o = A + d * x;
            if (o.z - z > 4.f || o.z - z < 0.2f) continue;
            Arc a;
            a.a = o, a.b = {o.x + rnd(-0.9f, 0.9f), o.y + rnd(-0.9f, 0.9f), z + 0.03f}, a.open = false;
            a.amp = 0.13f * len(a.b - a.a), a.width = rnd(1.2f, 1.9f), a.maxPx = 5.f, a.life = rnd(0.09f, 0.18f), a.grow = 0.015f, a.floor = z + 0.03f;
            twigs(a, 2, 0.35f);
            add(std::move(a), t);
            bits(a.b, {0, 0, 1}, 4, 4.f, 0.8f, z, t);
        }
    }
}

// ---- the charge runs from all over him into the right hand
void gather(const Frame& f, float k, double t, float dt) {
    const auto bone = [&](int i) { return at(f.bone[i]); };
    static struct Run { double at = -1; float life = 0.2f, w = 1; int kind = 0; V off[6]; float jit[33][3] = {}; double jagAt = 0; } run[28];
    int want = due(4, 2.f + 7.f * k, 0.24f, dt);
    for (Run& r : run) {
        float u = r.at < 0 ? 2.f : static_cast<float>(t - r.at) / r.life;
        if (u >= 1.f || u < 0) {
            if (want <= 0) continue;
            want--;
            r.at = t, r.life = rnd(0.17f, 0.32f), r.w = rnd(0.8f, 1.6f), r.kind = static_cast<int>(rnd() * 4.99f), r.jagAt = 0, u = 0;
            for (V& o : r.off) o = anyway();
        }
        if (t >= r.jagAt) {
            r.jagAt = t + rnd(0.030f, 0.050f);
            for (int a = 0; a < 3; a++) bolts::kink(r.jit, 33, a, 0.055f);
        }
        // the way: a foot, the other hand, the head or the back, then up the trunk, the shoulder, the elbow, the wrist, the palm
        V c[6];
        static const int start[5] = {bLFoot, bRFoot, bLHand, bHead, bPelvis}, via[5] = {bLThigh, bRThigh, bLArm, bNeck, bChest};
        static const float thick[6] = {0.09f, 0.15f, 0.12f, 0.075f, 0.055f, 0.03f};
        c[0] = bone(start[r.kind]), c[1] = bone(via[r.kind]), c[2] = mix(bone(bChest), bone(bRArm), 0.55f), c[3] = bone(bRArm), c[4] = bone(bRFore), c[5] = g_anchor[kPalmR];
        for (int i = 0; i < 6; i++) c[i] = c[i] + r.off[i] * thick[i];
        const float first = u * 1.45f, last = first - 0.45f;  // what of it is lit: a piece that runs along
        bolts::Pt p[33];
        for (int i = 0; i < 33; i++) {
            const float s = std::max(0.f, last) + (std::min(1.f, first) - std::max(0.f, last)) * i / 32.f, x = s * 5.f;
            const int j = std::min(4, static_cast<int>(x));
            const float v = x - j;
            const V a = c[std::max(0, j - 1)], b = c[j], e = c[j + 1], g = c[std::min(5, j + 2)];
            // a smooth way through the points (Catmull-Rom)
            const V q = (b * 2.f + (e - a) * v + (a * 2.f - b * 5.f + e * 4.f - g) * (v * v) + (b * 3.f - a - e * 3.f + g) * (v * v * v)) * 0.5f;
            const float along = (s - last) / 0.45f;  // 0 at its end .. 1 at its head
            p[i] = {q.x + r.jit[i][0], q.y + r.jit[i][1], q.z + r.jit[i][2], r.w * (0.35f + 0.85f * along), (0.25f + 0.95f * along) * std::min(1.f, 6.f * (1.f - u) + 0.2f)};
        }
        if (std::min(1.f, first) - std::max(0.f, last) > 0.01f) bolts::strand(p, 33, false, 3.8f, r.w);
    }
    for (int i = k > 0.55f ? due(2, 0.9f * k, 0.09f, dt) : 0; i-- > 0;) {  // it is more than the hand can hold: into the ground
        const float z = std::min(f.bone[bLFoot][2], f.bone[bRFoot][2]) - 0.07f, way = rnd(0, 2 * kPi), r = rnd(0.2f, 1.1f);
        Arc a;
        a.fromA = kPalmR, a.a = anyway() * 0.06f, a.b = {g_anchor[kPalmR].x + r * std::cos(way), g_anchor[kPalmR].y + r * std::sin(way), z}, a.open = false;
        a.amp = 0.11f * std::max(0.3f, g_anchor[kPalmR].z - z), a.width = rnd(1.f, 1.5f), a.life = rnd(0.07f, 0.13f), a.floor = z + 0.02f;
        twigs(a, 2, 0.3f);
        add(std::move(a), t);
    }
}

// ---- where a striking fist went, for a moment
void trail(int side, float k, double t) {
    std::vector<Was>& w = g_was[side];
    const V p = g_anchor[side ? kPalmR : kPalmL];
    if (w.empty() || t - w.back().t > 0.0005) w.push_back({t, p});
    while (!w.empty() && t - w.front().t > 0.13) w.erase(w.begin());
    if (k < 0.02f || w.size() < 3) return;
    const float way = len(w.back().p - w.front().p);
    if (way < 0.12f || way > 6.f) return;
    for (int s = 0; s < 3; s++) {
        bolts::Pt q[33];
        float jit[33][3];
        for (int a = 0; a < 3; a++) bolts::kink(jit, 33, a, 0.030f + 0.012f * s);
        for (int i = 0; i < 33; i++) {
            const float x = i / 32.f * (w.size() - 1), u = i / 32.f;
            const size_t j = std::min(w.size() - 2, static_cast<size_t>(x));
            const V v = mix(w[j].p, w[j + 1].p, x - j);
            q[i] = {v.x + jit[i][0], v.y + jit[i][1], v.z + jit[i][2], (s ? 0.8f : 1.9f) * (0.2f + 0.8f * u), k * u * (s ? 0.8f : 1.15f)};
        }
        bolts::strand(q, 33, false, 4.6f, s ? 1.f : 2.4f);
    }
}

// ---- the mark on the target: a fine ring of lightning that turns about it
void mark(const Frame& f, const Options& o, double t, float dt) {
    const bool on = f.target && o.marker && !f.wheel && !f.attack;
    g_mark += ((on ? 1.f : 0.f) - g_mark) * std::min(1.f, dt * 10.f);
    if (f.target) {
        const V p = at(f.targetAt);
        if (len(p - g_markAt) > 1.6f || g_mark < 0.06f) g_lock = 1.f, g_markAt = p;  // a new one: the ring closes in on it
        g_markAt = mix(g_markAt, p, std::min(1.f, dt * 26.f));
    }
    g_lock = std::max(0.f, g_lock - dt * 3.8f);
    if (g_mark < 0.02f || !f.haveCam) return;
    const V r = at(f.right), u = at(f.up);
    const float z = std::max(0.5f, dot(g_markAt - at(f.cam), at(f.fwd)));
    const float px = z * f.tanHalfFov / 540.f;  // what a pixel of a picture 1080 high is there
    const float R = std::min(130.f * px, std::max(20.f * px, f.targetCar ? 1.45f : 0.66f)) * (1.f + 1.1f * g_lock * g_lock);
    const float a = g_mark * (1.f - 0.4f * g_lock), fine = std::max(0.35f, 1.15f * px / 0.0052f);
    static float jit[5][33][3];
    static double jagAt = 0;
    if (t >= jagAt) {
        jagAt = t + rnd(0.038f, 0.060f);
        for (auto& j : jit)
            for (int k = 0; k < 2; k++) bolts::kink(j, 33, k, 0.034f);
    }
    const float turn = static_cast<float>(std::fmod(t * 0.55, 2.0 * kPi));
    for (int s = 0; s < 5; s++) {
        const bool in = s >= 3;
        const float a0 = in ? -turn * 1.7f + (s - 3) * kPi : turn + s * 2.0944f, span = in ? 0.9f : 1.72f, rr = R * (in ? 0.80f : 1.f);
        bolts::Pt p[33];
        for (int i = 0; i < 33; i++) {
            const float q = i / 32.f, an = a0 + span * q, ra = rr * (1.f + jit[s][i][0]);
            const V w = g_markAt + r * (ra * std::cos(an)) + u * (ra * std::sin(an));
            const float end = std::min(1.f, 4.f * std::min(q, 1.f - q) + 0.15f);
            p[i] = {w.x, w.y, w.z, fine * (in ? 0.7f : 1.f) * end, a * (in ? 0.45f : 0.85f) * end};
        }
        bolts::strand(p, 33, false, 1.7f, fine * 0.8f);
    }
    for (int i = due(0, 1.6f * g_mark, 0.09f, dt); i-- > 0;) {  // now and then a small one leaps off it
        const float an = rnd(0, 2 * kPi), l = R * rnd(0.20f, 0.42f);
        const V w = r * std::cos(an) + u * std::sin(an), side = r * -std::sin(an) + u * std::cos(an);
        Arc b;
        b.a = g_markAt + w * R, b.b = b.a + (w + side * rnd(-0.9f, 0.9f)) * l;
        b.n = 17, b.amp = l * 0.16f, b.width = fine * 0.9f, b.maxPx = 1.8f, b.life = rnd(0.06f, 0.12f), b.bright = 0.9f * g_mark;
        add(std::move(b), t);
    }
}
}  // namespace

// Running up a wall: where a foot hits it, sparks spray off the front, back along his way and out into the air (user, 2026-12-25:
// "sparks where the feet land"). They go along with him for a while: left where they were born, they would be behind the camera at once.
// Sliding on the ground (1.2.0) it is his heel, the shin under him and the hand that trails.
void feet(const Frame& f, double t, float dt) {
    static double was[3] = {-10, -10, -10};
    static float acc[3] = {0, 0, 0};
    const bool slides = f.slide > 0.1f;
    const V n = at(f.wallN), v = at(f.wallV), w = at(f.wallP);
    const float sp = len(v);
    if (sp < 4.f) return;
    const V d = v * (1.f / sp), s = {n.y * d.z - n.z * d.y, n.z * d.x - n.x * d.z, n.x * d.y - n.y * d.x};
    const float q = std::min(1.f, sp / 90.f);
    for (int i = 0; i < (slides ? 3 : 2); i++) {
        const V b = at(f.bone[i == 2 ? bLHand : i ? bRFoot : bLFoot]);
        const float off = dot(b - w, n);
        if (off > 0.24f || off < -0.4f) { acc[i] = 0; continue; }
        const V p = b - n * (off - 0.03f);
        int make = 0;
        if (t - was[i] > 0.05) make = 8 + static_cast<int>(8 * q);  // the step
        was[i] = t;
        acc[i] += dt * (90.f + 90.f * q);
        make += static_cast<int>(acc[i]), acc[i] -= std::floor(acc[i]);
        for (int k = 0; k < make && g_bit.size() < 220; k++) {
            Bit c;
            c.p = p + s * ((bolts::random() - 0.5f) * 0.10f);
            const float to = (bolts::random() < 0.5f ? -1.f : 1.f) * (1.5f + 7.5f * bolts::random());  // to both sides, out of the streaks
            if (slides) c.p = c.p - d * (bolts::random() * std::min(1.6f, sp * dt));
            c.v = d * (-1.f - 6.f * bolts::random()) + n * (0.8f + 5.f * bolts::random() * bolts::random()) + s * to;
            c.c = v * (0.86f + 0.10f * bolts::random());
            // (At 150 m/s he is set 4 m on with every picture of the game while they fly on evenly in between: they were in front of him.)
            if (slides) c.c = {0, 0, 0}, c.with = 0.80f + 0.15f * bolts::random();
            c.born = t, c.life = 0.14f + 0.34f * bolts::random(), c.w = 0.8f + 0.9f * bolts::random(), c.floor = -1e6f;
            g_bit.push_back(c);
        }
        bolts::blob(p.x, p.y, p.z, 0.20f + 0.10f * q, 0.38f + 0.25f * q);  // the light on the wall under his foot
    }
}

void draw(const Frame& f, const Options& o, const Events& e, double t, float dt) {
    if (!f.haveCam || !f.haveBones) return clear();
    if ((f.wall > 0.1f || f.slide > 0.1f) && dt > 0) feet(f, t, dt);
    const auto palm = [&](int hand, int fore) { return at(f.bone[hand]) + norm(at(f.bone[hand]) - at(f.bone[fore])) * 0.085f; };
    g_anchor[kPalmL] = palm(bLHand, bLFore), g_anchor[kPalmR] = palm(bRHand, bRFore), g_anchor[kElbowR] = at(f.bone[bRFore]), g_anchor[kChest] = at(f.bone[bChest]);
    g_share = o.attackBolts;
    if (o.attacks) {
        for (int i = 0; i < kStruck; i++) {
            const Struck& s = e.struck[i];
            if (t < s.at || t - s.at > 2.5) continue;
            if (g_struckSeen[i] != s.at) g_struckSeen[i] = s.at, strike(s, t);
            aftermath(s, t, dt);
        }
        for (int i = 0; i < kThrown; i++) flight(e.thrown[i], g_chan[i], t, dt);
        if (f.gather > 0.01f) {
            gather(f, f.gather, t, dt);
            const V p = g_anchor[kPalmR];
            const float fl = 0.92f + 0.08f * std::sin(static_cast<float>(std::fmod(t, 100.0)) * 120.f), r = 0.045f + 0.085f * f.gather;
            bolts::blob(p.x, p.y, p.z, 0.35f + 0.75f * f.gather, (0.30f + 0.50f * f.gather) * fl);
            bolts::blob(p.x, p.y, p.z, r * 1.6f, (0.5f + 0.7f * f.gather) * fl, 0.95f * f.gather * fl);
            g_anchor[kHead] = p;
            knot(3, kPalmR, r, f.gather, t, dt);
        }
        trail(0, f.swingL, t), trail(1, f.swingR, t);
        mark(f, o, t, dt);
        rings(t);
    }
    for (size_t i = 0; i < g_arc.size();) {
        if (t - g_arc[i].born >= g_arc[i].life || t < g_arc[i].born - 0.5) {
            g_arc[i] = std::move(g_arc.back());
            g_arc.pop_back();
            continue;
        }
        show(g_arc[i], t);
        i++;
    }
    static V hips{};  // where he was in the last picture
    const V hip = at(f.bone[bPelvis]);
    V went = hip - hips;
    if (len(went) > 25.f) went = {0, 0, 0};
    hips = hip;
    for (size_t i = 0; i < g_bit.size();) {
        Bit& b = g_bit[i];
        const float x = static_cast<float>(t - b.born) / b.life;
        if (x >= 1 || x < 0) {
            b = g_bit.back();
            g_bit.pop_back();
            continue;
        }
        b.v.z -= 9.8f * dt;
        b.v = b.v * std::exp(-1.1f * dt);
        b.c = b.c * std::exp(-1.6f * dt);
        b.p = b.p + (b.v + b.c) * dt;
        V back{0, 0, 0};  // how it falls behind him: the way it is drawn out
        if (b.with > 0) {
            b.with *= std::exp(-0.7f * dt);
            if (b.born < t) b.p = b.p + went * b.with;  // (one made in this very picture is where it belongs)
            back = at(f.wallV) * (b.with - 1.f);
        }
        if (b.p.z < b.floor) b.p.z = b.floor, b.v = {b.v.x * 0.6f, b.v.y * 0.6f, std::fabs(b.v.z) * 0.38f};
        const V tail = b.p - b.v * 0.034f - b.c * 0.004f - back * 0.022f;
        const float in = (1 - x) * (1.25f - 0.5f * x) * (0.85f + 0.15f * std::sin(static_cast<float>(i) * 3.f + x * 60.f)) * 1.1f;
        const bolts::Pt p[2] = {{tail.x, tail.y, tail.z, b.w * 0.3f, in * 0.35f}, {b.p.x, b.p.y, b.p.z, b.w, in}};
        bolts::strand(p, 2, false, 3.0f, 1.0f);
        i++;
    }
}
void clear() {
    g_arc.clear(), g_bit.clear(), g_was[0].clear(), g_was[1].clear();
    for (Ring& r : g_ring) r = Ring();
    for (Channel& c : g_chan) c = Channel();
    g_mark = 0;
}
int count() { return static_cast<int>(g_arc.size() + g_bit.size()); }
double latest(const Events& e) {
    double l = -100;
    for (const Struck& s : e.struck) l = std::max(l, s.at);
    return l;
}
double youngest(const Events& e, double t) {
    double y = 1e9;
    for (const Thrown& s : e.thrown) y = std::min(y, std::fabs(t - s.at));
    for (const Struck& s : e.struck) y = std::min(y, std::fabs(t - s.at));
    return y;
}
}  // namespace sf::gfx::storm
