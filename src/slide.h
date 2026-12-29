// SpeedForce - the slide (1.2.0): while he runs, the ducking button lets him down onto one leg and he slides on with the
// speed he has. See slide.cpp.
#pragma once
#include "common.h"
#include "pose.h"

namespace sf::slide {
struct In {
    bool pressed = false;    // the button went down
    bool stop = false;       // the jump button went down
    bool brake = false;      // the brake is held
    bool brakeKey = false;   // ... and it is the very key the slide is on (tapped: a slide, held: the brake)
    bool can = false;        // he runs on the carrier, on the ground, nothing else goes on
    bool lost = false;       // something took him off his run for good (a wall, water, an attack)
    bool flies = false;      // off an edge or over a crest
    float throttle = 0;
    float speed = 0, command = 0;  // m/s: what he does, and what he was last told to do
    float brakeRate = 60;          // m/s a second of the emergency brake
};
// From the movement, once a tick. True while he slides; SPEED is then what he is to do.
bool tick(const In& in, double t, float dt, float& speed);
void stop(const char* why);
void drop(const char* why);              // at once: something else moves him now
bool on();
float weight();                          // 0..1: how far down he is
float steer();                           // how much of the steering is left
pose::Pose pose(float turn, double t);   // TURN -1..1, + to the right
// Jason's and Lucia's clothes hang on the game's own figure: how far down (m, below 0) and how far back (degrees) that one goes with him
void under(float& z, float& back);
bool moved(float z, float back);         // that is no longer so
pose::Pose onto(const pose::Pose& p, float z, float back);  // the same posture seen from a figure that went down and back like that
void place(const Vector3& feet, float dx, float dy, float speed);  // where the ground is under him and how he goes: for the sparks
bool sparks(float at[3], float v[3]);
float held();
void testUnder(float down, float back);
void hold(float w);                      // tests: stands still in this moment of it (below 0: off)
}  // namespace sf::slide
