#pragma once
#include "common.h"

namespace sf::swap {
bool available();
void recall();              // after a plugin reload: the change still under way, from the process environment
bool isFlash();
void testPark(const char* what, bool on);
void testBecome(const char* who);  // tests: the player as somebody else: lucia, jason, or a model's name
void keepHold();        // every tick while Flash: the game's saves wait
uint32_t heldSaves();   // the saves the game asked for meanwhile (ViceHook's bits: 4 the autosave, 1 and 2 story saves)             // the player's ped is the Flash model now (ours, VicePeds' or anyone's)
bool changedByUs();
Ped own();  // his own character while he is Flash, or nobody
bool isOwn(const Entity& e);  // his own character, parked under Flash         // we hold the change: the own character is parked
// A reason not to change now (said to the player), or nullptr.
const char* refusal();
bool toFlash();
bool backToOwn();
// Every frame: notices the game taking the player away from our Flash ped (a mission, a load, death) and holds the
// game's saves while the player is Flash through us (a save as a model can load the wrong lead). True when the game
// replaced the player since the last call.
bool watch();
// Phase 4: the Flash ped made ahead (hidden) while the combo is still being pressed, so the change itself is one call.
void prepare();
void dropPrepared();   // not used after all
void keepPrepared();   // every second or so: keeps the hidden ped under the player
bool prepared();
}  // namespace sf::swap
