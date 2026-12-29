// SpeedForce - the wanted level stays what it is through a change of the figure.
#pragma once
#include "common.h"

namespace sf::wanted {
int level();          // the player's stars
void set(int stars);  // exactly so many
void keep(int stars);  // right after a change: these stars, and watched for a few seconds
void forget();        // none, and nothing on record
void release();       // (unload: the hold on them ends)
void tick(double t);
}  // namespace sf::wanted
