// SpeedForce - what his speed does to the air ("speed instead of lightning").
//
// Seen one by one, the pictures of a fast fight have hardly any lightning in them: a ball of bent light
// without a colour round each fist, that grows with the blows; a small ring of pressed air where one lands, a large one for
// the last; flat dust about the feet; and the last blow drawn out from where it struck. All of it bends the game's own
// picture (vibe.cpp takes it), so it has the colours of the place and the time of day, and none of its own.
#include "air.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace sf {
void log(const char* fmt, ...);
}

namespace sf::gfx::air {
using Microsoft::WRL::ComPtr;
namespace {
const char kShader[] = R"(
cbuffer A : register(b0) {
    float4 scr;       // W, H, pixels a metre at one metre, seconds
    float4 cam, fwd, rgt, upv;
    float4 cnt;       // balls, rings
    float4 smear;     // drawn out from here (pixels), how far round it (pixels), strength
    float4 lens[8];   // four each: middle (pixels), radius (pixels), strength; the fist's way (pixels), how far away, seed; elbow, fist (pixels); how thick, how much
    float4 ring[24];  // three each: middle, radius; across, width; strength, seed
    float4 puff[192]; // two each: middle, radius; how thick, seed, how flat, age 0..1
};
Texture2D<float> tBody : register(t0);
Texture2D tGame : register(t1);
SamplerState sLin : register(s0);
float hash(float2 p) { p = frac(p * float2(0.1031, 0.1030)); p += dot(p, p.yx + 33.33); return frac((p.x + p.y) * p.x); }
float noise(float2 p) {
    float2 i = floor(p), f = frac(p);
    f = f * f * (3 - 2 * f);
    return lerp(lerp(hash(i), hash(i + float2(1, 0)), f.x), lerp(hash(i + float2(0, 1)), hash(i + float2(1, 1)), f.x), f.y) * 2 - 1;
}
float3 game(float2 px) { return tGame.SampleLevel(sLin, clamp(px, 1.5, scr.xy - 1.5) / scr.xy, 0).rgb; }

float4 VSFull(uint id : SV_VertexID) : SV_Position { return float4(float2((id << 1) & 2, id & 2) * float2(2, -2) + float2(-1, 1), 0, 1); }

float4 PSAir(float4 pos : SV_Position) : SV_Target {
    float2 p = pos.xy, d = 0, way = 0;
    float body = tBody.Load(int3(p, 0)), a = 0, light = 0, T = scr.w, fog = 0;
    [loop] for (int i = 0; i < (int)cnt.x; i++) {
        float4 L = lens[i * 4], B = lens[i * 4 + 1], E = lens[i * 4 + 2], T4 = lens[i * 4 + 3];
        if (T4.y > 0.01) {  // the forearm drawn out along the way it goes, wide enough for all of its way
            float2 e = E.zw - E.xy;
            float s = saturate(dot(p - E.xy, e) / max(dot(e, e), 1)), l = length(p - E.xy - e * s);
            float2 w = B.xy * (0.25 + 0.75 * s);
            float m = smoothstep(1.0, 0.15, l / (T4.x * 1.15 + length(w) * 0.42)) * T4.y * (body < 1e5 ? 1 - smoothstep(0.15, 0.40, B.z - body) : 1);
            // it trembles across its way as well
            float2 n = normalize(w + 1e-3);
            d += float2(-n.y, n.x) * noise(float2(s * 4 + B.w, T * 37)) * T4.x * 0.16 * m;
            way += w * m;
            a = max(a, saturate(m * 1.25));
        }
        float2 q = (p - L.xy) / L.z;
        float r0 = length(q);
        if (r0 > 1.25) continue;
        float2 u = q / max(r0, 1e-3);
        // its skin trembles
        float r = r0 / (1 + 0.050 * noise(u * 1.7 + float2(B.w, T * 11)) + 0.012 * noise(u * 4.3 + float2(T * 19, B.w)));
        if (r >= 1) continue;
        float see = body < 1e5 ? 1 - smoothstep(0.12, 0.34, B.z - body) : 1;  // behind his own back it is not seen
        float k = smoothstep(1.0, 0.72, r) * L.w * see;  // (softly: a hard rim looked like a glass ball round his fist)
        // thick glass: little happens in the middle, more and more towards the rim, and there it breaks off
        d += u * L.z * k * (0.50 * pow(r, 4) - 0.09 * r * (1 - r) + 0.008 * sin(r * 24 - T * 46 + B.w * 7) * smoothstep(0.45, 0.85, r));
        d += float2(noise(q * 3.1 + T * 9), noise(q * 3.1 - T * 8 + 7)) * L.z * 0.026 * k;
        float2 s = q - float2(-0.42, -0.50);
        light += k * (0.24 * pow(r, 6) - 0.15 * smoothstep(0.55, 0.80, r) * smoothstep(0.97, 0.84, r) + 0.15 * exp(-dot(s, s) * 26));
        a = max(a, k);
    }
    float3 ray = fwd.xyz + rgt.xyz * ((p.x - scr.x * 0.5) / scr.z) + upv.xyz * ((scr.y * 0.5 - p.y) / scr.z);
    [loop] for (int j = 0; j < (int)cnt.y; j++) {
        float4 P = ring[j * 3], N = ring[j * 3 + 1], K = ring[j * 3 + 2];
        float den = dot(ray, N.xyz);
        if (abs(den) < 0.03) continue;
        float z = dot(P.xyz - cam.xyz, N.xyz) / den;
        if (z < 0.25) continue;
        float3 v = cam.xyz + ray * z - P.xyz;
        float rho = length(v);
        if (rho > P.w * 1.4 + N.w * 4) continue;
        float3 e = v / max(rho, 1e-3);
        float2 c = float2(dot(e, rgt.xyz), -dot(e, upv.xyz));
        // its edge is torn, more so the wider it gets
        float torn = K.z > 0 ? 0.42 : P.w > 0.7 ? 0.5 : 1;  // (a clean front: the great wave of a punch)
        float x = (rho * (1 + torn * (0.055 * noise(e.xy * 2.6 + e.z * 2.1 + K.y) + 0.010 * noise(e.yx * 9 + e.z * 7 + K.y * 3))) - P.w) / N.w;
        float b = exp(-x * x), see = body < 1e5 ? 1 - smoothstep(0.05, 0.25, z - body) : 1;
        float k = K.x * see * saturate(abs(den) * 6) * (0.75 + 0.25 * noise(e.xy * 5 + K.y + T * 4));
        d += c * (x * b) * (-min(2.1 * min(N.w, 0.10 + 0.35 * N.w), 0.90 * N.w) * scr.z / z) * min(k, 1.0);  // (more than 1 x its width and the picture folds over: it looked torn)
        light += k * ((K.w > 0.01 ? 0.45 : 1) * (1 + K.z) * 0.34 * exp(-(x - 0.55) * (x - 0.55) * 3.2) - (1 + K.z) * 0.24 * exp(-(x + 0.65) * (x + 0.65) * 2.6));
        a = max(a, saturate(b * 2.2) * k);
        if (K.w > 0.01) {  // the wave of a great blow presses the wet out of the air: a white breath behind its front, in torn streaks
            float2 an = float2(dot(e, rgt.xyz), dot(e, upv.xyz));
            float rag = 0.44 + 0.62 * noise(an * 2.3 + K.y * 5) + 0.30 * noise(an * rho * 3.1 + K.y * 9) + 0.17 * noise(an * rho * 8.7 + K.y * 3) + 0.10 * noise(an * 21 + float2(K.y * 7, rho * 2.2));  // (torn into wisps of different length: with even streaks all round it looked like fur)
            float f = K.w * see * saturate(abs(den) * 5) * exp(-(x + 0.30) * (x + 0.30) * (x > -0.30 ? 3.2 : 0.34)) * saturate(rag);
            fog = 1 - (1 - fog) * (1 - 0.92 * f);
            a = max(a, saturate(f * 1.6));
        }
    }
    if (smear.w > 0.003) {  // the picture drawn out, away from where it struck
        float2 v = p - smear.xy;
        float k = smoothstep(1.0, 0.25, length(v) / smear.z) * smear.w;
        way += v * 0.30 * k;
        a = max(a, saturate(k * 1.6));
    }
    // How much of the picture one point takes in: pressed together at a rim it is several points of it, and with one of them
    // alone the grass there turned to grain.
    float2 sx = clamp(ddx(d) + float2(1, 0), -9, 9), sy = clamp(ddy(d) + float2(0, 1), -9, 9);
    float wide = max(length(sx), length(sy));
    if (a < 0.004) discard;
    float3 c = 0;
    float j0 = hash(p) - 0.5;
    int nw = clamp((int)(length(way) * 0.30), 1, 24), n = max(nw, wide > 1.15 ? clamp((int)(wide * 3), 4, 14) : 1);
    [loop] for (int m = 0; m < n; m++) {
        float2 f = n > 1 ? frac((m + 0.5) * float2(0.7549, 0.5698)) - 0.5 : 0;
        c += game(p + d + sx * f.x + sy * f.y + way * ((m + 0.5 + (nw > 1 ? j0 * 0.8 : 0)) / n - 0.5));
    }
    c /= n;
    c = c * (1 + light) + max(light, 0) * 0.035;
    if (fog > 0.003) {  // as light as the day is
        float3 day = (game(scr.xy * float2(0.2, 0.3)) + game(scr.xy * float2(0.8, 0.3)) + game(scr.xy * float2(0.5, 0.12)) + game(scr.xy * float2(0.3, 0.8)) + game(scr.xy * float2(0.7, 0.8))) / 5;
        c = lerp(c, max(c * 1.12, min(0.86, dot(day, float3(0.3, 0.59, 0.11)) * 2.0 + 0.07) * float3(1.0, 0.985, 0.96)), saturate(fog));
    }
    return float4(saturate(c) * saturate(a), saturate(a));
}

struct PO {
    float4 pos : SV_Position;
    float2 q : TEXCOORD0;
    nointerpolation float4 c : TEXCOORD1;  // the light of the place, how thick
    nointerpolation float4 s : TEXCOORD2;  // seed, how far away, how flat, age
};
PO VSPuff(uint id : SV_VertexID) {
    static const float2 kC[6] = {float2(-1, -1), float2(1, -1), float2(-1, 1), float2(-1, 1), float2(1, -1), float2(1, 1)};
    PO o;
    float4 P = puff[id / 6 * 2], Q = puff[id / 6 * 2 + 1];
    float3 v = P.xyz - cam.xyz;
    float z = dot(v, fwd.xyz);
    o.q = kC[id % 6];
    o.s = float4(Q.y, z, Q.z, Q.w);
    if (z < 0.35) { o.pos = 0; o.c = 0; return o; }
    float2 m = float2(scr.x * 0.5 + dot(v, rgt.xyz) / z * scr.z, scr.y * 0.5 - dot(v, upv.xyz) / z * scr.z);
    float r = P.w * scr.z / z;
    float3 l = 0;
    [unroll] for (int i = 0; i < 6; i++) l += game(m + float2((i % 3 - 1) * 1.1, 0.35 + (i / 3) * 0.6) * r) / 6;  // the ground beneath it
    float g = dot(l, float3(0.3, 0.59, 0.11));
    o.c = float4(lerp(l, g * float3(1.12, 1.0, 0.84), 0.74) * 1.66 + 0.022, Q.x * saturate((z - 0.35) * 1.5));
    float2 px = m + o.q * float2(r, r * Q.z) ;
    o.pos = float4(px / scr.xy * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float4 PSPuff(PO i) : SV_Target {
    float body = tBody.Load(int3(i.pos.xy, 0));
    float2 q = i.q, w = q * 1.5 + i.s.x * 17.3;
    w += 0.30 * float2(noise(w * 1.3 + i.s.w), noise(w.yx * 1.3 + 4.1));
    float n = 0.55 * noise(w) + 0.28 * noise(w * 2.3 + 1.7) + 0.17 * noise(w * 5.1 + 5.2);
    float r = length(q);
    float m = smoothstep(1.0, 0.12, r + 0.42 * n * (0.4 + i.s.w)) * smoothstep(1.0, 0.72, r);
    m *= saturate(0.62 + 0.75 * n);
    // softly: his rebuilt body is not quite as wide as he is, a sharp edge would be seen on his shins
    static const float2 kT[8] = {float2(5, 0), float2(-5, 0), float2(0, 5), float2(0, -5), float2(8, 8), float2(-8, 8), float2(8, -8), float2(-8, -8)};
    float clear_ = body < 1e5 ? saturate((body - i.s.y) / 0.35 + 0.55) : 1;
    [unroll] for (int t = 0; t < 8; t++) {
        float b = tBody.Load(int3(i.pos.xy + kT[t] * scr.y / 1080, 0));
        clear_ += b < 1e5 ? saturate((b - i.s.y) / 0.35 + 0.55) : 1;
    }
    m *= clear_ / 9;
    m *= 1 - 0.55 * smoothstep(0.05, -0.75, q.y);  // thin at the top: it lies on the ground, it does not stand like fog before their legs
    m *= i.c.a;
    float3 c = i.c.rgb * (1.04 - 0.24 * q.y + 0.22 * n);
    return float4(c * m, m);
}
)";
struct Consts {
    float scr[4], cam[4], fwd[4], rgt[4], upv[4], cnt[4], smear[4], lens[8][4], ring[24][4], puff[192][4];
};
Consts K;
ComPtr<ID3D11Device> g_dev;
ComPtr<ID3D11DeviceContext> g_ctx;
ComPtr<ID3D11VertexShader> g_vsFull, g_vsPuff;
ComPtr<ID3D11PixelShader> g_psAir, g_psPuff;
ComPtr<ID3D11Buffer> g_cb;
ComPtr<ID3D11BlendState> g_over;
ComPtr<ID3D11RasterizerState> g_rs;
ComPtr<ID3D11DepthStencilState> g_ds;
ComPtr<ID3D11SamplerState> g_smp;
bool g_ok = false;

struct Ring { float p[3], n[3], from, to, w, k, life, age, seed; };
struct Puff { float p[3], v[3], r, grow, k, life, age, seed, flat; };
std::vector<Ring> g_ring;
std::vector<Puff> g_puff;
double g_seen[storm::kStruck], g_seenThrow[storm::kThrown];
bool g_haveSeen = false;
float g_ballAt[2][3], g_ballK[2];
bool g_haveBall[2];
float g_feet = 0, g_smear = 0, g_smearAt[3];

float clampv(float x) { return x < 0 ? 0.f : x > 1 ? 1.f : x; }
float rnd(float a = 0, float b = 1) { static uint32_t s = 0x2545F491u; s ^= s << 13, s ^= s >> 17, s ^= s << 5; return a + (b - a) * ((s & 0xFFFFFF) / 16777216.f); }
void ring(const float* p, const float* n, float from, float to, float w, float k, float life, float late = 0) {
    if (g_ring.size() >= 24) g_ring.erase(g_ring.begin());
    g_ring.push_back({{p[0], p[1], p[2]}, {n[0], n[1], n[2]}, from, to, w, k, life, -late, rnd(0, 50)});
}
void puff(float x, float y, float z, float vx, float vy, float vz, float r, float grow, float k, float life, float flat) {
    if (g_puff.size() >= sizeof K.puff / sizeof K.puff[0] / 2) g_puff.erase(g_puff.begin());  // (0.16.0: it was 128 for a table of 96, and the rest went into other variables)
    // (low over the ground: any higher it hangs before their legs like a curtain)
    g_puff.push_back({{x, y, z}, {vx, vy, vz * 0.6f}, r, grow, k * 0.78f, life, 0, rnd(0, 9), flat * 0.60f});
}
void round(const float* p, float ground, float speed, float k, int n, float size) {  // dust driven out over the ground on all sides
    for (int i = 0; i < n; i++) {
        const float an = (i + rnd(-0.4f, 0.4f)) * 6.2831853f / n, c = std::cos(an), s = std::sin(an), v = speed * rnd(0.55f, 1.05f), at = rnd(0.15f, 0.40f);
        puff(p[0] + c * at, p[1] + s * at, ground + rnd(0.05f, 0.14f), c * v, s * v, rnd(0.05f, 0.45f), size * rnd(0.22f, 0.36f), size * rnd(0.55f, 1.0f), k * rnd(0.52f, 0.80f), rnd(0.8f, 1.7f), 0.55f);
    }
}
void struck(const storm::Struck& e) {
    const float k = e.k, up[3] = {0, 0, 1};
    if (e.kind == 0) {
        ring(e.p, e.d, 0.05f, 0.44f * k, 0.065f, 1.0f, 0.17f);
    } else if (e.kind == 1) {
        ring(e.p, e.d, 0.10f, 1.55f * k, 0.130f, 1.15f, 0.32f);
        const float g[3] = {e.p[0], e.p[1], e.ground + 0.04f};
        ring(g, up, 0.2f, 2.6f * k, 0.16f, 0.75f, 0.42f, 0.02f);
        // (a hand that goes in does not raise the ground: with 24 clouds round them their legs stood in milk (M9))
        if (e.p[2] - e.ground < 2.2f && k > 0.45f) round(e.p, e.ground, 5.2f * k, 0.95f, 24, 0.95f);
        const float round_[3] = {0, 0, 0};  // (no direction: a ball of pressure, seen as a ring from wherever one looks)
        ring(e.p, round_, 0.15f, 3.1f * k, 0.26f, 1.25f, 0.34f, 0.01f);
        if (k > 0.9f) {  // the air cannot get out of the way: it breaks behind the one who is struck, ring after ring, each one wider
            static const float far_[2] = {1.5f, 3.4f}, wide[2] = {1.25f, 1.95f}, thick[2] = {0.15f, 0.21f};
            for (int i = 0; i < 2; i++) {
                const float p[3] = {e.p[0] + e.d[0] * far_[i], e.p[1] + e.d[1] * far_[i], e.p[2] + (e.d[2] + 0.05f) * far_[i]};
                ring(p, e.d, 0.25f + 0.10f * i, wide[i] * k, thick[i], 1.15f - 0.2f * i, 0.34f + 0.06f * i, 0.05f + 0.05f * i);
            }
            for (int i = 0; i < 20 && e.p[2] - e.ground < 2.2f; i++) {  // ... and tears the ground up the way it goes
                const float v = rnd(4.f, 15.f) * k, a = rnd(-1, 1) * rnd(0, 0.42f), c = std::cos(a), s = std::sin(a), from = rnd(0.2f, 1.1f);
                const float dx = e.d[0] * c - e.d[1] * s, dy = e.d[1] * c + e.d[0] * s;
                puff(e.p[0] + dx * from, e.p[1] + dy * from, e.ground + rnd(0.04f, 0.16f), dx * v, dy * v, rnd(0.3f, 1.9f), rnd(0.24f, 0.44f), rnd(0.9f, 1.7f), rnd(0.70f, 1.05f), rnd(0.9f, 2.0f), 0.70f);
            }
        }
        g_smear = 1.f, memcpy(g_smearAt, e.p, 12);
    } else if (e.kind == 2) {
        const float round_[3] = {0, 0, 0}, g[3] = {e.p[0], e.p[1], e.ground + 0.05f};
        ring(e.p, round_, 0.3f, 7.0f * k, 0.50f, 1.35f, 0.42f);  // the wall of air it pushes off, all round
        ring(g, up, 0.4f, 8.5f * k, 0.50f, 1.1f, 0.55f, 0.02f);
        ring(e.p, e.d, 0.3f, 4.0f * k, 0.30f, 0.9f, 0.34f);
        round(e.p, e.ground, 13.f * k, 1.15f, 34, 1.8f);
        round(e.p, e.ground, 5.f * k, 0.9f, 14, 1.3f);
    } else if (e.kind == 3) {  // he pushes off, or comes to a stand: it flies the way he goes
        for (int i = 0, n = static_cast<int>(3 + 5 * k); i < n; i++) {
            const float v = rnd(0.5f, 3.4f) * k, a = rnd(-0.7f, 0.7f), c = std::cos(a), s = std::sin(a);
            puff(e.p[0] + rnd(-0.18f, 0.18f), e.p[1] + rnd(-0.18f, 0.18f), e.ground + rnd(0.03f, 0.12f), (e.d[0] * c - e.d[1] * s) * v, (e.d[1] * c + e.d[0] * s) * v, rnd(0.1f, 0.5f),
                 rnd(0.12f, 0.22f), rnd(0.35f, 0.80f), rnd(0.48f, 0.72f) * std::min(1.2f, 0.5f + k * 0.5f), rnd(0.6f, 1.3f), 0.44f);
        }
    }
}
bool onPicture(const Frame& f, const float* p, float W, float H, float& x, float& y, float& z) {
    const float d[3] = {p[0] - f.cam[0], p[1] - f.cam[1], p[2] - f.cam[2]}, k = H * 0.5f / std::max(0.05f, f.tanHalfFov);
    z = d[0] * f.fwd[0] + d[1] * f.fwd[1] + d[2] * f.fwd[2];
    if (z < 0.2f) return false;
    x = W * 0.5f + (d[0] * f.right[0] + d[1] * f.right[1] + d[2] * f.right[2]) / z * k, y = H * 0.5f - (d[0] * f.up[0] + d[1] * f.up[1] + d[2] * f.up[2]) / z * k;
    return true;
}
void put(float* d, const float* s, float w) { d[0] = s[0], d[1] = s[1], d[2] = s[2], d[3] = w; }
}  // namespace

bool init(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    shutdown();
    g_dev = dev, g_ctx = ctx;
    HMODULE dll = LoadLibraryW(L"d3dcompiler_47.dll");
    const auto comp = dll ? reinterpret_cast<decltype(&D3DCompile)>(GetProcAddress(dll, "D3DCompile")) : nullptr;
    if (!comp) return false;
    const auto make = [&](const char* entry, const char* target, ComPtr<ID3DBlob>& out) {
        ComPtr<ID3DBlob> err;
        const HRESULT hr = comp(kShader, sizeof(kShader) - 1, "air", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &err);
        if (FAILED(hr)) log("air: shader %s did not compile (%08lx): %s", entry, hr, err ? static_cast<const char*>(err->GetBufferPointer()) : "");
        return SUCCEEDED(hr);
    };
    ComPtr<ID3DBlob> a, b, c, d;
    if (!make("VSFull", "vs_4_0", a) || !make("PSAir", "ps_4_0", b) || !make("VSPuff", "vs_4_0", c) || !make("PSPuff", "ps_4_0", d)) return false;
    bool ok = SUCCEEDED(dev->CreateVertexShader(a->GetBufferPointer(), a->GetBufferSize(), nullptr, &g_vsFull)) &&
              SUCCEEDED(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_psAir)) &&
              SUCCEEDED(dev->CreateVertexShader(c->GetBufferPointer(), c->GetBufferSize(), nullptr, &g_vsPuff)) &&
              SUCCEEDED(dev->CreatePixelShader(d->GetBufferPointer(), d->GetBufferSize(), nullptr, &g_psPuff));
    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_DYNAMIC, bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE, bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER, bd.ByteWidth = sizeof(Consts);
    ok = ok && SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &g_cb));
    D3D11_BLEND_DESC bl = {};
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlend = bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    ok = ok && SUCCEEDED(dev->CreateBlendState(&bl, &g_over));
    D3D11_RASTERIZER_DESC rs = {};
    rs.FillMode = D3D11_FILL_SOLID, rs.CullMode = D3D11_CULL_NONE, rs.ScissorEnable = TRUE;
    ok = ok && SUCCEEDED(dev->CreateRasterizerState(&rs, &g_rs));
    D3D11_DEPTH_STENCIL_DESC ds = {};
    ds.DepthFunc = D3D11_COMPARISON_ALWAYS;
    ok = ok && SUCCEEDED(dev->CreateDepthStencilState(&ds, &g_ds));
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    ok = ok && SUCCEEDED(dev->CreateSamplerState(&sd, &g_smp));
    if (!ok) return log("air: a shader or state could not be made"), false;
    return g_ok = true;
}
void shutdown() {
    clear();
    g_ok = false;
    g_vsFull.Reset(), g_vsPuff.Reset(), g_psAir.Reset(), g_psPuff.Reset(), g_cb.Reset(), g_over.Reset(), g_rs.Reset(), g_ds.Reset(), g_smp.Reset(), g_ctx.Reset(), g_dev.Reset();
}
void clear() {
    g_ring.clear(), g_puff.clear();
    g_haveSeen = false, g_haveBall[0] = g_haveBall[1] = false, g_smear = 0, g_ballK[0] = g_ballK[1] = 0;
}
int count() { return static_cast<int>(g_ring.size() + g_puff.size()); }

