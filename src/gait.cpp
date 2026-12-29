// SpeedForce - his run at speed.
//
// The game's sprint is made for 25 km/h and can only be played faster up to a point: at 200 its legs swam. From a jog's pace on
// the run is ours (moves.cpp): the steps come from the speed, longer and quicker with it, the arms drive against the legs, the
// chest leans into it. Braking, turning and jumping have poses of their own that are blended in. Never while he aims, and with
// a weapon in his hands the arms stay the game's.
#include "gait.h"
#include "phase.h"

#include <algorithm>
#include <cmath>

#include "attack.h"
#include "movement.h"
#include "moves.h"
#include "pose.h"
#include "slide.h"

namespace sf::gait {
namespace {
constexpr uint32_t kUnarmed = 0x5595784Fu;
float g_w = 0, g_arms = 1, g_phase = 0, g_v = 0, g_acc = 0, g_turn = 0, g_air = 0, g_brake = 0, g_head = 0, g_cad = 0, g_dt = 0.03f;
bool g_ours = false, g_armed = false;
double g_look = 0, g_log = 0;
float to(float v, float want, float rate, float dt) { return v + clampf(want - v, -rate * dt, rate * dt); }
pose::Pose leap(float phase) {  // in the air: stretched out in the stride he left the ground with
    pose::Pose p = moves::run(phase < 0.5f ? 0.86f : 0.36f, 1.f, 1.f);
    p.hips.z = 0.02f, p.chestPitch += 4;
    for (int i = 0; i < 2; i++) p.leg[i].foot.z += 0.10f, p.leg[i].foot.y *= 1.15f, p.arm[i].hand.x += (i ? 0.08f : -0.08f), p.arm[i].hand.z += 0.05f;
    return p;
}
}  // namespace
float g_tPhase = -1, g_tKmh = 0, g_tBrake = 0, g_tAir = 0;
void testStride(float phase, float kmh, float brake, float air) { g_tPhase = phase, g_tKmh = kmh, g_tBrake = brake, g_tAir = air; }
float weight() { return g_w; }
float steps() { return g_w > 0.05f ? g_cad * 2.f : 0.f; }
void onUnload() {
    if (g_ours) pose::off();
    g_ours = false, g_w = 0;
}
void tick(const Ped& p, double t, float dt, bool aiming) {
    dt = clampf(dt, 0.001f, 0.1f);
    if (g_tPhase >= 0) {
        pose::Pose q = moves::run(g_tPhase, clampf((g_tKmh / 3.6f - 5.f) / 24.f, 0.f, 1.f), cfg.gaitLean);
        if (g_tBrake > 0) q = pose::mix(q, moves::brake(), g_tBrake);
        if (g_tAir > 0) q = pose::mix(q, leap(g_tPhase), g_tAir);
        pose::set(q, {1, 1, 1, 1});
        g_ours = true, g_w = 0;
        return;
    }
    if (slide::held() >= 0) {
        float z, back;
        slide::under(z, back);
        static Vector3 at{};
        static float h = 0;
        static bool have = false;
        if (z == 0) have = false;
        else {
            if (!have) at = ENTITY::GET_ENTITY_COORDS(p, FALSE), h = ENTITY::GET_ENTITY_HEADING(p), have = true;
            ENTITY::FREEZE_ENTITY_POSITION(p, TRUE);
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(at.x, at.y, at.z + z), FALSE, FALSE, FALSE, 0.f);
            ENTITY::SET_ENTITY_ROTATION(p, vec(back * kDeg, 0, h), 2, TRUE);
            PED::SET_PED_LEG_IK_MODE(p, 0);
        }
        pose::set(slide::onto(pose::mix(pose::stand(), slide::pose(0, t), slide::held()), z, back), {1, 1, 1, 1});
        g_ours = true, g_w = 0;
        return;
    }
    if (attack::busy() || !cfg.gaitOn || !p.valid()) {  // an attack has poses of its own (and switches them off after it)
        if (g_ours && !attack::busy()) pose::off();
        g_ours = false, g_w = 0;
        return;
    }
    const float v = move::speed(), kmh = v * 3.6f;
    if (t > g_look) {
        alignas(16) uint32_t w[4] = {};
        WEAPON::GET_CURRENT_PED_WEAPON(p, reinterpret_cast<Any>(w), 0, FALSE);
        g_look = t + 0.12, g_armed = w[0] != kUnarmed && w[0] != 0;
    }
    const bool on = move::active() && move::riding() && !move::freeMode() && !(aiming && g_armed) && !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) &&
                    !PED::IS_PED_RAGDOLL(p) && !ENTITY::IS_ENTITY_DEAD(p);
    // Vibrating he glides through people: bent forward as the game starts a sprint it looked like running into them (N11). So his own
    // run comes in sooner, and upright.
    const bool glides = phase::active();
    const float want = on ? clampf((kmh - (glides ? std::min(cfg.gaitFrom, 9.f) : cfg.gaitFrom)) / (glides ? 5.f : 9.f), 0.f, 1.f) : 0.f;
    g_w = to(g_w, want, aiming ? 9.f : 5.5f, dt);
    const float down = slide::weight();  // he slides
    if (on && down > g_w) g_w = down;
    g_arms = to(g_arms, g_armed && down < 0.01f ? 0.f : 1.f, 5.f, dt);
    const float acc = (v - g_v) / dt;
    g_v = v;
    g_acc += (clampf(acc, -250.f, 250.f) - g_acc) * std::min(1.f, dt * 9.f);
    const float head = move::runHeading(), turn = clampf(wrap180(head - g_head) / dt, -400.f, 400.f);  // + to the left
    g_head = head;
    g_turn += (turn - g_turn) * std::min(1.f, dt * 7.f);
    if (g_w < 0.005f) {
        if (g_ours) pose::off(), g_ours = false;
        g_phase = 0.92f, g_air = g_brake = 0;
        return;
    }
    const bool air = move::debug().air || move::debug().ballistic;
    g_air = to(g_air, air ? 1.f : 0.f, air ? 7.f : 10.f, dt);
    g_brake = to(g_brake, clampf((-g_acc - 22.f) / 45.f, 0.f, 1.f), 7.f, dt);
    // As quick as the pictures can show: from about 2.7 pictures a step on the legs seem to run backwards (like a wheel on film).
    g_dt += (dt - g_dt) * std::min(1.f, dt * 2.f);
    g_cad = std::min(moves::cadence(v) * cfg.gaitPace, 0.5f / (2.75f * std::max(g_dt, 0.004f)));
    g_phase += g_cad * dt * (1.f - 0.85f * g_air);
    g_phase -= std::floor(g_phase);
    const float k = clampf((v - 5.f) / 24.f, 0.f, 1.f);
    pose::Pose q = moves::run(g_phase, k, cfg.gaitLean * (glides ? 0.35f + 0.65f * k : 1.f + clampf(g_acc / 60.f, -0.4f, 0.7f)));
    // into the curve: the chest turns first, the inner shoulder drops, the outer arm swings wider
    const float c = clampf(-g_turn / 130.f, -1.f, 1.f);  // + to the right
    q.hipRoll += 5.f * c, q.chestRoll += 6.f * c, q.chestYaw -= 9.f * c, q.headYaw -= 8.f * c;
    if (g_brake > 0.01f) q = pose::mix(q, moves::brake(), moves::smooth(g_brake) * clampf(v / 6.f, 0.f, 1.f));
    if (g_air > 0.01f) q = pose::mix(q, leap(g_phase), moves::smooth(g_air) * 0.85f);
    if (down > 0.001f) q = pose::mix(q, slide::pose(c, t), moves::smooth(down));
    const float w = moves::smooth(g_w);
    {
        float z, back;
        move::sunk(z, back);
        q = slide::onto(q, z, back);
    }
    pose::set(q, {w, w * g_arms, w, w});
    g_ours = true;
    if (cfg.test && t > g_log) g_log = t + 1.0, log("gait: %.0f km/h, %.1f steps/s, weight %.2f, arms %.2f, turn %.0f, brake %.2f, air %.2f", kmh, g_cad * 2.f, g_w, g_arms, g_turn, g_brake, g_air);
}
}  // namespace sf::gait
