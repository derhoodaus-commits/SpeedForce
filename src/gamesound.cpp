// SpeedForce - sounds of the game's own, started in the running game (1.2.0).
//
// Every sound the game starts goes through one function (0x4A7680: an "audio entity" makes a sound of a reference into the
// game's sound data, with a block of start parameters). The knife attack uses exactly those the game itself starts when
// somebody is stabbed. Nothing is copied out of the game: a sound is named by the number the game knows it by, and the
// game plays it. Only for the known build (hook::ready).
#include "gamesound.h"
#include "make.h"
#include "hook.h"
#include "movement.h"
#include "test.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace sf::gamesound {
namespace {
using A = uintptr_t;
A g_base = 0;
constexpr uint32_t kMake = 0x4A7680;
A g_me = 0, g_him = 0;

// One of the game's sounds at a place in the world. The sound maker is one the game always has (that of its guns); it is only
// asked to start the sound, the place is in the parameters.
constexpr uint32_t kPlay = 0x4A75B0, kParams = 0x52B3070, kParamsEnd = 0x4DE1380;
constexpr uint32_t kGuns = 0xA9F6B40, kGunsKind = 0x631DA30;
// Listened to on 2026-12-27, one stabbing the other with the Hunting Knife (against the same with bare fists): the blade and
// the body, each of them several recordings the game takes turns with; and his hand at the sheath.
constexpr uint64_t kBlade = 0x000005dd00246311ull, kBody = 0x000005de002461e7ull;
constexpr uint64_t kDraw[3] = {0x000fffff001b51c2ull, 0x000fffff001b5234ull, 0x000fffff001b5150ull}, kAway[3] = {0x000fffff001b506cull, 0x000fffff001b50deull, 0x000fffff001b4ffaull};
bool usable() {
    static int ok = 0;
    if (ok) return ok > 0;
    if (!g_base) g_base = reinterpret_cast<A>(getGameBase());
    ok = -1;
    if (!hook::ready() || !g_base) return log("sounds: the game's own knife is not to be had on this version of the game"), false;
    __try {
        const bool same = !std::memcmp(reinterpret_cast<const void*>(g_base + kMake), "\x41\x57\x41\x56\x41\x54", 6) || *reinterpret_cast<const uint8_t*>(g_base + kMake) == 0xE9;  // (listened to: a jump)
        if (same && *reinterpret_cast<const A*>(g_base + kGuns) == g_base + kGunsKind) ok = 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    log("sounds: the game's own knife %s", ok > 0 ? "is ready" : "was not found");
    return ok > 0;
}
constexpr int kVolume = 0x27C;  // 1 as the game has it (found by ear: a tenth there, and it is that much softer)
bool startAt(uint64_t ref, const Vector3& at, float volume) {
    alignas(16) uint8_t p[0x3C0] = {};
    __try {
        reinterpret_cast<void(__fastcall*)(void*)>(g_base + kParams)(p);
        const float q[3] = {at.x, at.y, at.z};
        std::memcpy(p, q, 12);
        std::memcpy(p + kVolume, &volume, 4);
        const bool ok = reinterpret_cast<bool(__fastcall*)(A, uint64_t, void*, void*)>(g_base + kPlay)(g_base + kGuns, ref, nullptr, p);
        reinterpret_cast<void(__fastcall*)(void*)>(g_base + kParamsEnd)(p + 0x37A);
        return ok;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool g_failed = false;
// the menu's volume of the attacks: 1 is as the game has it
void play(uint64_t ref, const Vector3& at, float volume = 1.f) {
    const float v = cfg.sndOn ? cfg.sndAttack : 0.f;
    if (v < 0.02f || g_failed || !usable()) return;
    if (!startAt(ref, at, volume * v) && !g_failed) g_failed = true, log("sounds: the game would not start %016llx: none from now on", static_cast<unsigned long long>(ref));
}

// ---- tests: who starts what
struct Heard {
    double t;
    uint64_t ref;
    A self;
    uint32_t vt;       // the audio entity's kind
    uint32_t from[6];  // who asked for it
    int owner = 0, at = 0;
    int p = -1;        // which of the kept parameter blocks
    float v[8];        // of the parameters: +0x260, +0x280
};
Heard g_ring[4096];
std::atomic<uint32_t> g_n{0};
uint8_t g_blocks[96][0x3C0];
std::atomic<int> g_nBlocks{0};
alignas(16) uint8_t g_plain[0x3C0];  // as the game makes an empty one
std::atomic<bool> g_listen{false};
double g_until = 0, g_stabUntil = 0;
using Make = void*(__fastcall*)(void*, uint64_t, uint8_t*);
Make g_make = nullptr;
bool copy(void* to, const void* from, size_t n) {
    __try {
        std::memcpy(to, from, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool fill(Heard& h, void* self, const uint8_t* p) {
    __try {
        h.vt = static_cast<uint32_t>(*reinterpret_cast<const A*>(self) - g_base);
        if (h.vt == 0x6628EB0 && g_me)  // (does it know whose it is?)
            for (int i = 0; i < 0x400; i += 8) {
                const A q = *reinterpret_cast<const A*>(reinterpret_cast<const uint8_t*>(self) + i);
                if (q == g_me) h.owner = 1, h.at = i;
                else if (q == g_him) h.owner = 2, h.at = i;
            }
        if (p) std::memcpy(h.v, p + 0x260, 16), std::memcpy(h.v + 4, p + 0x280, 16);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
constexpr uint32_t kPedVt = 0x6628EB0;  // the kind of sound maker every person has
bool rd(A at, A& v) {
    __try {
        v = *reinterpret_cast<const A*>(at);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool isMaker(A q) {
    A v = 0;
    return q > 0x10000 && !(q & 7) && q < 0x7fffffffffffull && rd(q, v) && v == g_base + kPedVt;
}
// tests: the way from a person's object to his sound maker (pointers two steps deep)
A makerOf(const Ped& e, int* at = nullptr) {
    const A o = warp::pedPointer(e);
    A q = 0, r = 0;
    if (!o) return 0;
    for (int off = 0; off < 0x3000; off += 8) {
        if (!rd(o + off, q)) break;
        if (isMaker(q)) return at ? *at = off, q : q;
        if (q < 0x10000 || (q & 7) || q > 0x7fffffffffffull) continue;
        for (int k = 0; k < 0x100; k += 8) {
            if (!rd(q + k, r)) break;
            if (k < 0x800 && r == g_base + kPedVt) return at ? *at = off << 16 | k | 1, q + k : q + k;
            if (isMaker(r)) return at ? *at = off << 16 | k, r : r;
            A s = 0;
            if (r > 0x10000 && !(r & 7) && r < 0x7fffffffffffull)
                for (int m = 0; m <= 0x80; m += 8)
                    if (rd(r + m, s) && isMaker(s)) {
                        log("sounds: person +%x -> +%x -> +%x -> %llx", off, k, m, static_cast<unsigned long long>(s));
                        return s;
                    }
        }
    }
    return 0;
}
void* __fastcall made(void* self, uint64_t ref, uint8_t* p) {
    if (g_listen.load(std::memory_order_relaxed)) {
        Heard& h = g_ring[g_n.fetch_add(1) & 4095];
        h = {};
        h.t = now(), h.ref = ref, h.self = reinterpret_cast<A>(self);
        void* st[8] = {};
        const int n = CaptureStackBackTrace(1, 6, st, nullptr);
        for (int i = 0; i < n && i < 6; i++) h.from[i] = static_cast<uint32_t>(reinterpret_cast<A>(st[i]) - g_base);
        fill(h, self, p);
        if (p && h.vt == 0x6628EB0 && (ref & 0xffffffffu) != 0x569c91)
            if (const int b = g_nBlocks.fetch_add(1); b < 96) h.p = b, copy(g_blocks[b], p, 0x3C0);
    }
    return g_make(self, ref, p);
}
hook::Def g_spy[] = {{kMake, 6, "\x41\x57\x41\x56\x41\x54", reinterpret_cast<void*>(&made), reinterpret_cast<void**>(&g_make)}};
struct { unsigned long long ref = 0; int left = 0; float gap = 0.5f, ahead = 1.2f, db = 0; double next = 0; } g_lab;
bool g_spying = false, g_each = false;
void report() {
    struct Sum { int n = 0; double first = 0; Heard h{}; };
    std::map<std::pair<uint64_t, uint32_t>, Sum> m;
    const uint32_t n = std::min<uint32_t>(g_n.load(), 4096);
    const double t0 = g_until;
    for (uint32_t i = 0; i < n; i++) {
        Sum& s = m[{g_ring[i].ref, g_ring[i].from[1]}];
        if (!s.n++) s.first = g_ring[i].t, s.h = g_ring[i];
    }
    log("sounds: %u started, %zu kinds", g_n.load(), m.size());
    if (g_each) {  // one by one: what people's own sound makers start (nothing's own number is 569c91: silence)
        for (uint32_t i = 0; i < n; i++) {
            const Heard& h = g_ring[i];
            if ((h.ref & 0xffffffffu) == 0x569c91 || h.ref == ~0ull) continue;
            log("  each %7.3f ref %016llx by %llx (%x) from %x %x %x | %s %x", h.t - t0, static_cast<unsigned long long>(h.ref), static_cast<unsigned long long>(h.self), h.vt, h.from[2], h.from[3], h.from[4], h.owner == 1 ? "ER" : h.owner == 2 ? "OPFER" : "?", h.at);
            if (h.p < 0) continue;
            std::string d;  // what differs from an empty block
            for (int o = 0; o < 0x3A0 && d.size() < 900; o += 4) {
                uint32_t a, b;
                std::memcpy(&a, g_blocks[h.p] + o, 4), std::memcpy(&b, g_plain + o, 4);
                if (a == b) continue;
                float f;
                std::memcpy(&f, &a, 4);
                char s[48];
                if (std::fabs(f) > 1e-4f && std::fabs(f) < 1e6f) snprintf(s, sizeof s, " %x=%.3f", o, f);
                else snprintf(s, sizeof s, " %x=%x", o, a);
                d += s;
            }
            log("  block%s", d.c_str());
        }
        return;
    }
    std::vector<Sum> v;
    for (auto& e : m) v.push_back(e.second);
    std::sort(v.begin(), v.end(), [](const Sum& a, const Sum& b) { return a.first < b.first; });
    for (const Sum& s : v)
        log("  %7.3f s x%-3d ref %016llx by %llx (%x) from %x %x %x %x %x | %.2f %.2f %.2f %.2f | %.1f %.1f %.1f %.1f", s.first - t0, s.n, static_cast<unsigned long long>(s.h.ref),
            static_cast<unsigned long long>(s.h.self), s.h.vt, s.h.from[0], s.h.from[1], s.h.from[2], s.h.from[3], s.h.from[4], s.h.v[0], s.h.v[1], s.h.v[2], s.h.v[3], s.h.v[4], s.h.v[5], s.h.v[6], s.h.v[7]);
}
double g_stab = -9;
int g_stabs = 0;
}  // namespace

// Twenty stabs a second, and the sound of one lasts a good tenth of a second: all of them would be one long noise. So one is heard
// about five times a second, each by itself, and the body only with every third one, the first and the last.
void knifeStab(const Vector3& at, bool first, bool last) {
    const double t = now();
    if (first) g_stabs = 0;
    else if (!last && t - g_stab < 0.185) return;
    g_stab = t;
    const int n = g_stabs++;
    play(kBlade, at, first || last ? 1.f : 0.85f - 0.09f * (n % 3));
    if (first || last || n % 3 == 1) play(kBody, at, first || last ? 1.f : 0.7f);
    if (cfg.test) log("sounds: stab %d", n);
}
void knifeOut(const Vector3& at) { play(kBody, at, 0.8f); }
void knifeDraw(const Vector3& at) {
    for (const uint64_t r : kDraw) play(r, at, 1.5f);
}
void knifeAway(const Vector3& at) {
    for (const uint64_t r : kAway) play(r, at, 1.5f);
}

void lab(const char* what, const float* a, int n, const char* line) {
    if (!g_base) g_base = reinterpret_cast<A>(getGameBase()), log("sounds: the game is at %llx", static_cast<unsigned long long>(g_base));
    if (!strcmp(what, "listen")) {  // listen SECONDS [1]: every sound the game starts in that time, each kind once
        if (!hook::ready()) return log("sounds: not this build");
        if (!g_spying) g_spying = hook::install(g_spy, 1);
        g_nBlocks = 0;
        std::memset(g_plain, 0, sizeof g_plain);
        reinterpret_cast<void(__fastcall*)(void*)>(g_base + 0x52B3070)(g_plain);
        const Vector3 q = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        {
            std::string d;
            for (int o = 0x260; o < 0x3A0; o += 4) {
                float f; uint32_t u;
                std::memcpy(&f, g_plain + o, 4), std::memcpy(&u, g_plain + o, 4);
                char s[40];
                if (u) snprintf(s, sizeof s, " %x=%x(%.3f)", o, u, std::fabs(f) < 1e6f ? f : 0.f), d += s;
            }
            log("sounds: an empty block:%s", d.c_str());
        }
        log("sounds: he stands at %.2f %.2f %.2f", q.x, q.y, q.z);
        g_each = n > 1 && a[1] > 0, g_n = 0, g_until = now() + (n > 0 ? a[0] : 5.f), g_listen = g_spying;
        g_me = warp::pedPointer(me()), g_him = test::firstDummy().valid() ? warp::pedPointer(test::firstDummy()) : 0;
        int o1 = -1, o2 = -1;
        const A m1 = makerOf(me(), &o1), m2 = test::firstDummy().valid() ? makerOf(test::firstDummy(), &o2) : 0;
        log("sounds: listening %d; he is %llx (at %x), number 0 is %llx (at %x)", g_spying, static_cast<unsigned long long>(m1), o1, static_cast<unsigned long long>(m2), o2);
    } else if (!strcmp(what, "gamesound")) {  // gamesound REF [TIMES] [GAP] [VOLUME]: that sound, a little ahead of him
        unsigned long long ref = 0;
        float times = 1, gap = 0.5f, db = 1;
        sscanf_s(line, "%*s %llx %f %f %f", &ref, &times, &gap, &db);
        g_lab = {ref, static_cast<int>(times), gap, 1.2f, db, now()};
    } else if (!strcmp(what, "realknife")) {  // realknife SECONDS: he takes the game's hunting knife and stabs as with the pad
        uint32_t w = 0x6B992EEEu;  // realknife SECONDS HEX: another weapon
        sscanf_s(line, "%*s %*s %x", &w);
        make::weapon(me(), w);
        WEAPON::SET_CURRENT_PED_WEAPON(me(), w, TRUE, 0, FALSE, FALSE, 0);
        g_stabUntil = now() + (n > 0 ? a[0] : 5.f);
    }
}
void tick(double t) {
    if (g_lab.left > 0 && t >= g_lab.next) {
        g_lab.left--, g_lab.next = t + g_lab.gap;
        const Vector3 o = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        const float h = ENTITY::GET_ENTITY_HEADING(me());
        const bool ok = usable() && startAt(g_lab.ref, vec(o.x - std::sin(h) * g_lab.ahead, o.y + std::cos(h) * g_lab.ahead, o.z), g_lab.db);
        log("sounds: started %016llx: %d", g_lab.ref, ok);
    }
    if (t < g_stabUntil) {
        PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, joaat("INPUT_AIM"), 1.0f);
        if (std::fmod(t, 0.9) < 0.12) PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, joaat("INPUT_MELEE_ATTACK"), 1.0f), PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, joaat("INPUT_ATTACK"), 1.0f);
        static bool was = false;
        const bool is = PED::IS_PED_PERFORMING_MELEE_ACTION(me(), 0, 0);
        if (is != was) was = is, log("sounds: melee action %d", is);
    }
    if (!g_listen || t < g_until) return;
    g_listen = false;
    g_until -= 0;
    report();
}
void onUnload() {
    g_listen = false;
    if (g_spying) hook::remove(g_spy, 1), g_spying = false;
}
}  // namespace sf::gamesound
