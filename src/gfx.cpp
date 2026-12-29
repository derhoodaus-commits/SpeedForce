// SpeedForce's own drawing layer: see gfx.h.
#include <windows.h>
#include <objbase.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <d2d1_1.h>
#include <d2d1_1helper.h>
#include <dwrite.h>
#include <dcomp.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include "worker.h"
#include "gfx.h"
#include "lang.h"
#include "tone.h"
#include "air.h"
#include "bolts.h"
#include "storm.h"
#include "streaks.h"
#include "vibe.h"
#include "water.h"

namespace sf {
void log(const char* fmt, ...);
double now();
}  // namespace sf

namespace sf::gfx {
using Microsoft::WRL::ComPtr;

namespace {
constexpr float kPi = 3.14159265f;
struct Shared {
    Frame f;
    Options opt;
    streaks::History hist;  // where the body was: the streaks are drawn from it
    double flashAt = -10, pulseAt = -10, burstAt = -10;
    float flashK = 0, pulseK = 0, burstK = 0;
    int flashCol = 0, burstSeq = 0;
    wchar_t banner[64] = L"", bannerSub[96] = L"";
    double bannerAt = -100, bannerLen = 0;
    bool bannerLit = true;
    int comboCount = 0, comboOf = 5;
    double comboUntil = -10;
    bool dumpAsked = false;
    wchar_t dumpPath[300] = L"";
    int zaps = 0;
    // the newest bolts, for the light they throw in the game (fx.cpp): the bone each starts at, its size and colour
    int sparkN = 0, sparkBone[4] = {0, 0, 0, 0}, sparkCol[4] = {0, 0, 0, 0};
    float sparkSize[4] = {0, 0, 0, 0}, sparkOff[4][3] = {};
    MenuView menu;
    storm::Events storm;
};

std::mutex g_mx;
Shared g_sh;
Worker g_thread;
std::atomic<bool> g_quit{false}, g_run{false}, g_failed{false};
std::atomic<int> g_fps{0}, g_visible{0}, g_w{0}, g_h{0}, g_bolts{0}, g_streakVerts{0};
std::atomic<float> g_drawMs{0.f};

// ---- the thread's own state
HWND g_wnd, g_game;
ComPtr<ID3D11Device> g_d3d;
ComPtr<ID3D11DeviceContext> g_ctx;
ComPtr<ID3D11RenderTargetView> g_rtv;
ComPtr<IDXGISwapChain1> g_swap;
ComPtr<ID2D1Factory1> g_d2f;
ComPtr<ID2D1Device> g_d2dev;
ComPtr<ID2D1DeviceContext> g_dc;
ComPtr<ID2D1Bitmap1> g_target;
ComPtr<IDCompositionDevice> g_comp;
ComPtr<IDCompositionTarget> g_compTarget;
ComPtr<IDCompositionVisual> g_visual;
ComPtr<IDWriteFactory> g_dw;
ComPtr<IDWriteTextFormat> g_fNum, g_fSmall, g_fMid, g_fBanner, g_fSub, g_fTiny;
ComPtr<IDWriteTextFormat> g_fM, g_fMB, g_fMS, g_fMH, g_fMW, g_fBig;  // the menu: a row, a row in semi-bold, small, the heading, several lines, what has been done
ComPtr<ID2D1Bitmap> g_wheelBmp;  // the colour wheel
float g_menuUnit = 0, g_menuA = 0, g_menuNoteA = 0;
int g_menuNote = 0;
bool g_instant = false;  // a dump: nothing fades in
ComPtr<ID2D1SolidColorBrush> g_br;
ComPtr<ID2D1StrokeStyle> g_round, g_flat;
ComPtr<ID2D1GradientStopCollection> g_vigStops, g_shadeStops, g_coolStops, g_edgeStops, g_hurtStops;  // (none of them static in a function: it would be let go only when the DLL goes, and the game hangs: 2026-12-26)
int g_W = 0, g_H = 0, g_interval = 1;
bool g_anyFocus = false;  // the preview tool: draw though the window is not in front
float g_fontUnit = 0;

uint32_t g_rng = 0x9E3779B9u;
float rnd() {
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return (g_rng & 0xFFFFFF) / 16777216.f;
}
float rnd(float a, float b) { return a + (b - a) * rnd(); }
float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
float easeOut(float v) {
    v = clamp01(v);
    return 1 - (1 - v) * (1 - v) * (1 - v);
}

double g_lastDraw = 0, g_beat = 0;
float g_hudA = 0, g_dispKmh = 0, g_arc = 0, g_levelGlow = 0;
int g_levelSeen = 0;

struct Proj {
    const Frame* f;
    float W, H, k;
    bool to(const float p[3], float& x, float& y, float& z) const {
        const float d[3] = {p[0] - f->cam[0], p[1] - f->cam[1], p[2] - f->cam[2]};
        z = d[0] * f->fwd[0] + d[1] * f->fwd[1] + d[2] * f->fwd[2];
        if (z < 0.15f) return false;
        x = W * 0.5f + (d[0] * f->right[0] + d[1] * f->right[1] + d[2] * f->right[2]) / z * k;
        y = H * 0.5f - (d[0] * f->up[0] + d[1] * f->up[1] + d[2] * f->up[2]) / z * k;
        return true;
    }
};

// a colour of the overlay; the warm ones follow the chosen colour of the lightning (tone.h)
D2D1_COLOR_F rgba(float r, float g, float b, float a) {
    tone::readable(r, g, b);
    return D2D1::ColorF(r, g, b, a);
}
// the same for what is light in the scene and not writing: a dark colour is dark there
D2D1_COLOR_F glow(float r, float g, float b, float a, tone::Part part = tone::kBolts) {
    tone::warm(r, g, b, part);
    return D2D1::ColorF(r, g, b, a);
}
// the screen's edge glows in that colour too: made anew when it changes
void vignetteStops() {
    static int have = 0;
    if (g_vigStops && have == tone::version()) return;
    have = tone::version();
    const D2D1_GRADIENT_STOP vs[] = {{0.00f, glow(1.f, 0.42f, 0.03f, 0.f)}, {0.56f, glow(1.f, 0.42f, 0.03f, 0.f)}, {0.80f, glow(1.f, 0.45f, 0.04f, 0.34f)}, {1.00f, glow(1.f, 0.55f, 0.08f, 1.f)}};
    g_vigStops.Reset();
    g_dc->CreateGradientStopCollection(vs, 4, &g_vigStops);
}
// The speedster's afterimages (0.10.0): faint images of the body where it was a moment ago, only while it moves fast
// against where it was. From the history the streaks keep; a few soft strokes along the limbs.
void drawAfterimages(const Shared& s, const Proj& pr) {
    const streaks::History& h = s.hist;
    if (h.n < 4) return;
    static const int kPair[][2] = {{bHead, bNeck}, {bNeck, bChest}, {bChest, bPelvis}, {bNeck, bLArm}, {bLArm, bLFore}, {bLFore, bLHand}, {bNeck, bRArm},
                                   {bRArm, bRFore}, {bRFore, bRHand}, {bPelvis, bLThigh}, {bLThigh, bLCalf}, {bLCalf, bLFoot}, {bPelvis, bRThigh},
                                   {bRThigh, bRCalf}, {bRCalf, bRFoot}};
    const int newest = (h.head - 1 + streaks::kHist) % streaks::kHist;
    const double tNow = h.t[newest];
    const float* now = h.p[newest][bPelvis];
    int k = 1;
    for (int ghost = 1; ghost <= 3; ghost++) {
        const double age = 0.075 * ghost;
        int idx = -1;
        for (; k < h.n; k++) {
            const int i = (h.head - 1 - k + 2 * streaks::kHist) % streaks::kHist;
            if (tNow - h.t[i] >= age) { idx = i; break; }
        }
        if (idx < 0) return;
        if (tNow - h.t[idx] > age + 0.12) return;  // a gap in the history (a pause): nothing to show
        const float* was = h.p[idx][bPelvis];
        const float dx = now[0] - was[0], dy = now[1] - was[1], dz = now[2] - was[2];
        const float moved = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (moved < 0.30f || moved > 40.f) continue;
        const float a = 0.085f * s.opt.afterStrength * clamp01((moved - 0.30f) / 0.9f) * (1.f - (ghost - 1) * 0.28f);
        if (a < 0.004f) continue;
        for (const auto& pp : kPair) {
            float x0, y0, z0, x1, y1, z1;
            if (!pr.to(h.p[idx][pp[0]], x0, y0, z0) || !pr.to(h.p[idx][pp[1]], x1, y1, z1)) continue;
            const float w = std::min(60.f, std::max(2.f, pr.k * 0.11f / std::max(0.3f, (z0 + z1) * 0.5f)));
            g_br->SetColor(glow(1.f, 0.56f, 0.13f, a, tone::kTrail));
            g_dc->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), g_br.Get(), w, g_round.Get());
            g_br->SetColor(glow(1.f, 0.80f, 0.42f, a * 0.7f, tone::kTrail));
            g_dc->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), g_br.Get(), w * 0.4f, g_round.Get());
        }
    }
}

void drawVignette(const Shared& s, float dt, float I, double t) {
    const Frame& f = s.f;
    const Options& o = s.opt;
    const float top = clamp01(f.kmh / std::max(50.f, f.limitKmh));
    float drive = I * (0.35f + 0.65f * top);
    if (f.speedster) drive = std::max(drive, 0.75f);
    // how much he is running (the filter and the stronger edge are for the run; standing stays quiet)
    float run = clamp01((f.kmh - 20.f) / 60.f);
    run = run * run * (3.f - 2.f * run);
    if (f.speedster) run = std::max(run, 0.6f);
    // a heartbeat: two beats close together, then a rest; faster with the level and the speed
    const float bpm = 56.f + 112.f * drive;
    g_beat += dt * bpm / 60.f;
    g_beat -= std::floor(g_beat);
    const float ph = static_cast<float>(g_beat);
    const auto bump = [](float x, float c, float w) { return std::exp(-(x - c) * (x - c) / (w * w)); };
    const float beat = bump(ph, 0.10f, 0.055f) + 0.62f * bump(ph, 0.33f, 0.07f);
    // The edge was too faint to notice while running (user, 2026-12-20): stronger with the run, and a filter over the
    // whole picture with it, very light, that beats along.
    float a = (0.10f + 0.16f * run + 0.42f * drive) * (0.45f + 0.55f * beat) * o.vignetteStrength;
    // The slow world (0.10.0): cooler and darker toward the edge, and nothing of it at the runner, so that he and his
    // orange stand out. (An overlay can lay colour over the picture; it can't take the picture's own colour out or
    // blur it.) The orange filter gives way to it.
    const float cool = o.worldLook ? clamp01(f.cool) * o.worldLookStrength : 0.f;
    if (cool > 0.01f && g_coolStops && g_edgeStops) {
        float cx = g_W * 0.5f, cy = g_H * 0.56f, z = 0;
        if (f.haveCam && f.haveBones) {
            const Proj pr{&f, static_cast<float>(g_W), static_cast<float>(g_H), g_H * 0.5f / std::max(0.05f, f.tanHalfFov)};
            float x, y;
            if (pr.to(f.bone[bChest], x, y, z)) cx = std::min(g_W * 0.8f, std::max(g_W * 0.2f, x)), cy = std::min(g_H * 0.8f, std::max(g_H * 0.2f, y));
        }
        const D2D1_RECT_F all = D2D1::RectF(0, 0, static_cast<float>(g_W), static_cast<float>(g_H));
        ComPtr<ID2D1RadialGradientBrush> cb;
        const float R = std::max(g_W, g_H) * 0.78f;
        if (SUCCEEDED(g_dc->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, cy), D2D1::Point2F(0, 0), R, R), g_coolStops.Get(), &cb))) {
            cb->SetOpacity(std::min(0.42f, 0.17f * cool));
            g_dc->FillRectangle(all, cb.Get());
        }
        ComPtr<ID2D1RadialGradientBrush> eb;
        if (SUCCEEDED(g_dc->CreateRadialGradientBrush(
                D2D1::RadialGradientBrushProperties(D2D1::Point2F(g_W * 0.5f, g_H * 0.5f), D2D1::Point2F(0, 0), g_W * 0.72f, g_H * 0.72f), g_edgeStops.Get(), &eb))) {
            eb->SetOpacity(std::min(0.75f, 0.42f * cool));
            g_dc->FillRectangle(all, eb.Get());
        }
        a *= 1.f - 0.55f * std::min(1.f, cool);
    }
    if (o.tint && f.on && run > 0.01f && cool < 0.99f) {
        const float ta = std::min(0.20f, (0.030f + 0.045f * drive) * (0.75f + 0.25f * beat) * run * o.tintStrength * (f.speedster ? 1.5f : 1.f)) * (1.f - std::min(1.f, cool));
        g_br->SetColor(glow(1.f, f.speedster ? 0.58f : 0.50f, 0.10f, ta));
        g_dc->FillRectangle(D2D1::RectF(0, 0, static_cast<float>(g_W), static_cast<float>(g_H)), g_br.Get());
    }
    const float kick = static_cast<float>(t - s.pulseAt);
    if (kick >= 0 && kick < 0.6f) a += 0.5f * s.pulseK * (1.f - kick / 0.6f) * (1.f - kick / 0.6f);
    a = std::min(a, 0.85f);
    vignetteStops();
    if (a < 0.004f || !g_vigStops) return;
    ComPtr<ID2D1RadialGradientBrush> rb;
    const D2D1_POINT_2F c = D2D1::Point2F(g_W * 0.5f, g_H * 0.5f);
    if (FAILED(g_dc->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(c, D2D1::Point2F(0, 0), g_W * 0.74f, g_H * 0.74f), g_vigStops.Get(), &rb))) return;
    rb->SetOpacity(a);
    g_dc->FillRectangle(D2D1::RectF(0, 0, static_cast<float>(g_W), static_cast<float>(g_H)), rb.Get());
}

