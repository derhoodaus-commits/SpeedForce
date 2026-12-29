// SpeedForce - the d-pad of a PlayStation pad (DualShock 4, DualSense), read from the pad itself over HID, read only.
// A thread of its own; the script tick only takes the presses counted since it last asked.
#pragma once

namespace sf::hidpad {
enum { Up, Right, Down, Left };
void start();
void stop();
void feed(const unsigned char* report, int n);  // tests: a DualShock 4's USB report, taken in like one of the pad's own
bool connected();
int take(int dir);        // presses of that direction since the last call
int reports();            // input reports read so far (tests)
int hat();                // the d-pad now: 0 up, clockwise in eighths, 8 released (tests)
const char* name();
// The sticks, triggers and buttons as the pad itself reports them (0.10.2): LX right +, LY up +, both -1..1; the triggers
// 0..1. False when no pad is read or its last report is older than a quarter second.
enum { Square = 1, Cross = 2, Circle = 4, Triangle = 8, L1 = 16, R1 = 32, L3 = 64, R3 = 128, Share = 256, Options = 512 };
bool state(float& lx, float& ly, float& l2, float& r2, unsigned& buttons);
unsigned xinput();        // the buttons and the d-pad now, in XInput's bits
unsigned takeWent();      // the same: what went down since the last call, also when it is up again already
bool right(float& x, float& y);  // the right stick, right + and up +
}  // namespace sf::hidpad
