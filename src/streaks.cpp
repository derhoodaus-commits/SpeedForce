// SpeedForce - the streaks behind the runner: see streaks.h.
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "streaks.h"
#include "tone.h"

namespace sf {
void log(const char* fmt, ...);
}

namespace sf::gfx::streaks {
using Microsoft::WRL::ComPtr;

void History::push(const Frame& f) {
    if (f.held) return;
    if (n > 0) {
        const int last = (head - 1 + kHist) % kHist;
        const double dt = f.t - t[last];
        if (dt < 0.004) return;  // the same tick twice
        const float* a = p[last][bChest];
        const float* b = f.bone[bChest];
        const float d = std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
        if (dt > 1.0 || d > 400.f * static_cast<float>(dt) + 3.f) clear();  // a teleport or a long pause: no streak across it
        // at a walk a sample every 10 cm is plenty: the ring then holds 12 m of path and more (the speedster's walking
        // pace, where the streaks stay for seconds), and at a run every tick is further apart than that anyway
        // (the place where a run-up ended has to be in it: its streaks reach up to there)
        else if (d < 0.10f && dt < 0.10 && !(f.dash > 0 && f.dashAge > 0 && dt >= f.dashAge - 0.002)) return;
    }
    memcpy(p[head], f.bone, sizeof(f.bone));
    t[head] = f.t;
    for (int c = 0; c < 3; c++) wn[head][c] = f.wall > 0.1f ? f.wallN[c] : 0.f;
    ws[head] = f.wallP[0] * wn[head][0] + f.wallP[1] * wn[head][1] + f.wallP[2] * wn[head][2];
    head = (head + 1) % kHist;
    if (n < kHist) n++;
}

namespace {
constexpr float kMaxAge = 1.0f;  // s: nothing older is drawn
constexpr float kNear = 0.30f;   // m in front of the camera

struct Vtx {
    float x, y;       // clip space
    float uq, q;      // strands: across (-1..1) times q, and q (the half width), so the profile stays straight on a taper
    float col[4];     // the halo's colour and strength
    float core[4];    // the core's colour and strength
    float sharp, cover;  // how thin the core is; how much the halo covers what is behind it
    float z;             // metres before the camera: his body hides what is behind it
};

const char kShader[] = R"(
struct VI { float2 pos : POSITION; float2 uq : TEXCOORD0; float4 col : COLOR0; float4 core : COLOR1; float3 misc : TEXCOORD1; };
Texture2D<float> tBody : register(t0);
float seen(float4 pos, float z) {
    float d = tBody.Load(int3(pos.xy, 0)) - z;
    // seen from behind they run between the camera and his back: where they cross him they are thin, so that he is seen
    float over = 0;
    static const float2 tap[8] = {float2(5, 0), float2(-5, 0), float2(0, 5), float2(0, -5), float2(9, 9), float2(-9, 9), float2(9, -9), float2(-9, -9)};
    for (int i = 0; i < 8; i++) {
        float b = tBody.Load(int3(pos.xy + tap[i], 0));
        over += b < 400 ? smoothstep(0.15, 0.9, b - z) : 0;
    }
    return smoothstep(-0.16, -0.02, d) * (1 - 0.80 * over / 8);
}
struct VO { float4 pos : SV_Position; float2 uq : TEXCOORD0; float4 col : COLOR0; float4 core : COLOR1; float3 misc : TEXCOORD1; };
VO VS(VI i) {
    VO o;
    o.pos = float4(i.pos, 0, 1);
    o.uq = i.uq; o.col = i.col; o.core = i.core; o.misc = i.misc;
    return o;
}
float4 PSStrand(VO i) : SV_Target {
    float u = i.uq.x / max(i.uq.y, 1e-4);
    float p2 = u * u;
    float halo = max(exp(-p2 * 4.6) - 0.0101, 0);
    float core = exp(-p2 * i.misc.x) * saturate(1 - p2);
    float3 c = i.col.rgb * (halo * i.col.a) + i.core.rgb * (core * i.core.a);
    float a = saturate(halo * i.col.a * i.misc.y + core * i.core.a * 0.9);
    return float4(c, a) * seen(i.pos, i.misc.z);
}
float4 PSGlow(VO i) : SV_Target {
    float r2 = dot(i.uq, i.uq);
    float g = max(exp(-r2 * 3.5) - 0.0302, 0);
    return float4(i.col.rgb * (g * i.col.a), saturate(g * i.col.a * i.misc.y));
}
)";

constexpr float kHips = 0.95f;  // how high his hips are above the road while he runs
struct Strand {
    int bone = 0;
    float oR = 0, oU = 0;        // where it leaves the body: metres right of and above the anchor
    float lat = 0, h = 0.9f;     // its lane behind him: metres right of the line his hips went along, and above the road
    float join = 2;              // over how many metres it goes from the body into its lane
    float width = 0.06f;         // the whole ribbon, metres
    float halo[3] = {}, core[3] = {};
    float haloK = 0.5f, coreK = 0.8f, sharp = 40, cover = 0.25f;
    float wobA = 0, wobK = 0, wobP = 0, wobW = 1;  // a slow sway along it, drifting back slowly
    float patK = 0, patP = 0;            // lighter and darker stretches along it
    float lenK = 1;                      // its share of the full length
    int kind = 0;                        // 0 a fine strand, 1 a broad soft band, 2 haze: the glow around the bundle
};
std::vector<Strand> g_strands;
float g_night = 0;
float g_dark = 0;  // tone::dark of the trail's colour
int g_nFine = 0, g_nBand = 0;

ComPtr<ID3D11Device> g_dev;
ComPtr<ID3D11DeviceContext> g_ctx;
ComPtr<ID3D11VertexShader> g_vs;
ComPtr<ID3D11PixelShader> g_psStrand, g_psGlow;
ComPtr<ID3D11InputLayout> g_layout;
ComPtr<ID3D11Buffer> g_vb;
ComPtr<ID3D11BlendState> g_blend;
ComPtr<ID3D11RasterizerState> g_raster;
ComPtr<ID3D11DepthStencilState> g_depth;
constexpr int kMaxVerts = 48000;
std::vector<Vtx> g_v;
bool g_ok = false;
int g_verts = 0;

uint32_t g_seed = 0x51F0A2C7u;
float rnd() {
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return (g_seed & 0xFFFFFF) / 16777216.f;
}
float rnd(float a, float b) { return a + (b - a) * rnd(); }
float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
float sstep(float v) {
    v = clamp01(v);
    return v * v * (3 - 2 * v);
}

int sideOf(int bone) {
    switch (bone) {
    case bLArm: case bLFore: case bLHand: case bLThigh: case bLCalf: case bLFoot: return -1;
    case bRArm: case bRFore: case bRHand: case bRThigh: case bRCalf: case bRFoot: return 1;
    default: return 0;
    }
}

// The bundle. The same every time (a fixed seed), so nothing about it changes from frame to frame: only the body
// moves. Three kinds lie over each other, as in the pictures the player sent: many fine strands with a hot core, fewer
// broad soft bands under them, and a faint haze around it all.
//
// Since 1.0.0 they neither sink nor fan out (user, 2026-12-26: "at the height of the body for the whole length ... as narrow as
// right behind the figure"): each strand has its own lane in a tube as high and as broad as he is, and keeps it to the end.
void baseShape(Strand& s, bool lowOnly) {
    const int sd = sideOf(s.bone);
    const bool leg = s.bone == bLFoot || s.bone == bRFoot || s.bone == bLCalf || s.bone == bRCalf || s.bone == bLThigh || s.bone == bRThigh;
    s.oR = rnd(-0.07f, 0.07f);
    s.oU = rnd(-0.05f, 0.09f);
    // the lane: on its own side for the most part, at about the height of the bone it comes from, never near the road
    static const float kHigh[kBones] = {1.60f, 1.46f, 1.28f, 0.98f, 1.36f, 1.18f, 1.02f, 1.36f, 1.18f, 1.02f, 0.80f, 0.56f, 0.40f, 0.80f, 0.56f, 0.40f};
    const float half = s.bone == bHead || s.bone == bNeck ? 0.09f : leg ? 0.17f : 0.25f;
    s.lat = sd == 0 ? rnd(-half, half) : sd * rnd(-0.25f, 1.f) * half;
    s.h = std::min(1.62f, std::max(lowOnly ? 0.55f : 0.34f, kHigh[s.bone] + rnd(-0.14f, 0.14f)));
    s.join = rnd(1.4f, 3.2f);
    s.wobA = rnd(0.008f, 0.030f);
    s.wobK = rnd(0.35f, 1.1f);
    s.wobP = rnd(0.f, 6.28f);
    s.wobW = rnd(0.7f, 2.2f);
    s.patK = rnd(0.5f, 1.6f);
    s.patP = rnd(0.f, 6.28f);
    s.lenK = rnd(0.55f, 1.f);
}
void makeStrands() {
    g_strands.clear();
    g_seed = 0x51F0A2C7u;
    static const int order[] = {bLFoot, bRFoot, bPelvis, bLCalf, bRCalf, bChest, bLHand, bRHand, bLThigh, bRThigh, bLFoot, bRFoot};
    const int nOrder = static_cast<int>(sizeof(order) / sizeof(order[0]));
    static const int extra[] = {bLFore, bRFore, bLArm, bRArm, bHead, bPelvis, bChest, bLCalf, bRCalf};
    // ---- the fine ones
    g_nFine = 72;
    for (int i = 0; i < g_nFine; i++) {
        Strand s;
        s.bone = i % 4 == 3 ? extra[(i / 4) % 9] : order[i % nOrder];
        baseShape(s, false);
        const int kind = i % 10;
        if (kind == 0 || kind == 5 || kind == 2) {  // hot: gold with an almost white core
            s.halo[0] = 1.f, s.halo[1] = 0.56f, s.halo[2] = 0.10f;
            s.core[0] = 1.f, s.core[1] = 0.97f, s.core[2] = 0.78f;
            s.haloK = 0.62f, s.coreK = 1.15f, s.sharp = 34.f;
            s.width = rnd(0.16f, 0.26f);
        } else if (kind == 3 || kind == 7 || kind == 9) {  // deep: red-orange, thin
            s.halo[0] = 1.f, s.halo[1] = 0.17f, s.halo[2] = 0.02f;
            s.core[0] = 1.f, s.core[1] = 0.52f, s.core[2] = 0.13f;
            s.haloK = 0.52f, s.coreK = 0.80f, s.sharp = 48.f;
            s.width = rnd(0.09f, 0.16f);
        } else {  // orange
            s.halo[0] = 1.f, s.halo[1] = 0.36f, s.halo[2] = 0.04f;
            s.core[0] = 1.f, s.core[1] = 0.80f, s.core[2] = 0.32f;
            s.haloK = 0.56f, s.coreK = 0.95f, s.sharp = 40.f;
            s.width = rnd(0.11f, 0.20f);
        }
        s.cover = 0.75f;
        g_strands.push_back(s);
    }
    // ---- the bands: broad and soft, no sharp core
    g_nBand = 18;
    for (int i = 0; i < g_nBand; i++) {
        Strand s;
        s.kind = 1;
        s.bone = order[(i * 5 + 2) % nOrder];
        baseShape(s, true);
        const bool red = i % 3 == 1;
        s.halo[0] = 1.f, s.halo[1] = red ? 0.20f : 0.38f, s.halo[2] = red ? 0.02f : 0.05f;
        s.core[0] = 1.f, s.core[1] = red ? 0.45f : 0.66f, s.core[2] = red ? 0.08f : 0.18f;
        s.haloK = rnd(0.20f, 0.30f), s.coreK = rnd(0.16f, 0.28f), s.sharp = 7.f;
        s.cover = 0.65f;
        s.width = rnd(0.20f, 0.34f);
        s.wobA *= 0.6f;
        g_strands.push_back(s);
    }
    // ---- the haze: very broad and faint
    static const int hazeBone[] = {bPelvis, bLFoot, bRFoot, bChest, bPelvis, bLCalf, bRCalf};
    for (int i = 0; i < 7; i++) {
        Strand s;
        s.kind = 2;
        s.bone = hazeBone[i];
        baseShape(s, true);
        s.lat *= 0.5f;
        s.h = rnd(0.75f, 1.20f);
        s.halo[0] = 1.f, s.halo[1] = 0.30f, s.halo[2] = 0.03f;
        s.haloK = rnd(0.12f, 0.19f), s.coreK = 0.f, s.sharp = 8.f;
        s.cover = 0.55f;
        s.width = rnd(0.55f, 0.80f);
        s.lenK = rnd(0.6f, 0.9f);
        s.wobA = 0;
        g_strands.push_back(s);
    }
}

void cr(const float* p0, const float* p1, const float* p2, const float* p3, float u, float* out) {
    const float u2 = u * u, u3 = u2 * u;
    for (int k = 0; k < 3; k++)
        out[k] = 0.5f * ((2 * p1[k]) + (-p0[k] + p2[k]) * u + (2 * p0[k] - 5 * p1[k] + 4 * p2[k] - p3[k]) * u2 + (-p0[k] + 3 * p1[k] - 3 * p2[k] + p3[k]) * u3);
}

struct Pt {
    float z;
    float sx, sy, hw, a, x;  // on screen, the half width in pixels, the strength, how far along (0..1)
    bool ok;
};

void quad(const Pt& A, const float na[2], const Pt& B, const float nb[2], const Strand& s, float W, float H) {
    if (g_v.size() + 6 > static_cast<size_t>(kMaxVerts)) return;
    const auto vtx = [&](const Pt& p, const float n[2], float u) {
        Vtx v;
        const float px = p.sx + n[0] * p.hw * u, py = p.sy + n[1] * p.hw * u;
        v.x = px / W * 2 - 1;
        v.y = 1 - py / H * 2;
        v.uq = u * p.hw;
        v.q = p.hw;
        v.col[0] = s.halo[0], v.col[1] = s.halo[1] * (1.f - 0.40f * p.x), v.col[2] = s.halo[2] * (1.f - 0.5f * p.x);
        v.col[3] = s.haloK * p.a;
        v.core[0] = s.core[0], v.core[1] = s.core[1] * (1.f - 0.22f * p.x), v.core[2] = s.core[2] * (1.f - 0.45f * p.x);
        v.core[3] = s.coreK * p.a * (1.f - 0.45f * p.x);
        tone::warm(v.col[0], v.col[1], v.col[2], tone::kTrail), tone::warm(v.core[0], v.core[1], v.core[2], tone::kTrail);
        if (g_dark > 0 && s.kind == 0 && (&s - g_strands.data()) % (g_night > 0.5f ? 4 : 3) == 0)  // of a dark trail every third strand is pale: by night it would be gone (then fewer, but paler)
            for (float& c : v.core) c += &c == v.core + 3 ? 0.f : (0.40f + 0.20f * g_night - c) * 0.75f * g_dark;
        v.sharp = s.sharp;
        v.cover = s.cover + (1.25f - s.cover) * g_dark;  // a dark colour covers what a bright one lights
        v.z = p.z;
        return v;
    };
    const Vtx a0 = vtx(A, na, -1), a1 = vtx(A, na, 1), b0 = vtx(B, nb, -1), b1 = vtx(B, nb, 1);
    g_v.push_back(a0), g_v.push_back(a1), g_v.push_back(b0);
    g_v.push_back(b0), g_v.push_back(a1), g_v.push_back(b1);
}

void sprite(float sx, float sy, float r, const float rgb[3], float a, float cover, float W, float H) {
    if (r < 2 || a < 0.004f || g_v.size() + 6 > static_cast<size_t>(kMaxVerts)) return;
    const auto vtx = [&](float u, float w) {
        Vtx v = {};
        v.x = (sx + u * r) / W * 2 - 1;
        v.y = 1 - (sy + w * r) / H * 2;
        v.uq = u, v.q = w;
        v.col[0] = rgb[0], v.col[1] = rgb[1], v.col[2] = rgb[2], v.col[3] = a;
        tone::warm(v.col[0], v.col[1], v.col[2], tone::kTrail);
        v.cover = cover + (1.25f - cover) * g_dark;
        return v;
    };
    const Vtx v0 = vtx(-1, -1), v1 = vtx(1, -1), v2 = vtx(-1, 1), v3 = vtx(1, 1);
    g_v.push_back(v0), g_v.push_back(v1), g_v.push_back(v2);
    g_v.push_back(v2), g_v.push_back(v1), g_v.push_back(v3);
}
}  // namespace

