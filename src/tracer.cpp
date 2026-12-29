// SpeedForce - the tracer (tests only, [test] enabled = 1): which code of the game reads or writes a place in memory, on
// which threads, and is it at work on the player? A data breakpoint of the processor (all threads), a handler of ours
// that notes the place in the code, the callers and whether the player's object is among the registers or on the stack.
//
//   trace WHAT SECONDS [w] [max]   WHAT: dt | ms (the game clock's step and time), ped+HEX (inside the player's object),
//                                  g+HEX (game image), a hex address; w: writes only; result in SpeedForce\trace.txt
//   trfind                         where the player's position is kept in his object and what it points to
//   trdump HEX N                   N qwords at an address / g+ / ped+
//
// Never in a normal version: without the test interface nothing here runs.
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "common.h"
#include "pclock.h"
#include "movement.h"

namespace sf::tracer {
namespace {
using A = uintptr_t;
constexpr int kSites = 8192, kDepth = 14;
struct Site {
    volatile LONG64 rip;
    volatile LONG n, nPlayer, haveChain;
    volatile LONG tidBits;
    A chain[kDepth];
    uint32_t sys;
    char who[kDepth + 1];  // for each frame (0: the code itself): P the player's object, I his id, C a part of him, - nothing
};
std::vector<A> g_parts;    // things that point back to the player's object (its components), sorted
DWORD g_pedId = 0;
Site* g_sites = nullptr;
volatile LONG g_armed = 0, g_total = 0, g_totalPlayer = 0, g_max = 0, g_ever = 0, g_lost = 0;
A g_ped = 0, g_base = 0;
PVOID g_veh = nullptr;
DWORD g_tids[32] = {};
volatile LONG g_tidN = 0;
double g_until = 0;
A g_addr = 0;
DWORD g_ownTid = 0;
std::string g_what, g_name;
Vector3 g_vel{}, g_at{};  // the player's velocity (from his way since the last tick, at the length the game gives)

int tidIndex(DWORD tid) {
    const LONG n = g_tidN;
    for (int i = 0; i < n && i < 31; i++)
        if (g_tids[i] == tid) return i;
    const LONG k = InterlockedIncrement(&g_tidN) - 1;
    if (k < 31) { g_tids[k] = tid; return k; }
    return 31;
}
bool playerIn(const CONTEXT* c) {
    const A p = g_ped;
    if (!p) return false;
    const DWORD64* r = &c->Rax;
    for (int i = 0; i < 16; i++)
        if (r[i] == p) return true;
    __try {
        const A* s = reinterpret_cast<const A*>(c->Rsp & ~A(7));
        for (int i = 0; i < 400; i++)
            if (s[i] == p) return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}
char whoIs(const CONTEXT& c, bool all) {
    const DWORD64 r[] = {c.Rbx, c.Rbp, c.Rsi, c.Rdi, c.R12, c.R13, c.R14, c.R15, c.Rcx, c.Rdx, c.R8, c.R9, c.Rax};
    char best = '-';
    for (int i = 0; i < (all ? 13 : 8); i++) {
        if (r[i] == g_ped || r[i] == g_ped + 1 || r[i] == g_ped + 2 || r[i] == g_ped + 3) return 'P';
        if (r[i] == g_pedId && g_pedId) best = 'I';
        else if (best == '-' && r[i] > 0x10000 && std::binary_search(g_parts.begin(), g_parts.end(), static_cast<A>(r[i]))) best = 'C';
    }
    return best;
}
void chainOf(const CONTEXT* from, A* out, char* who) {
    std::memset(who, '-', kDepth + 1);
    __try {
        CONTEXT c;
        std::memcpy(&c, from, sizeof c);
        who[0] = whoIs(c, true);
        for (int i = 0; i < kDepth; i++) {
            DWORD64 image = 0;
            PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &image, nullptr);
            if (!f) {
                c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp);
                c.Rsp += 8;
            } else {
                PVOID hd = nullptr;
                DWORD64 ef = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, c.Rip, f, &c, &hd, &ef, nullptr);
            }
            if (!c.Rip) break;
            out[i] = c.Rip;
            who[i + 1] = whoIs(c, false);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
LONG CALLBACK handler(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !g_ever) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT* c = e->ContextRecord;
    if (!(c->Dr6 & 0xF)) return EXCEPTION_CONTINUE_SEARCH;
    c->Dr6 = 0;
    if (!g_armed) {
        c->Dr7 = 0, c->Dr0 = 0;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    const LONG tot = InterlockedIncrement(&g_total);
    if (tot > g_max) {
        InterlockedExchange(&g_armed, 0);
        c->Dr7 = 0, c->Dr0 = 0;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    const bool mine = playerIn(c);
    if (mine) InterlockedIncrement(&g_totalPlayer);
    LONG64 rip = static_cast<LONG64>(c->Rip);
    CONTEXT real;
    const CONTEXT* from = c;
    if (const uintptr_t site = pclock::siteOf(c->Rip)) {  // in one of our switches: it stands for a place in the game
        std::memcpy(&real, c, sizeof real);
        real.Rip = site, real.Rsp += 8;
        rip = static_cast<LONG64>(site), from = &real;
    }
    unsigned h = static_cast<unsigned>((static_cast<uint64_t>(rip) * 0x9E3779B97F4A7C15ull) >> 51) & (kSites - 1);
    for (int i = 0; i < 64; i++, h = (h + 1) & (kSites - 1)) {
        Site& s = g_sites[h];
        LONG64 cur = s.rip;
        if (cur == 0) cur = InterlockedCompareExchange64(&s.rip, rip, 0), cur = cur == 0 ? rip : cur;
        if (cur != rip) continue;
        InterlockedIncrement(&s.n);
        InterlockedOr(&s.tidBits, 1L << tidIndex(GetCurrentThreadId()));
        if (mine) InterlockedIncrement(&s.nPlayer);
        // the callers: of the first hit, and again of the first one at work on the player
        const LONG level = mine ? 2 : 1;
        LONG was = s.haveChain;
        if (was < level && InterlockedCompareExchange(&s.haveChain, level, was) == was) chainOf(from, s.chain, s.who), s.sys = pclock::systemNow();
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    InterlockedIncrement(&g_lost);
    return EXCEPTION_CONTINUE_EXECUTION;
}
// the breakpoint into every thread but this helper's; no memory is asked for while a thread is held
struct ArmArgs { A addr; DWORD64 dr7; int done, failed; };
DWORD WINAPI armAll(void* v) {
    ArmArgs& a = *static_cast<ArmArgs*>(v);
    static DWORD ids[1024];
    int n = 0;
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return 1;
    THREADENTRY32 te{sizeof te};
    const DWORD pid = GetCurrentProcessId(), me = GetCurrentThreadId();
    if (Thread32First(snap, &te)) do {
            if (te.th32OwnerProcessID == pid && te.th32ThreadID != me && n < 1024) ids[n++] = te.th32ThreadID;
        } while (Thread32Next(snap, &te));
    CloseHandle(snap);
    static CONTEXT ctx;
    for (int i = 0; i < n; i++) {
        const HANDLE h = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, ids[i]);
        if (!h) { a.failed++; continue; }
        if (SuspendThread(h) != DWORD(-1)) {
            ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
            bool ok = GetThreadContext(h, &ctx) != 0;
            if (ok) {
                ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
                ctx.Dr0 = a.addr, ctx.Dr6 = 0, ctx.Dr7 = a.dr7;
                ok = SetThreadContext(h, &ctx) != 0;
            }
            ResumeThread(h);
            ok ? a.done++ : a.failed++;
        } else a.failed++;
        CloseHandle(h);
    }
    return 0;
}
void setAll(A addr, bool writes, int len, ArmArgs& a) {
    a = ArmArgs{addr, 0, 0, 0};
    if (addr) {
        const DWORD64 rw = writes ? 1 : 3, ln = len == 8 ? 2 : len == 4 ? 3 : len == 2 ? 1 : 0;
        a.dr7 = 1ull | (rw << 16) | (ln << 18);
    }
    const HANDLE t = CreateThread(nullptr, 0, armAll, &a, 0, nullptr);
    if (t) WaitForSingleObject(t, 5000), CloseHandle(t);
}
bool peek(A at, void* out, size_t n);
// a chain of pointers from the player's object: "[38][20]+d0"
A follow(const char* s) {
    A p = g_ped;
    while (*s == '[') {
        const A o = strtoull(s + 1, nullptr, 16);
        A q = 0;
        if (!p || !peek(p + o, &q, 8) || q < 0x10000) return 0;
        p = q;
        s = strchr(s, ']');
        if (!s) return 0;
        s++;
    }
    return p + (*s == '+' ? strtoull(s + 1, nullptr, 16) : 0);
}
A where(const char* s) {
    if (*s == '[') return follow(s);
    if (!_strnicmp(s, "dt", 3)) return g_base + 0xABBEF4C;
    if (!_strnicmp(s, "ms", 3)) return g_base + 0xABBEF40;
    if (!_strnicmp(s, "ped+", 4)) return g_ped ? g_ped + strtoull(s + 4, nullptr, 16) : 0;
    if (!_strnicmp(s, "g+", 2)) return g_base + strtoull(s + 2, nullptr, 16);
    return strtoull(s, nullptr, 16);
}
bool peek(A at, void* out, size_t n) {
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(at), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void report() {
    ArmArgs a;
    setAll(0, false, 4, a);
    std::vector<const Site*> v;
    for (int i = 0; i < kSites; i++)
        if (g_sites[i].rip) v.push_back(&g_sites[i]);
    std::sort(v.begin(), v.end(), [](const Site* x, const Site* y) { return x->nPlayer != y->nPlayer ? x->nPlayer > y->nPlayer : x->n > y->n; });
    FILE* f = nullptr;
    std::wstring nm = L"trace_";
    for (const char* q = g_name.c_str(); *q; q++) nm += isalnum(static_cast<unsigned char>(*q)) ? wchar_t(*q) : L'_';
    _wfopen_s(&f, (dir() + L"SpeedForce\\" + nm + L".txt").c_str(), L"w");
    if (f) {
        fprintf(f, "# %s at %llx, ped %llx, game %llx, own thread %lu, hits %ld (player %ld), lost %ld\n", g_what.c_str(), (unsigned long long)g_addr,
                (unsigned long long)g_ped, (unsigned long long)g_base, g_ownTid, g_total, g_totalPlayer, g_lost);
        fprintf(f, "# threads:");
        for (int i = 0; i < g_tidN && i < 31; i++) fprintf(f, " %d=%lu", i, g_tids[i]);
        fprintf(f, "\n");
        for (const Site* s : v) {
            fprintf(f, "%llx n=%ld player=%ld threads=%lx who=%.15s sys=%x chain:", (unsigned long long)(s->rip - g_base), s->n, s->nPlayer, (unsigned long)s->tidBits, s->who, s->sys);
            for (int i = 0; i < kDepth && s->chain[i]; i++) {
                const A r = s->chain[i] - g_base;
                fprintf(f, r < 0x10000000 ? " %llx" : " !%llx", (unsigned long long)(r < 0x10000000 ? r : s->chain[i]));
            }
            fprintf(f, "\n");
        }
        fclose(f);
    }
    log("trace: %s done: %ld hits, %ld at work on the player, %d places in the code, %ld threads, written to a file", g_what.c_str(), g_total, g_totalPlayer,
        static_cast<int>(v.size()), g_tidN);
}
}  // namespace

bool busy() { return g_until > 0; }

int chainCtx(const CONTEXT* c, uintptr_t* out, int n) {  // of a held thread, with all its registers
    A v[kDepth] = {};
    char who[kDepth + 1];
    chainOf(c, v, who);
    int k = 0;
    for (; k < n && k < kDepth && v[k]; k++) out[k] = v[k];
    return k;
}
int chainFrom(uintptr_t rip, uintptr_t rsp, uintptr_t* out, int n) {
    alignas(16) static thread_local CONTEXT c;
    std::memset(&c, 0, sizeof c);
    c.Rip = rip, c.Rsp = rsp;
    A v[kDepth] = {};
    char who[kDepth + 1];
    chainOf(&c, v, who);
    int k = 0;
    for (; k < n && k < kDepth && v[k]; k++) out[k] = v[k];
    return k;
}
// dtscan [TICKS]: every place in the game's own data that holds a copy of its step (or the step in ms), found by comparing
// over many ticks; SpeedForce\\dtscan.txt
namespace {
struct Copy { uint32_t off; uint8_t kind; };  // kind 0 the step, 1 the step before, 2 in ms, 3 in ms before, 4 one over it
std::vector<Copy> g_copies;
int g_copyTicks = 0;
float g_copyPrev = 0;
bool copyIs(const Copy& c, float step, float prev) {
    float v = 0;
    __try { v = *reinterpret_cast<const float*>(g_base + c.off); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    switch (c.kind) {
        case 0: return v == step;
        case 1: return v == prev;
        case 2: return std::fabs(v - step * 1000.f) < step * 0.01f;
        case 3: return std::fabs(v - prev * 1000.f) < prev * 0.01f;
        default: return std::fabs(v * step - 1.f) < 1e-5f;
    }
}
int copyRegion(A from, A to, float step, float prev) {
    __try {
        for (A p = from; p + 4 <= to; p += 4) {
            const float v = *reinterpret_cast<const float*>(p);
            if (!(v > 1e-5f && v < 1e5f)) continue;
            const uint32_t off = static_cast<uint32_t>(p - g_base);
            if (v == step) g_copies.push_back({off, 0});
            else if (v == prev) g_copies.push_back({off, 1});
            else if (std::fabs(v - step * 1000.f) < step * 0.01f) g_copies.push_back({off, 2});
            else if (std::fabs(v - prev * 1000.f) < prev * 0.01f) g_copies.push_back({off, 3});
            else if (std::fabs(v * step - 1.f) < 1e-5f) g_copies.push_back({off, 4});
            if (g_copies.size() > 400000) return 1;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 2; }
    return 0;
}
void copyTick() {
    if (g_copyTicks <= 0) return;
    const float step = *reinterpret_cast<const float*>(g_base + 0xABBEF4C);
    if (step == g_copyPrev || step <= 0) return;  // the same twice says nothing
    if (g_copies.empty()) {
        int regions = 0;
        MEMORY_BASIC_INFORMATION mi;
        for (A p = g_base; p < g_base + 0xD000000 && VirtualQuery(reinterpret_cast<void*>(p), &mi, sizeof mi); p = reinterpret_cast<A>(mi.BaseAddress) + mi.RegionSize) {
            if (mi.State != MEM_COMMIT || !(mi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY)) || (mi.Protect & PAGE_GUARD) || mi.AllocationBase == nullptr) continue;
            copyRegion(reinterpret_cast<A>(mi.BaseAddress), reinterpret_cast<A>(mi.BaseAddress) + mi.RegionSize, step, g_copyPrev), regions++;
        }
        log("dtscan: %d regions, %d places to start with", regions, static_cast<int>(g_copies.size()));
        if (g_copies.empty()) { g_copyTicks = 0; return; }
    } else {
        g_copies.erase(std::remove_if(g_copies.begin(), g_copies.end(), [&](const Copy& c) { return !copyIs(c, step, g_copyPrev); }), g_copies.end());
    }
    g_copyPrev = step;
    if (--g_copyTicks > 0 && !g_copies.empty()) return;
    g_copyTicks = 0;
    FILE* f = nullptr;
    _wfopen_s(&f, (dir() + L"SpeedForce\\dtscan.txt").c_str(), L"w");
    if (f) {
        for (const Copy& c : g_copies) fprintf(f, "g+%X %d\n", c.off, c.kind);
        fclose(f);
    }
    log("dtscan: %d places hold a copy of the game's step", static_cast<int>(g_copies.size()));
    g_copies.clear();
}
}  // namespace

// spin K SECONDS g+A g+B ...: tests which copy of the step a movement hangs on: a thread keeps writing K times the game's step
// over every copy that holds the plain step
namespace {
std::atomic<bool> g_spinStop{true};
Worker g_spin;
A g_spinAt[64];
int g_spinN = 0;
void spinRun(float k, double secs) {
    const A step = g_base + 0xABBEF4C;
    const ULONGLONG end = GetTickCount64() + static_cast<ULONGLONG>(secs * 1000);
    long long n = 0;
    while (!g_spinStop && GetTickCount64() < end) {
        __try {
            const float s = *reinterpret_cast<volatile float*>(step);
            for (int i = 0; i < g_spinN; i++) {
                volatile float* q = reinterpret_cast<volatile float*>(g_spinAt[i]);
                if (*q == s && s > 0) *q = s * k, n++;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) { break; }
        YieldProcessor();
    }
    log("spin: done, %lld writes", n);
}
}  // namespace
void spinCommand(const char* line) {
    float k = 10, secs = 5;
    if (sscanf_s(line, "%*s %f %f", &k, &secs) < 2) return;
    g_spinStop = true;
    if (g_spin.joinable()) g_spin.join();
    g_spinN = 0;
    for (const char* s = strstr(line, "g+"); s && g_spinN < 64; s = strstr(s + 2, "g+")) g_spinAt[g_spinN++] = where(s);
    g_spinStop = false;
    log("spin: %d places, x%.1f for %.1f s", g_spinN, k, secs);
    g_spin = std::thread(spinRun, k, static_cast<double>(secs));
}

void command(const char* c, const char* line) {
    g_base = reinterpret_cast<A>(getGameBase());
    g_ped = warp::pedPointer(me());
    char what[64] = "", w[8] = "";
    float secs = 1.f;
    int max = 20000;
    if (!_stricmp(c, "dtscan")) {
        g_copies.clear(), g_copyPrev = 0, g_copyTicks = 40;
        return;
    }
    if (!_stricmp(c, "spin")) return spinCommand(line);
    if (!_stricmp(c, "trace")) {
        if (g_until > 0) return log("trace: still running");
        if (sscanf_s(line, "%*s %63s %f %7s %d", what, 64, &secs, w, 8, &max) < 1) return;
        g_addr = where(what);
        if (!g_addr) return log("trace: no such place");
        if (!g_sites) g_sites = static_cast<Site*>(VirtualAlloc(nullptr, sizeof(Site) * kSites, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!g_sites) return;
        std::memset(g_sites, 0, sizeof(Site) * kSites);
        g_total = g_totalPlayer = g_lost = g_tidN = 0;
        {   // the parts of him: whatever his object points to that points back to it near its start
            g_parts.clear();
            DWORD id = 0;
            g_pedId = peek(g_ped + 0x9C, &id, 4) ? id : 0;
            for (int o = 0; o < 0x3000; o += 8) {
                A q = 0, back[10];
                if (!peek(g_ped + o, &q, 8) || q < 0x10000 || (q & 7) || q > 0x7FFFFFFF0000ull || (q > g_base && q < g_base + 0xB000000)) continue;
                if (!peek(q, back, sizeof back)) continue;
                for (A b : back)
                    if ((b & ~A(15)) == g_ped) { g_parts.push_back(q); break; }
            }
            std::sort(g_parts.begin(), g_parts.end());
            g_parts.erase(std::unique(g_parts.begin(), g_parts.end()), g_parts.end());
            log("trace: his id %x, %d parts", g_pedId, static_cast<int>(g_parts.size()));
        }
        g_max = max > 0 ? max : 20000;
        if (!g_veh) g_veh = AddVectoredExceptionHandler(1, handler);
        g_what = line, g_name = std::string(what) + (w[0] == 'w' ? "_w" : "_r");
        g_ownTid = GetCurrentThreadId();
        g_ever = 1;
        InterlockedExchange(&g_armed, 1);
        ArmArgs a;
        setAll(g_addr, w[0] == 'w', 4, a);
        g_until = now() + clampf(secs, 0.02f, 20.f);
        log("trace: %s at %llx (ped %llx, game %llx): %d threads set, %d not", what, (unsigned long long)g_addr, (unsigned long long)g_ped, (unsigned long long)g_base, a.done,
            a.failed);
    } else if (!_stricmp(c, "trfind")) {
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        int n = 0;
        const auto scan = [&](A p, int size, const char* name) {
            for (int o = 0; o + 12 <= size && n < 60; o += 4) {
                float v[3];
                if (!peek(p + o, v, sizeof v)) break;
                if (std::fabs(v[0] - at.x) < 0.02f && std::fabs(v[1] - at.y) < 0.02f && std::fabs(v[2] - at.z) < 1.2f)
                    log("trfind: %s+%x: %.3f %.3f %.3f (the coords: %.3f %.3f %.3f)", name, o, v[0], v[1], v[2], at.x, at.y, at.z), n++;
            }
        };
        scan(g_ped, 0x3000, "ped");
        for (int o = 0; o < 0x3000 && n < 60; o += 8) {
            A q = 0;
            if (!peek(g_ped + o, &q, 8) || q < 0x10000 || (q & 7) || q > 0x7FFFFFFF0000ull || (q > g_base && q < g_base + 0xB000000)) continue;
            char nm[32];
            sprintf_s(nm, "[ped+%x]", o);
            scan(q, 0x800, nm);
        }
        // his velocity (only while he moves): in his object, in what it points to, and one step further
        const Vector3 vel = g_vel;
        const float sp = std::sqrt(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z);
        int nv = 0;
        const auto scanV = [&](A p, int size, const char* name) {
            static uint8_t buf[0x3000];
            int got = 0;
            for (; got + 0x100 <= size; got += 0x100)
                if (!peek(p + got, buf + got, 0x100)) break;
            for (int o = 0; o + 12 <= got && nv < 80; o += 4) {
                float v[3];
                std::memcpy(v, buf + o, 12);
                if (std::fabs(v[0] - vel.x) < 0.15f * sp && std::fabs(v[1] - vel.y) < 0.15f * sp && std::fabs(v[2] - vel.z) < 0.3f * sp)
                    log("trfind v: %s+%x: %.3f %.3f %.3f (the velocity: %.3f %.3f %.3f)", name, o, v[0], v[1], v[2], vel.x, vel.y, vel.z), nv++;
            }
        };
        if (sp > 0.6f) {
            scanV(g_ped, 0x3000, "ped");
            std::vector<A> seen{g_ped};
            const auto okPtr = [&](A q) {
                if (q < 0x10000 || (q & 7) || q > 0x7FFFFFFF0000ull || (q > g_base && q < g_base + 0xB000000)) return false;
                if (std::find(seen.begin(), seen.end(), q) != seen.end()) return false;
                seen.push_back(q);
                return true;
            };
            for (int o = 0; o < 0x600; o += 8) {
                A q = 0;
                if (!peek(g_ped + o, &q, 8) || !okPtr(q)) continue;
                char nm[48];
                sprintf_s(nm, "[ped+%x]", o);
                scanV(q, 0xC00, nm);
                for (int o2 = 0; o2 < 0x200; o2 += 8) {
                    A q2 = 0;
                    if (!peek(q + o2, &q2, 8) || !okPtr(q2)) continue;
                    sprintf_s(nm, "[[ped+%x]+%x]", o, o2);
                    scanV(q2, 0x600, nm);
                }
            }
        }
        A vt = 0;
        peek(g_ped, &vt, 8);
        log("trfind: ped %llx, its table game+%llx, %d places", (unsigned long long)g_ped, (unsigned long long)(vt - g_base), n);
    } else if (!_stricmp(c, "trdump")) {
        int n = 16;
        if (sscanf_s(line, "%*s %63s %d", what, 64, &n) < 1) return;
        const A at = where(what);
        for (int i = 0; i < n && i < 256; i += 2) {
            A v[2] = {};
            if (!peek(at + i * 8, v, 16)) { log("trdump: not readable"); break; }
            float f[4];
            std::memcpy(f, v, 16);
            const auto g = [&](A x) { return x > g_base && x < g_base + 0xB06D000 ? x - g_base : 0; };
            log("trdump +%03x: %016llx %016llx  %.4g %.4g %.4g %.4g  g+%llx g+%llx", i * 8, (unsigned long long)v[0], (unsigned long long)v[1], f[0], f[1], f[2], f[3],
                (unsigned long long)g(v[0]), (unsigned long long)g(v[1]));
        }
    }
}
void tick(double t) {
    copyTick();
    {
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        const Vector3 d{at.x - g_at.x, at.y - g_at.y, at.z - g_at.z};
        const float l = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z), sp = ENTITY::GET_ENTITY_SPEED(me());
        g_vel = l > 1e-4f && l < 5.f ? Vector3{d.x / l * sp, d.y / l * sp, d.z / l * sp} : Vector3{};
        g_at = at;
    }
    if (g_until > 0 && (t >= g_until || !g_armed)) {
        InterlockedExchange(&g_armed, 0);
        report();
        g_until = 0;
    }
}
void onUnload() {
    g_spinStop = true;
    if (g_spin.joinable()) g_spin.join();
    if (g_ever) {
        InterlockedExchange(&g_armed, 0);
        ArmArgs a;
        setAll(0, false, 4, a);
        Sleep(30);
    }
    if (g_veh) RemoveVectoredExceptionHandler(g_veh);
    g_veh = nullptr;
    g_until = 0;
}
}  // namespace sf::tracer
