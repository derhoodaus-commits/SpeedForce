// SpeedForce - running up walls (wall.cpp). A runner on a surface: his feet, the way off the surface, the way he runs.
// This module knows the surfaces (by rays against the game's own collision, no list of houses) and the way over them;
// movement.cpp owns the carrier and puts him there.
#pragma once
#include "collide.h"
#include "common.h"

namespace sf::wall {
enum class End { None, Roof, Floor, Over, Off, Jump };  // on a roof, on the ground, over an open top, let go, jumped off
struct Stick {
    float x = 0, y = 0;  // the left stick or WASD: y > 0 forward
    bool boost = false, jump = false;
};
struct Out {
    End end = End::None;
    const char* why = "";
    Vector3 hip{}, next{};      // where his hips belong now, and one frame on
    Vector3 foot{}, n{}, d{};   // his feet, off the surface, the way he runs
    Vector3 front{}, up{};      // his body (eased)
    float v = 0, dtNext = 0.033f;
    float hop = 0;  // End::Over: so high is what he must clear behind the edge
};
bool on();
float hopZ();                   // ahead() said 3: straight up till his feet are at this height (-1e9: no need)
bool street(float& z);          // the ground this climb began on
void stands(const Vector3& feet, double t);  // there is ground under him here: on the roof he climbed, the street's height stays known
double lastT();                 // when he was last on a wall
bool flipped();                 // he came over a roof's edge: the stick's forward is down
// A wall ahead of the runner on the ground (or in the air). 0: nothing to run up; 1: one is coming, do not brake; 2: he is on it now.
int ahead(const Vector3& feet, float dx, float dy, float v, const collide::Face& f, const Ped& p, const Entity& carrier, float dt, double t, bool air, float& up);
// The roof ends ahead: is there a wall to run down? True: he is on it now.
bool over(const Vector3& feet, float dx, float dy, float v, const Ped& p, const Entity& carrier, float dt, double t);
bool overAir(const Vector3& feet, float dx, float dy, float v, const Ped& p, const Entity& carrier, float dt, double t);  // ... out of the air, just past the edge
void tick(const Stick& s, float vmax, float hag, float dt, double t, Out& o);
struct View {
    Vector3 n{}, d{};
    Vector3 p{};     // where his feet run
    float v = 0;     // metres a second
    float side = 0;  // -1 .. 1: along the wall to the right, as seen from outside
    bool flip = false;
};
void view(View& v);             // for the camera
void leave(const char* why);    // stop at once
void body(Vector3& front, Vector3& up);              // his body as it stands now
void setBody(const Vector3& front, const Vector3& up);
bool settle(const Vector3& front, const Vector3& up, float dt);  // eases the body to this; false when it is there
void euler(const Vector3& front, const Vector3& up, float yaw0, Vector3& rot);  // pitch, roll, yaw (radians) against a heading (degrees)
void block(double until);       // no new wall until then
// Jumping off the wall: is there a house across from it that he can reach? Then the heading (degrees), the pace and the way up that get him there.
bool leapTo(const Vector3& foot, const Vector3& n, const Vector3& d, float v, float& heading, float& speed, float& rise);
void needRelease();             // ... nor before the stick was let go or he stood on the ground
void grounded();
void command(const char* cmd, const float* a, int n, const char* line);  // tests
bool testStick(Stick& s);
void testTick(double t, float dt);  // the held moments for pictures (wallhold)
bool held();
}  // namespace sf::wall
