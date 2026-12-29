// SpeedForce - the player's own clock in the slow world (build 1.0.2.1 only); see pclock.cpp.
#pragma once
#include "common.h"

namespace sf::pclock {
// FACTOR: how much faster the player's time runs than the world's (1 / the world's speed); 1: as the game has it.
void set(float factor);
int faults(unsigned* where);        // guarded faults in the switches since the last call, and in which of them
void letGo();                       // any thread: he goes with the world's clock again from the next frame on
bool apart();                        // the slow world is over, his clock is still ahead (nothing has jumped)
void merge();                        // now the world's clock may jump ahead to his
void join();                         // one clock at once, before something everybody has to notice anew (waits a frame or two: script thread only)
float factor();
bool available();
bool possible();                     // on this build of the game, and nothing went wrong with it yet
bool testing();                      // a test set the clock itself ("clock ...")
void prepare();                      // puts the hooks in now (a tenth of a second), so that the first use doesn't stutter
void tick(const Ped& p, double t);  // follows the player's object, puts the hooks in when they are first needed
void lab(const char* line);         // test: labclock ...
void probeStart(const char* line);  // test: clockprobe ...
bool probing();
void asHim(bool on);                 // test: what this thread does until asHim(false) counts as his own doing
double ahead();                      // how far his clock is ahead of the world's, ms
int gone(int* saved);  // targets that had vanished and were taken out of somebody's list since the last call; saved: so many were about to be read (a crash)
bool onHisClock();                   // the thread that asks is on his clock
void bodyInfo();                     // test: bodystep
void debugCalls(int n);              // test: dbg N: the next N calls that hand him a step
void spyStart(const char* line);     // test: spy PLACE LEN BYTES [calls]; spy: off
void probeTick(double t);
void argWatch(bool on);              // test: "args 1/0": which systems get the clock's step or time in their job's data
void worldStart();                   // test: "world": how fast everything around really moves
void worldEnd(double secs);
uint32_t systemNow();                // test: the system this thread is working for (0: none)
uintptr_t siteOf(uintptr_t rip);       // test: the tracer asks which place of the game a switch stands for
void takeOut();
void onUnload();
}  // namespace sf::pclock
// tests (hwwatch.cpp): who writes to a place in memory
namespace sf::starter {  // starter.cpp: the unattended start of the game (tests only)
void begin();
}  // namespace sf::starter
namespace sf::hwwatch {
void beat();  // every tick: the guard writes down where the game's threads are when it stands still
void command(const char* line);
void onUnload();
}
