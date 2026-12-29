// SpeedForce - the colour of the lightning: see tone.h
#include "tone.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

namespace sf::tone {
namespace {
struct Stops {
    float s[3][3];    // what red, orange and yellow become
    float accent[3];  // the few bolts of another colour (bolts blue_share)
};
constexpr Stops kStops[kBlack] = {
    {{{1.f, 0.f, 0.f}, {1.f, 0.5f, 0.f}, {1.f, 1.f, 0.f}}, {0.30f, 0.58f, 1.f}},
    {{{0.72f, 0.f, 0.02f}, {1.f, 0.05f, 0.05f}, {1.f, 0.42f, 0.30f}}, {1.f, 0.62f, 0.55f}},
    {{{1.f, 0.55f, 0.f}, {1.f, 0.82f, 0.05f}, {1.f, 0.97f, 0.35f}}, {1.f, 0.95f, 0.70f}},
    {{{0.05f, 0.14f, 1.f}, {0.10f, 0.45f, 1.f}, {0.40f, 0.86f, 1.f}}, {0.72f, 0.92f, 1.f}},
    {{{0.42f, 0.02f, 1.f}, {0.68f, 0.18f, 1.f}, {0.92f, 0.56f, 1.f}}, {0.85f, 0.72f, 1.f}},
    {{{0.f, 0.62f, 0.10f}, {0.10f, 1.f, 0.22f}, {0.62f, 1.f, 0.42f}}, {0.76f, 1.f, 0.72f}},
    {{{0.60f, 0.66f, 0.76f}, {0.86f, 0.90f, 0.97f}, {1.f, 1.f, 1.f}}, {0.74f, 0.86f, 1.f}},
};
struct Now {
    Stops st;
    float v, d;  // how bright, how much it covers
    bool plain;  // orange: nothing to do
};
std::mutex g_mx;
Now g_now[kParts] = {{kStops[0], 1.f, 0.f, true}, {kStops[0], 1.f, 0.f, true}};
std::atomic<int> g_version{1};

Microsoft::WRL::ComPtr<ID3D11Buffer> g_cb;
int g_cbVersion = 0;
}  // namespace

void hsv(float h, float s, float v, float out[3]) {
    h = std::fmod(std::fmod(h, 360.f) + 360.f, 360.f) / 60.f;
    const float c = v * s, x = c * (1.f - std::fabs(std::fmod(h, 2.f) - 1.f)), m = v - c;
    const float t[6][3] = {{c, x, 0}, {x, c, 0}, {0, c, x}, {0, x, c}, {x, 0, c}, {c, 0, x}};
    const int i = std::min(5, static_cast<int>(h));
    for (int k = 0; k < 3; k++) out[k] = t[i][k] + m;
}
void toHsv(uint32_t rgb, float& h, float& s, float& v) {
    const float r = ((rgb >> 16) & 255) / 255.f, g = ((rgb >> 8) & 255) / 255.f, b = (rgb & 255) / 255.f;
    const float hi = std::max(r, std::max(g, b)), lo = std::min(r, std::min(g, b)), c = hi - lo;
    v = hi, s = hi > 0 ? c / hi : 0;
    if (c < 1e-5f) return void(h = 0);
    h = hi == r ? 60.f * std::fmod((g - b) / c + 6.f, 6.f) : hi == g ? 60.f * ((b - r) / c + 2.f) : 60.f * ((r - g) / c + 4.f);
}
uint32_t fromHsv(float h, float s, float v) {
    float c[3];
    hsv(h, std::min(1.f, std::max(0.f, s)), std::min(1.f, std::max(0.f, v)), c);
    uint32_t o = 0;
    for (float x : c) o = o << 8 | static_cast<uint32_t>(std::lround(std::min(1.f, std::max(0.f, x)) * 255.f));
    return o;
}
void shades(uint32_t rgb, float out[3][3]) {
    float h, s, v;
    toHsv(rgb, h, s, v);
    hsv(h - 14.f, s, 0.86f, out[0]);
    hsv(h, s * 0.94f, 1.f, out[1]);
    hsv(h + 14.f, s * 0.62f, 1.f, out[2]);
}
uint32_t shown(int which, uint32_t rgb) {
    if (which == kBlack) return 0;
    if (which >= kCustom || which < 0) return rgb;
    uint32_t o = 0;
    for (float x : kStops[which].s[1]) o = o << 8 | static_cast<uint32_t>(std::lround(x * 255.f));
    return o;
}
void set(Part p, int which, uint32_t rgb) {
    Now n{};
    which = std::min(static_cast<int>(kCount) - 1, std::max(0, which));
    n.v = 1.f, n.plain = which == kOrange;
    if (which == kBlack) rgb = 0;  // (a dark colour covers what it would light, see tone.h)
    if (which < kBlack) n.st = kStops[which];
    else {
        float h, s;
        toHsv(rgb, h, s, n.v);
        shades(rgb, n.st.s);
        hsv(h, s * 0.30f, 1.f, n.st.accent);
        n.d = std::min(1.f, (1.f - n.v) * 1.3f);
    }
    std::lock_guard<std::mutex> lk(g_mx);
    if (!std::memcmp(&n.st, &g_now[p].st, sizeof n.st) && n.v == g_now[p].v) return;
    g_now[p] = n;
    g_version++;
}
int version() { return g_version; }
float value(Part p) {
    std::lock_guard<std::mutex> lk(g_mx);
    return g_now[p].v;
}
std::atomic<float> g_night{0.f};
void night(float amount) { g_night = amount; }
float night() { return g_night; }
float dark(Part p) {
    std::lock_guard<std::mutex> lk(g_mx);
    return g_now[p].d;
}
namespace {
void turned(float& r, float& g, float& b, Part p, float least) {
    float s[3][3], v;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        if (g_now[p].plain) return;
        std::memcpy(s, g_now[p].st.s, sizeof s), v = std::max(least, g_now[p].v);
    }
    if (!(r >= g && g >= b) || r - b < 1e-4f) return;
    const float c = r - b, h = std::min(1.f, std::max(0.f, (g - b) / c)) * 2.f, w = b;
    const int i = h < 1.f ? 0 : 1;
    const float u = h - i;
    r = v * (w + c * (s[i][0] + (s[i + 1][0] - s[i][0]) * u));
    g = v * (w + c * (s[i][1] + (s[i + 1][1] - s[i][1]) * u));
    b = v * (w + c * (s[i][2] + (s[i + 1][2] - s[i][2]) * u));
}
}  // namespace
void warm(float& r, float& g, float& b, Part p) { turned(r, g, b, p, 0.f); }
void readable(float& r, float& g, float& b) { turned(r, g, b, kBolts, 0.62f); }
void light(int& r, int& g, int& b) {
    float c[3] = {r / 255.f, g / 255.f, b / 255.f};
    warm(c[0], c[1], c[2]);
    r = static_cast<int>(std::lround(std::min(1.f, c[0]) * 255.f)), g = static_cast<int>(std::lround(std::min(1.f, c[1]) * 255.f)),
    b = static_cast<int>(std::lround(std::min(1.f, c[2]) * 255.f));
}

