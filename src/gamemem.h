// SpeedForce - two things the game has but offers no native for (build 1.0.2.1 only, checked before any use):
// a control's value although it is disabled, and the road route to the map's waypoint for someone on foot.
#pragma once
#include "common.h"
namespace sf::gamemem {
// The value (0..1, an axis -1..1) of one of the game's controls whatever pad, mouse or key it comes from, also while the
// control is disabled (GET_CONTROL_NORMAL reads 0 then). FALSE when it cannot be read: OUT is untouched.
bool control(uint32_t hash, float& out);

// ---- the game's own road route (the line a driver sees on the minimap and the map)
struct Route {
    bool ok = false;       // the slot could be read
    int type = 0;          // 0: no destination in this slot
    uint32_t flags = 0;
    int points = 0;        // points of the calculated line
    float length = 0;      // metres along the road that are left
    bool ready = false, visible = false;
};
// SLOT 0: the map's waypoint, 1: the mission's destination
Route route(int slot);
// point I of the calculated line, FALSE past its end
bool routePoint(int slot, int i, Vector3& out);
// The game calculates and draws a route on foot only when bit 2 of the slot's flags is clear; it sets all of them. While
// ON, that bit is kept clear for both slots (call it every tick); when ON ends it is set again.
void routeOnFoot(bool on);

// ---- the minimap's zoom (more: closer). The game multiplies it by a factor of the minimap's own; this multiplies that
// one by FACTOR (1: the game's own zoom again). Call it every tick while it is to hold.
void minimapZoom(float factor);
// the factor the game itself uses for someone in a vehicle against someone on foot, 0 when it can't be read
float minimapCarFactor();
void logMinimap();  // tests: the values behind the zoom

// ---- the room the game has for the loaded world: a fixed number of places for the search trees of its map pieces. When
// none is left the game stops itself (crash 2026-12-28 16:08:06, after 92 s at 340 km/h in the slow world).
// FALSE when it cannot be read.
bool camOffsetUsable();
bool camOffset(int cam, const Vector3& off);  // moves a script camera that hangs on somebody, without the cut the game's own call makes of it
bool worldRoom(int& used, int& all);

void restore();     // everything the game's own again (the plugin goes)
}  // namespace sf::gamemem
