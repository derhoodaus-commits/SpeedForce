// SpeedForce - running on water: see water.h.
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "tone.h"
#include "water.h"

namespace sf {
void log(const char* fmt, ...);
}

namespace sf::gfx::water {
using Microsoft::WRL::ComPtr;
namespace {
constexpr float kPi = 3.14159265f;
constexpr float kFoamLife = 4.5f;  // s the foam stays on the water
constexpr float kTailLife = 2.3f;  // s the fountain hangs in the air

float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
float sstep(float v) {
    v = clamp01(v);
    return v * v * (3 - 2 * v);
}
float lerp(float a, float b, float u) { return a + (b - a) * u; }
float hash(uint32_t n) {  // 0..1, the same for the same number
    n = (n ^ 61u) ^ (n >> 16);
    n *= 9u;
    n ^= n >> 4;
    n *= 0x27d4eb2du;
    n ^= n >> 15;
    return (n & 0xFFFFFF) / 16777216.f;
}
float frac(float v) { return v - std::floor(v); }

// ---- where he ran on the water: one Run from the shore (or a jump) to the next
struct Pt {
    float x, y, z;
    double t;   // the water's own time
    float s;    // metres from the start of the run
    float k;    // how fast he was there: 0..1 of 500 km/h
};
struct Run {
    std::vector<Pt> p;
    uint32_t seed = 1;
};
std::vector<Run> g_runs;
char g_why[128] = "";
bool g_live = false;       // the last run is still going on
double g_time = 0;         // the water's time: slowed with the world
float g_flow = 0, g_k = 0, g_on = 0;
uint32_t g_runSeed = 1;

// ---- what is drawn
struct Vtx {
    float pos[4];
    float uv[4];    // the noise; the shape
    float col[4];
    float misc[4];  // the kind, metres before the camera, the noise's threshold, its softness
};
constexpr int kMaxVerts = 40000;
std::vector<Vtx> g_v;
int g_verts = 0;

const char kShader[] = R"(
Texture2D<float> tBody : register(t0);
Texture2D tNoise : register(t1);
SamplerState sWrap : register(s0);
struct IO { float4 pos : SV_Position; float4 uv : TEXCOORD0; float4 col : COLOR0; nointerpolation float kind : TEXCOORD1; float3 m : TEXCOORD2; };
IO VS(float4 pos : POSITION, float4 uv : TEXCOORD0, float4 col : COLOR0, float4 misc : TEXCOORD1) {
    IO o;
    o.pos = pos; o.uv = uv; o.col = col; o.kind = misc.x; o.m = misc.yzw;
    return o;
}
float4 PS(IO i) : SV_Target {
    float a = 0;
    float vis = smoothstep(-0.10, 0.02, tBody.Load(int3(i.pos.xy, 0)) - i.m.x);
    if (i.kind < 0.5) {          // a puff of spray: a soft ball with ragged edges
        float r2 = dot(i.uv.zw, i.uv.zw);
        float base = saturate(1 - r2);
        float4 n = tNoise.Sample(sWrap, i.uv.xy);
        float f = n.r * 0.65 + n.b * 0.35;
        a = base * base * smoothstep(i.m.y, i.m.y + i.m.z, f + base * 0.35);
        a += 0.22 * base * smoothstep(0.62, 0.95, n.g) * smoothstep(0.02, 0.35, base);
    } else if (i.kind < 1.5) {   // a wall of water: dense at the foot, torn at the top
        float4 n = tNoise.Sample(sWrap, i.uv.xy);
        float4 q = tNoise.Sample(sWrap, i.uv.xy * float2(2.3, 1.7) + 0.37);
        float h = i.uv.w, f = n.r * 0.6 + q.b * 0.4;
        a = smoothstep(h * 0.78 + 0.06, h * 0.78 + 0.06 + i.m.z, f + 0.12) * (1 - h * h) * smoothstep(0, 0.34, h + (q.r - 0.42) * 0.5);  // by day a straight foot was seen as a ruler's edge
        a = max(a, 0.8 * smoothstep(0.70, 0.95, q.g) * (1 - h) * smoothstep(0.0, 0.4, h + 0.1));
        a *= 0.30 + 0.70 * smoothstep(0.28, 0.66, f);
    } else if (i.kind < 2.5) {   // foam on the water
        float4 n = tNoise.Sample(sWrap, i.uv.xy);
        float4 q = tNoise.Sample(sWrap, i.uv.xy * 2.7 + 0.19);
        float w = abs(i.uv.w) * 1.13 + (q.r - 0.5) * 0.20 + (n.b - 0.5) * 0.26, f = n.r * 0.55 + q.b * 0.45;  // a torn edge
        float mid = exp(-w * w * 9), rim = smoothstep(0.62, 0.84, w) * (1 - smoothstep(0.86, 1.02, w));
        float th = i.m.y - 0.20 * mid - 0.17 * rim;
        a = smoothstep(th, th + i.m.z, f) * (1 - smoothstep(0.86, 1.02, w)) * (0.40 + 0.45 * mid + 0.45 * rim);
        a += 0.10 * mid;
    } else {                     // a drop in flight: a short stroke
        float u = i.uv.z, l = i.uv.w;
        a = saturate(1 - u * u) * saturate(1 - l * l);
    }
    a = saturate(a * i.col.a) * vis;
    return float4(i.col.rgb * a, a);
}
)";

ComPtr<ID3D11Device> g_dev;
ComPtr<ID3D11DeviceContext> g_ctx;
ComPtr<ID3D11VertexShader> g_vs;
ComPtr<ID3D11PixelShader> g_ps;
ComPtr<ID3D11InputLayout> g_il;
ComPtr<ID3D11Buffer> g_vb;
ComPtr<ID3D11BlendState> g_bl;
ComPtr<ID3D11RasterizerState> g_rs;
ComPtr<ID3D11DepthStencilState> g_ds;
ComPtr<ID3D11SamplerState> g_smp;
ComPtr<ID3D11ShaderResourceView> g_noise;
bool g_ok = false;

// tiling noise: R and B two clouds, G single drops
bool makeNoise() {
    constexpr int N = 512;
    std::vector<uint8_t> px(N * N * 4 * 4 / 3 + 64);
    const auto value = [](int x, int y, int period, uint32_t seed) { return hash(static_cast<uint32_t>(((y % period + period) % period) * period + ((x % period + period) % period)) * 2654435761u ^ seed); };
    const auto smooth = [&](float x, float y, int period, uint32_t seed) {
        const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
        const float fx = x - ix, fy = y - iy, ux = fx * fx * (3 - 2 * fx), uy = fy * fy * (3 - 2 * fy);
        return lerp(lerp(value(ix, iy, period, seed), value(ix + 1, iy, period, seed), ux), lerp(value(ix, iy + 1, period, seed), value(ix + 1, iy + 1, period, seed), ux), uy);
    };
    const auto cloud = [&](float u, float v, uint32_t seed) {
        float s = 0, a = 0.5f, n = 0;
        for (int o = 0, period = 5; o < 6; o++, period *= 2, a *= 0.56f) s += a * smooth(u * period, v * period, period, seed + o * 977u), n += a;
        return clamp01((s / n - 0.5f) * 1.9f + 0.5f);
    };
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            const float u = static_cast<float>(x) / N, v = static_cast<float>(y) / N;
            // drops: the distance to the nearest of a jittered grid of points
            constexpr int C = 40;
            const float gx = u * C, gy = v * C;
            float best = 9;
            for (int j = -1; j <= 1; j++)
                for (int i = -1; i <= 1; i++) {
                    const int cx = static_cast<int>(std::floor(gx)) + i, cy = static_cast<int>(std::floor(gy)) + j;
                    const float dx = cx + value(cx, cy, C, 11) - gx, dy = cy + value(cx, cy, C, 23) - gy;
                    const float sz = 0.35f + 0.9f * value(cx, cy, C, 37);
                    best = std::min(best, std::sqrt(dx * dx + dy * dy) / sz);
                }
            uint8_t* p = &px[(y * N + x) * 4];
            p[0] = static_cast<uint8_t>(cloud(u, v, 101) * 255), p[1] = static_cast<uint8_t>(clamp01(1.f - best * 1.5f) * 255);
            p[2] = static_cast<uint8_t>(cloud(u, v, 5003) * 255), p[3] = 255;
        }
    D3D11_SUBRESOURCE_DATA sd[10] = {};
    int levels = 0, w = N;
    size_t at = 0;
    for (; levels < 10 && w >= 1; levels++) {
        sd[levels].pSysMem = &px[at], sd[levels].SysMemPitch = w * 4;
        if (w == 1) { levels++; break; }
        const size_t next = at + static_cast<size_t>(w) * w * 4;
        const int h = w / 2;
        if (next + static_cast<size_t>(h) * h * 4 > px.size()) { levels++; break; }
        for (int y = 0; y < h; y++)
            for (int x = 0; x < h; x++)
                for (int c = 0; c < 4; c++)
                    px[next + (y * h + x) * 4 + c] = static_cast<uint8_t>((px[at + (2 * y * w + 2 * x) * 4 + c] + px[at + (2 * y * w + 2 * x + 1) * 4 + c] +
                                                                           px[at + ((2 * y + 1) * w + 2 * x) * 4 + c] + px[at + ((2 * y + 1) * w + 2 * x + 1) * 4 + c] + 2) / 4);
        at = next, w = h;
    }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = td.Height = N, td.MipLevels = levels, td.ArraySize = 1, td.Format = DXGI_FORMAT_R8G8B8A8_UNORM, td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE, td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> t;
    return SUCCEEDED(g_dev->CreateTexture2D(&td, sd, &t)) && SUCCEEDED(g_dev->CreateShaderResourceView(t.Get(), nullptr, &g_noise));
}

