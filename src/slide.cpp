// SpeedForce - the slide.
//
// (user, 2026-12-26: Circle while he sprints, Ctrl on the keyboard; with the momentum he has, slower and slower, then up again
// or on with the run; Cross or the button again ends it.) The figure stays on the carrier at its height, nothing of the
// physics changes: only his pose goes down (gait.cpp puts it there), his speed runs out, and he steers as somebody does
// who sits on the ground at 400 km/h: a little.
#include "slide.h"

#include <algorithm>
#include <cmath>

#include "audio.h"
#include "moves.h"

namespace sf::slide {
namespace {
constexpr float kKeep = 0.42f;   // with the stick held he is up again with this share of his speed
constexpr float kUp = 3.6f;      // m/s: slower than that he stands up
struct State {
    bool on = false;
    double t0 = 0, upT = -9, cantT = 0, airT = 0, pressT = -9;
    bool airPress = false;
    float v0 = 0, w = 0, time = 1, dist = 0;
    int n = 0;
} X;
float g_hold = -1;
float g_down = 0.61f, g_back = 56.f;  // the game's own figure: see under()
float g_feet[3] = {}, g_v[3] = {};
double g_placed = -9;
}  // namespace

bool on() { return X.on; }
float weight() { return g_hold >= 0 ? g_hold : X.w; }
float steer() { return X.on ? 0.38f : 1.f; }
void hold(float w) { g_hold = w; }
float held() { return g_hold; }
void stop(const char* why) {
    if (!X.on) return;
    X.on = false, X.upT = now();
    log("slide: up again after %.2f s and %.0f m, from %.0f km/h (%s)", X.upT - X.t0, X.dist, X.v0 * 3.6f, why);
}
void drop(const char* why) { stop(why), X.w = 0; }
bool tick(const In& in, double t, float dt, float& speed) {
    if (in.pressed && !X.on && in.flies) X.airPress = true;  // pressed anywhere in a jump: he slides as he lands
    if (X.airPress && in.flies) X.pressT = t;
    else X.airPress = false;
    if (in.stop || in.lost) X.airPress = false;
    if (in.stop || in.lost || in.brake) X.pressT = in.brakeKey && !in.stop && !in.lost ? X.pressT : -9;
    if ((in.pressed || t - X.pressT < 0.6) && !X.on && in.can && in.speed * 3.6f >= cfg.slideMinKmh && t - X.upT > 0.12) {
        X.pressT = -9;
        X.on = true, X.t0 = t, X.v0 = std::max(in.command, in.speed * 0.9f), X.dist = 0, X.cantT = X.airT = 0, X.n++;
        X.time = cfg.slideTime * (0.62f + 0.38f * std::min(1.f, X.v0 / 97.f));  // (350 km/h and more: all of it)
        audio::dash(0.45f);
        log("slide: down at %.0f km/h, for %.1f s", in.speed * 3.6f, X.time);
    } else if (X.on) {
        const float e = static_cast<float>(t - X.t0);
        X.dist += in.speed * dt;
        X.cantT = in.can || in.flies ? 0 : X.cantT + dt;
        X.airT = in.flies ? X.airT + dt : 0;
        if ((in.pressed || in.stop) && e > 0.15f) stop(in.stop ? "the jump button" : "the button again");
        else if (in.lost || X.cantT > 0.15) stop("his run was over");
        else if (X.airT > 0.45) stop("off an edge");
        else if (in.brake && !in.brakeKey) stop("the brake");
    }
    X.w += clampf((X.on ? 1.f : 0.f) - X.w, -dt / 0.27f, dt / 0.17f);
    if (!X.on) return false;
    const float e = static_cast<float>(t - X.t0), u = e / X.time;
    float v;
    if (in.brake && e > 0.30f) v = in.command - in.brakeRate * dt;  // the key held: down to a stop, the leg first
    else if (u < 1.f) v = X.v0 * (1.f - (1.f - kKeep) * u * (0.55f + 0.45f * u));
    else v = in.command - X.v0 * 0.75f / X.time * dt;
    speed = std::max(0.f, std::min(in.command, v));  // (never faster than what an obstacle ahead has left him)
    if (u >= 1.f && in.throttle > 0.25f && !in.brake) stop("he runs on");
    else if (speed < kUp && e > 0.2f) stop("the speed ran out");
    return true;
}
pose::Pose pose(float turn, double t) {
    pose::Pose p = pose::stand();
    // the ground shakes him, a little and quick, more with the speed
    const float v = std::min(1.f, std::sqrt(g_v[0] * g_v[0] + g_v[1] * g_v[1]) / 100.f), q = static_cast<float>(std::fmod(t, 60.0));
    const float a = std::sin(q * 47.f) * 0.6f + std::sin(q * 71.f + 1.3f) * 0.4f, b = std::sin(q * 38.f + 0.7f);
    p.hips = {0.02f, -0.06f, -0.715f + 0.006f * a * v};
    p.hipPitch = -43.f + 1.2f * b * v, p.hipRoll = -9.f + 8.f * turn, p.hipYaw = 12.f;
    p.chestPitch = 13.f, p.chestYaw = -4.f, p.chestRoll = -5.f + 6.f * turn;
    p.headPitch = 4.f, p.headYaw = -6.f * turn;
    // the right leg goes first, the left one is folded under it
    p.leg[1].foot = {-0.02f, 0.83f, 0.05f + 0.010f * b * v}, p.leg[1].knee = {0.15f, 0.3f, 1.f}, p.leg[1].pitch = -24;
    p.leg[0].foot = {0.13f, 0.20f, 0.03f}, p.leg[0].knee = {-1.f, 0.55f, 0.35f}, p.leg[0].pitch = 48;
    // the left hand trails along the ground, the right arm is up for the balance
    p.arm[0].hand = {-0.24f, -0.20f, -0.40f + 0.012f * a * v}, p.arm[0].elbow = {-0.7f, -0.8f, 0.1f}, p.arm[0].curl = 0.12f, p.arm[0].bend = -38;
    p.arm[1].hand = {0.26f, 0.30f + 0.02f * b * v, 0.05f + 0.10f * std::max(0.f, turn)}, p.arm[1].elbow = {0.9f, -0.3f, -0.5f}, p.arm[1].curl = 0.45f;
    return p;
}
void under(float& z, float& back) {
    const float w = weight() > 0.001f && pose::clothed() ? moves::smooth(weight()) : 0.f;
    z = -g_down * w, back = g_back * w;
}
bool moved(float z, float back) {
    float z1, b1;
    under(z1, b1);
    return std::fabs(z1 - z) > 0.004f || std::fabs(b1 - back) > 0.4f || (z1 == 0 && z != 0);
}
pose::Pose onto(const pose::Pose& p, float z, float back) {
    if (z == 0 && back == 0) return p;
    constexpr float kHips = 0.055f;  // over the middle of the figure (as in attack.cpp)
    const float c = std::cos(back * kDeg), s = std::sin(back * kDeg), hy = p.hips.y, hz = kHips + p.hips.z - z;
    pose::Pose q = p;
    q.hips = {p.hips.x, hy * c + hz * s, -hy * s + hz * c - kHips};
    for (auto& l : q.leg) l.foot.y += q.hips.y - p.hips.y, l.foot.z += q.hips.z - p.hips.z;
    q.flipPitch += back;
    return q;
}
void testUnder(float down, float back) { g_down = down, g_back = back; }
void place(const Vector3& feet, float dx, float dy, float speed) {
    g_feet[0] = feet.x, g_feet[1] = feet.y, g_feet[2] = feet.z;
    g_v[0] = dx * speed, g_v[1] = dy * speed, g_v[2] = 0, g_placed = now();
}
bool sparks(float at[3], float v[3]) {
    if (!cfg.slideSparks || !X.on || X.w < 0.7f || now() - g_placed > 0.2) return false;
    for (int c = 0; c < 3; c++) at[c] = g_feet[c], v[c] = g_v[c];
    return true;
}
}  // namespace sf::slide
