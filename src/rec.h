#pragma once
namespace sf::rec {
void start(float seconds, const char* name);
void tick(double t, float dt);
bool active();
}
