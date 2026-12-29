// SpeedForce - the player's own clock in the slow world (build 1.0.2.1 only).
//
// The world is slowed down with the game's own time scale. Everything the player does then runs on a second clock, in
// real time, computed from ONE factor (1 / the world's speed):
//
// 1. His body. The game moves every body with one time step for the whole world: position += velocity * step, once per
//    body (game+0x5300840). His body - and only his - gets the step of real time; his velocity, his collisions and
//    everything the game knows about them stay what they are at normal speed.
// 2. His code. The game keeps its time in one structure (game+0xABBEF40: milliseconds, frame, step in seconds ...),
//    which some 9400 places in its code read directly. Each of them becomes a switch: code at work on the player reads
//    his clock, all other code the world's. "At work on the player" is a mark of the thread, set while one of the game's
//    functions runs for him (g_ctx: which functions, and how to tell that it is him) and cleared for every other job.
// 3. His animation: timewarp.cpp does the same for the time step of his motion trees.
//
// When the world goes back to its own speed its clock jumps to the player's: both only ever go forward, and no timer
// that was set on one of them is ever read as lying in the future.
#include "pclock.h"

#include <immintrin.h>
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <new>
#include <set>
#include <string>
#include <vector>

#include "hook.h"
#include "collide.h"
#include "movement.h"

namespace sf::pclock {
using A = uintptr_t;

// ---- the functions that run for one ped (or one of his parts)
enum Kind : uint8_t {
    kPed,     // argument ARG is the ped's object
    kId,      // ... is his id
    kPart,    // [ARG + OFF] is his object (its lowest bits are flags)
    kPartId,  // [ARG + OFF] is his id
    kPart2,   // [[ARG + OFF] + OFF2] is his object
    kPartId2, // [[ARG + OFF] + OFF2] is his id
    kReset,   // a job of the game: starts on the world's clock whatever the thread was doing
    kFrame,   // the game has stepped its clocks
    kProbe,   // tests: how is he recognised here?
    kTree,    // tests: a motion tree gets its step (first argument the tree, XMM1 the step)
    kSpy,     // tests: write down who calls, with what
    kBody,    // a body moves on (see bodyStep)
    kContact, // the physics prepare one contact of two bodies, the step in xmm2: his body moves by his step, so a contact
              // of his must be worked out for that one too (or he sinks in by what the world's step does not see)
};
struct Entry {
    void* orig = nullptr;  // these three must stay first (ctxhook.asm)
    void* enter = nullptr;
    void* leave = nullptr;
    Kind kind = kPed;
    uint8_t arg = 0;
    int16_t off = 0, off2 = 0;
    int8_t dtXmm = -1;     // a time step among the arguments: the number of its XMM register, 8 + n for the n-th on the stack
    int8_t dtArg = -1;     // or a float at [argument dtArg + dtOff]
    int16_t dtOff = -1;
    int index = 0;
    std::atomic<int> calls{0}, mine{0};
    bool own = false;  // everybody on his own clock: him on his, the others on the world's (table: argument | 0x80)
};
struct Ctx {
    uint32_t rva;
    uint8_t len;
    const char* bytes;
    Kind kind;
    uint8_t arg;
    int16_t off, off2;
    int8_t dtXmm, dtArg;
    int16_t dtOff;
};
}  // namespace sf::pclock

extern "C" void sfCtxBody();
extern "C" uint64_t sfCtxEnter(sf::pclock::Entry* e, uint64_t* regs);
extern "C" void sfCtxLeave(sf::pclock::Entry* e, uint64_t* regs, uint64_t what);