// Bullets hit him: the edge goes red, most of all on the side they come from
void drawHurt(const Frame& f) {
    if (f.hurt < 0.01f) return;
    if (!g_hurtStops) {
        const D2D1_GRADIENT_STOP gs[] = {{0.00f, D2D1::ColorF(0.55f, 0.f, 0.f, 0.f)}, {0.58f, D2D1::ColorF(0.55f, 0.f, 0.f, 0.f)}, {0.80f, D2D1::ColorF(0.62f, 0.01f, 0.f, 0.38f)}, {1.00f, D2D1::ColorF(0.50f, 0.f, 0.f, 0.95f)}};
        if (FAILED(g_dc->CreateGradientStopCollection(gs, 4, &g_hurtStops))) return;
    }
    float sx = 0, sy = 0;  // on the screen: right, down (from ahead of the camera: the top, from behind it: the bottom)
    if (f.haveCam && std::fabs(f.hurtDir[0]) + std::fabs(f.hurtDir[1]) > 0.1f) {
        const float fl = std::max(0.05f, std::sqrt(f.fwd[0] * f.fwd[0] + f.fwd[1] * f.fwd[1]));
        const float ax = f.fwd[0] / fl, ay = f.fwd[1] / fl;
        sy = -(f.hurtDir[0] * ax + f.hurtDir[1] * ay), sx = f.hurtDir[0] * ay - f.hurtDir[1] * ax;
    }
    const float W = static_cast<float>(g_W), H = static_cast<float>(g_H);
    ComPtr<ID2D1RadialGradientBrush> rb;
    // the clear middle moves away from them, so their side gets the most of it
    if (FAILED(g_dc->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(W * (0.5f - 0.13f * sx), H * (0.5f - 0.13f * sy)), D2D1::Point2F(0, 0), W * 0.70f, H * 0.72f), g_hurtStops.Get(), &rb))) return;
    rb->SetOpacity(std::min(0.80f, 0.85f * f.hurt));
    g_dc->FillRectangle(D2D1::RectF(0, 0, W, H), rb.Get());
}

void text(const wchar_t* s, IDWriteTextFormat* fmt, float x, float y, float w, float h, D2D1_COLOR_F c, int align) {
    if (!fmt) return;
    fmt->SetTextAlignment(align == 0 ? DWRITE_TEXT_ALIGNMENT_LEADING : align == 1 ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_TRAILING);
    g_br->SetColor(c);
    g_dc->DrawText(s, static_cast<UINT32>(wcslen(s)), fmt, D2D1::RectF(x, y, x + w, y + h), g_br.Get(), D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
}

float widthOf(const wchar_t* s, IDWriteTextFormat* fmt) {
    ComPtr<IDWriteTextLayout> t;
    DWRITE_TEXT_METRICS m{};
    if (!fmt || FAILED(g_dw->CreateTextLayout(s, static_cast<UINT32>(wcslen(s)), fmt, 4000.f, 200.f, &t)) || FAILED(t->GetMetrics(&m))) return 0;
    return m.width;
}

void arc(float cx, float cy, float r, float a0, float a1, float width, D2D1_COLOR_F c) {
    if (a1 - a0 < 0.004f) return;
    ComPtr<ID2D1PathGeometry> g;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(g_d2f->CreatePathGeometry(&g)) || FAILED(g->Open(&sink))) return;
    sink->BeginFigure(D2D1::Point2F(cx + r * std::cos(a0), cy + r * std::sin(a0)), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(cx + r * std::cos(a1), cy + r * std::sin(a1)), D2D1::SizeF(r, r), 0.f, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                  a1 - a0 > kPi ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    g_br->SetColor(c);
    g_dc->DrawGeometry(g.Get(), g_br.Get(), width, g_round.Get());
}

// a small lightning mark, HEIGHT high, its middle at x, y
void boltMark(float x, float y, float h, D2D1_COLOR_F c) {
    static const float p[][2] = {{0.12f, -1.f}, {-0.50f, 0.12f}, {-0.06f, 0.12f}, {-0.18f, 1.f}, {0.50f, -0.20f}, {0.06f, -0.20f}};
    ComPtr<ID2D1PathGeometry> g;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(g_d2f->CreatePathGeometry(&g)) || FAILED(g->Open(&sink))) return;
    sink->BeginFigure(D2D1::Point2F(x + p[0][0] * h * 0.5f, y + p[0][1] * h * 0.5f), D2D1_FIGURE_BEGIN_FILLED);
    for (int i = 1; i < 6; i++) sink->AddLine(D2D1::Point2F(x + p[i][0] * h * 0.5f, y + p[i][1] * h * 0.5f));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    g_br->SetColor(c);
    g_dc->FillGeometry(g.Get(), g_br.Get());
}

void shade(float cx, float cy, float rx, float ry, float a) {  // a soft dark patch behind text
    if (!g_shadeStops || a < 0.01f) return;
    ComPtr<ID2D1RadialGradientBrush> rb;
    if (FAILED(g_dc->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, cy), D2D1::Point2F(0, 0), rx, ry), g_shadeStops.Get(), &rb))) return;
    rb->SetOpacity(a);
    g_dc->FillRectangle(D2D1::RectF(cx - rx, cy - ry, cx + rx, cy + ry), rb.Get());
}

// the distance to the destination on the map: a line of the speedometer's panel, there while a destination is set
void navText(float m, wchar_t* buf, int n) {
    if (m >= 1000.f) swprintf(buf, n, L"%.1f km", m / 1000.f);
    else swprintf(buf, n, L"%d m", static_cast<int>(m >= 100.f ? std::lround(m / 10.f) * 10 : std::lround(m)));
    if (lang::comma())
        for (wchar_t* c = buf; *c; c++)
            if (*c == L'.') *c = L',';
}
float g_navA = 0, g_navM = 0;
void drawHud(const Shared& s, float dt, double t) {
    const Frame& f = s.f;
    const Options& o = s.opt;
    const float u = g_H / 1080.f * o.hudScale;
    g_hudA += ((f.on && o.hud ? 1.f : 0.f) - g_hudA) * std::min(1.f, dt * 6.f);
    g_dispKmh += (f.kmh * (s.opt.hudFelt ? 1.f : f.slow) - g_dispKmh) * std::min(1.f, dt * 12.f);
    g_arc += (clamp01(f.kmh / std::max(50.f, f.limitKmh)) - g_arc) * std::min(1.f, dt * 9.f);
    if (f.level != g_levelSeen) g_levelSeen = f.level, g_levelGlow = 1.f;
    g_levelGlow = std::max(0.f, g_levelGlow - dt * 1.3f);
    const float A = g_hudA;
    const bool nav = f.nav && f.on && o.navDistance;
    if (nav) g_navM = f.navDist;
    g_navA = g_instant ? (nav ? 1.f : 0.f) : g_navA + ((nav ? 1.f : 0.f) - g_navA) * std::min(1.f, dt * 7.f);
    if (A > 0.01f) {
        const float w = (f.boost ? 298 : 268) * u, h = 112 * u, navH = 28 * u * g_navA;  // the panel grows upwards for the distance
        const float x0 = std::min(g_W - w - 8.f, std::max(8.f, o.hudX * g_W - w * 0.5f)), y0 = std::min(g_H - h - 8.f, std::max(8.f + navH, o.hudY * g_H - h * 0.5f + (1.f - A) * 14 * u));
        const D2D1_ROUNDED_RECT panel = D2D1::RoundedRect(D2D1::RectF(x0, y0 - navH, x0 + w, y0 + h), 16 * u, 16 * u);
        g_br->SetColor(rgba(0.035f, 0.045f, 0.06f, 0.62f * A));
        g_dc->FillRoundedRectangle(panel, g_br.Get());
        g_br->SetColor(rgba(1.f, 0.66f, 0.16f, (0.22f + 0.35f * g_levelGlow) * A));
        g_dc->DrawRoundedRectangle(panel, g_br.Get(), 1.2f * u);
        if (g_navA > 0.3f) {
            const float na = A * clamp01((g_navA - 0.3f) / 0.6f);
            wchar_t nb[32];
            navText(g_navM, nb, 32);
            text(TR("hud.target", "TARGET"), g_fTiny.Get(), x0 + 20 * u, y0 - navH + 11 * u, 80 * u, 14 * u, rgba(1.f, 0.74f, 0.25f, 0.85f * na), 0);
            text(nb, g_fSmall.Get(), x0 + w - 140 * u, y0 - navH + 8 * u, 120 * u, 20 * u, rgba(1, 1, 1, 0.95f * na), 2);
            g_br->SetColor(rgba(1, 1, 1, 0.10f * na));
            g_dc->DrawLine(D2D1::Point2F(x0 + 16 * u, y0 + 3 * u), D2D1::Point2F(x0 + w - 16 * u, y0 + 3 * u), g_br.Get(), 1.f * u);
        }
        // the speedometer: an arc that fills with the speed, the number inside it
        const float cx = x0 + 58 * u, cy = y0 + 60 * u, r = 38 * u;
        const float a0 = kPi * 0.75f, sweep = kPi * 1.5f;
        arc(cx, cy, r, a0, a0 + sweep, 6.5f * u, rgba(1, 1, 1, 0.10f * A));
        if (g_arc > 0.005f) {
            g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_ADD);
            arc(cx, cy, r, a0, a0 + sweep * g_arc, 15 * u, rgba(1.f, 0.45f, 0.05f, 0.13f * A));
            g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
            arc(cx, cy, r, a0, a0 + sweep * g_arc, 6.5f * u, rgba(1.f, 0.62f + 0.25f * g_arc, 0.12f + 0.3f * g_arc, A));
            const float ae = a0 + sweep * g_arc;  // a bright tip
            g_br->SetColor(rgba(1.f, 0.97f, 0.85f, A));
            g_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + r * std::cos(ae), cy + r * std::sin(ae)), 3.6f * u, 3.6f * u), g_br.Get());
        }
        wchar_t buf[64];
        swprintf(buf, 64, L"%d", static_cast<int>(g_dispKmh + 0.5f));
        text(buf, g_fNum.Get(), cx - r, cy - 22 * u, 2 * r, 32 * u, rgba(1, 1, 1, 0.97f * A), 1);
        text(L"km/h", g_fTiny.Get(), cx - r, cy + 9 * u, 2 * r, 16 * u, rgba(1, 1, 1, 0.55f * A), 1);
        // the level: its name, three segments, the limit
        const float lx = x0 + 118 * u;
        text(L"S P E E D F O R C E", g_fTiny.Get(), lx, y0 + 17 * u, 150 * u, 14 * u, rgba(1.f, 0.74f, 0.25f, 0.85f * A), 0);
        if (f.level < 1) wcsncpy_s(buf, TR("hud.everyday", "EVERYDAY"), _TRUNCATE);
        else swprintf(buf, 64, TR("hud.level", "LEVEL %d"), f.level);
        text(buf, g_fMid.Get(), lx, y0 + 31 * u, 150 * u, 28 * u, rgba(1, 1, 1, 0.97f * A), 0);
        if (f.boost) {  // the boost beside the level: lit while it is held
            static float held = 0;
            held += ((f.boost == 2 ? 1.f : 0.f) - held) * 0.25f;
            const float bx = std::max(lx + 110 * u, lx + widthOf(buf, g_fMid.Get()) + 9 * u);  // ("LEVEL 3" is longer in other languages)
            const D2D1_ROUNDED_RECT tag = D2D1::RoundedRect(D2D1::RectF(bx, y0 + 36 * u, bx + 52 * u, y0 + 54 * u), 4 * u, 4 * u);
            g_br->SetColor(rgba(1.f, 0.62f, 0.12f, (0.10f + 0.80f * held) * A));
            g_dc->FillRoundedRectangle(tag, g_br.Get());
            g_br->SetColor(rgba(1.f, 0.72f, 0.2f, (0.45f + 0.55f * held) * A));
            g_dc->DrawRoundedRectangle(tag, g_br.Get(), 1.2f * u);
            text(L"BOOST", g_fTiny.Get(), bx, y0 + 37.5f * u, 52 * u, 16 * u, held > 0.5f ? rgba(0.06f, 0.05f, 0.05f, 0.95f * A) : rgba(1, 1, 1, 0.75f * A), 1);
        }
        for (int i = 0; i < 3; i++) {
            const float sx = lx + i * 44 * u, sy = y0 + 66 * u;
            const D2D1_ROUNDED_RECT sr = D2D1::RoundedRect(D2D1::RectF(sx, sy, sx + 38 * u, sy + 6 * u), 3 * u, 3 * u);
            const bool lit = f.level < 1 ? i == 0 : i < f.level;
            if (lit && f.boost == 1) {  // his level, but he walks until the boost: only its outline
                g_br->SetColor(rgba(1.f, 0.62f, 0.16f, 0.30f * A));
                g_dc->FillRoundedRectangle(sr, g_br.Get());
                g_br->SetColor(rgba(1.f, 0.72f, 0.2f, 0.85f * A));
                g_dc->DrawRoundedRectangle(sr, g_br.Get(), 1.2f * u);
                continue;
            }
            if (lit) {
                g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_ADD);
                g_br->SetColor(rgba(1.f, 0.5f, 0.05f, (0.16f + 0.3f * g_levelGlow) * A));
                g_dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(sx - 4 * u, sy - 4 * u, sx + 42 * u, sy + 10 * u), 7 * u, 7 * u), g_br.Get());
                g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
                g_br->SetColor(rgba(1.f, 0.72f + 0.2f * g_levelGlow, 0.18f + 0.5f * g_levelGlow, A));
            } else {
                g_br->SetColor(rgba(1, 1, 1, 0.13f * A));
            }
            g_dc->FillRoundedRectangle(sr, g_br.Get());
        }
        const float shown = o.hudFelt ? 1.f : f.slow;
        if (f.speedster) swprintf(buf, 64, L"%ls  x%d", f.speedster == 2 ? TR("hud.slow", "SLOW MOTION") : L"SPEEDSTER", static_cast<int>(std::lround(1.f / std::max(0.02f, f.slow))));
        else swprintf(buf, 64, L"max %d km/h", static_cast<int>(f.limitKmh * shown + 0.5f));
        text(buf, g_fSmall.Get(), lx, y0 + 79 * u, 190 * u, 18 * u, f.speedster ? rgba(0.72f, 0.86f, 1.f, 0.82f * A) : rgba(1, 1, 1, 0.55f * A), 0);
    }
    // ---- the banner: SPEEDFORCE ON / OFF, LEVEL n
    const float bt = static_cast<float>(t - s.bannerAt);
    if (o.banners && bt >= 0 && bt < s.bannerLen && s.banner[0]) {
        const float in = easeOut(bt / 0.22f), out = clamp01(static_cast<float>(s.bannerLen - bt) / 0.45f);
        const float a = in * out;
        const float bu = g_H / 1080.f;
        const float cx = g_W * 0.5f, cy = g_H * o.bannerY + (1.f - in) * 10 * bu;
        shade(cx, cy + 4 * bu, 430 * bu, 96 * bu, 0.55f * a);
        const float lit = s.bannerLit ? 1.f : 0.f;
        const D2D1_COLOR_F gold = rgba(1.f, 0.70f + 0.1f * lit, 0.20f + 0.2f * lit, a), grey = rgba(0.82f, 0.84f, 0.88f, a);
        if (s.bannerLit) {
            g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_ADD);
            g_br->SetColor(rgba(1.f, 0.45f, 0.05f, 0.10f * a * (1.f - clamp01(bt / 0.8f))));
            g_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 380 * bu * easeOut(bt / 0.5f), 46 * bu), g_br.Get());
            g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
        }
        boltMark(cx, cy - 44 * bu, 26 * bu, s.bannerLit ? gold : grey);
        text(s.banner, g_fBanner.Get(), cx - 500 * bu, cy - 26 * bu, 1000 * bu, 48 * bu, s.bannerLit ? rgba(1, 1, 1, a) : grey, 1);
        // two lines that run out from the middle
        const float lw = 250 * bu * easeOut(bt / 0.45f);
        g_br->SetColor(s.bannerLit ? gold : rgba(0.7f, 0.72f, 0.76f, 0.7f * a));
        g_dc->DrawLine(D2D1::Point2F(cx - lw, cy + 27 * bu), D2D1::Point2F(cx + lw, cy + 27 * bu), g_br.Get(), 1.6f * bu, g_round.Get());
        if (s.bannerSub[0]) text(s.bannerSub, g_fSub.Get(), cx - 500 * bu, cy + 33 * bu, 1000 * bu, 26 * bu, rgba(1, 1, 1, 0.75f * a), 1);
    }
    // ---- the combo's progress: small pips
    if (t < s.comboUntil && s.comboOf > 0) {
        const float pu = g_H / 1080.f;
        const float px = s.opt.pipX * g_W, py = s.opt.pipY * g_H;
        const float fade = clamp01(static_cast<float>(s.comboUntil - t) / 0.3f);
        const float w = (24 + s.comboOf * 16) * pu;
        g_br->SetColor(rgba(0.035f, 0.045f, 0.06f, 0.6f * fade));
        g_dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(px, py, px + w, py + 26 * pu), 13 * pu, 13 * pu), g_br.Get());
        for (int i = 0; i < s.comboOf; i++) {
            g_br->SetColor(i < s.comboCount ? rgba(1.f, 0.74f, 0.22f, fade) : rgba(1, 1, 1, 0.18f * fade));
            g_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(px + (20 + i * 16) * pu, py + 13 * pu), 4.5f * pu, 4.5f * pu), g_br.Get());
        }
    }
}

