// SpeedForce - the lightning of the attacks: see storm.cpp.
#pragma once
#include "gfx.h"

namespace sf::gfx::storm {
// what the game's side has set off; AT is when, in now() seconds
struct Thrown { double at = -100; float a[3] = {}, b[3] = {}, k = 1, speed = 140, groundA = 0, groundB = 0; };
struct Struck { double at = -100; int kind = 0; float p[3] = {}, d[3] = {}, k = 1, ground = 0, bolts = 1; };  // BOLTS: how much of it is lightning
constexpr int kThrown = 3, kStruck = 24;
struct Events {
    Thrown thrown[kThrown];
    Struck struck[kStruck];
    int thrownN = 0, struckN = 0;
};
// Before bolts::draw() of the same picture: puts its lightning in there.
void draw(const Frame& f, const Options& o, const Events& e, double t, float dt);
void clear();
int count();
double youngest(const Events& e, double t);  // how long ago the last one was set off (tests: how far back a single picture has to begin)
double latest(const Events& e);  // when the last blow landed
}  // namespace sf::gfx::storm
