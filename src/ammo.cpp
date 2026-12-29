// SpeedForce - the game's own ammunition records, for the mod's shots in the slow motion (0.10.3).
//
// The player (2026-12-21): the mod's shots must take real ammunition. On game build 1.0.2.1 no native lowers the
// ammunition (SET_PED_AMMO_BY_TYPE only raises, SET_AMMO_IN_CLIP crashes the game), so the records are written the way
// Kerosene 0.12.1 does it (its src/ammo.cpp; the research and the layout are Gamen0ut's, Kerosene pull request #120):
//
//   ammo record   rec-0xC magazine size, rec-4 rounds in the magazine, rec+0 the total (magazine + spare)
//   weapon pool   objects 0x11D0 apart; in each one O: O+0xE90 the weapon's hash, O+0x1198 high half a 16-bit copy of the
//                 total, O+0x11A8 a pointer to the record - 0x10, O+0x11C8 the owner; owner-0x70 is the character's
//                 entity: for the player the value of image+0xAB56E38
//
// The pool has no fixed address: the first use searches writable memory for an object of a known class, a few
// milliseconds of each tick, and walks the pool from it. Every read is guarded (SEH), every write is a compare-and-swap
// of the value just read. Game build 1.0.2.1 only; anything that does not look right leaves the ammunition alone.
#include "common.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace sf::ammo {
namespace {
constexpr uint64_t kPoolClasses[] = {0x065FB960, 0x06650250};  // pistol (Girardi ES9), rifle (Duke 556)
constexpr uint64_t kPlayerRva = 0x0AB56E38;
constexpr uint64_t kImageSize = 0x0B06D000;
constexpr uint64_t kStride = 0x11D0;
constexpr uint64_t kHashOff = 0xE90, kCountOff = 0x1198, kRecPtrOff = 0x11A8, kOwnerOff = 0x11C8;
constexpr uint64_t kOwnerEntityOff = 0x70, kRecFromPtr = 0x10;
constexpr int kMaxMisses = 64, kMaxSlots = 4096;
constexpr uintptr_t kScanFrom = 0x10000, kScanTo = 0x10000000000ull;
constexpr size_t kChunk = 0x10000;
constexpr double kBudget = 0.003;  // seconds of a tick the search may use

bool peek(uintptr_t src, void* dst, size_t n) {
    __try {
        memcpy(dst, reinterpret_cast<const void*>(src), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool swap32(uintptr_t at, uint32_t want, uint32_t put) {
    __try {
        return uint32_t(InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(at), LONG(put), LONG(want))) == want;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// The first 16-byte-aligned qword equal to a or b in [p, p + len): its offset, -1 none, -2 the memory faulted.
int64_t scanChunk(uintptr_t p, size_t len, uint64_t a, uint64_t b) {
    __try {
        const uint64_t* d = reinterpret_cast<const uint64_t*>(p);
        for (size_t i = 0; i < len / 8; i += 2)
            if (d[i] == a || d[i] == b) return int64_t(i * 8);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -2;
    }
    return -1;
}
bool region(uintptr_t at, uintptr_t* end, bool* search) {
    MEMORY_BASIC_INFORMATION mi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(at), &mi, sizeof mi)) return false;
    *end = reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize;
    *search = mi.State == MEM_COMMIT && mi.Type != MEM_IMAGE && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) &&
              !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS));
    return *end > at;
}
template <class T> bool read(uintptr_t at, T* out) { return at >= kScanFrom && peek(at, out, sizeof(T)); }

enum { Idle, Searching, Found, Missing, Unsupported };
int g_state = Idle;
uint32_t g_wantHash = 0;  // the weapon in his hand (for the log)
int g_said = 0;
uintptr_t g_base = 0, g_anchor = 0;
std::vector<uintptr_t> g_slots;
// the search, kept from tick to tick
uintptr_t g_at = 0, g_end = 0, g_p = 0, g_skipFrom = 0, g_skipTo = 0;
bool g_inRegion = false, g_search = false;
size_t g_searched = 0;
int g_pools = 0;
double g_t0 = 0, g_searchedAt = -1e9, g_walkedAt = -1e9;

