// SpeedForce - the police take him for what he is as Flash too (1.0.0). See police.cpp.
#pragma once
#include "common.h"

#include <vector>

namespace sf::police {
void tick(double t);
bool after(int stars);  // with so many stars: do the orders of the mod hold for the police now?
void backupMain();  // a script of its own: the reinforcements
void crime(const Entity& victim, int weight);  // 1 hurt, 3 killed: whoever sees it calls
void pretend(int stars);  // tests: the mod takes him to have that many stars (0: as many as he has)
void pardon();  // nothing on his account any more
uint64_t keyOf(const char* model);  // the game's 64-bit key of a model's name
void onUnload();
void people(std::vector<Entity>& out, float radius);  // everybody around him, not only the game's 16 nearest
bool isCop(const Entity& e);
void watch(float sec, float radius, bool refill);  // for tests: what the police near him are about, once a second
}  // namespace sf::police
