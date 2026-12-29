// SpeedForce - the picture of the vibration while he phases.
//
// The overlay lies over the game and cannot change its picture. So it takes the picture of the game's own window (wincap.cpp: that
// window alone, on the graphics card, only while he vibrates, kept nowhere) and lays pieces of it back over the game: he
// himself, cut out along his body, several times a little beside himself, in other places every picture. That is a real
// blur of the real figure, whoever it is. Where his outline is, the background shimmers as over hot asphalt; the doubles
// carry the same bolts as his body (bolts.cpp draws them). In a door the line where his body cuts the leaf glows, and a ring runs out over it.
// Without that picture (an older Windows) the doubles are of light alone.
#include "tone.h"
#include "vibe.h"

#include "wincap.h"

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace sf {
void log(const char* fmt, ...);
}

namespace sf::gfx::vibe {
using Microsoft::WRL::ComPtr;
namespace {
const char kShader[] = R"(
cbuffer C : register(b0) {
    float4 scr;    // W, H, pixels a metre at one metre, the game's picture is there
    float4 amt;    // strength, in a door, just through one, how far the doubles stand off (metres)
    float4 tim;    // seconds, a number that changes every picture, his distance, the ring's age
    float4 cam, fwd, rgt, upv;
    float4 dAt;    // the door: its middle; w: there is one
    float4 dN;     // the way through it; w: half its thickness
    float4 dSz;    // width, height
    float4 dX;     // where he went through
    float4 step_;  // blur: one step
    float4 g[8];   // the doubles: offset in pixels, weight, warmth
    float4 part[2];  // only this part of him vibrates: from (pixels) to (pixels); depth there and there, how thick (pixels), on
};
Texture2D<float> tBody : register(t0);
Texture2D tA : register(t1);
Texture2D tB : register(t2);
Texture2D tCap : register(t3);
SamplerState sLin : register(s0);
struct FO { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
FO VSFull(uint id : SV_VertexID) {
    FO o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float hash(float2 p) { p = frac(p * float2(0.1031, 0.1030)); p += dot(p, p.yx + 33.33); return frac((p.x + p.y) * p.x); }
float noise(float2 p) {
    float2 i = floor(p), f = frac(p);
    f = f * f * (3 - 2 * f);
    return lerp(lerp(hash(i), hash(i + float2(1, 0)), f.x), lerp(hash(i + float2(0, 1)), hash(i + float2(1, 1)), f.x), f.y) * 2 - 1;
}
// his outline: 1 inside
float4 PSMask(FO i) : SV_Target {
    int2 p = int2(i.uv * scr.xy);
    float s = 0;
    [unroll] for (int y = 0; y < 2; y++) [unroll] for (int x = 0; x < 2; x++) {
        float b = tBody.Load(int3(p + int2(x, y), 0));
        float in_ = b < 1e5 ? 0.25 : 0;
        if (part[1].w > 0.5 && in_ > 0) {  // the forearm and the hand, more and more towards the fingers
            float2 a = part[0].xy, d = part[0].zw - a;
            float u = saturate(dot(p + 0.5 - a, d) / max(dot(d, d), 1));
            in_ *= smoothstep(1.25, 0.85, length(p + 0.5 - a - d * u) / part[1].z) * smoothstep(0.02, 0.38, u) * smoothstep(0.30, 0.16, abs(b - lerp(part[1].x, part[1].y, u)));
        }
        s += in_;
    }
    return s;
}
float4 PSBlur(FO i) : SV_Target {
    float2 s = step_.xy;
    float4 c = tA.SampleLevel(sLin, i.uv, 0) * 0.1964826;
    c += (tA.SampleLevel(sLin, i.uv + s * 1.411765, 0) + tA.SampleLevel(sLin, i.uv - s * 1.411765, 0)) * 0.2969069;
    c += (tA.SampleLevel(sLin, i.uv + s * 3.294118, 0) + tA.SampleLevel(sLin, i.uv - s * 3.294118, 0)) * 0.0944704;
    c += (tA.SampleLevel(sLin, i.uv + s * 5.176471, 0) + tA.SampleLevel(sLin, i.uv - s * 5.176471, 0)) * 0.0103814;
    return c;
}
float soft(float2 px) { return tA.SampleLevel(sLin, px / scr.xy, 0).r; }
float wide(float2 px) { return tB.SampleLevel(sLin, px / scr.xy, 0).r; }
float3 game(float2 px) { return tCap.SampleLevel(sLin, px / scr.xy, 0).rgb; }
static const float2 kTap_[9] = {float2(0, 0), float2(1, 0), float2(-1, 0), float2(0, 1), float2(0, -1), float2(0.7, 0.7), float2(-0.7, 0.7), float2(0.7, -0.7), float2(-0.7, -0.7)};
float4 over(float4 a, float3 c, float k) { return float4(a.rgb * (1 - k) + c * k, a.a + (1 - a.a) * k); }  // premultiplied

float4 PSVibe(FO i) : SV_Target {
    float2 p = i.pos.xy;
    float S = amt.x, pm = scr.z / tim.z;  // pixels a metre where he is
    float m0 = smoothstep(0.30, 0.70, soft(p)), w0 = wide(p);
    // the tremble runs over him in fine bands: each line of him stands a little beside the next
    float2 q = p / pm;  // metres
    float band = noise(float2(q.y * 5.5, tim.x * 26)) * 0.8 + noise(float2(q.y * 17 + 7, tim.x * 41 + 3)) * 0.2;
    float2 tr = float2(band * amt.w * 0.42 * pm, 0);
    float4 o = 0;
    // where the leaf of the door (or the wall it is in) stands before him he is behind it: little of all this is seen there
    float see = 1;
    if (dAt.w > 0.5) {
        float3 ry = fwd.xyz + rgt.xyz * ((p.x - scr.x * 0.5) / scr.z) + upv.xyz * ((scr.y * 0.5 - p.y) / scr.z);
        float dn = dot(ry, dN.xyz);
        if (abs(dn) > 1e-3) {
            float zz = dot(dAt.xyz - cam.xyz, dN.xyz) / dn;
            float3 r = cam.xyz + ry * zz - dAt.xyz;
            float2 e = float2(abs(dot(r, float3(-dN.y, dN.x, 0))), abs(r.z));
            float b = tBody.Load(int3(p, 0));
            float him = b < 1e5 ? b : tim.z;
            see = 1 - 0.88 * smoothstep(0, 0.35, dSz.x * 0.5 + 1.3 - e.x) * smoothstep(0, 0.20, dSz.y * 0.5 + 0.5 - e.y) * smoothstep(0.02, 0.12, him - zz) * (zz > 0.1);
        }
    }
    // ---- the air at his outline shimmers
    float ring = saturate(w0 * 2.2) * (1 - m0);
    if (scr.w > 0.5 && ring > 0.004) {
        float2 h = float2(noise(q * float2(9, 6) + float2(0, -tim.x * 9)), noise(q * float2(6, 9) + float2(5.3, tim.x * 11)));  // broad waves, as over hot air: fine ones turn grass into worms
        h *= saturate(min(min(p.x, scr.x - p.x), min(p.y, scr.y - p.y)) / 40);  // (never from beyond the edge of the picture: that is a row of stripes)
        o = over(o, game(p + h * pm * 0.011 * min(1, S) * smoothstep(0, 0.6, ring)), saturate(ring * 1.3) * min(1, S) * see);
    }
    // ---- the doubles: drawn out towards the side they stand on, the far ones first, he himself last and sharp
    float inner = m0 * saturate((0.86 - w0) * 1.9);
    [loop] for (int k = 7; k >= 1; k--) {
        float w = g[k].z;
        if (w <= 0.002) continue;
        float2 d = g[k].xy + tr;
        float3 c = 0;
        float cov = 0;
        int N = clamp((int)ceil(length(d) * 0.21), 6, 22);  // never more than three pixels apart: seen from near, six single edges showed
        [loop] for (int n = 0; n < N; n++) {  // from where he is to where the double is
            float u = (n + 0.5) / N;
            float2 at = p - d * (0.37 + 0.66 * u);
            float s = smoothstep(0.13, 0.52, soft(at)), v = s * (0.56 + 0.88 * u) * smoothstep(0, 0.12, 1 - u + 0.03);  // it thins out at its end
            cov += v;
            c += (scr.w > 0.5 ? game(at) : tone(float3(1.0, 0.46, 0.12)) * 0.6) * v;
        }
        if (cov < 0.02) continue;
        c /= cov, cov = saturate(cov / N * 1.04);
        float l = dot(c, float3(0.3, 0.59, 0.11));
        c = lerp(c, l * tone(float3(1.30, 0.74, 0.38)), 0.35 * g[k].w) * (1 + 0.25 * g[k].w);
        o = over(o, c, cov * w * see);
    }
    if (g[0].z > 0.002) {
        float2 at = p - g[0].xy - tr * 0.55;
        float m = smoothstep(0.42, 0.72, soft(at));
        if (scr.w > 0.5 && m > 0.01) {
            o = over(o, game(at), m * g[0].z * see);
        }
    }
    // ---- light: a breath of it within his own edge and round him (the bolts on him and on his doubles: bolts.cpp)
    float vein = 0.55 + 0.45 * noise(float2(q.x * 9 + tim.x * 5, q.y * 7 - tim.x * 8));
    o.rgb += tone(float3(1.0, 0.50, 0.12)) * inner * vein * 0.10 * S * see;
    float glow = w0 * w0 * (1 - m0) * (0.24 + 0.18 * amt.y) * S * see;
    o.rgb += tone(float3(1.0, 0.42, 0.07)) * glow;
    o.a = saturate(o.a + glow * td() * 1.6);  // (a dark colour throws a shadow where a bright one shines)
    // ---- the door
    if (dAt.w > 0.5 && (amt.y > 0.01 || amt.z > 0.01)) {
        float2 v = float2((p.x - scr.x * 0.5) / scr.z, (scr.y * 0.5 - p.y) / scr.z);
        float3 ray = fwd.xyz + rgt.xyz * v.x + upv.xyz * v.y;
        float body = tBody.Load(int3(p, 0));
        if (body < 1e5) {  // where the face of the leaf cuts him: a thin line, equally thin however he stands to it
            float3 r = cam.xyz + ray * body - dAt.xyz;
            float dd = dot(r, dN.xyz) * sign(dot(cam.xyz - dAt.xyz, dN.xyz)) - dN.w;
            dd += 0.020 * noise(float2(r.z * 16, tim.x * 9)) + 0.009 * noise(float2(r.z * 47, tim.x * 17));
            float wd = clamp(fwidth(dd), 0.0006, 0.010), x = abs(dd) / wd;
            float inl = smoothstep(0, 0.04, dSz.x * 0.5 - abs(dot(r, float3(-dN.y, dN.x, 0)))) * smoothstep(0, 0.04, dSz.y * 0.5 - abs(r.z)) * smoothstep(0.30, 0.55, soft(p));
            float cut = exp(-x * x * 0.30) + 0.22 * exp(-x * 0.22);
            cut *= inl * amt.y * (0.70 + 0.30 * noise(float2(r.z * 22, tim.x * 21)));
            o.rgb += (tone(float3(1.0, 0.55, 0.14)) * cut * 0.60 + tone(float3(1, 0.95, 0.82)) * cut * cut * 0.45) * S;
            o.a = saturate(o.a + cut * 0.35 * S);
        }
        float den = dot(ray, dN.xyz);
        if (abs(den) > 1e-3) {
            float z = dot(dAt.xyz - cam.xyz, dN.xyz) / den;
            float3 r = cam.xyz + ray * z - dAt.xyz;
            float3 sx = float3(-dN.y, dN.x, 0);
            float u = dot(r, sx), h = r.z;
            float leaf = smoothstep(0, 0.05, dSz.x * 0.5 - abs(u)) * smoothstep(0, 0.05, dSz.y * 0.5 - abs(h));
            float fade = smoothstep(0, 0.32, dSz.x * 0.5 - abs(u)) * smoothstep(0, 0.45, dSz.y * 0.5 - abs(h));  // the haze ends well before the edges
            float before = smoothstep(0.20, 0.85, soft(p)) * smoothstep(-0.02, 0.12, z - (body < 1e5 ? body : tim.z));  // he stands before it here
            leaf *= 1 - before, fade *= 1 - 0.70 * before;
            if (z > 0.2 && leaf + fade > 0) {
                float3 c = cam.xyz + ray * z - dX.xyz;
                float2 e = float2(dot(c, sx) * 1.25, c.z * 0.72);  // taller than wide, as he is
                float d = length(e) + 0.026 * noise(float2(atan2(e.y, e.x) * 7, tim.x * 8)) + 0.010 * noise(float2(atan2(e.y, e.x) * 31, tim.x * 19));
                float R = 0.30 + tim.w * 1.9;
                float rg = exp(-pow(abs(d - R) / 0.022, 1.3)) + 0.22 * exp(-abs(d - R) / 0.085) + 0.30 * exp(-pow(abs(d - R * 0.62) / 0.030, 1.3));
                rg *= 0.65 + 0.35 * noise(float2(atan2(e.y, e.x) * 9, tim.x * 14));
                float a = rg * amt.z * amt.z * leaf;
                float haze = exp(-d * 3.2) * (0.24 * amt.y + 0.28 * amt.z * amt.z) * fade * (0.8 + 0.2 * noise(e * 9 + tim.x * 3));
                o.rgb += (tone(float3(1.0, 0.60, 0.18)) * a + tone(float3(1.0, 0.92, 0.74)) * a * a * 0.6 + tone(float3(1.0, 0.46, 0.09)) * haze) * S;
                o.a = saturate(o.a + (a * lerp(0.3, 0.9, td()) + haze * lerp(0.2, 0.8, td())) * S);
            }
        }
    }
    return float4(min(o.rgb, 1), saturate(o.a));
}
)" R"(
// The arm with the knife: twenty stabs a second. part: elbow and point of the blade; g[0]: half its way to and fro (pixels), how much;
// g[1]: where the hand ends on the way from the elbow to the point
float4 PSStab(FO i) : SV_Target {
    float2 p = i.pos.xy, A = part[0].xy, d = part[0].zw - A, ax = g[0].xy;
    float R = part[1].z, S = g[0].z, L2 = max(dot(d, d), 1), hand = g[1].x;
    float2 n = float2(-d.y, d.x) / sqrt(L2);
    float4 o = 0;
    // The arm as it is in this very picture goes: what is beside it, on either side, is laid over it
    float u = saturate(dot(p - A, d) / L2);
    float2 off = p - A - d * u;
    float at = dot(off, n) / R, there = 0;
    [unroll] for (int t = 0; t < 9; t++) there += tBody.Load(int3(p + kTap_[t] * 2.5, 0)) < 1e5 ? 1 / 9.0 : 0;
    there = lerp(there, 1, smoothstep(hand - 0.05, hand + 0.05, u));
    float gone = smoothstep(1.05, 0.70, length(off) / R) * smoothstep(0.10, 0.42, u) * saturate(there * 1.6);
    if (gone > 0.01) {
        float3 l = 0, r = 0;
        [unroll] for (int k = 0; k < 4; k++) {
            float w = 1.15 + 0.22 * k;
            l += game(p - off - n * R * w) / 4, r += game(p - off + n * R * w) / 4;
        }
        o = over(o, lerp(l, r, smoothstep(-1, 1, at)), gone * S * 0.92);
    }
    // ... and it is laid where it has been in the time of one picture: all the way to and fro, longest where it turns round
    float3 c = 0;
    float cov = 0;
    const int N = 26;
    [loop] for (int j = 0; j < N; j++) {
        float x = -cos(3.14159 * (j + tim.y) / N);
        float2 q = p - ax * x;
        float uq = saturate(dot(q - A, d) / L2);
        q = p - ax * x * smoothstep(-0.10, 0.75, uq) + n * R * 0.10 * sin(j * 2.4 + tim.x * 60);
        uq = saturate(dot(q - A, d) / L2);
        float m = smoothstep(1.0, 0.62, length(q - A - d * uq) / R) * smoothstep(0.0, 0.22, uq);
        if (m < 0.01) continue;
        float on = lerp(tBody.Load(int3(q, 0)) < 1e5 ? 1 : 0, 0.55, smoothstep(hand - 0.03, hand + 0.05, uq));
        m *= on;
        c += game(q) * m, cov += m;
    }
    if (cov > 0.01) o = over(o, c / cov, saturate(cov / N * 1.35) * S);
    // a few of its places stand out of the blur: the afterimages
    static const float kAt[4] = {-1.0, -0.42, 0.30, 0.95};
    [loop] for (int h = 0; h < 4; h++) {
        float x = kAt[h] + 0.22 * (frac(tim.y * (h + 3) * 7.31) - 0.5);
        float2 q = p - ax * x;
        float uq = saturate(dot(q - A, d) / L2);
        q = p - ax * x * smoothstep(-0.10, 0.75, uq);
        uq = saturate(dot(q - A, d) / L2);
        float m = smoothstep(1.0, 0.70, length(q - A - d * uq) / R) * smoothstep(0.12, 0.45, uq);
        if (m < 0.01) continue;
        m *= lerp(tBody.Load(int3(q, 0)) < 1e5 ? 1 : 0, 0.35, smoothstep(hand - 0.03, hand + 0.05, uq));
        float3 s = 0;
        [unroll] for (int k = -2; k <= 2; k++) s += game(q + ax * k * 0.035) / 5;
        o = over(o, s * 1.06, m * 0.30 * S);
    }
    return o;
}
// the ghosts of his fists: the game's own pictures of a moment ago, only where his arms were in them
cbuffer G : register(b1) {
    float4 shot[4];      // z: weight
    float4 limb[96];     // 4 pictures x 3 moments x 2 arms x 2 bones: from, to; then the same for the arms now, 24 in all
    float4 gen;          // how thick an arm is (pixels), warmth, there is a picture of now, half his chest's width
    float4 went[4];      // how far his shoulders have gone since then (pixels): the ghosts hang on the shoulders of now
};
// fade: 1 = the upper arm (every other piece) fades out towards the shoulder, so that no cut end is seen
float arms(float2 p, int first, int n, float r, float fade) {
    float m = 0;
    [loop] for (int i = 0; i < n; i++) {
        float4 l = limb[first + i];
        float2 d = l.zw - l.xy;
        float u = saturate(dot(p - l.xy, d) / max(dot(d, d), 1));
        float w = (i & 1) == 0 ? lerp(1, smoothstep(0.15, 1.0, u), fade) : 1;
        m = max(m, w * smoothstep(1, 0.42, length(p - l.xy - d * u) / r));
    }
    return m;
}
static const float2 kTap[9] = {float2(0, 0), float2(1, 0), float2(-1, 0), float2(0, 1), float2(0, -1), float2(0.7, 0.7), float2(-0.7, 0.7), float2(0.7, -0.7), float2(-0.7, -0.7)};
float4 PSGhost(FO i) : SV_Target {
    // (0.16.0, 2026-12-24) Not cut out of older pictures any more: where an old arm lay over the other's skin and shirt pieces of
    // those came along, pink blots on him. His arm as it is now, its own outline and its own light, laid where it was.
    float2 p = i.pos.xy;
    float4 o = 0;
    float3 own = 0;  // the colour of his suit and how light it is just now, off his trunk: his arms are often behind the other one's
    float have = 0.001;
    [unroll] for (int h = 0; h < 10; h++) {
        float2 a_ = limb[60].xy, b_ = limb[60].zw, at = lerp(a_, b_, 0.22 + 0.13 * (h / 2)) + normalize(float2(a_.y - b_.y, b_.x - a_.x) + 1e-3) * gen.x * ((h & 1) ? 0.55 : -0.55);
        float on = tBody.Load(int3(at, 0)) < 1e5 ? 1 : 0;
        own += game(at) * on, have += on;
    }
    own /= have;
    float light = max(dot(own, float3(0.3, 0.59, 0.11)), 0.02);
    own = max(own, 0) / light;
    own = max(light, 0.07) * lerp(own, float3(own.r * 1.15, own.g * 0.80, own.b * 0.80), 0.7);
    float R = gen.x * 0.66;
    [loop] for (int n = 0; n < 4; n++) {  // the oldest first
        if (shot[n].z < 0.003) continue;
        [loop] for (int m = 1; m >= 0; m--) {
            float best = 0;
            float3 c = 0;
            [loop] for (int l = 0; l < 4; l++) {
                float4 A = limb[n * 12 + m * 4 + l], C = limb[48 + l];
                // each arm hangs on its own shoulder: moved by the middle of both, a drawn-back arm hung free as he turned
                float2 q = p - (limb[48 + (l & 2)].xy - limb[n * 12 + m * 4 + (l & 2)].xy);
                float2 e = A.zw - A.xy, f = C.zw - C.xy, d = q - A.xy;
                float le = max(length(e), 1), lf = max(length(f), 1);
                float2 eu = e / le, fu = f / lf;
                float s = dot(d, eu) / le, r = dot(d, float2(-eu.y, eu.x));
                float out_ = max(max(-s, s - 1) * le, 0) * 1.1, cap = sqrt(r * r + out_ * out_) / R;
                if (cap > 1) continue;
                float2 to = C.xy + fu * (s * lf) + float2(-fu.y, fu.x) * r;
                float on = 0;
                [unroll] for (int t = 0; t < 9; t++) on += tBody.Load(int3(to + kTap[t] * 2.2, 0)) < 1e5 ? 1 / 9.0 : 0;
                float far_ = smoothstep(1.8, 3.2, le / lf);  // seen nearly end on now: too little of it to lay it out
                float a = lerp(on * smoothstep(1, 0.72, cap), smoothstep(0.95, 0.45, cap), far_);
                if (a <= best) continue;
                float3 g_ = 0;
                [unroll] for (int k = 0; k < 5; k++) g_ += game(to + kTap[k] * 2) / 5;
                float lum = dot(g_, float3(0.3, 0.59, 0.11));
                c = lerp(g_, own * lerp(1, clamp(lum / light, 0.6, 1.6), 0.6), lerp(gen.y, 1, far_)), best = a;
            }
            o = over(o, c * tone(float3(1.45, 1.12, 1.05)) + tone(float3(1.0, 0.26, 0.05)) * 0.05, best * shot[n].z * (m ? 0.30 : 0.58));
        }
    }
    // (0.16.0) His own chest, face and the arms as they are now stay clear, but only where he really is: cut around him in the air
    // as well, a drawn-back elbow lost its shoulder and hung there as a red lump.
    float him = 0;
    [unroll] for (int t_ = 0; t_ < 9; t_++) him += tBody.Load(int3(p + kTap[t_] * 1.6, 0)) < 1e5 ? 1 / 9.0 : 0;
    o *= 1 - 0.90 * him * max(arms(p, 60, 1, gen.w, 0), arms(p, 61, 1, gen.w * 0.80, 0));
    return o * (1 - 0.92 * him * arms(p, 48, 12, gen.x * 0.62, 0));
}
// the preview's figure
float4 PSFigure(FO i) : SV_Target {
    int3 p = int3(i.pos.xy, 0);
    float b = tBody.Load(p);
    if (b > 1e5) discard;
    float zx = tBody.Load(p + int3(2, 0, 0)) - tBody.Load(p - int3(2, 0, 0)), zy = tBody.Load(p + int3(0, 2, 0)) - tBody.Load(p - int3(0, 2, 0));
    float k = scr.z / b / 4;
    float3 n = normalize(float3(-clamp(zx * k, -3, 3), clamp(zy * k, -3, 3), 1));
    float l = 0.25 + 0.75 * saturate(dot(n, normalize(float3(0.4, 0.7, 0.6))));
    float stripe = smoothstep(0.92, 1, sin(i.pos.y * 0.09)) ;
    return float4(lerp(float3(0.55, 0.05, 0.05), float3(0.85, 0.62, 0.15), stripe) * l, 1);
}
)";
struct Tex {
    ComPtr<ID3D11Texture2D> t;
    ComPtr<ID3D11RenderTargetView> r;
    ComPtr<ID3D11ShaderResourceView> s;
    int w = 0, h = 0;
};
struct Consts {
    float scr[4], amt[4], tim[4], cam[4], fwd[4], rgt[4], upv[4], dAt[4], dN[4], dSz[4], dX[4], step[4], g[8][4], part[2][4];
};
constexpr int kShots = 4, kMoments = 3, kLimbs = 4;  // pictures kept; moments of his arms to each; upper arm and forearm, left and right
struct Ghosts {
    float shot[kShots][4], limb[96][4], gen[4], went[kShots][4];
};
ComPtr<ID3D11Device> g_dev;
ComPtr<ID3D11DeviceContext> g_ctx;
ComPtr<ID3D11VertexShader> g_vs;
ComPtr<ID3D11PixelShader> g_psMask, g_psBlur, g_psVibe, g_psFigure, g_psGhost, g_psStab;
ComPtr<ID3D11Buffer> g_cb, g_cbG;
ComPtr<ID3D11BlendState> g_blNone, g_blOver;
ComPtr<ID3D11RasterizerState> g_rs;
ComPtr<ID3D11DepthStencilState> g_ds;
ComPtr<ID3D11SamplerState> g_smp;
Tex g_soft[2], g_wide[2], g_cap;
int g_w = 0, g_h = 0;
bool g_ok = false, g_have = false;
Consts K;
struct Arms { float l[kLimbs][4]; };
struct Shot {  // where his arms were a moment ago
    double at = -1;
    Arms a[kMoments];
} g_shot[kShots];
int g_shotN = 0;       // the next one to be written
double g_shotAt = -1;  // the clock of the ghosts stands still while the test holds the picture
Arms g_arms[kMoments];

bool makeTex(Tex& x, int w, int h, DXGI_FORMAT fmt, bool target = true) {
    x = Tex{};
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = w, d.Height = h, d.MipLevels = 1, d.ArraySize = 1, d.Format = fmt, d.SampleDesc.Count = 1, d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | (target ? D3D11_BIND_RENDER_TARGET : 0);
    x.w = w, x.h = h;
    return SUCCEEDED(g_dev->CreateTexture2D(&d, nullptr, &x.t)) && (!target || SUCCEEDED(g_dev->CreateRenderTargetView(x.t.Get(), nullptr, &x.r))) &&
           SUCCEEDED(g_dev->CreateShaderResourceView(x.t.Get(), nullptr, &x.s));
}
bool sizeTo(int w, int h) {
    if (w == g_w && h == g_h) return true;
    g_w = w, g_h = h, g_have = false;
    g_cap = Tex{};
    const DXGI_FORMAT one = DXGI_FORMAT_R16_FLOAT;
    const bool ok = makeTex(g_soft[0], w / 2, h / 2, one) && makeTex(g_soft[1], w / 2, h / 2, one) && makeTex(g_wide[0], w / 8, h / 8, one) && makeTex(g_wide[1], w / 8, h / 8, one) &&
                    true;
    if (!ok) log("vibe: no pictures of %d x %d", w, h), g_ok = false;
    return ok;
}
#ifndef SF_PREVIEW
bool takeGame(HWND wnd, double t) {  // true: a new one
    ComPtr<ID3D11Texture2D> tex;
    POINT in{};
    if (!wincap::take(g_dev.Get(), wnd, t, &tex, &in)) return false;  // nothing new: the last one is still good
    D3D11_TEXTURE2D_DESC d;
    tex->GetDesc(&d);
    if (!g_cap.t) makeTex(g_cap, g_w, g_h, d.Format, false);
    const long x0 = std::max(0L, in.x), y0 = std::max(0L, in.y), x1 = std::min<long>(d.Width, in.x + g_w), y1 = std::min<long>(d.Height, in.y + g_h);
    if (x1 > x0 && y1 > y0 && g_cap.t) {
        const D3D11_BOX b = {static_cast<UINT>(x0), static_cast<UINT>(y0), 0, static_cast<UINT>(x1), static_cast<UINT>(y1), 1};
        g_ctx->CopySubresourceRegion(g_cap.t.Get(), 0, x0 - in.x, y0 - in.y, 0, tex.Get(), 0, &b);
        g_have = true;
    }
    tex.Reset();
    wincap::done();
    return g_have;
}
#endif
void letGo() {
#ifndef SF_PREVIEW
    wincap::close();
#endif
    g_have = false;
    for (Shot& s : g_shot) s.at = -1;
}
void unbind() {
    ID3D11ShaderResourceView* none[8] = {};
    g_ctx->PSSetShaderResources(0, 8, none);
}
// a place in the world on the picture; false: behind the camera
bool onPicture(const Frame& f, const float* p, float W, float H, float& x, float& y, float& z) {
    const float d[3] = {p[0] - f.cam[0], p[1] - f.cam[1], p[2] - f.cam[2]}, k = H * 0.5f / std::max(0.05f, f.tanHalfFov);
    z = d[0] * f.fwd[0] + d[1] * f.fwd[1] + d[2] * f.fwd[2];
    if (z < 0.2f) return false;
    x = W * 0.5f + (d[0] * f.right[0] + d[1] * f.right[1] + d[2] * f.right[2]) / z * k, y = H * 0.5f - (d[0] * f.up[0] + d[1] * f.up[1] + d[2] * f.up[2]) / z * k;
    return true;
}
void fingers(const float* el, const float* ha, float* tip) {  // the bone is the wrist: the hand goes on from there
    const float d[3] = {ha[0] - el[0], ha[1] - el[1], ha[2] - el[2]}, l = std::max(0.05f, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
    for (int i = 0; i < 3; i++) tip[i] = ha[i] + d[i] / l * 0.13f;
}
bool armsNow(const Frame& f, float W, float H, Arms& a) {
    static const int from[2] = {bLArm, bRArm}, mid[2] = {bLFore, bRFore}, end[2] = {bLHand, bRHand};
    for (int s = 0; s < 2; s++) {
        float tip[3], z;
        fingers(f.bone[mid[s]], f.bone[end[s]], tip);
        float *u = a.l[s * 2], *l = a.l[s * 2 + 1];
        if (!onPicture(f, f.bone[from[s]], W, H, u[0], u[1], z) || !onPicture(f, f.bone[mid[s]], W, H, u[2], u[3], z) || !onPicture(f, tip, W, H, l[2], l[3], z)) return false;
        l[0] = u[2], l[1] = u[3];
    }
    return true;
}
#ifndef SF_PREVIEW
// Keeps the last few pictures of him (only a square round him) while he strikes.
void record(const Frame& f, HWND wnd, double t, int W, int H) {
    takeGame(wnd, t);
    if (f.held) return;
    Arms a;
    if (!armsNow(f, static_cast<float>(W), static_cast<float>(H), a)) return;
    g_arms[2] = g_arms[1], g_arms[1] = g_arms[0], g_arms[0] = a;
    g_shotAt = t;
    const Shot& last = g_shot[(g_shotN + kShots - 1) % kShots];
    if (t - last.at < 0.024) return;
    Shot& s = g_shot[g_shotN];
    s.at = t;
    memcpy(s.a, g_arms, sizeof g_arms);
    g_shotN = (g_shotN + 1) % kShots;
}
#endif
void send() {
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(g_ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    memcpy(m.pData, &K, sizeof K);
    g_ctx->Unmap(g_cb.Get(), 0);
}
void states() {
    const float bf[4] = {0, 0, 0, 0};
    g_ctx->IASetInputLayout(nullptr);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_vs.Get(), nullptr, 0);
    g_ctx->GSSetShader(nullptr, nullptr, 0), g_ctx->HSSetShader(nullptr, nullptr, 0), g_ctx->DSSetShader(nullptr, nullptr, 0);
    g_ctx->VSSetConstantBuffers(0, 1, g_cb.GetAddressOf());
    g_ctx->PSSetConstantBuffers(0, 1, g_cb.GetAddressOf());
    tone::bind(g_dev.Get(), g_ctx.Get());
    g_ctx->PSSetSamplers(0, 1, g_smp.GetAddressOf());
    g_ctx->RSSetState(g_rs.Get());
    g_ctx->OMSetDepthStencilState(g_ds.Get(), 0);
    g_ctx->OMSetBlendState(g_blNone.Get(), bf, 0xFFFFFFFF);
}
void pass(const Tex& dst, ID3D11PixelShader* ps, ID3D11ShaderResourceView* depth, ID3D11ShaderResourceView* src, float sx, float sy, ID3D11ShaderResourceView* const* shots = nullptr) {
    unbind();
    const D3D11_VIEWPORT vp = {0, 0, static_cast<float>(dst.w), static_cast<float>(dst.h), 0, 1};
    const D3D11_RECT r = {0, 0, dst.w, dst.h};
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->RSSetScissorRects(1, &r);
    ID3D11RenderTargetView* rt = dst.r.Get();
    g_ctx->OMSetRenderTargets(1, &rt, nullptr);
    K.step[0] = sx, K.step[1] = sy;
    send();
    g_ctx->PSSetShader(ps, nullptr, 0);
    ID3D11ShaderResourceView* v[2] = {depth, src};
    g_ctx->PSSetShaderResources(0, 2, v);
    if (shots) g_ctx->PSSetShaderResources(3, 5, shots);
    g_ctx->Draw(3, 0);
}
float rnd() { static uint32_t s = 0x9E3779B9u; s ^= s << 13, s ^= s >> 17, s ^= s << 5; return (s & 0xFFFFFF) / 16777216.f; }
void put(float* d, const float* s, float w) { d[0] = s[0], d[1] = s[1], d[2] = s[2], d[3] = w; }
}  // namespace

bool init(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    shutdown();
    g_dev = dev, g_ctx = ctx;
    HMODULE dll = LoadLibraryW(L"d3dcompiler_47.dll");
    const auto comp = dll ? reinterpret_cast<decltype(&D3DCompile)>(GetProcAddress(dll, "D3DCompile")) : nullptr;
    if (!comp) return log("vibe: no shader compiler"), false;
    const std::string src = std::string(tone::kHlsl) + kShader;
    const auto make = [&](const char* entry, const char* target, ComPtr<ID3DBlob>& out) {
        ComPtr<ID3DBlob> err;
        const HRESULT hr = comp(src.c_str(), src.size(), "vibe", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &err);
        if (FAILED(hr)) log("vibe: shader %s did not compile (%08lx): %s", entry, hr, err ? static_cast<const char*>(err->GetBufferPointer()) : "");
        return SUCCEEDED(hr);
    };
    ComPtr<ID3DBlob> v, a, b, c, d, e, st;
    if (!make("VSFull", "vs_4_0", v) || !make("PSMask", "ps_4_0", a) || !make("PSBlur", "ps_4_0", b) || !make("PSVibe", "ps_4_0", c) || !make("PSFigure", "ps_4_0", d) || !make("PSGhost", "ps_4_0", e) || !make("PSStab", "ps_4_0", st)) return false;
    bool ok = SUCCEEDED(dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &g_vs)) &&
              SUCCEEDED(dev->CreatePixelShader(a->GetBufferPointer(), a->GetBufferSize(), nullptr, &g_psMask)) &&
              SUCCEEDED(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_psBlur)) &&
              SUCCEEDED(dev->CreatePixelShader(c->GetBufferPointer(), c->GetBufferSize(), nullptr, &g_psVibe)) &&
              SUCCEEDED(dev->CreatePixelShader(d->GetBufferPointer(), d->GetBufferSize(), nullptr, &g_psFigure)) &&
              SUCCEEDED(dev->CreatePixelShader(e->GetBufferPointer(), e->GetBufferSize(), nullptr, &g_psGhost)) &&
              SUCCEEDED(dev->CreatePixelShader(st->GetBufferPointer(), st->GetBufferSize(), nullptr, &g_psStab));
    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_DYNAMIC, bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE, bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER, bd.ByteWidth = sizeof(Consts);
    ok = ok && SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &g_cb));
    bd.ByteWidth = sizeof(Ghosts);
    ok = ok && SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &g_cbG));
    D3D11_BLEND_DESC bl = {};
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    ok = ok && SUCCEEDED(dev->CreateBlendState(&bl, &g_blNone));
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlend = bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    ok = ok && SUCCEEDED(dev->CreateBlendState(&bl, &g_blOver));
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
    if (!ok) return log("vibe: a shader or state could not be made"), false;
    g_ok = true;
    log("vibe: ready");
    return true;
}
void shutdown() {
    letGo();
    g_ok = false, g_w = g_h = 0;
    g_vs.Reset(), g_psMask.Reset(), g_psBlur.Reset(), g_psVibe.Reset(), g_psFigure.Reset(), g_psGhost.Reset(), g_psStab.Reset(), g_cb.Reset(), g_cbG.Reset(), g_blNone.Reset(), g_blOver.Reset(), g_rs.Reset(), g_ds.Reset(), g_smp.Reset();
    g_soft[0] = g_soft[1] = g_wide[0] = g_wide[1] = g_cap = Tex{};
    for (Shot& s : g_shot) s = Shot{};
    g_ctx.Reset(), g_dev.Reset();
}
void idle() {
#ifndef SF_PREVIEW
    if (wincap::isOpen()) letGo();
#endif
}
#ifndef SF_PREVIEW
void warm(HWND wnd, double t, int W, int H) {  // tests: a single picture with the overlay hidden has to wait for the game's first one
    if (!g_ok || !sizeTo(W, H)) return;
    g_have = false;
    for (int i = 0; i < 40 && !g_have; i++) takeGame(wnd, t), Sleep(g_have ? 0 : 10);
}
#endif
const char* state() {
#ifndef SF_PREVIEW
    return wincap::state();
#else
    return "preview";
#endif
}

