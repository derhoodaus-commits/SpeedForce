// SpeedForce - running on water like a low-flying jet: walls of spray to both sides, a tall fountain
// behind, a wide V of bow waves, fine mist, drops, and a track of foam that stays for a few seconds. Drawn with
// Direct3D in real perspective on the overlay; his body (bolts.cpp keeps its depth) hides what is behind it.
#pragma once
#include "gfx.h"

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
struct ID3D11ShaderResourceView;

namespace sf::gfx::water {

bool init(ID3D11Device* dev, ID3D11DeviceContext* ctx);
void shutdown();
void clear();
bool alive();  // there is still something on the water
void draw(const Frame& f, const Options& o, float dt, int W, int H, ID3D11RenderTargetView* rtv, ID3D11ShaderResourceView* body);
int lastVerts();
const char* state();  // for the test pictures: what is drawn and why not

}  // namespace sf::gfx::water
