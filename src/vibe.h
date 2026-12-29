// SpeedForce - the picture of the vibration (phasing): see vibe.cpp.
#pragma once
#include <d3d11.h>

#include "gfx.h"

namespace sf::gfx::vibe {
bool init(ID3D11Device* dev, ID3D11DeviceContext* ctx);
void shutdown();
// Before the other effects of the picture. BODY: his depth (bolts::bodyDepth). WND: the game's window, whose picture is taken.
// MORE: others need the game's picture too (air.cpp)
void draw(const Frame& f, const Options& o, double t, float dt, int W, int H, ID3D11RenderTargetView* rtv, ID3D11ShaderResourceView* body, HWND wnd, bool more = false);
ID3D11ShaderResourceView* picture();  // the game's own picture as of the last draw(), or null
#ifndef SF_PREVIEW
void warm(HWND wnd, double t, int W, int H);  // tests: waits for the game's first picture
#endif
#ifndef SF_PREVIEW
void keep(const Frame& f, double t, int W, int H, HWND wnd);  // tests: the overlay is hidden, the ghosts' pictures are kept all the same
#endif
void idle();              // not vibrating: lets the screen's picture go
const char* state();
#ifdef SF_PREVIEW
void figure(const Frame& f, int W, int H, ID3D11RenderTargetView* rtv, ID3D11ShaderResourceView* body);  // a shaded figure in the game's place
void grab(ID3D11Texture2D* from, int W, int H);                                                          // and the "game's picture"
#endif
}  // namespace sf::gfx::vibe
