// SpeedForce - the picture of the game's own window (Windows.Graphics.Capture), for the vibration: see wincap.cpp.
#pragma once
#include <d3d11.h>

namespace sf::gfx::wincap {
// Opens (once) and takes the newest picture. AT: where the window's inside begins in it. False: nothing new, TEX is untouched.
bool take(ID3D11Device* dev, HWND wnd, double t, ID3D11Texture2D** tex, POINT* at);
void done();   // the picture of the last take() has been copied
void close();  // no more pictures
bool isOpen();
const char* state();
}  // namespace sf::gfx::wincap