float clampPx(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
// ---- the lightning fist: its mark in the weapon wheel and beside the speedometer, and the ring around its target
void fistMark(float x, float y, float r, float lit, float a, double) {  // a dark disc with a bolt; LIT 0 off .. 1 on
    g_br->SetColor(rgba(0.035f, 0.045f, 0.06f, 0.78f * a));
    g_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r, r), g_br.Get());
    if (lit > 0.01f) {
        g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_ADD);
        g_br->SetColor(rgba(1.f, 0.45f, 0.05f, 0.13f * lit * a));
        g_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r * 1.35f, r * 1.35f), g_br.Get());
        g_br->SetColor(rgba(1.f, 0.5f, 0.08f, 0.16f * lit * a));
        g_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r * 0.95f, r * 0.95f), g_br.Get());
        g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
    }
    g_br->SetColor(rgba(1.f, 0.68f + 0.1f * lit, 0.2f + 0.1f * lit, (0.35f + 0.6f * lit) * a));
    g_dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r, r), g_br.Get(), r * 0.075f);
    boltMark(x, y, r * 1.18f, lit > 0.5f ? rgba(1.f, 0.90f, 0.62f, a) : rgba(1, 1, 1, 0.5f * a));
}
float g_wheelA = 0, g_fistA = 0, g_tgA = 0, g_tgX = 0, g_tgY = 0, g_tgR = 0, g_tgLock = 0;
float g_tgAt[3] = {};
void drawFist(const Shared& s, float dt, double t) {
    const Frame& f = s.f;
    const float H = static_cast<float>(g_H), W = static_cast<float>(g_W), u = H / 1080.f;
    const auto ease = [&](float& v, bool on, float k) { v = g_instant ? (on ? 1.f : 0.f) : v + ((on ? 1.f : 0.f) - v) * std::min(1.f, dt * k); };
    ease(g_wheelA, f.wheel, 14.f);
    ease(g_fistA, f.fist, 8.f);
    ease(g_tgA, f.target && s.opt.marker && !f.wheel && !f.attack, 9.f);
    const float lit = g_fistA;
    if (g_wheelA > 0.02f) {
        // the bare hands' field of the wheel lies right of its middle (measured in the game: 0.27 of the height)
        const float x = W * 0.5f + 0.353f * H, y = 0.434f * H;
        fistMark(x, y, 21 * u * (1.f + 0.25f * f.fistGlow), lit, g_wheelA, t);
        if (f.wheelFist) {
            const float px = W * 0.5f + 0.395f * H, py = 0.434f * H - 20 * u, pw = 250 * u, ph = 40 * u;
            g_br->SetColor(rgba(0.035f, 0.045f, 0.06f, 0.72f * g_wheelA));
            g_dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(px, py, px + pw, py + ph), 9 * u, 9 * u), g_br.Get());
            text(f.fist ? TR("hud.fist_on", "LIGHTNING FIST ON") : TR("hud.fist", "LIGHTNING FIST"), g_fSmall.Get(), px + 13 * u, py + 3 * u, pw, 18 * u, f.fist ? rgba(1.f, 0.80f, 0.36f, g_wheelA) : rgba(1, 1, 1, 0.92f * g_wheelA), 0);
            text(s.opt.fistKeys, g_fTiny.Get(), px + 13 * u, py + 22 * u, pw, 14 * u, rgba(1, 1, 1, 0.6f * g_wheelA), 0);
        }
    }
    if (g_fistA > 0.02f && g_hudA > 0.02f) {  // beside the speedometer
        const float hu = u * s.opt.hudScale, w = 268 * hu, h = 112 * hu;
        const float x0 = std::min(W - w - 8.f, std::max(8.f, s.opt.hudX * W - w * 0.5f)), y0 = std::min(H - h - 8.f, std::max(8.f, s.opt.hudY * H - h * 0.5f));
        fistMark(x0 - 34 * hu, y0 + h - 30 * hu, 23 * hu * (1.f + 0.35f * f.fistGlow), 1.f, g_fistA * g_hudA, t);
    }
    // ---- the ring around the target
    if (f.target) {
        const float jump = std::fabs(f.targetAt[0] - g_tgAt[0]) + std::fabs(f.targetAt[1] - g_tgAt[1]);
        if (jump > 1.6f || g_tgA < 0.05f) g_tgLock = 1.f;  // a new one: the ring closes in on it
        for (int i = 0; i < 3; i++) g_tgAt[i] = f.targetAt[i];
    }
    g_tgLock = g_instant ? 0.f : std::max(0.f, g_tgLock - dt * 3.6f);
    if (g_tgA < 0.02f || !f.haveCam) return;
    const Proj pr{&f, W, H, H * 0.5f / std::max(0.05f, f.tanHalfFov)};
    float x, y, z;
    if (!pr.to(g_tgAt, x, y, z) || x < -80 || y < -80 || x > W + 80 || y > H + 80) return;
    // the ring itself is lightning like that on his body (storm.cpp); here is only how far it is
    const float r = std::min(130.f * u, std::max(20.f * u, (f.targetCar ? 1.45f : 0.66f) / z * pr.k)), a = g_tgA * (1.f - 0.45f * g_tgLock);
    wchar_t b[24];
    swprintf(b, 24, L"%d m", static_cast<int>(f.targetDist + 0.5f));
    const float ty = std::min(H - 24 * u, y + r + 8 * u);
    shade(x, ty + 9 * u, 38 * u, 16 * u, 0.55f * a);
    text(b, g_fSmall.Get(), x - 60 * u, ty, 120 * u, 18 * u, rgba(1.f, 0.93f, 0.78f, 0.95f * a), 1);
}

// ---- running on water: spray thrown up behind the feet, and the V of a wake on the surface.
// Both live in the world (they stay where they were made and he runs away from them) and in the world's time.

