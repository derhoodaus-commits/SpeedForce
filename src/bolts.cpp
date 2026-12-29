// SpeedForce - the lightning on the body: see bolts.h.
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "tone.h"
#include "bolts.h"

namespace sf {
void log(const char* fmt, ...);
}

namespace sf::gfx::bolts {
using Microsoft::WRL::ComPtr;
namespace {
constexpr float kPi = 3.14159265f;
constexpr float kFar = 1e6f;

uint32_t g_seed = 0x7A3C91E5u;
float rnd() {
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return (g_seed & 0xFFFFFF) / 16777216.f;
}
float rnd(float a, float b) { return a + (b - a) * rnd(); }
float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
float sstep(float v) {
    v = clamp01(v);
    return v * v * (3 - 2 * v);
}

struct V3 {
    float x = 0, y = 0, z = 0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float len(V3 a) { return std::sqrt(dot(a, a)); }
V3 norm(V3 a, V3 other = {0, 0, 1}) {
    const float l = len(a);
    return l > 1e-5f ? a * (1.f / l) : other;
}
V3 mix(V3 a, V3 b, float u) { return a + (b - a) * u; }
V3 at(const float* p) { return {p[0], p[1], p[2]}; }

// ---- the body: tubes along the bones, an ellipse across
enum { sTorso, sLUp, sLFo, sLHa, sRUp, sRFo, sRHa, sLTh, sLCa, sLFt, sRTh, sRCa, sRFt, sHead, kSegs };
constexpr int kBoneOf[kSegs] = {bChest, bLArm, bLFore, bLHand, bRArm, bRFore, bRHand, bLThigh, bLCalf, bLFoot, bRThigh, bRCalf, bRFoot, bHead};
struct Seg {
    V3 p0, p1, d, e1, e2;  // its ends, its direction, and the two axes across (e1 toward the body's right side)
    float l = 0.3f;
};
struct Body {
    Seg s[kSegs];
    V3 right, fwd, up;  // of the body
    float ground = 0;
    V3 back;            // against the way he runs, and how fast he does (0..1)
    float run = 0;
} B;

// half the width (across, toward the side) and the depth of a segment at U, metres
void radii(int seg, float u, float& a, float& b) {
    const auto lin = [&](float a0, float a1) { return a0 + (a1 - a0) * clamp01(u); };
    switch (seg) {
    case sTorso: {
        // neck, shoulders, chest, waist, hips
        static const float ku[] = {0.f, 0.10f, 0.22f, 0.45f, 0.72f, 0.92f, 1.f};
        static const float ka[] = {0.072f, 0.155f, 0.186f, 0.176f, 0.152f, 0.170f, 0.158f};
        static const float kb[] = {0.068f, 0.102f, 0.126f, 0.128f, 0.112f, 0.130f, 0.122f};
        const float v = clamp01(u);
        int i = 0;
        while (i < 5 && v > ku[i + 1]) i++;
        const float w = (v - ku[i]) / (ku[i + 1] - ku[i]);
        a = ka[i] + (ka[i + 1] - ka[i]) * w, b = kb[i] + (kb[i + 1] - kb[i]) * w;
        return;
    }
    case sLUp: case sRUp: a = b = lin(0.064f, 0.046f); return;
    case sLFo: case sRFo: a = b = lin(0.047f, 0.031f); return;
    case sLHa: case sRHa: a = b = lin(0.036f, 0.028f); return;
    case sLTh: case sRTh: a = b = lin(0.098f, 0.064f); return;
    case sLCa: case sRCa: a = b = (u < 0.35f ? 0.060f + 0.008f * u / 0.35f : 0.068f - 0.028f * (u - 0.35f) / 0.65f); return;
    case sLFt: case sRFt: a = b = lin(0.050f, 0.040f); return;
    default: a = lin(0.072f, 0.084f), b = lin(0.086f, 0.104f); return;
    }
}
V3 surface(int seg, float u, float phi, float lift) {
    const Seg& s = B.s[seg];
    float a, b;
    radii(seg, u, a, b);
    return mix(s.p0, s.p1, u) + s.e1 * (std::cos(phi) * (a + lift)) + s.e2 * (std::sin(phi) * (b + lift));
}
V3 normalAt(int seg, float phi) { return norm(B.s[seg].e1 * std::cos(phi) + B.s[seg].e2 * std::sin(phi)); }

void buildBody(const Frame& f) {
    const auto bone = [&](int i) { return at(f.bone[i]); };
    B.up = norm(bone(bNeck) - bone(bPelvis));
    const V3 r = (bone(bRThigh) - bone(bLThigh)) + (bone(bRArm) - bone(bLArm));
    B.right = norm(r - B.up * dot(r, B.up), {f.right[0], f.right[1], f.right[2]});
    B.fwd = norm(cross(B.up, B.right));
    B.ground = std::min(f.bone[bLFoot][2], f.bone[bRFoot][2]) - 0.09f;
    const auto set = [&](int seg, V3 a, V3 b) {
        Seg& s = B.s[seg];
        s.p0 = a, s.p1 = b;
        s.l = std::max(0.03f, len(b - a));
        s.d = norm(b - a);
        V3 e = B.right - s.d * dot(B.right, s.d);
        if (len(e) < 0.35f) e = B.fwd - s.d * dot(B.fwd, s.d);
        s.e1 = norm(e);
        s.e2 = cross(s.d, s.e1);
    };
    set(sTorso, bone(bNeck) + B.up * 0.03f - B.fwd * 0.015f, bone(bPelvis) - B.up * 0.07f - B.fwd * 0.015f);
    set(sLUp, bone(bLArm), bone(bLFore));
    set(sLFo, bone(bLFore), bone(bLHand));
    set(sLHa, bone(bLHand), bone(bLHand) + norm(bone(bLHand) - bone(bLFore)) * 0.14f);
    set(sRUp, bone(bRArm), bone(bRFore));
    set(sRFo, bone(bRFore), bone(bRHand));
    set(sRHa, bone(bRHand), bone(bRHand) + norm(bone(bRHand) - bone(bRFore)) * 0.14f);
    set(sLTh, bone(bLThigh), bone(bLCalf));
    set(sLCa, bone(bLCalf), bone(bLFoot));
    set(sRTh, bone(bRThigh), bone(bRCalf));
    set(sRCa, bone(bRCalf), bone(bRFoot));
    const auto toe = [&](int calf, int foot, float side) {  // the foot points ahead and a little outward, square to the shin
        const V3 shin = norm(bone(foot) - bone(calf));
        const V3 a = norm(B.fwd - shin * dot(B.fwd, shin) + B.right * (side * 0.20f), B.fwd);
        return norm(a * 0.9f + shin * 0.42f);
    };
    set(sLFt, bone(bLFoot), bone(bLFoot) + toe(bLCalf, bLFoot, -1.f) * 0.17f);
    set(sRFt, bone(bRFoot), bone(bRFoot) + toe(bRCalf, bRFoot, 1.f) * 0.17f);
    const V3 h = norm(bone(bHead) - bone(bNeck), B.up);
    set(sHead, bone(bHead) + h * 0.02f - B.fwd * 0.018f, bone(bHead) + norm(h + B.up) * 0.125f - B.fwd * 0.022f);
}

// ---- the paths
constexpr int kPts = 33;
struct Node {
    int seg = 0;
    float u = 0, phi = 0;
};
struct Path {
    int n = 17;               // points, 2^k + 1
    int kind = 0;             // 0 over the surface, 1 off into the air, 2 to another place on the body, 3 to the ground, 4 back along his way
    Node node[kPts];          // kind 0
    Node from, to;            // 1..3
    V3 dir;                   // 1: where to, in the body's axes; 3: sideways on the ground
    float length = 0.3f, bow = 0.1f, amp = 0.04f;
    float jit[kPts][3] = {};
    int parentPt = -1;        // a branch: starts at this point of the main path
    float width = 1.f, bright = 1.f;
};
struct Bolt {
    Path main;
    std::vector<Path> twig;
    double born = 0, nextJag = 0;
    float life = 0.12f, creepU = 0, creepPhi = 0, again = 0;
    int col = 0;
    float seedF = 0;
    float shift = 0;  // while he vibrates: it runs over one of his doubles, so far beside him
};
std::vector<Bolt> g_list;
float g_acc[6] = {}, g_accArm[2][4] = {}, g_accDouble = 0;
V3 g_camRight;
// what storm.cpp puts in for one picture
struct Strand {
    int first = 0, n = 0;
    bool blue = false, blob = false;
    float maxPx = 3.4f, glow = 1.f, hot = 0;
};
std::vector<Pt> g_pt;
std::vector<Strand> g_strand;
int g_burst = 0;
bool g_burstKnown = false;

// midpoint displacement: large kinks with smaller ones on them, as lightning has
void fractal(float (*v)[3], int n, int k, float amp) {
    v[0][k] = v[n - 1][k] = 0;
    float a = amp;
    for (int step = n - 1; step > 1; step /= 2) {
        for (int i = step / 2; i < n; i += step) v[i][k] = 0.5f * (v[i - step / 2][k] + v[i + step / 2][k]) + rnd(-1, 1) * a;
        a *= 0.60f;
    }
}
void jag(Path& p) {
    for (int k = 0; k < 3; k++) fractal(p.jit, p.n, k, p.amp);
    if (p.kind == 1) {  // its far end is free as well
        const float a[3] = {rnd(-1, 1) * p.amp, rnd(-1, 1) * p.amp, rnd(-1, 1) * p.amp};
        for (int i = 0; i < p.n; i++)
            for (int k = 0; k < 3; k++) p.jit[i][k] += a[k] * i / (p.n - 1);
    }
}

// one step of METRES along the body from a node; UP is the way it goes (1 away from the trunk's top); false: no way on
void walk(Node& n, float metres, float& way, float turn) {
    n.u += way * metres / B.s[n.seg].l;
    n.phi += turn;
    const int s = n.seg;
    if (n.u > 1.f) {
        n.u = 0.02f;
        switch (s) {
        case sTorso: n.seg = std::cos(n.phi) < 0 ? sLTh : sRTh; break;
        case sLUp: n.seg = sLFo; break;
        case sLFo: n.seg = sLHa; break;
        case sRUp: n.seg = sRFo; break;
        case sRFo: n.seg = sRHa; break;
        case sLTh: n.seg = sLCa; break;
        case sLCa: n.seg = sLFt; break;
        case sRTh: n.seg = sRCa; break;
        case sRCa: n.seg = sRFt; break;
        default: n.u = 0.98f, way = -way; break;
        }
    } else if (n.u < 0.f) {
        n.u = 0.98f;
        switch (s) {
        case sTorso:
            if (rnd() < 0.3f) n.seg = sHead, n.u = 0.02f;
            else n.seg = std::cos(n.phi) < 0 ? sLUp : sRUp, n.u = 0.02f;
            way = 1.f;
            break;
        case sLUp: n.seg = sTorso, n.u = 0.16f, n.phi = kPi + rnd(-0.6f, 0.6f), way = 1.f; break;
        case sRUp: n.seg = sTorso, n.u = 0.16f, n.phi = rnd(-0.6f, 0.6f), way = 1.f; break;
        case sLFo: n.seg = sLUp; break;
        case sLHa: n.seg = sLFo; break;
        case sRFo: n.seg = sRUp; break;
        case sRHa: n.seg = sRFo; break;
        case sLTh: n.seg = sTorso, n.phi = kPi + rnd(-0.8f, 0.8f); break;
        case sLCa: n.seg = sLTh; break;
        case sLFt: n.seg = sLCa; break;
        case sRTh: n.seg = sTorso, n.phi = rnd(-0.8f, 0.8f); break;
        case sRCa: n.seg = sRTh; break;
        case sRFt: n.seg = sRCa; break;
        default: n.seg = sTorso, n.u = 0.03f, way = 1.f; break;
        }
    }
}
Node anywhere() {
    // by how much of the body each part is
    static const float w[kSegs] = {0.30f, 0.07f, 0.07f, 0.035f, 0.07f, 0.07f, 0.035f, 0.085f, 0.065f, 0.015f, 0.085f, 0.065f, 0.015f, 0.05f};
    float r = rnd() * 1.03f;
    Node n;
    for (int i = 0; i < kSegs; i++) {
        r -= w[i];
        n.seg = i;
        if (r <= 0) break;
    }
    n.u = rnd(n.seg == sTorso ? 0.12f : 0.02f, 0.98f);
    n.phi = rnd(0, 2 * kPi);
    return n;
}

Node onArm(int side) {  // 1 the left arm, 2 the right one: mostly the hand and the forearm
    const float r = rnd();
    Node n;
    n.seg = (side == 1 ? sLUp : sRUp) + (r < 0.50f ? 2 : r < 0.88f ? 1 : 0);
    n.u = rnd(r < 0.88f ? 0.04f : 0.5f, 0.98f);
    n.phi = rnd(0, 2 * kPi);
    return n;
}

V3 evalAt(const Bolt& b, const Path& p, int i, float age, const V3* parent);
V3 eval(const Bolt& b, const Path& p, int i, float age, const V3* parent) {
    const V3 q = evalAt(b, p, i, age, parent);
    return parent || b.shift == 0.f ? q : q + g_camRight * b.shift;
}
V3 evalAt(const Bolt& b, const Path& p, int i, float age, const V3* parent) {
    const float s = static_cast<float>(i) / (p.n - 1);
    const float* j = p.jit[i];
    if (p.kind == 0) {
        const Node& n = p.node[i];
        float a, bb;
        radii(n.seg, n.u, a, bb);
        const float r = std::max(0.03f, 0.5f * (a + bb));
        // it stays on the surface: the kinks go along it and around it, and only outward from it
        const float u = clamp01(n.u + (j[0] * 0.8f + b.creepU * age) / B.s[n.seg].l);
        const float lift = 0.007f + std::fabs(j[2]) * 0.40f + p.bow * std::sin(kPi * s);
        return surface(n.seg, u, n.phi + (j[1] + b.creepPhi * age) / r, lift);
    }
    const V3 P = parent ? *parent : surface(p.from.seg, p.from.u, p.from.phi, 0.006f);
    const V3 J = {j[0], j[1], j[2]};
    if (p.kind == 1) {
        const V3 d = B.right * p.dir.x + B.fwd * p.dir.y + B.up * p.dir.z;
        return P + d * (p.length * s) + J;
    }
    if (p.kind == 2) {
        const V3 E = surface(p.to.seg, p.to.u, p.to.phi, 0.006f);
        const V3 out = norm(normalAt(p.from.seg, p.from.phi) + normalAt(p.to.seg, p.to.phi), B.fwd);
        return mix(P, E, s) + out * (p.bow * std::sin(kPi * s)) + J;
    }
    if (p.kind == 4) {
        const V3 side = norm(cross(B.back, {0, 0, 1}));
        V3 Q = P + B.back * (p.length * s) + side * (p.dir.x * s * s) + J * std::min(1.f, 0.35f + 1.3f * s);
        Q.z += p.dir.z * s;
        Q.z = std::max(Q.z, B.ground + 0.03f);
        return Q;
    }
    V3 E = P + B.right * p.dir.x + B.fwd * p.dir.y;
    E.z = B.ground;
    return mix(P, E, s) + J;
}

void twigs(Bolt& b, int n, float shareLen, float mainLen) {
    for (int i = 0; i < n; i++) {
        Path t;
        t.kind = 1;
        t.n = 9;
        t.parentPt = static_cast<int>(rnd(0.15f, 0.85f) * (b.main.n - 1));
        t.length = mainLen * shareLen * rnd(0.6f, 1.3f);
        t.amp = t.length * 0.14f;
        // on with the main path for a bit, and away from the body
        const V3 p0 = eval(b, b.main, std::max(0, t.parentPt - 2), 0, nullptr), p1 = eval(b, b.main, std::min(b.main.n - 1, t.parentPt + 2), 0, nullptr);
        const V3 along = norm(p1 - p0);
        const Node& nd = b.main.kind == 0 ? b.main.node[t.parentPt] : b.main.from;
        const V3 d = norm(along * rnd(0.5f, 1.1f) + normalAt(nd.seg, nd.phi) * rnd(0.25f, 0.9f) + V3{rnd(-1, 1), rnd(-1, 1), rnd(-1, 1)} * 0.55f);
        t.dir = {dot(d, B.right), dot(d, B.fwd), dot(d, B.up)};
        t.width = rnd(0.45f, 0.62f);
        t.bright = rnd(0.65f, 0.9f);
        jag(t);
        b.twig.push_back(t);
    }
}

// KIND 0 a hair on the skin, 1 one that runs over the body, 2 a leap into the air, 3 an arc to another limb, 4 into the ground,
// 5 torn off backward while he runs
// ARM 1, 2: on that arm only (an attack). SHIFT: on a double of him while he vibrates.
void spawn(int kind, const Options& o, double t, float I, std::vector<Born>& born, bool big = false, int arm = 0, float shift = 0) {
    Bolt b;
    b.born = t;
    b.nextJag = t + rnd(0.030f, 0.055f);
    b.col = rnd() < o.blueShare ? 2 : 0;
    b.seedF = rnd(0, 100);
    b.again = rnd() < 0.38f ? rnd(0.42f, 0.62f) : 0.f;
    Path& m = b.main;
    m.from = arm ? onArm(arm) : anywhere();
    b.shift = shift;
    float size = 0.3f, L = 0.3f;
    if (kind <= 1) {
        L = kind == 0 ? rnd(0.05f, 0.14f) : rnd(0.22f, 0.55f) * (0.75f + 0.65f * I) * (arm ? 0.62f : 1.f);
        m.kind = 0;
        m.n = kind == 0 ? 9 : 33;
        m.amp = kind == 0 ? L * 0.20f : std::min(0.080f, L * 0.19f);
        m.bow = kind == 0 ? 0.f : rnd(0.f, 1.f) < 0.35f ? rnd(0.02f, 0.055f) : 0.f;
        m.width = kind == 0 ? rnd(0.40f, 0.60f) : rnd(0.85f, 1.35f);
        m.bright = kind == 0 ? rnd(0.55f, 0.85f) : 1.f;
        Node n = m.from;
        float way = rnd() < 0.5f ? 1.f : -1.f;
        const float turn = rnd(-1.6f, 1.6f) / (m.n - 1);
        for (int i = 0; i < m.n; i++) {
            m.node[i] = n;
            walk(n, L / (m.n - 1), way, turn);
        }
        b.life = kind == 0 ? rnd(0.05f, 0.10f) : rnd(0.10f, 0.21f);
        b.creepU = rnd(-1.2f, 1.2f), b.creepPhi = rnd(-0.9f, 0.9f);  // metres a second
        jag(m);
        if (kind == 1) twigs(b, rnd() < 0.25f ? 0 : 1 + static_cast<int>(rnd() * (1.6f + 1.8f * I)), 0.34f, L);
        size = kind == 0 ? 0.f : 0.45f;
    } else if (kind == 2) {
        m.kind = 1;
        L = (big ? rnd(0.35f, 0.75f) : rnd(0.13f, 0.36f)) * (0.75f + 0.55f * I);
        const V3 d = norm(normalAt(m.from.seg, m.from.phi) + V3{rnd(-1, 1), rnd(-1, 1), rnd(-1, 1)} * 0.6f);
        m.dir = {dot(d, B.right), dot(d, B.fwd), dot(d, B.up)};
        m.length = L, m.amp = L * 0.15f;
        m.n = L > 0.25f ? 33 : 17;
        m.width = big ? rnd(1.1f, 1.6f) : rnd(0.75f, 1.1f);
        b.life = rnd(0.07f, 0.14f) * (big ? 1.5f : 1.f);
        jag(m);
        twigs(b, big ? 3 : 1 + static_cast<int>(rnd() * 2.2f), 0.45f, L);
        size = big ? 1.f : 0.6f;
    } else if (kind == 3) {
        // from a hand, a forearm or a calf to the trunk or the other side
        static const int from[] = {sLHa, sRHa, sLFo, sRFo, sLUp, sRUp, sLCa, sRCa};
        static const int to[] = {sTorso, sLTh, sRTh, sTorso, sHead, sTorso, sLTh, sRTh};
        float best = 9;
        for (int k = 0; k < 4; k++) {  // the nearest of a few: it jumps where the way is short
            Node a, c;
            a.seg = from[static_cast<int>(rnd() * 8) % 8], a.u = rnd(0.1f, 0.95f), a.phi = rnd(0, 2 * kPi);
            c.seg = to[static_cast<int>(rnd() * 8) % 8], c.u = rnd(0.12f, 0.9f), c.phi = rnd(0, 2 * kPi);
            if (arm) {  // from the hand back to the arm
                a.seg = arm == 1 ? sLHa : sRHa;
                const float w = rnd();
                c.seg = w < 0.6f ? a.seg - 1 : w < 0.85f ? a.seg - 2 : sTorso;
            }
            if (a.seg == c.seg || (a.seg == sLUp && c.seg == sTorso) || (a.seg == sRUp && c.seg == sTorso)) continue;
            const float l = len(surface(a.seg, a.u, a.phi, 0) - surface(c.seg, c.u, c.phi, 0));
            if (l > 0.10f && l < best) best = l, m.from = a, m.to = c;
        }
        if (best > 0.75f) return;
        L = best;
        m.kind = 2;
        m.n = 33;
        m.amp = L * 0.12f;
        m.bow = L * rnd(0.10f, 0.35f);
        m.width = rnd(0.9f, 1.3f);
        b.life = rnd(0.08f, 0.16f);
        jag(m);
        twigs(b, 1 + static_cast<int>(rnd() * 2.f), 0.35f, L);
        size = 0.7f;
    } else if (kind == 5) {
        if (B.run < 0.05f) return;
        m.kind = 4;
        L = rnd(0.9f, 2.0f) + rnd(0.6f, 2.6f) * B.run * (0.5f + 0.5f * I);
        m.length = L;
        m.dir = {rnd(-0.32f, 0.32f) * L, 0, rnd(-0.28f, 0.10f) * L};
        m.n = 33;
        m.amp = 0.06f + L * 0.060f;
        m.width = rnd(1.0f, 1.7f);
        b.life = rnd(0.08f, 0.17f);
        jag(m);
        for (int i = 0, n = 1 + static_cast<int>(rnd() * 2.8f); i < n; i++) {  // branches that also stream back
            Path w;
            w.kind = 4;
            w.n = 17;
            w.parentPt = static_cast<int>(rnd(0.10f, 0.70f) * (m.n - 1));
            w.length = L * rnd(0.20f, 0.45f);
            w.dir = {rnd(-0.75f, 0.75f) * w.length, 0, rnd(-0.45f, 0.35f) * w.length};
            w.amp = w.length * 0.10f;
            w.width = rnd(0.5f, 0.75f), w.bright = rnd(0.7f, 0.95f);
            jag(w);
            b.twig.push_back(w);
        }
        size = 0.6f;
    } else {
        static const int from[] = {sLFt, sRFt, sLCa, sRCa, sLHa, sRHa};
        m.from.seg = from[static_cast<int>(rnd() * 6) % 6], m.from.u = rnd(0.2f, 0.9f);
        const V3 p = surface(m.from.seg, m.from.u, m.from.phi, 0);
        L = p.z - B.ground;
        if (L > 0.95f || L < 0.03f) return;
        m.kind = 3;
        const float w = rnd(0, 2 * kPi), r = rnd(0.12f, 0.45f);
        m.dir = {std::cos(w) * r, std::sin(w) * r, 0};
        L = std::sqrt(L * L + r * r);
        m.n = 33;
        m.amp = L * 0.12f;
        m.width = rnd(0.9f, 1.3f);
        b.life = rnd(0.06f, 0.12f);
        jag(m);
        twigs(b, 2, 0.4f, L);
        size = 0.8f;
    }
    if (g_list.size() < 320) {
        if (size > 0.f && shift == 0.f) {
            Born n;
            const Node& s = m.kind == 0 ? m.node[m.n / 2] : m.from;
            n.bone = kBoneOf[s.seg];
            const V3 p = m.kind == 0 ? eval(b, m, m.n / 2, 0, nullptr) : eval(b, m, m.kind == 4 ? 0 : m.n / 3, 0, nullptr);
            const V3 out = p + normalAt(s.seg, s.phi) * 0.24f;  // well off the skin: close to it the game's light burns a white spot
            b.main.from = m.kind == 0 ? s : m.from;
            n.off[0] = out.x, n.off[1] = out.y, n.off[2] = out.z;  // the bone's own place is taken off by the caller of spawn
            n.col = b.col, n.size = size, n.zap = kind >= 2 && L > (kind == 5 ? 3.f : 0.42f);
            born.push_back(n);
        }
        g_list.push_back(std::move(b));
    }
}

// ---- Direct3D
const char kShader[] = R"(
cbuffer C : register(b0) { float4 g0; float4 g1; };
Texture2D<float> tBody : register(t0);
Texture2D tA : register(t1);
Texture2D tB : register(t2);
Texture2D tC : register(t3);
SamplerState sLin : register(s0);

// the body's depth
struct BI { float3 p : POSITION; };
struct BO { float4 pos : SV_Position; float z : TEXCOORD0; };
BO VSBody(BI i) { BO o; o.pos = float4(i.p.xy, saturate(i.p.z / 60), 1); o.z = i.p.z; return o; }
float PSBody(BO i) : SV_Target { return i.z; }

// a piece of a bolt: the distance to its line
struct SI { float2 p : POSITION; float4 ab : TEXCOORD0; float4 wz : TEXCOORD1; float4 m : TEXCOORD2; };
struct SO { float4 pos : SV_Position; nointerpolation float4 ab : TEXCOORD0; nointerpolation float4 wz : TEXCOORD1; nointerpolation float4 m : TEXCOORD2; };
SO VSSeg(SI i) { SO o; o.pos = float4(i.p, 0, 1); o.ab = i.ab; o.wz = i.wz; o.m = i.m; return o; }
float4 PSSeg(SO i) : SV_Target {
    float2 p = i.pos.xy, a = i.ab.xy, ba = i.ab.zw - a;
    float h = saturate(dot(p - a, ba) / max(dot(ba, ba), 1e-3));
    float d = length(p - a - ba * h);
    if (i.wz.x < 0) {  // soft light in the air: it spills a little over him where he stands before it
        // (in a channel of its own: the glow of the bolts is blurred from their picture, this is soft already)
        float q = saturate(1 - d / i.m.w), s = q * q * q * (0.45 + 0.55 * q);
        s *= lerp(0.25, 1, smoothstep(-0.5, 0.15, tBody.Load(int3(p, 0)) - i.wz.z));
        return float4(i.m.y * smoothstep(0.60, 1.0, q), 0, 0, i.m.x * s);
    }
    float w = lerp(i.wz.x, i.wz.y, h), z = lerp(i.wz.z, i.wz.w, h), I = lerp(i.m.x, i.m.y, h);
    float vis = smoothstep(-0.040, -0.004, tBody.Load(int3(p, 0)) - z);
    float core = saturate(w + 0.5 + 1.1 * td() - d) * min(1, 0.35 + I);  // (dark ones are drawn, not lit: a little thicker)
    float g = 0.80 * exp(-d / (w * 1.1 + 0.9)) + 0.26 * exp(-3.0 * d * d / (i.m.w * i.m.w));
    g *= saturate((i.m.w * 1.25 - d) / (i.m.w * 0.25));
    float blue = i.m.z;
    return float4(core * I, g * I * (1 - blue), g * I * blue, 0) * vis;
}

// whole-picture passes
struct FO { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
FO VSFull(uint id : SV_VertexID) {
    FO o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float4 PSDown(FO i) : SV_Target {  // g0.xy one texel of the source
    float4 c = tA.SampleLevel(sLin, i.uv + g0.xy * float2(-1, -1), 0) + tA.SampleLevel(sLin, i.uv + g0.xy * float2(1, -1), 0);
    c += tA.SampleLevel(sLin, i.uv + g0.xy * float2(-1, 1), 0) + tA.SampleLevel(sLin, i.uv + g0.xy * float2(1, 1), 0);
    return c * 0.25;
}
float4 PSBlur(FO i) : SV_Target {  // g0.xy the step
    float4 c = tA.SampleLevel(sLin, i.uv, 0) * 0.1964826;
    c += (tA.SampleLevel(sLin, i.uv + g0.xy * 1.411765, 0) + tA.SampleLevel(sLin, i.uv - g0.xy * 1.411765, 0)) * 0.2969069;
    c += (tA.SampleLevel(sLin, i.uv + g0.xy * 3.294118, 0) + tA.SampleLevel(sLin, i.uv - g0.xy * 3.294118, 0)) * 0.0944704;
    c += (tA.SampleLevel(sLin, i.uv + g0.xy * 5.176471, 0) + tA.SampleLevel(sLin, i.uv - g0.xy * 5.176471, 0)) * 0.0103814;
    return c;
}
float4 PSOut(FO i) : SV_Target {  // g0: the strength of the near glow, of the wide one, of the light on the body, 1 = show the body
    int3 p = int3(i.pos.xy, 0);
    float4 a = tA.Load(p), n = tB.SampleLevel(sLin, i.uv, 0), w = tC.SampleLevel(sLin, i.uv, 0);
    float body = tBody.Load(p);
    float on = body < 1e5 ? 1 : 0;
    float core = smoothstep(0, 0.62, a.r);
    float g = a.g + n.g * g0.x + w.g * g0.y + 0.9 * (1 - exp(-1.5 * a.a)), b = a.b + n.b * g0.x + w.b * g0.y;
    float3 hot = tone(lerp(float3(1.0, 0.30, 0.02), float3(1.0, 0.74, 0.30), saturate(g * 0.9 - 0.05)));
    float3 col = hot * g + accent() * b;
    // the light it throws on the body: only where the body is, and only on what faces us, so its outline does not show
    float lit = 0;
    if (on > 0) {
        float zx = tBody.Load(p + int3(4, 0, 0)), zX = tBody.Load(p - int3(4, 0, 0)), zy = tBody.Load(p + int3(0, 4, 0)), zY = tBody.Load(p - int3(0, 4, 0));
        float gone = max(max(zx, zX), max(zy, zY)) > 1e5 ? 0 : 1;
        float2 s = float2(zx - zX, zy - zY) / 8 * g1.x / body;  // the slope of the surface, metres a metre
        lit = g0.z * gone * smoothstep(0.35, 0.95, 1 / sqrt(1 + dot(s, s)));
    }
    col += lit * (tone(float3(1.0, 0.46, 0.09)) * (n.g * 0.45 + w.g * 1.7) + accent() * (n.b * 0.45 + w.b * 1.7));
    float cover = saturate((g + b) * 0.55);
    // a dark colour can't shine: its glow is a shadow, and a thin pale rim round the core keeps black bolts from drowning in the night
    float drk = td();
    float rim = smoothstep(0.16, 0.40, a.g + a.b) * (1 - core) * drk;
    cover = lerp(cover, 1 - exp(-(g + b) * 1.15), drk);
    float3 cc = lerp(tone(float3(1.0, 0.992, 0.955)), float3(0.93, 0.965, 1.0) * lerp(1, 0.03, td()), saturate(b * 2 - g));
    col = lerp(col, cc, core);
    float al = saturate(core + (1 - core) * cover);
    col = lerp(col, lerp(float3(0.60, 0.62, 0.66), tn[1].rgb * 0.75, 0.45), rim * 0.80), al = max(al, rim * 0.62);
    if (g0.w > 0.5) { float k = on * 0.45; col = col * (1 - k) + float3(0.1, 0.9, 0.3) * k * saturate(1.4 - frac(body * 6)); al = max(al, k); }
    return float4(min(col, 1), al);
}
)";
struct BodyVtx { float x, y, z; };
struct SegVtx { float x, y, ab[4], wz[4], m[4]; };
constexpr int kMaxBody = 24000, kMaxSeg = 60000;

ComPtr<ID3D11Device> g_dev;
ComPtr<ID3D11DeviceContext> g_ctx;
ComPtr<ID3D11VertexShader> g_vsBody, g_vsSeg, g_vsFull;
ComPtr<ID3D11PixelShader> g_psBody, g_psSeg, g_psDown, g_psBlur, g_psOut;
ComPtr<ID3D11InputLayout> g_ilBody, g_ilSeg;
ComPtr<ID3D11Buffer> g_vbBody, g_vbSeg, g_cb;
ComPtr<ID3D11BlendState> g_blNone, g_blMax, g_blOver;
ComPtr<ID3D11RasterizerState> g_rs;
ComPtr<ID3D11DepthStencilState> g_dsOn, g_dsOff;
ComPtr<ID3D11SamplerState> g_smp;
struct Tex {
    ComPtr<ID3D11Texture2D> t;
    ComPtr<ID3D11RenderTargetView> r;
    ComPtr<ID3D11ShaderResourceView> s;
    int w = 0, h = 0;
};
Tex g_tBody, g_tBolt, g_q[2], g_e[2];  // the body's depth, the bolts, a quarter and an eighth twice (for the blur)
ComPtr<ID3D11Texture2D> g_dt;
ComPtr<ID3D11DepthStencilView> g_dsv;
int g_w = 0, g_h = 0;
bool g_ok = false;
std::vector<BodyVtx> g_bv;
std::vector<SegVtx> g_sv;

bool makeTex(Tex& x, int w, int h, DXGI_FORMAT fmt) {
    x = Tex{};
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = w, d.Height = h, d.MipLevels = 1, d.ArraySize = 1, d.Format = fmt, d.SampleDesc.Count = 1, d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    x.w = w, x.h = h;
    return SUCCEEDED(g_dev->CreateTexture2D(&d, nullptr, &x.t)) && SUCCEEDED(g_dev->CreateRenderTargetView(x.t.Get(), nullptr, &x.r)) &&
           SUCCEEDED(g_dev->CreateShaderResourceView(x.t.Get(), nullptr, &x.s));
}
bool sizeTo(int w, int h) {
    if (w == g_w && h == g_h) return true;
    g_w = w, g_h = h;
    const DXGI_FORMAT hf = DXGI_FORMAT_R16G16B16A16_FLOAT;
    const int qw = std::max(1, w / 4), qh = std::max(1, h / 4), ew = std::max(1, w / 12), eh = std::max(1, h / 12);
    bool ok = makeTex(g_tBody, w, h, DXGI_FORMAT_R32_FLOAT) && makeTex(g_tBolt, w, h, hf) && makeTex(g_q[0], qw, qh, hf) && makeTex(g_q[1], qw, qh, hf) &&
              makeTex(g_e[0], ew, eh, hf) && makeTex(g_e[1], ew, eh, hf);
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = w, d.Height = h, d.MipLevels = 1, d.ArraySize = 1, d.Format = DXGI_FORMAT_D32_FLOAT, d.SampleDesc.Count = 1, d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    g_dt.Reset(), g_dsv.Reset();
    ok = ok && SUCCEEDED(g_dev->CreateTexture2D(&d, nullptr, &g_dt)) && SUCCEEDED(g_dev->CreateDepthStencilView(g_dt.Get(), nullptr, &g_dsv));
    if (!ok) log("bolts: no pictures of %d x %d", w, h), g_ok = false;
    return ok;
}
void constants(float a, float b, float c, float d, float e = 0) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(g_ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    const float v[8] = {a, b, c, d, e, 0, 0, 0};
    memcpy(m.pData, v, sizeof(v));
    g_ctx->Unmap(g_cb.Get(), 0);
}
template <class T>
bool upload(ID3D11Buffer* b, const std::vector<T>& v) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (v.empty() || FAILED(g_ctx->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return false;
    memcpy(m.pData, v.data(), v.size() * sizeof(T));
    g_ctx->Unmap(b, 0);
    return true;
}
void unbind() {
    ID3D11ShaderResourceView* none[4] = {};
    g_ctx->PSSetShaderResources(0, 4, none);
}
void full(const Tex& dst, ID3D11PixelShader* ps, ID3D11ShaderResourceView* src, float x, float y, const D3D11_RECT& part) {
    unbind();
    const D3D11_VIEWPORT vp = {0, 0, static_cast<float>(dst.w), static_cast<float>(dst.h), 0, 1};
    const float kx = static_cast<float>(dst.w) / g_w, ky = static_cast<float>(dst.h) / g_h;
    const D3D11_RECT r = {static_cast<LONG>(part.left * kx), static_cast<LONG>(part.top * ky), static_cast<LONG>(part.right * kx) + 1, static_cast<LONG>(part.bottom * ky) + 1};
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->RSSetScissorRects(1, &r);
    ID3D11RenderTargetView* rt = dst.r.Get();
    g_ctx->OMSetRenderTargets(1, &rt, nullptr);
    constants(x, y, 0, 0);
    g_ctx->PSSetShader(ps, nullptr, 0);
    g_ctx->PSSetShaderResources(1, 1, &src);
    g_ctx->Draw(3, 0);
}
}  // namespace

bool init(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    shutdown();
    g_dev = dev, g_ctx = ctx;
    HMODULE dll = LoadLibraryW(L"d3dcompiler_47.dll");
    const auto comp = dll ? reinterpret_cast<decltype(&D3DCompile)>(GetProcAddress(dll, "D3DCompile")) : nullptr;
    if (!comp) return log("bolts: no shader compiler"), false;
    const std::string src = std::string(tone::kHlsl) + kShader;
    const auto make = [&](const char* entry, const char* target, ComPtr<ID3DBlob>& out) {
        ComPtr<ID3DBlob> err;
        const HRESULT hr = comp(src.c_str(), src.size(), "bolts", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &err);
        if (FAILED(hr)) log("bolts: shader %s did not compile (%08lx): %s", entry, hr, err ? static_cast<const char*>(err->GetBufferPointer()) : "");
        return SUCCEEDED(hr);
    };
    ComPtr<ID3DBlob> vb, vs, vf, p1, p2, p3, p4, p5;
    if (!make("VSBody", "vs_4_0", vb) || !make("VSSeg", "vs_4_0", vs) || !make("VSFull", "vs_4_0", vf) || !make("PSBody", "ps_4_0", p1) || !make("PSSeg", "ps_4_0", p2) ||
        !make("PSDown", "ps_4_0", p3) || !make("PSBlur", "ps_4_0", p4) || !make("PSOut", "ps_4_0", p5))
        return false;
    static const D3D11_INPUT_ELEMENT_DESC ib[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    static const D3D11_INPUT_ELEMENT_DESC is[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                  {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                  {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                  {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    bool ok = SUCCEEDED(dev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, &g_vsBody)) &&
              SUCCEEDED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_vsSeg)) &&
              SUCCEEDED(dev->CreateVertexShader(vf->GetBufferPointer(), vf->GetBufferSize(), nullptr, &g_vsFull)) &&
              SUCCEEDED(dev->CreatePixelShader(p1->GetBufferPointer(), p1->GetBufferSize(), nullptr, &g_psBody)) &&
              SUCCEEDED(dev->CreatePixelShader(p2->GetBufferPointer(), p2->GetBufferSize(), nullptr, &g_psSeg)) &&
              SUCCEEDED(dev->CreatePixelShader(p3->GetBufferPointer(), p3->GetBufferSize(), nullptr, &g_psDown)) &&
              SUCCEEDED(dev->CreatePixelShader(p4->GetBufferPointer(), p4->GetBufferSize(), nullptr, &g_psBlur)) &&
              SUCCEEDED(dev->CreatePixelShader(p5->GetBufferPointer(), p5->GetBufferSize(), nullptr, &g_psOut)) &&
              SUCCEEDED(dev->CreateInputLayout(ib, 1, vb->GetBufferPointer(), vb->GetBufferSize(), &g_ilBody)) &&
              SUCCEEDED(dev->CreateInputLayout(is, 4, vs->GetBufferPointer(), vs->GetBufferSize(), &g_ilSeg));
    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_DYNAMIC, bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE, bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.ByteWidth = kMaxBody * sizeof(BodyVtx);
    ok = ok && SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &g_vbBody));
    bd.ByteWidth = kMaxSeg * sizeof(SegVtx);
    ok = ok && SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &g_vbSeg));
    bd.ByteWidth = 32, bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ok = ok && SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &g_cb));
    D3D11_BLEND_DESC bl = {};
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    ok = ok && SUCCEEDED(dev->CreateBlendState(&bl, &g_blNone));
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = bl.RenderTarget[0].DestBlend = bl.RenderTarget[0].SrcBlendAlpha = bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_MAX;
    ok = ok && SUCCEEDED(dev->CreateBlendState(&bl, &g_blMax));
    bl.RenderTarget[0].DestBlend = bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    ok = ok && SUCCEEDED(dev->CreateBlendState(&bl, &g_blOver));
    D3D11_RASTERIZER_DESC rs = {};
    rs.FillMode = D3D11_FILL_SOLID, rs.CullMode = D3D11_CULL_NONE, rs.DepthClipEnable = FALSE, rs.ScissorEnable = TRUE;
    ok = ok && SUCCEEDED(dev->CreateRasterizerState(&rs, &g_rs));
    D3D11_DEPTH_STENCIL_DESC ds = {};
    ds.DepthEnable = TRUE, ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL, ds.DepthFunc = D3D11_COMPARISON_LESS;
    ok = ok && SUCCEEDED(dev->CreateDepthStencilState(&ds, &g_dsOn));
    ds.DepthEnable = FALSE, ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO, ds.DepthFunc = D3D11_COMPARISON_ALWAYS;
    ok = ok && SUCCEEDED(dev->CreateDepthStencilState(&ds, &g_dsOff));
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    ok = ok && SUCCEEDED(dev->CreateSamplerState(&sd, &g_smp));
    if (!ok) return log("bolts: a shader or state could not be made"), false;
    g_ok = true;
    log("bolts: ready");
    return true;
}
void shutdown() {
    g_ok = false;
    g_w = g_h = 0;
    g_vsBody.Reset(), g_vsSeg.Reset(), g_vsFull.Reset(), g_psBody.Reset(), g_psSeg.Reset(), g_psDown.Reset(), g_psBlur.Reset(), g_psOut.Reset();
    g_ilBody.Reset(), g_ilSeg.Reset(), g_vbBody.Reset(), g_vbSeg.Reset(), g_cb.Reset(), g_blNone.Reset(), g_blMax.Reset(), g_blOver.Reset(), g_rs.Reset();
    g_dsOn.Reset(), g_dsOff.Reset(), g_smp.Reset(), g_dt.Reset(), g_dsv.Reset();
    g_tBody = g_tBolt = g_q[0] = g_q[1] = g_e[0] = g_e[1] = Tex{};
    g_ctx.Reset(), g_dev.Reset();
}
bool ready() { return g_ok; }
void clear() { g_list.clear(), g_strand.clear(), g_pt.clear(); }
void strand(const Pt* p, int n, bool blue, float maxPx, float glow) {
    if (n < 2 || g_pt.size() + n > 24000) return;
    Strand s;
    s.first = static_cast<int>(g_pt.size()), s.n = n, s.blue = blue, s.maxPx = maxPx, s.glow = glow;
    g_pt.insert(g_pt.end(), p, p + n);
    g_strand.push_back(s);
}
void blob(float x, float y, float z, float radius, float k, float hot, bool blue) {
    if (k < 0.004f && hot < 0.004f) return;
    Strand s;
    s.first = static_cast<int>(g_pt.size()), s.n = 1, s.blob = true, s.hot = hot, s.blue = blue;
    g_pt.push_back({x, y, z, radius, k});
    g_strand.push_back(s);
}
float random() { return rnd(); }
void kink(float (*v)[3], int n, int axis, float amp) { fractal(v, n, axis, amp); }
int count() { return static_cast<int>(g_list.size()); }