#ifndef SF_PREVIEW
void keep(const Frame& f, double t, int W, int H, HWND wnd) {  // tests, the overlay hidden: the ghosts need the moments before
    if (g_ok && f.haveCam && f.haveBones && sizeTo(W, H)) record(f, wnd, t, W, H);
}
#endif
namespace {
void drawGhosts(const Frame& f, int W, int H, ID3D11RenderTargetView* rtv, ID3D11ShaderResourceView* body) {
    Arms now;
    if (!g_have || !armsNow(f, static_cast<float>(W), static_cast<float>(H), now)) return;
    float x, y, z;
    if (!onPicture(f, f.bone[bChest], static_cast<float>(W), static_cast<float>(H), x, y, z)) return;
    const float k = H * 0.5f / std::max(0.05f, f.tanHalfFov);
    Ghosts G = {};
    int n = 0;
    for (int i = 0; i < kShots; i++) {  // the oldest first
        const Shot& s = g_shot[(g_shotN + i) % kShots];
        const float age = s.at < 0 ? 9.f : static_cast<float>(g_shotAt - s.at);
        G.shot[i][2] = age < 0.018f || age > 0.24f ? 0.f : f.ghosts * 0.96f * std::pow(1.f - age / 0.24f, 0.5f);
        memcpy(G.limb[i * kMoments * kLimbs], s.a, sizeof s.a);
        // He circles the man he hits and runs up to him: left where it was, an arm of a moment ago hung in the air a metre
        // behind him, cut off (M1, 2026-12-23). It moves along with his shoulders; seen from too far away it goes.
        const float(*then)[4] = G.limb + i * kMoments * kLimbs;
        const float(*cur)[4] = reinterpret_cast<const float(*)[4]>(&now);
        for (int c = 0; c < 2; c++) G.went[i][c] = 0.5f * ((cur[0][c] - then[0][c]) + (cur[2][c] - then[2][c]));
        const float off = std::hypot(G.went[i][0], G.went[i][1]) / (k / std::max(0.5f, z));  // metres
        G.shot[i][2] *= 1.f - std::clamp((off - 0.8f) / 0.6f, 0.f, 1.f);
        n += G.shot[i][2] > 0;
    }
    if (!n) return;
    Arms lately[kMoments] = {now, g_arms[0], g_arms[1]};
    memcpy(G.limb[kShots * kMoments * kLimbs], lately, sizeof lately);
    G.gen[0] = 0.115f * k / std::max(0.5f, z), G.gen[1] = 0.70f, G.gen[2] = 1.f, G.gen[3] = 0.21f * k / std::max(0.5f, z);
    const int own[2][2] = {{bPelvis, bNeck}, {bNeck, bHead}};
    for (int i = 0; i < 2; i++) {
        float* l = G.limb[(kShots + 1) * kMoments * kLimbs + i];
        float z2;
        if (!onPicture(f, f.bone[own[i][0]], static_cast<float>(W), static_cast<float>(H), l[0], l[1], z2) || !onPicture(f, f.bone[own[i][1]], static_cast<float>(W), static_cast<float>(H), l[2], l[3], z2))
            l[0] = l[1] = l[2] = l[3] = -1e4f;
    }
    const float scr[4] = {static_cast<float>(W), static_cast<float>(H), k, 1.f};
    memcpy(K.scr, scr, 16);
    states();
    send();
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(g_ctx->Map(g_cbG.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    memcpy(m.pData, &G, sizeof G);
    g_ctx->Unmap(g_cbG.Get(), 0);
    g_ctx->PSSetConstantBuffers(1, 1, g_cbG.GetAddressOf());
    unbind();
    const float R = 1.25f * k / std::max(0.5f, z), bf[4] = {0, 0, 0, 0};
    const D3D11_VIEWPORT vp = {0, 0, static_cast<float>(W), static_cast<float>(H), 0, 1};
    const D3D11_RECT r = {static_cast<LONG>(std::max(0.f, x - R)), static_cast<LONG>(std::max(0.f, y - R)), static_cast<LONG>(std::min(static_cast<float>(W), x + R)), static_cast<LONG>(std::min(static_cast<float>(H), y + R))};
    if (r.right <= r.left || r.bottom <= r.top) return;
    g_ctx->RSSetViewports(1, &vp), g_ctx->RSSetScissorRects(1, &r);
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_ctx->OMSetBlendState(g_blOver.Get(), bf, 0xFFFFFFFF);
    g_ctx->PSSetShader(g_psGhost.Get(), nullptr, 0);
    g_ctx->PSSetShaderResources(0, 1, &body);
    g_ctx->PSSetShaderResources(3, 1, g_cap.s.GetAddressOf());
    g_ctx->Draw(3, 0);
    unbind();
}
void drawStab(const Frame& f, double t, int W, int H, ID3D11RenderTargetView* rtv, ID3D11ShaderResourceView* body) {
    const float Wf = static_cast<float>(W), Hf = static_cast<float>(H), k = Hf * 0.5f / std::max(0.05f, f.tanHalfFov);
    const float *fo = f.bone[bRFore], *ha = f.bone[bRHand];
    float v[3], tip[3], a[3], b[3], h[3], h2[3], end[3];
    const float l = std::max(0.05f, std::sqrt((ha[0] - fo[0]) * (ha[0] - fo[0]) + (ha[1] - fo[1]) * (ha[1] - fo[1]) + (ha[2] - fo[2]) * (ha[2] - fo[2])));
    for (int i = 0; i < 3; i++) v[i] = (ha[i] - fo[i]) / l, tip[i] = ha[i] + v[i] * 0.11f, end[i] = ha[i] + f.stabAx[i];
    if (!onPicture(f, fo, Wf, Hf, a[0], a[1], a[2]) || !onPicture(f, tip, Wf, Hf, b[0], b[1], b[2]) || !onPicture(f, ha, Wf, Hf, h[0], h[1], h[2]) || !onPicture(f, end, Wf, Hf, h2[0], h2[1], h2[2])) return;
    memset(K.part, 0, sizeof K.part), memset(K.g, 0, sizeof K.g);
    const float pt[2][4] = {{a[0], a[1], b[0], b[1]}, {a[2], b[2], 0.085f * k / std::max(0.4f, h[2]), 2.f}};
    memcpy(K.part, pt, sizeof pt);
    K.g[0][0] = h2[0] - h[0], K.g[0][1] = h2[1] - h[1], K.g[0][2] = std::min(1.f, f.stab), K.g[1][0] = 2.f;
    const float scr[4] = {Wf, Hf, k, 1.f}, tm[4] = {static_cast<float>(std::fmod(t, 600.0)), rnd(), h[2], 0};
    memcpy(K.scr, scr, 16), memcpy(K.tim, tm, 16);
    states();
    send();
    const float r = (0.55f + 0.25f) * k / std::max(0.4f, h[2]), bf[4] = {0, 0, 0, 0};
    const D3D11_RECT rc = {static_cast<LONG>(std::max(0.f, h[0] - r)), static_cast<LONG>(std::max(0.f, h[1] - r)), static_cast<LONG>(std::min(Wf, h[0] + r)), static_cast<LONG>(std::min(Hf, h[1] + r))};
    if (rc.right <= rc.left || rc.bottom <= rc.top) return;
    const D3D11_VIEWPORT vp = {0, 0, Wf, Hf, 0, 1};
    unbind();
    g_ctx->RSSetViewports(1, &vp), g_ctx->RSSetScissorRects(1, &rc);
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_ctx->OMSetBlendState(g_blOver.Get(), bf, 0xFFFFFFFF);
    g_ctx->PSSetShader(g_psStab.Get(), nullptr, 0);
    ID3D11ShaderResourceView* sv[4] = {body, nullptr, nullptr, g_cap.s.Get()};
    g_ctx->PSSetShaderResources(0, 4, sv);
    g_ctx->Draw(3, 0);
    unbind();
}
}  // namespace
ID3D11ShaderResourceView* picture() { return g_ok && g_have ? g_cap.s.Get() : nullptr; }
void draw(const Frame& f, const Options& o, double t, float dt, int W, int H, ID3D11RenderTargetView* rtv, ID3D11ShaderResourceView* body, HWND wnd, bool more) {
    const bool whole = o.vibe && f.phase > 0.01f, hand = !whole && f.handVibe > 0.02f, ghosts = o.ghosts && f.ghosts > 0.f, stab = !whole && f.stab > 0.02f;
    if (!g_ok || !(whole || hand || ghosts || stab || more) || !f.haveCam || !f.haveBones || !body || W < 32 || H < 32) return idle();
    if (!sizeTo(W, H)) return;
#ifndef SF_PREVIEW
    if (ghosts) record(f, wnd, t, W, H);
    else takeGame(wnd, t);
#else
    (void)wnd;
#endif
    if (ghosts && f.ghosts > 0.05f) drawGhosts(f, W, H, rtv, body);
    if (stab && g_have) drawStab(f, t, W, H, rtv, body);
    if (!whole && !hand) return;
    const float Wf = static_cast<float>(W), Hf = static_cast<float>(H), k = Hf * 0.5f / std::max(0.05f, f.tanHalfFov);
    const float* c = f.bone[bChest];
    const float dist = std::max(0.6f, (c[0] - f.cam[0]) * f.fwd[0] + (c[1] - f.cam[1]) * f.fwd[1] + (c[2] - f.cam[2]) * f.fwd[2]);
    const float pm = k / dist, S = whole ? f.phase * o.vibeStrength : std::min(1.f, f.handVibe * 1.5f) * 1.25f;
    memset(K.part, 0, sizeof K.part);
    if (hand) {
        float tip[3], a[3], b[3];
        fingers(f.bone[bRFore], f.bone[bRHand], tip);
        if (!onPicture(f, f.bone[bRFore], Wf, Hf, a[0], a[1], a[2]) || !onPicture(f, tip, Wf, Hf, b[0], b[1], b[2])) return;
        const float pt[2][4] = {{a[0], a[1], b[0], b[1]}, {a[2], b[2], 0.105f * k / std::max(0.4f, b[2]), 1.f}};
        memcpy(K.part, pt, sizeof pt);
    }
    // ---- where the doubles are: he himself (0) a finger's breadth to and fro, two pairs of doubles left and right of him that
    // breathe, and now and then one that jumps far out. Eased, so that at any rate of pictures it is a tremble and not noise.
    static float at[8][2] = {};
    const float amp = (hand ? 0.030f : 0.040f) * o.vibeShift * (0.85f + 0.45f * f.phaseIn);
    static const float kReach[8] = {0.30f, 1.2f, 1.2f, 2.6f, 2.6f, 4.4f, 0.f, 0.f}, kWeight[8] = {0.62f, 0.62f, 0.62f, 0.42f, 0.42f, 0.20f, 0.f, 0.f};
    static float flip = 1.f, far_ = 1.f;
    flip = -flip;
    if (rnd() < dt * 9.f) far_ = -far_;
    for (int i = 0; i < 8; i++) {
        const float side = i == 0 ? flip : i == 5 ? far_ : i % 2 ? 1.f : -1.f;
        const float x = side * kReach[i] * (0.70f + 0.60f * rnd()), y = (rnd() - 0.5f) * 0.30f * kReach[i];
        const float e = 1.f - std::exp(-dt * (i ? 60.f : 140.f));
        at[i][0] += (x - at[i][0]) * e, at[i][1] += (y - at[i][1]) * e;
        K.g[i][0] = at[i][0] * amp * pm, K.g[i][1] = at[i][1] * amp * pm;
        K.g[i][2] = kWeight[i] * std::min(1.f, S) * (0.80f + 0.40f * rnd());
        K.g[i][3] = std::min(1.f, kReach[i] * 0.45f);
    }
    const float scr[4] = {Wf, Hf, k, g_have ? 1.f : 0.f}, am[4] = {S, f.phaseIn, f.phaseThrough, amp};
    const float tm[4] = {static_cast<float>(std::fmod(t, 600.0)), rnd(), dist, (1.f - f.phaseThrough) * 0.55f};
    memcpy(K.scr, scr, 16), memcpy(K.amt, am, 16), memcpy(K.tim, tm, 16);
    put(K.cam, f.cam, 0), put(K.fwd, f.fwd, 0), put(K.rgt, f.right, 0), put(K.upv, f.up, 0);
    put(K.dAt, f.doorAt, f.haveDoor ? 1.f : 0.f), put(K.dN, f.doorN, f.doorHalf), put(K.dX, f.doorX, 0);
    K.dSz[0] = f.doorW, K.dSz[1] = f.doorH;
    states();
    // ---- his outline, soft and wide
    const float px = std::max(0.6f, 0.020f * pm * 0.5f) / 3.f, wx = std::max(0.8f, 0.10f * pm / 8.f) / 3.f;
    pass(g_soft[0], g_psMask.Get(), body, nullptr, 0, 0);
    pass(g_soft[1], g_psBlur.Get(), nullptr, g_soft[0].s.Get(), px / g_soft[0].w, 0);
    pass(g_soft[0], g_psBlur.Get(), nullptr, g_soft[1].s.Get(), 0, px / g_soft[0].h);
    pass(g_wide[0], g_psBlur.Get(), nullptr, g_soft[0].s.Get(), wx / g_wide[0].w, 0);
    pass(g_wide[1], g_psBlur.Get(), nullptr, g_wide[0].s.Get(), 0, wx / g_wide[0].h);
    pass(g_wide[0], g_psBlur.Get(), nullptr, g_wide[1].s.Get(), wx / g_wide[0].w, 0);
    pass(g_wide[1], g_psBlur.Get(), nullptr, g_wide[0].s.Get(), 0, wx / g_wide[0].h);
    // ---- the picture: only where he is (and the door)
    float x0 = Wf, y0 = Hf, x1 = 0, y1 = 0;
    const auto cover = [&](const float* p, float r) {
        const float d[3] = {p[0] - f.cam[0], p[1] - f.cam[1], p[2] - f.cam[2]};
        const float z = d[0] * f.fwd[0] + d[1] * f.fwd[1] + d[2] * f.fwd[2];
        if (z < 0.25f) return void((x0 = y0 = 0, x1 = Wf, y1 = Hf));
        const float x = Wf * 0.5f + (d[0] * f.right[0] + d[1] * f.right[1] + d[2] * f.right[2]) / z * k, y = Hf * 0.5f - (d[0] * f.up[0] + d[1] * f.up[1] + d[2] * f.up[2]) / z * k;
        x0 = std::min(x0, x - r * k / z), x1 = std::max(x1, x + r * k / z), y0 = std::min(y0, y - r * k / z), y1 = std::max(y1, y + r * k / z);
    };
    if (hand) cover(f.bone[bRFore], 0.45f), cover(f.bone[bRHand], 0.55f);
    else
        for (int b = 0; b < kBones; b++) cover(f.bone[b], 0.85f);
    if (f.haveDoor && (f.phaseIn > 0.01f || f.phaseThrough > 0.01f)) cover(f.doorAt, 0.6f * (f.doorW + f.doorH));
    const D3D11_RECT r = {static_cast<LONG>(std::max(0.f, x0)), static_cast<LONG>(std::max(0.f, y0)), static_cast<LONG>(std::min(Wf, x1)), static_cast<LONG>(std::min(Hf, y1))};
    if (r.right > r.left && r.bottom > r.top) {
        const float bf[4] = {0, 0, 0, 0};
        const D3D11_VIEWPORT vp = {0, 0, Wf, Hf, 0, 1};
        unbind();
        g_ctx->RSSetViewports(1, &vp);
        g_ctx->RSSetScissorRects(1, &r);
        g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
        g_ctx->OMSetBlendState(g_blOver.Get(), bf, 0xFFFFFFFF);
        send();
        g_ctx->PSSetShader(g_psVibe.Get(), nullptr, 0);
        ID3D11ShaderResourceView* v[4] = {body, g_soft[0].s.Get(), g_wide[1].s.Get(), g_have ? g_cap.s.Get() : nullptr};
        g_ctx->PSSetShaderResources(0, 4, v);
        g_ctx->Draw(3, 0);
    }
    unbind();
}

#ifdef SF_PREVIEW
void figure(const Frame& f, int W, int H, ID3D11RenderTargetView* rtv, ID3D11ShaderResourceView* body) {
    if (!g_ok || !sizeTo(W, H)) return;
    const float scr[4] = {static_cast<float>(W), static_cast<float>(H), H * 0.5f / f.tanHalfFov, 1};
    memcpy(K.scr, scr, 16);
    states();
    unbind();
    const D3D11_VIEWPORT vp = {0, 0, scr[0], scr[1], 0, 1};
    const D3D11_RECT r = {0, 0, W, H};
    g_ctx->RSSetViewports(1, &vp), g_ctx->RSSetScissorRects(1, &r);
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    send();
    g_ctx->PSSetShader(g_psFigure.Get(), nullptr, 0);
    g_ctx->PSSetShaderResources(0, 1, &body);
    g_ctx->Draw(3, 0);
    unbind();
}
void grab(ID3D11Texture2D* from, int W, int H) {
    if (!g_ok || !sizeTo(W, H)) return;
    if (!g_cap.t) makeTex(g_cap, W, H, DXGI_FORMAT_B8G8R8A8_UNORM, false);
    g_ctx->CopyResource(g_cap.t.Get(), from);
    g_have = true;
}
#endif
}  // namespace sf::gfx::vibe
