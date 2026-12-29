// SpeedForce - people, cars, things and weapons made without a stutter (1.2.2): see make.cpp.
#pragma once
#include "common.h"
namespace sf::make {
// as ViceHook's spawnVehicle and so on: from a script that can wait, some frames each
bool vehicle(uint64_t key, const Vector3& pos, float heading, Vehicle* out);
bool ped(uint64_t key, const Vector3& pos, float heading, Ped* out);
bool object(uint64_t key, const Vector3& pos, Object* out);
bool weapon(const Ped& p, uint32_t key);
void warm();  // for a script in the background: looks the numbers up beforehand, a little in every frame
}
