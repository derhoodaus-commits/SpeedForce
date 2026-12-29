// SpeedForce - the lightning on the body (0.12.0).
//
// The player, 2026-12-22: "The lightning does not look good, seems transparent and shines through the body."
// The overlay knows nothing of the game's depth, so the body is rebuilt here from its bones (tubes of an elliptic cross
// section), drawn into a depth picture of our own, and every pixel of a bolt is tested against it. The bolts run over the
// surface of the same tubes, leap off it, or jump to another limb or the ground. They are drawn as distance fields with a
// MAX blend (no beads at the kinks), then blurred for a real glow, and laid over the game with an opaque, almost white core.
#pragma once
#include <vector>

#include "gfx.h"

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
struct ID3D11ShaderResourceView;

namespace sf::gfx::bolts {

struct Born {  // a bolt that was made in this picture, for its light and its sound in the game
    int bone = 0;
    float off[3] = {};  // metres from that bone, in the world's axes
    int col = 0;        // 0 orange, 2 blue
    float size = 0.3f;  // 0.3 a small one .. 1 one that leaps off
    bool zap = false;
};

bool init(ID3D11Device* dev, ID3D11DeviceContext* ctx);
void shutdown();
bool ready();
void clear();
// first in every picture: where his body is and how far away, for all that is drawn behind it
void body(const Frame& f, const Options& o, int W, int H);
ID3D11ShaderResourceView* bodyDepth();
void draw(const Frame& f, const Options& o, double t, float dt, float I, int burstSeq, float burstK, int W, int H, ID3D11RenderTargetView* rtv, std::vector<Born>& born);
int count();

// ---- lightning away from his skin (storm.cpp: the throw, the blows, the mark on a target). It is drawn by the very same
// renderer in the same picture: the same kinks, core and glow. Put in before draw(), for that one picture.
struct Pt {
    float x = 0, y = 0, z = 0;
    float w = 1, in = 1;  // its width (1 is that of a bolt on the body) and its brightness there
};
void strand(const Pt* p, int n, bool blue = false, float maxPx = 3.4f, float glow = 1.f);
void blob(float x, float y, float z, float radius, float k, float hot = 0, bool blue = false);  // soft light in the air; HOT: its middle is white
float random();
void kink(float (*v)[3], int n, int axis, float amp);  // N = 2^k + 1 points, displaced as the bolts on the body are; both ends stay

}  // namespace sf::gfx::bolts
