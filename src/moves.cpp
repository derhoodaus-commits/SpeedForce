// SpeedForce - his movements as poses: see moves.h.
#include "moves.h"

#include <algorithm>
#include <cmath>

namespace sf::moves {
namespace {
constexpr float kTau = 6.2831853f;
using pose::P3;
struct Foot { float at, y, z, pitch; };
// a foot's way at full speed, from the touch-down in front of him round to the next one (metres, degrees)
const Foot kFoot[] = {{0.00f, 0.30f, 0.02f, -4},  {0.09f, 0.04f, 0.00f, 4},   {0.18f, -0.38f, 0.02f, 32}, {0.27f, -0.66f, 0.10f, 62},
                      {0.39f, -0.56f, 0.44f, 86}, {0.53f, -0.10f, 0.56f, 52}, {0.67f, 0.34f, 0.52f, 20},  {0.83f, 0.52f, 0.25f, -6}};
constexpr int kN = sizeof(kFoot) / sizeof(kFoot[0]);
float herm(float a, float b, float c, float d, float ta, float tb, float tc, float td, float t) {  // through B and C
    const float h = tc - tb, u = (t - tb) / h;
    const float m0 = (c - a) / (tc - ta) * h, m1 = (d - b) / (td - tb) * h;
    const float u2 = u * u, u3 = u2 * u;
    return (2 * u3 - 3 * u2 + 1) * b + (u3 - 2 * u2 + u) * m0 + (-2 * u3 + 3 * u2) * c + (u3 - u2) * m1;
}
void foot(float ph, float k, pose::Leg& l, float side) {
    ph -= std::floor(ph);
    int i = kN - 1;
    while (i > 0 && kFoot[i].at > ph) i--;
    const auto f = [&](int j) { return kFoot[(j + kN) % kN]; };
    const auto w = [&](int j) { return kFoot[(j + kN) % kN].at + (j < 0 ? -1.f : j >= kN ? 1.f : 0.f); };
    const auto v = [&](float Foot::*m) { return herm(f(i - 1).*m, f(i).*m, f(i + 1).*m, f(i + 2).*m, w(i - 1), w(i), w(i + 1), w(i + 2), ph); };
    const float reach = 0.60f + 0.46f * k, lift = 0.46f + 0.58f * k;
    l.foot = {side * -0.035f * k, v(&Foot::y) * reach, std::max(0.f, v(&Foot::z)) * lift};
    l.pitch = v(&Foot::pitch) * (0.6f + 0.4f * k);
    l.toe = clampf(l.pitch > 20 && ph < 0.3f ? (l.pitch - 20) * 0.7f : 0.f, 0.f, 30.f);
    l.knee = {side * 0.06f, 1.f, 0.f};
}
void arm(float s, float k, pose::Arm& a, float side) {  // S -1 all the way back .. 1 in front
    const P3 back{side * 0.07f, -0.36f, -0.10f}, mid{side * 0.06f, 0.10f, -0.27f}, front{side * -0.09f, 0.33f, 0.13f};
    const float u = std::fabs(s), v = 1.f - u * u;
    const P3& e = s < 0 ? back : front;
    const float g = 0.55f + 0.45f * k;
    const auto m = [&](float x, float y) { return y + (x - y) * (1.f - v) * g; };
    a.hand = {m(e.x, mid.x), m(e.y, mid.y), m(e.z, mid.z)};
    const float q = (s + 1.f) * 0.5f;
    a.elbow = {side * 0.32f, -1.f + 0.6f * q, -0.15f - 0.75f * q};
    a.curl = 0.72f, a.roll = 0, a.bend = 0;
}
}  // namespace
float smooth(float v) { return v = clampf(v, 0.f, 1.f), v * v * (3.f - 2.f * v); }
float cadence(float v) {
    static const float at[][2] = {{0, 0.8f}, {3, 1.35f}, {6, 1.95f}, {14, 3.5f}, {28, 5.0f}, {56, 6.2f}, {97, 7.4f}, {195, 9.0f}};
    for (int i = 1; i < 8; i++)
        if (v < at[i][0]) return at[i - 1][1] + (at[i][1] - at[i - 1][1]) * (v - at[i - 1][0]) / (at[i][0] - at[i - 1][0]);
    return at[7][1];
}
Pose run(float ph, float k, float lean) {
    k = clampf(k, 0.f, 1.f);
    Pose p = pose::stand();
    foot(ph, k, p.leg[0], -1.f);
    foot(ph + 0.5f, k, p.leg[1], 1.f);
    const float c = std::cos((ph - 0.92f) * kTau);  // 1: the left leg all the way in front
    p.hips = {0.f, 0.f, -0.022f - 0.043f * k - (0.020f + 0.012f * k) * std::cos((ph - 0.10f) * 2 * kTau)};
    p.hipYaw = -9.f * c * (0.5f + 0.5f * k), p.hipRoll = 2.5f * std::sin((ph - 0.05f) * kTau);
    p.chestYaw = 27.f * c * (0.45f + 0.55f * k), p.chestRoll = -2.5f * std::sin((ph - 0.05f) * kTau);
    p.hipPitch = (6.f + 16.f * k) * lean, p.chestPitch = (7.f + 18.f * k) * lean;
    p.headPitch = 3.f + 3.f * k, p.headYaw = 0;
    const float s = std::cos((ph - 0.89f) * kTau);
    arm(-s, k, p.arm[0], -1.f);  // against the leg of the same side
    arm(s, k, p.arm[1], 1.f);
    return p;
}
Pose guard() {
    Pose p = pose::stand();
    p.hips = {0, 0.02f, -0.08f}, p.hipYaw = -25, p.chestYaw = -8, p.chestPitch = 9, p.hipPitch = 3;
    p.leg[0].foot = {-0.02f, 0.27f, 0}, p.leg[1].foot = {0.05f, -0.28f, 0.03f}, p.leg[1].pitch = 16;
    p.leg[1].knee = {0.45f, 1, 0};
    p.arm[0].hand = {0.08f, 0.27f, 0.02f}, p.arm[0].elbow = {-0.6f, 0, -1}, p.arm[0].curl = 1;
    p.arm[1].hand = {-0.10f, 0.20f, -0.02f}, p.arm[1].elbow = {0.6f, 0, -1}, p.arm[1].curl = 1;
    return p;
}
Pose brake() {
    Pose p = pose::stand();
    p.hips = {0, -0.10f, -0.20f}, p.hipPitch = -14, p.chestPitch = 16, p.hipYaw = -24, p.chestYaw = 12, p.headPitch = 4;
    p.leg[0].foot = {-0.04f, 0.46f, 0.02f}, p.leg[0].pitch = -14;
    p.leg[1].foot = {0.10f, -0.14f, 0.0f}, p.leg[1].pitch = 8, p.leg[1].knee = {0.5f, 1, 0};
    p.arm[0].hand = {-0.24f, 0.26f, -0.20f}, p.arm[0].elbow = {-1, -0.4f, -0.3f}, p.arm[0].curl = 0.35f;
    p.arm[1].hand = {0.32f, 0.00f, -0.26f}, p.arm[1].elbow = {0.8f, -0.7f, -0.5f}, p.arm[1].curl = 0.35f;
    return p;
}
Pose sample(const Key* k, int n, float t) {
    if (t <= k[0].t) return k[0].p;
    for (int i = 1; i < n; i++)
        if (t < k[i].t) {
            float u = (t - k[i - 1].t) / std::max(0.001f, k[i].t - k[i - 1].t);
            u = k[i].ease == 'i' ? u * u : k[i].ease == 'o' ? 1.f - (1.f - u) * (1.f - u) : k[i].ease == 'l' ? u : smooth(u);
            return pose::mix(k[i - 1].p, k[i].p, u);
        }
    return k[n - 1].p;
}
Pose mirror(const Pose& p) {
    Pose r = p;
    std::swap(r.arm[0], r.arm[1]), std::swap(r.leg[0], r.leg[1]);
    for (int i = 0; i < 2; i++) {
        r.arm[i].hand.x *= -1, r.arm[i].elbow.x *= -1, r.arm[i].roll *= -1;
        r.leg[i].foot.x *= -1, r.leg[i].knee.x *= -1;
    }
    r.hips.x *= -1, r.hipYaw *= -1, r.hipRoll *= -1, r.chestYaw *= -1, r.chestRoll *= -1, r.headYaw *= -1, r.flipRoll *= -1, r.flipYaw *= -1;
    return r;
}
}  // namespace sf::moves
