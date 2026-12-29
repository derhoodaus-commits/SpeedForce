// SpeedForce - his own movements on the game's skeleton.
//
// The game (build 1.0.2.1) poses a skeleton from an animation frame in one routine, game+0x4DA5740 (three register
// arguments, none on the stack). It writes each bone's place against its parent (rotation, translation, scale: 48 bytes a
// slot) and works out the places in the figure's own space behind them. After it, for the player's skeleton only, this
// turns the bones once more and has the game work the places out again (game+0x4DA4DB0). Everything that hangs on bones
// follows: clothes, guns, the custom figure's mesh, the effects.
// Where the routine is and how a skeleton is laid out comes from Kerosene's bodyshape.cpp (MIT, ACDevkit and the Kerosene
// contributors), written from the method of the Modmee Character Editor (Modmee; KLVS and Z-ROX). The code here is our own.
#include "pose.h"

#include <intrin.h>

#include <atomic>
#include <vector>
#include <cmath>
#include <cstring>

#include "hook.h"
#include "movement.h"
#include "swap.h"

namespace sf::pose {
namespace {
using A = uintptr_t;
constexpr uint32_t kPose = 0x04DA5740, kUpdate = 0x04DA4DB0, kBoneIndex = 0x000746E0;
const uint8_t kPoseSig[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x28, 0x01, 0x00, 0x00};
const uint8_t kUpdateSig[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x81, 0xD4, 0x01, 0x00, 0x00, 0x85, 0xC0, 0x7E, 0x4A};
const uint8_t kIndexSig[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x38};
A g_base = 0;
int g_ok = 0;  // 0 not looked yet, 1 usable, -1 not

bool peek(A a, void* out, size_t n) {
    if (a < 0x10000) return false;
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
template <class T> bool rd(A a, T& v) { return peek(a, &v, sizeof(T)); }
bool same(uint32_t rva, const uint8_t* b, size_t n) {
    uint8_t now[32];
    return peek(g_base + rva, now, n) && !std::memcmp(now, b, n);
}
bool usable() {
    if (g_ok) return g_ok > 0;
    g_ok = -1;
    if (!hook::ready()) return false;
    g_base = reinterpret_cast<A>(getGameBase());
    if (!same(kUpdate, kUpdateSig, sizeof kUpdateSig) || !same(kBoneIndex, kIndexSig, sizeof kIndexSig)) {
        log("pose: the game's skeleton routines are not where they must be, off");
        return false;
    }
    g_ok = 1;
    return true;
}

struct Skel {
    A obj = 0, buf = 0;
    int n = 0;                     // posed slots
    uint32_t rig = 0, count = 0;   // bones of the rig, all bones
    A table() const { return buf + size_t(2 * n + 1) * 48; }
};
A guardedSkel(A ped, A fn) {
    __try {
        return reinterpret_cast<A (*)(A)>(fn)(ped);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
bool open(const Ped& p, Skel& s) {
    s = Skel();
    if (!usable()) return false;
    const A ped = warp::pedPointer(p);
    A vt = 0, fn = 0;
    if (!ped || !rd(ped, vt) || vt < g_base || vt > g_base + 0xB06D000 || !rd(vt + 0xA8, fn) || fn < g_base || fn > g_base + 0xB06D000) return false;
    const A obj = guardedSkel(ped, fn);
    int32_t n = 0;
    if (obj < 0x10000 || !rd(obj, s.buf) || !rd(obj + 0x1D0, s.rig) || !rd(obj + 0x1D4, s.count) || !rd(obj + 0x1D8, n)) return false;
    if (n <= 0 || n > 2048 || s.count == 0 || s.count > 4096 || s.rig > s.count || s.buf < 0x10000) return false;
    s.n = n, s.obj = obj;
    return true;
}
int boneIndex(A skel, const char* name) {
    int ix = -1;
    __try {
        if (!reinterpret_cast<bool (*)(A, uint32_t, int*)>(g_base + kBoneIndex)(skel, joaat(name), &ix)) ix = -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ix = -1;
    }
    return ix;
}
int slotOf(const Skel& s, int bone) {
    int16_t slot = -1;
    if (bone < 0 || bone >= static_cast<int>(s.count) || !rd(s.table() + size_t(bone) * 2, slot) || slot < 0 || slot >= s.n) return -1;
    return slot;
}
int parentOf(const Skel& s, int bone) {
    int16_t parent = -1;
    A a = 0, b = 0;
    if (bone < 0) return -1;
    if (bone < static_cast<int>(s.rig)) {
        if (rd(s.obj + 0x18, a) && rd(a + 0x40, b)) rd(b + size_t(bone) * 2, parent);
    } else if (rd(s.obj + 0x198, a)) rd(a + size_t(bone - s.rig) * 2, parent);
    return parent;
}

// ---- the arithmetic
struct Q { float x = 0, y = 0, z = 0, w = 1; };
constexpr float kRad = 0.01745329252f;
P3 operator+(P3 a, P3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
P3 operator-(P3 a, P3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
P3 operator*(P3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float dot(P3 a, P3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
P3 cross(P3 a, P3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float len(P3 a) { return std::sqrt(dot(a, a)); }
P3 unit(P3 a, P3 other) {
    const float l = len(a);
    return l > 1e-5f ? a * (1.f / l) : other;
}
Q mul(Q a, Q b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
Q inv(Q a) { return {-a.x, -a.y, -a.z, a.w}; }
Q norm(Q a) {
    const float l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z + a.w * a.w);
    return l > 1e-6f ? Q{a.x / l, a.y / l, a.z / l, a.w / l} : Q{};
}
P3 turn(Q q, P3 v) {
    const P3 u{q.x, q.y, q.z}, t = cross(u, v) * 2.f;
    return v + t * q.w + cross(u, t);
}
Q about(char axis, float deg) {
    const float h = deg * kRad * 0.5f, s = std::sin(h), c = std::cos(h);
    return axis == 'x' ? Q{s, 0, 0, c} : axis == 'y' ? Q{0, s, 0, c} : Q{0, 0, s, c};
}
Q axes(P3 x, P3 y, P3 z) {  // the turn that takes the axes to these three
    const float t = x.x + y.y + z.z;
    Q q;
    if (t > 0) {
        const float s = std::sqrt(t + 1.f) * 2;
        q = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s};
    } else if (x.x > y.y && x.x > z.z) {
        const float s = std::sqrt(1.f + x.x - y.y - z.z) * 2;
        q = {0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
    } else if (y.y > z.z) {
        const float s = std::sqrt(1.f + y.y - x.x - z.z) * 2;
        q = {(y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s};
    } else {
        const float s = std::sqrt(1.f + z.z - x.x - y.y) * 2;
        q = {(z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s};
    }
    return norm(q);
}
Q nlerp(Q a, Q b, float k) {
    const float s = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0 ? -1.f : 1.f;
    return norm({a.x + (b.x * s - a.x) * k, a.y + (b.y * s - a.y) * k, a.z + (b.z * s - a.z) * k, a.w + (b.w * s - a.w) * k});
}
// Two bones of length A and B from FROM towards TO, bent towards POLE: the directions of both
void reach(P3 to, float a, float b, P3 pole, P3& d1, P3& d2) {
    float l = len(to);
    const P3 u = unit(to, {0, 0, -1});
    l = clampf(l, std::fabs(a - b) + 0.02f, (a + b) * 0.997f);
    P3 v = pole - u * dot(pole, u);
    if (len(v) < 1e-3f) v = P3{0, 1, 0.01f} - u * dot(P3{0, 1, 0.01f}, u);
    v = unit(v, {0, 1, 0});
    const float c = clampf((a * a + l * l - b * b) / (2 * a * l), -1.f, 1.f), s = std::sqrt(1.f - c * c);
    d1 = u * c + v * s;
    d2 = unit(u * l - d1 * a, u);
}

// ---- the bones it moves
enum Part { Body, Arms, Legs, Head };
enum {
    kRoot, kPelvis, kSpineRoot, kSp0, kSp1, kSp2, kSp3, kSp4, kSp5, kSp6, kNk0, kNk1, kNk2, kHead,
    kLClav, kLUp, kLFore, kLHand, kRClav, kRUp, kRFore, kRHand,
    kLThigh, kLCalf, kLFoot, kLToe, kRThigh, kRCalf, kRFoot, kRToe,
    kLF, kRF = kLF + 14, kBones = kRF + 14  // the fingers: thumb 01, 02, then four times 11, 12, 13
};
const char* const kNames[kLF] = {"skel_root", "skel_pelvis", "skel_spine_root", "skel_spine0", "skel_spine1", "skel_spine2", "skel_spine3", "skel_spine4", "skel_spine5", "skel_spine6", "skel_neck0", "skel_neck1",
                                 "skel_neck2", "skel_head", "skel_l_clavicle", "skel_l_upperarm", "skel_l_forearm", "skel_l_hand", "skel_r_clavicle", "skel_r_upperarm", "skel_r_forearm", "skel_r_hand",
                                 "skel_l_thigh", "skel_l_calf", "skel_l_foot", "skel_l_toe0", "skel_r_thigh", "skel_r_calf", "skel_r_foot", "skel_r_toe0"};
struct Bone {
    int slot = -1;
    Q last, base;        // what was written last, and the game's own under it
    bool seen = false;
};
// The game hangs trouser legs and sleeves on bones of their own, and it sets those from its own pose: they are carried along with the
// limb they lie on. A, B: between which two of the body's bones, K: how much of B.
struct Cloth { short slot = 0, a = 0, b = 0; float k = 0; };
struct Place { Q q; P3 p; };
constexpr int kCloth = 1300;
struct Set {
    Cloth cl[kCloth];
    int cloth = 0;
    A skel = 0;
    int slots = 0;
    Bone b[kBones];
    P3 rootBase, rootLast;
    bool rootSeen = false;
    int who = 0;
    // how his clothes lay on him before the first blow: seen from the bone each goes with
    Place rest[kCloth];
    bool rested = false;
    // Wide trousers are cloth the game works out about its OWN legs, after which no bone moves them: with ours his shins stood in front of
    // the trouser legs, cut off at the top. Whoever wears some keeps the game's legs; they lean with his hips (2026-12-23)
    bool trousers = false;
};
Set g_set[kWho * 3];
int g_setNext = 0;
std::atomic<Set*> g_live[kWho];
struct Want { Pose p; Weight w; };
Want g_want[kWho][8];  // (each has his own: while one stands still for a picture the other one's poses ran over his)
int g_wantNext[kWho] = {};
std::atomic<const Want*> g_wantLive[kWho];
std::atomic<int> g_inside{0}, g_calls{0}, g_faults{0};
bool g_asked[kWho] = {};
Ped g_others[kWho];
struct Held { P3 at; bool on = false; } g_rootHeld[kWho];  // where his hips were when he was taken hold of
int g_cur = Other;  // the place of the one an attack has hold of now; the others only fade
struct Fade { bool on = false; float left = 0, stay = 0, out = 0.28f; Pose p; Weight w; } g_fade[kWho];
int g_state = 0;  // the hook: 0 not in, 1 in, -1 refused
double g_boundAt[kWho] = {-10, -10, -10, -10, -10};

float* local(A buf, int slot) { return reinterpret_cast<float*>(buf + size_t(slot) * 48); }
Q rot(const float* f) { return {f[0], f[1], f[2], f[3]}; }
P3 pos(const float* f) { return {f[4], f[5], f[6]}; }
float* inFigure(A buf, int slots, int slot) { return reinterpret_cast<float*>(buf + size_t(slots + 1 + slot) * 48); }
Place placeOf(const float* f) { return {rot(f), pos(f)}; }
Place moved(const Place& x, const Place& from, const Place& to) {  // X, as it lay on FROM, now that FROM is TO
    const Q d = mul(to.q, inv(from.q));
    return {mul(d, x.q), to.p + turn(d, x.p - from.p)};
}

// The game swings what hangs loose (shirt tails, open jackets, long sleeves) after every jerk of the figure. Seventeen blows in
// little more than a second are jerks as it never has them, and a wide shirt stood off him like a sail (M2, 2026-12-23): it may
// still swing, but no farther than KLOOSE from where it lay on him before the first blow.
constexpr float kLoose = 0.035f, kLooseTurn = 0.16f;  // metres, about 18 degrees
std::atomic<float> g_swung{0.f};                       // tests: the farthest it would have gone
std::atomic<int> g_reined{0};
void steady(Set& S, Place* cloth, const Place* body, float w) {
    const bool first = !S.rested;
    for (int i = 0; i < S.cloth; i++) {
        const Cloth& c = S.cl[i];
        if (c.a == kHead || (S.trousers && c.a >= kLThigh && c.b >= kLThigh)) continue;
        const Place& o = body[c.k > 0.5f ? c.b : c.a];
        const Q io = inv(o.q);
        const Place rel{mul(io, cloth[i].q), turn(io, cloth[i].p - o.p)};
        if (first) {
            S.rest[i] = rel;
            continue;
        }
        const Place& z = S.rest[i];
        const P3 d = rel.p - z.p;
        const float off = len(d), dq = std::fabs(rel.q.x * z.q.x + rel.q.y * z.q.y + rel.q.z * z.q.z + rel.q.w * z.q.w);
        const float ang = 2.f * std::acos(std::min(1.f, dq));
        if (off > g_swung.load(std::memory_order_relaxed)) g_swung = off;
        if (off <= kLoose && ang <= kLooseTurn) continue;
        g_reined++;
        const float keepP = off > kLoose ? kLoose / off : 1.f, keepQ = ang > kLooseTurn ? kLooseTurn / ang : 1.f;
        const Place in{norm(nlerp(z.q, rel.q, 1.f - w * (1.f - keepQ))), z.p + d * (1.f - w * (1.f - keepP))};
        cloth[i] = {mul(o.q, in.q), o.p + turn(o.q, in.p)};
    }
    S.rested = true;
}

std::atomic<int> g_try{0};
std::atomic<unsigned> g_headRuns{0};
P3 g_at[kWho][2][kLF];  // where the pose put a figure's joints (in its own space), written in turns
std::atomic<int> g_atN[kWho];
std::atomic<double> g_atT[kWho];
Place g_mineWas, g_mineIs;  // the same of his own head
Place g_headWas, g_headIs;  // where the game itself has the other one's head, and where the pose put it (in his own space)
struct Jolt { float yaw = 0, pitch = 0, roll = 0; double t = -100; } g_jolt;
const Want* g_joltWant = nullptr;
constexpr double kJolt = 0.55;
float joltNow() {  // 0..1: there at once, back within a third of a second with a little swing
    const double s = sf::now() - g_jolt.t;
    if (s < 0 || s > kJolt) return 0;
    const float x = static_cast<float>(s);
    return std::min(1.f, x / 0.028f) * std::exp(-x / 0.105f) * std::cos(x * 9.f);
}
// Runs on whichever thread of the game poses him, after the game's own pose.
void apply(A skel) {
    Set* S = nullptr;
    for (auto& l : g_live) {
        S = l.load(std::memory_order_acquire);
        if (S && S->skel == skel) break;
        S = nullptr;
    }
    if (!S) return;
    const Want* W = g_wantLive[S->who].load(std::memory_order_acquire);
    if (!W) return;
    g_calls++;
    const A buf = *reinterpret_cast<A*>(skel);
    if (!buf || *reinterpret_cast<int32_t*>(skel + 0x1D8) != S->slots) return;
    const Pose& p = W->p;
    Weight w = W->w;
    if (S->trousers) w.legs = 0;
    const float jolted = S->who == Me ? joltNow() : 0.f;
    if (w.body <= 0.001f && w.arms <= 0.001f && w.legs <= 0.001f && w.head <= 0.001f && std::fabs(jolted) < 0.002f) return;
    Q own[kBones];  // the game's own turn of each
    for (int i = 0; i < kBones; i++) {
        Bone& b = S->b[i];
        if (b.slot < 0) continue;
        const Q now = rot(local(buf, b.slot));
        // the game did not write this one anew: under it is still what it was
        if (!b.seen || std::memcmp(&now, &b.last, sizeof now) != 0) b.base = now;
        own[i] = b.base;
    }
    // the clothes as they lie on him in the game's own pose
    static thread_local Place cloth[kCloth];
    Place body[kBones];
    const bool clothes = S->cloth > 0;
    if (clothes) {
        for (int i = 0; i < kBones; i++) {
            const Bone& b = S->b[i];
            if (b.slot < 0) continue;
            float* d = local(buf, b.slot);
            d[0] = b.base.x, d[1] = b.base.y, d[2] = b.base.z, d[3] = b.base.w;
        }
        float* rd = local(buf, S->b[kRoot].slot);
        const P3 rn = pos(rd), rb = !S->rootSeen || std::memcmp(&rn, &S->rootLast, sizeof rn) != 0 ? rn : S->rootBase;
        rd[4] = rb.x, rd[5] = rb.y, rd[6] = rb.z;
        reinterpret_cast<void (*)(A)>(g_base + kUpdate)(skel);
        for (int i = 0; i < kLF; i++)
            if (S->b[i].slot >= 0) body[i] = placeOf(inFigure(buf, S->slots, S->b[i].slot));
        for (int i = 0; i < S->cloth; i++) cloth[i] = placeOf(inFigure(buf, S->slots, S->cl[i].slot));
        if (g_try != 9) steady(*S, cloth, body, S->who != Me ? w.body : 0.f);
        (S->who != Me ? g_headWas : g_mineWas) = body[kHead];
        rd[4] = rn.x, rd[5] = rn.y, rd[6] = rn.z;
    }
    const auto put = [&](int i, Q q, float k) {
        Bone& b = S->b[i];
        if (b.slot < 0) return;
        const Q r = k >= 0.999f ? norm(q) : nlerp(own[i], q, k);
        if (!(std::fabs(r.x) + std::fabs(r.y) + std::fabs(r.z) + std::fabs(r.w) < 8.f)) return;  // (nor NaN)
        float* d = local(buf, b.slot);
        d[0] = r.x, d[1] = r.y, d[2] = r.z, d[3] = r.w;
        b.last = r, b.seen = true;
    };
    const auto at = [&](int i) { return pos(local(buf, S->b[i].slot)); };
    const auto now = [&](int i) { return rot(local(buf, S->b[i].slot)); };
    // ---- the hips
    float* rd0 = local(buf, S->b[kRoot].slot);
    const P3 rn = pos(rd0);
    if (!S->rootSeen || std::memcmp(&rn, &S->rootLast, sizeof rn) != 0) S->rootBase = rn;
    // (somebody else is built differently: his hips are moved from where the game has them)
    // (and from where they were when he was taken hold of: struck, the game lets him sink or jump for a picture or two, 70 cm down
    // and up again, and the pose went along with it: seen 2026-12-23 21:38)
    if (S->who != Me && !g_rootHeld[S->who].on) g_rootHeld[S->who].at = S->rootBase, g_rootHeld[S->who].on = true;
    const P3 to0 = S->who == Me ? P3{p.hips.x, p.hips.y, 0.055f + p.hips.z} : g_rootHeld[S->who].at + p.hips;
    const P3 rw = S->rootBase + (to0 - S->rootBase) * w.body;
    rd0[4] = rw.x, rd0[5] = rw.y, rd0[6] = rw.z;
    S->rootLast = rw, S->rootSeen = true;
    put(kRoot, mul(about('z', p.hipYaw), mul(about('x', -p.hipPitch), about('y', p.hipRoll))), w.body);
    // ---- the back: x runs up it, y ahead, z to the left; its own curve, and the turn against the hips shared out
    static const float curve[7] = {0.02f, -0.136f, -0.054f, -0.013f, 0.138f, 0.200f, 0.100f}, share[7] = {0, 0.14f, 0.16f, 0.18f, 0.18f, 0.18f, 0.16f};
    put(kPelvis, {0, 0.70710678f, 0, 0.70710678f}, w.body);
    put(kSpineRoot, {0, -0.70710678f, 0, 0.70710678f}, w.body);
    for (int i = 0; i < 7; i++) {
        const Q c{0, 0, curve[i], std::sqrt(1.f - curve[i] * curve[i])};
        put(kSp0 + i, mul(c, mul(about('x', p.chestYaw * share[i]), mul(about('z', p.chestPitch * share[i]), about('y', p.chestRoll * share[i])))), w.body);
        if (std::fabs(jolted) > 0.002f && S->b[kSp0 + i].slot >= 0) {
            const float k = jolted * share[i];
            float* d = local(buf, S->b[kSp0 + i].slot);
            const Q r = norm(mul(rot(d), mul(about('x', g_jolt.yaw * k), mul(about('z', g_jolt.pitch * k), about('y', g_jolt.roll * k)))));
            d[0] = r.x, d[1] = r.y, d[2] = r.z, d[3] = r.w;
            S->b[kSp0 + i].last = r;
        }
    }
    const Q root = now(kRoot);
    const P3 rootAt = pos(rd0);
    Q q = mul(root, now(kSpineRoot));
    P3 at6 = rootAt + turn(root, at(kSpineRoot));
    for (int i = 0; i < 7; i++) at6 = at6 + turn(q, at(kSp0 + i)), q = mul(q, now(kSp0 + i));
    const Q chest = q;
    // ---- the head: looks where it is told in the figure's space, whatever the back does
    {
        static const float nc[4] = {-0.012f, -0.061f, -0.054f, -0.137f};
        Q rest = chest;
        for (float c : nc) rest = mul(rest, {0, 0, c, std::sqrt(1.f - c * c)});
        // upright and straight ahead: x up, y ahead, z left
        const Q up = mul(mul(about('z', p.headYaw), about('x', -p.headPitch)), Q{0, -0.70710678f, 0, 0.70710678f});
        const Q off = nlerp(Q{}, mul(inv(rest), up), 1.f);
        const Q part = nlerp(Q{}, off, 0.27f);  // (four about equal parts)
        Q done = chest;
        for (int i = 0; i < 4; i++) {
            const Q l = i < 3 ? mul({0, 0, nc[i], std::sqrt(1.f - nc[i] * nc[i])}, part) : mul(inv(done), up);
            put(kNk0 + i, l, w.head);
            done = mul(done, l);
        }
    }
    // ---- the arms
    for (int k = 0; k < 2; k++) {
        const int c = k ? kRClav : kLClav, u = c + 1, f = c + 2, h = c + 3;
        const Arm& m = p.arm[k];
        const float sg = k ? 1.f : -1.f;
        // the collar bone goes a little with the arm: forward and up when he reaches out
        const Q rest = norm({sg * 0.141f, sg * 0.710f, -0.242f, 0.646f});
        const float out = clampf(m.hand.y / 0.5f, -0.6f, 1.f), high = clampf((m.hand.z + 0.15f) / 0.6f, 0.f, 1.f);
        put(c, mul(mul(about('x', sg * 16.f * out), about('y', -sg * 20.f * high)), rest), w.arms);
        const Q cq = mul(chest, now(c));
        const P3 sh = at6 + turn(chest, at(c)) + turn(cq, at(u));
        (void)sh;
        P3 d1, d2;
        reach(m.hand, 0.280f, 0.237f, m.elbow, d1, d2);
        P3 y = d2 - d1 * dot(d2, d1);
        y = len(y) > 0.02f ? unit(y, {0, 1, 0}) : unit(m.elbow * -1.f - d1 * dot(m.elbow * -1.f, d1), {0, 1, 0});
        const Q uq = axes(d1, y, cross(d1, y));
        const Q fl = about('z', std::acos(clampf(dot(d1, d2), -1.f, 1.f)) / kRad);
        put(u, mul(inv(cq), uq), w.arms);
        // a turn of the hand is the forearm's: half of it there, half at the wrist
        put(f, mul(fl, about('x', m.roll * 0.5f)), w.arms);
        put(h, mul(about('x', m.roll * 0.5f), about('z', -m.bend)), w.arms);
        // the fingers: what they are bent by now, on to what is wanted
        for (int i = 0; i < 14; i++) {
            const int b = (k ? kRF : kLF) + i;
            if (S->b[b].slot < 0) continue;
            static const float open[3] = {4, 4, 3}, fist[3] = {78, 92, 58};
            const float a = i == 0 ? 8 + 20 * m.curl : i == 1 ? 6 + 44 * m.curl : open[(i - 2) % 3] + (fist[(i - 2) % 3] - open[(i - 2) % 3]) * m.curl;
            Q o = own[b];
            if (o.w < 0) o = {-o.x, -o.y, -o.z, -o.w};
            const float is = -2.f * std::atan2(o.z, o.w) / kRad;
            put(b, mul(o, about('z', -(a - is))), w.arms);
        }
    }
    // ---- the legs
    for (int k = 0; k < 2; k++) {
        const int t = k ? kRThigh : kLThigh;
        const Leg& m = p.leg[k];
        const Q pq = mul(root, now(kPelvis));
        const P3 hip = rootAt + turn(root, at(kPelvis)) + turn(pq, at(t));
        const P3 to = P3{(k ? 0.095f : -0.095f) + m.foot.x, m.foot.y, -0.923f + m.foot.z} - hip;
        P3 d1, d2;
        reach(to, 0.413f, 0.432f, m.knee, d1, d2);
        P3 y = (d2 - d1 * dot(d2, d1)) * -1.f;
        y = len(y) > 0.02f ? unit(y, {0, 1, 0}) : unit(m.knee - d1 * dot(m.knee, d1), {0, 1, 0});
        const Q tq = axes(d1, y, cross(d1, y));
        const Q cl = about('z', -std::acos(clampf(dot(d1, d2), -1.f, 1.f)) / kRad);
        put(t, mul(inv(pq), tq), w.legs);
        put(t + 1, cl, w.legs);
        // the foot: its x runs to the toes; flat on the ground that is 22 degrees down
        const Q cq = mul(tq, cl);
        const float pd = (22.f + m.pitch) * kRad;
        const P3 hd = unit({m.knee.x, m.knee.y, 0}, {0, 1, 0});
        const P3 toe{hd.x * std::cos(pd), hd.y * std::cos(pd), -std::sin(pd)};
        const P3 l = turn(inv(cq), toe);
        put(t + 2, about('z', clampf(std::atan2(l.y, l.x) / kRad, 25.f, 135.f)), w.legs);
        put(t + 3, about('z', 25.f + m.toe), w.legs);
    }
    if (p.flipPitch != 0.f || p.flipRoll != 0.f || p.flipYaw != 0.f) put(kRoot, mul(mul(mul(about('x', -p.flipPitch), about('y', p.flipRoll)), about('z', p.flipYaw)), root), 1.f);
    reinterpret_cast<void (*)(A)>(g_base + kUpdate)(skel);
    {
        const int k = g_atN[S->who] == 0 ? 1 : 0;
        for (int i = 0; i < kLF; i++) g_at[S->who][k][i] = S->b[i].slot >= 0 ? pos(inFigure(buf, S->slots, S->b[i].slot)) : P3{0, 0, 0};
        g_atN[S->who] = k, g_atT[S->who] = sf::now();

    }
    if (!clothes) return;
    for (int i = 0; i < kLF; i++)
        if (S->b[i].slot >= 0) own[i] = rot(inFigure(buf, S->slots, S->b[i].slot));

    if (S->who == Me && S->b[kHead].slot >= 0) g_mineIs = placeOf(inFigure(buf, S->slots, S->b[kHead].slot));
    if (S->who != Me && S->b[kHead].slot >= 0) g_headIs = placeOf(inFigure(buf, S->slots, S->b[kHead].slot)), g_headRuns++;
    for (int i = 0; i < S->cloth; i++) {
        const Cloth& c = S->cl[i];
        if (const int how = g_try; how && S->who != Me && c.a == kHead) {  // tests: which part of the head hangs on what
            const bool own_ = c.slot < 600 && c.slot > 500;
            if ((how == 1 && own_) || (how == 3 && !own_)) continue;
            if (how == 2 && own_) {
                float* d = inFigure(buf, S->slots, c.slot);
                const float* h = inFigure(buf, S->slots, S->b[kHead].slot);
                std::memcpy(d, h, 28);
                continue;
            }
        }
        const Place a = moved(cloth[i], body[c.a], {own[c.a], pos(inFigure(buf, S->slots, S->b[c.a].slot))});
        const Place b = moved(cloth[i], body[c.b], {own[c.b], pos(inFigure(buf, S->slots, S->b[c.b].slot))});
        const Q q = norm(nlerp(a.q, b.q, c.k));
        const P3 at = a.p + (b.p - a.p) * c.k;
        if (!(std::fabs(at.x) + std::fabs(at.y) + std::fabs(at.z) < 20.f)) continue;
        float* d = inFigure(buf, S->slots, c.slot);
        d[0] = q.x, d[1] = q.y, d[2] = q.z, d[3] = q.w, d[4] = at.x, d[5] = at.y, d[6] = at.z;
    }
}
void guardedApply(A skel) {
    __try {
        apply(skel);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faults++;
        for (auto& l : g_live) l = nullptr;
    }
}
using PoseFn = A(__fastcall*)(A, A, A, A);
std::atomic<A> g_watched{0};
std::atomic<void (*)(A)> g_after{nullptr};
void counted(int k, A skel, A from);
void* g_orig = nullptr;
A __fastcall posed(A skel, A b, A c, A d) {
    g_inside++;
    const A r = reinterpret_cast<PoseFn>(g_orig)(skel, b, c, d);
    counted(0, skel, reinterpret_cast<A>(_ReturnAddress()));
    for (auto& l : g_live)
        if (l.load(std::memory_order_relaxed)) {
            guardedApply(skel);
            break;
        }
    if (void (*const fn)(A) = g_after.load(std::memory_order_acquire)) fn(skel);
    g_inside--;
    return r;
}
hook::Def g_def[1] = {{kPose, 19, reinterpret_cast<const char*>(kPoseSig), reinterpret_cast<void*>(posed), &g_orig}};

// Tests: who works out the places of the watched skeleton, and how often
struct Caller { std::atomic<A> from{0}; std::atomic<int> n{0}; };
Caller g_callers[2][8];
// (and every other skeleton with as many bones: does the game keep a second one of him, for his clothes?)
struct Twin { std::atomic<A> skel{0}; std::atomic<A> from{0}; std::atomic<int> n{0}; };
Twin g_twins[2][24];
std::atomic<uint32_t> g_twinCount{0};
void counted(int k, A skel, A from) {
    if (const uint32_t want = g_twinCount.load(std::memory_order_relaxed); want && skel > 0x10000 && *reinterpret_cast<const uint32_t*>(skel + 0x1D4) == want) {
        for (Twin& t : g_twins[k]) {
            A z = 0;
            if (t.skel.load() == skel && t.from.load() == from) { t.n++; break; }
            if (t.skel.compare_exchange_strong(z, skel)) { t.from = from, t.n++; break; }
        }
    }
    if (skel != g_watched.load(std::memory_order_relaxed)) return;
    for (Caller& c : g_callers[k]) {
        A z = 0;
        if (c.from.load() == from || c.from.compare_exchange_strong(z, from)) {
            c.n++;
            return;
        }
    }
}
using UpdateFn = void(__fastcall*)(A, A, A, A);
void* g_updOrig = nullptr;
void __fastcall updated(A skel, A b, A c, A d) {
    g_inside++;
    counted(1, skel, reinterpret_cast<A>(_ReturnAddress()));
    reinterpret_cast<UpdateFn>(g_updOrig)(skel, b, c, d);
    g_inside--;
}
hook::Def g_updDef[1] = {{kUpdate, 6, "\x56\x57\x48\x83\xec\x28", reinterpret_cast<void*>(updated), &g_updOrig}};
bool g_updOn = false;

// which bones of the clothes lie on which limb, from the pose he has now
void dress(const Skel& s, Set& n) {
    n.cloth = 0;
    P3 at[kBones];
    for (int i = 0; i < kLF; i++) {
        float f[12];
        if (n.b[i].slot < 0) continue;
        if (!peek(s.buf + size_t(s.n + 1 + n.b[i].slot) * 48, f, 48)) return;
        at[i] = pos(f);
    }
    static const struct { int a, b, up; float r; } limb[] = {{kLThigh, kLThigh + 1, kPelvis, 0.26f}, {kLThigh + 1, kLThigh + 2, kLThigh, 0.24f}, {kRThigh, kRThigh + 1, kPelvis, 0.26f},
                                                          {kRThigh + 1, kRThigh + 2, kRThigh, 0.24f}, {kLClav + 1, kLClav + 2, kLClav, 0.13f}, {kLClav + 2, kLClav + 3, kLClav + 1, 0.085f},
                                                          {kRClav + 1, kRClav + 2, kRClav, 0.13f}, {kRClav + 2, kRClav + 3, kRClav + 1, 0.085f}};
    // A skirt goes round both legs and hangs on the hips. It is carried by both, each part by the side it hangs on; hung on the nearest leg
    // alone it tore open, and under it stood a shin cut off at the top, for the game leaves out the leg that a skirt hides (2026-12-23)
    const auto onLeg = [&](int thigh, P3 q) {
        P3 near_{};
        float nd = 1e9f;
        for (int i = thigh; i < thigh + 2; i++) {
            const P3 a = at[i], d = at[i + 1] - a, c = a + d * clampf(dot(q - a, d) / std::max(1e-4f, dot(d, d)), 0.f, 1.f);
            if (const float m = len(q - c); m < nd) nd = m, near_ = c;
        }
        return near_;
    };
    const auto between_ = [&](P3 q, float& off) {  // 0 at the left leg, 1 at the right one; off: how far before or behind the line between them
        const P3 l = onLeg(kLThigh, q), d = onLeg(kRThigh, q) - l;
        const float x = clampf(dot(q - l, d) / std::max(1e-4f, dot(d, d)), 0.f, 1.f);
        off = len(q - (l + d * x));
        return x;
    };
    const float hem = at[kPelvis].z - 0.30f, knee = (at[kLThigh + 1].z + at[kRThigh + 1].z) * 0.5f;
    // What the game itself hangs a part on: the first of his own bones up the line. That is no guess: a trouser leg goes with its own
    // shin however wide it is. (Until 2026-12-23 it was the nearest one, and wide trousers went half with the other leg.)
    const auto hangsOn = [&](int bone, int& steps) {
        int up = parentOf(s, bone);
        for (steps = 1; up >= 0 && steps < 24; steps++, up = parentOf(s, up)) {
            const int sl = slotOf(s, up);
            for (int i = 0; i < kBones && sl >= 0; i++)
                if (n.b[i].slot == sl) return i;
        }
        return -1;
    };
    int belt_[2] = {};
    int own_[4] = {};  // rigid with a bone of his, hung between the legs, the rest by the nearest
    // Hats and beards hang on a copy of the head that has no parent: such bones of the rig, with nothing under them, are carried too
    static thread_local char over[4096];
    memset(over, 0, sizeof over);
    for (int bone = 0; bone < static_cast<int>(s.rig); bone++)
        if (const int up = parentOf(s, bone); up >= 0 && up < 4096) over[up] = 1;
    for (int bone = 1; bone < static_cast<int>(s.count) && n.cloth < kCloth; bone++) {
        if (bone < static_cast<int>(s.rig) && (over[bone] || parentOf(s, bone) >= 0)) continue;
        const int sl = slotOf(s, bone);
        float f[12];
        if (sl < 0 || !peek(s.buf + size_t(s.n + 1 + sl) * 48, f, 48)) continue;
        const P3 q = pos(f);
        int best = -1;
        float bd = 1e9f, bx = 0;
        for (int i = 0; i < 8 && bone >= static_cast<int>(s.rig); i++) {
            const P3 a = at[limb[i].a], d = at[limb[i].b] - a;
            const float l2 = std::max(1e-4f, dot(d, d)), x = clampf(dot(q - a, d) / l2, 0.f, 1.f), m = len(q - (a + d * x));
            if (m < limb[i].r && m < bd) bd = m, best = i, bx = x;
        }
        const bool extra = bone >= static_cast<int>(s.rig);
        int steps = 0;
        const int on = extra ? hangsOn(bone, steps) : -1;
        const bool leg = on >= kLThigh && on < kLThigh + 4 || on >= kRThigh && on < kRThigh + 4;
        if (on >= 0 && on != kPelvis && (steps == 1 || leg)) {
            Cloth& c = n.cl[n.cloth++];
            c.slot = static_cast<short>(sl), c.a = c.b = static_cast<short>(on), c.k = 0;
            own_[0]++;
            if (cfg.test && (on == kLClav + 3 || on == kRClav + 3 || on == kLClav + 2 || on == kRClav + 2 || on >= kLF))
                log("cloth: part %d on %s, %d up, %.2f from it", bone, on < kLF ? kNames[on] : "a finger", steps, len(q - at[std::min(on, static_cast<int>(kLF) - 1)]));
            continue;
        }
        // Straps, pouches and holsters at the hip lie beside the hanging hand: they are his belt's, not his hand's (a strap was drawn
        // out from the hip to the lifted hand, 2026-12-26)
        if (best >= 4 && on == kPelvis) {
            belt_[(best & 1)]++;
            if (best & 1) best = -1;
        }
        if (cfg.test && best >= 5 && (best & 1) && extra) log("cloth: part %d by the %s forearm, hangs on %s, %d up, %.2f from it at %.2f %.2f %.2f, elbow %.2f wrist %.2f high", bone, best == 5 ? "left" : "right", on < 0 ? "nothing" : on < kLF ? kNames[on] : "a finger", steps, bd, q.x, q.y, q.z, at[limb[best].a].z, at[limb[best].b].z);
        if (extra && q.z < hem) {
            float off = 0;
            const float x = between_(q, off);
            if (off < 0.75f) {
                const int j = q.z < knee ? 1 : 0;
                Cloth& c = n.cl[n.cloth++];
                c.slot = static_cast<short>(sl), c.a = static_cast<short>(kLThigh + j), c.b = static_cast<short>(kRThigh + j), c.k = x * x * (3.f - 2.f * x);
                own_[1]++;
                continue;
            }
        }
        own_[2]++;
        // Shoes go with the foot, not half with the shin: a sandal stayed behind while the foot was turned (2026-12-23)
        int shoe = -1;
        for (int t = kLThigh; t <= kRThigh && extra; t += kRThigh - kLThigh) {
            const P3 a = at[t + 2], toe = at[t + 3], d = (toe - a) * 1.6f;
            if (len(d) < 0.02f || q.z > a.z + 0.02f) continue;
            const float x = clampf(dot(q - a, d) / std::max(1e-4f, dot(d, d)), -0.45f, 1.f);
            if (len(q - (a + d * x)) < 0.12f) shoe = x * 1.6f > 1.f ? t + 3 : t + 2;
        }
        if (shoe >= 0) {
            Cloth& c = n.cl[n.cloth++];
            c.slot = static_cast<short>(sl), c.a = c.b = static_cast<short>(shoe), c.k = 0;
            continue;
        }
        // The hem of wide trousers and long skirts is farther from the leg than any sleeve from its arm: it was carried by nothing
        // and stayed where the game's own legs stood, beside his
        if (best < 0 && extra && q.z < at[kPelvis].z - 0.22f)
            for (int i = 0; i < 4; i++) {
                const P3 a = at[limb[i].a], d = at[limb[i].b] - a;
                const float x = clampf(dot(q - a, d) / std::max(1e-4f, dot(d, d)), 0.f, 1.f), m = len(q - (a + d * x));
                if (m < 0.60f && m < bd) bd = m, best = i, bx = x;
            }
        // the trunk's own: what is over the hips, or nearer to the back than to the arm
        const P3 pe = at[kPelvis], sp = at[kSp0 + 6] - pe;
        const float sx = clampf(dot(q - pe, sp) / std::max(1e-4f, dot(sp, sp)), 0.f, 1.f), sd = len(q - (pe + sp * sx));
        if (best < 0 || (best >= 4 && sd - 0.13f < bd) || (best < 4 && q.z > at[limb[best & 2].a].z + 0.06f)) {
            // Shirt, jacket, bag, and on the head hair, beard, hat, glasses: they go with the part of the back they are nearest to
            int up = -1;
            float ud = 1e9f, ux = 0;
            for (int i = kSp0; i <= kHead; i++) {
                const int lo = i == kSp0 ? kPelvis : i - 1;
                const P3 a = at[lo], d = at[i] - a;
                const float x = clampf(dot(q - a, d) / std::max(1e-5f, dot(d, d)), 0.f, 1.f), m = len(q - (a + d * x));
                if (m < ud) ud = m, up = i, ux = x;
            }
            const float hd = len(q - (at[kHead] + unit(at[kHead] - at[kNk0], {0, 0, 1}) * 0.09f));
            const bool own_ = bone < static_cast<int>(s.rig);  // (the copy of the head lies at the neck, the others at the pelvis)
            bool under = false;  // (hair, beard, glasses: whatever hangs below his head goes with it, the chin as well)
            for (int up_ = parentOf(s, bone), k = 0; up_ >= 0 && k < 24 && !under; up_ = parentOf(s, up_), k++) under = slotOf(s, up_) == n.b[kHead].slot;
            const bool head = own_ ? q.z > at[kSp0 + 6].z : under || (q.z > at[kHead].z - 0.05f && hd < 0.34f);
            if (!head && ud > 0.42f) continue;
            if (own_ && !head) up = kSp0, ux = 0;
            Cloth& c = n.cl[n.cloth++];
            c.slot = static_cast<short>(sl);
            c.a = static_cast<short>(head ? kHead : up == kSp0 ? kPelvis : up - 1), c.b = static_cast<short>(head ? kHead : up), c.k = head ? 1.f : ux;
            continue;
        }
        Cloth& c = n.cl[n.cloth++];
        c.slot = static_cast<short>(sl);
        const bool first = !(best & 1);
        // near the upper joint a part still goes with what is over it
        const float half = first ? clampf(0.15f + bx / 0.30f, 0.f, 1.f) : clampf(0.5f + bx / 0.30f, 0.f, 1.f);
        c.a = static_cast<short>(limb[best].up), c.b = static_cast<short>(limb[best].a), c.k = half;
        if (first && bx > 0.85f) c.a = static_cast<short>(limb[best].a), c.b = static_cast<short>(limb[best].b), c.k = clampf((bx - 0.85f) / 0.30f, 0.f, 0.5f);
    }
    if (g_try == 7)  // tests: every part from the hem on: where it lies, what the game hangs it on, what carries it here
        for (int bone = std::max(1, static_cast<int>(s.rig)); bone < static_cast<int>(s.count); bone++) {
            const int sl = slotOf(s, bone);
            float f[12];
            int steps = 0;
            if (sl < 0 || !peek(s.buf + size_t(s.n + 1 + sl) * 48, f, 48) || f[6] > std::max(hem, at[kPelvis].z + 0.05f)) continue;
            const int on = hangsOn(bone, steps);
            const Cloth* c = nullptr;
            for (int i = 0; i < n.cloth; i++) if (n.cl[i].slot == sl) c = &n.cl[i];
            log("hem: %d at %.2f %.2f %.2f (knee %.2f, up %d) hangs on %s, %d up; carried by %s and %s %.2f", bone, f[4], f[5], f[6], knee, parentOf(s, bone), on >= 0 ? kNames[on] : "nothing", steps, c ? kNames[c->a] : "-", c ? kNames[c->b] : "-", c ? c->k : 0.f);
        }
    int shin[2] = {};
    for (int bone = static_cast<int>(s.rig); bone < static_cast<int>(s.count); bone++) {
        int steps = 0;
        const int on = hangsOn(bone, steps);
        if (on == kLThigh + 1) shin[0]++;
        if (on == kRThigh + 1) shin[1]++;
    }
    n.trousers = g_try != 5 && std::min(shin[0], shin[1]) >= 13;
    if (n.trousers) log("pose: he wears trousers (%d and %d parts on the shins): the legs stay the game's", shin[0], shin[1]);
    log("pose: his clothes: %d parts on a bone of their own, %d between the legs, %d by the nearest; the hips' beside upper arms %d, beside forearms %d", own_[0], own_[1], own_[2], belt_[0], belt_[1]);
}

bool bind(const Ped& ped, int who) {
    Skel s;
    if (!open(ped, s)) return false;
    const Set* live = g_live[who].load();
    if (live && live->skel == s.obj && live->slots == s.n) return true;
    Set& n = g_set[who * 3 + g_setNext];
    g_setNext = (g_setNext + 1) % 3;
    n = Set();
    n.skel = s.obj, n.slots = s.n, n.who = who;
    int missing = 0;
    for (int i = 0; i < kBones; i++) {
        char nm[32];
        if (i < kLF) strcpy_s(nm, kNames[i]);
        else {
            const int k = i >= kRF, j = i - (k ? kRF : kLF);
            if (j < 2) sprintf_s(nm, "skel_%c_finger0%d", k ? 'r' : 'l', j + 1);
            else sprintf_s(nm, "skel_%c_finger%d%d", k ? 'r' : 'l', (j - 2) / 3 + 1, (j - 2) % 3 + 1);
        }
        n.b[i].slot = slotOf(s, boneIndex(s.obj, nm));
        if (n.b[i].slot < 0) {
            missing++;
            if (i == kLThigh + 3 || i == kRThigh + 3) continue;  // (farther away the game's figures do without toes)
            if (i < kLF) {
                static double said = -100;
                if (now() - said > 10) said = now(), log("pose: this figure has no %s: its movements stay the game's", nm);
                return false;
            }
        }
    }
    // Jason and Lucia wear the game's clothes, too: until 1.1.0 only the opponent's were carried along, and with every blow Jason's
    // shirt and shorts stayed where the game had them while his body went (2026-12-26). Flash's suit is his skin: nothing to carry.
    if (who != Me || !swap::isFlash()) dress(s, n);
    if (who == Me) n.trousers = false;  // (his legs run: whatever he wears has to come along)
    g_live[who].store(&n, std::memory_order_release);
    if (live && live->rested && live->cloth == n.cloth && live->who == who) std::memcpy(n.rest, live->rest, sizeof n.rest), n.rested = true;  // (a new skeleton in the middle of it)
    log("pose: bound to %s skeleton (%d slots, %d fingers missing, %d bones of clothes)", who == Me ? "his" : "the other one's", s.n, missing, n.cloth);
    return true;
}
}  // namespace

Pose stand() {
    Pose p;
    for (int k = 0; k < 2; k++) {
        const float s = k ? 1.f : -1.f;
        p.arm[k].hand = {s * 0.09f, 0.10f, -0.48f};
        p.arm[k].elbow = {s * 0.5f, -1.f, 0.f};
        p.leg[k].knee = {s * 0.12f, 1.f, 0.f};
        p.leg[k].foot = {s * 0.02f, -0.05f, 0};
    }
    return p;
}
Pose mix(const Pose& a, const Pose& b, float k) {
    Pose r;
    const float* x = reinterpret_cast<const float*>(&a);
    const float* y = reinterpret_cast<const float*>(&b);
    float* z = reinterpret_cast<float*>(&r);
    for (size_t i = 0; i < sizeof(Pose) / 4; i++) z[i] = x[i] + (y[i] - x[i]) * k;
    return r;
}
void set(const Pose& p, const Weight& w, int who) {
    if (who == Other) who = g_cur, g_fade[who].p = p, g_fade[who].w = w;
    Want& n = g_want[who][g_wantNext[who]];
    g_wantNext[who] = (g_wantNext[who] + 1) % 8;
    n.p = p, n.w = w;
    g_wantLive[who].store(&n, std::memory_order_release);
    g_asked[who] = true;
}
static void drop(int who) { g_wantLive[who] = nullptr, g_asked[who] = false; }
static void clear(int who) {
    g_live[who] = nullptr;
    drop(who);
    g_others[who] = Ped{}, g_boundAt[who] = -10, g_fade[who].on = false, g_rootHeld[who].on = false;
}
void off(int who) { drop(who == Other ? g_cur : who); }
void jolt(float yaw, float pitch, float roll) {
    const float k = std::max(0.f, joltNow());  // (they come one after another: what is left of the last one adds up)
    const auto lim = [](float v) { return clampf(v, -24.f, 24.f); };
    g_jolt.yaw = lim(g_jolt.yaw * k + yaw), g_jolt.pitch = lim(g_jolt.pitch * k + pitch), g_jolt.roll = lim(g_jolt.roll * k + roll), g_jolt.t = sf::now();
}
void other(const Ped& p) {
    if (!p.valid()) {
        if (!g_fade[g_cur].on) clear(g_cur);
        return;
    }
    int free = -1;
    for (int i = Other; i < kWho; i++) {
        if (g_others[i].valid() && sf::same(p, g_others[i])) {
            if (i != g_cur && !g_fade[g_cur].on) clear(g_cur);
            g_cur = i, g_fade[i].on = false;
            return;
        }
        if (free < 0 || !g_others[i].valid() || (g_others[free].valid() && g_fade[i].left < g_fade[free].left)) free = i;
    }
    if (!g_fade[g_cur].on) clear(g_cur), free = g_cur;
    clear(free);
    g_headWas.p.z = 0.65f;
    g_cur = free, g_others[free] = p;
}
void settle(float stay, float out) {  // the game has him again: our pose goes out of him little by little, in the world's time
    Fade& f = g_fade[g_cur];
    if (!g_asked[g_cur] || f.on) return;
    f.on = true, f.left = 1, f.stay = stay, f.out = std::max(0.05f, out);
    if (const int n = g_reined.exchange(0)) log("pose: loose clothes reined in %d times, the farthest was off by %.0f cm", n, g_swung.exchange(0.f) * 100);
}
static void fades(float dt) {
    for (int i = Other; i < kWho; i++) {
        Fade& f = g_fade[i];
        if (!f.on) continue;
        if (f.stay > 0) f.stay -= dt;  // (he falls from the posture he had, not from standing)
        else f.left -= dt / f.out;
        if (f.left <= 0 || !g_others[i].valid() || !ENTITY::DOES_ENTITY_EXIST(g_others[i])) { clear(i); continue; }
        const float k = f.left * f.left * (3.f - 2.f * f.left);
        Want& n = g_want[i][g_wantNext[i]];
        g_wantNext[i] = (g_wantNext[i] + 1) % 8;
        n.p = f.p, n.w = {f.w.body * k, f.w.arms * k, f.w.legs * k, f.w.head * k};
        n.p.flipPitch *= k, n.p.flipRoll *= k, n.p.flipYaw *= k;
        g_wantLive[i].store(&n, std::memory_order_release);
    }
}
bool clothed() { const Set* s = g_live[Me].load(); return s && s->cloth > 40; }
bool ready() { return g_state > 0 && g_live[Me].load() != nullptr; }
bool headMoved(P3& by) {  // since the last time it was asked: from where the game has his head to where he has it now, in his own space
    static unsigned seen = 0;
    const unsigned n = g_headRuns;
    if (n == seen) return false;
    seen = n, by = g_headIs.p - g_headWas.p;
    return std::fabs(by.x) + std::fabs(by.y) + std::fabs(by.z) < 3.f;
}
P3 headGap() { return g_headIs.p - g_headWas.p; }
bool jointOf(int who, const char* name, P3& at) {
    const int w = who == Other ? g_cur : who, k = g_atN[w];
    if (now() - g_atT[w] > 0.15) return false;
    for (int i = 0; i < kLF; i++)
        if (_stricmp(name, kNames[i]) == 0) return at = g_at[w][k][i], at.x != 0 || at.y != 0 || at.z != 0;

    return false;
}
P3 mineGap(float& turned) {  // the same of his own head, and by how many degrees it is turned against it
    const Q &a = g_mineIs.q, &b = g_mineWas.q;
    turned = 2.f * std::acos(std::min(1.f, std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w))) * 57.29578f;
    return g_mineIs.p - g_mineWas.p;
}
float gameHead() { return g_headWas.p.z; }  // how high the game itself has the other one's head, over the middle of him
int calls() { return g_calls.exchange(0); }
void tick(const Ped& p, double t, float scale) {
    static double was = 0;
    fades(static_cast<float>(std::min(0.1, t - was)) * scale), was = t;
    if (g_faults > 0) {
        log("pose: a fault while posing him: off for this session");
        g_faults = 0, g_state = -1;
        for (int i = 0; i < kWho; i++) drop(i);
        hook::remove(g_def, 1);
    }
    if (g_state < 0) return;
    if (sf::now() - g_jolt.t < kJolt) {
        if (!g_wantLive[Me].load()) set(stand(), Weight{}, Me), g_joltWant = g_wantLive[Me].load();  // (none of our movements is on: the game's pose, and the jerk on it)
    } else if (g_joltWant) {
        if (g_wantLive[Me].load() == g_joltWant) drop(Me);
        g_joltWant = nullptr;
    }
    for (int who = 0; who < kWho; who++) {
        const Ped& e = who == Me ? p : g_others[who];

        if (!g_asked[who]) continue;
        if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) {
            g_live[who] = nullptr;
            continue;
        }
        // Every tick (a comparison as long as it is the same one): a wound makes the game build him a new skeleton, and with half a
        // second between two looks he fell out of the pose meanwhile and jumped back into it (seen 2026-12-23 21:32).
        if (g_live[who].load() || t - g_boundAt[who] > 0.05) {
            g_boundAt[who] = t;
            if (!bind(e, who)) g_live[who] = nullptr;
        }
    }
    bool any = g_after.load() != nullptr;
    for (auto& l : g_live) any = any || l.load();
    if (g_state == 0 && any) {
        g_state = hook::install(g_def, 1) ? 1 : -1;
        log(g_state > 0 ? "pose: in place" : "pose: the game's posing routine could not be reached (another mod has it?): off");
    }
}

void dump(const Ped& p) {
    Skel s;
    if (!open(p, s)) return log("skel: none (usable %d)", g_ok);
    log("skel: object %llx, %d slots, %u bones, %u of the rig", static_cast<unsigned long long>(s.obj), s.n, s.count, s.rig);
    static const char* names[] = {"skel_root", "skel_pelvis", "skel_spine_root", "skel_spine0", "skel_spine1", "skel_spine2", "skel_spine3", "skel_spine4", "skel_spine5", "skel_spine6",
                                  "skel_neck0", "skel_neck1", "skel_neck2", "skel_head", "skel_l_clavicle", "skel_l_collarbone", "skel_l_scapula", "skel_l_acromion", "skel_l_upperarm", "skel_l_forearm", "skel_l_hand",
                                  "skel_l_finger00", "skel_l_finger01", "skel_l_finger02", "skel_l_finger10", "skel_l_finger11", "skel_l_finger12", "skel_l_finger13", "skel_l_finger20", "skel_l_finger21", "skel_l_finger22", "skel_l_finger23",
                                  "skel_r_clavicle", "skel_r_collarbone", "skel_r_scapula", "skel_r_acromion", "skel_r_upperarm", "skel_r_forearm", "skel_r_hand", "skel_r_finger00", "skel_r_finger01", "skel_r_finger11", "skel_r_finger12", "skel_r_finger13",
                                  "skel_l_thigh", "skel_l_calf", "skel_l_foot", "skel_l_toe0", "skel_r_thigh", "skel_r_calf", "skel_r_foot", "skel_r_toe0"};
    for (const char* nm : names) {
        const int b = boneIndex(s.obj, nm), sl = slotOf(s, b), pb = parentOf(s, b), ps = slotOf(s, pb);
        float l[12] = {}, g[12] = {};
        if (sl >= 0) peek(s.buf + size_t(sl) * 48, l, 48), peek(s.buf + size_t(s.n + 1 + sl) * 48, g, 48);
        log("skel: %-18s bone %3d slot %3d parent %3d/%3d  own (%.3f %.3f %.3f) r(%.3f %.3f %.3f %.3f)  figure (%.3f %.3f %.3f) r(%.3f %.3f %.3f %.3f) s%.2f", nm, b, sl, pb, ps, l[4], l[5], l[6], l[0], l[1],
            l[2], l[3], g[4], g[5], g[6], g[0], g[1], g[2], g[3], g[8]);
    }
}
bool boneScale(const Ped& p, const char* name, float* own, float* whole) {  // three numbers each: 1 1 1 as a rule
    Skel s;
    if (!open(p, s)) return false;
    const int sl = slotOf(s, boneIndex(s.obj, name));
    return sl >= 0 && peek(s.buf + size_t(sl) * 48 + 32, own, 12) && peek(s.buf + size_t(s.n + 1 + sl) * 48 + 32, whole, 12);
}
bool raw(const Ped& p, Raw& r) {
    Skel s;
    if (!open(p, s)) return false;
    r.obj = s.obj, r.buf = s.buf, r.n = s.n, r.rig = s.rig, r.count = s.count;
    return true;
}
static Skel skelOf(const Raw& r) {
    Skel s;
    s.obj = r.obj, s.buf = r.buf, s.n = r.n, s.rig = r.rig, s.count = r.count;
    return s;
}
int boneOf(const Raw& s, const char* name) { return boneIndex(s.obj, name); }
int slotOf(const Raw& s, int bone) { return slotOf(skelOf(s), bone); }
int parentOf(const Raw& s, int bone) { return parentOf(skelOf(s), bone); }
bool figure(const Raw& s, int slot, float* twelve) { return slot >= 0 && slot < s.n && peek(s.buf + size_t(s.n + 1 + slot) * 48, twelve, 48); }
bool local(const Raw& s, int slot, float* twelve) { return slot >= 0 && slot < s.n && peek(s.buf + size_t(slot) * 48, twelve, 48); }
void after(void (*fn)(uintptr_t skel)) { g_after.store(fn, std::memory_order_release); }

// Tests: every bone under ROOT with its parent and place, and how often the game poses this one.
void tree(const Ped& p, const char* root) {
    Skel s;
    if (!open(p, s)) return log("tree: none");
    const int r = boneIndex(s.obj, root);
    std::vector<char> in(s.count, 0);
    if (r < 0) return log("tree: no %s", root);
    in[r] = 1;
    for (int b = 0; b < static_cast<int>(s.count); b++) {
        const int pb = parentOf(s, b);
        if (b != r && pb >= 0 && pb < static_cast<int>(s.count) && in[pb]) in[b] = 1;
        if (!in[b]) continue;
        const int sl = slotOf(s, b);
        float l[12] = {}, g[12] = {};
        if (sl >= 0) peek(s.buf + size_t(sl) * 48, l, 48), peek(s.buf + size_t(s.n + 1 + sl) * 48, g, 48);
        log("tree: bone %3d slot %3d parent %3d own (%.3f %.3f %.3f) sc %.2f figure (%.3f %.3f %.3f) sc %.2f", b, sl, pb, l[4], l[5], l[6], l[8], g[4], g[5], g[6], g[8]);
    }
}
// Tests: his head as the game has it and as it is posed, in the world and in his own figure
void attempt(int how) { g_try = how, log("attempt %d", how); }
void heads(const Ped& p) {
    if (g_try == 7) {  // tests: where the hem really lies at the held moment, against the shin that carries it
        Skel s;
        const Set* S = nullptr;
        if (open(p, s))
            for (auto& l : g_live)
                if (const Set* x = l.load(); x && x->skel == s.obj) S = x;
        for (int side = 0; S && side < 2; side++) {
            float a[12] = {}, b[12] = {};
            const int calf = side ? kRThigh + 1 : kLThigh + 1;
            if (!peek(s.buf + size_t(s.n + 1 + S->b[calf].slot) * 48, a, 48) || !peek(s.buf + size_t(s.n + 1 + S->b[calf + 1].slot) * 48, b, 48)) continue;
            log("hold: %s knee %.2f %.2f %.2f, ankle %.2f %.2f %.2f", side ? "right" : "left", a[4], a[5], a[6], b[4], b[5], b[6]);
            for (int i = 0; i < S->cloth; i++) {
                float f[12];
                if (S->cl[i].a != calf || S->cl[i].b != calf || !peek(s.buf + size_t(s.n + 1 + S->cl[i].slot) * 48, f, 48)) continue;
                const P3 d = pos(b) - pos(a), v = pos(f) - pos(a);
                const float x = dot(v, d) / std::max(1e-4f, dot(d, d));
                log("hold:   slot %d at %.2f %.2f %.2f: %.2f down the shin, %.2f from it", S->cl[i].slot, f[4], f[5], f[6], x, len(v - d * x));
            }
        }
    }
    Skel s;
    if (!open(p, s)) return;
    const Vector3 e = ENTITY::GET_ENTITY_COORDS(p, FALSE), was = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(p, vec(g_headWas.p.x, g_headWas.p.y, g_headWas.p.z));
    const Vector3 is = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, boneIndex(s.obj, "skel_head"));
    log("heads: entity %.4f %.4f %.4f h %.3f | was %.4f %.4f %.4f, in the figure %.5f %.5f %.5f turn %.5f %.5f %.5f %.5f | is %.4f %.4f %.4f | skeleton %llx buffer %llx slots %d", e.x, e.y, e.z, ENTITY::GET_ENTITY_HEADING(p), was.x, was.y,
        was.z, g_headWas.p.x, g_headWas.p.y, g_headWas.p.z, g_headWas.q.x, g_headWas.q.y, g_headWas.q.z, g_headWas.q.w, is.x, is.y, is.z, static_cast<unsigned long long>(s.obj), static_cast<unsigned long long>(s.buf), s.n);
}
// Tests: what hangs on his legs, bone by bone counted ("garb")
void garb(const Ped& p, int index) {
    Skel s;
    if (!open(p, s)) return;
    const char* const names[] = {"skel_pelvis", "skel_l_thigh", "skel_r_thigh", "skel_l_calf", "skel_r_calf", "skel_l_foot", "skel_r_foot"};
    int bone[7], sl[7], direct[7] = {}, through[7] = {}, shin[2] = {}, hips = 0;
    float at[7][12] = {};
    for (int i = 0; i < 7; i++) {
        bone[i] = boneIndex(s.obj, names[i]), sl[i] = slotOf(s, bone[i]);
        if (sl[i] >= 0) peek(s.buf + size_t(s.n + 1 + sl[i]) * 48, at[i], 48);
    }
    const float knee = (at[3][6] + at[4][6]) / 2;
    for (int b = static_cast<int>(s.rig); b < static_cast<int>(s.count); b++) {
        int up = parentOf(s, b), k = 0, on = -1;
        for (; up >= 0 && k < 24 && on < 0; k++) {
            for (int i = 0; i < 7; i++) if (up == bone[i]) on = i;
            if (on < 0) up = parentOf(s, up);
        }
        if (on < 0) continue;
        (k == 0 ? direct : through)[on]++;
        float f[12];
        const int x = slotOf(s, b);
        if (x < 0 || !peek(s.buf + size_t(s.n + 1 + x) * 48, f, 48)) continue;
        if (k == 0 && (on == 3 || on == 4) && f[6] < knee - 0.06f) shin[on - 3]++;
        if (on == 0 && f[6] < at[0][6] - 0.25f) hips++;
    }
    log("garb %d: %d extras | pelvis %d+%d, thighs %d+%d %d+%d, calves %d+%d %d+%d, feet %d+%d %d+%d | on the shins %d %d | from the hips below %d", index, static_cast<int>(s.count - s.rig), direct[0], through[0], direct[1], through[1], direct[2], through[2],
        direct[3], through[3], direct[4], through[4], direct[5], through[5], direct[6], through[6], shin[0], shin[1], hips);
}
// Tests: every bone that lies away from his body, or that nothing carries along: "loose"
void loose(const Ped& p) {
    Skel s;
    if (!open(p, s)) return log("loose: none");
    const Set* S = nullptr;
    for (auto& l : g_live)
        if (const Set* x = l.load(); x && x->skel == s.obj) S = x;
    if (!S) return log("loose: he is not posed now");
    P3 at[kLF];
    for (int i = 0; i < kLF; i++) {
        float f[12] = {};
        if (S->b[i].slot >= 0) peek(s.buf + size_t(s.n + 1 + S->b[i].slot) * 48, f, 48);
        at[i] = pos(f);
    }
    for (int i = 0; i < S->cloth; i++)
        for (int bone = 1; bone < static_cast<int>(s.rig); bone++)
            if (slotOf(s, bone) == S->cl[i].slot) log("loose: bone %d of the rig has no parent and goes with %s and %s, %.2f", bone, kNames[S->cl[i].a], kNames[S->cl[i].b], S->cl[i].k);
    int shown = 0, kept = 0, far_ = 0;
    for (int bone = 0; bone < static_cast<int>(s.count); bone++) {
        const int sl = slotOf(s, bone);
        float f[12];
        if (sl < 0 || !peek(s.buf + size_t(s.n + 1 + sl) * 48, f, 48)) continue;
        float d = 1e9f;
        int by = 0;
        for (int i = kPelvis; i < kLF; i++)
            if (S->b[i].slot >= 0 && len(pos(f) - at[i]) < d) d = len(pos(f) - at[i]), by = i;
        bool carried = false;
        for (int i = 0; i < S->cloth; i++) carried = carried || S->cl[i].slot == sl;
        kept += !carried && bone >= static_cast<int>(s.rig), far_ += d > 0.32f;
        if ((d > 0.32f || (!carried && bone >= static_cast<int>(s.rig))) && shown++ < 40)
            log("loose: bone %d slot %d %s parent %d (slot %d) at %.2f %.2f %.2f, %.2f from %s%s", bone, sl, bone < static_cast<int>(s.rig) ? "rig" : "extra", parentOf(s, bone), slotOf(s, parentOf(s, bone)), f[4], f[5], f[6], d, kNames[by], carried ? ", carried" : "");
    }
    std::vector<char> used(s.n + 1, 0);
    for (int bone = 0; bone < static_cast<int>(s.count); bone++)
        if (const int sl = slotOf(s, bone); sl >= 0) used[sl] = 1;
    for (int sl = 0; sl < s.n; sl++) {
        float f[12], l[12];
        if (used[sl] || !peek(s.buf + size_t(s.n + 1 + sl) * 48, f, 48) || !peek(s.buf + size_t(sl) * 48, l, 48)) continue;
        log("loose: slot %d belongs to no bone: at %.2f %.2f %.2f, own %.2f %.2f %.2f", sl, f[4], f[5], f[6], l[4], l[5], l[6]);
    }
    for (int bone = 0; bone < static_cast<int>(s.count); bone++) {  // what still lies where his head was
        const int sl = slotOf(s, bone);
        float f[12];
        if (sl < 0 || !peek(s.buf + size_t(s.n + 1 + sl) * 48, f, 48) || std::fabs(f[4]) > 0.3f || f[5] < -0.12f || f[5] > 0.4f || f[6] < 0.42f) continue;
        char chain[120] = "";
        for (int up = parentOf(s, bone), k = 0; up >= 0 && k < 9; up = parentOf(s, up), k++) sprintf_s(chain + strlen(chain), sizeof chain - strlen(chain), " %d", up);
        const Cloth* c = nullptr;
        for (int i = 0; i < S->cloth; i++)
            if (S->cl[i].slot == sl) c = &S->cl[i];
        log("loose: where his head was: bone %d at %.2f %.2f %.2f, parents%s%s%s", bone, f[4], f[5], f[6], chain, c ? ", carried by " : "", c ? kNames[c->b] : "");
    }
    log("loose: head at %.2f %.2f %.2f; %d bones, %d of the rig, %d carried, %d extras not, %d far", at[kHead].x, at[kHead].y, at[kHead].z, s.count, s.rig, S->cloth, kept, far_);
}
void strays(const Ped& p, const char* root, const char* joint) {
    Skel s;
    if (!open(p, s)) return log("strays: none");
    const int r = boneIndex(s.obj, root), j = boneIndex(s.obj, joint);
    float a[12] = {}, b[12] = {};
    if (slotOf(s, r) < 0 || slotOf(s, j) < 0 || !peek(s.buf + size_t(s.n + 1 + slotOf(s, r)) * 48, a, 48) || !peek(s.buf + size_t(s.n + 1 + slotOf(s, j)) * 48, b, 48)) return log("strays: no %s", root);
    const float d[3] = {b[4] - a[4], b[5] - a[5], b[6] - a[6]}, l = std::max(0.01f, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
    for (int i = 0; i < static_cast<int>(s.count); i++) {
        bool in = false;
        for (int up = i, n = 0; up >= 0 && n < 64; up = parentOf(s, up), n++) in = in || up == r;
        const int sl = slotOf(s, i);
        float g[12] = {};
        if (sl < 0 || (in && i < 555) || !peek(s.buf + size_t(s.n + 1 + sl) * 48, g, 48)) continue;
        const float v[3] = {g[4] - a[4], g[5] - a[5], g[6] - a[6]}, x = (v[0] * d[0] + v[1] * d[1] + v[2] * d[2]) / l;
        const float off = std::sqrt(std::max(0.f, v[0] * v[0] + v[1] * v[1] + v[2] * v[2] - x * x));
        if (in) log("wear: bone %3d parent %3d at %.3f of %.3f, %.3f beside", i, parentOf(s, i), x, l, off);
        else if (x > -0.02f && x < l + 0.4f && off < 0.2f) log("strays: bone %3d parent %3d at %.3f of %.3f, %.3f beside", i, parentOf(s, i), x, l, off);
    }
}
void watch(const Ped& p) {
    Skel s;
    g_watched = open(p, s) ? s.obj : 0;
    if (g_state == 0) g_state = hook::install(g_def, 1) ? 1 : -1;
    if (!g_updOn) g_updOn = hook::install(g_updDef, 1);
    log("watch: skeleton %llx, hooks %d %d", static_cast<unsigned long long>(g_watched.load()), g_state, g_updOn);
}
void twinsTick(const Ped& p) {  // (a hat knocked off: the game builds him a new skeleton)
    Skel s;
    if (!g_twinCount.load() || !open(p, s) || s.count == g_twinCount.load()) return;
    log("twins: now %u bones, %llx, buffer %llx", s.count, static_cast<unsigned long long>(s.obj), static_cast<unsigned long long>(s.buf));
    g_twinCount = s.count;
}
void twins(const Ped& p, bool on) {
    Skel s;
    if (on) {
        if (!open(p, s)) return;
        for (auto& k : g_twins) for (Twin& t : k) t.skel = 0, t.from = 0, t.n = 0;
        g_twinCount = s.count;
        log("twins: looking for skeletons of %u bones, his own is %llx, buffer %llx", s.count, static_cast<unsigned long long>(s.obj), static_cast<unsigned long long>(s.buf));
        return;
    }
    g_twinCount = 0;
    for (int k = 0; k < 2; k++)
        for (Twin& t : g_twins[k])
            if (const A x = t.skel.load()) {
                A b = 0;
                rd(x, b);
                log("twins: %s of %llx (buffer %llx) from game+0x%llx: %d times", k ? "places" : "pose", static_cast<unsigned long long>(x), static_cast<unsigned long long>(b), static_cast<unsigned long long>(t.from.load() - g_base), t.n.load());
            }
}
void watched() {
    for (int k = 0; k < 2; k++)
        for (Caller& c : g_callers[k])
            if (c.from.load()) {
                log("watch: %s from game+0x%llx: %d times", k ? "places" : "pose", static_cast<unsigned long long>(c.from.load() - g_base), c.n.exchange(0));
                c.from = 0;
            }
}
void onUnload() {
    for (int i = 0; i < kWho; i++) drop(i), g_live[i] = nullptr;
    if (g_updOn) hook::remove(g_updDef, 1), g_updOn = false;
    if (g_state > 0) {
        hook::remove(g_def, 1);
        for (int i = 0; i < 100 && g_inside > 0; i++) Sleep(5);
        Sleep(60);  // whoever is on his way out of our function
    }
    g_state = 0;
}
}  // namespace sf::pose