void body(const Frame& f, const Options& o, int W, int H) {
    if (!g_ok || !f.haveCam || !f.haveBones || W < 16 || H < 16 || !sizeTo(W, H)) return;
    buildBody(f);
    const float Wf = static_cast<float>(W), Hf = static_cast<float>(H), k = Hf * 0.5f / std::max(0.05f, f.tanHalfFov);
    const V3 cam = at(f.cam), cf = at(f.fwd), cr = at(f.right), cu = at(f.up);
    const auto project = [&](V3 p, float& x, float& y, float& z) {
        const V3 d = p - cam;
        z = dot(d, cf);
        if (z < 0.2f) return false;
        x = Wf * 0.5f + dot(d, cr) / z * k, y = Hf * 0.5f - dot(d, cu) / z * k;
        return true;
    };
    // ---- the body
    g_bv.clear();
    constexpr int kSides = 14;
    const auto tri = [&](const float* a, const float* b, const float* c) {
        if (a[2] < 0.2f || b[2] < 0.2f || c[2] < 0.2f || g_bv.size() + 3 > static_cast<size_t>(kMaxBody)) return;
        for (const float* v : {a, b, c}) g_bv.push_back({v[0] / Wf * 2 - 1, 1 - v[1] / Hf * 2, v[2]});
    };
    if (o.boltDepth || o.boltBody)
        for (int s = 0; s < kSegs; s++) {
            if (f.haveFingers && (s == sLHa || s == sRHa)) continue;
            const int rings = s == sTorso ? 9 : 4, caps = 3;
            static float ring[16][kSides][3];
            int n = 0;
            for (int r = -caps; r < rings + caps; r++) {
                float u = static_cast<float>(r) / (rings - 1), shrink = 0.95f, beyond = 0;
                if (r < 0 || r >= rings) {  // the rounded ends
                    const float th = (r < 0 ? -r : r - rings + 1) * (kPi * 0.5f / (caps + 0.15f));
                    float a, bb;
                    radii(s, r < 0 ? 0.f : 1.f, a, bb);
                    shrink *= std::cos(th);
                    beyond = std::sin(th) * std::min(a, bb) * (s == sTorso ? 0.5f : 0.95f) * (r < 0 ? -1.f : 1.f);
                    u = r < 0 ? 0.f : 1.f;
                }
                float a, bb;
                radii(s, u, a, bb);
                const Seg& g = B.s[s];
                const V3 c = mix(g.p0, g.p1, u) + g.d * beyond;
                for (int j = 0; j < kSides; j++) {
                    const float ph = 2 * kPi * j / kSides;
                    const V3 p = c + g.e1 * (std::cos(ph) * a * shrink) + g.e2 * (std::sin(ph) * bb * shrink);
                    float* v = ring[n][j];
                    if (!project(p, v[0], v[1], v[2])) v[2] = 0;
                }
                n++;
            }
            for (int r = 0; r + 1 < n; r++)
                for (int j = 0; j < kSides; j++) {
                    const int j2 = (j + 1) % kSides;
                    tri(ring[r][j], ring[r][j2], ring[r + 1][j]);
                    tri(ring[r + 1][j], ring[r][j2], ring[r + 1][j2]);
                }
        }
    // his hands as they are, for the doubles of him: the palm fans out to the fingers, and each of them has its two joints
    if ((o.boltDepth || o.boltBody) && f.haveFingers) {
        const auto tube = [&](V3 a, V3 b, float r0, float r1) {
            constexpr int n = 8, rings = 5;
            static const float ku[rings] = {0, 0, 0.5f, 1, 1}, kr[rings] = {0.35f, 1, 1, 1, 0.35f}, kb[rings] = {-0.9f, -0.2f, 0, 0.2f, 0.9f};
            const V3 d = norm(b - a);
            V3 e = B.right - d * dot(B.right, d);
            if (len(e) < 0.35f) e = B.fwd - d * dot(B.fwd, d);
            const V3 e1 = norm(e), e2 = cross(d, e1);
            float v[rings][n][3];
            for (int i = 0; i < rings; i++)
                for (int j = 0; j < n; j++) {
                    const float r = r0 + (r1 - r0) * ku[i], ph = 2 * kPi * j / n;
                    const V3 q = mix(a, b, ku[i]) + d * (kb[i] * r) + (e1 * std::cos(ph) + e2 * std::sin(ph)) * (r * kr[i]);
                    if (!project(q, v[i][j][0], v[i][j][1], v[i][j][2])) v[i][j][2] = 0;
                }
            for (int i = 0; i + 1 < rings; i++)
                for (int j = 0; j < n; j++) {
                    const int j2 = (j + 1) % n;
                    tri(v[i][j], v[i][j2], v[i + 1][j]);
                    tri(v[i + 1][j], v[i][j2], v[i + 1][j2]);
                }
        };
        for (int h = 0; h < 2; h++) {
            const V3 wrist = at(f.bone[h ? bRHand : bLHand]);
            for (int i = 0; i < 5; i++) {
                const V3 a = at(f.finger[h][i][0]), b = at(f.finger[h][i][1]), c = at(f.finger[h][i][2]);
                const float r = i == 0 ? 0.0125f : i == 4 ? 0.0095f : 0.0108f;
                tube(wrist, a, 0.022f, i == 0 ? 0.017f : 0.015f);
                tube(a, b, r * 1.12f, r);
                tube(b, c, r, r * 0.92f);
                tube(c, c + norm(c - b) * 0.021f, r * 0.92f, r * 0.85f);
            }
        }
    }
    const float farAway[4] = {kFar, 0, 0, 0}, bf[4] = {0, 0, 0, 0};
    const D3D11_VIEWPORT vp = {0, 0, Wf, Hf, 0, 1};
    const D3D11_RECT all = {0, 0, W, H};
    const UINT off = 0;
    unbind();
    g_ctx->GSSetShader(nullptr, nullptr, 0), g_ctx->HSSetShader(nullptr, nullptr, 0), g_ctx->DSSetShader(nullptr, nullptr, 0);
    g_ctx->RSSetState(g_rs.Get());
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->RSSetScissorRects(1, &all);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->ClearRenderTargetView(g_tBody.r.Get(), farAway);
    if (upload(g_vbBody.Get(), g_bv)) {
        g_ctx->ClearDepthStencilView(g_dsv.Get(), D3D11_CLEAR_DEPTH, 1.f, 0);
        ID3D11RenderTargetView* rt = g_tBody.r.Get();
        g_ctx->OMSetRenderTargets(1, &rt, g_dsv.Get());
        g_ctx->OMSetBlendState(g_blNone.Get(), bf, 0xFFFFFFFF);
        g_ctx->OMSetDepthStencilState(g_dsOn.Get(), 0);
        const UINT st = sizeof(BodyVtx);
        g_ctx->IASetInputLayout(g_ilBody.Get());
        g_ctx->IASetVertexBuffers(0, 1, g_vbBody.GetAddressOf(), &st, &off);
        g_ctx->VSSetShader(g_vsBody.Get(), nullptr, 0);
        g_ctx->PSSetShader(g_psBody.Get(), nullptr, 0);
        g_ctx->Draw(static_cast<UINT>(g_bv.size()), 0);
    }
    ID3D11RenderTargetView* none = nullptr;
    g_ctx->OMSetRenderTargets(1, &none, nullptr);
}
ID3D11ShaderResourceView* bodyDepth() { return g_ok ? g_tBody.s.Get() : nullptr; }

