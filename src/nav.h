#pragma once
#include "common.h"
namespace sf::nav {
// the road node nearest a place (the game's vehicle nodes); heading in degrees
bool nodeNear(const Vector3& at, Vector3& pos, float& heading);
// the water's surface at a place (waves included when WAVES), looked for around REF's height
bool waterAt(float x, float y, float ref, float& h, bool waves = true);
// tests: the heading that keeps a runner at POS going DIR (degrees) on the road
bool roadPlace(const Vector3& pos, Vector3& out, float& heading);  // the road node nearest to a place
bool roadHeading(const Vector3& pos, float dir, float speed, float& out);
// ---- the way to the map's waypoint: the game's own road route on the minimap, as in a car (gamemem::routeOnFoot), and
// the distance and the arrival, which the overlay shows.
struct Guide {
    bool active = false;  // a destination is set and not reached
    float x = 0, y = 0;   // the destination
    float dist = 0;       // metres to it, as the crow flies
    float road = 0;       // metres along the game's road route, 0 when it has none (yet)
};
void guideTick(bool on, double t, const Vector3& pos);
const Guide& guide();
void testCommand(const char* cmd, const float* a, int n);
}
