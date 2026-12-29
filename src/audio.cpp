// SpeedForce's sounds: see audio.h.
#include "audio.h"

#include <objbase.h>
#include <xaudio2.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "common.h"

namespace sf::audio {
namespace {
struct Sound {
    std::vector<BYTE> data;
    WAVEFORMATEX fmt = {};
    bool ok = false;
};
enum { sCrackle, sWind, sEnergy, sHeart, sWater, sPhase, sHand, sBang, sOff, sCharge, sLevel1, sLevel2, sLevel3, sZap1, sZap2, sZap3, sZap4, sWhoom, sRelease, sArrive, sPhaseOn, sPhaseOff, sPhaseThrough, sSwing, sHit, sImpact, sThunder, sBlast, sFist1, sFist2, sFist3, sFist4, sWhip, sBoom, sStab, sPull, sDash, sBullet1, sBullet2, sBullet3, sBullet4, sCount };
constexpr int kLoops = 7;  // the first sounds of the list
const wchar_t* const kFile[sCount] = {L"crackle.wav", L"wind.wav", L"energy.wav", L"heart.wav", L"water.wav", L"phase.wav", L"hand.wav", L"bang.wav", L"off.wav", L"charge.wav", L"level1.wav",
                                      L"level2.wav",  L"level3.wav", L"zap1.wav", L"zap2.wav", L"zap3.wav", L"zap4.wav", L"whoom.wav", L"release.wav", L"arrive.wav", L"phase_on.wav", L"phase_off.wav", L"phase_through.wav", L"swing.wav", L"hit.wav", L"impact.wav", L"thunder.wav", L"blast.wav",
                                      L"fist1.wav", L"fist2.wav", L"fist3.wav", L"fist4.wav", L"whip.wav", L"boom.wav", L"stab.wav", L"pull.wav", L"dash.wav",
                                      L"bullet1.wav", L"bullet2.wav", L"bullet3.wav", L"bullet4.wav"};
constexpr int kVoices = 24;  // (the many blows: each one a fist and a whip of air)

Sound g_snd[sCount];
IXAudio2* g_xa = nullptr;
IXAudio2MasteringVoice* g_master = nullptr;
IXAudio2SourceVoice* g_loop[kLoops] = {};
IXAudio2SourceVoice* g_shot[kVoices] = {};
int g_next = 0;
bool g_ready = false, g_tried = false;
float g_vol[kLoops] = {}, g_pitch = 1.f, g_slow = 0.f, g_water = 0.f, g_phase = 0.f, g_phaseIn = 0.f, g_hand = 0.f;
std::atomic<double> g_lastTick{0};
std::atomic<bool> g_quit{false}, g_muted{true};
Worker g_watch;

bool load(const std::wstring& path, Sound& s) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return false;
    char id[4];
    DWORD size = 0;
    bool haveFmt = false;
    if (fread(id, 1, 4, f) == 4 && !memcmp(id, "RIFF", 4) && fread(&size, 4, 1, f) == 1 && fread(id, 1, 4, f) == 4 && !memcmp(id, "WAVE", 4)) {
        while (fread(id, 1, 4, f) == 4 && fread(&size, 4, 1, f) == 1) {
            if (!memcmp(id, "fmt ", 4)) {
                BYTE buf[40] = {};
                const size_t n = std::min<size_t>(size, sizeof(buf));
                if (fread(buf, 1, n, f) != n) break;
                memcpy(&s.fmt, buf, std::min(n, sizeof(WAVEFORMATEX)));
                s.fmt.cbSize = 0;
                if (size > n) fseek(f, static_cast<long>(size - n), SEEK_CUR);
                haveFmt = true;
            } else if (!memcmp(id, "data", 4)) {
                s.data.resize(size);
                s.ok = haveFmt && fread(s.data.data(), 1, size, f) == size && s.fmt.wFormatTag == WAVE_FORMAT_PCM && size > 0;
                break;
            } else {
                fseek(f, static_cast<long>(size + (size & 1)), SEEK_CUR);
            }
        }
    }
    fclose(f);
    return s.ok;
}

void play(int which, float volume, float pitch = 1.f) {
    if (!g_ready || !cfg.sndOn || !g_snd[which].ok || volume <= 0.001f) return;
    IXAudio2SourceVoice* v = g_shot[g_next];
    g_next = (g_next + 1) % kVoices;
    if (!v) return;
    v->Stop(0);
    v->FlushSourceBuffers();
    XAUDIO2_BUFFER b = {};
    b.Flags = XAUDIO2_END_OF_STREAM;
    b.AudioBytes = static_cast<UINT32>(g_snd[which].data.size());
    b.pAudioData = g_snd[which].data.data();
    if (FAILED(v->SubmitSourceBuffer(&b))) return;
    v->SetVolume(std::min(2.f, volume * cfg.sndMaster));
    v->SetFrequencyRatio(std::min(2.f, std::max(0.5f, pitch)));
    v->Start(0);
}

// The script's ticks stop in the pause menu and when the game is not in front: then the loops must fall silent by
// themselves, so a small thread watches for that.
void watch() {
    while (!g_quit) {
        Sleep(80);
        const bool stale = now() - g_lastTick.load() > 0.35;
        if (stale && !g_muted.exchange(true)) {
            for (auto* v : g_loop)
                if (v) v->SetVolume(0.f);
        }
    }
}
}  // namespace