// ---- the camera
struct View {
    const Frame* f;
    float kx, ky;
    float z(const float p[3]) const { return (p[0] - f->cam[0]) * f->fwd[0] + (p[1] - f->cam[1]) * f->fwd[1] + (p[2] - f->cam[2]) * f->fwd[2]; }
    void clip(const float p[3], float out[4]) const {
        const float d[3] = {p[0] - f->cam[0], p[1] - f->cam[1], p[2] - f->cam[2]};
        out[0] = (d[0] * f->right[0] + d[1] * f->right[1] + d[2] * f->right[2]) * kx;
        out[1] = (d[0] * f->up[0] + d[1] * f->up[1] + d[2] * f->up[2]) * ky;
        out[3] = d[0] * f->fwd[0] + d[1] * f->fwd[1] + d[2] * f->fwd[2];
        out[2] = 0.5f * out[3];
    }
};
struct Tone {  // the water's colour here: by the light of the day, and warm close to him
    float day, glow;
    void at(float d, float bright, float out[3]) const {
        const float base[3] = {lerp(0.47f, 0.93f, day), lerp(0.55f, 0.965f, day), lerp(0.65f, 1.0f, day)};
        const float g = 0.55f * glow * std::exp(-d / 2.2f) * (1.f - 0.62f * day);
        float w[3] = {0.92f, 0.43f, 0.10f};
        tone::warm(w[0], w[1], w[2]);
        for (int i = 0; i < 3; i++) out[i] = std::min(1.f, base[i] * bright + w[i] * g);
    }
};
float nearFade(float z) { return sstep((z - 0.45f) / 1.7f); }

