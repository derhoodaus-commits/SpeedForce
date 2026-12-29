// SpeedForce - the game's own way to take a person apart: see gore.cpp.
#pragma once
#include "common.h"

namespace sf::gore {
// The 24 places the game can cut a body at: 0-2 head, then three for each limb from the end inwards (3-5, 6-8, 9-11, 12-14).
uint32_t can(const Ped& e, uint32_t hash = 0xE4DF46D5);                  // which of them this person's model has
bool cut(const Ped& e, uint64_t places, uint32_t hash = 0xE4DF46D5, int mode = 0);  // the game cuts there, as after its own shotgun hits
uint64_t limbs(const Ped& e);  // for each limb the highest cut the game allows on this person (a long skirt or armour forbids some)
bool usable();
void dump();  // tests
}  // namespace sf::gore
