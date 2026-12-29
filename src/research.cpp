// SpeedForce - research: where the game keeps Flash's move (animation) rate, to get past SET_PED_MOVE_RATE_OVERRIDE's
// 1.15 cap (user: arms and legs must move much faster, 2026-12-20).
//
// The way from a ped handle to the game's ped object and its mover is Kerosene's (MIT, github.com/... Kerosene
// 0.13.0: metaped.cpp guardedResolve, indoor_sprint.inl updateGuarded), for build 1.0.2.1 only and checked by the
// routines' first bytes. Every read and write is guarded; a fault switches research off for the session.
//
// Steps, only while riding the carrier at speed and [research] enabled = 1:
//  1. scan: set the move rate to 0.6 and 1.15 on alternate ticks and keep the float slots of the ped object and the
//     mover that follow it (the native's storage);
//  2. try: write leg_try (3.0) into each slot every tick for 4 s and compare the measured footsteps per second.
#include "common.h"
#include "movement.h"
#include <windows.h>
#include <cstring>

namespace sf::research {
namespace {
using A = uintptr_t;
constexpr uint32_t kBuild = 1794606036u;  // Xbox Series 1.0.2.1 (the player's, ViceHook.log)
constexpr A kResolveRva = 0x0526E340, kMoverRva = 0x04D9F7C0, kPedPoolRva = 0x0ABB6918;
const uint8_t kResolveSig[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8};
const uint8_t kMoverSig[] = {0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D, 0x00, 0x00, 0x06, 0x00};
using ResolveFn = A(__fastcall*)(const void*);
using MoverFn = A(__fastcall*)(uint32_t);

A g_base = 0;
int g_state = 0;  // 0 unchecked, 1 ready, -1 off

bool readable(A p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
    MEMORY_BASIC_INFORMATION mi;
    for (A q = p & ~A(0xFFF); q < p + n; q += 0x1000)
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
            return false;
    return true;
}
bool same(A rva, const uint8_t* sig, size_t n) {
    return readable(g_base + rva, n) && std::memcmp(reinterpret_cast<const void*>(g_base + rva), sig, n) == 0;
}
bool ready() {
    if (g_state) return g_state > 0;
    g_state = -1;
    g_base = reinterpret_cast<A>(getGameBase());
    if (getGameVersion() != kBuild) { log("research: not build 1.0.2.1 (%u), off", getGameVersion()); return false; }
    if (!g_base || !same(kResolveRva, kResolveSig, sizeof kResolveSig) || !same(kMoverRva, kMoverSig, sizeof kMoverSig) ||
        !readable(g_base + kPedPoolRva, 8)) {
        log("research: the game's routines aren't where Kerosene found them, off");
        return false;
    }
    g_state = 1;
    log("research: ready, image %llx", static_cast<unsigned long long>(g_base));
    return true;
}
A guardedResolve(uint64_t a, uint64_t b) {
    alignas(16) uint64_t ref[2] = {a, b};
    __try {
        return reinterpret_cast<ResolveFn>(g_base + kResolveRva)(ref);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_state = -1;
        return 0;
    }
}
A guardedMover(A ped) {
    __try {
        const uint32_t id = *reinterpret_cast<const uint32_t*>(ped + 0x9c);
        if ((id & 0x3e0000) != 0x60000) return 0;
        const A m = reinterpret_cast<MoverFn>(g_base + kMoverRva)(id);
        if (!m || *reinterpret_cast<const A*>(m + 0x14b0) != ped) return 0;
        return m;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_state = -1;
        return 0;
    }
}
uint32_t guardedPoolSize() {
    __try {
        const A pool = *reinterpret_cast<const A*>(g_base + kPedPoolRva);
        return pool ? *reinterpret_cast<const uint32_t*>(pool + 8) : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// The slots: region 0 the ped object, 1 the mover.
constexpr int kMax = 256;
struct Slot { int region; uint32_t off; };
Slot g_slots[kMax];
int g_count = 0;
bool g_first = true;
constexpr int kRegions = 600;
A g_regionBase[kRegions];
uint32_t g_regionLen[kRegions];
int g_regionCount = 0;

bool closeTo(float a, float b) { return a > b - 0.0005f && a < b + 0.0005f; }
// keep the slots holding v (the first time: collect them)
int guardedFilter(float v) {
    __try {
        if (g_first) {
            g_count = 0;
            for (int r = 0; r < g_regionCount; r++)
                for (uint32_t o = 0; o + 4 <= g_regionLen[r]; o += 4) {
                    if ((o & 0xFFF) == 0 && !readable(g_regionBase[r] + o, 4)) { o += 0xFFC; continue; }
                    if (closeTo(*reinterpret_cast<const float*>(g_regionBase[r] + o), v) && g_count < kMax) g_slots[g_count++] = {r, o};
                }
            g_first = false;
        } else {
            int k = 0;
            for (int i = 0; i < g_count; i++)
                if (closeTo(*reinterpret_cast<const float*>(g_regionBase[g_slots[i].region] + g_slots[i].off), v)) g_slots[k++] = g_slots[i];
            g_count = k;
        }
        return g_count;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_state = -1;
        return -1;
    }
}
float guardedRead(const Slot& s) {
    __try {
        return *reinterpret_cast<const float*>(g_regionBase[s.region] + s.off);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_state = -1;
        return -1.f;
    }
}
bool guardedWrite(const Slot& s, float v) {
    __try {
        *reinterpret_cast<float*>(g_regionBase[s.region] + s.off) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_state = -1;
        return false;
    }
}

// the ped object, the mover, and every heap block either points to (one level), 0x2000 bytes of each
int guardedCollect(A ped, A mover) {
    __try {
        g_regionCount = 0;
        g_regionBase[g_regionCount] = ped; g_regionLen[g_regionCount++] = 0x4000;
        if (mover) { g_regionBase[g_regionCount] = mover; g_regionLen[g_regionCount++] = 0x8000; }
        const int roots = g_regionCount;
        for (int r = 0; r < roots; r++)
            for (uint32_t o = 0; o + 8 <= g_regionLen[r] && g_regionCount < kRegions; o += 8) {
                if ((o & 0xFFF) == 0 && !readable(g_regionBase[r] + o, 8)) { o += 0xFF8; continue; }
                const A q = *reinterpret_cast<const A*>(g_regionBase[r] + o);
                if (q < 0x10000000ull || q > 0x7FF000000000ull || (q & 7) || (q >= g_base && q < g_base + 0x0B06D000)) continue;
                bool dup = false;
                for (int k = 0; k < g_regionCount && !dup; k++) dup = g_regionBase[k] == q;
                if (dup || !readable(q, 0x2000)) continue;
                g_regionBase[g_regionCount] = q; g_regionLen[g_regionCount++] = 0x2000;
            }
        return g_regionCount;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_state = -1;
        return -1;
    }
}

int g_phase = 0;      // 0 find objects, 1 scan, 2 try, 3 done
int g_scanTicks = 0;
int g_try = -2;       // -2 a window asking 0.6, -1 the baseline (1.15), else the slot tried
double g_windowT = 0;
float g_stepsSum = 0;
int g_stepsN = 0;
float g_startSum = 0;  // the slot's value at the start of the tick (before our write): does the game reset it?
float g_baseline = 0;
Ped g_ped;
}

void reset() {
    g_phase = 0;
    g_count = 0;
    g_first = true;
    g_try = -2;
}

void tick(const Ped& p, double t, float hs, bool riding) {
    // [research] write = x: write x into the request slot every tick (mover+0x1d1c, found 2026-12-20) and log the speed
    // [research] sprint = x: the gait speed bands (Kerosene indoor_sprint.inl: mover+0x1424 low[4], +0x1438 high[4],
    // m/s for walk, jog, run, sprint): logged, and the sprint band set to x
    if (cfg.researchSprint > 0.f && g_state >= 0 && ready()) {
        const A ped = guardedResolve(p.a, p.b);
        const A mover = ped ? guardedMover(ped) : 0;
        if (mover) {
            g_regionBase[0] = mover;
            g_regionLen[0] = 0x8000;
            float lo[4], hi[4];
            for (int i = 0; i < 4; i++) { lo[i] = guardedRead(Slot{0, 0x1424u + 4u * i}); hi[i] = guardedRead(Slot{0, 0x1438u + 4u * i}); }
            static double next = 0;
            if (t >= next) {
                next = t + 1.0;
                log("research: bands low %.2f %.2f %.2f %.2f high %.2f %.2f %.2f %.2f: %.1f km/h, riding %d, %.1f steps/s", lo[0], lo[1],
                    lo[2], lo[3], hi[0], hi[1], hi[2], hi[3], hs * 3.6f, riding, move::debug().steps);
            }
            if (cfg.researchSprint > 1.f && lo[0] > 0.f && hi[3] > 0.f && hi[3] < 100.f) {
                guardedWrite(Slot{0, 0x1438u + 12u}, cfg.researchSprint);
                guardedWrite(Slot{0, 0x1424u + 12u}, std::min(lo[3], cfg.researchSprint));
            }
        }
        return;
    }
    if (cfg.researchWrite > 0.f && g_state >= 0 && ready()) {
        const A ped = guardedResolve(p.a, p.b);
        const A mover = ped ? guardedMover(ped) : 0;
        if (mover) {
            PED::SET_PED_MOVE_RATE_OVERRIDE(p, std::min(cfg.researchWrite, 1.15f));
            g_regionBase[0] = mover;
            g_regionLen[0] = 0x8000;
            const Slot sl{0, 0x1d1c};
            const float before = guardedRead(sl);
            guardedWrite(sl, cfg.researchWrite);
            static double next = 0;
            if (t >= next) {
                next = t + 1.0;
                log("research: write %.2f (read %.2f before): %.1f km/h, riding %d, %.1f steps/s", cfg.researchWrite, before, hs * 3.6f, riding,
                    move::debug().steps);
            }
        }
        return;
    }
    if (!cfg.research || g_state < 0 || g_phase == 3) return;
    if (!riding) { g_windowT = 0; g_stepsSum = 0; g_stepsN = 0; g_startSum = 0; return; }
    if (!ready()) return;
    if (p != g_ped) { reset(); g_ped = p; }
    const A ped = guardedResolve(p.a, p.b);
    if (!ped) { log("research: no ped object, off"); g_state = -1; return; }
    const A mover = guardedMover(ped);
    uint32_t pedLen = guardedPoolSize();
    if (pedLen < 0x4000) pedLen = 0x4000;
    if (g_phase == 0) {
        const int nr = guardedCollect(ped, mover);
        log("research: ped object %llx (size %x), mover %llx, %d memory blocks", static_cast<unsigned long long>(ped), pedLen,
            static_cast<unsigned long long>(mover), nr);
        if (nr < 0) return;
        g_phase = 1;
        g_scanTicks = 0;
        g_first = true;
    }
    if (g_phase == 1) {
        // hold each value for 25 ticks and scan at the end of the hold: a slot the game smooths toward the rate (the
        // one it plays) is found as well as the request itself
        const int hold = 25;
        const int block = g_scanTicks / hold;
        const float v = (block & 1) ? 1.15f : 0.6f;
        PED::SET_PED_MOVE_RATE_OVERRIDE(p, v);
        if (g_scanTicks % hold == hold - 1) {
            const int n = guardedFilter(v);
            if (n < 0) { log("research: fault while scanning, off"); return; }
            log("research: after holding %.2f: %d slots", v, n);
            if (block >= 5 || n == 0) {
                for (int i = 0; i < n && i < 40; i++)
                    log("research:   block %d +0x%x", g_slots[i].region, g_slots[i].off);
                if (n == 0) { g_phase = 3; return; }
                if (g_count > 12) g_count = 12;
                g_phase = 2;
                g_try = -2;
                g_windowT = 0;
            }
        }
        g_scanTicks++;
        return;
    }
    // phase 2: a baseline window, then each slot written with leg_try for 4 s
    PED::SET_PED_MOVE_RATE_OVERRIDE(p, g_try == -2 ? 0.6f : cfg.animRateMax);
    if (g_try >= 0) {
        g_startSum += guardedRead(g_slots[g_try]);  // after our 1.15 request this tick
        if (!guardedWrite(g_slots[g_try], cfg.legTry)) { log("research: fault while writing, off"); return; }
    }
    const float steps = move::debug().steps;
    if (g_windowT == 0) { g_windowT = t; g_stepsSum = 0; g_stepsN = 0; g_startSum = 0; return; }
    if (t - g_windowT > 1.2) { g_stepsSum += steps; g_stepsN++; }  // after the measuring settles
    if (t - g_windowT >= 4.0 && g_stepsN > 0) {
        const float avg = g_stepsSum / g_stepsN;
        if (g_try == -2) {
            log("research: asking 0.60: %.1f steps/s at %.0f km/h", avg, hs * 3.6f);
        } else if (g_try < 0) {
            g_baseline = avg;
            log("research: baseline %.1f steps/s at %.0f km/h", avg, hs * 3.6f);
        } else {
            log("research: block %d +0x%x (%llx) = %.1f: %.1f steps/s (baseline %.1f); value at tick start %.2f",
                g_slots[g_try].region, g_slots[g_try].off, static_cast<unsigned long long>(g_regionBase[g_slots[g_try].region]), cfg.legTry, avg, g_baseline, g_startSum / std::max(1, g_stepsN));
        }
        if (++g_try >= g_count) { g_phase = 3; log("research: done"); return; }
        g_windowT = 0;
    }
}
}