const char kHlsl[] = R"(
cbuffer ToneC : register(b5) { float4 tn[4]; };
float tv() { return tn[0].a; }
float td() { return tn[1].a; }
float3 tone(float3 c) {
    float d = c.r - c.b, h = saturate((c.g - c.b) / max(d, 1e-4)) * 2;
    return tn[0].a * (c.b + d * (h < 1 ? lerp(tn[0].rgb, tn[1].rgb, h) : lerp(tn[1].rgb, tn[2].rgb, h - 1)));
}
float3 accent() { return tn[0].a * tn[3].rgb; }
)";

void bind(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    float v[16] = {};
    int ver;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        const Now& n = g_now[kBolts];
        for (int i = 0; i < 3; i++) std::memcpy(v + i * 4, n.st.s[i], 12);
        std::memcpy(v + 12, n.st.accent, 12);
        v[3] = n.v, v[7] = n.d;
        ver = g_version;
    }
    if (!g_cb) {
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = sizeof v;
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        const D3D11_SUBRESOURCE_DATA sd = {v, 0, 0};
        if (FAILED(dev->CreateBuffer(&bd, &sd, &g_cb))) return;
        g_cbVersion = ver;
    }
    if (g_cbVersion != ver) ctx->UpdateSubresource(g_cb.Get(), 0, nullptr, v, 0, 0), g_cbVersion = ver;
    ctx->PSSetConstantBuffers(5, 1, g_cb.GetAddressOf());
}
void release() { g_cb.Reset(); }
}  // namespace sf::tone