// ---- the settings menu
void menuFormats(float u) {
    g_menuUnit = u;
    const auto make = [](float size, DWRITE_FONT_WEIGHT wgt, ComPtr<IDWriteTextFormat>& out, bool wrap) {
        out.Reset();
        if (FAILED(g_dw->CreateTextFormat(L"Bahnschrift", nullptr, wgt, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, std::max(6.f, size), L"de-de", &out)))
            g_dw->CreateTextFormat(L"Segoe UI", nullptr, wgt, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, std::max(6.f, size), L"de-de", &out);
        if (out) {
            out->SetParagraphAlignment(wrap ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            out->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    };
    make(16.5f * u, DWRITE_FONT_WEIGHT_NORMAL, g_fM, false);
    make(16.5f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, g_fMB, false);
    make(14 * u, DWRITE_FONT_WEIGHT_NORMAL, g_fMS, true);
    make(25 * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, g_fMH, false);
    make(17 * u, DWRITE_FONT_WEIGHT_NORMAL, g_fMW, true);
    make(36 * u, DWRITE_FONT_WEIGHT_BOLD, g_fBig, false);
}

D2D1_COLOR_F plain(uint32_t rgb, float a, float v = 1.f) {  // a colour as it is, whatever the lightning's is
    return D2D1::ColorF(((rgb >> 16) & 255) / 255.f * v, ((rgb >> 8) & 255) / 255.f * v, (rgb & 255) / 255.f * v, a);
}
void box(float x, float y, float w, float h, float r, D2D1_COLOR_F c) {
    g_br->SetColor(c);
    g_dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), r, r), g_br.Get());
}
void frame(float x, float y, float w, float h, float r, D2D1_COLOR_F c, float width) {
    g_br->SetColor(c);
    g_dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), r, r), g_br.Get(), width);
}
void swatch(float x, float y, float w, float h, float u, uint32_t rgb, float a) {
    box(x, y, w, h, 5 * u, plain(rgb, a));
    frame(x, y, w, h, 5 * u, D2D1::ColorF(1, 1, 1, 0.55f * a), 1.1f * u);
}
void button(float x, float y, float w, float h, float u, const wchar_t* label, bool on, float a) {
    box(x, y, w, h, 10 * u, on ? rgba(1.f, 0.66f, 0.14f, 0.92f * a) : rgba(1, 1, 1, 0.09f * a));
    frame(x, y, w, h, 10 * u, on ? rgba(1.f, 0.86f, 0.50f, a) : rgba(1, 1, 1, 0.22f * a), 1.3f * u);
    text(label, g_fMB.Get(), x, y, w, h, on ? D2D1::ColorF(0.05f, 0.05f, 0.06f, a) : rgba(1, 1, 1, 0.9f * a), 1);
}
void dialog(float x, float y, float w, float h, float u, const MenuLayout& l, float a) {  // the menu goes dark behind it
    box(l.x0, l.y0, l.w, l.h, 20 * u, D2D1::ColorF(0, 0, 0, 0.62f * a));
    box(x, y, w, h, 16 * u, rgba(0.050f, 0.060f, 0.080f, 0.985f * a));
    frame(x, y, w, h, 16 * u, rgba(1.f, 0.66f, 0.16f, 0.75f * a), 1.6f * u);
}
// Every hue round it, white in the middle, at full brightness: made once
bool wheelPicture() {
    if (g_wheelBmp) return true;
    constexpr int N = 360;
    std::vector<uint32_t> px(N * N);
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            const float fx = (x + 0.5f) / N * 2 - 1, fy = 1 - (y + 0.5f) / N * 2, r = std::sqrt(fx * fx + fy * fy);
            const float in = clamp01((1.f - r) * N * 0.5f + 0.5f);  // a soft edge
            float c[3];
            tone::hsv(std::atan2(fy, fx) * 57.29578f, std::min(1.f, r), 1.f, c);
            const auto b = [&](float v) { return static_cast<uint32_t>(v * in * 255.f + 0.5f); };
            px[y * N + x] = b(1.f) << 24 | b(c[0]) << 16 | b(c[1]) << 8 | b(c[2]);
        }
    const D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    return SUCCEEDED(g_dc->CreateBitmap(D2D1::SizeU(N, N), px.data(), N * 4, bp, &g_wheelBmp));
}
// What the colour looks like as lightning and as a trail, before the night (left) and before the day (right)
void colourPreview(const WheelLayout& w, float u, uint32_t rgb, float a, double t) {
    const D2D1_RECT_F r = D2D1::RectF(w.px, w.py, w.px + w.pw, w.py + w.ph);
    g_dc->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);
    g_br->SetColor(D2D1::ColorF(0.045f, 0.055f, 0.085f, a));
    g_dc->FillRectangle(D2D1::RectF(w.px, w.py, w.px + w.pw * 0.5f, w.py + w.ph), g_br.Get());
    g_br->SetColor(D2D1::ColorF(0.60f, 0.70f, 0.80f, a));
    g_dc->FillRectangle(D2D1::RectF(w.px + w.pw * 0.5f, w.py, w.px + w.pw, w.py + w.ph), g_br.Get());
    float h, s, v, c[3][3];
    tone::toHsv(rgb, h, s, v);
    tone::shades(rgb, c);
    const float dark = std::min(1.f, (1.f - v) * 1.3f);
    const auto col = [&](int i, float al) { return D2D1::ColorF(c[i][0] * v, c[i][1] * v, c[i][2] * v, al); };
    // the trail: a soft band with a few strands
    const float ty = w.py + w.ph * 0.78f;
    for (int i = 0; i < 7; i++) {
        const float k = 1.f - i / 7.f;
        g_br->SetColor(col(0, (0.10f + 0.10f * dark) * a));
        g_dc->FillRectangle(D2D1::RectF(w.px, ty - 15 * u * k, w.px + w.pw, ty + 15 * u * k), g_br.Get());
    }
    for (int i = 0; i < 4; i++) {
        g_br->SetColor(col(i & 1 ? 2 : 1, 0.85f * a));
        const float y = ty + (i - 1.5f) * 6.5f * u;
        g_dc->DrawLine(D2D1::Point2F(w.px, y), D2D1::Point2F(w.px + w.pw, y + 1.5f * u), g_br.Get(), (1.1f + 0.5f * (i & 1)) * u);
    }
    // the bolt: another one ten times a second
    uint32_t seed = static_cast<uint32_t>(t * 10.0) * 2654435761u | 1u;
    const auto rn = [&] { return seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5, (seed & 0xFFFF) / 65535.f; };
    D2D1_POINT_2F p[19];
    for (int i = 0; i < 19; i++) p[i] = D2D1::Point2F(w.px + w.pw * (0.03f + 0.94f * i / 18.f), w.py + w.ph * (0.33f + (rn() - 0.5f) * 0.36f));
    const struct { float width, alpha; int shade; } pass[] = {{15, 0.12f, 0}, {9, 0.20f, 1}, {5.0f, 0.42f, 1}, {2.2f, 1.f, 2}};
    for (const auto& q : pass) {
        g_br->SetColor(q.shade == 2 && dark > 0.f ? D2D1::ColorF(c[1][0] * v, c[1][1] * v, c[1][2] * v, a) : q.shade == 1 && q.width < 6 && dark > 0.f
                           ? D2D1::ColorF(0.62f + 0.2f * c[1][0], 0.62f + 0.2f * c[1][1], 0.66f + 0.2f * c[1][2], 0.42f * dark * a) : col(q.shade, q.alpha * a));
        for (int i = 0; i < 18; i++) g_dc->DrawLine(p[i], p[i + 1], g_br.Get(), q.width * u, g_round.Get());
    }
    g_dc->PopAxisAlignedClip();
    frame(w.px, w.py, w.pw, w.ph, 3 * u, rgba(1, 1, 1, 0.30f * a), 1.1f * u);
}
void drawWheel(const MenuView& m, const MenuLayout& l, float A, double t) {
    const WheelLayout w = wheelLayout(l);
    const float u = l.u;
    dialog(w.x0, w.y0, w.w, w.h, u, l, A);
    text(m.wheelTitle, g_fMH.Get(), w.x0 + 34 * u, w.y0 + 20 * u, w.w - 68 * u, 38 * u, rgba(1, 1, 1, 0.95f * A), 0);
    if (wheelPicture()) g_dc->DrawBitmap(g_wheelBmp.Get(), D2D1::RectF(w.cx - w.r, w.cy - w.r, w.cx + w.r, w.cy + w.r), A, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    const D2D1_ELLIPSE all = D2D1::Ellipse(D2D1::Point2F(w.cx, w.cy), w.r, w.r);
    g_br->SetColor(D2D1::ColorF(0, 0, 0, std::min(0.86f, 1.f - m.wv) * A));  // as bright as the bar below says (but never gone)
    g_dc->FillEllipse(all, g_br.Get());
    g_br->SetColor(D2D1::ColorF(1, 1, 1, 0.30f * A));
    g_dc->DrawEllipse(all, g_br.Get(), 1.4f * u);
    const D2D1_POINT_2F at = D2D1::Point2F(w.cx + m.wx * w.r, w.cy - m.wy * w.r);
    g_br->SetColor(plain(m.wheelRgb, A));
    g_dc->FillEllipse(D2D1::Ellipse(at, 11 * u, 11 * u), g_br.Get());
    g_br->SetColor(D2D1::ColorF(0, 0, 0, 0.8f * A));
    g_dc->DrawEllipse(D2D1::Ellipse(at, 12.6f * u, 12.6f * u), g_br.Get(), 1.6f * u);
    g_br->SetColor(D2D1::ColorF(1, 1, 1, A));
    g_dc->DrawEllipse(D2D1::Ellipse(at, 11 * u, 11 * u), g_br.Get(), 2.2f * u);
    // the brightness
    text(TR("wheel.brightness", "Brightness"), g_fMS.Get(), w.bx, w.by - 25 * u, w.bw, 20 * u, rgba(1, 1, 1, 0.7f * A), 0);
    wchar_t b[24];
    swprintf(b, 24, L"%d %%", static_cast<int>(m.wv * 100.f + 0.5f));
    text(b, g_fMS.Get(), w.bx, w.by - 25 * u, w.bw, 20 * u, rgba(1, 1, 1, 0.9f * A), 2);
    {
        float h, s, v, c[3];
        tone::toHsv(m.wheelRgb, h, s, v);
        const float ws = std::min(1.f, std::sqrt(m.wx * m.wx + m.wy * m.wy));
        tone::hsv(std::atan2(m.wy, m.wx) * 57.29578f, ws, 1.f, c);
        constexpr int K = 48;
        for (int i = 0; i < K; i++) {
            const float k = (i + 0.5f) / K;
            g_br->SetColor(D2D1::ColorF(c[0] * k, c[1] * k, c[2] * k, A));
            g_dc->FillRectangle(D2D1::RectF(w.bx + w.bw * i / K, w.by, w.bx + w.bw * (i + 1) / K + 0.5f, w.by + w.bh), g_br.Get());
        }
        frame(w.bx, w.by, w.bw, w.bh, 3 * u, D2D1::ColorF(1, 1, 1, 0.4f * A), 1.2f * u);
        const float x = w.bx + w.bw * m.wv;
        box(x - 5 * u, w.by - 5 * u, 10 * u, w.bh + 10 * u, 4 * u, D2D1::ColorF(1, 1, 1, A));
        frame(x - 5 * u, w.by - 5 * u, 10 * u, w.bh + 10 * u, 4 * u, D2D1::ColorF(0, 0, 0, 0.7f * A), 1.2f * u);
    }
    colourPreview(w, u, m.wheelRgb, A, t);
    // the hex value
    const float blink = 0.6f + 0.4f * std::sin(static_cast<float>(t) * 7.f);
    box(w.hx, w.hy, w.hw, w.hh, 9 * u, rgba(1, 1, 1, (m.hexOn ? 0.14f : 0.07f) * A));
    frame(w.hx, w.hy, w.hw, w.hh, 9 * u, m.hexOn ? rgba(1.f, 0.70f, 0.20f, (0.5f + 0.5f * blink) * A) : rgba(1, 1, 1, 0.22f * A), 1.3f * u);
    swatch(w.hx + 10 * u, w.hy + 9 * u, 54 * u, w.hh - 18 * u, u, m.wheelRgb, A);
    std::wstring hex = m.hex;
    if (m.hexOn) hex += hex.size() < 7 && blink > 0.6f ? L"_" : L" ";
    text(hex.c_str(), g_fMH.Get(), w.hx + 78 * u, w.hy, 170 * u, w.hh, rgba(1, 1, 1, 0.97f * A), 0);
    text(m.hexOn ? TR("wheel.hex_type", "6 digits") : TR("wheel.hex", "H: type"), g_fMS.Get(), w.hx, w.hy + 13 * u, w.hw - 14 * u, w.hh, rgba(1, 1, 1, 0.5f * A), 2);
    const auto over = [&](float x) { return m.cursor && m.cx >= x && m.cx < x + w.btnW && m.cy >= w.btnY && m.cy < w.btnY + w.btnH; };
    button(w.okX, w.btnY, w.btnW, w.btnH, u, TR("wheel.ok", "Use it"), !over(w.noX), A);
    button(w.noX, w.btnY, w.btnW, w.btnH, u, TR("wheel.cancel", "Cancel"), over(w.noX), A);
    text(TR("wheel.hint", "Left stick, arrow keys, mouse: colour   D-pad, Q/E, wheel: brightness   A/Cross, Enter: use it   B/Circle, Esc: cancel   X/Square, R: default"), g_fMS.Get(), w.x0 + 34 * u,
         w.y0 + w.h - 58 * u, w.w - 68 * u, 44 * u, rgba(1, 1, 1, 0.50f * A), 0);
}
void drawAsk(const MenuView& m, const MenuLayout& l, float A) {
    const AskLayout a = askLayout(l);
    const float u = l.u;
    dialog(a.x0, a.y0, a.w, a.h, u, l, A);
    text(m.askTitle, g_fMH.Get(), a.x0 + 20 * u, a.y0 + 26 * u, a.w - 40 * u, 42 * u, rgba(1, 1, 1, 0.97f * A), 1);
    text(m.askText, g_fMW.Get(), a.x0 + 30 * u, a.y0 + 74 * u, a.w - 60 * u, 76 * u, rgba(1, 1, 1, 0.78f * A), 1);
    button(a.noX, a.by, a.bw, a.bh, u, TR("menu.no", "No"), !m.askYes, A);
    button(a.yesX, a.by, a.bw, a.bh, u, TR("menu.yes", "Yes, reset"), m.askYes, A);
}
void drawDone(const MenuView& m, const MenuLayout& l, float A) {  // what has been done, not to be missed
    const float u = l.u, k = m.done * A, w = 620 * u, h = 128 * u, x = l.x0 + (l.w - w) * 0.5f, y = l.y0 + (l.h - h) * 0.5f + (1.f - m.done) * 14 * u;
    const D2D1_COLOR_F c = m.doneBad ? D2D1_COLOR_F(D2D1::ColorF(1.f, 0.30f, 0.22f, k)) : D2D1_COLOR_F(D2D1::ColorF(0.32f, 0.88f, 0.46f, k));
    box(x, y, w, h, 16 * u, rgba(0.045f, 0.055f, 0.075f, 0.97f * k));
    frame(x, y, w, h, 16 * u, c, 2.6f * u);
    const D2D1_POINT_2F o = D2D1::Point2F(x + 66 * u, y + h * 0.5f);
    g_br->SetColor(c);
    g_dc->FillEllipse(D2D1::Ellipse(o, 31 * u, 31 * u), g_br.Get());
    g_br->SetColor(D2D1::ColorF(0.03f, 0.05f, 0.04f, k));
    if (m.doneBad) {
        g_dc->DrawLine(D2D1::Point2F(o.x, o.y - 15 * u), D2D1::Point2F(o.x, o.y + 4 * u), g_br.Get(), 5.5f * u, g_round.Get());
        g_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(o.x, o.y + 14 * u), 3.4f * u, 3.4f * u), g_br.Get());
    } else {
        g_dc->DrawLine(D2D1::Point2F(o.x - 13 * u, o.y + 1 * u), D2D1::Point2F(o.x - 3 * u, o.y + 11 * u), g_br.Get(), 5.5f * u, g_round.Get());
        g_dc->DrawLine(D2D1::Point2F(o.x - 3 * u, o.y + 11 * u), D2D1::Point2F(o.x + 14 * u, o.y - 10 * u), g_br.Get(), 5.5f * u, g_round.Get());
    }
    text(m.doneTitle, g_fBig.Get(), x + 118 * u, y + 18 * u, w - 136 * u, 46 * u, rgba(1, 1, 1, 0.98f * k), 0);
    text(m.doneText, g_fMW.Get(), x + 120 * u, y + 62 * u, w - 138 * u, 50 * u, rgba(1, 1, 1, 0.80f * k), 0);
}
void drawMenu(const Shared& s, float dt, double t) {
    const MenuView& m = s.menu;
    g_menuA = g_instant ? (m.open ? 1.f : 0.f) : g_menuA + ((m.open ? 1.f : 0.f) - g_menuA) * std::min(1.f, dt * 11.f);
    if (m.note != g_menuNote) g_menuNote = m.note, g_menuNoteA = 1.f;
    g_menuNoteA = std::max(0.f, g_menuNoteA - dt * 2.2f);
    const float A = g_menuA;
    if (A < 0.01f) return;
    MenuLayout l = menuLayout(g_W, g_H, m.scale);
    const float u = l.u;
    if (g_menuUnit != u || !g_fM) menuFormats(u);
    const float slide = (1.f - easeOut(A)) * 22 * u;
    l.y0 += slide, l.catY += slide, l.rowY += slide;
    const D2D1_COLOR_F gold = rgba(1.f, 0.72f, 0.22f, A), white = rgba(1, 1, 1, 0.94f * A);
    // the game behind it a little darker, so the text stands
    g_br->SetColor(rgba(0, 0, 0, 0.32f * A));
    g_dc->FillRectangle(D2D1::RectF(0, 0, static_cast<float>(g_W), static_cast<float>(g_H)), g_br.Get());
    const D2D1_ROUNDED_RECT panel = D2D1::RoundedRect(D2D1::RectF(l.x0, l.y0, l.x0 + l.w, l.y0 + l.h), 20 * u, 20 * u);
    g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_ADD);
    for (int i = 0; i < 3; i++) {  // a soft glow around the panel
        g_br->SetColor(rgba(1.f, 0.45f, 0.05f, (0.030f + 0.05f * g_menuNoteA) * A));
        g_dc->DrawRoundedRectangle(panel, g_br.Get(), (6 + i * 9) * u);
    }
    g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
    g_br->SetColor(rgba(0.030f, 0.038f, 0.052f, 0.93f * A));
    g_dc->FillRoundedRectangle(panel, g_br.Get());
    g_br->SetColor(rgba(1.f, 0.66f, 0.16f, (0.30f + 0.4f * g_menuNoteA) * A));
    g_dc->DrawRoundedRectangle(panel, g_br.Get(), 1.3f * u);
    // the heading
    boltMark(l.x0 + 44 * u, l.y0 + 42 * u, 34 * u, gold);
    text(L"S P E E D F O R C E", g_fTiny.Get(), l.x0 + 72 * u, l.y0 + 16 * u, 300 * u, 16 * u, rgba(1.f, 0.74f, 0.25f, 0.85f * A), 0);
    text(TR("menu.title", "Settings"), g_fMH.Get(), l.x0 + 72 * u, l.y0 + 30 * u, 400 * u, 36 * u, white, 0);
    if (m.cat >= 0 && m.cat < m.nCats) {
        wchar_t b[64];
        swprintf(b, 64, L"%d / %d", std::min(m.total, m.top + m.sel + 1), m.total);
        text(b, g_fMS.Get(), l.x0 + l.w - 222 * u, l.y0 + 40 * u, 200 * u, 20 * u, rgba(1, 1, 1, 0.45f * A), 2);
    }
    g_br->SetColor(rgba(1.f, 0.66f, 0.16f, 0.22f * A));
    g_dc->DrawLine(D2D1::Point2F(l.x0 + 20 * u, l.y0 + 76 * u), D2D1::Point2F(l.x0 + l.w - 20 * u, l.y0 + 76 * u), g_br.Get(), 1.f * u);
    // the categories
    for (int i = 0; i < m.nCats && i < kMenuCats; i++) {
        const float y = l.catY + i * l.catH;
        const bool on = i == m.cat;
        if (on) {
            g_br->SetColor(rgba(1.f, 0.62f, 0.12f, 0.16f * A));
            g_dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(l.catX, y + 2 * u, l.catX + l.catW, y + l.catH - 2 * u), 9 * u, 9 * u), g_br.Get());
            g_br->SetColor(gold);
            g_dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(l.catX, y + 9 * u, l.catX + 4 * u, y + l.catH - 9 * u), 2 * u, 2 * u), g_br.Get());
        }
        text(m.cats[i], on ? g_fMB.Get() : g_fM.Get(), l.catX + 16 * u, y, l.catW - 20 * u, l.catH, on ? white : rgba(1, 1, 1, 0.58f * A), 0);
    }
    g_br->SetColor(rgba(1, 1, 1, 0.07f * A));
    g_dc->DrawLine(D2D1::Point2F(l.rowX - 10 * u, l.catY), D2D1::Point2F(l.rowX - 10 * u, l.catY + kMenuRows * l.rowH), g_br.Get(), 1.f * u);
    // the rows
    for (int i = 0; i < m.nRows && i < kMenuRows; i++) {
        const MenuRow& r = m.rows[i];
        const float y = l.rowY + i * l.rowH;
        const bool sel = i == m.sel;
        const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(D2D1::RectF(l.rowX, y + 2 * u, l.rowX + l.rowW, y + l.rowH - 2 * u), 9 * u, 9 * u);
        if (sel) {
            g_br->SetColor(rgba(1.f, 0.62f, 0.12f, 0.13f * A));
            g_dc->FillRoundedRectangle(rr, g_br.Get());
            g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_ADD);
            g_br->SetColor(rgba(1.f, 0.45f, 0.05f, 0.10f * A));
            g_dc->DrawRoundedRectangle(rr, g_br.Get(), 5 * u);
            g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
            g_br->SetColor(rgba(1.f, 0.70f, 0.20f, 0.75f * A));
            g_dc->DrawRoundedRectangle(rr, g_br.Get(), 1.2f * u);
        }
        const float cy = y + l.rowH * 0.5f;
        if (r.kind == 'A') {
            text(r.label, g_fMB.Get(), l.rowX, y, l.rowW, l.rowH, sel ? gold : rgba(1.f, 0.74f, 0.25f, 0.75f * A), 1);
            continue;
        }
        if (r.changed) {  // not the default: a small mark
            g_br->SetColor(rgba(1.f, 0.72f, 0.22f, 0.9f * A));
            g_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(l.rowX + 9 * u, cy), 2.6f * u, 2.6f * u), g_br.Get());
        }
        if (r.glow > 0) box(l.rowX, y + 2 * u, l.rowW, l.rowH - 4 * u, 9 * u, D2D1::ColorF(0.32f, 0.88f, 0.46f, 0.28f * r.glow * A));  // just set back
        text(r.label, g_fM.Get(), l.rowX + 20 * u, y, l.ctlX - l.rowX - 28 * u, l.rowH, sel ? white : rgba(1, 1, 1, 0.80f * A), 0);
        const float cr = l.ctlX + l.ctlW;  // the control's right edge
        if (r.kind == 'B') {
            const float pw = 46 * u, ph = 22 * u, px = cr - pw, py = cy - ph * 0.5f;
            g_br->SetColor(r.on ? rgba(1.f, 0.66f, 0.14f, 0.95f * A) : rgba(1, 1, 1, 0.16f * A));
            g_dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(px, py, px + pw, py + ph), ph * 0.5f, ph * 0.5f), g_br.Get());
            g_br->SetColor(r.on ? rgba(1.f, 0.98f, 0.92f, A) : rgba(0.82f, 0.84f, 0.88f, 0.9f * A));
            g_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(r.on ? px + pw - ph * 0.5f : px + ph * 0.5f, cy), ph * 0.5f - 3 * u, ph * 0.5f - 3 * u), g_br.Get());
            text(r.on ? TR("menu.on", "On") : TR("menu.off", "Off"), g_fM.Get(), l.ctlX, y, l.ctlW - pw - 12 * u, l.rowH, r.on ? white : rgba(1, 1, 1, 0.5f * A), 2);
        } else if (r.kind == 'F') {
            const float tw = 150 * u, tx = l.ctlX, k = clamp01(r.frac);
            g_br->SetColor(rgba(1, 1, 1, 0.14f * A));
            g_dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(tx, cy - 2.5f * u, tx + tw, cy + 2.5f * u), 2.5f * u, 2.5f * u), g_br.Get());
            g_br->SetColor(rgba(1.f, 0.66f, 0.14f, A));
            g_dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(tx, cy - 2.5f * u, tx + tw * k, cy + 2.5f * u), 2.5f * u, 2.5f * u), g_br.Get());
            if (sel) {
                g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_ADD);
                g_br->SetColor(rgba(1.f, 0.5f, 0.05f, 0.25f * A));
                g_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(tx + tw * k, cy), 13 * u, 13 * u), g_br.Get());
                g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
            }
            g_br->SetColor(rgba(1.f, 0.97f, 0.88f, A));
            g_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(tx + tw * k, cy), 6.5f * u, 6.5f * u), g_br.Get());
            text(r.value, g_fMB.Get(), tx + tw + 8 * u, y, l.ctlW - tw - 8 * u, l.rowH, white, 2);
        } else if (r.kind == 'C') {
            text(L"\u2039", g_fMB.Get(), l.ctlX, y - 1 * u, 22 * u, l.rowH, sel ? gold : rgba(1, 1, 1, 0.35f * A), 1);
            text(L"\u203A", g_fMB.Get(), cr - 22 * u, y - 1 * u, 22 * u, l.rowH, sel ? gold : rgba(1, 1, 1, 0.35f * A), 1);
            if (r.hasSwatch) swatch(l.ctlX + 34 * u, cy - 9 * u, 30 * u, 18 * u, u, r.swatch, A);
            text(r.value, g_fMB.Get(), l.ctlX + 22 * u + (r.hasSwatch ? 34 * u : 0), y, l.ctlW - 44 * u - (r.hasSwatch ? 34 * u : 0), l.rowH, white, 1);
        } else if (r.kind == 'W') {
            const float k = r.on ? 1.f : 0.45f;  // (only when "your own" is chosen above it)
            if (r.hasSwatch) swatch(cr - 54 * u, cy - 11 * u, 54 * u, 22 * u, u, r.swatch, k * A);
            text(r.value, g_fMB.Get(), l.ctlX, y, l.ctlW - 66 * u, l.rowH, rgba(1, 1, 1, 0.94f * k * A), 2);
        } else {  // a key or a pad button
            const bool cap = sel && m.capturing;
            const float kw = cap ? 210 * u : std::min(l.ctlW, std::max(130.f, 26 + 9.2f * wcslen(r.value)) * u), kx = cr - kw;
            const float pulse = cap ? 0.6f + 0.4f * std::sin(static_cast<float>(t) * 7.f) : 0.f;
            const D2D1_ROUNDED_RECT kr = D2D1::RoundedRect(D2D1::RectF(kx, cy - 13 * u, cr, cy + 13 * u), 7 * u, 7 * u);
            g_br->SetColor(cap ? rgba(1.f, 0.62f, 0.12f, (0.20f + 0.2f * pulse) * A) : rgba(1, 1, 1, 0.09f * A));
            g_dc->FillRoundedRectangle(kr, g_br.Get());
            g_br->SetColor(cap ? gold : r.clash ? D2D1_COLOR_F(D2D1::ColorF(1.f, 0.25f, 0.18f, 0.95f * A)) : rgba(1, 1, 1, 0.30f * A));
            g_dc->DrawRoundedRectangle(kr, g_br.Get(), 1.1f * u);
            text(cap ? TR("menu.press", "Press \u2026") : r.value, g_fMB.Get(), kx, cy - 13 * u, kw, 26 * u, white, 1);
        }
    }
    if (m.total > kMenuRows) {  // where we are in a long list
        const float bx = l.x0 + l.w - 12 * u, by = l.rowY + 4 * u, bh = kMenuRows * l.rowH - 8 * u;
        g_br->SetColor(rgba(1, 1, 1, 0.08f * A));
        g_dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx, by, bx + 4 * u, by + bh), 2 * u, 2 * u), g_br.Get());
        const float k0 = static_cast<float>(m.top) / m.total, k1 = static_cast<float>(m.top + kMenuRows) / m.total;
        g_br->SetColor(rgba(1.f, 0.70f, 0.20f, 0.8f * A));
        g_dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx, by + bh * k0, bx + 4 * u, by + bh * std::min(1.f, k1)), 2 * u, 2 * u), g_br.Get());
    }
    // the line of help, and how to work the menu
    const float hy = l.rowY + kMenuRows * l.rowH + 12 * u;
    g_br->SetColor(rgba(1, 1, 1, 0.07f * A));
    g_dc->DrawLine(D2D1::Point2F(l.x0 + 20 * u, hy - 6 * u), D2D1::Point2F(l.x0 + l.w - 20 * u, hy - 6 * u), g_br.Get(), 1.f * u);
    text(m.help, g_fMS.Get(), l.rowX + 4 * u, hy + 2 * u, l.rowW - 8 * u, 44 * u, rgba(1, 1, 1, 0.82f * A), 0);
    text(m.hint, g_fMS.Get(), l.x0 + 24 * u, l.y0 + l.h - 34 * u, l.w - 48 * u, 22 * u, rgba(1, 1, 1, 0.42f * A), 0);
    if (m.ask) drawAsk(m, l, A);
    if (m.wheel) drawWheel(m, l, A, t);
    if (m.done > 0) drawDone(m, l, A);
    if (m.cursor) {  // the pointer: a small gold arrow
        ComPtr<ID2D1PathGeometry> g;
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(g_d2f->CreatePathGeometry(&g)) && SUCCEEDED(g->Open(&sink))) {
            const float x = m.cx, y = m.cy, k = 1.15f * u;
            sink->BeginFigure(D2D1::Point2F(x, y), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(x, y + 19 * k));
            sink->AddLine(D2D1::Point2F(x + 5 * k, y + 14.5f * k));
            sink->AddLine(D2D1::Point2F(x + 13.5f * k, y + 14 * k));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            g_br->SetColor(rgba(1.f, 0.90f, 0.62f, A));
            g_dc->FillGeometry(g.Get(), g_br.Get());
            g_br->SetColor(rgba(0.05f, 0.05f, 0.06f, 0.9f * A));
            g_dc->DrawGeometry(g.Get(), g_br.Get(), 1.2f * u);
        }
    }
}