void draw(const Frame& f, const Options& o, const storm::Events& e, double t, float dt, int W, int H, ID3D11RenderTargetView* rtv, ID3D11ShaderResourceView* game, ID3D11ShaderResourceView* body) {
    if (!g_ok || !o.air || !f.haveCam || !f.haveBones || !body) return clear();
    for (int i = 0; i < storm::kStruck; i++) {  // what has struck since the last picture
        if (!g_haveSeen) g_seen[i] = t - e.struck[i].at < 0.05 ? -1 : e.struck[i].at;
        if (e.struck[i].at == g_seen[i] || t < e.struck[i].at) continue;
        const bool moved = g_seen[i] > 0 && std::fabs(e.struck[i].at - g_seen[i]) < 0.12 && t - e.struck[i].at > 0.10;  // (a held picture: all of it counts as later)
        g_seen[i] = e.struck[i].at;
        if (!moved && t - e.struck[i].at < 0.4) struck(e.struck[i]);
    }
    for (int i = 0; i < storm::kThrown; i++) {  // something leaves his hand: the air opens round it, again and again along the way
        const storm::Thrown& s = e.thrown[i];
        if (!g_haveSeen) g_seenThrow[i] = t - s.at < 0.05 ? -1 : s.at;
        if (s.at == g_seenThrow[i] || t < s.at) continue;
        const bool moved = g_seenThrow[i] > 0 && std::fabs(s.at - g_seenThrow[i]) < 0.12 && t - s.at > 0.10;
        g_seenThrow[i] = s.at;
        if (moved || t - s.at > 0.4) continue;
        float d[3] = {s.b[0] - s.a[0], s.b[1] - s.a[1], s.b[2] - s.a[2]};
        const float D = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (D < 0.3f) continue;
        for (float& c : d) c /= D;
        static const float way[4] = {0.25f, 2.2f, 6.f, 12.f}, wide[4] = {1.15f, 0.80f, 0.95f, 1.1f}, thick[4] = {0.15f, 0.11f, 0.13f, 0.15f};
        for (int k = 0; k < 4 && way[k] < D - 0.5f; k++) {
            const float p[3] = {s.a[0] + d[0] * way[k], s.a[1] + d[1] * way[k], s.a[2] + d[2] * way[k]};
            ring(p, d, 0.12f, wide[k] * s.k, thick[k], k ? 0.95f : 1.2f, k ? 0.26f : 0.30f, way[k] / std::max(20.f, s.speed));
        }
    }
    g_haveSeen = true;
    const float Wf = static_cast<float>(W), Hf = static_cast<float>(H), px = Hf * 0.5f / std::max(0.05f, f.tanHalfFov), S = o.airStrength;
    memset(&K, 0, sizeof K);
    float x0 = Wf, y0 = Hf, x1 = 0, y1 = 0;
    const auto cover = [&](float x, float y, float r) { x0 = std::min(x0, x - r), x1 = std::max(x1, x + r), y0 = std::min(y0, y - r), y1 = std::max(y1, y + r); };
    // ---- the balls about his fists
    static const int fore[2] = {bLFore, bRFore}, hand[2] = {bLHand, bRHand};
    int balls = 0;
    for (int h = 0; h < 2; h++) {
        const float want = f.ball[h];
        g_ballK[h] += (want - g_ballK[h]) * (1.f - std::exp(-dt * (want > g_ballK[h] ? 30.f : 12.f)));
        const float *a = f.bone[fore[h]], *b = f.bone[hand[h]];
        const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, l = std::max(0.05f, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
        const float at[3] = {b[0] + d[0] / l * 0.07f, b[1] + d[1] / l * 0.07f, b[2] + d[2] / l * 0.07f};
        if (!g_haveBall[h]) memcpy(g_ballAt[h], at, 12), g_haveBall[h] = true;
        const float lag = 1.f - std::exp(-dt * 34.f);  // it hangs behind the fist a little, as air does
        for (int i = 0; i < 3; i++) g_ballAt[h][i] += (at[i] - g_ballAt[h][i]) * lag;
        if (g_ballK[h] < 0.02f || !game) continue;
        float x, y, z, x2, y2, z2, fx, fy, fz, ex, ey, ez;
        const float open = 0.024f;  // the picture is taken for so long: that far his arm is drawn out
        const float end[3] = {at[0] + f.armV[h][0] * open, at[1] + f.armV[h][1] * open, at[2] + f.armV[h][2] * open};
        if (!onPicture(f, g_ballAt[h], Wf, Hf, x, y, z) || !onPicture(f, end, Wf, Hf, x2, y2, z2) || !onPicture(f, at, Wf, Hf, fx, fy, fz) || !onPicture(f, a, Wf, Hf, ex, ey, ez)) continue;
        const float R = f.ballSize * px / z, thick = 0.075f * px / z;
        const float bx = x2 - fx, by = y2 - fy, bl = std::sqrt(bx * bx + by * by), cap = std::min(1.f, 0.27f * px / z / std::max(1.f, bl));
        float* q = K.lens[balls * 4];
        q[0] = x, q[1] = y, q[2] = R, q[3] = std::min(1.f, g_ballK[h]) * std::min(1.f, S);
        q[4] = bx * cap, q[5] = by * cap, q[6] = z, q[7] = h * 3.7f;
        q[8] = ex, q[9] = ey, q[10] = fx + (fx - ex) * 0.12f, q[11] = fy + (fy - ey) * 0.12f, q[12] = thick, q[13] = q[3];
        cover(x, y, R * 1.15f), cover(fx, fy, thick * 1.5f + bl * cap), cover(ex, ey, thick * 1.5f + bl * cap);
        balls++;
    }
    // ---- the rings
    int rings = 0;
    for (size_t i = 0; i < g_ring.size();) {
        Ring& r = g_ring[i];
        r.age += dt;
        if (r.age >= r.life) { r = g_ring.back(), g_ring.pop_back(); continue; }
        ++i;
        if (r.age < 0 || rings >= static_cast<int>(sizeof K.ring / sizeof K.ring[0] / 3) || !game) continue;
        const float u = r.age / r.life, out = 1.f - (1.f - u) * (1.f - u) * (1.f - u), R = r.from + (r.to - r.from) * out;
        float x, y, z;
        if (!onPicture(f, r.p, Wf, Hf, x, y, z)) continue;
        float* q = K.ring[rings * 3];
        const bool ball = r.n[0] == 0 && r.n[1] == 0 && r.n[2] == 0;
        put(q, r.p, R), put(q + 4, ball ? f.fwd : r.n, r.w * (0.45f + 0.75f * out)), q[8] = r.k * S * (1.f - u) * (1.f - u * 0.4f) * std::min(1.f, u * 9.f + 0.25f), q[9] = r.seed, q[10] = ball ? 0.9f : 0.f, q[11] = clampv((r.w - 0.14f) / 0.14f) * std::min(1.f, u * 7.f) * (1.f - u);
        cover(x, y, (R * 1.12f + r.w * 3.f) * px / std::max(0.3f, z - R * 0.6f));
        rings++;
    }
    // ---- drawn out
    g_smear = std::max(0.f, g_smear - dt / 0.20f);
    if (f.pause > 0) g_smear = std::max(g_smear, 0.9f * f.pause);
    if (g_smear > 0.01f && game) {
        float x, y, z;
        if (onPicture(f, g_smearAt, Wf, Hf, x, y, z)) {
            const float R = 1.35f * px / z;
            K.smear[0] = x, K.smear[1] = y, K.smear[2] = R, K.smear[3] = g_smear * g_smear * 0.55f * std::min(1.f, S);
            cover(x, y, R);
        }
    }
    // ---- dust: about his feet while he fights, and what the blows drove out
    if (o.dust && f.dust > 0.01f && dt > 0) {
        for (g_feet += dt * 44.f * f.dust; g_feet >= 1.f; g_feet -= 1.f) {
            const float* b = f.bone[rnd() < 0.5f ? bLFoot : bRFoot];
            const float an = rnd(0, 6.2831853f), v = rnd(0.7f, 2.6f);  // (outwards along the ground, not up: seen, but his legs stay clear)
            puff(b[0] + rnd(-0.12f, 0.12f), b[1] + rnd(-0.12f, 0.12f), f.ground + rnd(0.03f, 0.10f), std::cos(an) * v, std::sin(an) * v, rnd(0.02f, 0.20f), rnd(0.17f, 0.30f), rnd(0.65f, 1.30f), rnd(0.70f, 1.00f) * f.dust, rnd(1.1f, 2.0f), 0.36f);
        }
    }
    if (!o.dust) g_puff.clear();
    int puffs = 0;
    for (size_t i = 0; i < g_puff.size();) {
        Puff& p = g_puff[i];
        p.age += dt;
        if (p.age >= p.life) { p = g_puff.back(), g_puff.pop_back(); continue; }
        const float drag = std::exp(-dt * 3.6f);
        for (int k = 0; k < 3; k++) p.p[k] += p.v[k] * dt, p.v[k] *= drag;
        ++i;
        const float u = p.age / p.life, w = p.r + p.grow * (1.f - (1.f - u) * (1.f - u));
        const float at[3] = {p.p[0], p.p[1], p.p[2] + w * 0.11f};
        if (puffs >= static_cast<int>(sizeof K.puff / sizeof K.puff[0] / 2)) continue;
        float* q = K.puff[puffs * 2];
        put(q, at, w), q[4] = std::min(1.f, p.age / 0.05f + 0.2f) * std::pow(1.f - u, 1.3f) * p.k * S, q[5] = p.seed, q[6] = p.flat, q[7] = u;
        puffs++;
    }
    if (!puffs && !balls && !rings && K.smear[3] <= 0.003f) return;
    K.scr[0] = Wf, K.scr[1] = Hf, K.scr[2] = px, K.scr[3] = static_cast<float>(std::fmod(t, 300.0));
    put(K.cam, f.cam, 0), put(K.fwd, f.fwd, 0), put(K.rgt, f.right, 0), put(K.upv, f.up, 0);
    K.cnt[0] = static_cast<float>(balls), K.cnt[1] = static_cast<float>(rings);
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(g_ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    memcpy(m.pData, &K, sizeof K);
    g_ctx->Unmap(g_cb.Get(), 0);
    const float bf[4] = {0, 0, 0, 0};
    const D3D11_VIEWPORT vp = {0, 0, Wf, Hf, 0, 1};
    ID3D11ShaderResourceView *none[2] = {}, *v[2] = {body, game};
    g_ctx->IASetInputLayout(nullptr), g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->GSSetShader(nullptr, nullptr, 0), g_ctx->HSSetShader(nullptr, nullptr, 0), g_ctx->DSSetShader(nullptr, nullptr, 0);
    g_ctx->VSSetConstantBuffers(0, 1, g_cb.GetAddressOf()), g_ctx->PSSetConstantBuffers(0, 1, g_cb.GetAddressOf());
    g_ctx->VSSetSamplers(0, 1, g_smp.GetAddressOf()), g_ctx->PSSetSamplers(0, 1, g_smp.GetAddressOf());
    g_ctx->RSSetState(g_rs.Get()), g_ctx->OMSetDepthStencilState(g_ds.Get(), 0), g_ctx->OMSetBlendState(g_over.Get(), bf, 0xFFFFFFFF);
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->PSSetShaderResources(0, 2, none), g_ctx->VSSetShaderResources(0, 2, none);
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_ctx->PSSetShaderResources(0, 2, v), g_ctx->VSSetShaderResources(0, 2, v);
    if (puffs && game) {
        const D3D11_RECT all = {0, 0, W, H};
        g_ctx->RSSetScissorRects(1, &all);
        g_ctx->VSSetShader(g_vsPuff.Get(), nullptr, 0), g_ctx->PSSetShader(g_psPuff.Get(), nullptr, 0);
        g_ctx->Draw(static_cast<UINT>(puffs) * 6, 0);
    }
    const D3D11_RECT r = {static_cast<LONG>(std::max(0.f, x0)), static_cast<LONG>(std::max(0.f, y0)), static_cast<LONG>(std::min(Wf, x1)), static_cast<LONG>(std::min(Hf, y1))};
    if (r.right > r.left && r.bottom > r.top) {
        g_ctx->RSSetScissorRects(1, &r);
        g_ctx->VSSetShader(g_vsFull.Get(), nullptr, 0), g_ctx->PSSetShader(g_psAir.Get(), nullptr, 0);
        g_ctx->Draw(3, 0);
    }
    g_ctx->PSSetShaderResources(0, 2, none), g_ctx->VSSetShaderResources(0, 2, none);
}
}  // namespace sf::gfx::air
