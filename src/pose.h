// SpeedForce - his own movements: after the game has posed the figure, this puts his bones where a movement of ours wants
// them (the run, the attacks). See pose.cpp.
#pragma once
#include "common.h"

namespace sf::pose {
struct P3 { float x = 0, y = 0, z = 0; };  // the figure's own space: right, ahead, up (metres)
struct Arm {
    P3 hand;              // the wrist, from the shoulder joint (the arm is 0.52 m long)
    P3 elbow{0, -1, -1};  // where the elbow points
    float roll = 0;       // the hand about the forearm, degrees
    float bend = 0;       // the wrist, degrees (+ towards the palm)
    float curl = 0.55f;   // fingers: 0 straight .. 1 a fist
};
struct Leg {
    P3 foot;              // the ankle: right and ahead of the middle, up from where it is when he stands
    P3 knee{0, 1, 0};     // where the knee points
    float pitch = 0;      // the foot: + toes down, degrees
    float toe = 0;        // the toes bent up, degrees
};
struct Pose {
    P3 hips;                                   // moved from their place when he stands
    float hipYaw = 0, hipPitch = 0, hipRoll = 0;  // degrees: + to the left, + forward, + to the right
    float chestYaw = 0, chestPitch = 0, chestRoll = 0;  // against the hips
    float headYaw = 0, headPitch = 0;          // against straight ahead in the figure's space
    Arm arm[2];                                // left, right
    Leg leg[2];
    float flipPitch = 0, flipRoll = 0, flipYaw = 0;  // the whole figure turned about his hips at the end: + forward, + to the right, + to the left
};
Pose stand();                                  // upright, arms hanging: what the movements start from
Pose mix(const Pose& a, const Pose& b, float k);
struct Weight { float body = 0, arms = 0, legs = 0, head = 0; };  // 0 the game's own .. 1 ours

enum { Me, Other, kWho = 5 };                      // whose: the player's, or the one an attack has hold of
void set(const Pose& p, const Weight& w, int who = Me);  // from now on, until the next set() or off()
void off(int who = Me);
void jolt(float yaw, float pitch, float roll);  // a bullet hits him: his back is jerked so far (degrees) and swings back, whatever he is doing

void tick(const Ped& p, double t, float scale);             // every script tick: finds the skeleton, puts the hook in when it is wanted
void other(const Ped& p);                      // who the other one is (an invalid one: nobody)
void settle(float stay = 0, float out = 0.28f);  // the other one is the game's again: the pose stays for STAY seconds more and then fades out of him, in the world's time
bool headMoved(P3& by);                         // how far the pose has the other one's head from where the game has it
float gameHead();
bool jointOf(int who, const char* name, P3& at);  // where the pose has just put a joint (in the figure's own space)

P3 mineGap(float& turned);
P3 headGap();                                  // where his head is now, from where the game has it (his own space)
bool clothed();                                // he wears the clothes of the game (Jason, Lucia): they hang on ITS figure
bool ready();                                  // the hook is in and he has a skeleton it knows
int calls();                                   // tests: how often his skeleton was posed since the last call
bool boneScale(const Ped& p, const char* name, float* own, float* whole);  // of anybody: how large a bone is drawn
void dump(const Ped& p);                       // tests: his skeleton into the log
// For the module that takes people apart (sever.cpp): the bare skeleton of anybody
struct Raw { uintptr_t obj = 0, buf = 0; int n = 0; unsigned rig = 0, count = 0; };
bool raw(const Ped& p, Raw& s);
int boneOf(const Raw& s, const char* name);
int slotOf(const Raw& s, int bone);
int parentOf(const Raw& s, int bone);
bool figure(const Raw& s, int slot, float* twelve);   // a bone in the figure's own space: turn, place, size
bool local(const Raw& s, int slot, float* twelve);    // the same against its parent
void after(void (*fn)(uintptr_t skel));                // called on the game's threads after every pose of every skeleton
void strays(const Ped& p, const char* root, const char* joint);  // tests: bones beside this limb that do not hang on it
void twinsTick(const Ped& p);
void twins(const Ped& p, bool on);  // tests: other skeletons with as many bones as his
void garb(const Ped& p, int index);  // tests
void heads(const Ped& p);
void attempt(int how);
void loose(const Ped& p);  // tests: bones that lie away from his body or that nothing carries along
void tree(const Ped& p, const char* root);     // tests: every bone under ROOT into the log
void watch(const Ped& p);                      // tests: count how often the game poses this one
void watched();
void onUnload();
}  // namespace sf::pose