void drawScene(const Shared& s, double t, float dt) {
    const Frame& f = s.f;
    const Options& o = s.opt;
    g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
    if (o.vignette && (f.on || f.charge > 0 || t - s.pulseAt < 0.6)) drawVignette(s, dt, f.on ? std::max(f.fx, f.charge) : f.charge * 0.6f, t);
    drawHurt(f);

    g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_ADD);
    if (f.haveCam && f.haveBones) {
        Proj pr{&f, static_cast<float>(g_W), static_cast<float>(g_H), g_H * 0.5f / std::max(0.05f, f.tanHalfFov)};
        if (o.afterimages && f.on && f.speedster) drawAfterimages(s, pr);
    }
    // the flash over the whole screen
    const float fa = static_cast<float>(t - s.flashAt);
    if (o.flash && fa >= 0 && fa < 0.42f) {
        const float a = s.flashK * (1.f - fa / 0.42f) * (1.f - fa / 0.42f);
        g_br->SetColor(s.flashCol == 1 ? glow(1.f, 0.93f, 0.72f, 0.80f * a) : glow(1.f, 0.62f, 0.12f, 0.66f * a));
        g_dc->FillRectangle(D2D1::RectF(0, 0, static_cast<float>(g_W), static_cast<float>(g_H)), g_br.Get());
    }
    g_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
    drawHud(s, dt, t);
    drawFist(s, dt, t);
    drawMenu(s, dt, t);
}

