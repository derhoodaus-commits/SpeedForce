// How much of the game's time our ticks get, and where a tick's own time goes.
//
// ViceHook runs the plugins inside one of the game's scripts, and that script does not run on every frame everywhere:
// in the city the player's game gave us 12 to 20 ticks a second at 35 to 45 frames a second (2026-12-20), on the airfield
// every frame. Everything that must look steady from frame to frame has to know which of the two it is.
#pragma once

namespace sf::prof {
enum Part { pInput, pSpares, pMove, pProbes, pCamera, pFx, pBones, pDraw, pCount };

void begin(double t, bool speedOn, bool standing);  // the top of a tick
void end();                                         // right before the wait
void lap(int part);                                 // the time since the last lap (or the tick's start) went into this part
struct Scope {
    int part;
    double t0;
    explicit Scope(int p);
    ~Scope();
};

float density();  // the share of the game's frames our ticks ran on, over the last half second (1 = all of them)
bool dense();     // every frame, and steadily so (with hysteresis)

// The self-test (INI [debug] self_test): standing in the speed mode with sparse ticks, parts of the tick are left out
// for two seconds each, to see which of them costs the ticks.
bool skip(int part);
bool bare();  // nothing but the wait
}  // namespace sf::prof
