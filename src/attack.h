// SpeedForce - the four attacks of the lightning fist. See attack.cpp.
#pragma once
#include "common.h"
#include "gfx.h"

namespace sf::attack {
enum Kind { Punch, Vibe, Combo, Bolt, Knife, kKinds };
const char* name(Kind k);
bool start(Kind k, double t);            // false: not now
bool busy();
void tick(double t, float dt, bool hold);  // every tick while busy, and for whoever still flies. HOLD: the triggers are still held (the throw charges on)
void stop(const char* why);
float speed();                           // his pace during the run-up, m/s
void frame(gfx::Frame& f);
void arms(gfx::Frame& f);  // after the bones are in it               // what the overlay shows of it
void lights(const gfx::Frame& f, double t);  // every tick: what it lights up around it
bool holding();  // tests: it stands still just now
void testLean(bool on);   // tests: the game's own figure leans with him (hair, shirt)
void testLoose(bool on, bool mine = false);  // tests: list the loose bones of whoever is hit at the held moment
void testHold(const float* at, int n, float secs);
void onUnload();
void waist(bool on, float lean);
void drop(float v);
void testUnder(float lean);  // -1 off
void testKnife(int off);
Vector3 seen(const char* name, const Vector3& game);  // where a bone of his own is really seen while an attack leans his figure
void testLow(bool on);
void testWound(const float* a, int n);
void testGrip(const float* a, int n);
void testBlood(const Entity& e, const char* fx, float size, float tilt);  // tests
}  // namespace sf::attack
