// SpeedForce - the game's own way to take a person apart.
//
// Seen in the running game (build 1.0.2.1) while a head came off after shotgun hits: the damage code (game+0x26D7BA0)
// fills in a description of the hit and calls game+0x33A8E00 with it. In there is a 64 bit field of the places to cut:
// 0-2 the head, 3-5, 6-8, 9-11, 12-14 the four limbs with three cuts each (hand or foot, elbow or knee, shoulder or hip).
// For every place it looks up how this person's model is cut there (game+0x997150), lets the loose piece appear, hides
// the part on the body, puts the stump and the blood in and remembers it. Ordinary weapons only ever ask for the end of
// a limb; here all of them are asked for. Nothing of ours is drawn or moved: pieces, stumps and blood are the game's.
#include <windows.h>

#include <cstdio>
#include <cstring>

#include "gore.h"
#include "hook.h"
#include "movement.h"

namespace sf::gore {
namespace {
using A = uintptr_t;
constexpr uint32_t kCut = 0x33A8E00, kHow = 0x997150, kMay = 0x33A9680, kPeds = 0xABB6918, kGore = 0xAB56D88;
const uint8_t kCutSig[24] = {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x81,0xec,0xe8,0x02,0x00,0x00,0xc5,0x78,0x29,0x94,0x24};
const uint8_t kHowSig[24] = {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x83,0xec,0x28,0x48,0x85,0xd2,0x0f,0x84,0xba,0x03,0x00};
const uint8_t kMaySig[8] = {0x56,0x48,0x83,0xec,0x20,0x48,0x89,0xce};
A g_base = 0;
int g_ok = 0;

// What the damage code hands over (0x70 bytes; the names are what the code does with each).
struct alignas(16) Hit {
    uint32_t who, by, with, other;      // handles: the person, who did it, the weapon, nothing
    float at[4], dir[4], a[4], b[4];    // where, which way, (two more places, not a number if unknown)
    uint32_t c0, c1, bone, c3;
    uint64_t places;
    uint32_t hash;
    uint8_t quiet, ask, force, pad;     // ask: only say whether it could be; force: also where the settings of the person say no
};
static_assert(sizeof(Hit) == 0x70);

bool peek(A a, void* out, size_t n) {
    if (a < 0x10000) return false;
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> T rd(A a) { T v{}; peek(a, &v, sizeof v); return v; }
bool same(uint32_t rva, const uint8_t* b, size_t n) {
    uint8_t now[24];
    return peek(g_base + rva, now, n) && !std::memcmp(now, b, n);
}
uint32_t handleOf(A ped) {  // the game's own number of a person: his place in the pool and how often it was used
    const A pool = rd<A>(g_base + kPeds), first = rd<A>(pool), used = rd<A>(pool + 0x28);
    const uint32_t size = rd<uint32_t>(pool + 8);
    if (!first || !used || !size || ped < first || (ped - first) % size) return 0x1FFFF;
    const uint32_t i = static_cast<uint32_t>((ped - first) / size);
    return i & 0x1FFFF ? (rd<uint32_t>(used + 4 * A(i)) & 0xFFFE0000u) | (i & 0x1FFFF) : 0x1FFFF;
}
A how(uint32_t place, A ped, uint32_t hash) {
    __try { return reinterpret_cast<A (*)(uint32_t, A, uint32_t)>(g_base + kHow)(place, ped, hash); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
int doCut(A mgr, Hit* h) {
    __try { return reinterpret_cast<int (*)(A, Hit*)>(g_base + kCut)(mgr, h) & 0xFF; } __except (EXCEPTION_EXECUTE_HANDLER) { g_ok = -1; return -1; }
}
int may(A ped) {
    __try { return reinterpret_cast<int (*)(A)>(g_base + kMay)(ped) & 0xFF; } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
}  // namespace

bool usable() {
    if (g_ok) return g_ok > 0;
    g_ok = -1;
    g_base = reinterpret_cast<A>(getGameBase());
    if (g_base && same(kCut, kCutSig, 24) && same(kHow, kHowSig, 24) && same(kMay, kMaySig, 8)) g_ok = 1;
    log("gore: the game's own cuts %s", g_ok > 0 ? "found" : "not on this build");
    return g_ok > 0;
}
uint32_t can(const Ped& e, uint32_t hash) {
    const A ped = usable() && e.valid() ? warp::pedPointer(e) : 0;
    uint32_t r = 0;
    if (ped) for (uint32_t i = 0; i < 24; i++) if (how(i, ped, hash)) r |= 1u << i;
    return r;
}
bool cut(const Ped& e, uint64_t places, uint32_t hash, int mode) {
    const A ped = usable() && e.valid() ? warp::pedPointer(e) : 0, mgr = ped ? rd<A>(g_base + kGore) : 0;
    if (!ped || !mgr) return false;
    Hit h{};
    h.who = handleOf(ped), h.by = h.with = h.other = 0x1FFFF;
    if (h.who == 0x1FFFF) return false;
    const Vector3 c = ENTITY::GET_ENTITY_COORDS(e, FALSE);
    h.at[0] = c.x, h.at[1] = c.y, h.at[2] = c.z;
    h.dir[2] = 1.f;
    const uint32_t nan = 0x7FC00000;
    for (int i = 0; i < 4; i++) std::memcpy(&h.b[i], &nan, 4);
    h.bone = 0x8133DE19, h.places = places, h.hash = hash;
    h.ask = mode & 1, h.force = mode >> 1 & 1, h.quiet = mode >> 2 & 1;
    const int m = may(ped), r = doCut(mgr, &h);
    if (!(mode & 1)) log("gore: person %x may %d, asked for %llx, mode %d: %d", h.who, m, static_cast<unsigned long long>(places), mode, r);
    return r > 0;
}
// Only in the same tick as the cut: a person who was asked about in an earlier one is never cut again (measured 2026-12-24 00:35).
uint64_t limbs(const Ped& e) {
    uint64_t r = 0;
    for (const int end : {3, 6, 9, 12})
        for (int i = end + 2; i >= end; i--)
            if (cut(e, 1ull << i, 0xE4DF46D5, 1)) { r |= 1ull << i; break; }
    return r;
}
// Tests: everything the game knows about cuts, one line per kind of body, damage and place.
void dump() {
    if (!usable()) return;
    FILE* f = nullptr;
    if (fopen_s(&f, "mods\\SpeedForce\\gore.txt", "w") || !f) { log("gore: no file"); return; }
    const A all = rd<A>(g_base + 0xAB567E0); const int n = rd<uint16_t>(g_base + 0xAB567E8);
    for (int i = 0; i < n; i++) {
        const A b = all + 0x20 * A(i), kinds = rd<A>(b + 0x10); const int kn = rd<uint16_t>(b + 0x18);
        for (int k = 0; k < kn; k++) {
            const A d = kinds + 0x20 * A(k), cuts = rd<A>(d + 0x10); const int cn = rd<uint16_t>(d + 0x18);
            for (int c = 0; c < cn; c++) {
                const A q = cuts + 0x80 * A(c) + 8;
                fprintf(f, "body %08x type %08x place %2u loose %08x also %08x sets %u parts %u bones %u b74 %u |", rd<uint32_t>(b), rd<uint32_t>(d), rd<uint32_t>(q - 8), rd<uint32_t>(q + 0x68), rd<uint32_t>(q + 0x6C), rd<uint32_t>(q + 0x14), rd<uint32_t>(q + 0x34), rd<uint32_t>(q + 0x44), rd<uint8_t>(q + 0x74));
                for (int w = 0; w < 0x78; w += 4) fprintf(f, " %x", rd<uint32_t>(q + w));
                const A sets = rd<A>(q + 0x18);
                for (uint32_t j = 0; j < rd<uint32_t>(q + 0x14) && j < 4; j++) {
                    const A e = sets + 0x18 * A(j), l = rd<A>(e + 8);
                    fprintf(f, " | set %u:", j);
                    for (int w = 0; w < rd<uint16_t>(e + 0x10) && w < 6; w++) fprintf(f, " %08x=%08x", rd<uint32_t>(l + 8 * A(w)), rd<uint32_t>(l + 8 * A(w) + 4));
                }
                fprintf(f, "\n");
            }
        }
    }
    fclose(f);
    log("gore: %d kinds of body written", n);
}
}  // namespace sf::gore