bool supported() {
    if (!g_base) g_base = reinterpret_cast<uintptr_t>(getGameBase());
    uint64_t first = 0;  // the pistol class's first function must be in the game image
    return g_base && read(g_base + kPoolClasses[0], &first) && first >= g_base && first < g_base + kImageSize;
}
bool isSlot(uintptr_t v) {
    uint64_t q = 0;
    return read(v, &q) && q >= g_base && q < g_base + kImageSize;
}
bool isAnchor(uintptr_t v) {
    uint64_t q = 0;
    if (!v || !read(v, &q)) return false;
    for (uint64_t c : kPoolClasses)
        if (q == g_base + c) return true;
    return false;
}
std::vector<uintptr_t> walk(uintptr_t v) {
    std::vector<uintptr_t> out;
    for (int dir : {-1, 1}) {
        int misses = 0;
        for (uintptr_t s = dir < 0 ? v - kStride : v; misses < kMaxMisses && s > kScanFrom && int(out.size()) < kMaxSlots;
             s += dir * int64_t(kStride)) {
            if (isSlot(s)) {
                out.push_back(s);
                misses = 0;
            } else
                ++misses;
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}
struct Cap { uint32_t hash, cap; };
std::vector<Cap> g_caps;  // the most rounds seen in each weapon's magazine: what a reload fills it to
struct Mine {
    uintptr_t slot = 0, rec = 0;
    uint32_t hash = 0, size = 0, mag = 0, total = 0;
};
uint64_t playerEntity() {
    uint64_t p = 0;
    return read(g_base + kPlayerRva, &p) ? p : 0;
}
bool mine(uintptr_t o, uint64_t player, Mine* m) {
    uint64_t owner = 0, recPtr = 0, entity = 0;
    if (!isSlot(o) || !read(o + kOwnerOff, &owner) || !owner || !read(owner - kOwnerEntityOff, &entity) || entity != player) return false;
    if (!read(o + kRecPtrOff, &recPtr) || !recPtr || !read(o + kHashOff, &m->hash) || !m->hash) return false;
    m->slot = o;
    m->rec = uintptr_t(recPtr) + kRecFromPtr;
    uint32_t r[4] = {};  // magazine size, 0, magazine, total
    if (m->rec < kScanFrom || !peek(m->rec - 0xC, r, sizeof r)) return false;
    m->size = r[0], m->mag = r[2], m->total = r[3];
    // (the magazine can hold more than the size says: an extended one, 30 in a pistol of 15, seen 2026-12-21)
    if (m->size == 0 || m->size > 10000 || m->mag > m->size * 4 || m->total > 1000000 || m->total < m->mag) return false;
    for (Cap& c : g_caps)
        if (c.hash == m->hash) {
            c.cap = std::max(c.cap, std::max(m->size, m->mag));
            m->size = c.cap;
            return true;
        }
    if (g_caps.size() < 64) g_caps.push_back({m->hash, std::max(m->size, m->mag)});
    m->size = std::max(m->size, m->mag);
    return true;
}
int walkPool() {
    g_slots = walk(g_anchor);
    g_walkedAt = now();
    const uint64_t player = playerEntity();
    int n = 0;
    Mine m;
    for (uintptr_t o : g_slots) {
        const bool is = player && mine(o, player, &m);
        n += is;
        // what a slot with the weapon in his hand looks like, when it is not taken for the player's (a few, for the log)
        uint32_t h = 0;
        if (!is && g_wantHash && g_said < 6 && read(o + kHashOff, &h) && h == g_wantHash) {
            uint64_t owner = 0, recPtr = 0, entity = 0;
            uint32_t r[4] = {};
            read(o + kOwnerOff, &owner);
            if (owner) read(uintptr_t(owner) - kOwnerEntityOff, &entity);
            read(o + kRecPtrOff, &recPtr);
            if (recPtr) peek(uintptr_t(recPtr) + kRecFromPtr - 0xC, r, sizeof r);
            log("ammo: a slot with weapon %08x not taken: object %p, owner %p, its entity %p, the player %p, record %p: size %u, %u, magazine %u, total %u", h,
                reinterpret_cast<void*>(o), reinterpret_cast<void*>(owner), reinterpret_cast<void*>(entity), reinterpret_cast<void*>(player),
                reinterpret_cast<void*>(recPtr), r[0], r[1], r[2], r[3]);
            ++g_said;
        }
    }
    return n;
}
void beginSearch() {
    g_state = Searching;
    g_anchor = 0;
    g_slots.clear();
    g_at = kScanFrom, g_end = 0, g_p = 0, g_inRegion = false;
    g_skipFrom = g_skipTo = 0;
    g_searched = 0, g_pools = 0;
    g_t0 = now();
    log("ammo: looking for the weapon records (a few seconds, the first time only)");
}
// One tick's worth of the search.
void searchSlice() {
    const uint64_t a = g_base + kPoolClasses[0], b = g_base + kPoolClasses[1];
    const double slice = now();
    for (;;) {
        if (!g_inRegion) {
            if (g_at >= kScanTo || !region(g_at, &g_end, &g_search)) {
                g_state = Missing;
                g_searchedAt = now();
                log("ammo: none of the player's weapons found (%d pool(s) without them; searched %zu MB in %.1f s): the mod's shots take no ammunition",
                    g_pools, g_searched >> 20, now() - g_t0);
                return;
            }
            g_p = g_search ? g_at : g_end;
            g_inRegion = true;
        }
        while (g_p < g_end && g_p < kScanTo) {
            const size_t len = size_t(std::min<uintptr_t>(kChunk, g_end - g_p));
            const int64_t off = scanChunk(g_p, len, a, b);
            if (off < 0) {
                g_searched += len;
                g_p += len;
            } else {
                const uintptr_t hit = g_p + uintptr_t(off);
                g_p = hit + 16;
                if (!(hit >= g_skipFrom && hit < g_skipTo)) {
                    g_anchor = hit;
                    const int n = walkPool();
                    ++g_pools;
                    if (n > 0) {
                        g_state = Found;
                        g_searchedAt = now();
                        log("ammo: weapon pool at %p: %zu object(s), %d of them the player's; searched %zu MB in %.1f s", reinterpret_cast<void*>(hit),
                            g_slots.size(), n, g_searched >> 20, now() - g_t0);
                        return;
                    }
                    g_skipFrom = g_slots.empty() ? hit : g_slots.front();
                    g_skipTo = g_slots.empty() ? hit + 16 : g_slots.back() + kStride;
                    g_anchor = 0;
                    g_slots.clear();
                }
            }
            if (now() - slice >= kBudget) return;
        }
        g_at = g_end;
        g_inRegion = false;
        if (now() - slice >= kBudget) return;
    }
}
bool find(uint32_t weapon, Mine* m) {
    if (g_state != Found) return false;
    if (!isAnchor(g_anchor)) {  // the pool went (a load): look again, not more than once a minute
        g_state = Idle;
        return false;
    }
    if (now() - g_walkedAt > 5.0) walkPool();  // a weapon picked up since is in it then
    const uint64_t player = playerEntity();
    if (!player) return false;
    for (uintptr_t o : g_slots)
        if (mine(o, player, m) && m->hash == weapon) return true;
    return false;
}
// The 16-bit copy of the total in the object's high half of kCountOff.
void setCount(uintptr_t o, uint32_t total) {
    uint32_t d = 0;
    if (read(o + kCountOff, &d) && (d >> 16) != (total & 0xFFFF)) swap32(o + kCountOff, d, (d & 0xFFFF) | (total << 16));
}
bool writeRec(const Mine& m, uint32_t mag, uint32_t total) {
    if (mag == m.mag && total == m.total) return false;
    bool a, b;
    if (total < m.total) {
        a = swap32(m.rec, m.total, total);
        b = swap32(m.rec - 4, m.mag, mag);
    } else {
        b = swap32(m.rec - 4, m.mag, mag);
        a = swap32(m.rec, m.total, total);
    }
    if (a) setCount(m.slot, total);
    return a && b;
}
}  // namespace

// Every tick the mod's shots may be wanted: starts the search when asked for, goes on with it.
void tick(bool wanted, uint32_t weapon) {
    if (weapon) g_wantHash = weapon;
    if (g_state == Unsupported) return;
    if (g_state == Idle && wanted) {
        if (!supported()) {
            g_state = Unsupported;
            log("ammo: the game's weapon data can't be read here (another game build?): the mod's shots take no ammunition");
            return;
        }
        if (now() - g_searchedAt > 60.0) beginSearch();
    }
    if (g_state == Missing && wanted && now() - g_searchedAt > 60.0) g_state = Idle;
    if (g_state == Searching) searchSlice();
}
// 0 not looked yet, 1 searching, 2 found, 3 not found, 4 not on this game build
int state() { return g_state; }
// The magazine, the total and the magazine's size of the player's WEAPON; false while its record is not known.
bool have(uint32_t weapon, int& mag, int& total, int& size) {
    Mine m;
    if (!find(weapon, &m)) return false;
    mag = int(m.mag), total = int(m.total), size = int(m.size);
    return true;
}
// N rounds out of the magazine (and the total). True if written.
bool spend(uint32_t weapon, int n) {
    Mine m;
    if (n <= 0 || !find(weapon, &m) || m.mag == 0) return false;
    const uint32_t k = std::min<uint32_t>(uint32_t(n), m.mag);
    return writeRec(m, m.mag - k, m.total - k);
}
// A reload: the magazine as full as the total allows.
bool fillMag(uint32_t weapon) {
    Mine m;
    if (!find(weapon, &m)) return false;
    return writeRec(m, std::min(m.size, m.total), m.total);
}
void reset() {
    if (g_state != Unsupported) g_state = Idle;
    g_anchor = 0;
    g_slots.clear();
    g_searchedAt = -1e9;
}
}  // namespace sf::ammo
