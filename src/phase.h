// SpeedForce - phasing: in the slowed world he vibrates and goes through closed doors; see phase.cpp.
#pragma once
#include <cstdint>

#include "common.h"

namespace sf::phase {
// Every tick. PRESS: its button went down. BUTTON: the button is held now.
void tick(const Ped& p, double t, float dt, bool press, bool button);
bool active();        // he vibrates
int walkedThrough();  // tests: how many people he has gone through in normal time
bool lets(const Entity& door, const Vector3& from, float dx, float dy);  // running at it: he may go through, at his pace
bool nearDoor();      // ... and a door he may pass is within reach
float amount();       // the same, eased, 0..1: for the picture and the sound
float inside();       // 0..1: he is in a door right now
float through();      // 1 the moment he passes a door's middle, fading within half a second
struct Leaf { Vector3 at, n, x; float w, h, half; };  // a door: its middle, the way through it, where he goes through it, its size
bool door(Leaf& d);    // the door he is in or was in last, for the light
bool isVault(uint64_t model);  // a vault's door
bool isDoor(uint64_t model, float w, float l, float h, float hinge);  // by its name; without one by its size and its hinge
void stop(const char* why);
void shut();
void ahead(float reach);
void search(float radius, bool all);
void info(float radius);  // test: "doors": what stands around him and what of it is a door
void onUnload();
}  // namespace sf::phase