void puff(const View& vw, const float c[3], float r, float stretch, const float along[3], const float col[3], float a, float th, float soft, float nu, float nv, float scale) {
    const float z = vw.z(c);
    if (z < 0.4f || a < 0.004f || g_v.size() + 6 > static_cast<size_t>(kMaxVerts)) return;
    a *= nearFade(z);
    const Frame& f = *vw.f;
    // its axes: across the view, longer along its flight as that looks on the picture
    float ax = along[0] * f.right[0] + along[1] * f.right[1] + along[2] * f.right[2], ay = along[0] * f.up[0] + along[1] * f.up[1] + along[2] * f.up[2];
    const float l = std::sqrt(ax * ax + ay * ay);
    const float s = 1.f + stretch * std::min(1.f, l);
    if (l > 1e-3f) ax /= l, ay /= l;
    else ax = 1, ay = 0;
    Vtx v[4];
    for (int i = 0; i < 4; i++) {
        const float u = (i & 1) ? 1.f : -1.f, w = (i & 2) ? 1.f : -1.f;
        const float x = (ax * u * s - ay * w) * r, y = (ay * u * s + ax * w) * r;
        const float p[3] = {c[0] + f.right[0] * x + f.up[0] * y, c[1] + f.right[1] * x + f.up[1] * y, c[2] + f.right[2] * x + f.up[2] * y};
        vw.clip(p, v[i].pos);
        v[i].uv[0] = nu + u * s * r * scale, v[i].uv[1] = nv + w * r * scale, v[i].uv[2] = u, v[i].uv[3] = w;
        memcpy(v[i].col, col, 12);
        v[i].col[3] = a;
        v[i].misc[0] = 0, v[i].misc[1] = z, v[i].misc[2] = th, v[i].misc[3] = soft;
    }
    for (int i : {0, 1, 2, 2, 1, 3}) g_v.push_back(v[i]);
}
void stroke(const View& vw, const float a[3], const float b[3], float r, const float col[3], float al) {
    float A[4], C[4];
    vw.clip(a, A), vw.clip(b, C);
    if (A[3] < 0.4f || C[3] < 0.4f || g_v.size() + 6 > static_cast<size_t>(kMaxVerts)) return;
    const float ax = A[0] / A[3] / vw.kx, ay = A[1] / A[3] / vw.ky, bx = C[0] / C[3] / vw.kx, by = C[1] / C[3] / vw.ky;  // the picture, in tangents
    float tx = bx - ax, ty = by - ay;
    const float l = std::sqrt(tx * tx + ty * ty), z = 0.5f * (A[3] + C[3]);
    if (l > 1e-6f) tx /= l, ty /= l;
    else tx = 1, ty = 0;
    float w = std::min(r / z, 0.0030f);  // close to the camera a drop is no pipe
    const float wMin = 0.00055f;  // half a pixel or so: thinner ones get fainter, not thinner
    if (w < wMin) al *= w / wMin, w = wMin;
    al *= nearFade(z);
    Vtx v[4];
    for (int i = 0; i < 4; i++) {
        const float u = (i & 1) ? 1.f : -1.f, q = (i & 2) ? 1.f : -1.f;
        const float x = (q < 0 ? ax : bx) + tx * q * w * 1.5f - ty * u * w, y = (q < 0 ? ay : by) + ty * q * w * 1.5f + tx * u * w;
        v[i].pos[0] = x * vw.kx, v[i].pos[1] = y * vw.ky, v[i].pos[2] = 0.5f, v[i].pos[3] = 1;
        v[i].uv[0] = v[i].uv[1] = 0, v[i].uv[2] = u, v[i].uv[3] = q;
        memcpy(v[i].col, col, 12);
        v[i].col[3] = al;
        v[i].misc[0] = 3, v[i].misc[1] = z, v[i].misc[2] = 0, v[i].misc[3] = 1;
    }
    for (int i : {0, 1, 2, 2, 1, 3}) g_v.push_back(v[i]);
}