// ---- the window and the devices
BOOL CALLBACK findGame(HWND w, LPARAM out) {
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(w) || w == g_wnd) return TRUE;
    wchar_t cls[64] = L"";
    GetClassNameW(w, cls, 64);
    if (!wcscmp(cls, L"ConsoleWindowClass") || !wcscmp(cls, L"ViceHookOverlay") || !wcscmp(cls, L"SpeedForceOverlay")) return TRUE;
    RECT r;
    GetClientRect(w, &r);
    auto* best = reinterpret_cast<std::pair<HWND, long>*>(out);
    const long area = (r.right - r.left) * (r.bottom - r.top);
    if (area > best->second) *best = {w, area};
    return TRUE;
}

LRESULT CALLBACK wndProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(w, m, a, b);
}

void makeFormats() {
    const float u = g_H / 1080.f;
    std::lock_guard<std::mutex> lk(g_mx);
    const float hu = u * g_sh.opt.hudScale;
    g_fontUnit = hu;
    const auto make = [](float size, DWRITE_FONT_WEIGHT wgt, ComPtr<IDWriteTextFormat>& out) {
        out.Reset();
        if (FAILED(g_dw->CreateTextFormat(L"Bahnschrift", nullptr, wgt, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, std::max(6.f, size), L"de-de", &out)))
            g_dw->CreateTextFormat(L"Segoe UI", nullptr, wgt, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, std::max(6.f, size), L"de-de", &out);
        if (out) {
            out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    };
    make(30 * hu, DWRITE_FONT_WEIGHT_SEMI_BOLD, g_fNum);
    make(13 * hu, DWRITE_FONT_WEIGHT_NORMAL, g_fSmall);
    make(10.5f * hu, DWRITE_FONT_WEIGHT_SEMI_BOLD, g_fTiny);
    make(22 * hu, DWRITE_FONT_WEIGHT_SEMI_BOLD, g_fMid);
    make(36 * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, g_fBanner);
    make(16 * u, DWRITE_FONT_WEIGHT_NORMAL, g_fSub);
}

bool makeTarget() {
    ComPtr<IDXGISurface> surf;
    if (FAILED(g_swap->GetBuffer(0, IID_PPV_ARGS(&surf)))) return false;
    const D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                                                               D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
    if (FAILED(g_dc->CreateBitmapFromDxgiSurface(surf.Get(), &bp, &g_target))) return false;
    g_dc->SetTarget(g_target.Get());
    g_dc->SetDpi(96.f, 96.f);
    ComPtr<ID3D11Texture2D> tex;
    g_rtv.Reset();
    if (FAILED(g_swap->GetBuffer(0, IID_PPV_ARGS(&tex))) || FAILED(g_d3d->CreateRenderTargetView(tex.Get(), nullptr, &g_rtv))) return false;
    return true;
}

// the devices and everything that draws, without a window
bool makeCore() {
    static const D3D_FEATURE_LEVEL lv[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, lv, 3, D3D11_SDK_VERSION, &g_d3d, nullptr, &g_ctx);
    if (FAILED(hr)) return log("gfx: no Direct3D device (%08lx)", hr), false;
    ComPtr<IDXGIDevice> dxgi;
    g_d3d.As(&dxgi);
    D2D1_FACTORY_OPTIONS fo = {};
    if (FAILED(hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &fo, reinterpret_cast<void**>(g_d2f.GetAddressOf()))))
        return log("gfx: no Direct2D (%08lx)", hr), false;
    if (FAILED(hr = g_d2f->CreateDevice(dxgi.Get(), &g_d2dev)) || FAILED(hr = g_d2dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &g_dc)))
        return log("gfx: no Direct2D device (%08lx)", hr), false;
    g_dc->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &g_br);
    g_d2f->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &g_round);
    g_d2f->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_ROUND), nullptr, 0, &g_flat);
    const D2D1_GRADIENT_STOP ss[] = {{0.f, D2D1::ColorF(0, 0, 0, 0.85f)}, {0.6f, D2D1::ColorF(0, 0, 0, 0.45f)}, {1.f, D2D1::ColorF(0, 0, 0, 0.f)}};
    g_dc->CreateGradientStopCollection(ss, 3, &g_shadeStops);
    // the slow world's look: nothing at the runner, a cool haze away from him; and a dark blue edge
    const D2D1_GRADIENT_STOP cs[] = {{0.00f, D2D1::ColorF(0.34f, 0.50f, 0.78f, 0.f)}, {0.13f, D2D1::ColorF(0.34f, 0.50f, 0.78f, 0.f)},
                                     {0.42f, D2D1::ColorF(0.32f, 0.48f, 0.78f, 0.70f)}, {1.00f, D2D1::ColorF(0.26f, 0.42f, 0.74f, 1.f)}};
    g_dc->CreateGradientStopCollection(cs, 4, &g_coolStops);
    const D2D1_GRADIENT_STOP es[] = {{0.00f, D2D1::ColorF(0.02f, 0.05f, 0.13f, 0.f)}, {0.58f, D2D1::ColorF(0.02f, 0.05f, 0.13f, 0.f)},
                                     {0.84f, D2D1::ColorF(0.02f, 0.05f, 0.13f, 0.45f)}, {1.00f, D2D1::ColorF(0.01f, 0.03f, 0.10f, 1.f)}};
    g_dc->CreateGradientStopCollection(es, 4, &g_edgeStops);
    if (FAILED(hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(g_dw.GetAddressOf()))))
        return log("gfx: no DirectWrite (%08lx)", hr), false;
    if (!streaks::init(g_d3d.Get(), g_ctx.Get())) log("gfx: no streaks (the rest of the overlay works)");
    if (!water::init(g_d3d.Get(), g_ctx.Get())) log("gfx: no water (the rest of the overlay works)");
    if (!vibe::init(g_d3d.Get(), g_ctx.Get())) log("gfx: no vibration (the rest of the overlay works)");
    if (!bolts::init(g_d3d.Get(), g_ctx.Get())) log("gfx: no bolts (the rest of the overlay works)");
    if (!air::init(g_d3d.Get(), g_ctx.Get())) log("gfx: no bent air (the rest of the overlay works)");
    return true;
}

bool makeDevices(int w, int h) {
    if (!makeCore()) return false;
    HRESULT hr;
    ComPtr<IDXGIDevice> dxgi;
    g_d3d.As(&dxgi);
    ComPtr<IDXGIFactory2> fac;
    if (FAILED(hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&fac)))) return log("gfx: no DXGI factory (%08lx)", hr), false;
    DXGI_SWAP_CHAIN_DESC1 d = {};
    d.Width = w, d.Height = h;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.Scaling = DXGI_SCALING_STRETCH;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    d.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    if (FAILED(hr = fac->CreateSwapChainForComposition(dxgi.Get(), &d, nullptr, &g_swap))) return log("gfx: no swap chain (%08lx)", hr), false;
    if (!makeTarget()) return log("gfx: no target bitmap"), false;
    if (FAILED(hr = DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&g_comp))) || FAILED(hr = g_comp->CreateTargetForHwnd(g_wnd, TRUE, &g_compTarget)) ||
        FAILED(hr = g_comp->CreateVisual(&g_visual)))
        return log("gfx: no composition (%08lx)", hr), false;
    g_visual->SetContent(g_swap.Get());
    g_compTarget->SetRoot(g_visual.Get());
    g_comp->Commit();
    g_W = w, g_H = h;
    makeFormats();
    return true;
}

bool resize(int w, int h) {
    g_dc->SetTarget(nullptr);
    g_target.Reset();
    g_rtv.Reset();
    g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    g_ctx->Flush();
    if (FAILED(g_swap->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0))) return false;
    if (!makeTarget()) return false;
    g_W = w, g_H = h;
    makeFormats();
    return true;
}

// a picture off the screen: for the dump and for the preview tool
struct Off {
    ComPtr<ID3D11Texture2D> tex, staging;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID2D1Bitmap1> bmp;
};
bool makeOff(Off& o, int w, int h) {
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w, td.Height = h, td.MipLevels = 1, td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(g_d3d->CreateTexture2D(&td, nullptr, &o.tex)) || FAILED(g_d3d->CreateRenderTargetView(o.tex.Get(), nullptr, &o.rtv))) return false;
    td.Usage = D3D11_USAGE_STAGING, td.BindFlags = 0, td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(g_d3d->CreateTexture2D(&td, nullptr, &o.staging))) return false;
    ComPtr<IDXGISurface> surf;
    o.tex.As(&surf);
    const D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                                                               D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
    return SUCCEEDED(g_dc->CreateBitmapFromDxgiSurface(surf.Get(), &bp, &o.bmp));
}
bool writePng(Off& o, const wchar_t* path) {
    g_ctx->CopyResource(o.staging.Get(), o.tex.Get());
    D3D11_MAPPED_SUBRESOURCE map = {};
    if (FAILED(g_ctx->Map(o.staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return false;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    const bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) && SUCCEEDED(wic->CreateStream(&stream)) &&
                    SUCCEEDED(stream->InitializeFromFilename(path, GENERIC_WRITE)) && SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
                    SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) &&
                    SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(g_W, g_H)) && SUCCEEDED(frame->SetPixelFormat(&fmt)) &&
                    SUCCEEDED(frame->WritePixels(g_H, map.RowPitch, map.RowPitch * g_H, static_cast<BYTE*>(map.pData))) && SUCCEEDED(frame->Commit()) &&
                    SUCCEEDED(enc->Commit());
    g_ctx->Unmap(o.staging.Get(), 0);
    return ok;
}

