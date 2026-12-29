// The effects seen in the game (Phase 5): what the own overlay draws (gfx), the lights and sparks made with the game's
// own means, the camera jolt, and the events that set them off.
#pragma once
#include "gfx.h"

namespace sf::fx {
void init();                    // once, after the INI is read: starts the overlay
void applyConfig();             // after the INI was read again
void tick(double t, float charge);
const gfx::Frame& lastFrame();  // what the last tick gave the overlay (tests)  // every script tick; CHARGE 0..1 while a change from standing charges up
void onTransform(bool on);      // the change: flash, discharge, light, jolt
void onLevel(int level);        // a level change: pulse, banner
void onCombo(int count, int of);
void check();                   // tests: logs our projection against the game's own
void onUnload();
void syncLog(int ticks);         // tests: writes down where carrier, body and camera are, tick by tick
bool overlay();                 // the own overlay is up (otherwise the simple display is used)
}  // namespace sf::fx