// a place on the way, D metres behind its head
struct Spot {
    float x, y, z, tx, ty;  // and the way's direction there
    float age, k, s;
};
bool spotAt(const Run& r, const Pt& head, float d, int& i, Spot& o) {
    const auto& p = r.p;
    const int n = static_cast<int>(p.size());
    const float s = head.s - d;
    // I: the newest sample that is not ahead of S; it only goes back
    while (i > 0 && p[i].s > s) i--;
    if (p[i].s > s) return false;
    const Pt& a = p[i];
    const Pt& b = i + 1 < n ? p[i + 1] : head;
    const float seg = b.s - a.s, u = seg > 1e-3f ? clamp01((s - a.s) / seg) : 0.f;
    const Pt& a0 = i > 0 ? p[i - 1] : a;
    const Pt& b1 = i + 2 < n ? p[i + 2] : i + 1 < n ? head : b;
    const float u2 = u * u, u3 = u2 * u;
    const auto cr = [&](float q0, float q1, float q2, float q3) { return 0.5f * (2 * q1 + (q2 - q0) * u + (2 * q0 - 5 * q1 + 4 * q2 - q3) * u2 + (3 * q1 - q0 - 3 * q2 + q3) * u3); };
    o.x = cr(a0.x, a.x, b.x, b1.x), o.y = cr(a0.y, a.y, b.y, b1.y), o.z = lerp(a.z, b.z, u);
    float dx = b.x - a.x, dy = b.y - a.y;
    const float l = std::sqrt(dx * dx + dy * dy);
    if (l < 1e-3f) dx = o.tx, dy = o.ty;
    else dx /= l, dy /= l;
    o.tx = dx, o.ty = dy;
    o.age = static_cast<float>(g_time - (a.t + (b.t - a.t) * u));
    o.k = lerp(a.k, b.k, u), o.s = s;
    return true;
}
// the half width of the V, D metres behind him
float vee(float d, float k) {
    const float A = 4.5f + 9.f * k;
    return 0.26f + A * (1.f - std::exp(-d * (0.22f + 0.05f * k) / A));
}

void grid(const Vtx* a, const Vtx* b, int m) {  // two rows of M points
    if (g_v.size() + 6 * m > static_cast<size_t>(kMaxVerts)) return;
    for (int j = 0; j + 1 < m; j++) {
        if (a[j].col[3] + b[j].col[3] + a[j + 1].col[3] + b[j + 1].col[3] < 0.004f) continue;
        for (const Vtx* v : {&a[j], &a[j + 1], &b[j], &b[j], &a[j + 1], &b[j + 1]}) g_v.push_back(*v);
    }
}