bool ready() { return g_ready; }

void init() {
    if (g_tried) return;
    g_tried = true;
    if (!cfg.sndOn) return;
    const std::wstring base = dir() + L"SpeedForce\\sounds\\";
    int loaded = 0;
    for (int i = 0; i < sCount; i++) loaded += load(base + kFile[i], g_snd[i]) ? 1 : 0;
    if (!loaded) return log("audio: no sounds found in mods\\SpeedForce\\sounds: sound off");
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    HRESULT hr = XAudio2Create(&g_xa, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (FAILED(hr) || FAILED(hr = g_xa->CreateMasteringVoice(&g_master))) {
        log("audio: XAudio2 did not start (%08lx): sound off", hr);
        if (g_xa) g_xa->Release(), g_xa = nullptr;
        return;
    }
    WAVEFORMATEX fmt = {};
    for (int i = 0; i < sCount; i++)
        if (g_snd[i].ok) fmt = g_snd[i].fmt;
    for (int i = 0; i < kLoops; i++) {
        if (!g_snd[i].ok || FAILED(g_xa->CreateSourceVoice(&g_loop[i], &g_snd[i].fmt, 0, 4.f))) {
            g_loop[i] = nullptr;
            continue;
        }
        XAUDIO2_BUFFER b = {};
        b.AudioBytes = static_cast<UINT32>(g_snd[i].data.size());
        b.pAudioData = g_snd[i].data.data();
        b.LoopCount = XAUDIO2_LOOP_INFINITE;
        g_loop[i]->SubmitSourceBuffer(&b);
        g_loop[i]->SetVolume(0.f);
        g_loop[i]->Start(0);
    }
    for (auto& v : g_shot)
        if (FAILED(g_xa->CreateSourceVoice(&v, &fmt, 0, 4.f))) v = nullptr;
    g_ready = true;
    g_quit = false;
    g_watch = std::thread(watch);
    log("audio: %d of %d sounds loaded, %d Hz", loaded, static_cast<int>(sCount), static_cast<int>(fmt.nSamplesPerSec));
}

void tick(bool on, float kmh, float limitKmh, float intensity, float dt) {
    if (!g_tried) init();
    if (!g_ready) return;
    g_lastTick = now();
    g_muted = false;
    const bool live = cfg.sndOn && gameInFront();
    const float top = std::min(1.f, kmh / std::max(50.f, limitKmh));
    const float run = std::min(1.f, kmh / 150.f);
    float want[kLoops] = {};
    if (live && on) want[sWater] = cfg.sndWater * g_water * (0.25f + 0.35f * run + 0.40f * std::min(1.f, kmh / 500.f));  // the roar and hiss of a run over water: fuller with the speed
    if (live && cfg.spdHeart) want[sHeart] = cfg.sndHeart * g_slow;
    if (live && intensity > 0.f) {
        // the crackle: there while charged, a little lower under the rush of a run
        want[sCrackle] = cfg.sndCrackle * (0.30f + 0.70f * intensity) * (1.f - 0.45f * run);
        if (on) {
            want[sWind] = cfg.sndWind * std::pow(run, 1.4f) * (0.55f + 0.45f * top);
            want[sEnergy] = cfg.sndWind * 0.55f * run * (0.3f + 0.7f * intensity) * (0.4f + 0.6f * top);
        }
    }
    if (live) want[sPhase] = cfg.sndPhase * g_phase * (0.75f + 0.45f * g_phaseIn);  // the hum of the vibration, fuller inside a door
    if (live) want[sHand] = cfg.sndAttack * 0.8f * g_hand;
    const float k = std::min(1.f, dt * 6.f);  // eased: no clicks, no jumps
    for (int i = 0; i < kLoops; i++) {
        g_vol[i] += (want[i] - g_vol[i]) * (i == sHand ? std::min(1.f, dt * 18.f) : k);
        if (g_loop[i]) g_loop[i]->SetVolume(std::min(2.f, g_vol[i] * cfg.sndMaster));
    }
    const float pitch = 0.72f + 0.55f * std::min(1.f, kmh / 500.f) + 0.25f * top;
    g_pitch += (pitch - g_pitch) * k;
    if (g_loop[sPhase]) g_loop[sPhase]->SetFrequencyRatio(0.94f + 0.06f * g_phase + 0.22f * g_phaseIn);
    if (g_loop[sWind]) g_loop[sWind]->SetFrequencyRatio(std::min(2.f, g_pitch));
    if (g_loop[sWater]) g_loop[sWater]->SetFrequencyRatio(std::min(2.f, 0.80f + 0.55f * top));
    if (g_loop[sEnergy]) g_loop[sEnergy]->SetFrequencyRatio(std::min(2.f, 0.8f + (g_pitch - 0.72f) * 1.1f));
}

void transform(bool on) { play(on ? sBang : sOff, cfg.sndBang); }
void charge() { play(sCharge, cfg.sndBang * 0.8f); }
void level(int level) { play(sLevel1 + std::min(2, std::max(0, level - 1)), cfg.sndLevel); }
void slow(bool on) { play(on ? sWhoom : sRelease, cfg.sndWhoom); }
void water(float amount) { g_water = amount < 0.f ? 0.f : amount > 1.f ? 1.f : amount; }
void phase(bool on) { play(on ? sPhaseOn : sPhaseOff, cfg.sndPhase); }
void phaseThrough() { play(sPhaseThrough, cfg.sndPhase * 1.1f); }
void phaseAmount(float amount, float in) { g_phase = amount, g_phaseIn = in; }
void swing(float v) { play(sSwing, cfg.sndAttack * 0.7f * v, 0.92f + 0.16f * (std::rand() % 100) / 100.f); }
void fist(int part, float v) {  // 0 the head, 1 the body, 2 from below, 3 from the side: never the same one twice
    static int last = -1;
    int w = part == 1 ? sFist3 : part == 2 ? sFist4 : part == 3 ? sFist2 : sFist1;
    if (w == last) w = sFist1 + (w - sFist1 + 1 + std::rand() % 3) % 4;
    last = w;
    play(w, cfg.sndAttack * 0.62f * v, 0.94f + 0.13f * (std::rand() % 100) / 100.f);
}
void whip(float v) { play(sWhip, cfg.sndAttack * 0.55f * v, 0.86f + 0.34f * (std::rand() % 100) / 100.f); }
void boom(float v) { play(sBoom, cfg.sndAttack * v, 0.97f + 0.06f * (std::rand() % 100) / 100.f); }
void stab(bool in) { play(in ? sStab : sPull, cfg.sndAttack * (in ? 1.0f : 0.8f), 0.96f + 0.08f * (std::rand() % 100) / 100.f); }
void dash(float v) { play(sDash, cfg.sndAttack * 0.8f * v, 0.94f + 0.12f * (std::rand() % 100) / 100.f); }
void bullet(float v) {
    static int k = 0;
    k = (k + 1 + std::rand() % 3) % 4;
    play(sBullet1 + k, cfg.sndAttack * 0.75f * v, 0.92f + 0.16f * (std::rand() % 100) / 100.f);
}
void hit(float v, float pitch) { play(sHit, cfg.sndAttack * v, pitch); }
void impact(float v) { play(sImpact, cfg.sndAttack * v, 0.96f + 0.08f * (std::rand() % 100) / 100.f); }
void thunder(float v) { play(sThunder, cfg.sndAttack * v); }
void blast(float v) { play(sBlast, cfg.sndAttack * v); }
void hand(float amount) { g_hand = amount; }
void arrive() { play(sArrive, cfg.sndArrive); }
void slowAmount(float amount) { g_slow = amount < 0.f ? 0.f : amount > 1.f ? 1.f : amount; }
void zap(float intensity) {
    play(sZap1 + std::rand() % 4, cfg.sndZap * (0.45f + 0.55f * intensity), 0.9f + 0.25f * (std::rand() % 100) / 100.f);
}

void onUnload() {
    g_quit = true;
    if (g_watch.joinable()) g_watch.join();
    g_ready = false;
    if (g_xa) {
        g_xa->StopEngine();
        for (auto& v : g_loop)
            if (v) v->DestroyVoice(), v = nullptr;
        for (auto& v : g_shot)
            if (v) v->DestroyVoice(), v = nullptr;
        if (g_master) g_master->DestroyVoice(), g_master = nullptr;
        g_xa->Release();
        g_xa = nullptr;
    }
    g_tried = false;
}
}  // namespace sf::audio
