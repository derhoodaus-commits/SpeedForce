// SpeedForce - sounds of the game's own, started in the running game (1.2.0): the knife. See gamesound.cpp.
#pragma once
#include "common.h"

namespace sf::gamesound {
void knifeStab(const Vector3& at, bool first, bool last);  // at every stab; keeps the sounds apart by itself
void knifeOut(const Vector3& at);
void knifeDraw(const Vector3& at);
void knifeAway(const Vector3& at);
void lab(const char* what, const float* a, int n, const char* line);  // tests: which sounds the game starts, and starting one of them
void tick(double t);
void onUnload();
}  // namespace sf::gamesound
