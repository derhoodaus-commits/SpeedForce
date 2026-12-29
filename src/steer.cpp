#include "common.h"
#include "steer.h"

#include <cmath>
#include <cstdio>

// The player, 2026-12-22: "Without a dead zone he keeps pulling left and right. With the present one it steers much
// worse." The old way: a dead zone on each axis or none of the pad's own middle, 20 degrees around straight ahead
// without any steering, then the angle squared: the stick held at 45 degrees steered 13 per cent.
namespace sf::steer {
namespace {
struct Middle {
    float x = 0, y = 0;                          // where the stick rests
    float loX = 9, hiX = -9, loY = 9, hiY = -9;  // the last second's span
    float sumX = 0, sumY = 0;
    int n = 0;
    double since = 0;
    bool known = false;
};
Middle g_mid[3];
float g_fx = 0, g_fy = 0;  // the smoothed stick
bool g_dirty = false;
double g_saved = 0;

std::wstring path() { return dir() + L"SpeedForce\\stick.txt"; }

// The stick lies still near the middle for a second: that is its middle. A thumb is never that still.
void learn(Middle& m, float x, float y, double t, int source) {
    const bool near0 = std::sqrt(x * x + y * y) < 0.18f;
    m.loX = std::min(m.loX, x), m.hiX = std::max(m.hiX, x), m.loY = std::min(m.loY, y), m.hiY = std::max(m.hiY, y);
    if (!near0 || m.hiX - m.loX > 0.020f || m.hiY - m.loY > 0.020f) {
        m.loX = m.hiX = x, m.loY = m.hiY = y, m.sumX = m.sumY = 0, m.n = 0, m.since = t;
        return;
    }
    m.sumX += x, m.sumY += y, m.n++;
    if (t - m.since < 1.0 || m.n < 8) return;
    const float cx = clampf(m.sumX / m.n, -0.15f, 0.15f), cy = clampf(m.sumY / m.n, -0.15f, 0.15f);
    const float off = std::fabs(cx - m.x) + std::fabs(cy - m.y);
    if (!m.known || off > 0.012f) {
        log("stick: at rest at %.3f %.3f (%s): taken for its middle", cx, cy, source == 0 ? "the pad itself" : source == 1 ? "ViceHook's pad" : "the game's controls");
        g_dirty = true;
    }
    const float k = m.known ? 0.5f : 1.f;
    m.x += (cx - m.x) * k, m.y += (cy - m.y) * k;
    m.known = true;
    m.sumX = m.sumY = 0, m.n = 0, m.since = t;
    m.loX = m.hiX = x, m.loY = m.hiY = y;
}
void save(double t) {
    if (!g_dirty || t - g_saved < 5.0) return;
    g_dirty = false, g_saved = t;
    FILE* f = nullptr;
    if (_wfopen_s(&f, path().c_str(), L"w") || !f) return;
    for (const Middle& m : g_mid) fprintf(f, "%d %.4f %.4f\n", m.known ? 1 : 0, m.x, m.y);
    fclose(f);
}
float scaled(float v, float c) { return v > c ? (v - c) / (1.f - c) : (v - c) / (1.f + c); }
}  // namespace

void loadMiddle() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path().c_str(), L"r") || !f) return;
    for (Middle& m : g_mid) {
        int k = 0;
        float x = 0, y = 0;
        if (fscanf_s(f, "%d %f %f", &k, &x, &y) != 3) break;
        if (k && std::fabs(x) <= 0.15f && std::fabs(y) <= 0.15f) m.known = true, m.x = x, m.y = y;
    }
    fclose(f);
}
void middle(int source, float& x, float& y) { x = g_mid[source].x, y = g_mid[source].y; }
void reset() { g_fx = g_fy = 0; }

float rate(float ms) {
    // direct when slow, calm when fast; measured against 500 km/h whatever the level
    const float k = std::sqrt(clampf(ms / 138.9f, 0.f, 1.f));
    return cfg.steerRate * lerpf(cfg.steerAtSlow, cfg.steerAtMax, k);
}

Out stick(float lx, float ly, int source, float ms, float dt, double t) {
    Out o;
    Middle& m = g_mid[source];
    if (cfg.stickCentre) learn(m, lx, ly, t, source), save(t);
    const float cx = cfg.stickCentre ? m.x : 0.f, cy = cfg.stickCentre ? m.y : 0.f;
    float x = scaled(lx, cx), y = scaled(ly, cy);
    // smoothing: small tremors go, a real movement of the stick comes through at once
    const float d = std::sqrt((x - g_fx) * (x - g_fx) + (y - g_fy) * (y - g_fy));
    const float tau = cfg.stickSmooth * (1.f - clampf(d / 0.6f, 0.f, 0.9f));
    const float k = tau > 0.002f ? 1.f - std::exp(-dt / tau) : 1.f;
    g_fx += (x - g_fx) * k, g_fy += (y - g_fy) * k;
    x = g_fx, y = g_fy;
    const float mag = std::sqrt(x * x + y * y), dz = cfg.stickDeadzone;
    if (mag <= dz) return o;
    const float n = clampf((mag - dz) / (0.93f - dz), 0.f, 1.f);  // starts at 0 right behind the dead zone: no jump
    const float ang = std::atan2(x, y) / kDeg, aa = std::fabs(ang);  // 0 ahead, 90 to the side, 180 back
    if (aa > 135.f) {
        o.brake = mag > 0.5f;
        return o;
    }
    o.throttle = clampf(n / 0.85f, 0.f, 1.f);
    // nearly straight is straight; beyond that it begins at 0 again
    const float a = clampf((std::min(aa, 90.f) - cfg.padSteerDead) / (90.f - cfg.padSteerDead), 0.f, 1.f);
    const float curve = 1.f + (cfg.padSteerCurve - 1.f) * (0.5f + 0.5f * clampf(ms / 138.9f, 0.f, 1.f));
    o.steer = (ang < 0 ? -1.f : 1.f) * std::pow(std::sin(a * 90.f * kDeg), curve) * std::min(1.f, 0.35f + 0.65f * n);
    return o;
}
}  // namespace sf::steer
