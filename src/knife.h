// SpeedForce - the hunting knife of the knife attack: an object of its own in his right hand, there only while he uses it.
#pragma once
#include "common.h"

namespace sf::knife {
void helperMain();         // a script of its own: makes the object ahead of time (that takes the game a few frames)
void tick(double t);       // keeps it on his hand
void show(bool on);
bool shown();
bool ready();
bool blade(Vector3& hilt, Vector3& tip);  // where it is in the last picture
void grip(const float* a, int n);         // tests: how it lies in the hand
Object object();
void onUnload();
}  // namespace sf::knife
