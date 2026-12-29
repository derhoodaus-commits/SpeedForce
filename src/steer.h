// SpeedForce - the left stick made into steering (0.12.0): its true middle is learned, a small round dead zone with a fresh
// scale beyond it, a soft curve, light smoothing, and nearly straight stays exactly straight.
#pragma once

namespace sf::steer {
struct Out {
    float steer = 0.f;     // -1 left .. 1 right
    float throttle = 0.f;  // 0 .. 1
    bool brake = false;    // pulled back
};
// LX right +, LY up +, as the pad reports them (source: 0 the pad itself, 1 ViceHook's pad, 2 the game's controls)
Out stick(float lx, float ly, int source, float ms, float dt, double t);
void reset();
float rate(float ms);  // degrees per second at full steering, at this speed (m/s)
void middle(int source, float& x, float& y);
void loadMiddle();
}  // namespace sf::steer
