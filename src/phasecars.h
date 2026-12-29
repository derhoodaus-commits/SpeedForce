// SpeedForce - vibrating through the doors of a vehicle, see phasecars.cpp.
#pragma once
#include "common.h"
#include "phase.h"

namespace sf::phase {
void crossed();  // he has just gone through something: the flash of it (phase.cpp)
bool wishes(float& ux, float& uy);  // which way the stick or the keys send him
}
namespace sf::phase::cars {
void tick(const Ped& p, const Vector3& at, double t, float dt, float speed, bool leaving);
bool inside();             // he stands in one
bool busy();               // he is at a doorway of one, or goes for it
float deep(Leaf& d);       // how far he is in a doorway (0..1), and which
bool lets(const Entity& e, const Vector3& me0, float dx, float dy);
bool wayOut(const Ped& p, const Vector3& at, Vector3& to);
void stop();
int passes();
void list(float radius);  // tests: every vehicle about him and its doorways
}  // namespace sf::phase::cars
