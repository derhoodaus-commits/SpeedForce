#include "prof.h"

#include <algorithm>
#include <cstring>

#include "common.h"

namespace sf::prof {
namespace {
const char* const kNames[pCount] = {"input", "spares", "movement", "probes", "camera", "effects", "bones", "overlay"};

double g_tickStart = 0, g_lastT = 0;
int g_lastFrame = -1;
// the half-second bucket behind density()
double g_bStart = 0;
int g_bTicks = 0, g_bFrames = 0;
float g_density = 1.f;
bool g_dense = true;
float g_goodFor = 0.f, g_lowFor = 0.f;
// the ten-second report
double g_rStart = 0;
int g_rTicks = 0, g_rFrames = 0, g_rGaps[5] = {};  // gaps of 1, 2, 3, 4, 5+ frames
double g_rTick = 0, g_rTickMax = 0, g_rPart[pCount] = {}, g_rPartMax[pCount] = {};
int g_rCalls[pCount] = {};
bool g_rSpeed = false;
double g_lapT = 0;

// the self-test
struct Phase { const char* name; unsigned skip; bool bare; };
const Phase kPhases[] = {
    {"everything", 0, false},
    {"without effects", 1u << pFx | 1u << pDraw, false},
    {"without movement", 1u << pMove, false},
    {"input only", 1u << pFx | 1u << pDraw | 1u << pMove | 1u << pCamera | 1u << pSpares, false},
    {"nothing but the wait", ~0u, true},
};
constexpr int kPhaseCount = sizeof(kPhases) / sizeof(kPhases[0]);
constexpr double kPhaseTime = 2.0, kSettle = 0.5;
int g_phase = -1, g_tries = 0;
bool g_testDone = false;
double g_phaseStart = 0;
int g_pTicks = 0, g_pFrames = 0;
double g_pTick = 0;
float g_result[kPhaseCount] = {}, g_resultMs[kPhaseCount] = {};

void report(double t) {
    const double span = t - g_rStart;
    if (g_rTicks > 20 && g_rFrames > 0 && cfg.logSamples) {
        char parts[400] = "";
        size_t n = 0;
        for (int i = 0; i < pCount; i++) {
            if (g_rCalls[i] == 0) continue;
            n += snprintf(parts + n, sizeof(parts) - n, "%s%s %.2f (max %.1f)", n ? ", " : "", kNames[i], g_rPart[i] / g_rTicks, g_rPartMax[i]);
            if (i == pProbes) n += snprintf(parts + n, sizeof(parts) - n, " in %.1f probes", static_cast<double>(g_rCalls[i]) / g_rTicks);
            if (n >= sizeof(parts) - 1) break;
        }
        log("ticks: %.1f a second on %.0f %% of %.1f frames a second (gaps of 1/2/3/4/5+ frames: %d/%d/%d/%d/%d); a tick takes %.2f ms "
            "(longest %.1f): %s; speed mode %s",
            g_rTicks / span, 100.0 * g_rTicks / g_rFrames, g_rFrames / span, g_rGaps[0], g_rGaps[1], g_rGaps[2], g_rGaps[3], g_rGaps[4],
            g_rTick / g_rTicks, g_rTickMax, parts, g_rSpeed ? "on" : "off");
    }
    g_rStart = t;
    g_rTicks = g_rFrames = 0;
    g_rTick = g_rTickMax = 0;
    std::memset(g_rGaps, 0, sizeof(g_rGaps));
    std::memset(g_rPart, 0, sizeof(g_rPart));
    std::memset(g_rPartMax, 0, sizeof(g_rPartMax));
    std::memset(g_rCalls, 0, sizeof(g_rCalls));
}

void selfTest(double t, bool speedOn, bool standing, float dt) {
    if (!cfg.selfTest || g_testDone) return;
    if (g_phase < 0) {
        // only where it is needed and harmless: standing in the speed mode, the ticks sparse for three seconds
        g_lowFor = speedOn && standing && g_density < 0.75f ? g_lowFor + dt : 0.f;
        if (g_lowFor < 3.f) return;
        g_phase = 0;
        g_phaseStart = t;
        g_pTicks = g_pFrames = 0;
        g_pTick = 0;
        log("self-test: ticks on %.0f %% of the frames while standing; leaving parts out for %.0f s each", g_density * 100, kPhaseTime);
        return;
    }
    if (!kPhases[g_phase].bare && !(speedOn && standing)) {
        g_phase = -1;
        g_lowFor = 0.f;
        if (++g_tries >= 4) g_testDone = true;
        log("self-test: stopped (the player moved)%s", g_testDone ? "; not tried again" : "");
        return;
    }
    if (t - g_phaseStart < kPhaseTime) return;
    g_result[g_phase] = g_pFrames > 0 ? static_cast<float>(g_pTicks) / g_pFrames : 0.f;
    g_resultMs[g_phase] = g_pTicks > 0 ? static_cast<float>(g_pTick / g_pTicks) : 0.f;
    g_phase++;
    g_phaseStart = t;
    g_pTicks = g_pFrames = 0;
    g_pTick = 0;
    if (g_phase < kPhaseCount) return;
    g_phase = -1;
    g_testDone = true;
    char line[400] = "";
    size_t n = 0;
    for (int i = 0; i < kPhaseCount; i++)
        n += snprintf(line + n, sizeof(line) - n, "%s%s %.0f %% (%.2f ms a tick)", i ? ", " : "", kPhases[i].name, g_result[i] * 100, g_resultMs[i]);
    log("self-test: share of the frames with a tick: %s", line);
}
}  // namespace

void begin(double t, bool speedOn, bool standing) {
    const int frame = MISC::GET_FRAME_COUNT();
    const double gap = g_lastT > 0 ? t - g_lastT : 0;
    const int df = g_lastFrame >= 0 ? frame - g_lastFrame : 1;
    g_lastT = t;
    g_lastFrame = frame;
    g_tickStart = t;
    g_lapT = t;
    if (g_rStart == 0) g_rStart = t;
    if (g_bStart == 0) g_bStart = t;
    // a pause (the menu, another program in front, a loading screen) is not a sparse tick
    if (gap > 0.4 || df <= 0 || df > 40) {
        g_bStart = t;
        g_bTicks = g_bFrames = 0;
        g_rStart = t;
        g_rTicks = g_rFrames = 0;
        report(t);
        return;
    }
    g_bTicks++;
    g_bFrames += df;
    g_rTicks++;
    g_rFrames += df;
    g_rGaps[std::clamp(df, 1, 5) - 1]++;
    g_rSpeed = speedOn;
    if (g_phase >= 0 && t - g_phaseStart > kSettle) {
        g_pTicks++;
        g_pFrames += df;
    }
    if (t - g_bStart >= 0.5) {
        const float span = static_cast<float>(t - g_bStart);
        g_density = g_bFrames > 0 ? std::min(1.f, static_cast<float>(g_bTicks) / g_bFrames) : 1.f;
        g_goodFor = g_density >= 0.92f ? g_goodFor + span : 0.f;
        if (g_density < 0.8f) g_dense = false;
        else if (g_goodFor >= 1.5f) g_dense = true;
        g_bStart = t;
        g_bTicks = g_bFrames = 0;
    }
    selfTest(t, speedOn, standing, static_cast<float>(gap));
    if (t - g_rStart >= 10.0) report(t);
}

void end() {
    const double ms = (now() - g_tickStart) * 1000.0;
    g_rTick += ms;
    g_rTickMax = std::max(g_rTickMax, ms);
    if (g_phase >= 0) g_pTick += ms;
}

void lap(int part) {
    const double t = now(), ms = (t - g_lapT) * 1000.0;
    g_lapT = t;
    g_rPart[part] += ms;
    g_rPartMax[part] = std::max(g_rPartMax[part], ms);
    g_rCalls[part]++;
}

Scope::Scope(int p) : part(p), t0(now()) {}
Scope::~Scope() {
    const double ms = (now() - t0) * 1000.0;
    g_rPart[part] += ms;
    g_rPartMax[part] = std::max(g_rPartMax[part], ms);
    g_rCalls[part]++;
}

float density() { return g_density; }
bool dense() { return g_dense; }
bool skip(int part) { return g_phase >= 0 && (kPhases[g_phase].skip >> part & 1u); }
bool bare() { return g_phase >= 0 && kPhases[g_phase].bare; }
}  // namespace sf::prof
