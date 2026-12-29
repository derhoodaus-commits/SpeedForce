#pragma once
#include "common.h"

namespace sf::move {
struct Input {
    float throttle = 0;     // 0..1: W, or the left stick pushed any way but back
    float steer = 0;        // -1 left .. +1 right: A/D ramped, plus the left stick's x
    bool brakeSoft = false; // S, or the left stick pulled back
    bool brakeHard = false; // the brake key (LCtrl) or LT
    bool jump = false;      // the game's jump control this frame
    float look = -1;        // |camera turn input| this frame (mouse / right stick); -1 = the game doesn't say
    bool sprint = false;    // the sprint control or Shift (only the speedster's walking pace asks)
    bool viaGame = false;   // stick and throttle were read from the game's own move controls (a control we disable reads 0 on the next tick)
    float fire = 0;         // the trigger for the mod's own shots in the slow motion: the left mouse button, R2 / RT (0..1)
    bool fireSeen = false;  // the trigger can be read at all; if not, the game's own trigger must stay with the game
    float lx = 0, ly = 0;   // the left stick or WASD as it is (on a wall)
    bool wallJump = false, wallBoost = false;  // X / Space, R2 / Shift (on a wall)
    bool slide = false, slideStop = false, slideIsBrake = false;  // the slide button went down, the jump button did; slide and brake share a key
    bool aim = false;       // LT / L2 or the right mouse button, read although the run keeps it from the game
};

struct Debug {
    float kmh = 0, cmdKmh = 0, force = 0, integ = 0;
    float runHeading = 0, wantHeading = 0, camHeading = 0, pedHeading = 0;
    float steer = 0, throttle = 0, grip = 0;
    bool air = false, pushing = false, snapping = false;
    float feet = 0;            // metres of air under the feet (height above ground minus the standing height)
    float obstDist = -1;       // nearest obstacle ahead, -1 none
    char obstKind = '-';       // W wall, V vehicle, S sliding along, '-' none
    char anim = '-';           // S sprint, R run, W walk, '-' none
    int ticks = 0, frames = 0; // last second: our ticks against the game's frames
    float realKmh = 0;         // distance between our ticks over the time between them
    float fps = 0;
    int legBoost = 0;
    float steps = 0.f;      // footsteps per second, measured from the feet
    float camK = 0.f, camFov = 0.f;  // the speed camera
    float slope = 0.f, height = 0.f; // the ground ahead (rise per metre), the carrier's origin above the ground
    bool ballistic = false, dropAhead = false;
    float leanP = 0.f, leanR = 0.f;  // degrees
    float leanSeen = 0.f, rollSeen = 0.f;  // measured from the head bone
};

bool active();
bool highUp();        // on a wall, or in the air with nothing near under him
void comeDown(bool on);  // he lets go of the wall and takes no new one (the speed mode is to go off once he is down)
// Levels (INI [levels]): 1..3, each with its own speed limit and effect strength. The limit eases to a new level.
int level();                   // 0 is the everyday mode
void setLevel(int level);      // 0..3
float limitOf(int level);      // km/h
void setBoost(int mode);       // the R2 boost: 0 off, 1 the game walks him, 2 he runs
int boost();
bool armed();                  // a gun in his hand
void setTestHeading(bool have, float heading);  // tests: a fixed run direction instead of the camera's
void testShotAt(const Vector3& aim, double t);
void testHitch(float at, int ms);  // tests: one frame of MS as soon as a wall is closer than AT metres (0: without a wall)
void testLaunch(float v);      // tests: at this pace (m/s) from now on, without a run-up
void setTestSim(bool on);      // tests: a simulated run is on (the stick is pushed for the game too)
void letGo(const char* why);      // no control for a while (dead, a fade, a scene): off the carrier, and nothing remembered to bring him back to
void haltForTeleport();        // off the carrier, standing
void prepare();                // the carrier made ahead of a start
void dropPrepared();
void keepPrepared();            // keeps the spare carrier under the player
bool prepared();
void carry(float heading, float speed);  // right after start(): keep running this way at this speed (Phase 4)
float heading();               // the run direction
float limit();                 // the speed limit right now, m/s (eased)
float intensity();             // the level's effect strength right now, 0..1 (eased)
void start();                                  // speed mode on (the player's ped as it is now)
void stop(const char* why);                    // off: ragdoll, proofs and move rate back as they were
void tick(const Input& in, double t, float dt);// every frame while active
void onUnload();                               // a plugin reload: put the ped back without waiting
const Debug& debug();
bool carrierMode();         // at speed Flash rides an invisible object (smooth), else the ped is pushed
void setCarrierMode(bool on);
void testCarrier(const char* what);
void testWaves(bool on);  // records the waves he runs over (waves.csv)
bool riding();
void shots(const Input& in, double t, bool slowWorld);  // the mod's own shots in the slow motion; every tick of the speed mode
uint32_t testShot(double t, bool owned = true);
void setCamDebug(float k, float fov);
Vector3 bodyAt(const Entity& e);        // where E is; himself in a slide: where he would stand
void sunk(float& z, float& back);       // in a slide: how far down (m, below 0) and leaning back (degrees) the figure itself is
Entity carrier();                // the invisible object he rides at speed (not valid: none)
Vector3 carrierPush();           // the speed the carrier was given last (m/s of the game, larger than his while the world is slowed)
bool carrierPos(Vector3& out);  // true while riding
// where the carrier is in this tick and where the last tick left it; false when not riding or without a last tick
bool carrierMoved(Vector3& now, Vector3& before);
// where this very tick put it by hand (the slowed world), and from where; false when it did not
bool carrierSet(Vector3& now, Vector3& before);
bool onWater();     // running on water
float waterSink();  // 0 on the surface .. 1 sunk in
float waterZ();     // the surface under him
float speed();  // m/s over the ground, the carrier's while riding
float runHeading();  // the way he runs, degrees
// The speedster (0.9.0). The world's time scale as the game has it now: every speed of ours stays real time, so the
// velocities given to the game are divided by it. With HUMAN the limits are a walker's (walk, jog, sprint), not the levels'.
void setWorld(float timeScale, bool human, bool free = false);
float worldScale();
float roomFull();        // 0..1: how full it is
void roomTick(double t);  // the room the game has for the loaded world (every tick): near its end he runs slower
// FREE (0.10.0): the standing speedster with the player's own time: no carrier, no blocked controls; the game moves
// him, and this only watches, logs and keeps jumps and falls in real time.
bool freeMode();
// The slow world with the player's own clock (0.12.0): the game has him wholly, nothing here touches him. Coming from a
// run on the carrier he is braked to a sprint first.
void setHandsOff(bool on);
void stayUp(const Ped& p, bool on);  // nothing knocks him down any more, or the game may again
bool handsOff();
}  // namespace sf::move
namespace sf::warp {  // timewarp.cpp: the player's motion trees get their own time step
void set(float factor);            // 1 = the world's; every tick
void tick(const Ped& p, double t); // keeps the player's trees current; installs at the first factor other than 1
bool usable();                     // not switched off and not failed
bool available();                  // in place
float factor();
int trees();
float hitsPerSecond();             // updates of the player's trees
float callsPerSecond();            // updates of all trees
void onUnload();
void logRing(const char* note);    // tests
void logComponents(const Ped& p);
int hisTrees(uintptr_t* out);    // tests: his motion trees, at most 8 (script thread only)
bool isHisTree(uintptr_t tree);  // tests: is this one of the player's motion trees?
uintptr_t pedPointer(const Ped& p);  // the game's own object of a ped (0: not on this build)
uintptr_t entityPointer(const Ped& p);  // the same for a car or an object
}  // namespace sf::warp
namespace sf::lab {  // animlab.cpp: tests only
bool pressed(uint32_t hash);       // a test holds this control of the game
bool walking();  // tests: labgo / labwalk moves him now
void walkTo(double until, float heading, float stick);
float walkHeading();  // ... and that way
float warpOverride();              // > 0: a test's factor for the player's trees
void command(const char* cmd, const float* args, int n, const char* line);
void tick(double t);
void onUnload();
bool active();
}  // namespace sf::lab
namespace sf::ammo {
void tick(bool wanted, uint32_t weapon = 0);  // starts looking for the game's weapon records when wanted, goes on looking
int state();             // 0 not looked yet, 1 searching, 2 found, 3 not found, 4 not on this game build
bool have(uint32_t weapon, int& mag, int& total, int& size);
bool spend(uint32_t weapon, int n);
bool fillMag(uint32_t weapon);
void reset();
}  // namespace sf::ammo
namespace sf::speedster {
enum { Off, Run, Stand };
void tap(double t);                 // one press of its button or key
void untap();                       // that press was meant for something else (the knife on the same button)
void tick(double t, float dt, bool allowed);  // every script tick; ALLOWED: Flash, in control, on foot
int mode();
float scale();                      // the world's time scale as set now (1 = normal)
bool byClock();                     // the slow world with the player's own clock (while off: whether it would be)
float animFactor();                 // what the player's animation step is multiplied by now (1 = the world's)
void stop(const char* why);
void oneClock();                    // before the figure changes: his clock and the world's are one again at once
void onUnload();
}  // namespace sf::speedster
namespace sf::cam {
void tick(bool on, float hs, float dt);
void onUnload();
bool rendering();  // the speed camera is on screen
void photo(float ang, float dist, float height, float fov, float ahead = 0, float up = 0);  // tests: a fixed camera ANG degrees round from his front (180 behind); DIST 0 = off
void trial(int bits);
void photoAt(float x, float y, float z, float ang, float dist, float height, float fov);  // tests: round a place
void unwind(bool heLooks);  // turns the game's camera after a wall (see camera.cpp)
float wallTurn();  // how far the player has turned the view beside the way up the wall, degrees
bool easingOut();  // the game is blending from the speed camera back to its own
const char* cycle();   // Ctrl+F9: on without blur / on with blur / off; the new state's name
void resetOverride();  // an INI reload: as the INI says again
}
namespace sf::research {
void tick(const Ped& p, double t, float hs, bool riding);
void reset();
}
namespace sf::tracer {  // tracer.cpp: which code reads or writes a place in memory (tests only)
int chainFrom(uintptr_t rip, uintptr_t rsp, uintptr_t* out, int n);  // tests: the callers of a place
void command(const char* cmd, const char* line);
void tick(double t);
bool busy();
void onUnload();
}  // namespace sf::tracer
