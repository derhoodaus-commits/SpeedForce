// SpeedForce - the animation lab: how can Flash's own animation run at real-time speed while the world is slowed?
// (user, 2026-12-21: in the speedster's slow motion his arms and legs crawl too; "extremely important".)
//
// Only with [test] enabled = 1, driven by test commands (test.cpp: labts, labforce, labent, labrate, labcap, labscan,
// labdt, labhuman, laboff). What it measures, once a second, in the log:
//   limbs: how much the limbs move against each other, in metres per REAL second (the changes of the distances
//          foot-foot, foot-hip, hand-hand, hand-chest summed). At a sprint in normal time this is the reference; in a
//          world slowed to a tenth it falls to a tenth, and a method that works brings it back.
//   pose moved: how far those distances changed inside one tick across the forced updates (if at all).
// The ways tried:
//   labforce n a b   n calls of FORCE_PED_AI_AND_ANIMATION_UPDATE(ped, a, b) a tick (n may be 0.5: every other tick)
//   labent n a       n calls of FORCE_ENTITY_AI_AND_ANIMATION_UPDATE(ped, a) a tick
//   labrate v        SET_PED_MOVE_RATE_OVERRIDE(ped, v) every tick
//   labcap v         the game's cap on that rate (the float 1.15 at game+0x616264C, Kerosene/ViceHook notes) set to v
//   labscan k        find the game's own variables: k=1 those that follow the time scale, 2 the frame's time step
//                    (GET_FRAME_TIME), 3 the unscaled step (GET_SYSTEM_TIME_STEP)
//   labdt m a b      with the frame-step variables found: write step x m, one forced update (a, b), write it back
// Every memory access is guarded; a fault switches the lab's memory work off for the session.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "make.h"
#include "attack.h"
#include "collide.h"
#include "common.h"
#include "pose.h"
#include "movement.h"
#include "knife.h"
#include "police.h"
#include "fx.h"
#include "hurt.h"
#include "swap.h"
#include "wanted.h"

