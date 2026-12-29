// SpeedForce - the streaks behind the runner (user, 2026-12-20: "as in the pictures": a bundle of many fine, long,
// glowing strands that stream from the whole body down to the road and fan out toward the camera).
//
// Drawn with Direct3D straight onto the overlay's picture: each strand is a ribbon of triangles with a soft profile
// from a pixel shader (a wide halo and a thin hot core), so it has no hard edge and no joints. The lines the overlay
// drew before were single thick strokes from five bones and looked like blocks.
#pragma once
#include "gfx.h"

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;

namespace sf::gfx::streaks {

// where the body's anchors were over the last second or so
constexpr int kHist = 128;
struct History {
    float p[kHist][kBones][3];
    double t[kHist];
    float wn[kHist][3], ws[kHist];  // a wall he ran on then: off it, and where it is (0 0 0: the ground)
    int head = 0, n = 0;  // a ring: the newest is at head - 1
    void clear() { head = n = 0; }
    void push(const Frame& f);
};

bool init(ID3D11Device* dev, ID3D11DeviceContext* ctx);
void shutdown();
// onto the render target that is bound now, W x H pixels, premultiplied; I is the level's strength, 0..1
void draw(const Frame& f, const Options& o, const History& h, float I, int W, int H, ID3D11ShaderResourceView* body);
int lastVerts();

}  // namespace sf::gfx::streaks