bool init(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    shutdown();
    g_dev = dev, g_ctx = ctx;
    // the shader compiler comes with Windows; it is looked up here rather than linked, so the mod still loads without it
    HMODULE dll = LoadLibraryW(L"d3dcompiler_47.dll");
    const auto d3dCompile = dll ? reinterpret_cast<decltype(&D3DCompile)>(GetProcAddress(dll, "D3DCompile")) : nullptr;
    if (!d3dCompile) return log("streaks: no shader compiler (d3dcompiler_47.dll)"), false;
    ComPtr<ID3DBlob> vs, ps1, ps2, err;
    const auto compile = [&](const char* entry, const char* target, ComPtr<ID3DBlob>& out) {
        err.Reset();
        const HRESULT hr = d3dCompile(kShader, sizeof(kShader) - 1, "streaks", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &err);
        if (FAILED(hr)) log("streaks: shader %s did not compile (%08lx): %s", entry, hr, err ? static_cast<const char*>(err->GetBufferPointer()) : "");
        return SUCCEEDED(hr);
    };
    if (!compile("VS", "vs_4_0", vs) || !compile("PSStrand", "ps_4_0", ps1) || !compile("PSGlow", "ps_4_0", ps2)) return false;
    static const D3D11_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    HRESULT hr;
    if (FAILED(hr = dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_vs)) ||
        FAILED(hr = dev->CreatePixelShader(ps1->GetBufferPointer(), ps1->GetBufferSize(), nullptr, &g_psStrand)) ||
        FAILED(hr = dev->CreatePixelShader(ps2->GetBufferPointer(), ps2->GetBufferSize(), nullptr, &g_psGlow)) ||
        FAILED(hr = dev->CreateInputLayout(il, 5, vs->GetBufferPointer(), vs->GetBufferSize(), &g_layout)))
        return log("streaks: no shaders (%08lx)", hr), false;
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = kMaxVerts * sizeof(Vtx);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(hr = dev->CreateBuffer(&bd, nullptr, &g_vb))) return log("streaks: no vertex buffer (%08lx)", hr), false;
    // premultiplied: the colour is added, and the alpha says how much of what is behind it is covered
    D3D11_BLEND_DESC bl = {};
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    D3D11_RASTERIZER_DESC rs = {};
    rs.FillMode = D3D11_FILL_SOLID;
    rs.CullMode = D3D11_CULL_NONE;
    rs.DepthClipEnable = FALSE;
    D3D11_DEPTH_STENCIL_DESC ds = {};
    ds.DepthEnable = FALSE;
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    ds.DepthFunc = D3D11_COMPARISON_ALWAYS;
    if (FAILED(hr = dev->CreateBlendState(&bl, &g_blend)) || FAILED(hr = dev->CreateRasterizerState(&rs, &g_raster)) ||
        FAILED(hr = dev->CreateDepthStencilState(&ds, &g_depth)))
        return log("streaks: no render states (%08lx)", hr), false;
    makeStrands();
    g_v.reserve(kMaxVerts);
    g_ok = true;
    log("streaks: ready, %d strands", static_cast<int>(g_strands.size()));
    return true;
}

