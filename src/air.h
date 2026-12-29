// SpeedForce - what his speed does to the air: see air.cpp.
#pragma once
#include "gfx.h"
#include "storm.h"

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
struct ID3D11ShaderResourceView;

namespace sf::gfx::air {
bool init(ID3D11Device* dev, ID3D11DeviceContext* ctx);
void shutdown();
void clear();
// After vibe::draw() of the same picture: GAME is the game's own picture (vibe::picture), BODY his depth.
void draw(const Frame& f, const Options& o, const storm::Events& e, double t, float dt, int W, int H, ID3D11RenderTargetView* rtv, ID3D11ShaderResourceView* game, ID3D11ShaderResourceView* body);
int count();  // rings and puffs alive
}  // namespace sf::gfx::air
