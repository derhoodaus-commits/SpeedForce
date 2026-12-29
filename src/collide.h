// SpeedForce - what stands in the way (collide.cpp)
#pragma once
#include <vector>

#include "common.h"

namespace sf::collide {
enum Kind { Nothing, Wall, Door, Thing, Post, Plant, Car, Person };
struct Face {
    bool hit = false, haveN = false;
    bool fence = false;  // a fence's or railing's box, not one of its bars
    float dist = 0;
    Vector3 at{}, n{};
    Entity ent;
};
struct Touch {
    Entity e;
    Kind kind;
    float dist;
    Vector3 at;
};
const char* kindName(Kind k);
Kind kindOf(const Entity& e, const Vector3& at);
bool sizeOf(const Entity& e, float& l, float& w, float& h);  // of a thing (its model's box); false: no thing, a part of the map
bool doorAhead(const Vector3& a, const Vector3& u, float len, const Ped& p, const Entity& carrier);  // a door, before anything else solid
Face solid(const Vector3& a, const Vector3& u, float len, const Ped& p, const Entity& carrier, std::vector<Touch>* touched = nullptr);
void loose(const Vector3& a, const Vector3& u, float len, const Ped& p, const Entity& carrier, std::vector<Touch>& touched);
bool ground(float x, float y, float top, float bottom, float level, float rise, const Ped& p, float& gz, float* nz = nullptr);
// What of the things he runs through (leaves, posts, loose things) his body would stand in at these feet.
void inside(const Vector3& feet, const Ped& p, const Entity& carrier, std::vector<Touch>& out);
bool surfaceOver(const Vector3& at, const Ped& p, float& z);
bool underMap(const Vector3& at, const Ped& p);
void knock(const Touch& c, const Vector3& me0, float dx, float dy, float speed, double t);
int knocks(Kind k);
extern bool g_anyone;  // tests: the tests' own people are knocked over like those of the street
void tick(double t);
void unload();
void referee(double t);   // tests: counts, on its own, what must never happen (through a wall, in the air, under the map, a jump in place)
void rescued();
void count(bool reset);
void trail(const char* fmt, ...);  // tests: the last steps, written out when the referee finds something
void expectJump();        // a test's own teleport is none of these
// A hedge ahead: leaves with an even, flat top of 0.5 to 4.2 m and nothing over it, no thicker than 4 m. Only leaves count.
struct Hedge { float dist, height, thick; };
bool hedge(const Vector3& feet, float dx, float dy, float slope, float len, const Ped& p, Hedge& out);
void people(float radius);  // tests: who and which cars are near
struct Barrier { Vector3 on{}, n{}; float d = 0, top = 0; unsigned long long model = 0; const char* kind = ""; };
bool barrier(const Vector3& at, float len, Barrier& out);  // test: the nearest crash barrier or low wall
bool clearWay(const Vector3& a, const Vector3& b);         // test
void watchAgain();
bool nearestPerson(float radius, Entity& out);
void sight(const Entity& e);  // tests
void nearby(bool cars, std::vector<Entity>& out);  // the game's own list around him
void lookAround(double t, bool ahead = false);  // the slowed world: looks for people and cars itself, every tick
bool freeLine(const Vector3& a, const Vector3& b, const Entity& ignore);
// An attack throws E at V (m/s in the world's time). SPARE: a person gets his health back and gets up again.
void fling(const Entity& e, bool car, const Vector3& v, bool spare);
bool hits(const Vector3& a, const Vector3& b, const Entity& e, Vector3& at);      // where the line from A to B meets E
bool feels(const Vector3& a, const Vector3& b, const Entity& e, Vector3& at);     // the same for a person's body
Vector3 firstHit(const Vector3& a, const Vector3& b, const Ped& skip);           // the first thing on it, or B
void rails(float len);   // test: what stands around at knee to chest height
void around(float len);  // test: what the rays see from here
void profile(const Vector3& a, const Vector3& b, float step);  // test: every surface over and under the line from A to B
void pending();          // test: the wide tests' answers, every tick
}  // namespace sf::collide