#ifdef SF_PREVIEW
void drawBackdrop(const Frame& f);
#endif

// One picture: the streaks with Direct3D, then everything else with Direct2D on top of them.
HRESULT renderInto(ID3D11RenderTargetView* rtv, ID2D1Bitmap1* bmp, const Shared& s, double t, float dt, const float bg[4], bool backdrop) {
    ID3D11RenderTargetView* none = nullptr;
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_ctx->ClearRenderTargetView(rtv, bg);
    g_dc->SetTarget(bmp);
#ifdef SF_PREVIEW
    if (backdrop) {
        g_ctx->OMSetRenderTargets(1, &none, nullptr);
        g_dc->BeginDraw();
        drawBackdrop(s.f);
        g_dc->EndDraw();
        g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    }
#else
    (void)backdrop;
#endif
    const Frame& f = s.f;
    bolts::body(f, s.opt, g_W, g_H);
#ifdef SF_PREVIEW
    if (backdrop && (f.phase > 0 || s.opt.air)) {
        ComPtr<ID3D11Resource> res;
        ComPtr<ID3D11Texture2D> tex;
        rtv->GetResource(&res);
        if (f.phase > 0) vibe::figure(f, g_W, g_H, rtv, bolts::bodyDepth());
        if (SUCCEEDED(res.As(&tex))) vibe::grab(tex.Get(), g_W, g_H);
    }
#endif
#ifndef SF_PREVIEW
    ComPtr<ID3D11Query> qd, q0, q1;  // a test picture also tells what the vibration costs the graphics card
    if (g_instant && f.phase > 0) {
        D3D11_QUERY_DESC d = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        g_d3d->CreateQuery(&d, &qd), d.Query = D3D11_QUERY_TIMESTAMP, g_d3d->CreateQuery(&d, &q0), g_d3d->CreateQuery(&d, &q1);
        g_ctx->Begin(qd.Get()), g_ctx->End(q0.Get());
    }
#endif
    const bool bent = s.opt.air && (f.attack || air::count() > 0 || t - storm::latest(s.storm) < 0.5);
    vibe::draw(f, s.opt, t, dt, g_W, g_H, rtv, bolts::bodyDepth(), g_game, bent);
    if (bent) air::draw(f, s.opt, s.storm, t, dt, g_W, g_H, rtv, vibe::picture(), bolts::bodyDepth());
    else air::clear();
#ifndef SF_PREVIEW
    if (qd) {
        g_ctx->End(q1.Get()), g_ctx->End(qd.Get()), g_ctx->Flush();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT j{};
        UINT64 a = 0, b = 0;
        for (int i = 0; i < 200 && g_ctx->GetData(qd.Get(), &j, sizeof j, 0) != S_OK; i++) Sleep(1);
        if (g_ctx->GetData(q0.Get(), &a, sizeof a, 0) == S_OK && g_ctx->GetData(q1.Get(), &b, sizeof b, 0) == S_OK && !j.Disjoint && j.Frequency)
            log("vibe: %.2f ms on the graphics card", (b - a) * 1000.0 / static_cast<double>(j.Frequency));
    }
#endif
    water::draw(f, s.opt, dt, g_W, g_H, rtv, bolts::bodyDepth());
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    if (s.opt.trails && f.on && f.haveCam && f.haveBones) streaks::draw(f, s.opt, s.hist, f.fx, g_W, g_H, bolts::bodyDepth());
    storm::draw(f, s.opt, s.storm, t, dt);  // before the bolts: they are drawn together
    if ((s.opt.bolts || s.opt.attacks) && f.haveCam && f.haveBones) {
        static std::vector<bolts::Born> born;
        born.clear();
        bolts::draw(f, s.opt, t, dt, s.opt.bolts ? std::max(f.on ? f.fx : 0.f, f.charge) * (1.f - f.calm) : 0.f, s.burstSeq, s.burstK, g_W, g_H, rtv, born);
        if (!born.empty()) {  // for their light and their sound in the game
            std::lock_guard<std::mutex> lk(g_mx);
            for (const bolts::Born& b : born) {
                if (b.zap) g_sh.zaps++;
                // the four biggest since the game last asked
                int i = g_sh.sparkN;
                if (i >= 4) {
                    i = 0;
                    for (int k = 1; k < 4; k++)
                        if (g_sh.sparkSize[k] < g_sh.sparkSize[i]) i = k;
                    if (g_sh.sparkSize[i] > b.size) continue;
                } else {
                    g_sh.sparkN++;
                }
                g_sh.sparkBone[i] = b.bone, g_sh.sparkCol[i] = b.col, g_sh.sparkSize[i] = b.size;
                memcpy(g_sh.sparkOff[i], b.off, sizeof(b.off));
            }
        }
    } else {
        bolts::clear(), storm::clear();
    }
    g_bolts = bolts::count() + storm::count();
    g_ctx->OMSetRenderTargets(1, &none, nullptr);
    g_dc->BeginDraw();
    drawScene(s, t, dt);
    return g_dc->EndDraw();
}

void savePng(const Shared& s, double t) {
#ifndef SF_PREVIEW
    static int warmed = 0;
    if ((s.f.phase > 0 || (s.f.handVibe > 0 && !s.f.ghosts)) && warmed < 4) {  // the game's picture and the place he is at have to be of the same moment
        if (!warmed++) vibe::warm(g_game, t, g_W, g_H);
        std::lock_guard<std::mutex> l(g_mx);
        g_sh.dumpAsked = true;
        return;
    }
    warmed = 0;
#endif
    Off off;
    if (!makeOff(off, g_W, g_H)) return log("gfx: dump: no bitmap");
    const bool clear = wcsstr(s.dumpPath, L"\\ov_") != nullptr;  // "ov_...": the overlay alone, to lay over a picture of the game
    const float bg[4] = {clear ? 0.f : 0.16f, clear ? 0.f : 0.19f, clear ? 0.f : 0.22f, clear ? 0.f : 1.f};  // a dull evening street, more or less
    g_instant = true;
    // A single picture while the overlay is hidden: its lightning lives longer than one picture. So the moments before it are
    // run through first (from where the last thing was set off, if that was just now), at 60 pictures a second.
    if (!IsWindowVisible(g_wnd)) {
        bolts::clear(), storm::clear(), air::clear();
        const double young = storm::youngest(s.storm, t), back = young < 1.4 ? young + 0.60 : 0.35;  // (what was set off shortly before it belongs to the picture too)
        static Shared w;
        w = s;
        for (int i = static_cast<int>(back * 60); i > 0; i--) {
            if (s.f.wall > 0 || s.f.slide > 0)
                for (int c = 0; c < 3; c++) {
                    const float d = s.f.wallV[c] * -i / 60.f;
                    w.f.cam[c] = s.f.cam[c] + d, w.f.wallP[c] = s.f.wallP[c] + d;
                    for (int q = 0; q < kBones; q++) w.f.bone[q][c] = s.f.bone[q][c] + d;
                }
            renderInto(off.rtv.Get(), off.bmp.Get(), w, t - i / 60.0, 1 / 60.f, bg, false);
        }
    }
    renderInto(off.rtv.Get(), off.bmp.Get(), s, t, 0.016f, bg, false);
    g_instant = false;
    g_dc->SetTarget(g_target.Get());
    const bool ok = writePng(off, s.dumpPath);
    log("gfx: dump %s: %d x %d, %d bolts, %d streak vertices, %s", ok ? "written" : "FAILED", g_W, g_H, bolts::count(), streaks::lastVerts(), water::state());
}

void threadMain() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    WNDCLASSW wc = {};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"SpeedForceOverlay";
    RegisterClassW(&wc);
    g_wnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"",
                            WS_POPUP, 0, 0, 640, 360, nullptr, nullptr, wc.hInstance, nullptr);
    bool ok = g_wnd != nullptr;
    if (ok) SetLayeredWindowAttributes(g_wnd, 0, 255, LWA_ALPHA);
    ok = ok && makeDevices(640, 360);
    if (!ok) {
        log("gfx: the overlay could not be made; the simple display is used instead");
        g_failed = true;
    } else {
        g_run = true;
        log("gfx: overlay ready");
    }
    bool visible = false;
    RECT placed = {};
    double lastFind = -10, fpsT = now(), drawnTick = -1;
    int frames = 0;
    float msAcc = 0;
    while (ok && !g_quit) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        const double t = now();
        if (t - lastFind > 1.0 || !IsWindow(g_game)) {
            lastFind = t;
            std::pair<HWND, long> best{nullptr, 0};
            EnumWindows(findGame, reinterpret_cast<LPARAM>(&best));
            g_game = best.first;
        }
        Shared s;
        {
            std::lock_guard<std::mutex> lk(g_mx);
            s = g_sh;
            g_sh.dumpAsked = false;
        }
        // something to show: the tick says so and is fresh (ticks stop in the pause menu), or an event is still running
        const bool fresh = t - s.f.t < 0.6;
        const bool event = t - s.flashAt < 0.45 || t - s.bannerAt < s.bannerLen || t < s.comboUntil || t - s.pulseAt < 0.6;
        const bool want = g_game && (g_anyFocus || GetForegroundWindow() == g_game) && fresh && (s.f.show || event || g_hudA > 0.02f || s.menu.open || g_menuA > 0.02f);
        if (!want) {
            if (visible) {
                ShowWindow(g_wnd, SW_HIDE);
                visible = false;
                g_visible = 0;
                bolts::clear(), storm::clear();
                g_hudA = 0;
                g_menuA = 0;
            }
            [[maybe_unused]] const bool ghosts = s.opt.test && g_game && s.f.ghosts > 0 && fresh && g_W >= 64;
#ifndef SF_PREVIEW
            if (ghosts) vibe::keep(s.f, t, g_W, g_H, g_game);
            else
#endif
            if (!s.dumpAsked) vibe::idle();  // the game is not in front: no pictures of it
            if (s.dumpAsked && g_game) {  // tests: a picture also while the window is hidden (the game in the background)
                RECT rc;
                GetClientRect(g_game, &rc);
                if (rc.right >= 64 && rc.bottom >= 64 && ((rc.right == g_W && rc.bottom == g_H) || resize(rc.right, rc.bottom))) {
                    if (g_fontUnit != g_H / 1080.f * s.opt.hudScale) makeFormats();
                    savePng(s, t);
                }
            }
            // (tests with the game in the background: his way over the water is remembered all the same, for the pictures)
            if (s.opt.test && s.f.on && t - s.f.t < 0.6) water::draw(s.f, s.opt, static_cast<float>(std::min(0.1, t - g_lastDraw)), 64, 64, nullptr, nullptr);
            else if (water::alive()) water::clear();
            Sleep(ghosts ? 4 : s.opt.test ? 12 : 30);
            g_lastDraw = t;
            continue;
        }
        RECT rc;
        POINT o = {0, 0};
        GetClientRect(g_game, &rc);
        ClientToScreen(g_game, &o);
        const RECT at = {o.x, o.y, o.x + rc.right, o.y + rc.bottom};
        const int w = rc.right, h = rc.bottom;
        if (w < 64 || h < 64) {
            Sleep(30);
            continue;
        }
        if (w != g_W || h != g_H) {
            if (!resize(w, h)) {
                log("gfx: resize to %d x %d failed", w, h);
                break;
            }
        }
        if (g_fontUnit != g_H / 1080.f * s.opt.hudScale) makeFormats();
        if (!visible || memcmp(&at, &placed, sizeof(RECT))) {
            SetWindowPos(g_wnd, HWND_TOPMOST, at.left, at.top, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            placed = at;
            if (!visible) log("gfx: overlay shown at %ld,%ld %d x %d", at.left, at.top, w, h);
            visible = true;
            g_visible = 1;
            g_w = w, g_h = h;
        }
        // A new picture only when the game has made a new one (the body and the camera come from its ticks), or after
        // 45 ms at the latest: at 35 frames a second in the city the overlay drew every picture twice, for nothing.
        if (s.f.t == drawnTick && t - g_lastDraw < 0.045 && !s.dumpAsked) {
            Sleep(2);
            continue;
        }
        drawnTick = s.f.t;
        const float dt = std::min(0.1f, std::max(0.001f, static_cast<float>(t - g_lastDraw)));
        g_lastDraw = t;
        const float clear[4] = {0, 0, 0, 0};
        const HRESULT hr = renderInto(g_rtv.Get(), g_target.Get(), s, t, dt, clear, false);
        msAcc += static_cast<float>((now() - t) * 1000.0);
        if (s.dumpAsked) savePng(s, t);
        if (g_fps > 100 && s.opt.quality < 3) g_interval = 2;
        if (FAILED(hr) || FAILED(g_swap->Present(g_interval, 0))) {
            log("gfx: drawing failed (%08lx): overlay off", hr);
            break;
        }
        frames++;
        g_streakVerts = streaks::lastVerts();
        if (t - fpsT >= 1.0) {
            g_fps = static_cast<int>(frames / (t - fpsT) + 0.5);
            g_drawMs = msAcc / std::max(1, frames);
            frames = 0, msAcc = 0, fpsT = t;
        }
    }
    g_run = false;
    g_visible = 0;
    bolts::clear(), storm::clear();
    g_fNum.Reset(), g_fSmall.Reset(), g_fMid.Reset(), g_fBanner.Reset(), g_fSub.Reset(), g_fTiny.Reset();
    g_fM.Reset(), g_fMB.Reset(), g_fMS.Reset(), g_fMH.Reset(), g_fMW.Reset(), g_fBig.Reset(), g_wheelBmp.Reset();
    g_menuUnit = 0;
    g_vigStops.Reset(), g_shadeStops.Reset(), g_coolStops.Reset(), g_edgeStops.Reset(), g_hurtStops.Reset(), g_round.Reset(), g_flat.Reset(), g_br.Reset(), g_target.Reset();
    streaks::shutdown();
    bolts::shutdown();
    vibe::shutdown();
    air::shutdown();
    water::shutdown();
    g_rtv.Reset(), g_ctx.Reset();
    g_visual.Reset(), g_compTarget.Reset(), g_comp.Reset(), g_dw.Reset(), g_dc.Reset(), g_d2dev.Reset(), g_d2f.Reset(), g_swap.Reset(), g_d3d.Reset();
    if (g_wnd) DestroyWindow(g_wnd);
    g_wnd = nullptr;
    UnregisterClassW(L"SpeedForceOverlay", GetModuleHandleW(nullptr));
    CoUninitialize();
}
}  // namespace