void draw(const Frame& f, const Options& o, double t, float dt, float I, int burstSeq, float burstK, int W, int H, ID3D11RenderTargetView* rtv, std::vector<Born>& born) {
    if (!g_ok || !f.haveCam || !f.haveBones || W < 16 || H < 16 || W != g_w || H != g_h) return void((g_strand.clear(), g_pt.clear()));  // body() comes first
    {
        // the way he goes: by the chest, over the last pictures
        static V3 lastAt;
        static double lastT = -10;
        const V3 c = at(f.bone[bChest]);
        const V3 d = {c.x - lastAt.x, c.y - lastAt.y, 0};
        if (f.t - lastT > 0.25 || len(d) > 40.f) B.back = B.fwd * -1.f, lastAt = c, lastT = f.t;
        else if (len(d) > 0.10f) B.back = norm(d) * -1.f, lastAt = c, lastT = f.t;
        B.run = f.speedster == 2 ? 0.f : sstep((f.kmh - 60.f) / 160.f);
    }
    const float q = o.quality <= 1 ? 0.6f : o.quality == 2 ? 1.f : 1.3f;
    const size_t nBorn = born.size();
    // ---- new ones: how many of each kind are alive on average, over how long they live
    if (I > 0.01f && o.boltAmount > 0.f) {
        const float r = 1.f + 0.5f * B.run;
        const float want[6] = {5.f + 11.f * I, (2.6f + 6.6f * I) * r, (0.5f + 2.3f * I) * r, 0.3f + 1.5f * I, std::max(0.f, I - 0.35f) * 1.6f * (1.f - B.run), (0.8f + 3.0f * I) * B.run};
        static const float life[6] = {0.075f, 0.155f, 0.105f, 0.12f, 0.09f, 0.125f};
        for (int k = 0; k < 6; k++) {
            g_acc[k] = std::min(8.f, g_acc[k] + dt * want[k] * (1.f - (k == 2 || k == 3 ? 0.97f : 0.72f) * std::min(1.f, f.calm * 1.25f)) * q * o.boltAmount / life[k]);  // (while he strikes: a few thin ones)
            while (g_acc[k] >= 1.f) g_acc[k] -= 1.f, spawn(k, o, t, I, born);
        }
    }
    // ---- the arms, while an attack charges them (or the lightning fist is chosen): the same bolts, many more of them there
    g_camRight = at(f.right);
    for (int a = 0; a < 2; a++) {
        const float h = clamp01(a ? f.handR : f.handL);
        if (h < 0.02f || !o.attacks) continue;
        const float want[4] = {2.f + 9.f * h, 0.8f + 6.2f * h, 0.3f + 3.6f * h, 0.2f + 1.7f * h};
        static const float life[4] = {0.075f, 0.155f, 0.105f, 0.12f};
        for (int k = 0; k < 4; k++) {
            g_accArm[a][k] = std::min(6.f, g_accArm[a][k] + dt * want[k] * (1.f - (k >= 2 ? 0.97f : 0.70f) * std::min(1.f, f.calm * 1.25f)) * q / life[k]);  // (while he strikes hardly any that leap off)
            while (g_accArm[a][k] >= 1.f) g_accArm[a][k] -= 1.f, spawn(k, o, t, std::max(0.5f - 0.28f * std::min(1.f, f.calm * 1.25f), h), born, h > 0.75f && k == 2 && f.calm < 0.3f && rnd() < 0.25f, a + 1);
        }
    }
    if (f.phase > 0.02f && o.vibe) {  // he vibrates: they run over his doubles beside him as well
        g_accDouble = std::min(8.f, g_accDouble + dt * 7.f * f.phase * o.vibeStrength * q / 0.155f);
        while (g_accDouble >= 1.f) {
            g_accDouble -= 1.f;
            const float by = 0.040f * o.vibeShift * rnd(1.f, 3.4f) * (rnd() < 0.5f ? -1.f : 1.f);
            spawn(rnd() < 0.3f ? 0 : 1, o, t, 0.6f, born, false, 0, by);
        }
    }
    if (!g_burstKnown) g_burst = burstSeq, g_burstKnown = true;
    if (burstSeq != g_burst) {  // a discharge: a crown of big ones at once
        g_burst = burstSeq;
        const int n = static_cast<int>((7 + 15 * burstK) * q);
        for (int i = 0; i < n; i++) spawn(i % 3 == 0 ? 3 : i % 5 == 4 ? 4 : 2, o, t, std::max(I, 0.85f), born, true);
    }
    for (size_t i = nBorn; i < born.size(); i++)
        for (int k = 0; k < 3; k++) born[i].off[k] -= f.bone[born[i].bone][k];

    // ---- everything in pixels
    const float Wf = static_cast<float>(W), Hf = static_cast<float>(H), k = Hf * 0.5f / std::max(0.05f, f.tanHalfFov);
    const V3 cam = at(f.cam), cf = at(f.fwd), cr = at(f.right), cu = at(f.up);
    const auto project = [&](V3 p, float& x, float& y, float& z) {
        const V3 d = p - cam;
        z = dot(d, cf);
        if (z < 0.2f) return false;
        x = Wf * 0.5f + dot(d, cr) / z * k, y = Hf * 0.5f - dot(d, cu) / z * k;
        return true;
    };
    float bx0 = 1e9f, by0 = 1e9f, bx1 = -1e9f, by1 = -1e9f;
    const auto grow = [&](float x, float y, float r) { bx0 = std::min(bx0, x - r), by0 = std::min(by0, y - r), bx1 = std::max(bx1, x + r), by1 = std::max(by1, y + r); };
    g_sv.clear();
    // M points with their widths and brightnesses; WIDE: how far its glow reaches, as a width
    const auto line = [&](int m, const V3* pt, const float* wu, const float* iu, bool blue, float maxPx, float wide) {
        float px = 0, py = 0, pz = 0, pw = 0, pi = 0;
        bool have = false;
        for (int i = 0; i < m; i++) {
            const V3 P = pt[i];
            float x, y, z;
            if (!project(P, x, y, z)) {
                have = false;
                continue;
            }
            float w = 0.0052f * wu[i] * o.boltWidth * k / z;
            float in = iu[i];
            const float wMin = 0.62f * Hf / 1080.f, wMax = maxPx * Hf / 1080.f;
            if (w < wMin) in *= 0.45f + 0.55f * w / wMin, w = wMin;
            w = std::min(w, wMax);
            if (have && (pi > 0.004f || in > 0.004f) && g_sv.size() + 6 <= static_cast<size_t>(kMaxSeg)) {
                const float gr = std::max(3.f, std::min(26.f * maxPx / 3.4f * Hf / 1080.f, 0.030f * (0.6f + 0.5f * wide) * k / z)), r = gr * 1.25f + w;
                float tx = x - px, ty = y - py;
                const float l = std::sqrt(tx * tx + ty * ty);
                if (l > 1e-3f) tx /= l, ty /= l;
                else tx = 1, ty = 0;
                const float ax = px - tx * r, ay = py - ty * r, ex = x + tx * r, ey = y + ty * r;
                const float c[4][2] = {{ax - ty * r, ay + tx * r}, {ax + ty * r, ay - tx * r}, {ex - ty * r, ey + tx * r}, {ex + ty * r, ey - tx * r}};
                SegVtx v;
                v.ab[0] = px, v.ab[1] = py, v.ab[2] = x, v.ab[3] = y;
                v.wz[0] = pw, v.wz[1] = w, v.wz[2] = pz, v.wz[3] = z;
                v.m[0] = pi, v.m[1] = in, v.m[2] = blue ? 1.f : 0.f, v.m[3] = gr;
                static const int order[6] = {0, 1, 2, 2, 1, 3};
                for (int j : order) {
                    v.x = c[j][0] / Wf * 2 - 1, v.y = 1 - c[j][1] / Hf * 2;
                    g_sv.push_back(v);
                }
                grow(px, py, r), grow(x, y, r);
            }
            px = x, py = y, pz = z, pw = w, pi = in;
            have = true;
        }
    };
    const auto put = [&](const Bolt& b, const Path& p, float age, float alpha, const V3* parent) {
        const int step = o.quality <= 1 && p.n > 17 ? 2 : 1;
        // the points; where the way leads from one part of the body to the next there is a gap: kinks go in there too
        static V3 pt[kPts * 3];
        static float ps[kPts * 3], wu[kPts * 3], iu[kPts * 3];
        int m = 0;
        for (int i = 0; i < p.n; i += step) {
            const float s = static_cast<float>(i) / (p.n - 1);
            const V3 q = eval(b, p, i, age, parent);
            if (p.kind == 0 && i > 0 && m + 6 < kPts * 3) {
                const V3 a = pt[m - 1];
                const float l = len(q - a);
                if (l > 0.045f) {
                    const int n = std::min(5, static_cast<int>(l / 0.025f));
                    for (int j = 1; j < n; j++) {
                        const float u = static_cast<float>(j) / n, w = std::sin(b.seedF * 7.1f + i * 12.9f + j * 78.2f) * 43758.5f, v = std::sin(b.seedF * 3.7f + i * 39.3f + j * 11.1f) * 24634.6f;
                        const V3 d = {w - std::floor(w) - 0.5f, v - std::floor(v) - 0.5f, (w + v) - std::floor(w + v) - 0.5f};
                        pt[m] = mix(a, q, u) + d * (l * 0.28f), ps[m] = s, m++;
                    }
                }
            }
            pt[m] = q, ps[m] = s, m++;
        }
        for (int i = 0; i < m; i++) {
            const float s = ps[i];
            // thick in the middle or at its root, a fine point at a free end
            const float taper = p.kind == 1 || p.kind == 4 ? 1.f - 0.80f * s : 0.45f + 0.55f * std::min(1.f, 5.f * std::min(s, 1.f - s));
            wu[i] = p.width * taper;
            iu[i] = alpha * p.bright * (p.kind == 1 || p.kind == 4 ? 1.f - 0.45f * s : 1.f);
        }
        line(m, pt, wu, iu, b.col == 2, 3.4f, p.width);
    };
    for (size_t i = 0; i < g_list.size();) {
        Bolt& b = g_list[i];
        const float a = static_cast<float>(t - b.born), x = a / b.life;
        if (x >= 1.f || a < -0.5f) {
            g_list[i] = std::move(g_list.back());
            g_list.pop_back();
            continue;
        }
        if (t >= b.nextJag) {
            b.nextJag = t + rnd(0.032f, 0.055f);
            if (b.shift != 0.f) b.shift = 0.040f * o.vibeShift * rnd(1.f, 3.4f) * (rnd() < 0.5f ? -1.f : 1.f);  // the double jumps, and it with it
            jag(b.main);
            for (Path& p : b.twig) jag(p);
        }
        // on at once, then it dies away; some strike again on the same way. A soft flicker, never off and on.
        float e = std::min(1.f, a / 0.010f) * (1.f - sstep(x * 1.05f - 0.05f));
        if (b.again > 0.f && x > b.again) e = std::max(e, 0.9f * (1.f - sstep((x - b.again) / (1.f - b.again))));
        const float fl = 0.88f + 0.12f * std::sin(b.seedF + static_cast<float>(a) * 170.f);
        const float alpha = std::min(1.35f, (0.80f + 0.45f * I) * e * fl * o.boltBright);
        put(b, b.main, a, alpha, nullptr);
        for (const Path& p : b.twig) {
            const V3 root = eval(b, b.main, p.parentPt, a, nullptr);
            put(b, p, a, alpha * 0.95f, &root);
        }
        i++;
    }
    // ---- what storm.cpp put in
    for (const Strand& sd : g_strand) {
        const Pt* p = &g_pt[sd.first];
        if (sd.blob) {
            float x, y, z;
            if (!project({p->x, p->y, p->z}, x, y, z) || g_sv.size() + 6 > static_cast<size_t>(kMaxSeg)) continue;
            const float r = std::min(p->w * k / z, Hf * 1.2f);
            if (x < -r || y < -r || x > Wf + r || y > Hf + r) continue;
            SegVtx v;
            v.ab[0] = v.ab[2] = x, v.ab[1] = v.ab[3] = y;
            v.wz[0] = v.wz[1] = -1, v.wz[2] = v.wz[3] = z;
            v.m[0] = p->in, v.m[1] = sd.hot, v.m[2] = sd.blue ? 1.f : 0.f, v.m[3] = r;
            const float c[4][2] = {{x - r, y - r}, {x + r, y - r}, {x - r, y + r}, {x + r, y + r}};
            static const int order[6] = {0, 1, 2, 2, 1, 3};
            for (int j : order) v.x = c[j][0] / Wf * 2 - 1, v.y = 1 - c[j][1] / Hf * 2, g_sv.push_back(v);
            grow(x, y, r);
            continue;
        }
        static std::vector<V3> pt;
        static std::vector<float> wu, iu;
        pt.resize(sd.n), wu.resize(sd.n), iu.resize(sd.n);
        for (int i = 0; i < sd.n; i++) pt[i] = {p[i].x, p[i].y, p[i].z}, wu[i] = p[i].w, iu[i] = std::min(1.35f, p[i].in * o.boltBright);
        line(sd.n, pt.data(), wu.data(), iu.data(), sd.blue, sd.maxPx, sd.glow);
    }
    g_strand.clear(), g_pt.clear();
    const bool show = o.boltBody;
    if (g_sv.empty() && !show) return;

    if (show) bx0 = by0 = 0, bx1 = Wf, by1 = Hf;
    // the part of the picture that changes: the bolts and their glow
    const float pad = 70.f * Hf / 1080.f;
    const D3D11_RECT part = {static_cast<LONG>(std::max(0.f, bx0 - pad)), static_cast<LONG>(std::max(0.f, by0 - pad)), static_cast<LONG>(std::min(Wf, bx1 + pad)),
                             static_cast<LONG>(std::min(Hf, by1 + pad))};
    if (part.right <= part.left || part.bottom <= part.top) return;

    const float black[4] = {0, 0, 0, 0}, bf[4] = {0, 0, 0, 0};
    const D3D11_VIEWPORT vp = {0, 0, Wf, Hf, 0, 1};
    const UINT off = 0;
    unbind();
    ID3D11Buffer* cb = g_cb.Get();
    g_ctx->PSSetConstantBuffers(0, 1, &cb);
    ID3D11SamplerState* smp = g_smp.Get();
    g_ctx->PSSetSamplers(0, 1, &smp);
    g_ctx->GSSetShader(nullptr, nullptr, 0), g_ctx->HSSetShader(nullptr, nullptr, 0), g_ctx->DSSetShader(nullptr, nullptr, 0);
    g_ctx->RSSetState(g_rs.Get());
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->RSSetScissorRects(1, &part);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    // 2. the bolts
    g_ctx->OMSetDepthStencilState(g_dsOff.Get(), 0);
    g_ctx->ClearRenderTargetView(g_tBolt.r.Get(), black);
    if (upload(g_vbSeg.Get(), g_sv)) {
        ID3D11RenderTargetView* rt = g_tBolt.r.Get();
        g_ctx->OMSetRenderTargets(1, &rt, nullptr);
        g_ctx->OMSetBlendState(g_blMax.Get(), bf, 0xFFFFFFFF);
        const UINT st = sizeof(SegVtx);
        g_ctx->IASetInputLayout(g_ilSeg.Get());
        g_ctx->IASetVertexBuffers(0, 1, g_vbSeg.GetAddressOf(), &st, &off);
        g_ctx->VSSetShader(g_vsSeg.Get(), nullptr, 0);
        tone::bind(g_dev.Get(), g_ctx.Get());
        g_ctx->PSSetShader(g_psSeg.Get(), nullptr, 0);
        ID3D11ShaderResourceView* sb = g_tBody.s.Get();
        g_ctx->PSSetShaderResources(0, 1, &sb);
        g_ctx->Draw(static_cast<UINT>(g_sv.size()), 0);
    }
    // 3. the glow: made small, blurred, and once more
    g_ctx->OMSetBlendState(g_blNone.Get(), bf, 0xFFFFFFFF);
    g_ctx->IASetInputLayout(nullptr);
    g_ctx->VSSetShader(g_vsFull.Get(), nullptr, 0);
    for (Tex* x : {&g_q[0], &g_q[1], &g_e[0], &g_e[1]}) g_ctx->ClearRenderTargetView(x->r.Get(), black);
    full(g_q[0], g_psDown.Get(), g_tBolt.s.Get(), 1.f / W, 1.f / H, part);
    full(g_q[1], g_psBlur.Get(), g_q[0].s.Get(), 1.f / g_q[0].w, 0, part);
    full(g_q[0], g_psBlur.Get(), g_q[1].s.Get(), 0, 1.f / g_q[0].h, part);
    full(g_e[0], g_psDown.Get(), g_q[0].s.Get(), 0.75f / g_q[0].w, 0.75f / g_q[0].h, part);
    full(g_e[1], g_psBlur.Get(), g_e[0].s.Get(), 1.f / g_e[0].w, 0, part);
    full(g_e[0], g_psBlur.Get(), g_e[1].s.Get(), 0, 1.f / g_e[0].h, part);
    // 4. over the picture
    unbind();
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->RSSetScissorRects(1, &part);
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_ctx->OMSetBlendState(g_blOver.Get(), bf, 0xFFFFFFFF);
    constants(1.5f * o.boltGlow, 1.6f * o.boltGlow, 1.0f * o.boltGlow, show ? 1.f : 0.f, k);
    g_ctx->PSSetShader(g_psOut.Get(), nullptr, 0);
    ID3D11ShaderResourceView* in[4] = {g_tBody.s.Get(), g_tBolt.s.Get(), g_q[0].s.Get(), g_e[0].s.Get()};
    g_ctx->PSSetShaderResources(0, 4, in);
    g_ctx->Draw(3, 0);
    unbind();
    ID3D11RenderTargetView* none = nullptr;
    g_ctx->OMSetRenderTargets(1, &none, nullptr);
    g_ctx->OMSetBlendState(nullptr, bf, 0xFFFFFFFF);
}

}  // namespace sf::gfx::bolts
