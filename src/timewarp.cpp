// SpeedForce - time warp: the player's animation gets its own time step (user, 2026-12-21: in the slow world Flash
// must move at normal pace, "the world slow, the player at normal speed").
//
// What the game does (build 1.0.2.1, read from the image, tools\re):
//   - every animated entity has motion trees (the object at +0x38 of an animation director component); the game
//     updates each with a time step of its own, passed in xmm1: two virtual methods, game+0x4FBAB00 (slot 1) and
//     game+0x4792050 (slot 2) of the table at game+0x633D070, called only through that table;
//   - the tree hands that step to its nodes (the node update reads it at +0xC of the visitor), and the clip player
//     adds rate * step to the clip's time (game+0x14650).
// What this does: the two table slots point to a small stub (machine code in a page of its own, never freed, so the
// game never runs code of this DLL and a reload can't pull code from under a job thread). The stub multiplies the
// step when the tree is one of the player's (up to 8 pointers the tick keeps current), and jumps on to the game's
// method. Nothing else changes: other entities keep the world's step.
// Safety: build and code bytes are checked before anything is written; all memory access is guarded; a fault
// switches the warp off for the session. [timewarp] enabled = 0 keeps it from ever touching the game.
#include "common.h"
#include "movement.h"
#include <windows.h>
#include <cstring>