namespace sf::pclock {
namespace {
// the game's clock structure (game+0xABBEF40)
struct Clock {
    uint32_t ms, frame, prevMs;
    float step;      // seconds
    uint32_t stepMs;
    float perSecond;
    float rest;      // the part of a millisecond that is left over
    uint32_t pad;
};
constexpr A kMain = 0xABBEF40, kMainEnd = 0xABBEF58;
constexpr A kReal = 0xA943768;  // the same without any time scale
Clock* g_clockP = nullptr;  // in memory that stays when the plugin goes, like everything a thread of the game may still hold
#define g_clock (*g_clockP)
std::atomic<int> g_inside{0};  // threads that will still come back to sfCtxLeave

A g_base = 0;
std::atomic<float> g_k{1.f};      // what the hooks use
float g_want = 1.f;
std::atomic<A> g_ped{0}, g_inst{0}, g_car{0};  // himself, his body, the car he sits in
std::atomic<uint32_t> g_id{0};
std::atomic<int> g_bodySteps{0};
int g_state = 0;                  // 0 not tried, 1 in, -1 not possible
int g_mask = 0xFF;                // tests: which parts are on: 1 body, 2 code
DWORD g_slot = TLS_OUT_OF_INDEXES;
uint32_t g_teb = 0;               // where the thread's mark is: gs:[g_teb] ...
int g_more = -1;                  // ... or, past the first 64 slots, [gs:[1780h] + g_more]
double g_ahead = 0;               // how far his clock is ahead of the world's, ms
std::atomic<bool> g_catchUp{false};
// After the slow world (0.15.0): both clocks go at the same pace, his stays ahead by what it gained. Nobody's timers may
// see the world's clock jump (user, 2026-12-23: who was shot in the slow world stood upright again when it ended: the fall
// had a time limit on the world's clock, and that clock leapt minutes ahead). merge() lets it jump, when nobody falls any more.
std::atomic<bool> g_apart{false};
bool g_keepSlot = false;          // switches are still in the game's code: the thread slot they look into must stay

const uint32_t kSites[][2] = {
#include "clocksites.inc"
};
constexpr int kSiteN = static_cast<int>(sizeof kSites / sizeof kSites[0]);

// ---- tests: how fast do all bodies really move, and how fast do they think they do? (command "world")
struct Seen { std::atomic<A> inst{0}; float last[3], path, nominal; int n; uint32_t id; };
constexpr int kSeen = 4096;
std::unique_ptr<Seen[]> g_seen;
std::atomic<bool> g_watch{false};
void watch(A inst) {
    uint32_t i = static_cast<uint32_t>((inst >> 4) * 2654435761u) % kSeen;
    for (int k = 0; k < 40; k++, i = (i + 1) % kSeen) {
        A is = g_seen[i].inst.load(std::memory_order_relaxed);
        if (!is && g_seen[i].inst.compare_exchange_strong(is, inst)) is = inst;
        if (is != inst) continue;
        Seen& s = g_seen[i];
        const float* p = reinterpret_cast<const float*>(inst + 0x80);
        if (s.n) {
            const float dx = p[0] - s.last[0], dy = p[1] - s.last[1], dz = p[2] - s.last[2], d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d < 20.f) s.path += d;
        }
        s.last[0] = p[0], s.last[1] = p[1], s.last[2] = p[2];
        const A col = *reinterpret_cast<const A*>(inst + 0x20);
        if (col > 0xFFFF) {
            const float* v = reinterpret_cast<const float*>(col + 0xD0);
            s.nominal += std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        }
        if (!s.n) {
            const A e = *reinterpret_cast<const A*>(inst + 0x48) & ~A(15);
            s.id = e > 0xFFFF ? *reinterpret_cast<const uint32_t*>(e + 0x9C) : 0;
        }
        s.n++;
        return;
    }
}

// ---- tests: how much time does the game give each motion tree? (part of "world")
inline void* marked();
thread_local uint32_t t_sys = 0;  // tests: the system this thread is working for
struct TreeSeen { std::atomic<A> tree{0}; std::atomic<float> sum{0}; uint32_t sys[4] = {}; float part[4] = {}; int n[4] = {}; int his[4] = {}; float dt[40] = {}; int dts = 0; A back[24] = {}; };
constexpr int kTreeSeen = 2048;
std::unique_ptr<TreeSeen[]> g_treeSeen;
void watchTree(A tree, float dt, const uint64_t* r) {
    uint32_t i = static_cast<uint32_t>((tree >> 4) * 2654435761u) % kTreeSeen;
    for (int k = 0; k < 40; k++, i = (i + 1) % kTreeSeen) {
        TreeSeen& s = g_treeSeen[i];
        A is = s.tree.load(std::memory_order_relaxed);
        if (!is && s.tree.compare_exchange_strong(is, tree)) is = tree;
        if (is != tree) continue;
        s.sum = s.sum + dt;
        if (s.dts < 40) s.dt[s.dts++] = dt;
        if (!s.back[0]) s.back[0] = r[25], tracer::chainFrom(r[25], reinterpret_cast<A>(&r[26]), s.back + 1, 23);
        for (int j = 0; j < 4; j++)
            if (!s.sys[j] || s.sys[j] == t_sys + 1) { s.sys[j] = t_sys + 1, s.part[j] += dt, s.n[j]++, s.his[j] += marked() != nullptr; break; }
        return;
    }
}

// ---- tests: "spy PLACE BYTES [calls]": the first calls of a function: thread's system, clock, arguments, callers
struct SpySeen { std::atomic<uint32_t> key{0}; int n = 0; };
SpySeen g_spySeen[64];
int g_spyMax = 3;
A g_spyTrees[8] = {};
std::atomic<int> g_spyHis{-1};  // only calls that get one of his motion trees as this argument
void spy(const Entry& e, const uint64_t* r) {
    // each way in (caller, system, clock) up to g_spyMax times
    const int ht = g_spyHis;
    if (ht >= 0 && std::find(g_spyTrees, g_spyTrees + 8, r[ht & 3]) == g_spyTrees + 8) return;
    const uint32_t key = (static_cast<uint32_t>(r[25]) * 31 + t_sys * 7 + (marked() ? 1 : 0)) | 1;
    for (SpySeen& s : g_spySeen) {
        uint32_t is = s.key.load();
        if (!is && s.key.compare_exchange_strong(is, key)) is = key;
        if (is != key) continue;
        if (s.n >= g_spyMax) return;
        s.n++;
        const float* f = reinterpret_cast<const float*>(&r[4]);
        A back[14] = {};
        tracer::chainFrom(r[25], reinterpret_cast<A>(&r[26]), back, 13);
        std::string c;
        char q[24];
        for (A v : back) if (v) sprintf_s(q, " %llx", static_cast<unsigned long long>(v - g_base)), c += q;
        log("spy %x: system %x, %s clock; %llx %llx %llx %llx; x0-3 %g %g %g %g; from %llx%s", e.index, t_sys, marked() ? "his" : "the world's", r[0], r[1], r[2], r[3], f[0], f[4], f[8], f[12], r[25] - g_base, c.c_str());
        return;
    }
}

// ---- how far a body moves in a frame (game+0x557080: body, .., .., the step's vector, part). Two jobs lead here, one for
// figures and loose things and one for cars; his body and the car he sits in get the step of real time
std::atomic<float> g_lastDt{0};
inline bool isHis(A inst) {
    if (inst < 0x10000) return false;
    if (inst == g_inst.load(std::memory_order_relaxed)) return true;
    const A car = g_car.load(std::memory_order_relaxed);
    if (!car) return false;
    // (Guarded: of the two that touch each other one can be no body at all but a number, the sea under a boat: in a dinghy in
    // the slow world this took the game down, 2026-12-22 10:02.)
    __try {
        return (*reinterpret_cast<const A*>(inst + 0x48) & ~A(15)) == car;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void bodyStep(uint64_t* r) {
    thread_local struct alignas(16) { float v[4]; } own;
    const A inst = r[0];
    const float* dt = reinterpret_cast<const float*>(r[3]);
    g_lastDt.store(dt[0], std::memory_order_relaxed);
    if (isHis(inst)) {
        const float k = (g_mask & 1) ? g_k.load(std::memory_order_relaxed) : 1.f;
        for (int i = 0; i < 4; i++) own.v[i] = dt[i] * k;
        r[3] = reinterpret_cast<A>(own.v);
        g_bodySteps.fetch_add(1, std::memory_order_relaxed);
    }
    if (g_watch.load(std::memory_order_relaxed)) {
        __try { watch(inst); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
}

// ---- which functions
const Ctx kCtx[] = {
// the functions that run for one ped (tools/re/ghook.py for the bytes): place, bytes moved, bytes, how he is told, argument, offsets, the time step among the arguments
{0x22264D0, 7, "\x56\x57\x53\x48\x83\xec\x70", kFrame, 0, 0, 0, -1, -1, -1},                  // the game steps its clocks
{0x63E6A, 14, "\x48\x8d\x4b\x0f\x48\x89\xda\x48\x83\xe1\xf0\xff\x53\x50", kReset, 1, 0x50, 0, -1, -1, -1},  // jobs, one after the other in a loop: the call of their system's function (offsets: where it is)
{0x2570310, 5, "\x41\x56\x56\x57\x53", kReset, 0, 0x30, 0x18, -1, -1, -1},
{0x256FA70, 6, "\x41\x57\x41\x56\x41\x55", kReset, 0, 0xB0, 0x18, -1, -1, -1},
{0x25705C0, 6, "\x56\x57\x48\x83\xec\x28", kReset, 0, 0, 0, -1, -1, -1},
{0xA10C00, 5, "\x41\x56\x56\x57\x53", kPart, 0, 8, 0, 1, -1, -1},                             // his way of moving gives his body its velocity
{0x5439090, 7, "\x48\x83\xec\x48\x0f\xb6\xc2", kContact, 0, 0, 0, -1, -1, -1},                         // the physics: one contact
{0x557080, 6, "\x41\x57\x41\x56\x41\x55", kBody, 0, 0, 0, -1, -1, -1},                                 // a body moves on
{0x25706F0, 8, "\x56\x57\x55\x53\x48\x83\xec\x28", kPart2, 0, 0, 0x100, -1, 0, 16},                           // his task network's step
{0x51B7E90, 5, "\x56\x48\x83\xec\x30", kPart, 128, 8, 0, -1, -1, -1},                             // one person's tasks, within the system 3E6B7C0 that runs them for everybody: without this a person shot in the slow world stood up straight again (their limp state timed out on his clock). The step handed in is the world's already
{0x1A7A70, 6, "\x41\x56\x56\x57\x55\x53", kPart, 128, 8, 0, -1, -1, -1},                         // whom one person has in his sights, within the system 40097B0: everybody else's list keeps the world's time (it crashed on a target that was gone, 2026-12-22 17:40)
{0x53DAC70, 6, "\x41\x57\x41\x56\x41\x55", kPart, 128, 8, 0, -1, -1, -1},                         // the same list: who gets on it and who goes off it (crashes 2026-12-22: his entries were stamped by his clock and looked after by the world's, so whoever was gone stayed on it)
{0x631C00, 6, "\x41\x57\x41\x56\x41\x54", kPart, 128, 8, 0, -1, -1, -1},                         // the same list: how far away they are
{0x4B660, 5, "\x41\x57\x41\x56\x56", kPart, 128, 8, 0, 1, -1, -1},                                      // his animation starts, with the step summed up since
{0x3BE2840, 8, "\x56\x57\x53\xb8\x30\x21\x00\x00", kPart, 128, 8, 0, 1, -1, -1},                                // his body's movement step
};
constexpr int kCtxFixed = static_cast<int>(sizeof kCtx / sizeof kCtx[0]);
std::vector<Ctx> g_ctx;             // these and, in tests, the ones of SpeedForce\\ctx.txt
std::vector<std::string> g_ctxBytes;
int kCtxN = 0;
const uint32_t kSystems[] = {       // the game's systems (one function for all things of a kind) that run on his clock
// the game's systems that run on the player's clock (found by halving, 2026-12-22); build 1.0.2.1
0x560B0, 0x164470, 0x2251E0, 0x229980, 0x317110, 0x31EC80, 0x32A830, 0x32B3E0, 0x3534F0, 0x3AD920, 0x435400, 0x49B910,
0x4BD630, 0x4CAE30, 0x4CF8E0, 0x511A10, 0x521990, 0x5D09F0, 0x6B71C0, 0x6B8960, 0x737730, 0x73C490, 0x793E10, 0x844220,
0x89B7C0, 0x8AA5D0, 0x97BFE0, 0x9ADDC0, 0xA1B140, 0xA54DC0, 0xA811E0, 0xA8E210, 0xAA5040, 0xAC59D0, 0xAD6430, 0xB0BEC0,
0xB9B100, 0xBB6AC0, 0xC4AF90, 0xC6C5A0, 0xC8A340, 0xC8AE80, 0xCEECA0, 0xDC4AF0, 0xF03220, 0xF32DE0, 0xF6C8D0, 0xF88A60,
0xFD77C0, 0xFE6340, 0x12B68C0, 0x132CE20, 0x143F3F0, 0x14EE070, 0x1511FE0, 0x162DDA0, 0x16B92A0, 0x1FA5480, 0x1FC5220, 0x20807C0,
0x21C26C0, 0x21C3290, 0x21D0B80, 0x21D0C90, 0x21DF2F0, 0x21DF310, 0x21DF3C0, 0x21DF400, 0x21E5160, 0x21E51D0, 0x21F2A90, 0x21F6570,
0x21F8090, 0x220E9A0, 0x22B2830, 0x22B2B20, 0x244CA10, 0x254BEC0, 0x2655490, 0x2734960, 0x2734BD0, 0x2734C40, 0x2734D30, 0x2734DA0,
0x2735160, 0x2735200, 0x27355E0, 0x27363D0, 0x27364E0, 0x2738070, 0x273D330, 0x279FBD0, 0x27A2B50, 0x2861D00, 0x2973350, 0x297D750,
0x2B08BA0, 0x2B0C140, 0x2C01180, 0x2D0CE40, 0x2D96810, 0x2D979B0, 0x2E1CFA0, 0x2E1D050, 0x2E1FCE0, 0x2E1FF10, 0x2E1FFC0, 0x2E20090,
0x2E20110, 0x2E201B0, 0x2E201D0, 0x2E20480, 0x2E26CD0, 0x2E26D40, 0x2E29F20, 0x2E2A410, 0x2E2AB50, 0x2E8ACE0, 0x2F70CF0, 0x2FE8F50,
0x31CB990, 0x35D18B0, 0x37DC3E0, 0x37E0700, 0x37FAE30, 0x3800E00, 0x3802B80, 0x3925790, 0x3925FE0, 0x3928BE0, 0x3929550, 0x395BCC0,
0x395D500, 0x399E780, 0x39ADAF0, 0x3ADB8A0, 0x3ADB930, 0x3B76FA0, 0x3C90440, 0x3CB45E0, 0x3CB78D0, 0x3CBC090, 0x3CBD190, 0x3CBE230,
0x3CBEA80, 0x3CBF330, 0x3CBFBE0, 0x3CC0490, 0x3CC3230, 0x3D144B0, 0x3D1B410, 0x3D1DA80, 0x3D24070, 0x3D35AE0, 0x3D36340, 0x3D42980,
0x3D54740, 0x3D75510, 0x3D757F0, 0x3D76490, 0x3D766F0, 0x3D7E0C0, 0x3D82B90, 0x3D830C0, 0x3D83340, 0x3D90A10, 0x3E5E500, 0x3E5E7B0,
0x3E5E8F0, 0x3E5E9F0, 0x3E5ED90, 0x3E5EE20, 0x3E6B7C0, 0x3E71B10, 0x3E757D0, 0x3E79710, 0x3E7A920, 0x3E7C470, 0x3E7CCC0, 0x3E7D790,
0x3E7FB80, 0x3F69F30, 0x3F69FB0, 0x3F6A770, 0x3F6ABF0, 0x3F6B030, 0x3F784F0, 0x3F7AA80, 0x3F7CBC0, 0x3F7D410, 0x3F80A80, 0x3F876D0,
0x3F8BEC0, 0x3F906E0, 0x3F9ADB0, 0x3F9B740, 0x3F9C320, 0x3F9F0F0, 0x3FA0DB0, 0x3FA2080, 0x3FC0F00, 0x3FC1770, 0x3FC4A70, 0x3FE0EF0,
0x3FE1F90, 0x3FED900, 0x40001A0, 0x4001680, 0x40097B0, 0x400A850, 0x400E440, 0x4010A30, 0x40112E0, 0x40121B0, 0x4012AE0, 0x401CE90,
0x4024630, 0x4029700, 0x40BC810, 0x40BCC10, 0x41543C0, 0x4EBB1D0, 0x4F54CF0, 0x4F9FD70, 0x502B700, 0x5104AA0, 0x549F780, 
};
// a set of places in the game, read by every job: open addressing, swapped as a whole
struct Set {
    static constexpr uint32_t kSize = 4096;
    uint32_t at[kSize]{};
    static uint32_t slot(uint32_t v) { return (v * 2654435761u) >> 20; }
    void add(uint32_t v) {
        for (uint32_t i = slot(v);; i = (i + 1) % kSize)
            if (at[i] == v || !at[i]) { at[i] = v; return; }
    }
    bool has(uint32_t v) const {
        for (uint32_t i = slot(v); at[i]; i = (i + 1) % kSize)
            if (at[i] == v) return true;
        return false;
    }
};
Set g_sets[2];
std::atomic<Set*> g_systems{nullptr};
Entry* g_entries = nullptr;
std::vector<hook::Def> g_defs;

inline void mark(void* v) {
    if (g_more < 0) return __writegsqword(g_teb, reinterpret_cast<uint64_t>(v));
    if (const A more = __readgsqword(0x1780)) *reinterpret_cast<void**>(more + g_more) = v;
    else if (v) TlsSetValue(g_slot, v);  // makes the thread's room for these slots
}
inline void* marked() {
    if (g_more < 0) return reinterpret_cast<void*>(__readgsqword(g_teb));
    const A more = __readgsqword(0x1780);
    return more ? *reinterpret_cast<void**>(more + g_more) : nullptr;
}

bool peek(A at, void* out, size_t n) {
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(at), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool isHimRaw(const Entry& e, const uint64_t* r) {
    const A ped = g_ped.load(std::memory_order_relaxed);
    if (!ped) return false;
    const uint32_t id = g_id.load(std::memory_order_relaxed);
    const A v = r[e.arg];
    switch (e.kind) {
        case kPed: return (v & ~A(15)) == ped;
        case kId: return static_cast<uint32_t>(v) == id;
        case kPart: return v > 0xFFFF && (*reinterpret_cast<const A*>(v + e.off) & ~A(15)) == ped;
        case kPartId: return v > 0xFFFF && *reinterpret_cast<const uint32_t*>(v + e.off) == id;
        case kPart2:
        case kPartId2: {
            if (v <= 0xFFFF) return false;
            const A q = *reinterpret_cast<const A*>(v + e.off);
            if (q <= 0xFFFF) return false;
            return e.kind == kPart2 ? (*reinterpret_cast<const A*>(q + e.off2) & ~A(15)) == ped : *reinterpret_cast<const uint32_t*>(q + e.off2) == id;
        }
        default: return false;
    }
}

bool isHim(const Entry& e, const uint64_t* r) {
    __try {
        return isHimRaw(e, r);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
constexpr uint32_t kMoveStep = 0x3BE2840;
bool isHisCar(A v) {  // [v + 8]: the thing it is about
    const A car = g_car.load(std::memory_order_relaxed);
    if (!car || v <= 0xFFFF) return false;
    __try {
        return (*reinterpret_cast<const A*>(v + 8) & ~A(15)) == car;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// A job's own data (the block its system's function gets) can hold the world's step or time, copied by whoever made the
// job: for a system on his clock they become his. The block belongs to this frame's job alone, nothing is put back.
struct ArgSeen { std::atomic<uint32_t> key{0}; std::atomic<int> n{0}; };  // key: system << 8 | dword | 0x80 for the time
constexpr int kArgSeen = 2048;
ArgSeen g_argSeen[kArgSeen];
std::atomic<bool> g_argWatch{false};
void noteArg(uint32_t sys, int i, bool ms) {
    const uint32_t key = sys << 7 | static_cast<uint32_t>(i) | (ms ? 64u : 0u);
    for (uint32_t h = key * 2654435761u >> 21, k = 0; k < 64; k++, h = (h + 1) % kArgSeen) {
        uint32_t is = g_argSeen[h].key.load(std::memory_order_relaxed);
        if (!is && g_argSeen[h].key.compare_exchange_strong(is, key)) is = key;
        if (is == key) { g_argSeen[h].n++; return; }
    }
}
A blockOf(const Entry& e, const uint64_t* r) {
    if (e.off == 0x50) return (r[0] + 0xF) & ~A(15);
    const A j = *reinterpret_cast<const A*>(r[0] + 0x18);
    return ((e.off == 0x30 ? j + 0xF : j + 0x2F)) & ~A(15);
}
void jobData(const Entry& e, const uint64_t* r, uint32_t sys, bool his) {
    __try {
        uint32_t* b = reinterpret_cast<uint32_t*>(blockOf(e, r));
        const Clock* w = reinterpret_cast<const Clock*>(g_base + kMain);
        const uint32_t step = *reinterpret_cast<const uint32_t*>(&w->step), ms = w->ms;
        const int n = e.off == 0x50 ? 16 : e.off == 0x30 ? 12 : 32;  // up to the function's own place in the job
        for (int i = 0; i < n; i++) {
            const bool isStep = b[i] == step && step, isMs = b[i] == ms && ms > 0xFFFF;
            if (!isStep && !isMs) continue;
            if (g_argWatch.load(std::memory_order_relaxed)) noteArg(sys, i, isMs);
            if (his) b[i] = isStep ? *reinterpret_cast<const uint32_t*>(&g_clock.step) : g_clock.ms;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
// the function of the system a job runs: where it is depends on the job's kind (Entry::off)
uint32_t systemOf(const Entry& e, const uint64_t* r) {
    __try {
        A v = r[e.arg];
        if (e.off2) v = *reinterpret_cast<const A*>(v + e.off2);
        return static_cast<uint32_t>(*reinterpret_cast<const A*>(v + e.off) - g_base);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// ---- both clocks, right after the game stepped its own
void frame() {
    auto* world = reinterpret_cast<Clock*>(g_base + kMain);
    // how much slower the world really goes this frame, by the game's own clock that no time scale slows: whatever
    // slows it (our scale on its way in or out, the weapon wheel), he keeps the real time
    if (g_apart.load(std::memory_order_relaxed)) g_k = 1.0001f;
    else if (g_k.load(std::memory_order_relaxed) > 1.f) {
        const float real = reinterpret_cast<const Clock*>(g_base + kReal)->step;
        if (world->step > 1e-6f && real > 1e-5f && real < 0.2f) g_k = clampf(real / world->step, 1.0001f, 400.f);
        // a frame that took longer than that: he goes 0.2 s at most, whatever the world's step has become meanwhile
        else if (world->step > 1e-6f) g_k = std::min(g_k.load(std::memory_order_relaxed), clampf(0.2f / world->step, 1.0001f, 400.f));
    }
    const float k = (g_mask & 2) ? g_k.load(std::memory_order_relaxed) : 1.f;
    static uint32_t lastWorld = 0;
    const bool stepped = world->ms != lastWorld || world->frame != g_clock.frame;  // not while the game is paused
    if (g_catchUp.exchange(false)) {
        // back to one clock: the world's jumps ahead to his
        if (g_ahead > 0) world->ms += static_cast<uint32_t>(g_ahead), world->prevMs = world->ms - world->stepMs;
        g_ahead = 0;
    }
    // a step of less than a millisecond would be 0 in whole ones, which the game never meets by itself (it hung at 0.02,
    // 2026-12-22 05:01)
    if (k > 1.f && world->stepMs == 0 && world->step > 0) world->stepMs = 1;
    if (stepped) {
        const float step = world->step * k;
        const double ms = static_cast<double>(step) * 1000.0;
        g_ahead += k > 1.f && !g_apart.load(std::memory_order_relaxed) ? ms - static_cast<double>(world->step) * 1000.0 : 0.0;
        g_clock.prevMs = g_clock.ms;
        g_clock.step = step;
        g_clock.stepMs = static_cast<uint32_t>(ms);
        g_clock.perSecond = step > 0 ? 1.f / step : world->perSecond;
        g_clock.rest = world->rest;
    }
    g_clock.frame = world->frame;
    g_clock.ms = world->ms + static_cast<uint32_t>(g_ahead);
    if (g_clock.prevMs > g_clock.ms) g_clock.prevMs = g_clock.ms;
    lastWorld = world->ms;
}

// ---- tests: how a function's arguments lead to the player
struct Probe {
    std::atomic<int> direct[4], id[4], part[4][64], partId[4][128];
    std::atomic<int> dt[4], dtStack[8], dtMem[4][128];
    std::atomic<int> two[16][256];  // [[first argument + 8 a] + 8 b] is his object  // the clock's step among the arguments: in XMM n, on the stack, behind a pointer
};
std::unique_ptr<Probe[]> g_probe;
void probe(Entry& e, const uint64_t* r) {
    Probe& p = g_probe[e.index];
    const A ped = g_ped;
    const uint32_t id = g_id;
    const uint32_t step = *reinterpret_cast<const uint32_t*>(g_base + kMain + 0xC);
    for (int i = 0; i < 8; i++)
        if (static_cast<uint32_t>(r[30 + i]) == step) p.dtStack[i]++;
    for (int a = 0; a < 4; a++) {
        if (static_cast<uint32_t>(r[4 + 2 * a]) == step) p.dt[a]++;
        const A v = r[a];
        if ((v & ~A(15)) == ped) p.direct[a]++;
        if (v == id) p.id[a]++;
        if (v < 0x10000000 || (v & 3) || v > 0x7FFFFFFF0000ull) continue;
        A buf[64];
        if (!peek(v, buf, sizeof buf)) continue;
        if (a == 0)
            for (int i = 0; i < 16; i++) {
                A in[256];
                if (buf[i] < 0x10000000 || (buf[i] & 7) || buf[i] > 0x7FFFFFFF0000ull || (buf[i] & ~A(15)) == ped || !peek(buf[i], in, sizeof in)) continue;
                for (int j = 0; j < 256; j++)
                    if ((in[j] & ~A(15)) == ped) p.two[i][j]++;
            }
        for (int i = 0; i < 64; i++) {
            if ((buf[i] & ~A(15)) == ped) p.part[a][i]++;
            if (static_cast<uint32_t>(buf[i]) == id) p.partId[a][i * 2]++;
            if (static_cast<uint32_t>(buf[i] >> 32) == id) p.partId[a][i * 2 + 1]++;
            if (static_cast<uint32_t>(buf[i]) == step) p.dtMem[a][i * 2]++;
            if (static_cast<uint32_t>(buf[i] >> 32) == step) p.dtMem[a][i * 2 + 1]++;
        }
    }
}

// ---- the 9400 places that read the clock
// Times noted on his clock lie ahead of the world's. Read there, "now - then" comes out below nothing, and the game takes it for
// 4.29 million seconds: a spring that went through them in steps of 0.05 s never came to an end (2026-12-22 10:23, the game stood
// still). Such a difference counts as ten seconds: long ago, as before, but something one can count through. The game has one
// function for it (kElapsed: now in edx, then in ecx) and does it in place elsewhere (elapsedsites.inc, from tools/re/elapsed.py).
constexpr uint32_t kElapsed = 0x4DC06D0, kLongAgo = 10000;
const uint8_t kElapsedOld[14] = {0x89, 0xC8, 0xF7, 0xD8, 0x39, 0xD1, 0xF7, 0xD1, 0x0F, 0x47, 0xC1, 0x01, 0xD0, 0xC3};
const uint8_t kElapsedNow[14] = {0x89, 0xD0, 0x29, 0xC8, 0x73, 0x05, 0xB8, kLongAgo & 255, kLongAgo >> 8, 0, 0, 0xC3, 0xCC, 0xCC};
bool g_elapsed = false;  // the function is there as known
const uint32_t kElapsedSites[][5] = {
#include "elapsedsites.inc"
};
struct Patch { uint32_t rva; uint8_t len; uint8_t old[15], now[15]; uint8_t* at; };
std::unique_ptr<Patch[]> g_patch;
int g_patchN = 0;
std::vector<A> g_from, g_to;
void writePatches(void* back) {
    A lo = ~A(0), hi = 0;
    for (int i = 0; i < g_patchN; i++) lo = std::min<A>(lo, g_patch[i].rva), hi = std::max<A>(hi, g_patch[i].rva + 16);
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(g_base + lo), hi - lo, PAGE_EXECUTE_READWRITE, &old)) return;
    for (int i = 0; i < g_patchN; i++) std::memcpy(reinterpret_cast<void*>(g_base + g_patch[i].rva), back ? g_patch[i].old : g_patch[i].now, g_patch[i].len);
    if (g_elapsed) std::memcpy(reinterpret_cast<void*>(g_base + kElapsed), back ? kElapsedOld : kElapsedNow, sizeof kElapsedNow);
    VirtualProtect(reinterpret_cast<void*>(g_base + lo), hi - lo, old, &old);
    FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
}
// The switch for one place: the same instruction twice, once on his clock, once on the game's. No flag changes (JRCXZ),
// and the one register that is borrowed is put back.
uint8_t* makeSwitch(uint8_t* s, const uint8_t* ins, int len, int modrm, bool usesRcx, A target, A next) {
    uint8_t* p = s;
    const auto put = [&](std::initializer_list<int> b) { for (int x : b) *p++ = static_cast<uint8_t>(x); };
    const auto put32 = [&](int32_t v) { std::memcpy(p, &v, 4), p += 4; };
    const auto jump = [&](A to) { *p++ = 0xE9; put32(static_cast<int32_t>(to - (reinterpret_cast<A>(p) + 4))); };
    const auto onHis = [&](int reg) {  // [rip + x] becomes [reg + the field]
        std::memcpy(p, ins, len);
        int i = 0;
        while (p[i] == 0x66 || p[i] == 0xF2 || p[i] == 0xF3 || p[i] == 0xF0) i++;
        if ((p[i] & 0xF0) == 0x40) p[i] &= ~1;
        else if (p[i] == 0xC4) p[i + 1] |= 0x20;
        p[modrm] = static_cast<uint8_t>((p[modrm] & 0x38) | 0x80 | reg);
        const int32_t field = static_cast<int32_t>(target - (g_base + kMain));
        std::memcpy(p + modrm + 1, &field, 4);
        p += len;
    };
    const auto onWorld = [&] {
        std::memcpy(p, ins, len);
        const int32_t d = static_cast<int32_t>(target - (reinterpret_cast<A>(p) + len));
        std::memcpy(p + modrm + 1, &d, 4);
        p += len;
    };
    uint8_t* skip[2] = {};
    const auto toWorld = [&](int i) { put({0xE3, 0}); skip[i] = p; };  // jrcxz
    const auto land = [&] { for (uint8_t* k : skip) if (k) k[-1] = static_cast<uint8_t>(p - k); };
    const auto readMark = [&] {
        put({0x65, 0x48, 0x8B, 0x0C, 0x25});  // mov rcx, gs:[slot]
        put32(g_more < 0 ? static_cast<int32_t>(g_teb) : 0x1780);
        toWorld(0);
        if (g_more >= 0) {
            put({0x48, 0x8B, 0x89});  // mov rcx, [rcx + slot]
            put32(g_more);
            toWorld(1);
        }
    };
    if (!usesRcx) {
        put({0x51});  // push rcx
        readMark();
        onHis(1);
        put({0x59});
        jump(next);
        land();
        onWorld();
        put({0x59});
        jump(next);
    } else {
        put({0x52, 0x48, 0x89, 0xCA});  // push rdx; mov rdx, rcx
        readMark();
        put({0x48, 0x87, 0xD1});  // xchg rcx, rdx
        onHis(2);
        put({0x5A});
        jump(next);
        land();
        put({0x48, 0x89, 0xD1});  // mov rcx, rdx
        onWorld();
        put({0x5A});
        jump(next);
    }
    return p;
}
// After the switch of such a place: the instructions up to the "sub" that makes the difference, then the guard, then back.
uint8_t* makeElapsed(uint8_t* p, const uint32_t (&e)[5], A from) {
    std::memcpy(p, reinterpret_cast<const void*>(from), e[1]);
    for (int i = 3; i < 5; i++)
        if (e[i]) {
            int32_t d;
            std::memcpy(&d, p + e[i] - 1, 4);
            d += static_cast<int32_t>(from - reinterpret_cast<A>(p));
            std::memcpy(p + e[i] - 1, &d, 4);
        }
    p += e[1];
    *p++ = 0x73, *p++ = e[2] > 7 ? 6 : 5;  // jae: it is not below nothing
    if (e[2] > 7) *p++ = 0x41;
    *p++ = static_cast<uint8_t>(0xB8 + (e[2] & 7));
    std::memcpy(p, &kLongAgo, 4), p += 4;
    *p++ = 0xE9;
    const int32_t rel = static_cast<int32_t>(from + e[1] - (reinterpret_cast<A>(p) + 4));
    std::memcpy(p, &rel, 4);
    return p + 4;
}
struct TailAt { uint32_t rva; const uint8_t* at; } g_tailAt[160];  // tests
int g_tailN = 0;
bool preparePatches() {
    if (g_patch) return true;
    constexpr int kEl = static_cast<int>(sizeof kElapsedSites / sizeof kElapsedSites[0]);
    uint8_t* tails = hook::page(size_t(kEl) * 72);
    if (!tails) return false;
    int el = 0;
    uint8_t has[14];
    g_elapsed = peek(g_base + kElapsed, has, 14) && !std::memcmp(has, kElapsedOld, 14);
    if (!g_elapsed) log("clock: the game's function for \"how long ago\" is not as known, left as it is");
    auto list = std::make_unique<Patch[]>(kSiteN);
    int n = 0;
    uint8_t* room = hook::page(size_t(kSiteN) * 80);
    if (!room) return false;
    for (int i = 0; i < kSiteN; i++) {
        const uint32_t rva = kSites[i][0], f = kSites[i][1];
        const int len = f & 15, modrm = (f >> 4) & 15;
        Patch& q = list[n];
        q.rva = rva, q.len = static_cast<uint8_t>(len);
        if (!peek(g_base + rva, q.old, len)) return false;
        int32_t disp;
        std::memcpy(&disp, q.old + modrm + 1, 4);
        const A target = g_base + rva + len + disp;
        // it must really read the clock, or this is not the code the table was made for
        if ((q.old[modrm] & 0xC7) != 5 || target < g_base + kMain || target >= g_base + kMainEnd) {
            log("clock: game+%x does not read the clock: nothing changed", rva);
            return false;
        }
        uint8_t* s = room;
        q.at = s;
        A next = g_base + rva + len;
        while (el < kEl && kElapsedSites[el][0] < rva) el++;
        if (el < kEl && kElapsedSites[el][0] == rva) {
            uint8_t* const tail = tails;
            if (cfg.lab && g_tailN < 160) g_tailAt[g_tailN++] = {rva, tail};
            tails = makeElapsed(tail, kElapsedSites[el], next);
            next = reinterpret_cast<A>(tail);
        }
        room = makeSwitch(s, q.old, len, modrm, (f >> 8) & 1, target, next);
        const int32_t rel = static_cast<int32_t>(reinterpret_cast<A>(s) - (g_base + rva + 5));
        std::memset(q.now, 0xCC, sizeof q.now);
        q.now[0] = 0xE9;
        std::memcpy(q.now + 1, &rel, 4);
        n++;
    }
    g_patch = std::move(list), g_patchN = n;
    return true;
}
bool guardPatches(bool back) {
    // no thread may stand inside one of the places: they are sorted, so the check is a search
    struct S {
        static bool inside(A rip) {
            if (rip < g_base) return false;
            const uint32_t r = static_cast<uint32_t>(rip - g_base);
            if (r > kElapsed && r < kElapsed + sizeof kElapsedNow) return true;
            int lo = 0, hi = g_patchN;
            while (lo < hi) {
                const int m = (lo + hi) / 2;
                if (g_patch[m].rva + g_patch[m].len <= r) lo = m + 1;
                else hi = m;
            }
            return lo < g_patchN && r > g_patch[lo].rva && r < static_cast<uint32_t>(g_patch[lo].rva + g_patch[lo].len);
        }
    };
    return hook::frozenIf(writePatches, back ? reinterpret_cast<void*>(1) : nullptr, S::inside);
}


void loadSystems() {
    static int which = 0;
    Set* n = &g_sets[which ^= 1];
    *n = Set{};
    int count = 0;
    static uint32_t without[256];  // tests: ctx.txt "x RVA": this one stays on the world's clock
    int out = 0;
    if (cfg.lab) {
        FILE* f = nullptr;
        _wfopen_s(&f, (dir() + L"SpeedForce\\ctx.txt").c_str(), L"r");
        if (f) {
            char line[200];
            unsigned v = 0;
            while (out < 256 && fgets(line, sizeof line, f))
                if (line[0] == 'x' && sscanf_s(line + 1, "%x", &v) == 1) without[out++] = v;
            fclose(f);
        }
    }
    for (uint32_t v : kSystems)
        if (v && std::find(without, without + out, v) == without + out) n->add(v), count++;
    if (cfg.lab) {
        FILE* f = nullptr;
        _wfopen_s(&f, (dir() + L"SpeedForce\\ctx.txt").c_str(), L"r");
        if (f) {
            char line[200];
            while (fgets(line, sizeof line, f)) {
                unsigned v = 0;
                if (line[0] == 's' && sscanf_s(line + 1, "%x", &v) == 1 && !n->has(v)) n->add(v), count++;
            }
            fclose(f);
        }
    }
    g_systems = n;
    log("clock: %d systems on his clock", count);
}
void loadTable() {
    g_ctx.assign(kCtx, kCtx + kCtxFixed);
    if (cfg.lab) {
        g_ctx.push_back(Ctx{0x4FBAB00, 6, "\x41\x57\x41\x56\x41\x54", kTree, 0, 0, 0, -1, -1, -1});
        g_ctx.push_back(Ctx{0x4792050, 5, "\x41\x56\x56\x57\x53", kTree, 0, 0, 0, -1, -1, -1});
    }
    g_ctxBytes.clear();
    if (cfg.lab) {
        // f PLACE LEN BYTES KIND ARG OFF OFF2 DTXMM DTARG DTOFF
        FILE* f = nullptr;
        _wfopen_s(&f, (dir() + L"SpeedForce\\ctx.txt").c_str(), L"r");
        if (f) {
            char line[200];
            std::vector<Ctx> more;
            while (fgets(line, sizeof line, f)) {
                unsigned rva;
                int len, kind, arg, off, off2, dx, da, doff;
                char hex[64];
                if (line[0] != 'f' || sscanf_s(line + 1, "%x %d %63s %d %d %d %d %d %d %d", &rva, &len, hex, 64, &kind, &arg, &off, &off2, &dx, &da, &doff) != 10) continue;
                std::string b;
                for (int i = 0; i < len; i++) {
                    unsigned x = 0;
                    sscanf_s(hex + i * 2, "%2x", &x);
                    b += static_cast<char>(x);
                }
                g_ctxBytes.push_back(b);
                more.push_back(Ctx{rva, static_cast<uint8_t>(len), nullptr, static_cast<Kind>(kind), static_cast<uint8_t>(arg), static_cast<int16_t>(off), static_cast<int16_t>(off2), static_cast<int8_t>(dx), static_cast<int8_t>(da), static_cast<int16_t>(doff)});
            }
            fclose(f);
            for (size_t i = 0; i < more.size(); i++) more[i].bytes = g_ctxBytes[i].data(), g_ctx.push_back(more[i]);
        }
    }
    kCtxN = static_cast<int>(g_ctx.size());
}
// the common body, copied to memory that stays, with its unwind data (the game walks its stacks)
A bodyCopy() {
    static A at = 0;
    if (at) return at;
    DWORD64 image = 0;
    auto* rf = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(&sfCtxBody), &image, nullptr);
    if (!rf) return 0;
    const size_t code = rf->EndAddress - rf->BeginAddress;
    const auto* ui = reinterpret_cast<const uint8_t*>(image + rf->UnwindData);
    const size_t info = 4 + ((ui[2] + 1) & ~1) * 2;
    uint8_t* room = hook::page(code + info + sizeof(RUNTIME_FUNCTION) + 64);
    if (!room) return 0;
    const A base = (reinterpret_cast<A>(room) + 15) & ~A(15);
    std::memcpy(reinterpret_cast<void*>(base), reinterpret_cast<const void*>(image + rf->BeginAddress), code);
    const A u = (base + code + 7) & ~A(7), t = (u + info + 7) & ~A(7);
    std::memcpy(reinterpret_cast<void*>(u), ui, info);
    auto* nf = reinterpret_cast<RUNTIME_FUNCTION*>(t);
    nf->BeginAddress = 0, nf->EndAddress = static_cast<DWORD>(code), nf->UnwindData = static_cast<DWORD>(u - base);
    RtlAddFunctionTable(nf, 1, base);
    return at = base;
}
uint8_t* thunkFor(Entry* e) {  // mov rax, entry; jmp [rip] the common body
    uint8_t* s = hook::page(24);
    if (!s) return nullptr;
    const A body = bodyCopy();
    if (!body) return nullptr;
    e->enter = reinterpret_cast<void*>(&sfCtxEnter), e->leave = reinterpret_cast<void*>(&sfCtxLeave);
    s[0] = 0x48, s[1] = 0xB8;
    std::memcpy(s + 2, &e, 8);
    s[10] = 0xFF, s[11] = 0x25, std::memset(s + 12, 0, 4);
    std::memcpy(s + 16, &body, 8);
    return s;
}
// The place of a call (Ctx with bytes that end in "call [rbx + 50h]") where the launcher has put a function of its own first:
// Larp More Better 0.9.1 turns "and rcx, -16; call [rbx + 50h]" into "nop; nop; call STUB", and its stub ends in "jmp [rbx + 50h]".
// The detour then takes the place of that last jump: the launcher's function runs as it did, the job itself on our clock.
// Gives where that jump is, 0 when the place looks different.
uint32_t stubJump(const Ctx& c) {
    uint8_t has[14];
    if (c.len != 14 || !peek(g_base + c.rva, has, 14) || std::memcmp(has, c.bytes, 7) || has[7] != 0x90 || has[8] != 0x90 || has[9] != 0xE8) return 0;
    int32_t rel;
    std::memcpy(&rel, has + 10, 4);
    const int64_t stub = static_cast<int64_t>(c.rva) + 14 + rel;
    uint8_t code[0x200];
    if (stub < 0x1000 || stub > 0x7FFFFFFF || !peek(g_base + stub, code, sizeof code)) return 0;
    if (std::memcmp(code, c.bytes + 7, 4)) return 0;  // it does what stood there: and rcx, -16
    for (size_t i = 4; i + 6 <= sizeof code; i++)
        if (!std::memcmp(code + i, "\x9D\xFF\x63\x50\xCC\xCC", 6)) return static_cast<uint32_t>(stub + i + 1);  // popfq; jmp [rbx + 50h]; padding
    return 0;
}
bool install() {
    if (!hook::ready()) return false;
    if (g_slot == TLS_OUT_OF_INDEXES) {
        g_slot = TlsAlloc();
        if (g_slot == TLS_OUT_OF_INDEXES) {
            log("clock: no thread slot");
            return false;
        }
        if (g_slot < 64) g_teb = 0x1480 + g_slot * 8;
        else g_more = static_cast<int>(g_slot - 64) * 8;
    }
    if (!g_clockP) {
        uint8_t* room = hook::page(sizeof(Clock) + 64);
        if (!room) return false;
        g_clockP = reinterpret_cast<Clock*>((reinterpret_cast<A>(room) + 63) & ~A(63));
    }
    if (!preparePatches()) return false;
    loadTable();
    loadSystems();
    {
        auto* room = hook::page(sizeof(Entry) * (kCtxN + 1));
        if (!room) return false;
        g_entries = reinterpret_cast<Entry*>((reinterpret_cast<A>(room) + 63) & ~A(63));
        g_defs.resize(kCtxN);
        for (int i = 0; i < kCtxN; i++) {
            const Ctx& c = g_ctx[i];
            Entry& e = *new (&g_entries[i]) Entry;
            e.kind = c.kind, e.arg = c.arg & 0x7F, e.own = (c.arg & 0x80) != 0, e.off = c.off, e.off2 = c.off2, e.dtXmm = c.dtXmm, e.dtArg = c.dtArg, e.dtOff = c.dtOff, e.index = i;
            uint8_t* th = thunkFor(&e);
            if (!th) return false;
            const bool call = c.kind == kReset && c.arg == 1;
            if (const uint32_t at = call ? stubJump(c) : 0) {
                log("clock: the launcher has its own function at game+%x, our place is behind it (game+%x)", c.rva, at);
                g_defs[i] = hook::Def{at, 5, "\xFF\x63\x50\xCC\xCC", th, &e.orig, 0, 3};
            } else g_defs[i] = hook::Def{c.rva, c.len, c.bytes, th, &e.orig, static_cast<uint8_t>(call ? 3 : 0)};
        }
    }
    g_ahead = 0, g_apart = false;
    g_clock = *reinterpret_cast<const Clock*>(g_base + kMain);
    for (int i = 0; i < kCtxN; i += 60)
        if (!hook::install(&g_defs[i], std::min(60, kCtxN - i))) return false;
    return guardPatches(false);
}
}  // namespace

void set(float f) {
    f = clampf(f, 1.f, 100.f);
    if (f <= 1.001f && g_want > 1.001f) {
        if (g_ahead > 250 && g_state > 0) g_apart = true;
        else g_catchUp = true;
    } else if (f > 1.001f) g_apart = false;
    g_want = f;
}
// from any thread: back to one clock with the next frame, when our tick no longer runs
void letGo() {
    if (g_k.load() > 1.f) g_k = 1.0001f, g_apart = true;
}
bool apart() { return g_apart.load(); }
void merge() {
    if (!g_apart.exchange(false)) return;
    g_catchUp = true;
}
void join() {
    if (g_state <= 0 || g_ahead < 1) return;
    const double was = g_ahead;
    set(1.f);
    g_apart = false, g_k = 1.f, g_catchUp = true;
    int i = 0;
    for (; i < 10 && g_ahead >= 1; i++) WAIT(0);
    WAIT(0);  // everybody has had a frame with the one clock before anything new comes
    log("clock: one clock again before the figure changes, %.1f s were between them (%d frames, %.0f ms left)", was / 1000, i, g_ahead);
}
float factor() { return g_want; }
uint32_t systemNow() { return t_sys; }
// tests: the place in the game a switch stands for (0: RIP is not in one); the switch has one word on the stack
uintptr_t siteOf(uintptr_t rip) {
    if (!g_patch || g_state <= 0 || !g_patchN) return 0;
    const auto* r = reinterpret_cast<const uint8_t*>(rip);
    if (r <= g_patch[0].at || r > g_patch[g_patchN - 1].at + 80) return 0;
    int lo = 0, hi = g_patchN;  // the last one that starts before RIP
    while (lo < hi) {
        const int m = (lo + hi) / 2;
        if (g_patch[m].at < r) lo = m + 1;
        else hi = m;
    }
    return g_base + g_patch[lo - 1].rva + g_patch[lo - 1].len;
}
bool available() { return g_state > 0; }
namespace { bool g_labSet = false; }
bool testing() { return g_labSet; }
bool possible() { return g_state >= 0 && getGameVersion() == 1794606036u; }
void prepare() {
    if (g_state != 0 || !possible()) return;
    if (!g_base) g_base = reinterpret_cast<A>(getGameBase());
    const double t0 = now();
    g_state = install() ? 1 : -1;
    log("clock: the player's own clock %s (%d places, %d functions, %.0f ms)", g_state > 0 ? "is in" : "is not possible here", g_patchN, kCtxN, (now() - t0) * 1000);
    if (g_state < 0) takeOut(), g_state = -1;
}

void tick(const Ped& p, double t) {
    static double lastLog = 0;
    if (!g_base) g_base = reinterpret_cast<A>(getGameBase());
    const bool need = g_want > 1.001f || g_apart.load();
    if (need) prepare();
    if (g_state <= 0) return;
    A ped = p.valid() ? warp::pedPointer(p) : 0, inst = 0;
    uint32_t id = 0;
    if (ped && (!peek(ped + 0x38, &inst, 8) || !peek(ped + 0x9C, &id, 4))) inst = 0, ped = 0;
    if (cfg.lab) {  // his body changes: which, and whose it is
        static A was = 0;
        if (inst != was) {
            was = inst;
            A own = 0, col = 0, vped = 0, vin = 0;
            const Vehicle v = PED::GET_VEHICLE_PED_IS_USING(p, FALSE);
            if (v.valid()) vped = warp::entityPointer(reinterpret_cast<const Ped&>(v)), peek(vped + 0x38, &vin, 8);
            if (inst) peek((inst & ~A(15)) + 0x48, &own, 8), peek((inst & ~A(15)) + 0x20, &col, 8);
            log("clock: his body is %llx (of %llx, collider %llx), he %llx; his car %llx, its body %llx", inst, own, col, ped, vped, vin);
        }
    }
    A car = 0;
    if (need && (g_mask & 16) && ped && PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) {
        const Vehicle v = PED::GET_VEHICLE_PED_IS_USING(p, FALSE);
        if (v.valid()) car = warp::entityPointer(reinterpret_cast<const Ped&>(v));
    }
    g_ped = ped, g_inst = inst, g_id = id, g_car = car;
    if (!need) g_k = 1.f;
    else if (g_k.load() <= 1.f) g_k = 1.0001f;  // frame() finds the true value
    if (cfg.lab && need && t - lastLog > (g_apart.load() ? 5.0 : 1.0)) {
        lastLog = t;
        std::string s;
        for (int i = 0; i < kCtxN; i++) {
            const int m = g_entries[i].mine.exchange(0), c = g_entries[i].calls.exchange(0);
            if (g_ctx[i].kind < kReset && m && s.size() < 500) {
                char b[48];
                sprintf_s(b, " %x:%d/%d", g_ctx[i].rva, m, c);
                s += b;
            }
        }
        log("clock: x%.2f, his body %d steps, his clock %.0f ms ahead, his step %.4f; functions%s", g_want, g_bodySteps.exchange(0), g_ahead, g_clock.step, s.c_str());
    }
}

// ---- tests. clock FACTOR [parts]; clockprobe SECONDS: SpeedForce\probe.txt lists functions (rva len hex), how is he told there?
// test ("stamps sight"): the game's record of what the nearest policemen know of him (what CAN_PED_IN_COMBAT_SEE_TARGET asks)
bool sightOf(A cop, A him, A* rec, A* entry) {
    __try {
        const A list = reinterpret_cast<A (*)(uint32_t)>(g_base + 0x5311F50)(*reinterpret_cast<const uint32_t*>(cop + 0x9C));
        if (!list) return false;
        const A e = reinterpret_cast<A (*)(A, A)>(g_base + 0x51D0260)(list, him);
        if (!e) return false;
        *entry = *reinterpret_cast<const A*>(e);
        *rec = *entry ? reinterpret_cast<A (*)(uint32_t)>(g_base + 0x4ED0B20)(*reinterpret_cast<const uint32_t*>(*entry + 0xC)) : 0;
        return *rec != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
std::string words(A at, int n, uint32_t w) {
    std::string s;
    for (int k = 0; k < n; k += 4) {
        uint32_t v = 0;
        if (!peek(at + k, &v, 4)) break;
        char c[40];
        if (v > 20000 && std::abs(static_cast<int>(v - w)) < 150000) sprintf_s(c, " %x=T%+d", k, static_cast<int>(v - w));
        else if (v) sprintf_s(c, " %x=%x", k, v);
        else continue;
        s += c;
    }
    return s;
}
void sights(int most) {
    const Ped p = me();
    const A him = g_ped.load() ? g_ped.load() : warp::pedPointer(p);
    std::vector<Entity> all;
    collide::nearby(false, all);
    const uint32_t w = reinterpret_cast<const Clock*>(g_base + kMain)->ms;
    int n = 0, seen = 0, none = 0;
    for (const Entity& e : all) {
        if (!ENTITY::DOES_ENTITY_EXIST(e) || ENTITY::IS_ENTITY_DEAD(e) || !PED::IS_PED_IN_COMBAT(e, p)) continue;
        A rec = 0, entry = 0;
        const bool ok = sightOf(warp::pedPointer(reinterpret_cast<const Ped&>(e)), him, &rec, &entry), see = PED::CAN_PED_IN_COMBAT_SEE_TARGET(e, p);
        n++, seen += see, none += !ok;
        if (!ok || n > most) continue;
        log("sicht %d: see %d, record %llx:%s", n, see, rec, words(rec, 0x230, w).c_str());
        log("sicht %d: entry %llx:%s", n, entry, words(entry, 0x60, w).c_str());
    }
    log("sicht: %d fight him, %d see him, %d without a record; his clock %.0f ms ahead", n, seen, none, g_ahead);
}
void dumpList(int n);
namespace {
// test: "stamps [DEPTH]": the times on his clock (ahead of the world's now) that are noted in his own object and what it
// points to; "stamps fix I J": those numbered I to J-1 are put back onto the world's clock
struct Stamp { A at; uint32_t v; int depth; A top; uint32_t off; };
std::vector<Stamp> g_stamps;
int g_past = 0;
void stampScan(A obj, size_t len, int depth, int most, A top, std::set<A>& seen) {
    if (obj < 0x10000 || (obj & 7) || !seen.insert(obj).second || seen.size() > 6000) return;
    std::vector<uint8_t> m(len);
    size_t got = 0;
    while (got < len && peek(obj + got, m.data() + got, std::min<size_t>(0x100, len - got))) got += 0x100;
    got = std::min(got, len);
    const uint32_t w = reinterpret_cast<const Clock*>(g_base + kMain)->ms, h = g_clock.ms;
    for (size_t o = 0; o + 4 <= got; o += 4) {
        const uint32_t v = *reinterpret_cast<const uint32_t*>(&m[o]);
        if (v > w - 60000 && v <= w + 200) g_past++;
        if (v > w + (h - w) / 8 && v < h + 30000) g_stamps.push_back({obj + o, v, depth, top, static_cast<uint32_t>(o)});
    }
    if (depth >= most) return;
    for (size_t o = 0; o + 8 <= got; o += 8) {
        const A q = *reinterpret_cast<const A*>(&m[o]);
        if (q > 0x100000000 && q < 0x7F0000000000) stampScan(q, 0x800, depth + 1, most, depth ? top : o, seen);
    }
}
bool poke32(A at, uint32_t v) {
    __try { return *reinterpret_cast<uint32_t*>(at) = v, true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void stamps(const char* line) {
    int i = 0, j = 0, most = 1;
    if (sscanf_s(line, "%*s fix %d %d", &i, &j) == 2) {
        int n = 0;
        for (int k = std::max(i, 0); k < j && k < static_cast<int>(g_stamps.size()); k++) {
            uint32_t v = 0;
            if (!peek(g_stamps[k].at, &v, 4) || v != g_stamps[k].v) continue;
            v -= static_cast<uint32_t>(g_ahead);
            n += poke32(g_stamps[k].at, v);
        }
        return log("stamps: %d of %d to %d put back by %.0f ms", n, i, j, g_ahead);
    }
    A ped = g_ped.load();
    if (strstr(line, "cop")) {  // the nearest armed one who fights him
        const Ped me_ = me();
        std::vector<Entity> all;
        collide::nearby(false, all);
        float best = 60;
        const Vector3 c = ENTITY::GET_ENTITY_COORDS(me_, FALSE);
        ped = 0;
        for (const Entity& e : all) {
            if (!ENTITY::DOES_ENTITY_EXIST(e) || ENTITY::IS_ENTITY_DEAD(e) || !PED::IS_PED_IN_COMBAT(e, me_)) continue;
            const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            const float d = std::hypot(q.x - c.x, q.y - c.y);
            if (d < best) best = d, ped = warp::pedPointer(reinterpret_cast<const Ped&>(e));
        }
        most = 2;
    }
    sscanf_s(line, "%*s %d", &most);
    if (!ped || g_ahead < 2000) return log("stamps: no ped or no two clocks (%.0f ms)", g_ahead);
    g_stamps.clear(), g_past = 0;
    std::set<A> seen;
    stampScan(ped, 0x2800, 0, most, 0, seen);
    const uint32_t w = reinterpret_cast<const Clock*>(g_base + kMain)->ms, h = g_clock.ms;
    log("stamps: he %llx, the world's now %u, his %u; %zu objects, %zu times on his clock, %d on the world's", ped, w, h, seen.size(), g_stamps.size(), g_past);
    for (size_t k = 0; k < g_stamps.size() && k < 400; k++)
        log("stamps %zu: depth %d, [he+%llx]+%x: %+d ms from his now", k, g_stamps[k].depth, g_stamps[k].depth ? g_stamps[k].top : 0, g_stamps[k].off, static_cast<int>(g_stamps[k].v - h));
}
}  // namespace
void lab(const char* line) {
    if (int n = 0; sscanf_s(line, "stamps list %d", &n) == 1) return dumpList(n);
    if (!strncmp(line, "stamps sight", 12)) return sights(3);
    if (!strncmp(line, "stamps", 6)) return stamps(line);
    float a = 0;
    int m = -1;
    if (sscanf_s(line, "%*s %f %d", &a, &m) >= 1) {
        if (a < -1) {  // clock -2: the guarded differences: what the game's function answers now, and every tail as bytes
            if (g_state <= 0 || !g_elapsed) return log("clock: no guards in");
            const auto ago = reinterpret_cast<uint32_t (*)(uint32_t, uint32_t)>(g_base + kElapsed);
            log("clock: ago(500 before) = %u, ago(0) = %u, ago(500 after) = %u, ago(20 s after) = %u; %d guarded places", ago(1000, 1500), ago(7, 7), ago(1500, 1000), ago(21000, 1000), g_tailN);
            FILE* f = nullptr;
            _wfopen_s(&f, (dir() + L"SpeedForce\\tails.txt").c_str(), L"w");
            if (!f) return;
            for (int i = 0; i < g_tailN; i++) {
                fprintf(f, "%x %llx %llx ", g_tailAt[i].rva, static_cast<unsigned long long>(g_base), static_cast<unsigned long long>(reinterpret_cast<A>(g_tailAt[i].at)));
                for (int k = 0; k < 72; k++) fprintf(f, "%02x", g_tailAt[i].at[k]);
                fputc('\n', f);
            }
            fclose(f);
            return;
        }
        if (a < 0) {  // clock -1: only read the list of systems again
            if (g_state > 0) loadSystems();
            return;
        }
        g_labSet = a > 0;
        if (a == 0) {  // everything out again, the plugin stays
            set(1.f);
            takeOut();
            log("clock: everything is out again");
            return;
        }
        if (m >= 0) g_mask = m;
        if (g_state > 0) loadSystems();
        set(a);
        log("clock: x%.2f, parts %x", g_want, g_mask);
    }
}
namespace {
std::vector<hook::Def> g_pDefs;
Entry* g_pEntries = nullptr;
std::vector<std::string> g_pBytes;
double g_pUntil = 0;
}  // namespace
void probeStart(const char* line) {
    float secs = 1.f;
    sscanf_s(line, "%*s %f", &secs);
    if (g_pUntil > 0 || !hook::ready()) return log("probe: not now");
    if (!g_base) g_base = reinterpret_cast<A>(getGameBase());
    const A ped = warp::pedPointer(me());
    uint32_t id = 0;
    if (!ped || !peek(ped + 0x9C, &id, 4)) return;
    if (g_state <= 0) g_ped = ped, g_id = id;
    FILE* f = nullptr;
    _wfopen_s(&f, (dir() + L"SpeedForce\\probe.txt").c_str(), L"r");
    if (!f) return log("probe: no list");
    g_pDefs.clear(), g_pBytes.clear();
    unsigned rva;
    int len;
    char hex[64];
    std::vector<std::pair<unsigned, int>> v;
    while (fscanf_s(f, "%x %d %63s", &rva, &len, hex, 64) == 3 && v.size() < 60) {
        std::string b;
        for (int i = 0; i < len; i++) {
            unsigned x = 0;
            sscanf_s(hex + i * 2, "%2x", &x);
            b += static_cast<char>(x);
        }
        g_pBytes.push_back(b), v.push_back({rva, len});
    }
    fclose(f);
    const int n = static_cast<int>(v.size());
    static Entry* room = nullptr;
    if (!room) room = reinterpret_cast<Entry*>((reinterpret_cast<A>(hook::page(sizeof(Entry) * 62)) + 63) & ~A(63));
    g_pEntries = room;
    for (int i = 0; i < n; i++) new (&g_pEntries[i]) Entry;
    g_probe = std::make_unique<Probe[]>(n);
    for (int i = 0; i < n; i++) {
        g_pEntries[i].kind = kProbe, g_pEntries[i].index = i;
        g_pDefs.push_back(hook::Def{v[i].first, static_cast<uint8_t>(v[i].second), g_pBytes[i].data(), thunkFor(&g_pEntries[i]), &g_pEntries[i].orig});
    }
    const bool ok = n > 0 && hook::install(g_pDefs.data(), n);
    log("probe: %d functions, %s", n, ok ? "in" : "refused");
    if (ok) g_pUntil = now() + clampf(secs, 0.1f, 20.f);
}
bool probing() { return g_pUntil > 0; }
void spyStart(const char* line) {
    static hook::Def def[1];
    static std::string bytes;
    static Entry* e = nullptr;
    unsigned rva = 0;
    int len = 0, his = -1;
    char hex[64] = "";
    if (def[0].on) hook::remove(def, 1);
    for (SpySeen& s : g_spySeen) s.key = 0, s.n = 0;
    g_spyMax = 3;
    if (sscanf_s(line, "%*s %x %d %63s %d %d", &rva, &len, hex, 64, &g_spyMax, &his) < 3 || !hook::ready()) return log("spy: off");
    bytes.clear();
    for (int i = 0; i < len; i++) {
        unsigned x = 0;
        sscanf_s(hex + i * 2, "%2x", &x);
        bytes += static_cast<char>(x);
    }
    if (!e) e = reinterpret_cast<Entry*>((reinterpret_cast<A>(hook::page(sizeof(Entry) + 64)) + 63) & ~A(63));
    new (e) Entry;
    e->kind = kSpy, e->index = static_cast<int>(rva);
    def[0] = hook::Def{rva, static_cast<uint8_t>(len), bytes.data(), thunkFor(e), &e->orig};
    std::fill(g_spyTrees, g_spyTrees + 8, A(1));
    warp::hisTrees(g_spyTrees);
    g_spyHis = his;
    log("spy: %x %s", rva, hook::install(def, 1) ? "watched" : "refused");
}
void probeTick(double t) {
    if (g_pUntil <= 0 || t < g_pUntil) return;
    hook::remove(g_pDefs.data(), static_cast<int>(g_pDefs.size()));
    g_pUntil = 0;
    FILE* f = nullptr;
    _wfopen_s(&f, (dir() + L"SpeedForce\\probe_out.txt").c_str(), L"w");
    if (!f) return;
    for (size_t i = 0; i < g_pDefs.size(); i++) {
        const Probe& p = g_probe[i];
        fprintf(f, "%x calls=%d", g_pDefs[i].rva, g_pEntries[i].calls.load());
        for (int a = 0; a < 4; a++) {
            if (p.direct[a]) fprintf(f, " ped@%d:%d", a, p.direct[a].load());
            if (p.id[a]) fprintf(f, " id@%d:%d", a, p.id[a].load());
            for (int o = 0; o < 64; o++)
                if (p.part[a][o]) fprintf(f, " [%d+%x]ped:%d", a, o * 8, p.part[a][o].load());
            for (int o = 0; o < 128; o++)
                if (p.partId[a][o]) fprintf(f, " [%d+%x]id:%d", a, o * 4, p.partId[a][o].load());
            if (p.dt[a]) fprintf(f, " dt@x%d:%d", a, p.dt[a].load());
            for (int o = 0; o < 128; o++)
                if (p.dtMem[a][o]) fprintf(f, " dt@[%d+%x]:%d", a, o * 4, p.dtMem[a][o].load());
        }
        for (int i = 0; i < 16; i++)
            for (int j = 0; j < 256; j++)
                if (p.two[i][j] > 1) fprintf(f, " [[%x]+%x]ped:%d", i * 8, j * 8, p.two[i][j].load());
        for (int i = 0; i < 8; i++)
            if (p.dtStack[i]) fprintf(f, " dt@s%d:%d", i, p.dtStack[i].load());
        fprintf(f, "\n");
    }
    fclose(f);
    log("probe: done, written to probe_out.txt");
}
void argWatch(bool on) {
    if (on) {
        for (auto& a : g_argSeen) a.key = 0, a.n = 0;
        g_argWatch = true;
        return;
    }
    g_argWatch = false;
    FILE* f = nullptr;
    _wfopen_s(&f, (dir() + L"SpeedForce\\args.txt").c_str(), L"w");
    if (!f) return;
    for (auto& a : g_argSeen)
        if (a.key) fprintf(f, "%x %s +%x n=%d\n", a.key.load() >> 7, (a.key & 64) ? "ms" : "step", (a.key & 63) * 4, a.n.load());
    fclose(f);
}
void worldStart() {
    if (g_state <= 0) return log("world: needs the clock (clock 1.01 is enough)");
    g_seen = std::make_unique<Seen[]>(kSeen);
    g_treeSeen = std::make_unique<TreeSeen[]>(kTreeSeen);
    g_watch = true;
}
void worldEnd(double secs) {
    g_watch = false;
    if (!g_seen) return;
    if (g_treeSeen) {
        int bin[7] = {}, n = 0;
        const float edge[6] = {0.03f, 0.07f, 0.13f, 0.3f, 0.8f, 1.3f};
        for (int i = 0; i < kTreeSeen; i++) {
            if (!g_treeSeen[i].tree) continue;
            const float r = g_treeSeen[i].sum / static_cast<float>(secs);
            int b = 0;
            while (b < 6 && r > edge[b]) b++;
            bin[b]++, n++;
        }
        log("world: %d motion trees; pace <0.03: %d, 0.03-0.07: %d, 0.07-0.13: %d, 0.13-0.3: %d, 0.3-0.8: %d, 0.8-1.3: %d, more: %d; his %.2f", n, bin[0], bin[1], bin[2], bin[3], bin[4], bin[5], bin[6],
            [&] { float m = -1; for (int i = 0; i < kTreeSeen; i++) if (g_treeSeen[i].tree && warp::isHisTree(g_treeSeen[i].tree)) m = std::max(m, g_treeSeen[i].sum / static_cast<float>(secs)); return m; }());
    }
    if (g_treeSeen)
        for (int i = 0, shown = 0; i < kTreeSeen; i++) {
            const TreeSeen& s = g_treeSeen[i];
            const bool his = s.tree && warp::isHisTree(s.tree);
            if (!s.tree || (!his && shown >= 3)) continue;
            shown += !his;
            char b[300];
            int n = sprintf_s(b, "%s", his ? "his" : "another");
            for (int j = 0; j < 4 && s.sys[j]; j++) n += sprintf_s(b + n, sizeof b - n, "; system %x: %d steps, pace %.2f, %d on his clock", s.sys[j] - 1, s.n[j], s.part[j] / secs, s.his[j]);
            log("world: tree of %s", b);
            std::string c;
            for (int j = 0; j < s.dts; j += 2) { char q[12]; sprintf_s(q, " %.1f", s.dt[j] * 1000), c += q; }
            log("world:   steps ms:%s", c.c_str());
            c.clear();
            for (A v : s.back) if (v) { char q[20]; const A r = v - g_base; if (r < 0x6000000) sprintf_s(q, " %llx", static_cast<unsigned long long>(r)), c += q; }
            log("world:   from:%s", c.c_str());
        }
    struct G { int n = 0; std::vector<std::pair<float, float>> v; };
    std::map<uint32_t, G> by;
    for (int i = 0; i < kSeen; i++) {
        const Seen& s = g_seen[i];
        if (!s.inst || s.n < 5 || s.inst == g_inst) continue;
        const float real = s.path / static_cast<float>(secs) * 3.6f, nom = s.nominal / s.n * 3.6f;
        G& g = by[(s.id & 0x3e0000) >> 17];
        g.n++;
        if (nom > 1.f) g.v.push_back({nom, real});
    }
    for (auto& [type, g] : by) {
        std::sort(g.v.begin(), g.v.end(), [](auto& a, auto& b) { return a.first > b.first; });
        std::string t;
        float a = 0, b = 0;
        for (size_t i = 0; i < g.v.size(); i++) {
            a += g.v[i].first, b += g.v[i].second;
            char c[40];
            if (i < 8) sprintf_s(c, " %.0f>%.1f", g.v[i].first, g.v[i].second), t += c;
        }
        if (!g.v.empty()) log("world: kind %x: %d bodies, %d moving, really %.3f of their own speed; km/h own>real:%s", type, g.n, static_cast<int>(g.v.size()), a > 0 ? b / a : 0.f, t.c_str());
    }
}
// everything out of the game again. The thread slot stays ours: the switches have its place built in
void takeOut() {
    spyStart("spy");
    g_watch = false;
    g_k = 1.f;
    if (g_pUntil > 0) hook::remove(g_pDefs.data(), static_cast<int>(g_pDefs.size())), g_pUntil = 0;
    if (g_state != 0) {
        if (g_ahead > 0 && g_state > 0) {  // the world's clock takes over his: here and now, this is the script's part of a frame, no other begins before we return
            auto* world = reinterpret_cast<Clock*>(g_base + kMain);
            world->ms += static_cast<uint32_t>(g_ahead), world->prevMs = world->ms - world->stepMs;
            log("clock: the world's clock goes %.1f s ahead to his", g_ahead / 1000);
            g_ahead = 0, g_catchUp = false, g_apart = false;
        }
        bool out = true;
        if (g_patch && g_state > 0) {
            out = guardPatches(true);
            for (int i = 0; i < 20 && !out; i++) Sleep(3), out = guardPatches(true);
            if (!out) log("clock: the switches could not be taken out");
        }
        g_keepSlot = !out;
        if (!g_defs.empty()) for (size_t i = 0; i < g_defs.size(); i += 60) hook::remove(&g_defs[i], static_cast<int>(std::min<size_t>(60, g_defs.size() - i)));
        // whoever still comes back to us (a job can take a while) comes back before the plugin goes
        for (int i = 0; i < 60 && g_inside > 0; i++) Sleep(10);
        if (g_inside > 0) {
            // a job of the game that runs for long (or for good): it comes back to a plain RET that stays
            static uint8_t* ret = nullptr;
            if (!ret && (ret = hook::page(16))) *ret = 0xC3;
            if (ret) for (int i = 0; i < kCtxN; i++) g_entries[i].leave = ret;
            log("clock: %d threads are still inside, they find their own way out", g_inside.load());
            g_inside = 0;
        }
        Sleep(700);  // whoever is still inside one of our functions comes out before the plugin goes (the game has threads of low priority that wait long for their turn)
    }
    g_state = 0;
}
void onUnload() {
    takeOut();
    if (g_slot != TLS_OUT_OF_INDEXES && !g_keepSlot) TlsFree(g_slot), g_slot = TLS_OUT_OF_INDEXES;
}
}  // namespace sf::pclock

using namespace sf::pclock;
static std::atomic<int> g_dbg{0};
static float* summedStep(A figure);
// game+1a7a70 goes through whom one person has in his sights. It reads a target before it looks whether that one is still
// there (1a82a1: a null pointer, the crashes of 2026-12-22 17:40 and 19:45); its own test for that (1a7b50, which takes
// bit 10 of +91 away) only comes afterwards, and only every 70 ms of the world's clock: ten times too seldom while people
// come and go in real time. So the same is done here before: an entry whose target is gone loses its bit.
static std::atomic<int> g_gone{0}, g_saved{0}, g_looked{0}, g_active{0};  // saved: it was about to be read just now
static void dropGone(A list) {
    if (list <= 0xFFFF) return;
    const A all = *reinterpret_cast<const A*>(list + 0x20), pool = *reinterpret_cast<const A*>(g_base + 0xABB6918);
    const int n = *reinterpret_cast<const uint16_t*>(list + 0x28);
    if (all <= 0xFFFF || pool <= 0xFFFF) return;
    const uint32_t* state = *reinterpret_cast<const uint32_t* const*>(pool + 0x28);
    const uint32_t need = *reinterpret_cast<const uint32_t*>(pool + 0x30);
    static std::atomic<uint32_t> lastShown{0};
    const uint32_t tick = GetTickCount();
    if (sf::cfg.lab && n > 0 && tick - lastShown.load() > 700) {  // test: on which clock the entries were stamped
        lastShown = tick;
        const uint32_t world = *reinterpret_cast<const uint32_t*>(g_base + kMain);
        std::string t;
        for (int i = 0; i < n && i < 5; i++) {
            const A e = reinterpret_cast<const A*>(all)[i];
            if (e <= 0xFFFF) continue;
            const uint32_t h = *reinterpret_cast<const uint32_t*>(e + 0x20), s = h != 0x1FFFF ? state[h & 0x1FFFF] : 0;
            char c[90];
            sprintf_s(c, "; %x %s, active %d, due in %d ms", h, (s & need) == need && (s & 0x7FE0000) == (h & 0xFFFE0000) ? "there" : "GONE", (*reinterpret_cast<const uint8_t*>(e + 0x91) >> 4) & 1,
                      static_cast<int>(*reinterpret_cast<const uint32_t*>(e + 0x28) - world));
            t += c;
        }
        sf::log("targets: %d in his list, his clock %.0f ms ahead%s", n, g_ahead, t.c_str());
    }
    for (int i = 0; i < n; i++) {
        const A e = reinterpret_cast<const A*>(all)[i];
        if (sf::cfg.lab) g_looked.fetch_add(1, std::memory_order_relaxed);
        if (e <= 0xFFFF || !(*reinterpret_cast<const uint8_t*>(e + 0x91) & 0x10)) continue;
        if (sf::cfg.lab) g_active.fetch_add(1, std::memory_order_relaxed);
        const uint32_t h = *reinterpret_cast<const uint32_t*>(e + 0x20);
        if (h != 0x1FFFF) {
            const uint32_t s = state[h & 0x1FFFF];
            if ((s & need) == need && (s & 0x7FE0000) == (h & 0xFFFE0000)) continue;  // he is there
        }
        *reinterpret_cast<uint8_t*>(e + 0x91) &= 0xEF;
        const uint32_t late = *reinterpret_cast<const uint32_t*>(g_base + kMain) - *reinterpret_cast<const uint32_t*>(e + 0x28);
        if (late && late < 0x7FFFFFFF) g_saved.fetch_add(1, std::memory_order_relaxed);
        g_gone.fetch_add(1, std::memory_order_relaxed);
    }
}
static std::atomic<int> g_dumpLeft{0};
// test ("stamps list N"): how HE stands in other people's lists, N of them
static void dumpHim(A list) {
    if (list <= 0xFFFF) return;
    const A all = *reinterpret_cast<const A*>(list + 0x20);
    const int n = *reinterpret_cast<const uint16_t*>(list + 0x28);
    if (all <= 0xFFFF) return;
    const uint32_t w = reinterpret_cast<const Clock*>(g_base + kMain)->ms;
    const A pool = *reinterpret_cast<const A*>(g_base + 0xABB6918), first = *reinterpret_cast<const A*>(pool), ped = g_ped.load();
    const uint32_t size = *reinterpret_cast<const uint32_t*>(pool + 8);
    for (int i = 0; i < n; i++) {
        const A e = reinterpret_cast<const A*>(all)[i];
        if (e <= 0xFFFF || first + static_cast<A>(*reinterpret_cast<const uint32_t*>(e + 0x20) & 0x1FFFF) * size != ped) continue;
        if (g_dumpLeft.fetch_sub(1) <= 0) return;
        std::string s;
        for (int k = 0; k < 0xB0; k += 4) {
            const uint32_t v = *reinterpret_cast<const uint32_t*>(e + k);
            char c[40];
            if (v > w - 400000 && v < w + 400000) sprintf_s(c, " %x=T%+d", k, static_cast<int>(v - w));
            else sprintf_s(c, " %x=%x", k, v);
            s += c;
        }
        sf::log("list of %llx (%d in it), he is %d:%s", *reinterpret_cast<const A*>(list + 8), n, i, s.c_str());
        return;
    }
}
static uint64_t enter(Entry* e, uint64_t* r) {
    if (sf::cfg.lab) e->calls.fetch_add(1, std::memory_order_relaxed);
    switch (e->kind) {
        case kFrame: return 2;
        case kProbe: probe(*e, r); return 0;
        case kSpy: spy(*e, r); return 0;
        case kBody: bodyStep(r); return 0;
        case kContact: {
            const float k = g_k.load(std::memory_order_relaxed);
            if (k <= 1.f || !(g_mask & 1)) return 0;
            const A* two = reinterpret_cast<const A*>(r[0]);
            if (isHis(two[0] & ~A(15)) || isHis(two[1] & ~A(15))) {
                *reinterpret_cast<float*>(&r[8]) *= k;
                if (sf::cfg.lab) e->mine++;
            }
            return 0;
        }
        case kTree:
            if (g_watch.load(std::memory_order_relaxed)) watchTree(r[0], *reinterpret_cast<const float*>(&r[6]), r);
            return 0;
        case kReset: {
            // a job: his clock if its system is one of those, the world's otherwise, whatever the thread was doing
            void* was = marked();
            void* now = nullptr;
            const Set* set = g_systems.load(std::memory_order_relaxed);
            if (e->off && set && (g_k.load(std::memory_order_relaxed) > 1.f || g_argWatch.load(std::memory_order_relaxed))) {
                const uint32_t sys = systemOf(*e, r);
                const bool his = (g_mask & 4) && g_k.load(std::memory_order_relaxed) > 1.f && set->has(sys);
                if (his) now = &g_clock;
                if ((his && (g_mask & 8)) || g_argWatch.load(std::memory_order_relaxed)) jobData(*e, r, sys, his && (g_mask & 8));
            }
            r[12] = reinterpret_cast<uint64_t>(was), r[13] = 0;
            if (sf::cfg.lab) r[14] = t_sys, t_sys = e->off ? systemOf(*e, r) : g_ctx[e->index].rva;
            else if (now == was) return 0;
            if (now != was) mark(now);
            return 1;
        }
        default: break;
    }
    if (g_ctx[e->index].rva == 0x1A7A70) dropGone(r[0]);
    bool him = isHim(*e, r);
    if (sf::cfg.lab && g_k.load() > 1.f && (g_ctx[e->index].rva == 0x53DAC70 || g_ctx[e->index].rva == 0x631C00)) {  // test: which clock these came with
        static std::atomic<int> n[2][2][2]{};
        static std::atomic<uint32_t> last{0};
        n[g_ctx[e->index].rva == 0x631C00][him][marked() != nullptr]++;
        const uint32_t tick = GetTickCount();
        if (tick - last.load() > 3000) {
            last = tick;
            sf::log("lists: clean-up: his on world's clock %d, on his %d, others' on world's %d, on his %d; distance: his %d/%d, others' %d/%d", n[0][1][0].exchange(0), n[0][1][1].exchange(0), n[0][0][0].exchange(0),
                    n[0][0][1].exchange(0), n[1][1][0].exchange(0), n[1][1][1].exchange(0), n[1][0][0].exchange(0), n[1][0][1].exchange(0));
        }
    }
    if (g_ctx[e->index].rva == kMoveStep) {
        // A body's movement step (a ped's walking, a boat's water and thrust). The step handed in is always the copy that
        // the game made for this at the start of the frame, on the world's clock, whatever clock the thread is on; and the
        // vehicle he sits in is his too (without this his boat pulled with a third of its force in the slow world).
        const float k = g_k.load(std::memory_order_relaxed);
        if (k <= 1.f || !(g_mask & 2)) return 0;
        if (!him && (g_mask & 32)) him = isHisCar(r[0]);
        void* was = marked();
        if (him) *reinterpret_cast<float*>(&r[6]) *= k;
        if (him && sf::cfg.lab) e->mine.fetch_add(1, std::memory_order_relaxed);
        if ((was != nullptr) == him) return 0;
        r[12] = reinterpret_cast<uint64_t>(was), r[13] = 0;
        mark(him ? &g_clock : nullptr);
        return 1;
    }
    if ((g_mask & 256) && (g_ctx[e->index].rva == 0x53DAC70 || g_ctx[e->index].rva == 0x631C00)) return 0;  // tests: as it was before
    if (g_dumpLeft.load(std::memory_order_relaxed) > 0 && !him && g_ctx[e->index].rva == 0x1A7A70) dumpHim(r[0]);
    if (!him && !e->own) return 0;
    if (him && sf::cfg.lab) e->mine.fetch_add(1, std::memory_order_relaxed);
    void* was = marked();
    float k = g_k.load(std::memory_order_relaxed);
    if (him && g_dbg > 0 && e->dtXmm >= 0 && e->dtXmm < 8 && g_dbg.fetch_sub(1) > 0)
{
        const A vt = r[0] > 0xFFFF ? *reinterpret_cast<const A*>(r[0]) : 0;
        const A f = vt > 0xFFFF && vt - g_base < 0x10000000 ? *reinterpret_cast<const A*>(vt + 0x100) - g_base : 0;
        sf::log("dbg %x: x%.0f, %s clock, step in %.5f (world %.5f, his %.5f), virtual 100 = %llx, table %llx", g_ctx[e->index].rva, k, was ? "his" : "the world's",
                *reinterpret_cast<float*>(&r[4 + 2 * e->dtXmm]), reinterpret_cast<Clock*>(g_base + kMain)->step, g_clock.step, f, vt - g_base);
    }
    if (!(g_mask & 2) || k <= 1.f) return 0;
    if (him && g_ctx[e->index].rva == 0x4B660) {
        if (float* f = summedStep(r[e->arg])) {
            r[12] = reinterpret_cast<uint64_t>(was), r[13] = 0;
            *f *= k;  // stays: the later parts of this frame's animation read it again, and the next frame sets it anew
            if (!was && e->dtXmm >= 0) *reinterpret_cast<float*>(&r[4 + 2 * e->dtXmm]) *= k;
            mark(&g_clock);
            return 1;
        }
    }
    if ((was != nullptr) == him) return 0;
    if (!him) k = 1.f / k;  // somebody else, in a system that runs on his clock: back to the world's
    r[12] = reinterpret_cast<uint64_t>(was), r[13] = 0;
    // a step of the world's clock that was handed in becomes his
    if (e->dtXmm >= 8) *reinterpret_cast<float*>(&r[30 + e->dtXmm - 8]) *= k;  // NB: only what is handed on is changed
    else if (e->dtXmm >= 0) *reinterpret_cast<float*>(&r[4 + 2 * e->dtXmm]) *= k;
    if (e->dtArg >= 0) {
        float* f = reinterpret_cast<float*>(r[e->dtArg] + e->dtOff);
        r[13] = reinterpret_cast<uint64_t>(f);
        r[14] = *reinterpret_cast<const uint32_t*>(f);
        *f *= k;
    }
    mark(him ? &g_clock : nullptr);
    return 1;
}
// game+4b660 starts a figure's animation: void start(figure, step, ...). In most frames the step is not the one handed in
// but what a system summed up for the figure in its animation part (+10c), always in the world's time.
// Returns that place, or null: figure+30 = its parts, a list of six numbers says which is the animation part.
static float* summedStep(A figure) {
    __try {
        const A parts = *reinterpret_cast<const A*>(figure + 0x30);
        if (parts <= 0xFFFF) return nullptr;
        const uint8_t* n = reinterpret_cast<const uint8_t*>(parts + 0x18 + 6 * *reinterpret_cast<const uint8_t*>(g_base + 0xABBE8D0));
        for (int i = 0; i < 6; i++)
            if (n[i] != 0x1E) {
                const A part = *reinterpret_cast<const A*>(parts + 0xA0 + 8 * n[i]);
                return part > 0xFFFF ? reinterpret_cast<float*>(part + 0x10C) : nullptr;
            }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return nullptr;
}
// Whatever is read here belongs to the game and may not be what it was taken for: a fault leaves the call as it was.
static std::atomic<int> g_enterFaults{0};
static std::atomic<uint32_t> g_faultAt{0};
static uint64_t guardedEnter(Entry* e, uint64_t* r) {
    __try {
        return enter(e, r);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_enterFaults.fetch_add(1, std::memory_order_relaxed);
        g_faultAt.store(static_cast<uint32_t>(e->index), std::memory_order_relaxed);
        return 0;
    }
}
int sf::pclock::faults(unsigned* where) {
    const int n = g_enterFaults.exchange(0);
    if (n && where) *where = g_ctx[g_faultAt.load()].rva;
    return n;
}
extern "C" uint64_t sfCtxEnter(Entry* e, uint64_t* r) {
    g_inside.fetch_add(1);
    const uint64_t what = guardedEnter(e, r);
    if (!what) g_inside.fetch_sub(1);
    return what;
}
extern "C" void sfCtxLeave(Entry* e, uint64_t* r, uint64_t what) {
    struct Out { ~Out() { g_inside.fetch_sub(1); } } out;
    if (what == 2) return frame();
    if (r[13]) *reinterpret_cast<uint32_t*>(r[13]) = static_cast<uint32_t>(r[14]);  // a step in memory: others read it too
    mark(reinterpret_cast<void*>(r[12]));
    if (e->kind == kReset && sf::cfg.lab) t_sys = static_cast<uint32_t>(r[14]);
}

void sf::pclock::debugCalls(int n) { g_dbg = n; }
void sf::pclock::dumpList(int n) { g_dumpLeft = n; }

void sf::pclock::bodyInfo() {  // test: which clock the step of all bodies comes from
    const float w = reinterpret_cast<const Clock*>(g_base + kMain)->step;
    if (!g_clockP || g_state <= 0) return sf::log("bodystep: his clock is not in yet");
    sf::log("bodystep: %.5f; world %.5f, his %.5f: ratio %.2f", g_lastDt.load(), w, g_clock.step, w > 0 ? g_lastDt.load() / w : 0.f);
}

void sf::pclock::asHim(bool on) {
    static void* was = nullptr;
    if (g_state <= 0) return;
    if (on) was = marked(), mark(g_k.load() > 1.f ? &g_clock : was);
    else mark(was);
}
int sf::pclock::gone(int* saved) {
    const int looked = g_looked.exchange(0), active = g_active.exchange(0);
    if (looked) sf::log("targets: %d entries looked at, %d of them active", looked, active);
    *saved = g_saved.exchange(0);
    return g_gone.exchange(0);
}
double sf::pclock::ahead() { return g_ahead; }
bool sf::pclock::onHisClock() { return g_state > 0 && marked() != nullptr; }
