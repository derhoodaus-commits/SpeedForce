// SpeedForce - his run at speed: see gait.cpp.
#pragma once
#include "common.h"

namespace sf::gait {
void tick(const Ped& p, double t, float dt, bool aiming);  // every tick, after the movement
float weight();        // 0 the game's own run .. 1 ours
float steps();         // steps a second now
void testStride(float phase, float kmh, float brake, float air);  // tests: stands still in this moment of the run (phase below 0: off)
void onUnload();
}  // namespace sf::gait
