// A test interface (INI [test] enabled = 1, off by default): a text file of commands next to the plugin
// (SpeedForce\cmd.txt), read while the game runs, so a build can be driven and measured without anyone at the keys.
// Lines run one after the other:
//   tp X Y Z [HEADING]      move the player (Z 0: onto the ground there); heading in degrees
//   on | off | toggle       the speed mode (with the character change, as the combo does it)
//   level N                 1..3
//   run SECS [THROTTLE] [STEER] [HEADING]   hold the throttle (and steering -1..1); HEADING fixes the direction
//   brake SECS [hard]       S / the brake key
//   jump                    one jump
//   wait SECS
//   pos | scan | ini | reload | note TEXT
#pragma once
#include "common.h"
#include "movement.h"

namespace sf::test {
Ped firstDummy();                    // the first of "dummy"'s people (hw d:...)
bool recent();                       // a command ran within the last two minutes (tests run with the game in the background too)
void tick(double t);                 // every tick: reads the command file, runs what is due
void padInto(VhPad& pad);             // while a test plays the pad (ds): what ViceHook would say of it
bool stick(float& lx, float& ly);    // true while a test holds the left stick: its raw values
void dsTick(double t);  // "ds": the made-up DualShock 4
WORD padHeld();                      // the controller buttons a test holds just now ("pad MASK SECONDS [TIMES] [GAP]")
bool input(move::Input& in);         // true while a command drives the input (IN is overwritten then)
void triggers(float& l2, float& r2);  // the triggers a test holds ("trig L R S")
void rightStick(float& x, float& y, bool& have);  // a flick of the right stick a test makes ("rstick X Y S")
}  // namespace sf::test
namespace sf::app {
void logGameState(const char* why);  // main.cpp: one line on what the game is doing
void toggleSpeedForce(bool atOnce = false);             // main.cpp: what the combo does
void setLevel(int level);            // main.cpp: a level change with its display
}  // namespace sf::app