void shutdown() {
    g_ok = false;
    g_vs.Reset(), g_psStrand.Reset(), g_psGlow.Reset(), g_layout.Reset(), g_vb.Reset(), g_blend.Reset(), g_raster.Reset(), g_depth.Reset();
    g_ctx.Reset(), g_dev.Reset();
    tone::release();
}

int lastVerts() { return g_verts; }

void draw(const Frame& f, const Options& o, const History& h, float I, int W, int H, ID3D11ShaderResourceView* body) {
    g_verts = 0;
    if (!g_ok || !f.haveCam || h.n < 3 || W < 8 || H < 8) return;
    // In the slowed world on his own clock he goes at a person's pace, where the streaks for speed are not there yet. There
    // they hang on every step of his: by the way he really went in the last half second, soft in, slow out.
    static float walkK = 0, walkV = 0;
    static double walkT = 0;
    {
        const int i0 = (h.head - 1 + kHist) % kHist;
        const float wdt = clamp01(static_cast<float>(f.t - walkT));
        walkT = f.t;
        float way = 0;
        double since = 0;
        for (int j = 1; j < h.n && since < 0.5; j++) {
            const int a = (i0 - j + 1 + 2 * kHist) % kHist, b = (i0 - j + 2 * kHist) % kHist;
            const float dx = h.p[a][bPelvis][0] - h.p[b][bPelvis][0], dy = h.p[a][bPelvis][1] - h.p[b][bPelvis][1];
            way += std::sqrt(dx * dx + dy * dy);
            since = f.t - h.t[b];
        }
        const float v = since > 0.05 ? way / static_cast<float>(std::max(since, 0.5)) : 0.f;
        walkV += (v - walkV) * std::min(1.f, wdt * (v > walkV ? 6.f : 1.2f));
        const float slowK = f.speedster && f.slow < 0.97f ? clamp01((1.f - f.slow) * 1.6f) : 0.f;
        const float to = slowK * sstep((v - 0.35f) / 0.9f);
        walkK += (to - walkK) * std::min(1.f, wdt * (to > walkK ? 5.f : 0.9f));
        if (slowK <= 0.f) walkK = 0;
    }
    const float slowBright = walkK * o.slowTrail;
    const bool dash = f.dash > f.kmh;  // the run-up of an attack: as fast as at the highest level, over before one has seen it
    const float kmh = dash ? f.dash : f.kmh;
    // It stands whole behind him for a quarter of a second, says where he came from, then gets thin and frays
    const float stay = dash ? 1.f - sstep((f.dashAge - 0.24f) / 0.46f) : 1.f, fray = dash ? sstep((f.dashAge - 0.20f) / 0.45f) : 0.f;
    const float speedK = std::max(sstep((kmh - 25.f) / 95.f), slowBright);
    if (speedK < 0.004f) return;

    // ---- the path, the newest sample first
    static int ix[kHist];
    static float C[kHist][3], D[kHist], Fw[kHist][2], age[kHist];
    int N = 0;
    // in the slowed world (the speedster) the streaks hang in the air for longer, as everything else does
    const float maxAge = kMaxAge / std::min(1.f, std::max(0.2f, f.slow));
    const double t0 = h.t[(h.head - 1 + kHist) % kHist];
    int stood = -1;
    float stoodFor = 0;
    for (int j = 0; j < h.n; j++) {
        const int i = (h.head - 1 - j + 2 * kHist) % kHist;
        const float a = static_cast<float>(t0 - h.t[i]);
        if (a > maxAge) break;
        if (dash && a < f.dashAge - 0.005f) { stood = i, stoodFor = a; continue; }
        if (N == 0 && stood >= 0) ix[N] = stood, age[N] = stoodFor, N++;  // where he came to a stand: without it the streaks began metres behind him
        ix[N] = i, age[N] = a;
        N++;
    }
    if (N < 3) return;
    for (int j = 0; j < N; j++) {
        memcpy(C[j], h.p[ix[j]][bChest], sizeof(float) * 3);
    }
    D[0] = 0;
    for (int j = 1; j < N; j++) {
        const float dx = C[j][0] - C[j - 1][0], dy = C[j][1] - C[j - 1][1], dz = C[j][2] - C[j - 1][2];
        D[j] = D[j - 1] + std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    // which way the body was heading at each sample (where it did not move: as the sample before)
    float last[2] = {f.fwd[0], f.fwd[1]};
    {
        const float l = std::sqrt(last[0] * last[0] + last[1] * last[1]);
        if (l > 1e-3f) last[0] /= l, last[1] /= l;
        else last[0] = 0, last[1] = 1;
    }
    for (int j = 0; j < N; j++) {
        const float* a = C[std::max(j - 1, 0)];
        const float* b = C[std::min(j + 1, N - 1)];
        const float vx = a[0] - b[0], vy = a[1] - b[1];
        const float l = std::sqrt(vx * vx + vy * vy);
        if (l > 0.05f) last[0] = vx / l, last[1] = vy / l;
        Fw[j][0] = last[0], Fw[j][1] = last[1];
    }
    // What the lanes are measured from: the road, or the front of a house he runs up. U: off it; R: along it to his right.
    static float U[kHist][3], R[kHist][3];
    for (int j = 0; j < N; j++) {
        const float* w = h.wn[ix[j]];
        const bool wall = w[0] * w[0] + w[1] * w[1] + w[2] * w[2] > 0.5f;
        U[j][0] = wall ? w[0] : 0.f, U[j][1] = wall ? w[1] : 0.f, U[j][2] = wall ? w[2] : 1.f;
        R[j][0] = Fw[j][1], R[j][1] = -Fw[j][0], R[j][2] = 0;
        if (wall) {
            const float *a = C[std::max(j - 1, 0)], *b = C[std::min(j + 1, N - 1)];
            const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
            float r[3] = {d[1] * w[2] - d[2] * w[1], d[2] * w[0] - d[0] * w[2], d[0] * w[1] - d[1] * w[0]};
            const float l = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
            if (l > 0.03f) R[j][0] = r[0] / l, R[j][1] = r[1] / l, R[j][2] = r[2] / l;
            else if (j > 0) memcpy(R[j], R[j - 1], sizeof(R[j]));
        }
    }
    const float top = clamp01((kmh - 40.f) / 260.f);
    float L = (3.5f + 30.f * top + 14.f * clamp01((kmh - 300.f) / 200.f)) * (0.75f + 0.25f * I) * o.trailLength;
    if (slowBright > 0.f && kmh < 60.f) L = std::max(L * sstep((kmh - 25.f) / 35.f), (3.4f + 1.5f * std::min(walkV, 7.f)) * o.trailLength);
    if (dash) L = std::min(L, f.dashLen + 0.3f);
    L = std::min(L, D[N - 1]);
    if (L < 0.25f) return;
    const float k = H * 0.5f / std::max(0.05f, f.tanHalfFov);
    const float Wf = static_cast<float>(W), Hf = static_cast<float>(H);
    const float bright = speedK * o.trailBright * (0.62f + 0.38f * I) * (dash ? (0.35f + 0.65f * clamp01(f.dash / 200.f)) * stay : 1.f);
    const auto project = [&](const float p[3], float& sx, float& sy, float& z) {
        const float d[3] = {p[0] - f.cam[0], p[1] - f.cam[1], p[2] - f.cam[2]};
        z = d[0] * f.fwd[0] + d[1] * f.fwd[1] + d[2] * f.fwd[2];
        if (z < kNear) return false;
        sx = Wf * 0.5f + (d[0] * f.right[0] + d[1] * f.right[1] + d[2] * f.right[2]) / z * k;
        sy = Hf * 0.5f - (d[0] * f.up[0] + d[1] * f.up[1] + d[2] * f.up[2]) / z * k;
        return true;
    };

    // A walker's feet and hands go back and forth over nearly the same place: a strand that followed them would be a tangle.
    // In the slowed world the path of every bone is evened out, the more the further it lies behind him.
    static float even[kHist][kBones][3];
    const float evenK = clamp01(slowBright * 2.f) * (1.f - sstep((kmh - 25.f) / 35.f));
    if (evenK > 0.01f) {
        for (int j = 0; j < N; j++) {
            const int r = std::min(9, std::min(j, N - 1 - j) + (j > 0 ? 1 : 0)), a = std::max(0, j - r), b = std::min(N - 1, j + r);
            for (int q = 0; q < kBones; q++) {
                float sum[3] = {};
                for (int m = a; m <= b; m++)
                    for (int c = 0; c < 3; c++) sum[c] += h.p[ix[m]][q][c];
                for (int c = 0; c < 3; c++) even[j][q][c] = h.p[ix[j]][q][c] + (sum[c] / (b - a + 1) - h.p[ix[j]][q][c]) * evenK;
            }
        }
    }
    // the line his hips went along, without the up and down of the steps: the lanes lie along it
    static float mid[kHist][3];
    for (int j = 0; j < N; j++) {
        static const float kw[4] = {0.28f, 0.22f, 0.10f, 0.04f};
        const int r = std::min(3, std::min(j, N - 1 - j));
        float sum[3] = {}, w = 0;
        for (int m = -r; m <= r; m++) {
            const float q = kw[m < 0 ? -m : m];
            for (int c = 0; c < 3; c++) sum[c] += q * h.p[ix[j + m]][bPelvis][c];
            w += q;
        }
        for (int c = 0; c < 3; c++) mid[j][c] = sum[c] / w;
    }
    const auto boneAt = [&](int j, int q) -> const float* { return evenK > 0.01f ? even[j][q] : h.p[ix[j]][q]; };

    g_v.clear();
    g_dark = tone::dark(tone::kTrail), g_night = tone::night();
    // ---- the glow at the body (under the strands)
    if (o.trailGlow) {
        float sx, sy, z;
        float hip[3];
        memcpy(hip, f.bone[bPelvis], sizeof(hip));
        if (project(hip, sx, sy, z) && z > 0.8f) {
            static const float c1[3] = {1.f, 0.42f, 0.05f};
            sprite(sx, sy, 1.25f * k / z, c1, 0.40f * bright, 0.25f, Wf, Hf);
        }
        const float* hb = f.bone[bPelvis];
        const float up0 = -0.35f;
        const float bk[3] = {U[0][1] * R[0][2] - U[0][2] * R[0][1], U[0][2] * R[0][0] - U[0][0] * R[0][2], U[0][0] * R[0][1] - U[0][1] * R[0][0]};  // forward
        float low[3] = {hb[0] - bk[0] * 0.5f + U[0][0] * up0, hb[1] - bk[1] * 0.5f + U[0][1] * up0, hb[2] - bk[2] * 0.5f + U[0][2] * up0};
        if (project(low, sx, sy, z) && z > 0.8f) {
            static const float c2[3] = {1.f, 0.62f, 0.16f};
            sprite(sx, sy, 0.95f * k / z, c2, 0.32f * bright, 0.25f, Wf, Hf);
        }
    }
    const int nGlow = static_cast<int>(g_v.size());

    // ---- the strands
    const int M = o.quality <= 1 ? 34 : o.quality == 2 ? 50 : 64;
    const int nFine = o.quality <= 1 ? 28 : o.quality == 2 ? 50 : g_nFine;
    const int nBand = o.quality <= 1 ? 8 : o.quality == 2 ? 13 : g_nBand;
    const float tNow = static_cast<float>(std::fmod(t0, 1000.0));
    static Pt pts[72];
    for (size_t sn = 0; sn < g_strands.size(); sn++) {
        // the haze first, then the bands, the fine strands on top of both
        const size_t nHaze = g_strands.size() - g_nFine - g_nBand;
        const size_t si = sn < nHaze ? g_nFine + g_nBand + sn : sn < nHaze + g_nBand ? g_nFine + (sn - nHaze) : sn - nHaze - g_nBand;
        const Strand& s = g_strands[si];
        const int own = static_cast<int>(si) - (s.kind == 0 ? 0 : s.kind == 1 ? g_nFine : g_nFine + g_nBand);
        if (own >= (s.kind == 0 ? nFine : s.kind == 1 ? nBand : o.quality <= 1 ? 4 : 7)) continue;
        if (f.wall > 0.1f && own % 5 > 2) continue;  // on a wall the camera looks along them: fewer, so that his legs and the front are seen
        const float Ls = L * s.lenK;
        int j = 0;
        for (int m = 0; m < M; m++) {
            Pt& P = pts[m];
            P.ok = false;
            const float x = static_cast<float>(m) / (M - 1);
            const float d = Ls * std::pow(x, 1.8f);
            while (j + 2 < N && D[j + 1] <= d) j++;
            const float seg = D[j + 1] - D[j];
            const float u = seg > 1e-4f ? clamp01((d - D[j]) / seg) : 0.f;
            const int j0 = std::max(j - 1, 0), j3 = std::min(j + 2, N - 1);
            float B[3];
            cr(boneAt(j0, s.bone), boneAt(j, s.bone), boneAt(j + 1, s.bone), boneAt(j3, s.bone), u, B);
            const float a = age[j] + (age[j + 1] - age[j]) * u;
            const float in = sstep(d / s.join);  // 0 at the body, 1 in its lane
            const float sway = s.wobA * std::sin(s.wobP + d * s.wobK + tNow * s.wobW) * sstep(d / 2.f);
            const float frR = fray > 0.f ? fray * 0.13f * std::sin(s.wobP * 5.f + d * (2.1f + s.wobK * 3.f)) * sstep(d / 0.8f) : 0.f;
            const float frU = fray > 0.f ? fray * 0.10f * std::sin(s.wobP * 9.f + d * (2.9f + s.wobK * 2.f)) : 0.f;
            float Q[3];
            cr(mid[j0], mid[j], mid[j + 1], mid[j3], u, Q);
            const float right = s.oR * (1.f - in) + s.lat * in + sway + frR, over = s.oU * (1.f - in) + (s.h - kHips) * in + 0.6f * sway + frU;
            float p[3];
            for (int c = 0; c < 3; c++)
                p[c] = B[c] + (Q[c] - B[c]) * in + (R[j][c] + (R[j + 1][c] - R[j][c]) * u) * right + (U[j][c] + (U[j + 1][c] - U[j][c]) * u) * over;
            float z;
            if (!project(p, P.sx, P.sy, z)) continue;
            const float wm = s.width * o.trailWidth * (0.70f + 0.30f * sstep(d / 0.8f)) * (1.f - 0.30f * x) * (1.f - 0.62f * fray);
            float hw = 0.5f * wm * k / z;
            float al = bright * sstep(d / (s.kind == 0 ? 0.45f : dash ? 0.7f : 1.8f)) * std::pow(1.f - x, 1.25f) * clamp01((maxAge - a) / 0.25f) * sstep((z - 0.35f) / 1.1f) *
                       (0.76f + 0.24f * std::sin(s.patP + d * s.patK + tNow * 0.9f));
            // on a wall he is seen from below, through the whole length of his own trail: it comes up to full light only behind his feet
            if (f.wall > 0.1f) al *= ((s.kind == 0 ? 0.30f : 0.10f) + (s.kind == 0 ? 0.70f : 0.90f) * sstep((d - 1.2f) / 5.0f)) * sstep((z - 0.8f) / 2.6f);  // (and none right in the lens)
            const float hwMax = (s.kind == 2 ? 0.34f : s.kind == 1 ? 0.17f : 0.085f) * std::max(1.f, o.trailWidth) * Hf;
            if (hw > hwMax) al *= hwMax / hw, hw = hwMax;  // what comes close to the lens gets soft and faint, not huge
            if (hw < 1.0f) al *= hw, hw = 1.0f;            // and what is far away fades rather than flickers as a hair
            P.hw = hw, P.a = al, P.x = x, P.z = z;
            P.ok = al > 0.003f || m == 0;
        }
        // ribbons between the points that are in front of the camera; the cross direction is shared at each joint
        float nrm[72][2];
        for (int m = 0; m < M; m++) {
            const int a = m > 0 && pts[m - 1].ok ? m - 1 : m, b = m + 1 < M && pts[m + 1].ok ? m + 1 : m;
            float tx = pts[b].sx - pts[a].sx, ty = pts[b].sy - pts[a].sy;
            const float l = std::sqrt(tx * tx + ty * ty);
            if (l > 1e-3f) tx /= l, ty /= l;
            else tx = 0, ty = 1;
            nrm[m][0] = -ty, nrm[m][1] = tx;
        }
        for (int m = 0; m + 1 < M; m++) {
            const Pt &A = pts[m], &Bp = pts[m + 1];
            if (!A.ok || !Bp.ok) continue;
            // wholly off the picture: skip
            const float pad = std::max(A.hw, Bp.hw);
            if ((A.sx < -pad && Bp.sx < -pad) || (A.sx > Wf + pad && Bp.sx > Wf + pad) || (A.sy < -pad && Bp.sy < -pad) || (A.sy > Hf + pad && Bp.sy > Hf + pad)) continue;
            quad(A, nrm[m], Bp, nrm[m + 1], s, Wf, Hf);
        }
    }
    const int nAll = static_cast<int>(g_v.size());
    g_verts = nAll;
    if (nAll == 0) return;

    D3D11_MAPPED_SUBRESOURCE map;
    if (FAILED(g_ctx->Map(g_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return;
    memcpy(map.pData, g_v.data(), nAll * sizeof(Vtx));
    g_ctx->Unmap(g_vb.Get(), 0);
    const D3D11_VIEWPORT vp = {0, 0, Wf, Hf, 0, 1};
    const UINT stride = sizeof(Vtx), offset = 0;
    const float bf[4] = {0, 0, 0, 0};
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->RSSetState(g_raster.Get());
    g_ctx->OMSetBlendState(g_blend.Get(), bf, 0xFFFFFFFF);
    g_ctx->OMSetDepthStencilState(g_depth.Get(), 0);
    g_ctx->IASetInputLayout(g_layout.Get());
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->IASetVertexBuffers(0, 1, g_vb.GetAddressOf(), &stride, &offset);
    g_ctx->VSSetShader(g_vs.Get(), nullptr, 0);
    g_ctx->GSSetShader(nullptr, nullptr, 0);
    g_ctx->HSSetShader(nullptr, nullptr, 0);
    g_ctx->DSSetShader(nullptr, nullptr, 0);
    g_ctx->PSSetShaderResources(0, 1, &body);
    if (nGlow > 0) {
        g_ctx->PSSetShader(g_psGlow.Get(), nullptr, 0);
        g_ctx->Draw(nGlow, 0);
    }
    if (nAll > nGlow) {
        g_ctx->PSSetShader(g_psStrand.Get(), nullptr, 0);
        g_ctx->Draw(nAll - nGlow, nGlow);
    }
    ID3D11ShaderResourceView* none = nullptr;
    g_ctx->PSSetShaderResources(0, 1, &none);
}

}  // namespace sf::gfx::streaks
