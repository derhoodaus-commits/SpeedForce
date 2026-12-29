// SpeedForce - the lightning fist: a second kind of bare hands, chosen in the weapon wheel, and the
// target it looks for. See fist.cpp.
#pragma once
#include "common.h"

namespace sf::fist {
struct Input {
    bool dpadRight = false;      // pressed since the last tick
    bool mouseRight = false;
    bool wheelHeld = false;      // the wheel's own button is down: L1/LB on the pad itself, or its key (Tab)
    float rx = 0, ry = 0;        // the right stick, right and up +
    bool pad = false;            // the stick can be read
};
struct Target {
    Entity e;
    bool car = false;
    Vector3 at{};                // the middle of it (a person's chest)
    float dist = 0;
};
void tick(const Input& in, double t, float dt);
void trigger(double t);          // L2 or R2 is pulled (or a mouse button is down)
bool selected();                 // chosen in the wheel
bool active();                   // chosen, he is Flash, his hands are empty, nothing else going on
void select(bool on, const char* why);
bool target(Target& out);        // what it is locked on now
bool wheelOpen();                // the weapon wheel is held open
bool wheelOnFist();              // ... and the bare hands are what it points at
float glow();                    // 1 the moment it is switched, fading
// what an attack without a target would hit: straight ahead within LEN metres, the nearest person or car
bool ahead(const Vector3& from, float heading, float len, Target& out);
void candidates();                // tests
bool nearest(float radius, bool armed, Target& out);
uint32_t armOf(const Entity& e);
bool down(const Entity& e);        // on the ground, stumbling or in the air from a blow
bool downAhead(const Vector3& from, float heading, float len, Target& out);  // the nearest of those on his way
bool same(const Target& t);      // still the one, still there
void hold(bool on);              // an attack runs: keep the target, look for no other
void onUnload();
}  // namespace sf::fist