void drawRun(const Run& r, bool live, const Frame& f, const Options& o, const View& vw, const Tone& tone, float amount) {
    if (r.p.size() < 2) return;
    Pt head = r.p.back();
    if (live) {  // the newest end is he himself
        const float dx = f.bone[bPelvis][0] - head.x, dy = f.bone[bPelvis][1] - head.y;
        head.s += std::sqrt(dx * dx + dy * dy);
        head.x = f.bone[bPelvis][0], head.y = f.bone[bPelvis][1], head.z = f.waterZ, head.t = g_time, head.k = g_k;
    }
    const float off = live ? 0.f : 12.f;  // of an old run nothing is close to him any more
    const float len = std::min(head.s - r.p.front().s, 260.f);
    if (len < 0.4f) return;
    constexpr int N = 56, Mw = 7, Mf = 11;
    static Vtx wall[2][2][Mw], foam[2][Mf];
    const bool rich = o.quality >= 2;
    int idx = static_cast<int>(r.p.size()) - 1;
    Spot q{};
    q.tx = 0, q.ty = 1;
    bool had = false;
    int cur = 0;
    // ---- the foam on the water first, then the walls (they stand on it)
    static Spot row[N];
    int n = 0;
    for (int i = 0; i < N; i++) {
        const float d = len * std::pow(static_cast<float>(i) / (N - 1), 2.3f);
        if (!spotAt(r, head, d, idx, q)) break;
        row[n++] = q;
    }
    for (int pass = 0; pass < 2; pass++) {
        had = false;
        for (int i = 0; i < n; i++) {
            const Spot& s = row[i];
            const float d = head.s - s.s, dd = d + off;
            const float rx = s.ty, ry = -s.tx;
            const float v = s.k * 139.f, stretchU = 1.f / (2.2f + 0.050f * v);
            const float w = vee(dd, s.k);
            cur ^= 1;
            if (pass == 0) {
                const float life = clamp01(1.f - s.age / kFoamLife);
                for (int j = 0; j < Mf; j++) {
                    const float u = -1.f + 2.f * j / (Mf - 1);
                    const float p[3] = {s.x + rx * u * w * 1.06f, s.y + ry * u * w * 1.06f, s.z + 0.02f};
                    Vtx& x = foam[cur][j];
                    vw.clip(p, x.pos);
                    const float z = x.pos[3];
                    x.uv[0] = s.s * 0.17f * lerp(1.f, 0.35f, s.k), x.uv[1] = u * w * 0.21f + 0.31f, x.uv[2] = 0, x.uv[3] = u;
                    tone.at(d, 0.96f, x.col);
                    x.col[3] = 0.95f * amount * sstep(dd / 0.7f) * std::pow(life, 1.2f) * (0.45f + 0.55f * sstep(s.k * 2.5f)) * sstep((z - 0.3f) / 1.2f);
                    x.misc[0] = 2, x.misc[1] = z, x.misc[2] = lerp(0.40f, 0.78f, sstep(s.age / kFoamLife)), x.misc[3] = 0.20f;
                }
                if (had) grid(foam[cur ^ 1], foam[cur], Mf);
            } else {
                const float H = (0.35f + 3.3f * std::pow(s.k, 0.85f)) * (1.f - std::exp(-dd / (0.9f + 1.5f * s.k))) * std::exp(-s.age / 0.60f) * std::exp(-dd / (9.f + 42.f * s.k));
                for (int side = 0; side < 2; side++) {
                    const float sg = side ? 1.f : -1.f;
                    for (int j = 0; j < Mw; j++) {
                        const float h = static_cast<float>(j) / (Mw - 1);
                        const float out = sg * (w + (0.50f * std::pow(h, 1.6f) - 0.10f * h) * H);
                        const float p[3] = {s.x + rx * out, s.y + ry * out, s.z + H * h * (1.f - 0.16f * h * h)};
                        Vtx& x = wall[side][cur][j];
                        vw.clip(p, x.pos);
                        const float z = x.pos[3];
                        x.uv[0] = s.s * stretchU + side * 0.41f + g_flow * 0.35f, x.uv[1] = h * H * 0.34f - static_cast<float>(std::fmod(g_time * 1.1, 64.0));
                        x.uv[2] = 0, x.uv[3] = h;
                        tone.at(d, lerp(0.86f, 1.f, h), x.col);
                        x.col[3] = 1.15f * amount * sstep(dd / 0.55f) * clamp01(H / 0.22f) * std::exp(-s.age / 0.9f) * sstep((z - 0.4f) / 1.6f);
                        x.misc[0] = 1, x.misc[1] = z, x.misc[2] = 0, x.misc[3] = 0.30f;
                    }
                    if (had) grid(wall[side][cur ^ 1], wall[side][cur], Mw);
                }
            }
            had = true;
        }
    }
    // ---- the fountain: thrown up behind him, it stands in the air for a while and falls back
    {
        idx = static_cast<int>(r.p.size()) - 1;
        const float cell = std::max(1.3f, head.k * 139.f * 0.018f);
        const int per = rich ? 3 : 2;
        const long long c0 = static_cast<long long>(std::floor(head.s / cell));
        int made = 0;
        for (long long c = c0; c >= 0 && made < (rich ? 330 : 160); c--) {
            const float d = head.s - (c + 0.5f) * cell;
            if (d < 0.f) continue;
            if (d > len || !spotAt(r, head, d, idx, q)) break;
            if (q.age > kTailLife) break;
            const float rise = 1.f - std::exp(-(d + off) / (2.2f + 4.5f * q.k));
            for (int j = 0; j < per; j++) {
                const uint32_t id = static_cast<uint32_t>(c) * 31u + j * 7919u + r.seed * 104729u;
                const float h1 = hash(id), h2 = hash(id + 1), h3 = hash(id + 2), h4 = hash(id + 3);
                const float vz = (1.6f + 10.5f * std::pow(q.k, 0.9f)) * lerp(0.45f, 1.f, h1), life = kTailLife * lerp(0.6f, 1.f, h3);
                if (q.age > life) continue;
                const float up = std::max(0.f, vz * q.age - 0.5f * 6.5f * q.age * q.age) + (0.25f + 5.2f * q.k) * (0.25f + 0.75f * h1) * h1 * rise * std::exp(-q.age / 0.9f);
                const float lat = (h2 * 2 - 1) * (0.25f + 0.9f * q.age * (1.f + q.k) + 0.10f * std::min(d, 10.f));
                const float p[3] = {q.x + q.ty * lat, q.y - q.tx * lat, q.z + 0.15f + up};
                const float R = (0.30f + 0.55f * q.k) * lerp(0.7f, 1.3f, h4) + (0.7f + 0.8f * q.k) * q.age;
                const float a = lerp(0.50f, 0.62f, tone.day) * amount * sstep((d + off - 0.8f) / 3.5f) * std::pow(1.f - q.age / life, 1.1f) * (0.35f + 0.65f * sstep(q.k * 2.2f));
                const float along[3] = {q.tx * 0.5f, q.ty * 0.5f, vz - 6.5f * q.age};
                float col[3];
                tone.at(d, lerp(0.84f, 1.f, h3), col);
                puff(vw, p, R, 0.55f, along, col, a, lerp(0.34f, 0.62f, q.age / life), 0.30f, h2 * 7.f, h4 * 7.f, 0.16f / (0.6f + 0.4f * R));
                made++;
            }
        }
    }
}

