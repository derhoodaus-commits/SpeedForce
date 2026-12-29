// SpeedForce - Flash carries what the own character carries.
#pragma once
#include "common.h"

namespace sf::arms {
void note();              // before the change: what he carries and holds
void give(const Ped& to);  // after it: from now on, one weapon at a time, into the new one's hands
void tick(double t);
bool busy();
}  // namespace sf::arms