namespace sf::warp {
namespace {
using A = uintptr_t;
constexpr uint32_t kBuild = 1794606036u;  // Xbox Series 1.0.2.1
constexpr A kTreeVt = 0x633D070, kUpdA = 0x4FBAB00, kUpdB = 0x4792050, kAnimComp = 0x4F12500, kResolve = 0x526E340;
const uint8_t kSigA[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0xB8, 0x90, 0x14, 0x00, 0x00, 0xE8};
const uint8_t kSigB[] = {0x41, 0x56, 0x56, 0x57, 0x53, 0xB8, 0x98, 0x13, 0x00, 0x00, 0xE8};
const uint8_t kSigComp[] = {0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D, 0x00, 0x00, 0x06, 0x00, 0x75, 0x34, 0x81, 0xE1, 0xFF, 0xFF, 0x01, 0x00};
const uint8_t kSigComp2[] = {0x83, 0xC1, 0x06, 0x0F, 0xB7, 0x04, 0x48};  // at +34: the animation component's slot (6)
const uint8_t kSigResolve[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8};
using ResolveFn = A(__fastcall*)(const void*);
using CompFn = A(__fastcall*)(uint32_t);

// the stub page: code at 0 and 0x40, data at 0x80
constexpr int kMaxTrees = 8;
#pragma pack(push, 1)
struct Data {
    volatile float factor;       // +0x00
    volatile uint32_t count;     // +0x04
    volatile A trees[kMaxTrees]; // +0x08
    A origA;                     // +0x48
    A origB;                     // +0x50
    volatile LONG hits;          // +0x58
    volatile LONG calls;         // +0x5C
    uint8_t pad[0xA0];           // +0x60
    volatile A ringCaller[64];   // +0x100: the last 64 calls: where from ...
    uint8_t pad2[0x100];         // +0x300
    volatile A ringTree[64];     // +0x400: ... and for which tree
};
#pragma pack(pop)
static_assert(offsetof(Data, origA) == 0x48 && offsetof(Data, origB) == 0x50 && offsetof(Data, hits) == 0x58 && offsetof(Data, ringCaller) == 0x100 &&
                  offsetof(Data, ringTree) == 0x400,
              "the stub's offsets");
constexpr int kStubB = 0x80, kDataAt = 0x100;  // in the page: stub A at 0, stub B, the data

A g_base = 0;
int g_state = 0;  // 0 not tried, 1 installed, -1 off for the session
uint8_t* g_page = nullptr;
Data* g_data = nullptr;
float g_want = 1.f;
int g_trees = 0;
A g_lastTrees[kMaxTrees] = {};
LONG g_hitsSeen = 0, g_callsSeen = 0;
double g_statT = 0;
float g_hitsPerSec = 0, g_callsPerSec = 0;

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
// The slow motion's clock (pclock.cpp) puts a jump of its own over the first bytes of both update methods and leaves it
// there. That is no reason to stay out: this part only changes the table, and the game's method is still behind the jump.
bool sameBehindJump(A rva, const uint8_t* sig, size_t n, size_t jump) {
    return jump && jump < n && readable(g_base + rva, n) && *reinterpret_cast<const uint8_t*>(g_base + rva) == 0xE9 &&
           std::memcmp(reinterpret_cast<const void*>(g_base + rva + jump), sig + jump, n - jump) == 0;
}

// the stub for one method: is rcx one of the player's trees? then xmm1 *= factor; on to the game's method
void emitStub(uint8_t* at, int stubOffset, uint8_t origSlot) {
    const int32_t rel = kDataAt - stubOffset - 7;
    const uint8_t code[] = {
        0x4C, 0x8D, 0x15, uint8_t(rel), uint8_t(rel >> 8), uint8_t(rel >> 16), uint8_t(rel >> 24),  // lea r10, [rip + data]
        0x41, 0xFF, 0x42, 0x5C,                                                                     // inc dword [r10+0x5C]
        0x41, 0x8B, 0x42, 0x5C,                                                                     // mov eax, [r10+0x5C]
        0x83, 0xE0, 0x3F,                                                                           // and eax, 63
        0x4C, 0x8B, 0x1C, 0x24,                                                                     // mov r11, [rsp]  (the caller)
        0x4D, 0x89, 0x9C, 0xC2, 0x00, 0x01, 0x00, 0x00,                                             // mov [r10+rax*8+0x100], r11
        0x49, 0x89, 0x8C, 0xC2, 0x00, 0x04, 0x00, 0x00,                                             // mov [r10+rax*8+0x400], rcx
        0x41, 0x8B, 0x42, 0x04,                                                                     // mov eax, [r10+4]
        0x85, 0xC0,                                                                                 // test eax, eax
        0x74, 0x12,                                                                                 // jz pass
        0x4D, 0x8D, 0x5A, 0x08,                                                                     // lea r11, [r10+8]
        0x49, 0x3B, 0x0B,                                                                           // loop: cmp rcx, [r11]
        0x74, 0x0D,                                                                                 // je hit
        0x49, 0x83, 0xC3, 0x08,                                                                     // add r11, 8
        0xFF, 0xC8,                                                                                 // dec eax
        0x75, 0xF3,                                                                                 // jnz loop
        0x90,                                                                                       // nop
        0x41, 0xFF, 0x62, origSlot,                                                                 // pass: jmp [r10+orig]
        0xC4, 0xC1, 0x72, 0x59, 0x0A,                                                               // hit: vmulss xmm1, xmm1, [r10]
        0xF0, 0x41, 0xFF, 0x42, 0x58,                                                               // lock inc dword [r10+0x58]
        0x41, 0xFF, 0x62, origSlot,                                                                 // jmp [r10+orig]
        0xCC,
    };
    std::memcpy(at, code, sizeof code);
}

bool guardedSlot(A slot, A to, A* was) {
    __try {
        A* p = reinterpret_cast<A*>(slot);
        *was = *p;
        if (!to) return true;
        DWORD old = 0;
        if (!VirtualProtect(p, 8, PAGE_READWRITE, &old)) return false;
        InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(p), reinterpret_cast<PVOID>(to));
        DWORD dummy = 0;
        VirtualProtect(p, 8, old, &dummy);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// a slot that holds a stub of an earlier instance of this mod (lea r10, [rip+..] first): its page keeps the game's
// method at data+0x48 / +0x50
A guardedEarlierOrig(A stub, bool second) {
    __try {
        const uint8_t* c = reinterpret_cast<const uint8_t*>(stub);
        if (!readable(stub, 0x100) || c[0] != 0x4C || c[1] != 0x8D || c[2] != 0x15) return 0;
        const int32_t rel = *reinterpret_cast<const int32_t*>(c + 3);
        const A data = stub + 7 + rel;
        if (!readable(data, sizeof(Data))) return 0;
        return second ? reinterpret_cast<const Data*>(data)->origB : reinterpret_cast<const Data*>(data)->origA;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

void setTrees(const A* t, int n) {
    if (!g_data) return;
    bool sameSet = n == g_trees;
    for (int i = 0; sameSet && i < n; i++) sameSet = t[i] == g_lastTrees[i];
    if (sameSet) return;
    g_data->count = 0;
    for (int i = 0; i < n; i++) g_data->trees[i] = g_lastTrees[i] = t[i];
    g_data->count = static_cast<uint32_t>(n);
    g_trees = n;
    char line[200] = "";
    int at = 0;
    for (int i = 0; i < n && at < 170; i++) at += sprintf_s(line + at, sizeof(line) - at, " %llx", static_cast<unsigned long long>(t[i]));
    log("warp: the player has %d motion tree%s:%s", n, n == 1 ? "" : "s", line);
}

bool install() {
    if (g_state) return g_state > 0;
    if (!cfg.warpOn) return false;
    g_state = -1;
    g_base = reinterpret_cast<A>(getGameBase());
    if (getGameVersion() != kBuild || !g_base) { log("warp: not build 1.0.2.1 (%u), off", getGameVersion()); return false; }
    static const struct { const char* name; A at; const uint8_t* sig; size_t n, jump; } parts[] = {{"update A", kUpdA, kSigA, sizeof kSigA, 6}, {"update B", kUpdB, kSigB, sizeof kSigB, 5},
        {"component", kAnimComp, kSigComp, sizeof kSigComp, 0}, {"component's slot", kAnimComp + 34, kSigComp2, sizeof kSigComp2, 0}, {"resolve", kResolve, kSigResolve, sizeof kSigResolve, 0}};
    for (const auto& q : parts)
        if (!same(q.at, q.sig, q.n) && !sameBehindJump(q.at, q.sig, q.n, q.jump)) {
            char hex[3 * 20 + 1] = "not readable";
            if (readable(g_base + q.at, q.n))
                for (size_t i = 0; i < q.n && i < 20; i++) sprintf_s(hex + i * 3, 4, "%02x ", *reinterpret_cast<const uint8_t*>(g_base + q.at + i));
            log("warp: the game's code is not what this was made for (%s: %s), off", q.name, hex);
            return false;
        }
    if (!readable(g_base + kTreeVt, 24)) return log("warp: the table is not there, off"), false;
    A a = 0, b = 0;
    if (!guardedSlot(g_base + kTreeVt + 8, 0, &a) || !guardedSlot(g_base + kTreeVt + 16, 0, &b)) { log("warp: the table can't be read, off"); return false; }
    if (a != g_base + kUpdA || b != g_base + kUpdB) {
        // an earlier instance's stubs (a reload that could not put the table back)?
        const A oa = guardedEarlierOrig(a, false), ob = guardedEarlierOrig(b, true);
        if (oa != g_base + kUpdA || ob != g_base + kUpdB) {
            log("warp: the table holds %llx / %llx, not the game's methods (another mod?), off", static_cast<unsigned long long>(a - g_base),
                static_cast<unsigned long long>(b - g_base));
            return false;
        }
        log("warp: an earlier stub was still in the table, replaced");
    }
    g_page = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!g_page) { log("warp: no memory for the stub, off"); return false; }
    std::memset(g_page, 0xCC, kDataAt);
    g_data = reinterpret_cast<Data*>(g_page + kDataAt);
    std::memset(g_data, 0, sizeof(Data));
    g_data->factor = 1.f;
    g_data->origA = g_base + kUpdA;
    g_data->origB = g_base + kUpdB;
    emitStub(g_page, 0, 0x48);
    emitStub(g_page + kStubB, kStubB, 0x50);
    FlushInstructionCache(GetCurrentProcess(), g_page, kDataAt);
    A was = 0;
    if (!guardedSlot(g_base + kTreeVt + 8, reinterpret_cast<A>(g_page), &was) ||
        !guardedSlot(g_base + kTreeVt + 16, reinterpret_cast<A>(g_page) + kStubB, &was)) {
        A w2 = 0;
        guardedSlot(g_base + kTreeVt + 8, g_base + kUpdA, &w2);
        guardedSlot(g_base + kTreeVt + 16, g_base + kUpdB, &w2);
        log("warp: the table can't be written, off");
        return false;
    }
    g_state = 1;
    log("warp: in place (stub at %llx)", static_cast<unsigned long long>(reinterpret_cast<A>(g_page)));
    return true;
}

// the player's motion trees: animation component -> director (+0x30) -> its components (+0xA0, up to 30) -> the
// tree at +0x38 of each that has one
int guardedTrees(const Ped& p, A* out) {
    __try {
        alignas(16) uint64_t ref[2] = {p.a, p.b};
        const A ped = reinterpret_cast<ResolveFn>(g_base + kResolve)(ref);
        // No VirtualQuery here: under VODKA one takes milliseconds, and 35 of them a tick brought the game down to
        // 7 frames a second (measured 2026-12-21). A bad pointer is caught by the __except below instead.
        if (ped < 0x10000 || (ped & 7)) return 0;
        const uint32_t id = *reinterpret_cast<const uint32_t*>(ped + 0x9c);
        if ((id & 0x3e0000) != 0x60000) return 0;
        const A comp = reinterpret_cast<CompFn>(g_base + kAnimComp)(id);
        if (comp < 0x10000 || (comp & 7)) return 0;
        const A dir = *reinterpret_cast<const A*>(comp + 0x30);
        if (dir < 0x10000 || (dir & 7) || dir >= 0x7FFFFFFF0000ull) return 0;
        int n = 0;
        for (int i = 0; i < 30 && n < kMaxTrees; i++) {
            const A c = *reinterpret_cast<const A*>(dir + 0xA0 + i * 8);
            if (c < 0x10000 || (c & 7) || c >= 0x7FFFFFFF0000ull) continue;
            if (*reinterpret_cast<const A*>(c + 0x38) != g_base + kTreeVt) continue;
            bool dup = false;
            for (int k = 0; k < n; k++) dup = dup || out[k] == c + 0x38;
            if (!dup) out[n++] = c + 0x38;
        }
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
// tests: what hangs on the player's animation director, by the tables of its parts
void guardedComponents(const Ped& p) {
    __try {
        alignas(16) uint64_t ref[2] = {p.a, p.b};
        const A ped = reinterpret_cast<ResolveFn>(g_base + kResolve)(ref);
        if (ped < 0x10000 || (ped & 7)) return;
        const uint32_t id = *reinterpret_cast<const uint32_t*>(ped + 0x9c);
        log("warp parts: ped %llx (table game+%llx), entity index %x", static_cast<unsigned long long>(ped),
            static_cast<unsigned long long>(*reinterpret_cast<const A*>(ped) - g_base), id);
        if ((id & 0x3e0000) != 0x60000) return;
        const A comp = reinterpret_cast<CompFn>(g_base + kAnimComp)(id);
        if (comp < 0x10000 || (comp & 7)) return;
        const A dir = *reinterpret_cast<const A*>(comp + 0x30);
        log("warp parts: animation component %llx (first word %llx), director %llx (table game+%llx)", static_cast<unsigned long long>(comp),
            static_cast<unsigned long long>(*reinterpret_cast<const A*>(comp)), static_cast<unsigned long long>(dir),
            dir > 0x10000 ? static_cast<unsigned long long>(*reinterpret_cast<const A*>(dir) - g_base) : 0ull);
        if (dir < 0x10000 || (dir & 7) || dir >= 0x7FFFFFFF0000ull) return;
        for (int i = 0; i < 30; i++) {
            const A c = *reinterpret_cast<const A*>(dir + 0xA0 + i * 8);
            if (c < 0x10000 || (c & 7) || c >= 0x7FFFFFFF0000ull) continue;
            const A vt = *reinterpret_cast<const A*>(c), in = *reinterpret_cast<const A*>(c + 0x38);
            log("warp parts: slot %2d: %llx, table game+%llx, at +0x38 game+%llx%s", i, static_cast<unsigned long long>(c), static_cast<unsigned long long>(vt - g_base),
                in > g_base && in < g_base + 0x10000000 ? static_cast<unsigned long long>(in - g_base) : 0ull, in == g_base + kTreeVt ? " (a motion tree)" : "");
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        log("warp parts: fault");
    }
}
}  // namespace

void logComponents(const Ped& p) {
    if (!g_base) return log("warp parts: not started (use labtree first)");
    guardedComponents(p);
}

namespace {
A guardedPed(const Ped& p) {
    __try {
        alignas(16) uint64_t ref[2] = {p.a, p.b};
        return reinterpret_cast<ResolveFn>(g_base + kResolve)(ref);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
}  // namespace
// the game's object behind any handle (a car, say): what pedPointer asks before it checks that it is a ped (game+0x4372D0)
uintptr_t entityPointer(const Ped& p) {
    if (!pedPointer(me())) return 0;  // checks the build and the place
    __try {
        alignas(16) uint64_t ref[2] = {p.a, p.b};
        const A a = reinterpret_cast<ResolveFn>(g_base + 0x4372D0)(ref);
        return a < 0x10000 || (a & 7) ? 0 : a;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
uintptr_t pedPointer(const Ped& p) {
    if (!g_base) g_base = reinterpret_cast<A>(getGameBase());
    if (!p.valid() || getGameVersion() != kBuild || !g_base) return 0;
    static int ok = 0;
    if (!ok) ok = same(kResolve, kSigResolve, sizeof kSigResolve) ? 1 : -1;
    const A a = ok > 0 ? guardedPed(p) : 0;
    return a < 0x10000 || (a & 7) ? 0 : a;
}

bool available() { return g_state > 0; }
bool usable() { return cfg.warpOn && g_state >= 0; }
float factor() { return g_data && g_state > 0 ? g_data->factor : 1.f; }
int trees() { return g_trees; }
float hitsPerSecond() { return g_hitsPerSec; }
float callsPerSecond() { return g_callsPerSec; }

// tests: who called the tree updates lately (the ring the stub keeps), into the log
void logRing(const char* note) {
    if (!g_data || g_state <= 0) return log("warp ring: not in place");
    struct Site { A rva; int n, mine; };
    Site site[24] = {};
    int sites = 0, mine = 0;
    A seen[64];
    int distinct = 0;
    for (int i = 0; i < 64; i++) {
        const A c = g_data->ringCaller[i], tr = g_data->ringTree[i];
        if (!c) continue;
        bool isMine = false;
        for (int k = 0; k < g_trees; k++) isMine = isMine || g_lastTrees[k] == tr;
        mine += isMine;
        bool dup = false;
        for (int k = 0; k < distinct; k++) dup = dup || seen[k] == tr;
        if (!dup) seen[distinct++] = tr;
        const A rva = c - g_base;
        int s = 0;
        for (; s < sites && site[s].rva != rva; s++) {}
        if (s == sites) {
            if (sites == 24) continue;
            site[sites++] = {rva, 0, 0};
        }
        site[s].n++, site[s].mine += isMine;
    }
    char line[600] = "";
    int at = 0;
    for (int s = 0; s < sites && at < 540; s++) at += sprintf_s(line + at, sizeof(line) - at, " %llx:%d(%d)", static_cast<unsigned long long>(site[s].rva), site[s].n, site[s].mine);
    log("warp ring %s: the last 64 updates: %d trees, %d the player's; callers (game+rva:count(player's)):%s", note, distinct, mine, line);
    char tl[400] = "";
    at = 0;
    for (int k = 0; k < distinct && k < 14 && at < 360; k++) at += sprintf_s(tl + at, sizeof(tl) - at, " %llx", static_cast<unsigned long long>(seen[k]));
    log("warp ring trees:%s", tl);
}

void set(float f) { g_want = f > 0.05f && f < 60.f ? f : 1.f; }
int hisTrees(uintptr_t* out) {  // at most 8
    if (!g_base) g_base = reinterpret_cast<A>(getGameBase());
    return guardedTrees(me(), out);
}
bool isHisTree(uintptr_t tree) {
    A found[kMaxTrees];
    if (!g_base) g_base = reinterpret_cast<A>(getGameBase());
    const int n = guardedTrees(me(), found);
    for (int i = 0; i < n; i++) if (found[i] == tree) return true;
    return false;
}

void tick(const Ped& p, double t) {
    const bool wanted = cfg.warpOn && (g_want < 0.999f || g_want > 1.001f);
    if (g_state == 0 && wanted) install();
    if (g_state <= 0) return;
    if (wanted && p.valid()) {
        A found[kMaxTrees];
        const int n = guardedTrees(p, found);
        if (n < 0) {
            log("warp: a fault while looking for the player's trees, off for this session");
            g_data->count = 0;
            g_data->factor = 1.f;
            g_trees = 0;
            g_state = -1;  // the stubs stay (they pass everything on); nothing is scaled any more
            return;
        }
        setTrees(found, n);
        g_data->factor = g_want;
    } else if (g_trees || g_data->count) {
        g_data->count = 0;
        g_data->factor = 1.f;
        g_trees = 0;
        std::memset(g_lastTrees, 0, sizeof g_lastTrees);
    }
    if (t - g_statT >= 1.0) {
        const LONG h = g_data->hits, c = g_data->calls;
        const float span = static_cast<float>(t - g_statT);
        g_hitsPerSec = static_cast<float>(h - g_hitsSeen) / span;
        g_callsPerSec = static_cast<float>(c - g_callsSeen) / span;
        g_hitsSeen = h, g_callsSeen = c, g_statT = t;
    }
}

void onUnload() {
    if (g_data) {
        g_data->count = 0;
        g_data->factor = 1.f;
    }
    if (g_state > 0 || (g_page && g_base)) {
        // the table back to the game's methods; the page stays (a job thread may still be in the stub)
        A was = 0;
        const bool ok = guardedSlot(g_base + kTreeVt + 8, g_base + kUpdA, &was) & guardedSlot(g_base + kTreeVt + 16, g_base + kUpdB, &was);
        log(ok ? "warp: the table is the game's again" : "warp: the table could not be put back (the stubs pass everything on)");
    }
    g_state = 0;
    g_trees = 0;
    g_want = 1.f;
}
}  // namespace sf::warp