// what flies close to him: it goes with him, only slowly falling back, so it is seen from behind him as well
// (at 500 km/h whatever stands still in the air is behind the camera after four hundredths of a second)
void drawNear(const Frame& f, const Options& o, const View& vw, const Tone& tone, const Run& r, float amount) {
    const float k = g_k, v = k * 139.f;
    Pt head = r.p.back();
    {
        const float dx = f.bone[bPelvis][0] - head.x, dy = f.bone[bPelvis][1] - head.y;
        head.s += std::sqrt(dx * dx + dy * dy);
        head.x = f.bone[bPelvis][0], head.y = f.bone[bPelvis][1], head.z = f.waterZ, head.t = g_time, head.k = k;
    }
    const float have = head.s - r.p.front().s;
    const float L = std::min(have, 3.f + 10.f * k);
    if (L < 0.5f) return;
    const float Hs = 0.35f + 2.9f * std::pow(k, 0.85f);
    const int q = o.quality <= 1 ? 0 : o.quality == 2 ? 1 : 2;
    static const int nPuff[3] = {46, 90, 130}, nDrop[3] = {90, 230, 340}, nMist[3] = {8, 16, 22};
    const auto place = [&](float d, Spot& s) {
        int i = static_cast<int>(r.p.size()) - 1;
        s.tx = 0, s.ty = 1;
        return spotAt(r, head, std::min(d, have - 0.05f), i, s);
    };
    Spot s{};
    for (int j = 0; j < nMist[q]; j++) {  // the fine mist: wide and faint
        const uint32_t id = 90001u + j * 13u;
        const float ph = frac(hash(id) + g_flow * lerp(0.5f, 0.9f, hash(id + 1)));
        const float d = 0.3f + ph * L * 1.2f;
        if (!place(d, s)) continue;
        const float lat = (hash(id + 2) * 2 - 1) * (0.5f + vee(d, k) * 1.25f);
        const float p[3] = {s.x + s.ty * lat, s.y - s.tx * lat, s.z + 0.2f + Hs * (0.15f + 0.75f * hash(id + 3)) * sstep(ph * 2.2f)};
        const float along[3] = {s.tx, s.ty, 0.2f};
        float col[3];
        tone.at(d, 0.92f, col);
        puff(vw, p, (0.6f + 1.3f * k) * (0.6f + 0.9f * ph), 0.8f, along, col, 0.15f * amount * sstep(ph * 6) * (1 - ph), 0.18f, 0.55f, hash(id + 4) * 5, hash(id + 5) * 5 + g_flow * 0.1f, 0.09f);
    }
    for (int j = 0; j < nPuff[q]; j++) {  // spray off his feet to both sides: a lane is left open in the middle, so he stays in sight
        const uint32_t id = 1001u + j * 17u;
        const float ph = frac(hash(id) + g_flow * lerp(0.75f, 1.35f, hash(id + 1)));
        const float d = 0.05f + ph * L;
        if (!place(d, s)) continue;
        const float sg = (j & 1) ? 1.f : -1.f, h = hash(id + 2), h3 = hash(id + 3);
        const float lat = sg * (0.10f + vee(d, k) * lerp(0.45f, 1.15f, h));
        const float x = ph * 0.70f, up = Hs * lerp(0.25f, 1.05f, h3) * 4.f * x * (1.f - x);
        const float p[3] = {s.x + s.ty * lat, s.y - s.tx * lat, s.z + 0.05f + up};
        const float along[3] = {-s.tx * 1.0f + s.ty * sg * 0.35f, -s.ty * 1.0f - s.tx * sg * 0.35f, (1.f - 2 * x) * 0.9f};
        float col[3];
        tone.at(d, lerp(0.88f, 1.f, h3), col);
        puff(vw, p, (0.10f + 0.10f * k) + (0.22f + 0.50f * k) * ph, 0.9f, along, col, 0.80f * amount * sstep(ph * 9) * std::pow(1 - ph, 0.8f), 0.36f + 0.22f * ph, 0.26f, h * 9, h3 * 9 + g_flow * 0.2f, 0.42f);
    }
    for (int j = 0; j < nDrop[q]; j++) {  // the drops
        const uint32_t id = 50021u + j * 19u;
        const float rate = lerp(0.9f, 1.9f, hash(id + 1)), raw = hash(id) + g_flow * rate, ph = frac(raw);
        const uint32_t turn = id + static_cast<uint32_t>(static_cast<int>(std::floor(raw))) * 101u;  // another way each time
        const float h = hash(turn + 2), h3 = hash(turn + 3);
        const float sg = h < 0.5f ? -1.f : 1.f, wide = std::fabs(h * 2 - 1);
        const auto at = [&](float u, float out[3]) {
            const float d = 0.05f + u * L * 0.95f;
            if (!place(d, s)) return false;
            const float lat = sg * (0.05f + (vee(d, k) + 0.35f * Hs * u) * lerp(0.15f, 1.5f, wide)), x = u * 0.92f;
            out[0] = s.x + s.ty * lat, out[1] = s.y - s.tx * lat, out[2] = s.z + 0.04f + Hs * lerp(0.3f, 1.45f, h3 * h3) * 4.f * x * (1.f - x);
            return true;
        };
        float a[3], b[3];
        if (!at(ph, b) || !at(std::max(0.f, ph - 0.022f - 0.012f * k), a)) continue;
        float col[3];
        tone.at(ph * L, 1.f, col);
        stroke(vw, a, b, lerp(0.004f, 0.012f, hash(id + 4) * hash(id + 5)) * (1.f + 0.7f * k), col, 0.85f * amount * sstep(ph * 10) * (1 - ph * ph));
    }
    (void)v;
}
}  // namespace