bool start() {
    if (g_thread.joinable()) return g_run;
    g_quit = false;
    g_failed = false;
    g_thread = std::thread(threadMain);
    for (int i = 0; i < 150 && !g_run && !g_failed; i++) Sleep(10);
    return g_run;
}
void stop() {
    g_quit = true;
    if (g_thread.joinable()) g_thread.join();
}
bool running() { return g_run; }
void setOptions(const Options& o) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_sh.opt = o;
}
void setMenu(const MenuView& m) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_sh.menu = m;
}
void size(int& w, int& h) { w = g_W, h = g_H; }
void publish(const Frame& f) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_sh.f = f;
    if (!f.on) g_sh.hist.clear();
    else if (f.haveBones) g_sh.hist.push(f);
}
void flash(float strength, int colour) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_sh.flashAt = now(), g_sh.flashK = strength, g_sh.flashCol = colour;
}
void pulse(float strength) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_sh.pulseAt = now(), g_sh.pulseK = strength;
}
void hit(int kind, const float* at, const float* dir, float strength, float ground, float bolts) {
    std::lock_guard<std::mutex> lk(g_mx);
    storm::Struck& s = g_sh.storm.struck[g_sh.storm.struckN++ % storm::kStruck];
    s.at = now(), s.kind = kind, s.k = strength, s.ground = ground, s.bolts = bolts;
    for (int i = 0; i < 3; i++) s.p[i] = at[i], s.d[i] = dir[i];
}
void thrown(const float* from, const float* to, float strength, float speed, float groundFrom, float groundTo) {
    std::lock_guard<std::mutex> lk(g_mx);
    storm::Thrown& s = g_sh.storm.thrown[g_sh.storm.thrownN++ % storm::kThrown];
    s.at = now(), s.k = strength, s.speed = speed, s.groundA = groundFrom, s.groundB = groundTo;
    for (int i = 0; i < 3; i++) s.a[i] = from[i], s.b[i] = to[i];
}
void later(double dt) {
    std::lock_guard<std::mutex> lk(g_mx);
    for (storm::Struck& s : g_sh.storm.struck) s.at += dt;
    for (storm::Thrown& s : g_sh.storm.thrown) s.at += dt;
}
void age(double secs) {
    std::lock_guard<std::mutex> lk(g_mx);
    storm::Events& e = g_sh.storm;
    if (e.struckN) e.struck[(e.struckN - 1) % storm::kStruck].at = now() - secs;
    if (e.thrownN) e.thrown[(e.thrownN - 1) % storm::kThrown].at = now() - secs;
}
void burst(float strength) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_sh.burstAt = now(), g_sh.burstK = strength, g_sh.burstSeq++;
}
void banner(const wchar_t* text, const wchar_t* sub, double seconds, bool lit) {
    std::lock_guard<std::mutex> lk(g_mx);
    wcsncpy_s(g_sh.banner, text ? text : L"", _TRUNCATE);
    wcsncpy_s(g_sh.bannerSub, sub ? sub : L"", _TRUNCATE);
    g_sh.bannerAt = now(), g_sh.bannerLen = seconds, g_sh.bannerLit = lit;
}
void combo(int count, int of, double seconds) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_sh.comboCount = count, g_sh.comboOf = of, g_sh.comboUntil = now() + seconds;
}
void dump(const wchar_t* path) {
    std::lock_guard<std::mutex> lk(g_mx);
    wcsncpy_s(g_sh.dumpPath, path, _TRUNCATE);
    g_sh.dumpAsked = true;
}
int takeSparks(Spark* out, int max) {
    std::lock_guard<std::mutex> lk(g_mx);
    const int n = std::min(max, g_sh.sparkN);
    for (int i = 0; i < n; i++) out[i] = Spark{g_sh.sparkBone[i], {g_sh.sparkOff[i][0], g_sh.sparkOff[i][1], g_sh.sparkOff[i][2]}, g_sh.sparkCol[i], g_sh.sparkSize[i]};
    g_sh.sparkN = 0;
    return n;
}
int takeZaps() {
    std::lock_guard<std::mutex> lk(g_mx);
    const int z = g_sh.zaps;
    g_sh.zaps = 0;
    return z;
}
void stats(char* out, int size) {
    snprintf(out, size, "overlay %s, %s, %d x %d, %d fps, %.2f ms a frame, %d bolts, %d streak vertices", g_run ? "running" : g_failed ? "FAILED" : "off",
             g_visible ? "shown" : "hidden", g_w.load(), g_h.load(), g_fps.load(), g_drawMs.load(), g_bolts.load(), g_streakVerts.load());
}

void liveAnyFocus(bool on) { g_anyFocus = on; }
#ifdef SF_PREVIEW
// ---- the preview tool (tools\preview.cpp): the same drawing, into a PNG, with a road and a figure behind it
namespace {
Off g_off;
int g_backdropKind = 0;
void drawBackdrop(const Frame& f) {
    const float W = static_cast<float>(g_W), H = static_cast<float>(g_H);
    Proj pr{&f, W, H, g_H * 0.5f / std::max(0.05f, f.tanHalfFov)};
    const bool day = g_backdropKind == 1;
    static ComPtr<ID2D1Bitmap1> photo;  // SF_BACK: a picture of the game behind it all
    static bool asked = false;
    if (!asked) {
        asked = true;
        wchar_t file[512] = L"";
        ComPtr<IWICImagingFactory> wic;
        ComPtr<IWICBitmapDecoder> dec;
        ComPtr<IWICBitmapFrameDecode> fr;
        ComPtr<IWICFormatConverter> conv;
        if (GetEnvironmentVariableW(L"SF_BACK", file, 512) && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
            SUCCEEDED(wic->CreateDecoderFromFilename(file, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) && SUCCEEDED(dec->GetFrame(0, &fr)) && SUCCEEDED(wic->CreateFormatConverter(&conv)) &&
            SUCCEEDED(conv->Initialize(fr.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
            g_dc->CreateBitmapFromWicBitmap(conv.Get(), nullptr, &photo);
    }
    if (photo) return g_dc->DrawBitmap(photo.Get(), D2D1::RectF(0, 0, W, H));
    const float gz = std::min(f.bone[bLFoot][2], f.bone[bRFoot][2]) - 0.10f;
    float hl = std::sqrt(f.fwd[0] * f.fwd[0] + f.fwd[1] * f.fwd[1]);
    const float fx = f.fwd[0] / hl, fy = f.fwd[1] / hl, rx = fy, ry = -fx;
    float x, y, z;
    const float far3[3] = {f.cam[0] + fx * 4000, f.cam[1] + fy * 4000, gz};
    float horizon = H * 0.4f;
    if (pr.to(far3, x, y, z)) horizon = y;
    g_br->SetColor(day ? D2D1::ColorF(0.62f, 0.70f, 0.80f, 1) : D2D1::ColorF(0.05f, 0.08f, 0.16f, 1));
    g_dc->FillRectangle(D2D1::RectF(0, 0, W, horizon), g_br.Get());
    g_br->SetColor(day ? D2D1::ColorF(0.36f, 0.36f, 0.37f, 1) : D2D1::ColorF(0.09f, 0.10f, 0.12f, 1));
    g_dc->FillRectangle(D2D1::RectF(0, horizon, W, H), g_br.Get());
    // houses: plain blocks left and right of the road
    for (int side = -1; side <= 1; side += 2)
        for (int i = 0; i < 14; i++) {
            const float along = 20.f + i * 38.f, out = side * (13.f + (i * 7 % 5));
            const float hgt = 14.f + (i * 13 % 9) * 6.f;
            const float base[3] = {f.cam[0] + fx * along + rx * out, f.cam[1] + fy * along + ry * out, gz};
            const float topP[3] = {base[0], base[1], gz + hgt};
            const float base2[3] = {base[0] + fx * 26 + rx * side * 0.f, base[1] + fy * 26, gz};
            float x0, y0, x1, y1, x2, y2, zz;
            if (!pr.to(base, x0, y0, zz) || !pr.to(topP, x1, y1, zz) || !pr.to(base2, x2, y2, zz)) continue;
            const float sh = 0.10f + 0.05f * (i % 3);
            g_br->SetColor(day ? D2D1::ColorF(0.50f + sh, 0.48f + sh, 0.44f + sh, 1) : D2D1::ColorF(0.05f + sh * 0.3f, 0.06f + sh * 0.3f, 0.09f + sh * 0.3f, 1));
            g_dc->FillRectangle(D2D1::RectF(std::min(x0, x2), y1, std::max(x0, x2), y0), g_br.Get());
        }
    // lane marks, fixed to the world along x = const lines near the runner's start
    for (int lane = -2; lane <= 2; lane++) {
        const float off = lane * 3.6f + 1.8f;
        for (int i = 0; i < 60; i++) {
            const float a0 = 1.5f + i * 9.f, a1 = a0 + 3.5f;
            const float p0[3] = {f.cam[0] + fx * a0 + rx * off, f.cam[1] + fy * a0 + ry * off, gz};
            const float p1[3] = {f.cam[0] + fx * a1 + rx * off, f.cam[1] + fy * a1 + ry * off, gz};
            float x0, y0, z0, x1, y1, z1;
            if (!pr.to(p0, x0, y0, z0) || !pr.to(p1, x1, y1, z1)) continue;
            g_br->SetColor(day ? D2D1::ColorF(0.80f, 0.78f, 0.70f, 0.8f) : D2D1::ColorF(0.35f, 0.34f, 0.30f, 0.7f));
            g_dc->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), g_br.Get(), std::max(1.f, 0.14f * pr.k / z0), g_flat.Get());
        }
    }
    // the runner: a plain figure in the suit's red
    static const int seg[][2] = {{bNeck, bChest},   {bChest, bPelvis}, {bChest, bLArm},   {bLArm, bLFore},   {bLFore, bLHand},  {bChest, bRArm},  {bRArm, bRFore},
                                 {bRFore, bRHand},  {bPelvis, bLThigh}, {bLThigh, bLCalf}, {bLCalf, bLFoot},  {bPelvis, bRThigh}, {bRThigh, bRCalf}, {bRCalf, bRFoot}};
    static const float wide[] = {0.12f, 0.30f, 0.14f, 0.10f, 0.08f, 0.14f, 0.10f, 0.08f, 0.20f, 0.16f, 0.11f, 0.20f, 0.16f, 0.11f};
    g_br->SetColor(day ? D2D1::ColorF(0.50f, 0.06f, 0.05f, 1) : D2D1::ColorF(0.30f, 0.05f, 0.04f, 1));
    for (int i = 0; i < 14; i++) {
        float x0, y0, z0, x1, y1, z1;
        if (!pr.to(f.bone[seg[i][0]], x0, y0, z0) || !pr.to(f.bone[seg[i][1]], x1, y1, z1)) continue;
        g_dc->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), g_br.Get(), wide[i] * pr.k / z0, g_round.Get());
    }
    if (pr.to(f.bone[bHead], x, y, z)) g_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 0.11f * pr.k / z, 0.12f * pr.k / z), g_br.Get());
}
}  // namespace

bool offlineStart(int w, int h) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (!makeCore()) return false;
    g_W = w, g_H = h;
    if (!makeOff(g_off, w, h)) return false;
    g_dc->SetDpi(96.f, 96.f);
    makeFormats();
    return true;
}
bool offlineDraw(float dt, int backdrop, const wchar_t* png) {
    Shared s;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        s = g_sh;
    }
    g_backdropKind = backdrop;
    const float bg[4] = {0, 0, 0, 1};
    const HRESULT hr = renderInto(g_off.rtv.Get(), g_off.bmp.Get(), s, now(), dt, bg, true);
    if (FAILED(hr)) return log("preview: drawing failed (%08lx)", hr), false;
    return png ? writePng(g_off, png) : true;
}
#endif

}  // namespace sf::gfx