namespace sf::lab {
namespace {
using A = uintptr_t;
constexpr uint32_t kBuild = 1794606036u;  // Xbox Series 1.0.2.1
constexpr A kImageSize = 0x0B06D000, kRateCapRva = 0x0616264C;

bool g_on = false;
float g_ts = 1.f;         // held time scale (1: not held)
bool g_human = false;
bool g_free = false;      // labfree: the movement's free mode with the held time scale
float g_tree = 0;         // labtree f: the player's motion trees' time step x f (timewarp.cpp); 0 = not ours
double g_walkUntil = 0;   // labwalk s [sprint]: the game's own walking, by its controls
bool g_walkSprint = false;
float g_walkHead = 999.f;  // labgo: the heading, whichever way the camera looks
float g_walkAmount = 1.f, g_walkSide = 0.f;  // labwalk s sprint amount side: how far the stick is pushed
struct Press { uint32_t hash; double until; char name[40]; };
bool g_tasks = false, g_taskOn[640] = {};
Press g_press[6] = {};     // labpress NAME seconds: the game's own controls, held for it
int g_act = -1;            // the bits of what the player is doing, logged when they change
double g_actT = 0;
bool g_clip = false;       // labclip 1: no endless clip for the player while testing
int g_labShots = 0;        // labshot N: so many of the mod's own shots still to fire
double g_labShotT = 0;
bool g_labShotOwned = true;
bool g_gun = false;        // labgun: the weapon, its ammunition and the wanted level into the log
uint32_t g_gunOrig = 0;    // what he held before the lab gave him his best weapon
bool g_gunHaveOrig = false;
int g_ammoLast = -1, g_shots = 0, g_shotsAll = 0;
double g_shotFirst = 0, g_shotLast = 0;
int g_vel = 0;             // labvel 1: the body's pace by velocity; 2: by position
float g_velRead = 0, g_velKept = 0;
int g_velTicks = 0;
Vector3 g_velSet = {};
float g_force = 0, g_ent = 0, g_rate = 0;
float g_pushX = 0, g_pushY = 0;
double g_pushUntil = 0;
bool g_pushWorld = false;
BOOL g_fa = FALSE, g_fb = FALSE, g_ea = FALSE;
float g_dtMult = 0;
BOOL g_da = FALSE, g_db = FALSE;
float g_stepMult = 0;      // labstep m mask: the frame-step slots x m at the end of our tick and NOT written back
unsigned g_stepMask = 0;   //   (the game writes them anew next frame); mask: which of the slots found, bit by bit
Vector3 g_lastPos;
bool g_haveLastPos = false;
float g_path = 0;          // metres Flash moved, for the real speed
int g_timer0 = 0;          // the game's timer at the second's start
float g_forceAcc = 0, g_entAcc = 0;
bool g_tsHeld = false;
bool g_memOk = true;

// ---- the measure
const char* const kBones[6] = {"SKEL_L_Foot", "SKEL_R_Foot", "SKEL_L_Hand", "SKEL_R_Hand", "SKEL_Pelvis", "SKEL_Spine3"};
Ped g_ped;
int g_bone[6];
float g_prev[5];
bool g_havePrev = false;
double g_secT = 0, g_lastT = 0;
float g_limbSum = 0, g_poseSum = 0, g_gameDt = 0, g_sysDt = 0, g_realDt = 0;
int g_ticks = 0, g_calls = 0;

bool distances(const Ped& p, float d[5]) {
    Vector3 b[6];
    for (int i = 0; i < 6; i++) {
        if (g_bone[i] <= 0) return false;
        b[i] = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, g_bone[i]);
    }
    const auto dist = [&](int i, int k) {
        const float x = b[i].x - b[k].x, y = b[i].y - b[k].y, z = b[i].z - b[k].z;
        return std::sqrt(x * x + y * y + z * z);
    };
    d[0] = dist(0, 1), d[1] = dist(0, 4), d[2] = dist(1, 4), d[3] = dist(2, 3), d[4] = dist(2, 5);
    return true;
}

// ---- memory
bool readable(A p, size_t n) {
    MEMORY_BASIC_INFORMATION mi;
    for (A q = p & ~A(0xFFF); q < p + n; q += 0x1000)
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
            return false;
    return true;
}
A base() {
    if (getGameVersion() != kBuild) return 0;
    return reinterpret_cast<A>(getGameBase());
}

// the cap on the move rate
float g_capWas = 0;
bool g_capSet = false;
bool guardedCap(float v, float* was) {
    __try {
        float* f = reinterpret_cast<float*>(base() + kRateCapRva);
        *was = *f;
        if (v <= 0.f) return true;
        DWORD old = 0;
        if (!VirtualProtect(f, 4, PAGE_READWRITE, &old)) return false;
        *f = v;
        DWORD dummy = 0;
        VirtualProtect(f, 4, old, &dummy);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void cap(float v) {
    if (!base() || !readable(base() + kRateCapRva, 4)) return log("lab: no cap here (another build, or not readable)");
    float was = 0;
    if (!guardedCap(0.f, &was)) return log("lab: the cap can't be read");
    if (!g_capSet && (was < 1.149f || was > 1.151f)) return log("lab: the float at the cap's place is %.4f, not 1.15: left alone", was);
    if (!g_capSet) g_capWas = was;
    const float to = v > 0.f ? v : g_capWas;
    if (!guardedCap(to, &was)) return log("lab: the cap can't be written");
    g_capSet = v > 0.f;
    log("lab: move rate cap %.3f -> %.3f", was, to);
}

// the scan: the float slots in the game image's writable data that hold V at every pass
std::vector<A> g_slots;
int g_scanKind = 0, g_scanPass = 0;
int guardedScan(float v, bool first) {
    __try {
        const A b = base();
        if (!b) return -1;
        if (first) {
            g_slots.clear();
            MEMORY_BASIC_INFORMATION mi;
            for (A q = b; q < b + kImageSize;) {
                if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi))) break;
                const A rb = reinterpret_cast<A>(mi.BaseAddress), re = rb + mi.RegionSize;
                const bool data = mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
                                  (mi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
                if (data)
                    for (A p = std::max(rb, q); p + 4 <= re && p + 4 <= b + kImageSize; p += 4)
                        if (*reinterpret_cast<const float*>(p) == v && g_slots.size() < 200000) g_slots.push_back(p);
                q = re;
            }
        } else {
            size_t k = 0;
            for (A p : g_slots)
                if (*reinterpret_cast<const float*>(p) == v) g_slots[k++] = p;
            g_slots.resize(k);
        }
        return static_cast<int>(g_slots.size());
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
std::vector<A> g_dtSlots;  // the frame's time step, as found by labscan 2
bool guardedScale(const std::vector<A>& s, float m, float* saved) {
    __try {
        for (size_t i = 0; i < s.size(); i++) {
            float* f = reinterpret_cast<float*>(s[i]);
            saved[i] = *f;
            *f = *f * m;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool guardedRestore(const std::vector<A>& s, const float* saved) {
    __try {
        for (size_t i = 0; i < s.size(); i++) *reinterpret_cast<float*>(s[i]) = saved[i];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
float guardedFloat(A p) {
    __try {
        return *reinterpret_cast<const float*>(p);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1.f;
    }
}

void scanStep() {
    // kind 1: the time scale, held at three different values in turn; kinds 2 and 3: the step of this very frame
    float v = 0;
    if (g_scanKind == 1) {
        static const float kVals[] = {0.37f, 0.61f, 0.83f, 0.47f};
        const int hold = 12, block = g_scanPass / hold;
        if (block >= 4) {
            g_ts = 1.f;
            goto done;
        }
        g_ts = kVals[block];
        if (g_scanPass % hold != hold - 1) { g_scanPass++; return; }
        v = kVals[block];
        const int n = guardedScan(v, block == 0);
        log("lab scan: time scale %.2f: %d slots", v, n);
        if (n < 0) { g_memOk = false; goto done; }
        g_scanPass++;
        return;
    } else {
        v = g_scanKind == 2 ? MISC::GET_FRAME_TIME() : MISC::GET_SYSTEM_TIME_STEP();
        const int n = guardedScan(v, g_scanPass == 0);
        if (g_scanPass == 0 || g_scanPass == 3 || g_scanPass == 9) log("lab scan: step %.6f, pass %d: %d slots", v, g_scanPass, n);
        if (n < 0) { g_memOk = false; goto done; }
        if (++g_scanPass < 10) return;
    }
done:
    log("lab scan %d: %d slots hold it every time", g_scanKind, static_cast<int>(g_slots.size()));
    for (size_t i = 0; i < g_slots.size() && i < 40; i++)
        log("lab scan:   game+0x%llx = %.6f", static_cast<unsigned long long>(g_slots[i] - base()), guardedFloat(g_slots[i]));
    if (g_scanKind == 2 && g_slots.size() <= 16) g_dtSlots = g_slots;
    g_scanKind = 0;
}

// ---- the clips in memory -------------------------------------------------------------------------------------------
// A clip dictionary (.zcd) is loaded as it lies in the file (VicePeds' importer documents the layout, clips.js):
//   clip:      +0x28 its name ("pack:/<name>.clip"), +0x68 its part, +0x70 parts (u16)
//   part:      +0 the layers, +8 their number (u16), +16 the clip's duration (f32)
//   layer:     56 bytes: +0 the animation, +0x28 start, +0x2C end, +0x30 rate (f32, 0 reads as 1)
//   animation: +0x24 frames (u16), +0x28 duration (f32)
// labclips finds every clip loaded now (a scan of the process's memory for the names, on a thread of its own, then
// for the pointers to them); labclip <part of the name|*> <m> <fields> plays the matching ones m times as fast:
// fields 1 = the layers' rate x m, 2 = the animations' duration / m, 4 = the clip's duration / m (add them up).
// labclipoff writes everything back. Nothing is written to a clip whose name is no longer where it was.
struct Layer {
    A at, anim;
    float start, end, rate, animDur;
    int frames;
};
struct Clip {
    A at, part, nameAt;
    std::string name;
    float dur;
    std::vector<Layer> layers;
};
std::vector<Clip> g_clips;
Worker g_scanThread;
std::atomic<int> g_scanState{0};  // 0 none, 1 running, 2 done (results not yet reported), 3 reported
std::atomic<bool> g_scanStop{false};
double g_scanSecs = 0;
unsigned long long g_scanBytes = 0;
int g_scanRegions = 0, g_scanNames = 0;

struct Region {
    A base, size, alloc;
};
int guardedNames(const Region& r, std::vector<A>& out) {
    __try {
        const char* p = reinterpret_cast<const char*>(r.base);
        const char* end = p + r.size - 12;
        int n = 0;
        while (p < end) {
            p = static_cast<const char*>(memchr(p, 'p', end - p));
            if (!p) break;
            if (p[1] == 'a' && p[2] == 'c' && p[3] == 'k' && p[4] == ':' && p[5] == '/') {
                out.push_back(reinterpret_cast<A>(p));
                n++;
                p += 6;
            } else {
                p++;
            }
        }
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
int guardedPointers(const Region& r, const A* names, size_t count, A lo, A hi, std::vector<std::pair<A, A>>& out) {
    __try {
        const A* p = reinterpret_cast<const A*>((r.base + 7) & ~A(7));
        const A* end = reinterpret_cast<const A*>(r.base + r.size - 8);
        int n = 0;
        for (; p <= end; p++) {
            const A v = *p;
            if (v < lo || v > hi) continue;
            if (std::binary_search(names, names + count, v)) out.push_back({reinterpret_cast<A>(p), v}), n++;
        }
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
bool plain(const void* p, size_t n) {  // a guarded copy would do too; here: is it there at all
    return readable(reinterpret_cast<A>(p), n);
}
bool guardedClip(A at, A nameAt, Clip& c) {
    __try {
        char name[200];
        const char* s = reinterpret_cast<const char*>(nameAt);
        size_t i = 0;
        for (; i < sizeof(name) - 1 && s[i]; i++) {
            if (static_cast<unsigned char>(s[i]) < 0x20 || static_cast<unsigned char>(s[i]) > 0x7e) return false;
            name[i] = s[i];
        }
        name[i] = 0;
        if (i < 12 || std::strcmp(name + i - 5, ".clip") != 0) return false;
        c.at = at, c.nameAt = nameAt, c.name.assign(name + 6, i - 11);
        c.part = *reinterpret_cast<const A*>(at + 0x68);
        const int parts = *reinterpret_cast<const uint16_t*>(at + 0x70);
        c.dur = 0;
        c.layers.clear();
        if (!c.part || parts <= 0 || parts > 64 || !plain(reinterpret_cast<void*>(c.part), 24)) return true;  // a clip without its movement here
        c.dur = *reinterpret_cast<const float*>(c.part + 16);
        const A l = *reinterpret_cast<const A*>(c.part);
        const int count = *reinterpret_cast<const uint16_t*>(c.part + 8);
        if (!(c.dur > 0.f && c.dur < 3600.f) || count < 0 || count > 16 || (count && !plain(reinterpret_cast<void*>(l), 56 * count))) {
            c.dur = -1;  // not the layout we know
            return true;
        }
        for (int k = 0; k < count; k++) {
            Layer y{};
            y.at = l + 56 * k;
            y.anim = *reinterpret_cast<const A*>(y.at);
            y.start = *reinterpret_cast<const float*>(y.at + 0x28);
            y.end = *reinterpret_cast<const float*>(y.at + 0x2c);
            y.rate = *reinterpret_cast<const float*>(y.at + 0x30);
            if (y.anim && plain(reinterpret_cast<void*>(y.anim), 0x30)) {
                y.frames = *reinterpret_cast<const uint16_t*>(y.anim + 0x24);
                y.animDur = *reinterpret_cast<const float*>(y.anim + 0x28);
            } else {
                y.anim = 0;
            }
            c.layers.push_back(y);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void scanClips() {
    const double t0 = now();
    std::vector<Region> regions;
    MEMORY_BASIC_INFORMATION mi;
    unsigned long long bytes = 0;
    for (A q = 0x10000; q < 0x7FFFFFFF0000ull && !g_scanStop;) {
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi))) break;
        const A rb = reinterpret_cast<A>(mi.BaseAddress);
        const DWORD pr = mi.Protect & 0xFF;
        if (mi.State == MEM_COMMIT && mi.Type != MEM_IMAGE && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS | PAGE_WRITECOMBINE)) &&
            (pr == PAGE_READWRITE || pr == PAGE_READONLY || pr == PAGE_WRITECOPY) && mi.RegionSize >= 0x1000)
            regions.push_back({rb, mi.RegionSize, reinterpret_cast<A>(mi.AllocationBase)}), bytes += mi.RegionSize;
        q = rb + mi.RegionSize;
    }
    std::vector<A> names;
    std::vector<A> allocs;  // the allocations with names in them
    for (const Region& r : regions) {
        if (g_scanStop) return;
        const size_t before = names.size();
        if (guardedNames(r, names) < 0) names.resize(before);
        if (names.size() > before && (allocs.empty() || allocs.back() != r.alloc)) allocs.push_back(r.alloc);
        if (names.size() > 400000) break;
    }
    std::sort(names.begin(), names.end());
    std::sort(allocs.begin(), allocs.end());
    std::vector<std::pair<A, A>> ptrs;
    if (!names.empty())
        for (const Region& r : regions) {
            if (g_scanStop) return;
            if (!std::binary_search(allocs.begin(), allocs.end(), r.alloc)) continue;
            const size_t before = ptrs.size();
            if (guardedPointers(r, names.data(), names.size(), names.front(), names.back(), ptrs) < 0) ptrs.resize(before);
        }
    std::vector<Clip> clips;
    for (const auto& pr : ptrs) {
        if (g_scanStop) return;
        Clip c;
        if (pr.first >= 0x28 && guardedClip(pr.first - 0x28, pr.second, c)) clips.push_back(std::move(c));
    }
    g_clips = std::move(clips);
    g_scanSecs = now() - t0;
    g_scanBytes = bytes;
    g_scanRegions = static_cast<int>(regions.size());
    g_scanNames = static_cast<int>(names.size());
    g_scanState = 2;
}
void reportClips() {
    int known = 0, layers = 0, anims = 0;
    for (const Clip& c : g_clips) {
        if (c.dur > 0) known++;
        for (const Layer& y : c.layers) layers++, anims += y.anim ? 1 : 0;
    }
    log("lab clips: %d clips found (%d with a duration, %d layers, %d with their animation) from %d names; %.1f GB in %d regions read in %.1f s",
        static_cast<int>(g_clips.size()), known, layers, anims, g_scanNames, g_scanBytes / 1073741824.0, g_scanRegions, g_scanSecs);
    const std::wstring path = dir() + L"SpeedForce\\clips.txt";
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"w") == 0 && f) {
        for (const Clip& c : g_clips) {
            fprintf(f, "%llx\t%s\t%.4f", static_cast<unsigned long long>(c.at), c.name.c_str(), c.dur);
            for (const Layer& y : c.layers)
                fprintf(f, "\t[%.3f-%.3f x%.3f anim %.4f s %d fr%s]", y.start, y.end, y.rate, y.animDur, y.frames, y.anim ? "" : " (not here)");
            fputc('\n', f);
        }
        fclose(f);
    }
}
std::map<A, std::pair<float, float>> g_patched;  // address -> (the game's value, ours)
bool guardedPoke(A at, float v, float* was) {
    __try {
        float* f = reinterpret_cast<float*>(at);
        *was = *f;
        *f = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool guardedSame(A nameAt) {
    __try {
        return std::memcmp(reinterpret_cast<const char*>(nameAt), "pack:/", 6) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void poke(A at, float factor, float fallback) {
    float was = 0;
    auto it = g_patched.find(at);
    if (it != g_patched.end()) {
        if (guardedPoke(at, it->second.first * factor, &was)) it->second.second = it->second.first * factor;
        return;
    }
    if (!readable(at, 4)) return;
    const float cur = guardedFloat(at);
    const float base = cur == 0.f ? fallback : cur;
    if (!(base > 0.f)) return;
    if (guardedPoke(at, base * factor, &was)) g_patched[at] = {was, base * factor};
}
void clipsOff() {
    int n = 0;
    for (auto& kv : g_patched) {
        float was = 0;
        if (readable(kv.first, 4) && guardedFloat(kv.first) == kv.second.second && guardedPoke(kv.first, kv.second.first, &was)) n++;
    }
    if (!g_patched.empty()) log("lab clips: %d of %d values written back", n, static_cast<int>(g_patched.size()));
    g_patched.clear();
}
void clipSpeed(const char* part, float m, int fields) {
    if (g_scanState < 2) return log("lab clips: no scan yet (labclips)");
    std::string want = part;
    for (char& ch : want) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
    int hit = 0, la = 0;
    for (const Clip& c : g_clips) {
        if (c.dur <= 0) continue;
        std::string name = c.name;
        for (char& ch : name) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
        if (want != "*" && name.find(want) == std::string::npos) continue;
        if (!guardedSame(c.nameAt)) continue;
        hit++;
        if (fields & 4) poke(c.part + 16, 1.f / m, 0.f);
        for (const Layer& y : c.layers) {
            la++;
            if (fields & 1) poke(y.at + 0x30, m, 1.f);
            if ((fields & 2) && y.anim) poke(y.anim + 0x28, 1.f / m, 0.f);
        }
    }
    log("lab clips: '%s' x%.2f fields %d: %d clips, %d layers, %d values changed in all", part, m, fields, hit, la, static_cast<int>(g_patched.size()));
}
}  // namespace

bool active() { return g_on; }
float warpOverride() { return g_on ? g_tree : 0.f; }

static double g_sceneWatch = 0;
static Vehicle g_madeCar{};  // the last one labspawn made
void command(const char* c, const float* a, int n, const char* line) {
    const std::string s = c;
    g_on = true;
    if (s == "labclips") {
        if (g_scanState == 1) return log("lab clips: the scan is still running");
        if (g_scanThread.joinable()) g_scanThread.join();
        clipsOff();
        g_scanState = 1;
        g_scanStop = false;
        g_scanThread = std::thread(scanClips);
        return;
    }
    if (s == "labclipoff") return clipsOff();
    if (s == "labclip") {
        char part[64] = "";
        float m = 1;
        int fields = 1;
        if (sscanf_s(line, "%*s %63s %f %d", part, 64, &m, &fields) < 2 || !(m > 0.01f && m < 100.f)) return log("lab clips: labclip <part of the name|*> <m> [fields]");
        return clipSpeed(part, m, fields);
    }
    if (s == "laboff") {
        g_force = g_ent = g_rate = g_dtMult = g_stepMult = 0;
        g_ts = 1.f;
        g_human = g_free = false;
        g_tree = 0;
        g_walkUntil = 0;
        g_vel = 0;
        if (g_capSet) cap(0.f);
        clipsOff();
        log("lab: all off");
    } else if (s == "labts" && n >= 1) {
        g_ts = clampf(a[0], 0.01f, 1.f);
    } else if (s == "labhuman" && n >= 1) {
        g_human = a[0] > 0;
    } else if (s == "labfree" && n >= 1) {
        g_free = a[0] > 0;
    } else if (s == "labpose" && n >= 1) {
        // labpose N: a fixed test pose (0 off, 1 upright, 2 guard, 3 a punch, 4 a stride)
        pose::Pose q = pose::stand();
        const int k = static_cast<int>(a[0]);
        if (k == 2 || k == 3) {
            q.hips = {0, 0.02f, -0.07f}, q.hipYaw = -25, q.chestYaw = k == 3 ? 40.f : -8.f, q.chestPitch = 10;
            q.leg[0].foot = {-0.02f, 0.26f, 0}, q.leg[1].foot = {0.05f, -0.30f, 0.03f}, q.leg[1].pitch = 18;
            q.arm[0].hand = {0.08f, 0.26f, 0.02f}, q.arm[0].elbow = {-0.6f, 0, -1}, q.arm[0].curl = 1;
            q.arm[1].hand = {-0.10f, 0.20f, -0.02f}, q.arm[1].elbow = {0.6f, 0, -1}, q.arm[1].curl = 1;
            if (k == 3) q.arm[1].hand = {-0.08f, 0.50f, 0.04f}, q.arm[1].elbow = {0.8f, 0, -0.6f}, q.hips.y = 0.16f, q.leg[1].pitch = 35, q.leg[1].foot.z = 0.07f;
        } else if (k == 4) {
            q.hipPitch = 14, q.chestPitch = 12, q.hips = {0, 0, -0.06f};
            q.leg[0].foot = {0.05f, 0.40f, 0.45f}, q.leg[0].pitch = 10;
            q.leg[1].foot = {-0.03f, -0.55f, 0.16f}, q.leg[1].pitch = 55;
            q.arm[0].hand = {0.02f, -0.32f, -0.16f}, q.arm[0].elbow = {-0.3f, -1, -0.1f}, q.arm[0].curl = 0.8f;
            q.arm[1].hand = {-0.06f, 0.30f, 0.05f}, q.arm[1].elbow = {0.3f, -0.4f, -1}, q.arm[1].curl = 0.8f;
        }
        if (k) pose::set(q, {1, 1, 1, 1});
        else pose::off();
        log("lab pose: %d, posed %d times since the last", k, pose::calls());
    } else if (s == "labskel") {
        pose::dump(me());
    } else if (s == "labtree" && n >= 1) {
        g_tree = a[0] > 0.f ? clampf(a[0], 0.1f, 50.f) : 0.f;
        log("lab: motion trees x%.2f", g_tree);
    } else if (s == "labcomp") {
        warp::logComponents(me());
    } else if (s == "labring") {
        warp::logRing(g_tree > 0 ? "(trees listed)" : "(nothing listed)");
    } else if (s == "labpress") {
        // labpress INPUT_NAME seconds: hold one of the game's controls (a tap: 0.08)
        char name[40] = "";
        float secs = 0.08f;
        if (sscanf_s(line, "%*s %39s %f", name, static_cast<unsigned>(sizeof name), &secs) >= 1) {
            Press* slot = &g_press[0];
            for (Press& pr : g_press)
                if (pr.until < slot->until) slot = &pr;
            slot->hash = joaat(name), slot->until = now() + clampf(secs, 0.02f, 30.f);
            strcpy_s(slot->name, name);
            log("lab: press %s for %.2f s", name, secs);
        }
    } else if (s == "labgun" && n >= 1) {
        // labgun 1: his best weapon in the hand; 2: back to what he held; 0: only stop logging. labgun 3: the count anew
        const Ped p = me();
        uint32_t cur = 0;
        vh::invoke<uint64_t>(0x465FE2ABC5781BB4ull, p, &cur, 0, FALSE);  // GET_CURRENT_PED_WEAPON(ped, Hash*, int, bool)
        const int mode = static_cast<int>(a[0]);
        g_gun = mode != 0 && mode != 6;
        if (mode == 1) {
            if (!g_gunHaveOrig) g_gunOrig = cur, g_gunHaveOrig = true;
            const uint32_t best = WEAPON::GET_BEST_PED_WEAPON(p, FALSE, FALSE);
            const BOOL has = best ? WEAPON::HAS_PED_GOT_WEAPON(p, best, 0, FALSE) : FALSE;
            if (best && has) WEAPON::SET_CURRENT_PED_WEAPON(p, best, TRUE, 0, FALSE, FALSE, 0);
            log("lab gun: held %08x, best %08x (has it %d), a clip of %d", cur, best, has, best ? WEAPON::GET_MAX_AMMO_IN_CLIP(p, best) : 0);
        } else if (mode == 8) {  // the game's own cheat loadout, as Kerosene gives it (tests: Flash comes without a gun)
            WEAPON::_GIVE_WEAPON_COLLECTION_TO_PED(p, joaat("LOADOUT_CHEAT_BASIC_WEAPONS"), joaat("loadout"));
            log("lab gun: the basic loadout given");
        } else if (mode == 5) {
            // the pistol (Girardi ES9) or the shotgun (Moreland 850) into his hand, whichever he carries
            for (uint32_t w : {0x362C337Eu, 0xF238661Cu}) {
                const BOOL has = WEAPON::HAS_PED_GOT_WEAPON(p, w, 0, FALSE);
                log("lab gun: %08x: has it %d", w, has);
                if (!has) continue;
                WEAPON::SET_CURRENT_PED_WEAPON(p, w, TRUE, 0, FALSE, FALSE, 0);
                break;
            }
        } else if (mode == 7) {  // the other one of the two, changed as a player would change it (with its movement)
            for (uint32_t w : {0x362C337Eu, 0xF238661Cu}) {
                if (w == cur || !WEAPON::HAS_PED_GOT_WEAPON(p, w, 0, FALSE)) continue;
                WEAPON::SET_CURRENT_PED_WEAPON(p, w, FALSE, 0, FALSE, FALSE, 0);
                log("lab gun: changes from %08x to %08x", cur, w);
                break;
            }
        } else if (mode == 6) {  // nothing in his hand
            WEAPON::SET_CURRENT_PED_WEAPON(p, joaat("WEAPON_UNARMED"), TRUE, 0, FALSE, FALSE, 0);
        } else if (mode == 2 && g_gunHaveOrig) {
            WEAPON::SET_CURRENT_PED_WEAPON(p, g_gunOrig, TRUE, 0, FALSE, FALSE, 0);
            log("lab gun: back to %08x (held %08x)", g_gunOrig, cur);
            g_gunHaveOrig = false;
        }
        g_ammoLast = -1, g_shots = g_shotsAll = 0, g_shotFirst = g_shotLast = 0;
    // (labclipset is gone: WEAPON::SET_AMMO_IN_CLIP(ped, weapon, count) faulted inside the game and took it down,
    // 2026-12-21 17:18. The SDK's signature for it is not to be trusted.)
    } else if (s == "labgive") {  // labgive 63701876 [1]: that weapon given to him (and into his hand)
        unsigned h = 0; int hand = 0;
        if (sscanf_s(line, "%*s %x %d", &h, &hand) >= 1 && h) {
            const Ped p = me();
            const BOOL ok = make::weapon(p, h);
            if (hand) WEAPON::SET_CURRENT_PED_WEAPON(p, h, hand != 2, 0, FALSE, FALSE, 0);  // (2: as he does it himself, not at once)
            log("lab gun: %08x given: %d, he carries it %d", h, ok, WEAPON::IS_PED_CARRYING_WEAPON(p, h));
        }
    } else if (s == "labgrip") {  // labgrip RX RY RZ [X Y Z]: how the knife lies in his hand
        if (n >= 3) knife::grip(a, n);
        else {  // where its axes point, seen from him: forward, to the right, up; and how far it is from the wrist
            const Object o = knife::object();
            const float yaw = ENTITY::GET_ENTITY_HEADING(me()) * kDeg, fx = -std::sin(yaw), fy = std::cos(yaw);
            const Vector3 h = ENTITY::GET_ENTITY_COORDS(o, FALSE);
            const auto at_ = [](const char* b) { return ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(me(), ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(me(), static_cast<int>(joaat(b)))); };
            const Vector3 w = at_("SKEL_R_Hand"), el = at_("SKEL_R_Forearm");
            log("lab grip: the forearm points %.3f %.3f %.3f", (w.x - el.x) * fx + (w.y - el.y) * fy, (w.x - el.x) * fy - (w.y - el.y) * fx, w.z - el.z);
            float m[3][3];
            for (int k = 0; k < 3; k++) {
                const Vector3 q = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(o, vec(k == 0, k == 1, k == 2));
                const float x = q.x - h.x, y = q.y - h.y;
                m[k][0] = x * fx + y * fy, m[k][1] = x * fy - y * fx, m[k][2] = q.z - h.z;
            }
            log("lab grip: X %.3f %.3f %.3f Y %.3f %.3f %.3f Z %.3f %.3f %.3f; from the wrist %.3f %.3f %.3f", m[0][0], m[0][1], m[0][2], m[1][0], m[1][1], m[1][2], m[2][0], m[2][1], m[2][2],
                (h.x - w.x) * fx + (h.y - w.y) * fy, (h.x - w.x) * fy - (h.y - w.y) * fx, h.z - w.z);
        }
    } else if (s == "labknife") {  // the weapon in his hand: its model and how it lies against the bones of the hand
        const Ped p = me();
        for (int i = 0; i < 4; i++) {
            const Entity w = WEAPON::GET_CURRENT_PED_WEAPON_ENTITY_INDEX(p, i);
            if (!w.valid() || !ENTITY::DOES_ENTITY_EXIST(w)) continue;
            const Vector3 at = ENTITY::GET_ENTITY_COORDS(w, FALSE), r = ENTITY::GET_ENTITY_ROTATION(w, 2);
            log("lab knife: slot %d model %016llx at %.3f %.3f %.3f turned %.1f %.1f %.1f", i, static_cast<unsigned long long>(modelOf(w)), at.x, at.y, at.z, r.x / kDeg, r.y / kDeg, r.z / kDeg);
            for (const char* b : {"SKEL_R_Hand", "PH_R_Hand", "IK_R_Hand", "SKEL_L_Hand", "PH_L_Hand"}) {
                const int k = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(p, static_cast<int>(joaat(b)));
                if (k < 0) { log("lab knife: no %s", b); continue; }
                const Vector3 q = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, k);
                log("lab knife: %s (%d) at %.3f %.3f %.3f: the weapon is %.3f m away", b, k, q.x, q.y, q.z, std::sqrt((q.x - at.x) * (q.x - at.x) + (q.y - at.y) * (q.y - at.y) + (q.z - at.z) * (q.z - at.z)));
            }
        }
    } else if (s == "labarms") {  // what sits where on him: the weapon at each of the game's attach points
        const Ped p = me();
        std::string out;
        for (int i = 0; i < 30; i++) {
            alignas(16) uint64_t w[4] = {};
            vh::invoke<uint64_t>(0x465FE2ABC5781BB4ull, p, w, i, FALSE);
            char b[48];
            if (static_cast<uint32_t>(w[0]) && static_cast<uint32_t>(w[0]) != 0x5595784Fu) sprintf_s(b, " %d:%08x", i, static_cast<uint32_t>(w[0])), out += b;
        }
        log("lab arms: at the points%s", out.c_str());
    } else if (s == "labdrop" && n >= 1) {  // labdrop POINT [REMOVE]: the id of the weapon there; REMOVE 1: taken from him
        const Ped p = me();
        alignas(16) uint64_t id[16] = {};
        const BOOL have = vh::invoke<BOOL>(0xA71ADD9A96D61DDEull, p, static_cast<int>(a[0]), id, FALSE);  // GET_PED_WEAPON_GUID_AT_ATTACH_POINT
        log("lab arms: id at %d: %d, %llx %llx %llx %llx", static_cast<int>(a[0]), have, id[0], id[1], id[2], id[3]);
        if (n >= 2 && a[1] > 0 && (id[0] || id[1])) log("lab arms: taken away: %d", vh::invoke<int>(0x6E7EEB7AAE3C48EAull, p, id, joaat("REMOVE_REASON_DEFAULT")));
    } else if (s == "labempty" && n >= 1) {  // labempty POINT: nothing there any more
        WEAPON::SET_CURRENT_PED_WEAPON(me(), 0x5595784Fu, TRUE, static_cast<int>(a[0]), FALSE, FALSE, 0);
    } else if (s == "labdrop2" && n >= 1) {  // the same with the out pointer first, as in GET_CURRENT_PED_WEAPON
        const Ped p = me();
        alignas(16) uint64_t id[16] = {};
        const BOOL have = vh::invoke<BOOL>(0xA71ADD9A96D61DDEull, p, id, static_cast<int>(a[0]), FALSE);
        log("lab arms: id2 at %d: %d, %llx %llx %llx %llx", static_cast<int>(a[0]), have, id[0], id[1], id[2], id[3]);
        if (n >= 2 && a[1] > 0 && (id[0] || id[1])) log("lab arms: taken away: %d", vh::invoke<int>(0x6E7EEB7AAE3C48EAull, p, id, joaat("REMOVE_REASON_DEFAULT")));
    } else if (s == "labstow" && n >= 1) {  // labstow MODE [NOW]: the game puts his weapons away
        WEAPON::_HIDE_PED_WEAPONS(me(), static_cast<int>(a[0]), n >= 2 && a[1] > 0 ? TRUE : FALSE);
    } else if (s == "labpoint" && n >= 2) {  // labpoint N 0|1: that attach point hidden / shown
        WEAPON::_SET_PED_WEAPON_ATTACH_POINT_VISIBILITY(me(), static_cast<int>(a[0]), a[1] > 0 ? TRUE : FALSE);
    } else if (s == "labhold") {  // labhold 362C337E: that weapon, which he carries, into his hand, the way a player changes it
        unsigned h = 0;
        if (sscanf_s(line, "%*s %x", &h) >= 1 && h) {
            const Ped p = me();
            uint32_t cur = 0;
            vh::invoke<uint64_t>(0x465FE2ABC5781BB4ull, p, &cur, 0, FALSE);
            WEAPON::SET_CURRENT_PED_WEAPON(p, h, FALSE, 0, FALSE, FALSE, 0);
            log("lab gun: %08x into his hand (held %08x, carries it %d)", h, cur, WEAPON::IS_PED_CARRYING_WEAPON(p, h));
        }
    } else if (s == "labshot") {
        // the mod's own shot (see move::shots), once or N times a tenth of a second apart, whatever the trigger says
        g_labShots = n >= 1 ? static_cast<int>(a[0]) : 1;
        g_labShotOwned = n < 2 || a[1] != 0;  // labshot N 0: bullets that are nobody's
        g_labShotT = 0;
    } else if (s == "labreload") {
        if (n >= 1 && a[0] > 0) TASK::TASK_RELOAD_WEAPON(me(), TRUE), log("lab gun: reload as a task");
        else log("lab gun: reload asked: %d", WEAPON::MAKE_PED_RELOAD(me()));
    } else if (s == "labclip") {
        // labclip 1: clips run empty as in the plain game (Kerosene's "No Reload" is set again every tick by Kerosene itself)
        g_clip = n < 1 || a[0] > 0;
    } else if (s == "labtasks") {
        g_tasks = n < 1 || a[0] > 0;
        std::memset(g_taskOn, 0, sizeof g_taskOn);
    } else if (s == "labspawn") {
        // labspawn KEY [FORWARD] [HEADING]: a vehicle of the game's (its 64-bit key) that far in front of him; 0 takes the last one away
        Vehicle& made = g_madeCar;
        unsigned long long key = 0;
        float fwd = 4.f, head = 0.f, cam = 0.f;  // (the fourth: 1 = ahead of the camera, HEADING then counts from there)
        const int k = sscanf_s(line, "%*s %llx %f %f %f", &key, &fwd, &head, &cam);
        const Ped p = me();
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
        const float h = cam > 0 ? camYaw() * 0.01745329f : ENTITY::GET_ENTITY_HEADING(p);
        if (cam > 0) head += camYaw();
        if (made.valid() && ENTITY::DOES_ENTITY_EXIST(made) && PED::GET_VEHICLE_PED_IS_USING(p, FALSE) != made) {
            Vehicle gone = made;
            ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&gone));
            made = Vehicle{};
            log("lab car: the last one is taken away");
        }
        if (key) {
            Vehicle v{};
            if (make::vehicle(key, vec(at.x - std::sin(h) * fwd, at.y + std::cos(h) * fwd, at.z + 0.3f), k >= 3 ? head * 0.01745329f : h, &v) && v.valid()) {
                made = v;
                log("lab car: %016llx made", key);
            } else log("lab car: %016llx refused", key);
        }
    } else if (s == "labdrive") {
        // labdrive SPEED [X Y Z]: the game's own driver takes the wheel for him (as Kerosene's autodrive), SPEED in m/s; 0: stops that
        const Ped p = me();
        const Vehicle v = PED::GET_VEHICLE_PED_IS_USING(p, FALSE);
        float w[4] = {0, 0, 0, 0};
        const int k = sscanf_s(line, "%*s %f %f %f %f", &w[0], &w[1], &w[2], &w[3]);
        if (!v.valid() || !ENTITY::DOES_ENTITY_EXIST(v)) return log("lab drive: he sits in none");
        if (k < 4 || w[0] <= 0) TASK::CLEAR_PED_TASKS(p, TRUE, FALSE), log("lab drive: stopped");
        else {
            TASK::TASK_VEHICLE_DRIVE_TO_COORD(p, v, vec(w[1], w[2], w[3]), w[0], 1, 0, 786468, 3.f, -1.f);
            log("lab drive: to %.0f %.0f %.0f at %.0f m/s", w[1], w[2], w[3], w[0]);
        }
    } else if (s == "labdie") {
        // labdie: he dies (tests: everything must be put back)
        ENTITY::SET_ENTITY_HEALTH(me(), 0, Entity{}, FALSE, FALSE);
        log("lab: he dies");
    } else if (s == "labscene") {
        // labscene HASH: one of the game's own scenes on the spot (sitting down, drinking ...), as Kerosene starts them, with
        // its way in; labscene 0: he ends it. For measuring everyday actions that no simulated key starts.
        unsigned h = 0;
        sscanf_s(line, "%*s %x", &h);
        const Ped p = me();
        TASK::CLEAR_PED_TASKS(p, TRUE, FALSE);
        if (h) TASK::TASK_START_SCENARIO_IN_PLACE_HASH(p, h, -1, TRUE, 0, -1.0f, FALSE);
        log("lab scene: %08X", h);
        g_sceneWatch = now() + 25;
    } else if (s == "labcar") {
        // labcar 1: get into the nearest car as anybody would; 2: sit in it at once; 0: get out
        const Ped p = me();
        const int how = n >= 1 ? static_cast<int>(a[0]) : 1;
        if (how == 3 && n >= 4) {  // the car he sits in, with him, to another place
            const Vehicle v = PED::GET_VEHICLE_PED_IS_USING(p, FALSE);
            if (v.valid() && ENTITY::DOES_ENTITY_EXIST(v)) {
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(v, vec(a[1], a[2], a[3]), FALSE, FALSE, FALSE, 0.f);
                if (n >= 5) ENTITY::SET_ENTITY_HEADING(v, a[4] * 0.01745329f);
                VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, 0.f, FALSE);
                log("lab car: moved");
            } else log("lab car: he sits in none");
        } else if (how == 4) {  // sit in the last one made (a boat is not found by looking for the nearest car)
            const bool ok = g_madeCar.valid() && ENTITY::DOES_ENTITY_EXIST(g_madeCar);
            if (ok) PED::SET_PED_INTO_VEHICLE(p, g_madeCar, -1);
            log("lab car: %s", ok ? "in the one just made" : "that one is gone");
        } else if (how == 0) {
            TASK::TASK_LEAVE_ANY_VEHICLE(p, 0, 0);
            log("lab car: get out");
        } else {
            const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
            const Vehicle v = VEHICLE::GET_CLOSEST_VEHICLE(at, n >= 2 ? a[1] : 40.f, 0, 70);
            const bool ok = v.valid() && ENTITY::DOES_ENTITY_EXIST(v);
            if (ok) {
                const Vector3 c = ENTITY::GET_ENTITY_COORDS(v, FALSE);
                log("lab car: at %.1f %.1f %.1f, %.1f m away", c.x, c.y, c.z, std::sqrt((c.x - at.x) * (c.x - at.x) + (c.y - at.y) * (c.y - at.y)));
                if (how == 2) PED::SET_PED_INTO_VEHICLE(p, v, -1);
                else TASK::TASK_ENTER_VEHICLE(p, v, -1, -1, 1.0f, 1);
            } else log("lab car: none near");
        }
    } else if (s == "lablaw" && n >= 1) {
        const Ped p = me(), o = swap::own();
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
        const int w = static_cast<int>(a[0]), v = n >= 2 ? static_cast<int>(a[1]) : 0;
        int r = 0;
        if (w == 1) LAW::_ENABLE_DISPATCH_LAW_2(p, v);
        else if (w == 2) r = LAW::_FORCE_LAW_ON_LOCAL_PLAYER_IMMEDIATELY(p, v, 0);
        else if (w == 3) PLAYER::REPORT_POLICE_SPOTTED_PLAYER(p, v);
        else if (w == 4) r = LAW::_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS(p, at, v, n >= 3 ? static_cast<int>(a[2]) : 1, 0, 0, TRUE);
        else if (w == 5) PLAYER::SET_WANTED_LEVEL_DIFFICULTY(p, n >= 2 ? a[1] : 1.f);
        else if (w == 6 && o.valid()) {
            if (v > 0) PLAYER::VI_RAISE_PLAYER_WANTED_LEVEL(o, v);
            else PLAYER::CLEAR_PLAYER_WANTED_LEVEL(o);
            r = PLAYER::GET_PLAYER_WANTED_LEVEL(o);
        } else if (w == 7) PED::SET_CREATE_RANDOM_COPS(v);
        else if (w == 8) PLAYER::SET_POLICE_IGNORE_PLAYER(o.valid() ? o : p, v);
        log("lab law %d %d: %d | he: player %d, stars %d, score %d, incident %d; own: valid %d, player %d, stars %d", w, v, r, PED::IS_PED_A_PLAYER(p), PLAYER::GET_PLAYER_WANTED_LEVEL(p),
            LAW::GET_WANTED_SCORE(p), LAW::IS_LAW_INCIDENT_ACTIVE(p, 0, FALSE), o.valid(), o.valid() ? PED::IS_PED_A_PLAYER(o) : 0, o.valid() ? PLAYER::GET_PLAYER_WANTED_LEVEL(o) : 0);
    } else if (s == "labblade" && n >= 1) {
        attack::testKnife(static_cast<int>(a[0]));
    } else if (s == "labshoulder" && n >= 1) {
        attack::testGrip(a, n);
    } else if (s == "labtote") {  // how many of the dead around him stand or sit (their head well over their hips)
        std::vector<Entity> near_;
        collide::nearby(false, near_);
        int dead = 0, up = 0, alive = 0;
        for (const Entity& e : near_) {
            if (!ENTITY::DOES_ENTITY_EXIST(e)) continue;

            if (ENTITY::GET_ENTITY_HEALTH(e) > 0) { alive++; continue; }
            const auto high = [&](const char* b) { return ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(e, ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(e, static_cast<int>(joaat(b)))).z; };
            const float h = high("SKEL_Head") - high("SKEL_Pelvis");
            dead++;
            if (h > 0.4f) up++, log("lab: a dead one is up: %016llx, head %.2f m over the hips", static_cast<unsigned long long>(ENTITY::GET_ENTITY_MODEL(e)), h);
        }
        log("lab: the dead around him: %d, of them up again: %d (alive: %d)", dead, up, alive);
    } else if (s == "labwound" && n >= 1) {
        attack::testWound(a, n);
    } else if (s == "labtief" && n >= 1) {
        attack::testLow(a[0] > 0);
    } else if (s == "labunder" && n >= 1) {


        attack::testUnder(a[0]);
    } else if (s == "labflinch" && n >= 1) {  // labflinch FORCE [DX DY DZ]
        PED::_TOGGLE_PLAYER_PED_FLINCH(me(), vec(n >= 2 ? a[1] : 1, n >= 3 ? a[2] : 0, n >= 4 ? a[3] : 0), a[0]);
        log("lab: flinch %.2f", a[0]);
    } else if (s == "labsync") {  // labsync [N]: N ticks of where the carrier, he and the camera are
        fx::syncLog(n >= 1 ? static_cast<int>(a[0]) : 20);
    } else if (s == "labhurt") {  // labhurt [N]: a burst of N hits from ahead of him
        hurt::test(n >= 1 ? a[0] : 1);
    } else if (s == "labcops" && n >= 1) {

        police::watch(a[0], n >= 2 ? a[1] : 90.f, n >= 3 && a[2] > 0);
    } else if (s == "labwanted") {
        const Ped p = me();
        const int was = PLAYER::GET_PLAYER_WANTED_LEVEL(p);
        if (n >= 1 && a[0] == -1) {  // labwanted -1: no police at all until labwanted -2 (as Kerosene's Never Wanted)
            PLAYER::SET_MAX_WANTED_LEVEL(0), PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p), PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, TRUE);
        }
        if (n >= 1 && a[0] == -2) PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, FALSE), PLAYER::SET_MAX_WANTED_LEVEL(5);
        if (n >= 2 && a[0] >= 1) PLAYER::SET_MAX_WANTED_LEVEL(static_cast<int>(a[1]));  // labwanted 3 3: and never more (the game remembers earlier crimes)
        if (n >= 1 && a[0] >= 1) wanted::set(static_cast<int>(a[0]));  // labwanted 1..6: that many stars
        if (n >= 1 && a[0] == 0) wanted::forget(), police::pardon();
        log("lab: wanted level %d%s", was, n >= 1 && a[0] == 0 && was > 0 ? ", cleared" : "");
    } else if (s == "labstars" && n >= 1) {
        police::pretend(static_cast<int>(a[0]));
    } else if (s == "labmotion") {
        // labmotion MotionState_Walk [a b c]: the game's own jump into a way of moving, without its run-up
        char name[48] = "";
        int fa = 0, fb = 0, fc = 0;
        if (sscanf_s(line, "%*s %47s %d %d %d", name, static_cast<unsigned>(sizeof name), &fa, &fb, &fc) >= 1) {
            const BOOL ok = PED::FORCE_PED_MOTION_STATE(me(), joaat(name), fa, fb, fc);
            log("lab: motion state %s (%d %d %d): %d", name, fa, fb, fc, ok);
        }
    } else if (s == "labvel" && n >= 1) {
        g_vel = static_cast<int>(a[0]);
        g_velSet = {};
    } else if (s == "labwalk" && n >= 1) {
        g_walkUntil = now() + clampf(a[0], 0.f, 30.f);
        g_walkSprint = n >= 2 && a[1] > 0;
        g_walkAmount = n >= 3 ? static_cast<float>(a[2]) : 1.f, g_walkSide = n >= 4 ? static_cast<float>(a[3]) : 0.f;
        g_walkHead = 999.f;
    } else if (s == "labgo" && n >= 2) {  // labgo SECONDS HEADING [STICK] [SPRINT]: he walks that way by the game's own controls
        g_walkUntil = now() + clampf(a[0], 0.f, 30.f);
        g_walkHead = static_cast<float>(a[1]), g_walkAmount = n >= 3 ? static_cast<float>(a[2]) : 0.6f, g_walkSprint = n >= 4 && a[3] > 0;
    } else if (s == "labgait" && n >= 3) {
        // the game's own "walk for me": amount, milliseconds, heading against the ped's
        PLAYER::SIMULATE_PLAYER_INPUT_GAIT(PLAYER::GET_PLAYER_INDEX(), a[0], static_cast<int>(a[1]), a[2], TRUE, FALSE);
        log("lab: gait %.2f for %d ms, heading %.2f", a[0], static_cast<int>(a[1]), a[2]);
    } else if (s == "labforce" && n >= 1) {
        g_force = clampf(a[0], 0.f, 40.f), g_fa = n >= 2 && a[1] > 0, g_fb = n >= 3 && a[2] > 0;
    } else if (s == "labpush" && n >= 3) {  // labpush X Y SECONDS [FLAGS]: a push of type 1 a frame, X Y in the world, as the doorway's guide does it
        g_pushX = a[0], g_pushY = a[1], g_pushUntil = now() + clampf(a[2], 0.f, 10.f), g_pushWorld = n >= 4 && a[3] > 0;
    } else if (s == "labent" && n >= 1) {
        g_ent = clampf(a[0], 0.f, 40.f), g_ea = n >= 2 && a[1] > 0;
    } else if (s == "labrate" && n >= 1) {
        g_rate = a[0];
    } else if (s == "labcap" && n >= 1) {
        cap(a[0]);
    } else if (s == "labscan" && n >= 1) {
        if (!g_memOk || !base()) return log("lab: memory work is off");
        g_scanKind = static_cast<int>(a[0]);
        g_scanPass = 0;
    } else if (s == "labstep" && n >= 1) {
        if (a[0] > 0 && g_dtSlots.empty()) return log("lab: no frame-step slots yet (labscan 2 first)");
        g_stepMult = clampf(a[0], 0.f, 40.f);
        g_stepMask = n >= 2 ? static_cast<unsigned>(a[1]) : 0xFFFFu;
    } else if (s == "labdt" && n >= 1) {
        if (a[0] > 0 && g_dtSlots.empty()) return log("lab: no frame-step slots yet (labscan 2 first)");
        g_dtMult = clampf(a[0], 0.f, 40.f), g_da = n >= 2 && a[1] > 0, g_db = n >= 3 && a[2] > 0;
    }
}

static void sceneTick(double t) {
    static int last = -1;
    if (t > g_sceneWatch) return void(last = -1);
    const Ped p = me();
    if (!p.valid()) return;
    const int now6 = (PED::IS_PED_USING_ANY_SCENARIO(p, FALSE) ? 1 : 0) | (TASK::IS_PED_ACTIVE_IN_SCENARIO(p, FALSE) ? 2 : 0) | (TASK::PED_HAS_USE_SCENARIO_TASK(p) ? 4 : 0) |
                     (TASK::IS_PED_EXITING_SCENARIO(p, TRUE) ? 8 : 0) | (TASK::_PED_IS_IN_SCENARIO_BASE(p) ? 16 : 0) | (TASK::IS_PED_EXITING_SCENARIO(p, FALSE) ? 32 : 0);
    if (now6 != last) log("lab scene: using %d active %d task %d exiting %d/%d base %d", now6 & 1, now6 >> 1 & 1, now6 >> 2 & 1, now6 >> 3 & 1, now6 >> 5 & 1, now6 >> 4 & 1);
    last = now6;
}
bool walking() { return now() < g_walkUntil && g_walkHead < 900.f; }
float walkHeading() { return g_walkHead; }
void walkTo(double until, float heading, float stick) { g_on = true, g_walkUntil = until, g_walkHead = heading, g_walkAmount = stick, g_walkSprint = false; }
void tick(double t) {
    sceneTick(t);
    if (!g_on) return;
    if (g_scanState == 2) {
        g_scanState = 3;
        reportClips();
    }
    const Ped p = me();
    const float real = g_lastT > 0 ? static_cast<float>(t - g_lastT) : 0.f;
    g_lastT = t;
    if (g_scanKind) scanStep();
    // ---- the world's speed
    if (g_ts < 0.999f) {
        MISC::SET_TIME_SCALE(g_ts);
        g_tsHeld = true;
        move::setWorld(g_ts, g_human, g_free);
    } else if (g_tsHeld) {
        MISC::SET_TIME_SCALE(1.0f);
        g_tsHeld = false;
        move::setWorld(1.f, false);
    }
    if (!p.valid() || !ENTITY::DOES_ENTITY_EXIST(p)) return;
    if (std::memcmp(&p, &g_ped, sizeof(Ped)) != 0) {
        g_ped = p;
        for (int i = 0; i < 6; i++) g_bone[i] = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(p, static_cast<int>(joaat(kBones[i])));
        g_havePrev = false;
    }
    // ---- the limbs since the last tick
    float d[5];
    const bool have = distances(p, d);
    if (have && g_havePrev)
        for (int i = 0; i < 5; i++) g_limbSum += std::fabs(d[i] - g_prev[i]);
    if (t < g_pushUntil) {
        const Vector3 fw = ENTITY::GET_ENTITY_FORWARD_VECTOR(me());
        if (g_pushWorld) ENTITY::APPLY_FORCE_TO_ENTITY(me(), 1, vec(g_pushX, g_pushY, 0), vec(0, 0, 0), 0, FALSE, TRUE, TRUE, FALSE, TRUE);
        else ENTITY::APPLY_FORCE_TO_ENTITY(me(), 1, vec(g_pushX * fw.y - g_pushY * fw.x, g_pushX * fw.x + g_pushY * fw.y, 0.f), vec(0, 0, 0), 0, TRUE, TRUE, TRUE, FALSE, TRUE);
    }
    if (t < g_walkUntil && g_walkHead < 900.f && !g_walkSprint) {
        // (by the game's own "walk for me": a stick set for the next frame has gaps wherever a tick skips a frame, and he stumbles in them)
        const float d = std::remainder(g_walkHead * 0.01745329f - ENTITY::GET_ENTITY_HEADING(me()), 6.2831853f);  // (radians, as everywhere in this game)
        PLAYER::SIMULATE_PLAYER_INPUT_GAIT(PLAYER::GET_PLAYER_INDEX(), g_walkAmount, 300, d, TRUE, FALSE);
    } else if (t < g_walkUntil) {
        const float off = (g_walkHead - camYaw()) * 0.01745329f, ahead = g_walkHead > 900.f ? g_walkAmount : std::cos(off) * g_walkAmount;
        const float aside = g_walkHead > 900.f ? g_walkSide : -std::sin(off) * g_walkAmount;
        PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, joaat("INPUT_MOVE_UD"), -ahead);
        if (aside != 0.f) PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, joaat("INPUT_MOVE_LR"), aside);
        if (g_walkSprint) PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, joaat("INPUT_SPRINT"), 1.0f);
    }
    for (Press& pr : g_press)
        if (t < pr.until) PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, pr.hash, 1.0f);
    if (g_clip) WEAPON::SET_PED_INFINITE_AMMO_CLIP(p, FALSE);
    if (g_labShots > 0 && t >= g_labShotT) {
        const uint32_t w = move::testShot(t, g_labShotOwned);
        log("lab shot: weapon %08x%s, %d to go", w, w ? "" : " (no gun in his hand: nothing fired)", g_labShots - 1);
        g_labShots--;
        g_labShotT = t + 0.1;
    }
    {
        // what the player is doing, by the game's own flags: a line whenever one changes, so the log's clock gives how
        // long a punch, a jump or drawing a weapon really takes
        const int act = (PED::IS_PED_IN_MELEE_COMBAT(p) ? 1 : 0) | (PED::IS_PED_PERFORMING_MELEE_ACTION(p, 0, 0) ? 2 : 0) | (PED::IS_PED_RELOADING(p) ? 4 : 0) |
                        (PED::IS_PED_SHOOTING(p) ? 8 : 0) | (WEAPON::IS_PED_WEAPON_READY_TO_SHOOT(p) ? 16 : 0) | (WEAPON::IS_PED_ARMED(p, 7) ? 32 : 0) |
                        (PED::IS_PED_DUCKING(p) ? 64 : 0) | (PED::IS_PED_JUMPING(p) ? 128 : 0) | (ENTITY::IS_ENTITY_IN_AIR(p) ? 256 : 0) |
                        (PED::IS_PED_CLIMBING(p) ? 512 : 0) | (PED::IS_PED_VAULTING(p) ? 1024 : 0) | (PED::IS_PED_FALLING(p) ? 2048 : 0) |
                        (PED::IS_PED_RAGDOLL(p) ? 4096 : 0) | (TASK::IS_PED_ACTIVE_IN_SCENARIO(p, FALSE) ? 8192 : 0);
        if (act != g_act) {
            static const char* const kName[] = {"melee-combat", "melee-action", "reloading", "shooting", "ready-to-shoot", "armed", "ducking", "jumping", "in-air",
                                                "climbing", "vaulting", "falling", "ragdoll", "scene"};
            char what[200] = "";
            int at = 0;
            for (int i = 0; i < 14; i++)
                if ((act ^ (g_act < 0 ? 0 : g_act)) >> i & 1) at += sprintf_s(what + at, sizeof(what) - at, " %c%s", act >> i & 1 ? '+' : '-', kName[i]);
            log("lab act:%s (after %.2f s; ts %.2f, trees x%.1f)", what, g_actT > 0 ? t - g_actT : 0.0, g_ts, g_tree);
            g_act = act, g_actT = t;
        }
    }
    if (g_tasks) {
        // every task the game runs for him, with the time it comes and goes: the length of any action, whatever it is
        for (int i = 0; i < 640; i++) {
            const bool on = TASK::GET_IS_TASK_ACTIVE(p, i) != FALSE;
            if (on == g_taskOn[i]) continue;
            log("lab task: %c%d", on ? '+' : '-', i);
            g_taskOn[i] = on;
        }
    }
    if (g_gun) {
        if (PED::IS_PED_SHOOTING(p)) {
            static double said = 0;
            if (t - said > 0.10) log("lab gun: he is shooting (the game says so)");
            said = t;
        }
        // shots by the ammunition count (the game's "is shooting" flag covers several shots of an automatic weapon)
        uint32_t cur = 0;
        vh::invoke<uint64_t>(0x465FE2ABC5781BB4ull, p, &cur, 0, FALSE);
        const uint32_t type = cur ? WEAPON::GET_PED_AMMO_TYPE_FROM_WEAPON(p, cur) : 0;
        const int ammo = type ? WEAPON::GET_PED_AMMO_BY_TYPE(p, type) : -1;
        if (g_ammoLast >= 0 && ammo >= 0 && ammo < g_ammoLast) {
            const int k = g_ammoLast - ammo;
            g_shots += k, g_shotsAll += k;
            if (g_shotFirst == 0) g_shotFirst = t;
            g_shotLast = t;
        }
        g_ammoLast = ammo;
        static double nextGun = 0;
        if (t >= nextGun) {
            nextGun = t + 1.0;
            log("lab gun: weapon %08x, ammunition %d, %d shots this second, %d in all over %.2f s (first to last); wanted %d; ts %.2f, trees x%.1f", cur, ammo,
                g_shots, g_shotsAll, g_shotLast - g_shotFirst, PLAYER::GET_PLAYER_WANTED_LEVEL(p), g_ts, g_tree);
            g_shots = 0;
        }
    }
    // ---- the body's pace in the slow world: the game moves the walker in its own time, measured 2026-12-21
    if (g_vel && g_ts < 0.999f && !ENTITY::IS_ENTITY_IN_AIR(p) && !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) {
        const Vector3 v = speedVector(p);
        const float h = std::sqrt(v.x * v.x + v.y * v.y), hs = std::sqrt(g_velSet.x * g_velSet.x + g_velSet.y * g_velSet.y);
        const bool kept = hs > 0.5f && std::fabs(h - hs) < 0.15f * hs;  // the game left ours standing
        g_velRead += h, g_velKept += kept, g_velTicks++;
        const float k = 1.f / g_ts;
        if (g_vel == 1) {
            if (!kept && h > 0.2f && h < 9.f) {
                g_velSet = vec(v.x * k, v.y * k, v.z);
                ENTITY::SET_ENTITY_VELOCITY(p, g_velSet);
            } else if (!kept) g_velSet = {};
        } else if (g_vel >= 2 && h > 0.2f && h < 9.f) {
            // by position; the flags are GTA V's order, if this game kept it: keep the tasks, keep the IK, warp
            const float add = real - MISC::GET_FRAME_TIME();  // what the game's own step leaves out
            const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
            const int f = g_vel - 2;  // labvel 2: none; 3: keep tasks; 5: tasks and IK; 9: tasks, IK and warp
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(at.x + v.x * add, at.y + v.y * add, at.z), f & 1, f >> 1 & 1, f >> 2 & 1, 0.f);
        }
    }
    // ---- the ways tried
    if (g_rate > 0.f) PED::SET_PED_MOVE_RATE_OVERRIDE(p, g_rate);
    int calls = 0;
    g_forceAcc += g_force;
    for (; g_forceAcc >= 1.f; g_forceAcc -= 1.f, calls++) PED::FORCE_PED_AI_AND_ANIMATION_UPDATE(p, g_fa, g_fb);
    g_entAcc += g_ent;
    for (; g_entAcc >= 1.f; g_entAcc -= 1.f, calls++) ENTITY::FORCE_ENTITY_AI_AND_ANIMATION_UPDATE(p, g_ea);
    if (g_dtMult > 0.f && g_memOk && !g_dtSlots.empty()) {
        float saved[16];
        if (guardedScale(g_dtSlots, g_dtMult, saved)) {
            PED::FORCE_PED_AI_AND_ANIMATION_UPDATE(p, g_da, g_db);
            if (!guardedRestore(g_dtSlots, saved)) g_memOk = false;
            calls++;
        } else {
            g_memOk = false;
            g_dtMult = 0;
            log("lab: fault while writing the frame step, memory work off");
        }
    }
    if (g_stepMult > 0.f && g_memOk && !g_dtSlots.empty()) {
        std::vector<A> pick;
        for (size_t i = 0; i < g_dtSlots.size(); i++)
            if (g_stepMask >> i & 1) pick.push_back(g_dtSlots[i]);
        float saved[16];
        if (!guardedScale(pick, g_stepMult, saved)) {
            g_memOk = false;
            g_stepMult = 0;
            log("lab: fault while writing the frame step, memory work off");
        }
    }
    {
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
        if (g_haveLastPos) g_path += std::sqrt((at.x - g_lastPos.x) * (at.x - g_lastPos.x) + (at.y - g_lastPos.y) * (at.y - g_lastPos.y));
        g_lastPos = at, g_haveLastPos = true;
    }
    float d2[5];
    if (have && calls > 0 && distances(p, d2)) {
        for (int i = 0; i < 5; i++) g_poseSum += std::fabs(d2[i] - d[i]), d[i] = d2[i];
        g_calls += calls;
    }
    if (have) std::memcpy(g_prev, d, sizeof g_prev), g_havePrev = true;
    g_gameDt += MISC::GET_FRAME_TIME();
    g_sysDt += MISC::GET_SYSTEM_TIME_STEP();
    g_realDt += real;
    g_ticks++;
    if (g_secT == 0) g_secT = t, g_timer0 = MISC::GET_GAME_TIMER();
    if (t - g_secT >= 1.0 && g_ticks > 0) {
        const float sec = static_cast<float>(t - g_secT);
        const move::Debug& dbg = move::debug();
        const int timer = MISC::GET_GAME_TIMER();
        log("lab: step x%.1f mask %x: really %.0f km/h, game timer %.2f s a second", g_stepMult, g_stepMask, g_path / sec * 3.6f, (timer - g_timer0) / 1000.f / sec);
        g_timer0 = timer;
        g_path = 0;
        if (g_vel && g_velTicks) log("lab: vel way %d: read %.2f m/s in the game's time, ours kept on %.0f %% of the ticks", g_vel, g_velRead / g_velTicks, 100.f * g_velKept / g_velTicks);
        g_velRead = g_velKept = 0, g_velTicks = 0;
        log("lab: trees x%.2f (set %.2f, %d found, %.0f of %.0f updates/s), gait %c, in the air %d", g_tree, warp::factor(), warp::trees(), warp::hitsPerSecond(),
            warp::callsPerSecond(), TASK::IS_PED_SPRINTING(p) ? 'S' : TASK::IS_PED_RUNNING(p) ? 'R' : TASK::IS_PED_WALKING(p) ? 'W' : '-',
            ENTITY::IS_ENTITY_IN_AIR(p) != FALSE);
        log("lab: ts %.2f%s, limbs %.2f m/s, %.1f steps/s, %.0f km/h, riding %d | force %.1f(%d,%d) ent %.1f(%d) rate %.2f dt x%.1f: %d calls, pose moved "
            "%.4f m a call | a tick: game %.2f ms, system %.2f ms, real %.2f ms",
            g_ts, g_human ? " human" : "", g_limbSum / sec, dbg.steps, move::speed() * 3.6f, move::riding() ? 1 : 0, g_force, g_fa, g_fb, g_ent, g_ea, g_rate,
            g_dtMult, g_calls, g_calls ? g_poseSum / g_calls : 0.f, g_gameDt / g_ticks * 1000, g_sysDt / g_ticks * 1000, g_realDt / g_ticks * 1000);
        g_secT = t;
        g_limbSum = g_poseSum = g_gameDt = g_sysDt = g_realDt = 0;
        g_ticks = g_calls = 0;
    }
}

void onUnload() {
    if (g_tsHeld) MISC::SET_TIME_SCALE(1.0f);
    if (g_tsHeld || g_capSet || !g_patched.empty() || g_scanThread.joinable()) log("lab: to put back: ts %d, cap %d, %d values, thread %d", g_tsHeld, g_capSet, static_cast<int>(g_patched.size()), g_scanThread.joinable());
    g_tsHeld = false;
    if (g_capSet) cap(0.f);
    g_scanStop = true;
    if (g_scanThread.joinable()) g_scanThread.join();
    clipsOff();
    g_on = false;
}
bool pressed(uint32_t hash) {  // a test holds this control (the mod's own input wants to know as well)
    const double t = now();
    for (const Press& pr : g_press)
        if (pr.hash == hash && t < pr.until) return true;
    return false;
}
}  // namespace sf::lab