bool init(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    shutdown();
    g_dev = dev, g_ctx = ctx;
    HMODULE dll = LoadLibraryW(L"d3dcompiler_47.dll");
    const auto comp = dll ? reinterpret_cast<decltype(&D3DCompile)>(GetProcAddress(dll, "D3DCompile")) : nullptr;
    if (!comp) return log("water: no shader compiler"), false;
    ComPtr<ID3DBlob> vs, ps, err;
    for (int i = 0; i < 2; i++) {
        err.Reset();
        const HRESULT hr = comp(kShader, sizeof(kShader) - 1, "water", nullptr, nullptr, i ? "PS" : "VS", i ? "ps_4_0" : "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, i ? &ps : &vs, &err);
        if (FAILED(hr)) return log("water: shader %d did not compile (%08lx): %s", i, hr, err ? static_cast<const char*>(err->GetBufferPointer()) : ""), false;
    }
    static const D3D11_INPUT_ELEMENT_DESC il[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                  {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                  {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                  {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = kMaxVerts * sizeof(Vtx), bd.Usage = D3D11_USAGE_DYNAMIC, bd.BindFlags = D3D11_BIND_VERTEX_BUFFER, bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    D3D11_BLEND_DESC bl = {};
    bl.RenderTarget[0].BlendEnable = TRUE, bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    bl.RenderTarget[0].SrcBlend = bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlend = bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    D3D11_RASTERIZER_DESC rs = {};
    rs.FillMode = D3D11_FILL_SOLID, rs.CullMode = D3D11_CULL_NONE, rs.DepthClipEnable = FALSE;
    D3D11_DEPTH_STENCIL_DESC ds = {};
    ds.DepthFunc = D3D11_COMPARISON_ALWAYS;
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_ANISOTROPIC, sd.MaxAnisotropy = 8, sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP, sd.MaxLOD = D3D11_FLOAT32_MAX;
    g_ok = SUCCEEDED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_vs)) &&
           SUCCEEDED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &g_ps)) &&
           SUCCEEDED(dev->CreateInputLayout(il, 4, vs->GetBufferPointer(), vs->GetBufferSize(), &g_il)) && SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &g_vb)) &&
           SUCCEEDED(dev->CreateBlendState(&bl, &g_bl)) && SUCCEEDED(dev->CreateRasterizerState(&rs, &g_rs)) && SUCCEEDED(dev->CreateDepthStencilState(&ds, &g_ds)) &&
           SUCCEEDED(dev->CreateSamplerState(&sd, &g_smp)) && makeNoise();
    log(g_ok ? "water: ready" : "water: a shader, state or texture could not be made");
    g_v.reserve(kMaxVerts);
    return g_ok;
}
void shutdown() {
    g_ok = false;
    g_vs.Reset(), g_ps.Reset(), g_il.Reset(), g_vb.Reset(), g_bl.Reset(), g_rs.Reset(), g_ds.Reset(), g_smp.Reset(), g_noise.Reset();
    g_ctx.Reset(), g_dev.Reset();
}
void clear() { g_runs.clear(), g_live = false, g_on = 0; }
bool alive() { return !g_runs.empty(); }
int lastVerts() { return g_verts; }
const char* state() {
    static char s[200];
    snprintf(s, sizeof s, "water %s: %d vertices, %d ways, %d points, live %d, on %.2f, %s", g_ok ? "ok" : "NOT OK", g_verts, static_cast<int>(g_runs.size()), g_runs.empty() ? 0 : static_cast<int>(g_runs.back().p.size()), g_live, g_on, g_why);
    return s;
}

