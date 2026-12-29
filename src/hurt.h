// SpeedForce - what a bullet does to him (1.1.0): see hurt.cpp.
#pragma once
#include "common.h"

namespace sf::hurt {
void tick(double t);                      // every script tick
void shotFrom(const Vector3& at);         // the police module: somebody has just fired at him from there
float amount(float dir[3]);               // 0..1 for the red edge of the screen, and the way to where the last one came from (world)
void test(float n);                       // tests: N hits from ahead of him
int count();                               // tests: bullets that have hit him since the mod was loaded
void stand(double t, bool control);       // every script tick: he keeps his feet, and is up again at once if something throws him down all the same
void god(double t);                        // every script tick: [player] god_mode
void onUnload();
}  // namespace sf::hurt