void draw(const Frame& f, const Options& o, float dt, int W, int H, ID3D11RenderTargetView* rtv, ID3D11ShaderResourceView* body) {
    g_verts = 0;
    const float wdt = dt * clamp01(f.slow);
    g_time += wdt;
    const float kmh = f.kmh * f.slow;  // his own speed
    const bool on = o.spray && f.on && f.haveBones && f.water > 0.02f && kmh > 25.f;
    snprintf(g_why, sizeof g_why, "spray %d on %d bones %d water %.2f at %.2f, %.0f km/h x %.3f, day %.2f, body %d", o.spray, f.on, f.haveBones, f.water, f.waterZ, f.kmh, f.slow, f.day, body != nullptr);
    // ---- the way he took
    while (!g_runs.empty() && (g_runs.front().p.empty() || g_time - g_runs.front().p.back().t > kFoamLife)) {
        if (g_live && g_runs.size() == 1 && on) break;
        g_runs.erase(g_runs.begin());
    }
    if (on) {
        const float x = f.bone[bPelvis][0], y = f.bone[bPelvis][1];
        const float k = clamp01(kmh / 500.f);
        if (g_live && !g_runs.empty() && !g_runs.back().p.empty()) {
            const Pt& l = g_runs.back().p.back();
            if (std::hypot(x - l.x, y - l.y) > 40.f) g_live = false;  // a teleport
        }
        if (!g_live || g_runs.empty()) {
            if (g_runs.size() > 5) g_runs.erase(g_runs.begin());
            g_runs.push_back({});
            g_runs.back().seed = ++g_runSeed;
            g_live = true;
        }
        Run& r = g_runs.back();
        const float d = r.p.empty() ? 1e9f : std::hypot(x - r.p.back().x, y - r.p.back().y);
        if (d > 0.45f) r.p.push_back({x, y, f.waterZ, g_time, r.p.empty() ? 0.f : r.p.back().s + d, k});
        while (r.p.size() > 3 && g_time - r.p[1].t > kFoamLife) r.p.erase(r.p.begin());
        g_k += (k - g_k) * std::min(1.f, dt * 6.f);
    } else {
        g_live = false;
    }
    g_on += ((on ? f.water : 0.f) - g_on) * std::min(1.f, dt * 7.f);
    g_flow += wdt * (0.9f + 1.5f * g_k);  // how fast the near spray streams past: turns a second
    if (g_flow > 4096.f) g_flow -= 4096.f;
    if (!g_ok || g_runs.empty() || !f.haveCam || W < 16 || H < 16 || !body) return;

    const float ky = 1.f / std::max(0.05f, f.tanHalfFov);
    const View vw{&f, ky * H / W, ky};
    const Tone tone{clamp01(f.day), f.on ? 0.55f * f.fx * sstep((kmh - 40.f) / 160.f) + 0.12f : 0.f};
    const float amount = std::min(1.4f, o.sprayAmount);
    g_v.clear();
    for (size_t i = 0; i < g_runs.size(); i++) drawRun(g_runs[i], g_live && i + 1 == g_runs.size(), f, o, vw, tone, amount);
    if (g_live && g_runs.back().p.size() >= 2 && g_on > 0.02f) drawNear(f, o, vw, tone, g_runs.back(), amount * g_on);
    g_verts = static_cast<int>(g_v.size());
    if (g_v.empty()) return;

    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(g_ctx->Map(g_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    memcpy(m.pData, g_v.data(), g_v.size() * sizeof(Vtx));
    g_ctx->Unmap(g_vb.Get(), 0);
    const D3D11_VIEWPORT vp = {0, 0, static_cast<float>(W), static_cast<float>(H), 0, 1};
    const UINT st = sizeof(Vtx), off = 0;
    const float bf[4] = {0, 0, 0, 0};
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->RSSetState(g_rs.Get());
    g_ctx->OMSetBlendState(g_bl.Get(), bf, 0xFFFFFFFF);
    g_ctx->OMSetDepthStencilState(g_ds.Get(), 0);
    g_ctx->IASetInputLayout(g_il.Get());
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->IASetVertexBuffers(0, 1, g_vb.GetAddressOf(), &st, &off);
    g_ctx->VSSetShader(g_vs.Get(), nullptr, 0);
    g_ctx->GSSetShader(nullptr, nullptr, 0), g_ctx->HSSetShader(nullptr, nullptr, 0), g_ctx->DSSetShader(nullptr, nullptr, 0);
    g_ctx->PSSetShader(g_ps.Get(), nullptr, 0);
    ID3D11ShaderResourceView* in[2] = {body, g_noise.Get()};
    g_ctx->PSSetShaderResources(0, 2, in);
    g_ctx->PSSetSamplers(0, 1, g_smp.GetAddressOf());
    g_ctx->Draw(static_cast<UINT>(g_v.size()), 0);
    ID3D11ShaderResourceView* none[2] = {};
    g_ctx->PSSetShaderResources(0, 2, none);
}

}  // namespace sf::gfx::water
